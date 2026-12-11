#include "P2PServer.h"
#include "Protocol.h"

// standard library
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <exception>
#include <utility>

// POSIX networking and socket
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace std;

// Initiate
P2PServer::P2PServer(Blockchain& chain, EventLog& events, uint16_t listenPort, const string& myIp)
  : Chain(chain),
    Events(events),
    ListenPort(listenPort),
    MyAddress(myIp + ":" + to_string(listenPort)),
    ListenFd(-1),
    Running(false)
{}

// Destructor
P2PServer::~P2PServer() {
  Stop();
}

// Start server
void P2PServer::Start() {
  if (Running.load()) return; // If already running, do nothing

  // Create TCP listening socket
  ListenFd = socket(AF_INET, SOCK_STREAM, 0);
  if (ListenFd < 0) {
    Events.Add("p2p socket failed: " + string(strerror(errno)));
    return;
  }

  // enable address reusability
  int opt = 1;
  setsockopt(ListenFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  // fill in address
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(ListenPort);

  // bind to listening port
  if (::bind(ListenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    Events.Add("p2p port bind fail "
        + to_string(ListenPort)
        + ": " + string(strerror(errno)));

    close(ListenFd);
    ListenFd = -1;
    return;
  }

  // listen with backlog of 8
  if (listen(ListenFd, 8) < 0) {
    Events.Add("p2p listen failed: " + string(strerror(errno)));

    close(ListenFd);
    ListenFd = -1;
    return;
  }

  // make listening socket non-blocking
  int flags = fcntl(ListenFd, F_GETFL, 0);

  if (flags < 0 || fcntl(ListenFd, F_SETFL, flags | O_NONBLOCK) < 0) {
    Events.Add("p2p failed to configure listening socket: " + string(strerror(errno)));

    close(ListenFd);
    ListenFd = -1;
    return;
  }

  // start listener thread
  Running.store(true);

  try {
    ListenerThread = thread([this] { ListenLoop(); });
  }
  catch (...) {
    // restore server state if thread creation fails
    Running.store(false);
    close(ListenFd);
    ListenFd = -1;
    throw;
  }
}

// stop network activity and release server resources
void P2PServer::Stop() {
  // prevent new thread and socket registration
  {
    scoped_lock lock(WorkerThreadsMutex, DiscoveryThreadsMutex, PeersMutex);

    // return if server already stopped
    if (!Running.exchange(false)) return;
  }

  // unblock the listener's accept
  if (ListenFd >= 0) { shutdown(ListenFd, SHUT_RDWR); }

  // snapshot connections before getting individual send locks
  {
    vector<shared_ptr<PeerConnection>> peers;

    {
      lock_guard<mutex> lock(PeersMutex);

      for (const auto& [fd, peer] : Peers) {
        peers.push_back(peer);
      }
    }

    // interrupt active peer communication
    for (const auto& peer : peers) {
      ShutdownPeer(peer);
    }
  }

  // wait for listener thread to finish
  if (ListenerThread.joinable()) { ListenerThread.join(); }

  // release listening socket
  if (ListenFd >= 0) {
    close(ListenFd);  // return resources
    ListenFd = -1;    // reset "flag"
  }

  // transfer ownership of discovery threads
  vector<thread> discovery;
  {
    lock_guard<mutex> lock(DiscoveryThreadsMutex);
    discovery.swap(DiscoveryThreads);
  }

  // wait for discovery threads to finish
  for (auto& dialer : discovery) {
    if (dialer.joinable()) { dialer.join(); }
  }

  // shut down remaining peer connections
  {
    vector<shared_ptr<PeerConnection>> peers;

    {
      lock_guard<mutex> lock(PeersMutex);

      for (const auto& [fd, peer] : Peers) {
        peers.push_back(peer);
      }
    }

    for (const auto& peer : peers) {
      ShutdownPeer(peer);
    }
  }

  // transfer ownership of worker threads
  vector<thread> workers;
  {
    lock_guard<mutex> lock(WorkerThreadsMutex);
    workers.swap(WorkerThreads);
  }

  // wait for all connection handers to finish
  for (auto& worker : workers) {
    if (worker.joinable()) { worker.join(); }
  }
}

// accept and initialize inbound connections
void P2PServer::ListenLoop() {
  // display address and port information
  Events.Add("p2p listening on 0.0.0.0: " + to_string(ListenPort));

  // monitor listening socket
  pollfd pfd{};
  pfd.fd = ListenFd;
  pfd.events = POLLIN;

  // accept loop
  while (Running.load()) {
    // wait up to 500 ms for a connection
    int ready = poll(&pfd, 1, 500);

    // check for shutdown after waiting
    if (!Running.load()) break;

    // timeout: return to loop condition
    if (ready == 0) continue;

    // handle poll errors
    if (ready < 0) {
      if (errno == EINTR) continue;

      Events.Add("p2p poll failed: " + string(strerror(errno)));
      break;
    }

    // stop on socket errors or invalid descriptors
    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) { break; }

    // no incoming connection
    if (!(pfd.revents & POLLIN)) continue;

    sockaddr_in peerAddr{}; // client address output
    socklen_t len = sizeof(peerAddr); // buffer size

    // accept
    int fd = accept(ListenFd, reinterpret_cast<sockaddr*>(&peerAddr), &len);

    // handle temporary accept failures without stopping listener
    if (fd < 0) {
      if (!Running.load()) break;

      if (errno == EAGAIN ||
          errno == EWOULDBLOCK ||
          errno == EINTR) { continue; }

      Events.Add("p2p accept failed: " + string(strerror(errno)));

      continue;
    }

    // reject connections during shutdown
    if (!Running.load()) {
      close(fd);
      break;
    }

    // ensure blocking receive operations on accepted socket
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags < 0 || fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) < 0) {
      close(fd);
      continue;
    }

    // register connection as inbound connection
    if (!AddPeer(fd, inet_ntoa(peerAddr.sin_addr), false)) {
      close(fd);
      break;
    }
    Events.Add("p2p inbound peer from: " + string(inet_ntoa(peerAddr.sin_addr)));

    // request peer's blockchain and advertise known peers
    if (!SendFrame(fd, MakeFrame(MessageType::GetBlocks, "")) ||
        !SendFrame(fd, MakeFrame(MessageType::PeerList, PeerListPayload()))) {
      ClosePeer(fd);
      continue;
    }

    // hand off managed connection handler
    if (!StartConnectionHandler(fd)) {
      ClosePeer(fd);
      break;
    }
  }
}

