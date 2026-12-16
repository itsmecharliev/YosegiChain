# CSCI 490 Capstone: Yosegi Chain
A minimal Proof-of-Work blockchain implemented in C++17.
The program has peer-to-peer networking, persistent storage, fork resolution, and an ncurses dashboard.

This capstone project is designed to demonstrate: distributed consensus, network protocol design, concurrent systems in C++, and terminal UI development.

#### Why the name?
The name is based on yosegi-zaiku, a Japanese mosaic woodwork technique developed in Hakone, Japan during the Edo period. The technique utilizes the natural colors of various trees to create complex patterns.

## Features
- **Proof-of-Work Mining** - SHA-256, fixed difficulty (3 leading zeros)
- **Persistent Storage** - NDJSON, atomic file replacement
- **P2P Networking** - TCP, custom frame protocol, bidirectional sync
- **Fork Resolution** - longest-valid-chain, validate-before-adopt, orphan logging
- **Tamper Detection** - full chain validation, per-block failure reporting
- **Interactive Menu** - plain terminal UI with 9 actions
- **Optional nCurses Dashboard** - live panes for chain, peers, events

## Quick Start
This program supports both macOS and Linux. The applicated was developed on macOS but tested on both live Linux systems and live macOS systems.

#### Requirements:
C++17 Compiler, POSIX (macOS/Linux), ncurses development library

#### Dependencies required:
`g++`, `make`, `libncurses-dev`

#### To make:
Make sure your current directory is inside the 'src/' folder.
```cd src/```

#### Makefile
Make sure you have the 'make' dependency.
Run ```make```

#### One liner compile without 'make':
```
g++ -std=c++17 -pthread -lncurses -O2 -Wall -Wextra main.cpp core/*.cpp cryptography/*.cpp network/*.cpp ui/*.cpp -o TestChain
```

#### Arguments:
```[-nc] <your_ip> <your_port> <peer_ip> <peer_port>```

#### nCurses
To use nCurses dashboard, include the optional flag ```-nc```

#### How to run 2 nodes:
(These are example IPs)\
Node A: ```./TestChain -nc 127.0.0.1 6001 127.0.0.1 6002```\
Node B: ```./TestChain -nc 127.0.0.1 6002 127.0.0.1 6001```

#### How to run 4 nodes:
(These are example IPs)\
Node A: ```./TestChain -nc 127.0.0.1 6001 127.0.0.1 6002```\
Node B: ```./TestChain -nc 127.0.0.1 6002 127.0.0.1 6003```\
Node C: ```./TestChain -nc 127.0.0.1 6003 127.0.0.1 6004```\
Node D: ```./TestChain -nc 127.0.0.1 6004 127.0.0.1 6001```

Each node starts with one seed peer. Peer gossip allows nodes to discover and connect to additional nodes. To see the peers in the plain menu, use `p`. The nCurses dashboard automatically displays connected peers in the peers pane.

#### Plain menu (default)
| Key | Action |
|-----|--------|
| `[M]ine`   | Mine one block, broadcast to peers |
| `[V]iew`   | Compact chain listing; `v <n>` for block n details |
| `[S]ync`   | Request full chains from all peers |
| `[P]eers`  | List connected peers (fd, address) |
| `[I]nfo`   | Node address, chain length, tip hash, peer count |
| `[E]xport` | Write human-readable dump to `export_<port>_<ts>.txt` |
| `[C]heck`  | Validate in-memory chain + on-disk chain |
| `[R]eload` | Re-read from disk; replace memory if valid |
| `[Q]uit`   | Stop P2P, exit |

#### nCurses dashboard
- Live header: address, chain length, tip, memory/disk status
- Peers pane with color-coded addresses
- Recent-blocks pane
- Events pane
- 2fps refresh (500ms `getch` timeout)

