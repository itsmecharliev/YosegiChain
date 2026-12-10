#include "./core/Blockchain.h"
#include "./network/P2PServer.h"
#include "./core/ChainStore.h"
#include "./core/EventLog.h"
#include "./ui/Dashboard.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <cstring>
#include <stdexcept>
#include <cctype>
#include <fstream>
#include <vector>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <csignal>

using namespace std;

// prototypes
static uint16_t ParsePort(const char* s);
static int RunPlainMenu(Blockchain&, P2PServer&, EventLog&, const std::string&, uint16_t, const std::string&);
static void MineOne(Blockchain& chain, P2PServer& p2p, EventLog& events);
static void ExportChain(const vector<Block>& chain, uint16_t port, EventLog& events);
static void DoView(Blockchain& chain, const string& input, EventLog& events);
static void DoSync(P2PServer& p2p, EventLog& events);
static void DoPeers(P2PServer& p2p, EventLog& events);
static void DoInfo(Blockchain& chain, P2PServer& p2p, const string& myIp, uint16_t myPort, EventLog& events);
static void DoExport(Blockchain& chain, uint16_t myPort, EventLog& events);
static void DoCheck(Blockchain& chain, const string& chainPath, EventLog& events);
static void DoReload(Blockchain& chain, const string& chainPath, EventLog& events);

int main(int argc, char** argv) {
  // prevent broken socket writes from terminating node
  signal(SIGPIPE, SIG_IGN);

  // look for ncurses flag
  bool useNcurses = false;
  vector<string> args;
  args.push_back(argv[0]);
  for (int i = 1; i < argc; ++i) {
    string a = argv[i];
    if (a == "-nc") { useNcurses = true; }
    else { args.push_back(a); }
  }

  // verify proper arguments
  if (args.size() != 5) {
    cerr << "Usage: " << argv[0]
         << " [-nc] <your_ip> <your_port> <peer_ip> <peer_port>\n"
         << "  -nc: use ncurses dashboard (default: plain menu)\n"
         << "Example (Laptop A): " << argv[0] << " 192.168.1.10 6001 192.168.1.11 6002\n"
         << "Example (Laptop B): " << argv[0] << " -nc 192.168.1.11 6002 192.168.1.10 6001\n";

    return 1;
  }

  string myIp = args[1];
  uint16_t myPort;
  string peerIp = args[3];
  uint16_t peerPort;

  try {
    myPort = ParsePort(args[2].c_str());
    peerPort = ParsePort(args[4].c_str());
  }
  catch (const exception& e) {
    cerr << "error: " << e.what() << "\n";
    return 1;
  }

  string chainPath = "chain_" + to_string(myPort) + ".ndjson";
  Blockchain chain(chainPath);

  EventLog events; // log events. default: 20 entries, EchoToStdout = true
  P2PServer p2p(chain, events, myPort, myIp);
  p2p.AddKnownPeer(peerIp + ":" + to_string(peerPort));
  p2p.Start();

  // startup dialer cancellation
  atomic<bool> stopDialer{false};
  mutex dialerMutex;
  condition_variable dialerCv;

  thread dialer([&p2p, &stopDialer, &dialerMutex, &dialerCv, peerIp, peerPort] {
    while (!stopDialer.load()) {
      bool connected = p2p.DialPeer(peerIp, peerPort);
      if (connected) { break; }

      // wait before retrying, unless shutdown is requested
      unique_lock<mutex> lock(dialerMutex);
      dialerCv.wait_for(lock, chrono::seconds(2), [&] {return stopDialer.load(); });
    }
  });

  int rc;

  if (useNcurses) {
    rc = RunNcursesDashboard(chain, p2p, events, myIp, myPort, chainPath);
  }
  else {
    rc = RunPlainMenu(chain, p2p, events, myIp, myPort, chainPath);
  }

  // request startup dialer termination
  {
    lock_guard<mutex> lock(dialerMutex);
    stopDialer.store(true);
  }

  // wakeup sleeping dialer
  dialerCv.notify_all();

  // wait for startup dialer to terminate
  if (dialer.joinable()) { dialer.join(); }

  p2p.Stop();
  return rc;
}

