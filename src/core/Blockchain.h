#ifndef TEST_CHAIN_BLOCKCHAIN_H
#define TEST_CHAIN_BLOCKCHAIN_H

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "Block.h"

// Results of chain validation and tamper detection
struct ValidateResult {
  bool valid = true;
  size_t failedIndex = 0;
  std::string reason;
};

class Blockchain {
  public:
    // Desired Blockchain difficulty
    static constexpr uint32_t DIFFICULTY = 3;

    // Load existing chain or initialize new chain
    explicit Blockchain(const std::string& chainFilePath);

    // Mine and append a new local block
    void AddBlock(Block newBlock);

    // Validate and append a block received from a peer
    bool TryAddExternalBlock(const Block& block);

    // Thread-safe copy of current blockchain
    std::vector<Block> Snapshot() const;

    // Validate block ordering, hash integrity, and PoW
    static ValidateResult ValidateChain(const std::vector<Block>& chain);

    // Replace current chain with supplied chain
    bool ReplaceChain(std::vector<Block> newChain);

  private:
    std::string ChainFilePath;  // Path to persistent chain storage
    std::vector<Block> Chain;   // Chain of Blocks

    // Protect shared blockchain state from concurrent access
    mutable std::mutex ChainMutex;

    // Caller holds ChainMutex
    Block GetLastBlock() const;
    void PersistLocked();
};

#endif
