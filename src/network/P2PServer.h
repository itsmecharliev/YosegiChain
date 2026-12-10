#ifndef NETWORK_P2P_SERVER_H
#define NETWORK_P2P_SERVER_H

#include <atomic> // Control race conditions
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include <map>  // mapping fd -> ip:port
#include <set>
#include <thread>
#include <memory>
#include "../core/Block.h"
#include "../core/Blockchain.h"
#include "../core/EventLog.h"

class P2PServer {
  public:
    P2PServer(Blockchain& chain, EventLog& events, uint16_t listenPort, const std::string& myIp);
    ~P2PServer(); // destructor

    void Start();
    void Stop();

    // for peer reachability in main
    bool DialPeer(const std::string& ip, uint16_t port);

    void BroadcastNewBlock(const Block& block);
    void BroadcastMissingBlocksRequest();

    // snapshot of connected peers
    std::vector<std::pair<int, std::string>> PeerList();

    bool AddKnownPeer(const std::string& addr);

  private:
    Blockchain& Chain;
    EventLog & Events;
    uint16_t ListenPort;
    std::string MyAddress;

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

    // network ring gossip
    std::set<std::string> KnownPeers;
    std::mutex KnownPeersMutex;
    std::string PeerListPayload();

    void ListenLoop();
    void HandleConnection(int fd);
    bool StartConnectionHandler(int fd);
    bool StartDiscoveryDial(const std::string& ip, uint16_t port);
    void BroadcastFrame(const std::string& frame);
    bool AddPeer(int fd, const std::string& addr, bool outbound);
    void RemovePeer(int fd);
    std::string PeerName(int fd);
    std::mutex PeerIdentityMutex;
    std::string KnownPeersPayload();
    bool IsConnected(const std::string& addr);
    bool ConnectWithTimeout(int fd, const std::string& ip, uint16_t port);
    bool RegisterPeerIdentity(int fd, const std::string& addr);
    void ProcessFrame(int fd, const std::string& frame, std::vector<Block>& pendingBlocks);

    std::shared_ptr<PeerConnection> FindPeer(int fd);
    bool SendFrame(int fd, const std::string& frame);
    bool SendFrame(const std::shared_ptr<PeerConnection>& peer, const std::string& frame);
    void ShutdownPeer(const std::shared_ptr<PeerConnection>& peer);
    void ClosePeer(int fd);
};

#endif