// helper to deal with improper characters in arguments
static uint16_t ParsePort(const char* s) {
  size_t pos = 0;
  unsigned long v;
  try {
    v = stoul(s, &pos);
  }
  catch (const out_of_range&) { throw runtime_error(string("too large: '") + s + "'"); }
  catch (const exception&) { throw runtime_error(string("not a number: '") + s + "'"); }

  if (pos != strlen(s)) throw runtime_error(string("trailing characters: '") + s + "'");
  if (v == 0 || v > 65535) throw runtime_error(string("out of range (1-65535): '") + s + "'");

  return static_cast<uint16_t>(v);
}

static int RunPlainMenu(Blockchain& chain, P2PServer& p2p, EventLog& events,
                        const string& myIp, uint16_t myPort, const string& chainPath) {
  string input;

  while (true) {
    cout << "\n[M]ine [V]iew [S]ync [P]eers [I]nfo "
         << "[E]xport [C]heck [R]eload [Q]uit\n> ";

    if (!getline(cin, input)) break;
    if (input.empty()) continue;

    char c = static_cast<char>(tolower(static_cast<unsigned char>(input[0])));
    switch (c) {
      case 'm': MineOne(chain, p2p, events); break;
      case 'v': DoView(chain, input, events); break;
      case 's': DoSync(p2p, events); break;
      case 'p': DoPeers(p2p, events); break;
      case 'i': DoInfo(chain, p2p, myIp, myPort, events); break;
      case 'e': DoExport(chain, myPort, events); break;
      case 'c': DoCheck(chain, chainPath, events); break;
      case 'r': DoReload(chain, chainPath, events); break;
      case 'q': return 0;
      default:  events.Add("unknown command: " + input); break;
    }
  }

  return 0;
}

// [M]ine: mine one block
static void MineOne(Blockchain& chain, P2PServer& p2p, EventLog& events) {
  // update local blockchain
  auto snapshot = chain.Snapshot();
  uint32_t nextIndex = snapshot.empty() ? 1 : snapshot.back().GetIndex() + 1;

  Block block(nextIndex, "Block " + to_string(nextIndex) + " Data");
  chain.AddBlock(block);

  Block tip = chain.Snapshot().back();
  p2p.BroadcastNewBlock(tip);

  events.Add("[node] mined block " + to_string(nextIndex) + "\n"
  + "this Hash: " + tip.GetHash().substr(0, 16) + "...\n"
  + "prevHash:  " + tip.prevHash.substr(0, 16) + "...\n");
}

// Write human-readable dump to export_<port>_<ts>.txt
static void ExportChain(const vector<Block>& chain, uint16_t port, EventLog& events) {
  auto now = chrono::system_clock::now();
  auto ts = chrono::system_clock::to_time_t(now);
  string filename = "export_" + to_string(port) + "_" + to_string(ts) + ".txt";

  ofstream out(filename);
  if (!out) {
    cout << "[export] cannot open " << filename << " for writing" << endl;
    return;
  }

  out << "chain export for port " << port << endl
      << "blocks: " << chain.size() << endl << endl;
  for (const auto& b : chain) {
    out << "block #" << b.GetIndex() << endl
        << " time:     " << b.GetTime() << endl
        << " nonce:    " << b.GetNonce() << endl
        << " prevHash: " << b.prevHash << endl
        << " data:     \"" << b.GetData() << "\"" << endl
        << " hash:     " << b.GetHash() << endl << endl;
  }
  out.close();
  events.Add("[export] wrote " + to_string(chain.size()) + " blocks to " + filename);
}