// establish a connection with timeout and cancellation
bool P2PServer::ConnectWithTimeout(int fd, const string& ip, uint16_t port) {
  if (!Running.load()) { return false; }

  // configure remote address
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);

  if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) { return false; }

  // obtain original socket flags
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0) { return false; }

  // temporarily enable non-blocking connection
  if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) { return false; }

  // initiate connection
  int result = connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));

  // connection did not complete immediately
  if (result < 0) {
    if (errno != EINPROGRESS) return false;

    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = POLLOUT;

    // max connection attempt duration
    auto deadline = chrono::steady_clock::now() + chrono::seconds(3);

    while (Running.load()) {
      auto now = chrono::steady_clock::now();
      auto remaining = chrono::duration_cast<chrono::milliseconds>(deadline - now).count();

      if (remaining <= 0) { return false; }

      // check for shutdown at most every 100ms
      int timeout = static_cast<int>(min<long long>(remaining, 100));

      int ready = poll(&pfd, 1, timeout);

      if (!Running.load()) return false;

      // retry interrupted polling operations
      if (ready < 0) {
        if (errno == EINTR) { continue; }

        return false;
      }

      if (ready == 0) { continue; }

      // determine whether connect succeeded
      int error = 0;
      socklen_t len = sizeof(error);

      if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) < 0) { return false; }

      if (error != 0) { return false; }

      if (!(pfd.revents & POLLOUT)) { return false; }

      result = 0;
      break;
    }
  }

  if (result != 0 || !Running.load()) { return false; }

  // restore original blocking behavior
  if (fcntl(fd, F_SETFL, flags) < 0) { return false; }

  return true;
}

