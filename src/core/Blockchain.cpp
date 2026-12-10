#include "Blockchain.h"
#include "ChainStore.h"

#include <cstdlib>
#include <iostream>
#include <utility>

using namespace std;

namespace {
  // construct deterministic genesis block shared by all nodes
  Block MakeGenesis() {
    Block genesis(0, "Genesis Block");
    genesis.SetTime(1787529600); // First day of capstone class
    genesis.SetNonce(0);
    genesis.prevHash = "";
    genesis.SetHash(genesis.CalculateHash());
    return genesis;
  }
}

// cache genesis so chain validation does not have to recalculate
const Block& trueGenesis() {
  static const Block g = MakeGenesis();
  return g;
}

// load a peristed blockchain or initialize a new chain
Blockchain::Blockchain(const std::string& chainFilePath) : ChainFilePath(chainFilePath) {
  // try loading chain from file first
  try {
    Chain = chainstore::LoadFromFile(ChainFilePath);
  }
  catch (const std::exception& e) {
    std::cerr << "fatal: cannot load chain file.\n" << e.what() << "\n";
    std::exit(1);
  }

  // create chain and store
  if (Chain.empty()) {
    Chain.push_back(MakeGenesis());

    try {
      chainstore::SaveToFile(ChainFilePath, Chain);
    }
    catch (const std::exception& e) {
      std::cerr << "fatal: cannot save chain file.\n" << e.what() << "\n";
      std::exit(1);
    }
  }
}

// mine, append, and persist a new local block
void Blockchain::AddBlock(Block newBlock) {
  std::lock_guard<std::mutex> lock(ChainMutex);

  // link new block to current chain tip before mining
  newBlock.prevHash = GetLastBlock().GetHash();
  newBlock.MineBlock(DIFFICULTY);

  Chain.push_back(newBlock);
  PersistLocked();
}

// return consistent copy without exposing shared chain state
std::vector<Block> Blockchain::Snapshot() const {
    std::lock_guard<std::mutex> lock(ChainMutex);

    return Chain;
}

// validate and append a block received from a peer
bool Blockchain::TryAddExternalBlock(const Block& block) {
    std::lock_guard<std::mutex> lock(ChainMutex);

    // reject duplicates or stale blocks
    if (block.GetIndex() <= Chain.back().GetIndex()) return false;

    // reject blocks that don't link to our tip
    if (block.GetIndex() != Chain.back().GetIndex() + 1) return false;
    if (block.prevHash != Chain.back().GetHash()) return false;

    // verify advertised hash matches the block's contents
    if (block.CalculateHash() != block.GetHash()) return false;

    // verify difficulty
    if (block.GetHash().substr(0, DIFFICULTY) != std::string(DIFFICULTY, '0')) return false;

    Chain.push_back(block);
    PersistLocked();

    return true;
}

// return current chain tip. caller must hold ChainMutex
Block Blockchain::GetLastBlock() const {
  return Chain.back();
}

// persist current chain. caller must hold ChainMutex
void Blockchain::PersistLocked() {
  try {
    chainstore::SaveToFile(ChainFilePath, Chain);
  }
  catch (const std::exception& e) {
    std::cerr << "warning: failed to persist chain: " << e.what() << "\n";
  }
}

// validate supplied blockchain and report first detected failure
ValidateResult Blockchain::ValidateChain(const std::vector<Block>& chain) {
  // valid chain ust contain a genesis block
  if (chain.empty()) {
    return { false, 0, "empty chain" };
  }

  // compare store genesis hash against correct genesis hash
  if (chain[0].GetHash() != trueGenesis().GetHash()) {
    return {false, 0, "genesis mismatch"};
  }

  // validate each block against predecessor
  for (size_t i = 1; i < chain.size(); ++i) {
    const Block& cur = chain[i];
    const Block& prev = chain[i-1];

    // check duplicate or out of order
    if (cur.GetIndex() != prev.GetIndex() + 1) {
      return {false, i, "index gap"};
    }

    // previous block mismatch
    if (cur.prevHash != prev.GetHash()) {
      return {false, i, "prevHash mismatch"};
    }

    // recomputed to check current mismatch
    if (cur.CalculateHash() != cur.GetHash()) {
      return {false, i, "hash mismatch"};
    }

    // verify difficulty
    if (cur.GetHash().substr(0, DIFFICULTY) != std::string(DIFFICULTY, '0')) {
      return {false, i, "insufficient PoW"};
    }
  }

  return {true, 0, ""};
}

// replace and persist chain. caller is responsible for validation
bool Blockchain::ReplaceChain(std::vector<Block> newChain) {
  if (newChain.empty()) return false;

  std::lock_guard<std::mutex> lock(ChainMutex);

  Chain = std::move(newChain);
  PersistLocked();

  return true;
}