// '[V]iew': compact chain, '[V] <n>': detailed block n
static void DoView(Blockchain& chain, const string& input, EventLog& events) {
  string rest = input.size() > 1 ? input.substr(1) : "";
  size_t start = rest.find_first_not_of(" \t");

  if (start == string::npos) {
    auto snap = chain.Snapshot();
    events.Add("chain (" + to_string(snap.size()) + " blocks):");

    for (const auto& b : snap) {
      events.Add("block #" + to_string(b.GetIndex())
          + " hash " + b.GetHash().substr(0, 16) + "...\n"
          + " prev " + b.prevHash.substr(0, 16) + "...\n"
          + " data \"" + b.GetData() + "\"");
    }

    return;
  }

  try {
    int n = stoi(rest.substr(start));
    auto snap = chain.Snapshot();
    bool found = false;
    for (const auto& b : snap) {
      if (b.GetIndex() == static_cast<uint32_t>(n)) {
        events.Add("block #" + to_string(b.GetIndex())
            + " time " + to_string(b.GetTime())
            + " nonce " + to_string(b.GetNonce())
            + " prevHash " + b.prevHash
            + " data \"" + b.GetData() + "\""
            + " hash " + b.GetHash());
        found = true;
        break;
      }
    }
    if (!found) events.Add("no block #" + to_string(n));
  }
  catch (const exception&) {
    events.Add("usage: v <block_number>");
  }
}

// [S]ync: ask all peers for their chains
static void DoSync(P2PServer& p2p, EventLog& events) {
  p2p.BroadcastMissingBlocksRequest();
  events.Add("[node] requested chains from all peers");
}

// [P]eers: list connected peers
static void DoPeers(P2PServer& p2p, EventLog& events) {
  auto peers = p2p.PeerList();

  if (peers.empty()) {
    events.Add("no peers connected");
    return;
  }

  events.Add("peers (" + to_string(peers.size()) + "):");

  for (const auto& [fd, addr] : peers) {
    events.Add(" " + addr + " (fd " + to_string(fd) + ")");
  }
}

// [I]nfo: node identity + chain summary
static void DoInfo(Blockchain& chain, P2PServer& p2p, const string& myIp, uint16_t myPort, EventLog& events) {
  auto snap = chain.Snapshot();

  events.Add("my address: " + myIp + ":" + to_string(myPort));
  events.Add("chain length: " + to_string(snap.size()) + " blocks");

  if (!snap.empty()) { events.Add("tip hash: " + snap.back().GetHash()); }
 
  events.Add("peers: " + to_string(p2p.PeerList().size()));
}

// [E]xport: human-readable dump wrapper for ExportChain
static void DoExport(Blockchain& chain, uint16_t myPort, EventLog& events) {
  ExportChain(chain.Snapshot(), myPort, events);
}

// [C]heck: validate the in-memory chain
static void DoCheck(Blockchain& chain, const string& chainPath, EventLog& events) {
  // check chain in memory
  auto mem = chain.Snapshot();
  auto memResult = Blockchain::ValidateChain(mem);
  if (memResult.valid) {
    events.Add("[check] chain in memory OK (" + to_string(mem.size()) + " blocks)");
  }
  else {
    events.Add("[check] chain in memory INVALID at block #" + to_string(memResult.failedIndex) + ": " + memResult.reason);
  }

  // check chain in disk
  try {
    auto disk = chainstore::LoadFromFile(chainPath);
    auto diskResult = Blockchain::ValidateChain(disk);
    if (diskResult.valid) {
      events.Add("[check] chain in disk OK(" + to_string(disk.size()) + " blocks)");
    }
    else {
      events.Add("[check] chain in disk INVALID at block #" + to_string(diskResult.failedIndex)
          + ": " + diskResult.reason);
    }
  }
  catch (const exception& e) {
    events.Add("[check] chain in disk unreadable: " + string(e.what()));
  }
}

static void DoReload(Blockchain& chain, const string& chainPath, EventLog& events) {
  try {
    auto fresh = chainstore::LoadFromFile(chainPath);
    auto result = Blockchain::ValidateChain(fresh);

    if (result.valid) {
      chain.ReplaceChain(std::move(fresh));
      events.Add("[reload] loaded " + to_string(chain.Snapshot().size())
          + " blocks from disk, validated OK");
    }
    else {
      events.Add("[reload] chain in disk INVALID at block #"
          + to_string(result.failedIndex) + ": " + result.reason
          + "; keeping chain in memory");
    }
  }
  catch (const std::exception& e) {
    events.Add("[reload] failed: " + string(e.what()));
  }
}