// establish and initialize outbound peer connection
bool P2PServer::DialPeer(const string& ip, uint16_t port) {
  // check for running
  if (!Running.load()) { return false; }

  string address = ip + ":" + to_string(port);

  // reject self-connections
  if (address == MyAddress) { return false; }

  // treat existing connection as successful dial attempt
  if (IsConnected(address)) { return true; }

  // create TCP socket
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) { return false; }

  // establish connection with timeout
  if (!ConnectWithTimeout(fd, ip, port)) {
    close(fd);
    return false;
  }

  // register socket as outbound connection
  if (!AddPeer(fd, address, true)) {
    close(fd);
    return false;
  }

  AddKnownPeer(address);
  Events.Add("p2p outbound peer " + address);

  // request peer's blockchain and advertise known peers
  if (!SendFrame(fd, MakeFrame(MessageType::GetBlocks, "")) ||
      !SendFrame(fd, MakeFrame(MessageType::PeerList, PeerListPayload()))) {
    ClosePeer(fd);
    return false;
  }

  // hand off managed connection handler
  if (!StartConnectionHandler(fd)) {
    ClosePeer(fd);
    return false;
  }

  return true;
}

// announce newly appended block to all connected peers
void P2PServer::BroadcastNewBlock(const Block& block) {
  BroadcastFrame(MakeFrame(MessageType::NewBlock, SerializeBlock(block)));
}

// request full blockchain from all connected peers
void P2PServer::BroadcastMissingBlocksRequest() {
  BroadcastFrame(MakeFrame(MessageType::GetBlocks, ""));
}

// locate the connection before transmitting
bool P2PServer::SendFrame(int fd, const string& frame) {
  auto peer = FindPeer(fd);

  if (!peer) { return false; }

  return SendFrame(peer, frame);
}

// transmit complete frame with per-connection sync and timeout
bool P2PServer::SendFrame(const shared_ptr<PeerConnection>& peer, const string& frame) {
  // prevent concurrent transmissions from interleaving frame contents
  lock_guard<mutex> lock(peer->SendMutex);

  if (peer->Closed || !Running.load()) { return false; }

  size_t totalSent = 0;

  // max connection attempt duration
  auto deadline = chrono::steady_clock::now() + chrono::seconds(3);

  // invalidate the connection on transmission failure
  auto fail = [&]() {
    shutdown(peer->Fd, SHUT_RDWR);
    peer->Closed = true;
    return false;
  };

  // continue transmitting until full frame submitted
  while (totalSent < frame.size()) {
    if (!Running.load()) { return fail(); }
    if (chrono::steady_clock::now() >= deadline) { return fail(); }

    // use non-blocking sends without changing socket behavior
    ssize_t n = send(
        peer->Fd,
        frame.data() + totalSent,
        frame.size() - totalSent,
        MSG_DONTWAIT);

    // track transmission progress, including partial writes
    if (n > 0) {
      totalSent += static_cast<size_t>(n);
      continue;
    }

    // no progress
    if (n == 0) { return fail(); }

    // interrupted system call
    if (errno == EINTR) { continue; }

    // socket temporarily unavailable
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      pollfd pfd{};
      pfd.fd = peer->Fd;
      pfd.events = POLLOUT;

      // limit polling interval
      int ready = poll(&pfd, 1, 100);

      if (ready < 0) {
        if (errno == EINTR) { continue; }
        return fail();
      }

      // stop on socket errors, hangups, or invalid descriptors
      if (ready > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) { 
        return fail();
      }

      continue;
    }

    // unrecoverable transmission error
    return fail();
  }

  return true;
}

// announce new block to every connected peer
void P2PServer::BroadcastFrame(const string& frame) {
  vector<shared_ptr<PeerConnection>> peers;

  // snapshot active connections
  {
    lock_guard<mutex> lock(PeersMutex);
    peers.reserve(Peers.size());

    for (const auto& [fd, peer] : Peers) {
      peers.push_back(peer);
    }
  }

  // transmit without holding PeersMutex
  for (const auto& peer : peers) {
    SendFrame(peer, frame);
  }
}

// register new connection only while server is running
bool P2PServer::AddPeer(int fd, const string& addr, bool outbound) {
  lock_guard<mutex> lock(PeersMutex);

  // prevent socket registration after shutdown begins
  if (!Running.load()) { return false; }

  return Peers.emplace(fd, make_shared<PeerConnection>(fd, addr, outbound)).second;
}

// retrieve registered connected by socket descriptor
shared_ptr<P2PServer::PeerConnection> P2PServer::FindPeer(int fd) {
  lock_guard<mutex> lock(PeersMutex);

  auto it = Peers.find(fd);

  if (it == Peers.end()) { return nullptr; }

  // preserve connection object's lifetime outside registry lock
  return it->second;
}

