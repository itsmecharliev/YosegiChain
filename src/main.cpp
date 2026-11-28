#include "./core/Blockchain.h"
#include "./network/P2PServer.h"
#include "./core/ChainStore.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <cstring>
#include <stdexcept>
#include <cctype>
#include <fstream>

using namespace std;

// prototypes
static uint16_t ParsePort(const char* s);
static void MineOne(Blockchain& chain, P2PServer& p2p);
static void PrintChain(const vector<Block> & chain, bool detailed);
static void ExportChain(const vector<Block>& chain, uint16_t port);
static void DoView(Blockchain& chain, const string& input);
static void DoSync(P2PServer& p2p);
static void DoPeers(P2PServer& p2p);
static void DoInfo(Blockchain& chain, P2PServer& p2p, const string& myIp, uint16_t myPort);
static void DoExport(Blockchain& chain, uint16_t myPort);
static void DoCheck(Blockchain& chain);
static void DoReload(Blockchain& chain, const string& chainPath);

int main(int argc, char** argv) {
  if (argc != 5) {
    cerr << "Usage: " << argv[0]
         << " <your_ip> <your_port> <peer_ip> <peer_port>\n"
         << "Example (Laptop A): " << argv[0] << " 192.168.1.10 6001 192.168.1.11 6002\n"
         << "Example (Laptop B): " << argv[0] << " 192.168.1.11 6002 192.168.1.10 6001\n";
    return 1;
  }

  string myIp = argv[1];
  uint16_t myPort;
  string peerIp = argv[3];
  uint16_t peerPort;

  try {
    myPort = ParsePort(argv[2]);
    peerPort = ParsePort(argv[4]);
  }
  catch (const exception& e) {
    cerr << "error: " << e.what() << "\n";
    return 1;
  }
  (void)myIp;

  std::string chainPath = "chain_" + std::to_string(myPort) + ".ndjson";
  Blockchain chain(chainPath);

  P2PServer p2p(chain, myPort);
  p2p.Start();

  // Retry connecting to the seed peer until it's reachable.
  // On startup, one laptop may bind its listener before the other,
  thread dialer([&p2p, peerIp, peerPort] {
    bool connected = false;
    while (!connected) {
      connected = p2p.DialPeer(peerIp, peerPort);
      if (!connected) this_thread::sleep_for(chrono::seconds(2));
    }
  });
  dialer.detach();

  // Simple CLI mining loop for the demo.
  /*
  string input;
  while (true) {
    cout << "\nPress ENTER to mine a block ('q' to quit): ";
    if (!getline(cin, input)) break;
    if (input == "q") break;

    // update local blockchain
    auto snapshot = chain.Snapshot();
    uint32_t nextIndex = snapshot.empty() ? 1 : snapshot.back().GetIndex() + 1;

    Block block(nextIndex, "Block " + to_string(nextIndex) + " Data");
    chain.AddBlock(block);

    Block tip = chain.Snapshot().back();
    p2p.BroadcastNewBlock(tip);

    cout << "[node] mined block " << nextIndex << endl;
    cout << "this Hash: " << tip.GetHash().substr(0, 16) << "..." << endl;
    cout << "prevHash:  " << tip.prevHash.substr(0, 16) << "..." << endl;
  }
  */

  string input;
  while (true) {
    cout << "\n"
         << "[M]ine [V]iew [S]ync [P]eers [I]nfo "
         << "[E]xport [C]heck [R]eload [Q]uit" << endl;
    if (!getline(cin, input)) break;
    if (input == "q") break;

    // store user decision
    char c = static_cast<char>(tolower(static_cast<unsigned char>(input[0])));
 
    switch (c) {
      case 'm': 
        MineOne(chain, p2p);
        break;
      case 'v': 
        DoView(chain, input);
        break;
      case 's':
        DoSync(p2p);
        break;
      case 'p':
        DoPeers(p2p);
        break;
      case'i':
        DoInfo(chain, p2p, myIp, myPort);
        break;
      case 'e':
        DoExport(chain, myPort);
        break;
      case 'c':
        DoCheck(chain);
        break;
      case 'r':
        DoReload(chain, chainPath);
        break;
      case 'q':
        p2p.Stop();
        return 0;
      default:
        cout << "unknown command: " << input << "\n";
        break;
    }
  }


  p2p.Stop();
  return 0;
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

// [M]ine: mine one block
static void MineOne(Blockchain& chain, P2PServer& p2p) {
  // update local blockchain
  auto snapshot = chain.Snapshot();
  uint32_t nextIndex = snapshot.empty() ? 1 : snapshot.back().GetIndex() + 1;

  Block block(nextIndex, "Block " + to_string(nextIndex) + " Data");
  chain.AddBlock(block);

  Block tip = chain.Snapshot().back();
  p2p.BroadcastNewBlock(tip);

  cout << "[node] mined block " << nextIndex << endl;
  cout << "this Hash: " << tip.GetHash().substr(0, 16) << "..." << endl;
  cout << "prevHash:  " << tip.prevHash.substr(0, 16) << "..." << endl;

}

// [P]eers: prints the chain
static void PrintChain(const vector<Block> & chain, bool detailed) {
  if (chain.empty()) {
    cout << "chain is empty" << endl;
    return;
  }

  if (!detailed) {
    cout << "chain (" << chain.size() << " blocks):" << endl;
    for (const auto& b : chain) {
      cout << " #" << b.GetIndex()
           << " hash " << b.GetHash().substr(0, 16) << "..."
           << " prev " << b.prevHash.substr(0, 16) << "..."
           << " data \"" << b.GetData() << "\"\n";
    }
  }
  else {
    for (const auto& b : chain) {
      cout << "block #" << b.GetIndex() << ":" << endl
           << " time:     " << b.GetTime() << endl
           << " nonce:    " << b.GetNonce() << endl
           << " prevHash: " << b.prevHash << endl
           << " data:       " << b.GetData() << endl
           << " hash:     " << b.GetHash() << endl;
    }
  }
}

// Write human-readable dump to export_<port>_<ts>.txt
static void ExportChain(const vector<Block>& chain, uint16_t port) {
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
  cout << "[export] wrote " << chain.size() << " blocks to " << filename << endl;
}


// '[V]iew': compact chain, '[V] <n>': detailed block n
static void DoView(Blockchain& chain, const string& input) {
  string rest = input.size() > 1 ? input.substr(1) : "";
  size_t start = rest.find_first_not_of(" \t");

  if (start == string::npos) {
    PrintChain(chain.Snapshot(), false);
    return;
  }

  try {
    int n = stoi(rest.substr(start));
    auto snap = chain.Snapshot();
    bool found = false;
    for (const auto& b : snap) {
      if (b.GetIndex() == static_cast<uint32_t>(n)) {
        PrintChain({b}, true);
        found = true;
        break;
      }
    }
    if (!found) cout << "no block #" << n << endl;
  }
  catch (const std::exception&) {
    cout << "usage: v <block_number>" << endl;
  }
}

// [S]ync: ask all peers for their chains
static void DoSync(P2PServer& p2p) {
  p2p.BroadcastMissingBlocksRequest();
  cout << "[node] requested chains from all peers" << endl;
}

// [P]eers: list connected peers
static void DoPeers(P2PServer& p2p) {
  auto peers = p2p.PeerList();

  if (peers.empty()) {
    cout << "no peers connected" << endl;
    return;
  }

  cout << "peers (" << peers.size() << "):" << endl;

  for (const auto& [fd, addr] : peers) {
    cout << " " << addr << " (fd " << fd << ")" << endl;
  }
}

// [I]nfo: node identity + chain summary
static void DoInfo(Blockchain& chain, P2PServer& p2p, const string& myIp, uint16_t myPort) {
  auto snap = chain.Snapshot();

  cout << "my address: " << myIp << ":" << myPort << endl;
  cout << "chain length: " << snap.size() << " blocks" << endl;

  if (!snap.empty()) { cout << "tip hash: " << snap.back().GetHash() << endl; }
 
  cout << "peers: " << p2p.PeerList().size() << endl;
}

// [E]xport: human-readable dump wrapper for ExportChain
static void DoExport(Blockchain& chain, uint16_t myPort) {
  ExportChain(chain.Snapshot(), myPort);
}

// [C]heck: validate the in-memory chain
static void DoCheck(Blockchain& chain) {
  auto result = Blockchain::ValidateChain(chain.Snapshot());
  if (result.valid) {
    cout << "[check] chain OK (" << chain.Snapshot().size() << " blocks)" << endl;
  }
  else {
    cout << "[check] chain INVALID at block #" << result.failedIndex << ": " << result.reason << endl;
  }
}

static void DoReload(Blockchain& chain, const string& chainPath) {
  try {
    auto fresh = chainstore::LoadFromFile(chainPath);
    auto result = Blockchain::ValidateChain(fresh);

    if (result.valid) {
      chain.ReplaceChain(std::move(fresh));
      cout << "[reload] loaded " << chain.Snapshot().size()
           << " blocks from disk, validated OK" << endl;
    }
    else {
      cout << "[reload] loaded chain INVALID at block #"
           << result.failedIndex << ": " << result.reason << endl;
    }
  }
  catch (const std::exception& e) {
    cout << "[reload] failed: " << e.what() << endl;
  }
}
