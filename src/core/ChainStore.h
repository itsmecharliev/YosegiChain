#ifndef CORE_CHAIN_STORE_H
#define CORE_CHAIN_STORE_H

#include <string>
#include <vector>
#include "Block.h"

// Blockchain persistence using NDJSON
namespace chainstore {
  // Load blocks from NDJSON file
  std::vector<Block> LoadFromFile(const std::string& path);

  // persist blockchain using temporary-file replacement
  void SaveToFile(const std::string& path, const std::vector<Block>& chain);
}

#endif