// drop finished connection
void P2PServer::RemovePeer(int fd) {
  // remove connect from active peer registry
  {
    lock_guard<mutex> lock(PeersMutex);
    Peers.erase(fd);
  }

  // remove associated advertised listening address
  {
    lock_guard<mutex> lock(FdToRealAddressMutex);
    FdToRealAddress.erase(fd);
  }
}

// resolve human-readable identifier for peer connection
string P2PServer::PeerName(int fd) {
  // prefer advertised address "ip:port" over "ip"
  {
    lock_guard<mutex> lock(FdToRealAddressMutex);
    auto it = FdToRealAddress.find(fd);
    if (it != FdToRealAddress.end()) return it->second;
  }
  // fallback
  lock_guard<mutex> lock(PeersMutex);
  auto it = Peers.find(fd);
  if (it == Peers.end()) return "fd " + to_string(fd);
  return it->second->Address;
}

// create and register a connection handler thread
bool P2PServer::StartConnectionHandler(int fd) {
  lock_guard<mutex> lock(WorkerThreadsMutex);

  // do not create new workers during shutdown
  if (!Running.load()) { return false; }

  // retain thread so it can be joined during shutdown
  WorkerThreads.emplace_back([this, fd] { HandleConnection(fd); });

  return true;
}

// create and register a peer discovery thread
bool P2PServer::StartDiscoveryDial(const string& ip, uint16_t port) {
  lock_guard<mutex> lock(DiscoveryThreadsMutex);

  // do not create discovery threads during shutdown
  if (!Running.load()) { return false; }

  // perform outbound connection attempt in a background thread
  DiscoveryThreads.emplace_back([this, ip, port] { DialPeer(ip, port); });

  return true;
}

// receive and process incoming frames for individual peer connection
void P2PServer::HandleConnection(int fd) {
  string buffer;
  char chunk[4096];
  vector<Block> pendingBlocks; // accumulated Block frames for curr connection

  // read loop: runs until peer disconnects or the server stops
  while (Running.load()) {
    ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
    if (n <= 0) break;  // at 0, closed, at < 0, error

    // accumulate incoming bytes until complete frames available
    buffer.append(chunk, static_cast<size_t>(n));

    // extract newline-terminated frames from the buffer
    size_t pos; // to hold index of delimiter
    while ((pos = buffer.find('\n')) != string::npos) { // find delimiter and store in pos
      string frame = buffer.substr(0, pos); // extracted frame is data up to delimiter
      buffer.erase(0, pos + 1); // clear buffer
 
      // skip blanks ie double newline
      if (!frame.empty()) ProcessFrame(fd, frame, pendingBlocks);
    }
  }

  // close connection
  string name = PeerName(fd);
  ClosePeer(fd);
  Events.Add("p2p peer disconnected (" + name + ")");
}

