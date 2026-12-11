#ifndef NETWORK_P2P_SERVER_H
#define NETWORK_P2P_SERVER_H

#include <atomic>
#include <cstdint>
#include <map>  // mapping fd -> ip:port
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../core/Block.h"
#include "../core/Blockchain.h"
#include "../core/EventLog.h"

// manage p2p communication and blockchain sync
class P2PServer {
  public:
    P2PServer(Blockchain& chain, EventLog& events, uint16_t listenPort, const std::string& myIp);
    ~P2PServer(); // destructor

    // server lifecycle
    void Start();
    void Stop();

    // establish an outbound peer connection
    bool DialPeer(const std::string& ip, uint16_t port);

    // blockchain communication
    void BroadcastNewBlock(const Block& block);
    void BroadcastMissingBlocksRequest();

    // snapshot of connected peers
    std::vector<std::pair<int, std::string>> PeerList();

    // peer discovery
    bool AddKnownPeer(const std::string& addr);

  private:
    // shared application components
    Blockchain& Chain;
    EventLog & Events;

    // local node identity
    uint16_t ListenPort;
    std::string MyAddress;

    // server lifecycle state
    int ListenFd;
    std::atomic<bool> Running;
    std::thread ListenerThread;

    // connection handler thread management
    std::vector<std::thread> WorkerThreads;
    std::mutex WorkerThreadsMutex;

    // peer discovery thread management
    std::vector<std::thread> DiscoveryThreads;
    std::mutex DiscoveryThreadsMutex;

    // active peer connection state
    struct PeerConnection {
      int Fd;
      std::string Address;
      bool Outbound;

      // serialize transmissions and protect connection state
      std::mutex SendMutex;
      bool Closed = false;

      PeerConnection(int fd, const std::string& addr, bool outbound)
                    : Fd(fd), Address(addr), Outbound(outbound) {}
    };

    // active peer registry
    std::map<int, std::shared_ptr<PeerConnection>> Peers;
    std::mutex PeersMutex;

    // advertised "ip:port"
    std::map<int, std::string> FdToRealAddress;
    std::mutex FdToRealAddressMutex;

    // serialize peer identification and duplicate resolution
    std::mutex PeerIdentityMutex;

    // network ring gossip
    std::set<std::string> KnownPeers;
    std::mutex KnownPeersMutex;

    // connection establishment
    void ListenLoop();
    bool ConnectWithTimeout(int fd, const std::string& ip, uint16_t port);

    // thread creation and management
    bool StartConnectionHandler(int fd);
    bool StartDiscoveryDial(const std::string& ip, uint16_t port);
    void HandleConnection(int fd);

    // frame transmission and processing
    bool SendFrame(int fd, const std::string& frame);
    bool SendFrame(const std::shared_ptr<PeerConnection>& peer, const std::string& frame);
    void BroadcastFrame(const std::string& frame);
    void ProcessFrame(int fd, const std::string& frame, std::vector<Block>& pendingBlocks);

    // active connection registry
    bool AddPeer(int fd, const std::string& addr, bool outbound);
    void RemovePeer(int fd);
    std::shared_ptr<PeerConnection> FindPeer(int fd);

    // peer identification and discovery
    std::string PeerName(int fd);
    std::string KnownPeersPayload();
    std::string PeerListPayload();
    bool IsConnected(const std::string& addr);
    bool RegisterPeerIdentity(int fd, const std::string& addr);

    // coordinated socket shutdown and cleanup
    void ShutdownPeer(const std::shared_ptr<PeerConnection>& peer);
    void ClosePeer(int fd);
};

#endif
