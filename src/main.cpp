#include "./core/Blockchain.h"
#include "./network/P2PServer.h"
#include "./core/ChainStore.h"
#include "./core/EventLog.h"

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
static void MineOne(Blockchain& chain, P2PServer& p2p, EventLog& events);
//static void PrintChain(const vector<Block> & chain, bool detailed);
static void ExportChain(const vector<Block>& chain, uint16_t port, EventLog& events);
static void DoView(Blockchain& chain, const string& input, EventLog& events);
static void DoSync(P2PServer& p2p, EventLog& events);
static void DoPeers(P2PServer& p2p, EventLog& events);
static void DoInfo(Blockchain& chain, P2PServer& p2p, const string& myIp, uint16_t myPort, EventLog& events);
static void DoExport(Blockchain& chain, uint16_t myPort, EventLog& events);
static void DoCheck(Blockchain& chain, EventLog& events);
static void DoReload(Blockchain& chain, const string& chainPath, EventLog& events);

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

  EventLog events; // log events. default: 20 entries, EchoToStdout = true
  P2PServer p2p(chain, events, myPort);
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
        MineOne(chain, p2p, events);
        break;
      case 'v': 
        DoView(chain, input, events);
        break;
      case 's':
        DoSync(p2p, events);
        break;
      case 'p':
        DoPeers(p2p, events);
        break;
      case'i':
        DoInfo(chain, p2p, myIp, myPort, events);
        break;
      case 'e':
        DoExport(chain, myPort, events);
        break;
      case 'c':
        DoCheck(chain, events);
        break;
      case 'r':
        DoReload(chain, chainPath, events);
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
static void MineOne(Blockchain& chain, P2PServer& p2p, EventLog& events) {
  // update local blockchain
  auto snapshot = chain.Snapshot();
  uint32_t nextIndex = snapshot.empty() ? 1 : snapshot.back().GetIndex() + 1;

  Block block(nextIndex, "Block " + to_string(nextIndex) + " Data");
  chain.AddBlock(block);

  Block tip = chain.Snapshot().back();
  p2p.BroadcastNewBlock(tip);

  //cout << "[node] mined block " << nextIndex << endl;
  //cout << "this Hash: " << tip.GetHash().substr(0, 16) << "..." << endl;
  //cout << "prevHash:  " << tip.prevHash.substr(0, 16) << "..." << endl;

  events.Add("[node] mined block " + to_string(nextIndex) + "\n"
  + "this Hash: " + tip.GetHash().substr(0, 16) + "...\n"
  + "prevHash:  " + tip.prevHash.substr(0, 16) + "...\n");
}

/*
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
*/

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
  //cout << "[export] wrote " << chain.size() << " blocks to " << filename << endl;
  events.Add("[export] wrote " + to_string(chain.size()) + " blocks to " + filename);
}


// '[V]iew': compact chain, '[V] <n>': detailed block n
static void DoView(Blockchain& chain, const string& input, EventLog& events) {
  string rest = input.size() > 1 ? input.substr(1) : "";
  size_t start = rest.find_first_not_of(" \t");

  if (start == string::npos) {
    //PrintChain(chain.Snapshot(), false);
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
        //PrintChain({b}, true);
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
    //if (!found) cout << "no block #" << n << endl;
    if (!found) events.Add("no block #" + to_string(n));
  }
  catch (const std::exception&) {
    //cout << "usage: v <block_number>" << endl;
    events.Add("usage: v <block_number>");
  }
}

// [S]ync: ask all peers for their chains
static void DoSync(P2PServer& p2p, EventLog& events) {
  p2p.BroadcastMissingBlocksRequest();
  //cout << "[node] requested chains from all peers" << endl;
  events.Add("[node] requested chains from all peers");
}

// [P]eers: list connected peers
static void DoPeers(P2PServer& p2p, EventLog& events) {
  auto peers = p2p.PeerList();

  if (peers.empty()) {
    //cout << "no peers connected" << endl;
    events.Add("no peers connected");
    return;
  }

  //cout << "peers (" << peers.size() << "):" << endl;
  events.Add("peers (" + to_string(peers.size()) + "):");

  for (const auto& [fd, addr] : peers) {
    //cout << " " << addr << " (fd " << fd << ")" << endl;
    events.Add(" " + addr + " (fd " + to_string(fd) + ")");
  }
}

// [I]nfo: node identity + chain summary
static void DoInfo(Blockchain& chain, P2PServer& p2p, const string& myIp, uint16_t myPort, EventLog& events) {
  auto snap = chain.Snapshot();

  //cout << "my address: " << myIp << ":" << myPort << endl;
  //cout << "chain length: " << snap.size() << " blocks" << endl;
  events.Add("my address: " + myIp + ":" + to_string(myPort));
  events.Add("chain length: " + to_string(snap.size()) + " blocks");

  //if (!snap.empty()) { cout << "tip hash: " << snap.back().GetHash() << endl; }
  if (!snap.empty()) { events.Add("tip hash: " + snap.back().GetHash()); }
 
  //cout << "peers: " << p2p.PeerList().size() << endl;
  events.Add("peers: " + to_string(p2p.PeerList().size()));
}

// [E]xport: human-readable dump wrapper for ExportChain
static void DoExport(Blockchain& chain, uint16_t myPort, EventLog& events) {
  ExportChain(chain.Snapshot(), myPort, events);
}

// [C]heck: validate the in-memory chain
static void DoCheck(Blockchain& chain, EventLog& events) {
  auto snap = chain.Snapshot();
  auto result = Blockchain::ValidateChain(chain.Snapshot());

  if (result.valid) {
    //cout << "[check] chain OK (" << chain.Snapshot().size() << " blocks)" << endl;
    events.Add("[check] chain OK (" + to_string(snap.size()) + " blocks)");
  }
  else {
    //cout << "[check] chain INVALID at block #" << result.failedIndex << ": " << result.reason << endl;
    events.Add("[check] chain INVALID at block #" + to_string(result.failedIndex) + ": " + result.reason);
  }
}

static void DoReload(Blockchain& chain, const string& chainPath, EventLog& events) {
  try {
    auto fresh = chainstore::LoadFromFile(chainPath);
    auto result = Blockchain::ValidateChain(fresh);

    if (result.valid) {
      chain.ReplaceChain(std::move(fresh));
      //cout << "[reload] loaded " << chain.Snapshot().size()
      //     << " blocks from disk, validated OK" << endl;
      events.Add("[reload] loaded " + to_string(chain.Snapshot().size())
          + " blocks from disk, validated OK");
    }
    else {
      //cout << "[reload] loaded chain INVALID at block #"
      //     << result.failedIndex << ": " << result.reason << endl;
      events.Add("[reload] loaded chain INVALID at block #"
          + to_string(result.failedIndex) + ": " + result.reason);
    }
  }
  catch (const std::exception& e) {
    //cout << "[reload] failed: " << e.what() << endl;
    events.Add("[reload] failed: " + string(e.what()));
  }
}