// interpret incoming protocol frame and dispatch its message type
void P2PServer::ProcessFrame(int fd, const string& frame, vector<Block>& pendingBlocks) {
  try {
    // exit on empty
    if (frame.empty()) return;

    // Payload layout
    MessageType type = static_cast<MessageType>(frame[0]);
    string payload = frame.substr(1);

    switch (type) {
      // peer push block to us
      case MessageType::NewBlock: {
        Block block = DeserializeBlock(payload);
        if (Chain.TryAddExternalBlock(block)) {
          auto snapshot = Chain.Snapshot();

          Events.Add("p2p accepted block " + to_string(block.GetIndex())
              + " (chain now: " + to_string(snapshot.size()) + " blocks, tip "
              + snapshot.back().GetHash().substr(0, 16) + "...)");
        }

        break;
      }
      // peer request our chain
      case MessageType::GetBlocks: {
        auto snapshot = Chain.Snapshot();

        for (const auto& block : snapshot) {
          if (!SendFrame(fd, MakeFrame(MessageType::Block, SerializeBlock(block)))) {
            return;
          }
        }

        SendFrame(fd, MakeFrame(MessageType::BlocksEnd, ""));

        break;
      }
      // peer send us one block in response to our request
      case MessageType::Block: {
        Block block = DeserializeBlock(payload);
        pendingBlocks.push_back(block);
        break;
      }
      // peer finished sending chain. decide whether to adopt
      case MessageType::BlocksEnd: {
        auto peerChain = std::move(pendingBlocks);
        pendingBlocks.clear();

        // validate peer chain. invalid chain is never adopted.
        auto result = Blockchain::ValidateChain(peerChain);
        if (!result.valid) {
          Events.Add("p2p rejected chain from " + PeerName(fd)
               + ": block #" + to_string(result.failedIndex)
               + " failed: " + result.reason);
          break;
        }

        // validate local chain
        auto local = Chain.Snapshot();
        auto localResult = Blockchain::ValidateChain(local);
        if(!localResult.valid) {
          Events.Add("p2p local chain invalid (block #" + to_string(localResult.failedIndex)
               + ": " + localResult.reason + "). adopting peer chain from " + PeerName(fd));
          if (Chain.ReplaceChain(std::move(peerChain))) {
            Events.Add("p2p adopted chain from " + PeerName(fd)
                 + ": now " + to_string(Chain.Snapshot().size()) + " blocks");
          }
          break;
        }

        // both valid. adopt longest chain
        // peer shorter
        if (peerChain.size() < local.size()) { break; }
        // tie in length
        if (peerChain.size() == local.size()) {
          // same length + same tip. already fully synced, done.
          if (peerChain.back().GetHash() == local.back().GetHash()) { break; }

          // same length + different tip
          Events.Add("p2p tie (" + to_string(local.size()) + " blocks each, different tips) from "
               + PeerName(fd) + ". keeping local");
          break;
        }
        // locate point of fork
        size_t forkPoint = 0;
        while (forkPoint < local.size() &&
               forkPoint < peerChain.size() &&
               local[forkPoint].GetHash() == peerChain[forkPoint].GetHash())
        { ++forkPoint; }
        // peer longer
        for (size_t i = forkPoint; i < local.size(); ++i) {
          Events.Add("p2p orphaning local block #" + to_string(local[i].GetIndex()));
        }
        if (Chain.ReplaceChain(std::move(peerChain))) {
          Events.Add("p2p adopted chain from " + PeerName(fd)
               + ": now " + to_string(Chain.Snapshot().size()) + " blocks");
        }
        break;
      }
      case MessageType::PeerList: {
        if (payload.empty()) { break; }

        size_t start = 0;   // to track location
        bool first = true;  // first token is self address

        // split on ','. Each token is "ip:port"
        while (start < payload.size()) {
          size_t comma = payload.find(',', start);
          string addr = payload.substr(start,
              comma == string::npos ? string::npos : comma - start);
          start = (comma == string::npos) ? payload.size() : comma + 1;


          // first entry is sender's advertised identity
          if (first) {
            first = false;

            if (!RegisterPeerIdentity(fd, addr)) { return; }

            AddKnownPeer(addr);
            continue;
          }

          // skip self in subsequent gossip entries
          if (addr == MyAddress)   { continue; }

          // gossip target. skip if already connected, else record and dial in background
          if (IsConnected(addr))   { continue; }
          if (!AddKnownPeer(addr)) { continue; }

          // dial the new peer
          auto colon = addr.rfind(':');
          if (colon == string::npos) continue;
          try {
            string ip = addr.substr(0, colon);
            uint16_t port = static_cast<uint16_t>(stoul(addr.substr(colon + 1)));

            // dial discovered peer using managed thread
            if (StartDiscoveryDial(ip, port)) {
              Events.Add("p2p discovered peer " + addr + "; dialing");
            }
          }
          catch (const exception&) {
            // skip
          }

        }
        break;
      }
      // unknown message type byte
      default:
        Events.Add("p2p unknown message type byte: " + string(1, frame[0]));
        break;
    }
  }
  catch (const exception& e) {
    Events.Add("p2p dropped malformed frame from " + PeerName(fd) + ": " + e.what()); }
}

// snapshot of connected peers
vector<pair<int, string>> P2PServer::PeerList() {
  // snapshot fds under the lock then resolve name outside
  vector<int> fds;

  {
    lock_guard<mutex> lock(PeersMutex);
    fds.reserve(Peers.size());

    for (const auto& [fd, addr] : Peers) {
      fds.push_back(fd);
    }
  }

  vector<pair<int, string>> out;
  set<string> seen;
 
  // resolve peer identities without holding registry lock
  for (int fd : fds) {
    string name = PeerName(fd);

    // suppress duplicate peer names
    if (seen.insert(name).second) { out.push_back({fd, name}); }
  }

  return out;
}