## File layout
```bash
src/
├── Makefile
├── main.cpp
├── core
│   ├── Block.cpp
│   ├── Block.h
│   ├── Blockchain.cpp
│   ├── Blockchain.h
│   ├── ChainStore.cpp
│   ├── ChainStore.h
│   ├── EventLog.cpp
│   └── EventLog.h
├── cryptography
│   ├── LICENSE.txt
│   ├── sha256.cpp
│   └── sha256.h
├── network
│   ├── P2PServer.cpp
│   ├── P2PServer.h
│   ├── Protocol.h
│   └── README.md
└── ui
    ├── Dashboard.cpp
    └── Dashboard.h
```

## Design Choices
#### Hardcoded Genesis block
For demo purposes, having a fixed genesis allowed better tamper detection and fork resolution demonstrations. Bitcoin also has a hardcoded genesis block.
#### NDJSON for Persistence and `|`-delimited wire
NDJSON made it easy to parse and implement atomic writes. The choice in delimitation characters was for a character that does not easily conflict with other characters I write (i.e. `:` for ports and so on).
#### Validation before length comparison
I chose to adopt a valid chain first and foremost. There is a case where a valid short chain is compared to a long invalid chain, in that case we keep the valid chain. Due to that, I chose to just prioritize validation before length comparison.
#### Ties keeping local chain
Upon pondering, I realized that a block takes a large amount of time to mine in production-grade blockchains. That means, we can easily keep local chain until a node presents a longer valid chain. A single additional block being mined that results in another tie is unlikely due to set difficulty in production-grade blockchains.
#### Atomic writes
This helps deal with the risk of crashes mid-write. The initial thought was due to my development setup. As I primarily tested with emulated VMs(developed on ARM with testing on X86_64), I wanted to improve the reliability of persistant storage.
#### EventLog instead of `cout`
The default menu is the interactive terminal menu. To simplify the output storing, I have it pushed to an EventLog that can be accessed by both the plain menu and nCurses dashboard.

## Project Structure and Timeline
1. **Learning** - Tutorial by Dave Nash and further research into Blockchain to understand how things work.
2. **Basic blockchain structure** - Build blockchain structure of blocks and chains.
3. **Small application** - Build own basic single mining node application where chain only exists during application runtime.
4. **Two Node Network Mining** - Build p2p network where the in-memory chain can be mined by 2 nodes.
5. **Persistence** - NDJSON, atomic writes, genesis hardcoded to start of semester
6. **Validation / Tamper Detection** - `ValidateChain`, `BlocksEnd` protocol, malformed-frame handling
7. **Fork Resolution** - validate-before-adopt, orphan logging, tie handling
8. **Interactive terminal menu** - 9 actions, plain UI
9. **Peer Gossip** - `PeerList` message, ring topology, auto-mesh
10. **nCurses Dashboard** - nCurses UI, both modes share `EventLog`
11. **Testing & Documentation** - README, Physical network switch with multiple laptop testing

## Learning Project and Limitations
This was done as a **learning project** for my Undergraduate Senior Capstone project. This is not a production-grade blockchain software.

Known Limitations:
- **Fixed difficulty** - YosegiChain has no retargeting. Bitcoin retargets every certain number of blocks.
- **No transaction pool, wallets, or signatures** - YosegiChain carries strings, not transactions.
- **No peer authentication** - Any TCP peer can connect within the accessible network and send frames. There are no restrictions as this was purely made for demonstration.

The goal is to demonstrate the *mechanics* (PoW, validation, fork choice, gossip, persistence) in readable, from-scratch C++. This is not meant to be production-grade.

## Potential Future Work
1. Atomic blockchain adoption - prevent race conditions during concurrent chain validation and adoption to maintain blockchain consistency
2. Protocol resource limits - restrict network message sizes and resource consumption to protect nodes against malicious peer activity

## License
MIT

## Acknowledgements
- The initial creation of this code started off as a tutorial by Dave Nash
in his [BUILD A BLOCKCHAIN WITH C++](https://davenash.com/2017/10/build-a-blockchain-with-c/) tutorial.
- [SHA-256 implementation:](https://www.zedwood.com/article/cpp-sha256-function) Imported from zedwood.
- Bitcoin's genesis block design as inspiration for hardcoded genesis