// serialize known peer addresses for network discovery
string P2PServer::KnownPeersPayload() {
  lock_guard<mutex> lock(KnownPeersMutex);
  string out;
 
  // separate advertised addresses with commas
  for (const auto& addr : KnownPeers) {
    if (!out.empty()) { out += ','; }
    out += addr;
  }

  return out;
}

// record previously unknown peer address
bool P2PServer::AddKnownPeer(const string& addr) {
  lock_guard<mutex> lock(KnownPeersMutex);

  if (KnownPeers.count(addr))   { return false; } // already known
  if (KnownPeers.size() >= 16)  { return false; } // cap

  KnownPeers.insert(addr);

  return true;
}

// check whether registered connection matches peer address
bool P2PServer::IsConnected(const string& addr) {
  // protect both registries during peer identity comparison
  scoped_lock lock(PeersMutex, FdToRealAddressMutex);

  for (const auto& [fd, peer] : Peers) {
    auto it = FdToRealAddress.find(fd);

    // prefer advertised listening address
    if (it != FdToRealAddress.end()) {
      if (it->second == addr) { return true; }
    }
    // fall back
    else if (peer->Address == addr) { return true; }
  }

  return false;
}

// construct peer discovery payload beginning with local identity
string P2PServer::PeerListPayload() {
  string payload = MyAddress;
  string known = KnownPeersPayload();

  // append known addresses after sender's listening address
  if (!known.empty()) { payload += "," + known; }

  return payload;
}

// disable communication without releasing descriptor
void P2PServer::ShutdownPeer(const shared_ptr<PeerConnection>& peer) {
  lock_guard<mutex> lock(peer->SendMutex);

  // prevent repeated shutdown operations and further transmissions
  if (!peer->Closed) {
    shutdown(peer->Fd, SHUT_RDWR);
    peer->Closed = true;
  }
}

// remove connection and release its socket
void P2PServer::ClosePeer(int fd) {
  auto peer = FindPeer(fd);

  if (!peer) { return; }

  {
    // prevent transmissions during final socket cleanup
    lock_guard<mutex> lock(peer->SendMutex);

    // disable communication if shutdown has no already occured
    if (!peer->Closed) {
      shutdown(peer->Fd, SHUT_RDWR);
      peer->Closed = true;
    }

    // remove registry entries before releasing descriptor
    RemovePeer(fd);
    close(fd);
  }
}

// register advertised identity and resolve duplicates
bool P2PServer::RegisterPeerIdentity(int fd, const string& addr) {
  // serialize identity registration and duplicate selection
  lock_guard<mutex> identityLock(PeerIdentityMutex);

  auto current = FindPeer(fd);

  if (!current || !Running.load()) { return false; }

  // reject connections advertising own identity
  if (addr == MyAddress) {
    ShutdownPeer(current);
    return false;
  }


  // register identity and snapshot matching connections
  vector<shared_ptr<PeerConnection>> matches;
  {
    scoped_lock lock(PeersMutex, FdToRealAddressMutex);
    FdToRealAddress[fd] = addr;

    for (const auto& [otherFd, peer] : Peers) {
      auto it = FdToRealAddress.find(otherFd);

      if (it != FdToRealAddress.end() && it->second == addr) {
        matches.push_back(peer);
      }
    }
  }

  // determine preferred connection direction
  bool preferOutbound = MyAddress < addr;

  // select a usable connection
  shared_ptr<PeerConnection> winner;
  for (const auto& peer : matches) {
    lock_guard<mutex> lock(peer->SendMutex);

    if (peer->Closed) { continue; }

    bool candidatePreferred = peer->Outbound == preferOutbound;
    bool winnerNotPreferred = winner && winner->Outbound != preferOutbound;
    if (!winner || (candidatePreferred && winnerNotPreferred)) {
      winner = peer;
    }
  }

  // no usable connection remains
  if (!winner) { return false; }

  // close redundant connections of opposite direction
  for (const auto& peer : matches) {
    if (peer != winner && peer->Outbound != winner->Outbound) {
      ShutdownPeer(peer);
    }
  }

  // allow processing to continue for connections in retained direction
  return current == winner || current->Outbound == winner->Outbound;
}
