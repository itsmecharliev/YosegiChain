#ifndef NETWORK_PROTOCOL_H
#define NETWORK_PROTOCOL_H

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <exception>
#include <sstream>
#include <stdexcept>
#include <string>

#include "../core/Block.h"

/*
 * Frame Format:
 * <message type byte><payload>\n
 *
 * Payload is pipe-delimited fields.
 * Frames are newline-terminated so the receiver can split.
 */


/*
 * Message types:
 * 'G' - GetBlocks: Request peer's full blockchain.
 * 'B' - Block: Transmit one block during chain sync
 * 'N' - NewBlock: Announces appended block and append block if valid.
 * 'E' - BlocksEnd: Terminate a block stream
 * 'P' - PeerList: comma-separated ip:port addresses
 */
enum class MessageType : uint8_t {
  GetBlocks = 'G',
  Block = 'B',
  NewBlock = 'N',
  BlocksEnd = 'E',
  PeerList = 'P'
};

/*
 * Block Payload Layout:
 * index - Block height within chain
 * time - Unix timestamp
 * nonce - PoW counter
 * prevHash - Hash of preceding block
 * data - Block payload
 * hash - Stored SHA-256 hash
 */

// serialize block into the network payload format
inline std::string SerializeBlock(const Block& block) {
  std::ostringstream oss;

  oss <<  block.GetIndex()  <<  '|'
      <<  block.GetTime()   <<  '|'
      <<  block.GetNonce()  <<  '|'
      <<  block.prevHash    <<  '|'
      <<  block.GetData()   <<  '|'
      <<  block.GetHash();

  return oss.str();
}

// deserialize a network payload into a block object
inline Block DeserializeBlock(const std::string& payload) {
  std::istringstream iss(payload);
  std::string token;
  Block block;

  // capture and return token
  auto nextField = [&](const char* name) -> std::string {

    // reject payloads with missing fields
    if (!std::getline(iss, token, '|')) {
      throw std::runtime_error(std::string("DeserializeBlock: missing field '") + name + "'");
    }

    return token;
  };

  // parse unsigned 64-bit int
  auto parseU64 = [](const std::string& s, const char* name) -> uint64_t {
    try {
      size_t pos = 0;
      uint64_t v = std::stoull(s, &pos);

      // reject unexpected characters after numeric value
      if (pos != s.size()) {
        throw std::runtime_error(std::string("DeserializeBlock: ") + name + " has trailing characters: '" + s + "'");
      }

      return v;
    }
    catch (const std::exception& e) {
      // throw again to avoid double wrap
      if (std::string(e.what()).find("DeserializeBlock") != std::string::npos) {
        throw;
      }
      // wrap for error detail
      throw std::runtime_error(std::string("DeserializeBlock: ") + name + " is not a number: '" + s + "'");
    }
  };

  // parse signed 64-bit int
  auto parseInt64 = [](const std::string& s, const char* name) -> int64_t {
    try {
      size_t pos = 0;
      int64_t v = std::stoll(s, &pos);

      // reject unexpected characters after numeric value
      if (pos != s.size()) {
        throw std::runtime_error(std::string("DeserializeBlock: ") + name + " has trailing characters: '" + s + "'");
      }

      return v;
    }
    catch (const std::exception& e) {
      // throw again to avoid double wrap
      if (std::string(e.what()).find("DeserializeBlock") != std::string::npos) {
        throw;
      }
      // wrap for error detail
      throw std::runtime_error(std::string("DeserializeBlock: ") + name + " is not a number: '" + s + "'");
    }
  };

  // read fields in same order as SerializeBlock
  block.SetIndex(static_cast<uint32_t>(parseU64(nextField("index"), "index")));
  block.SetTime(static_cast<time_t>(parseInt64(nextField("time"), "time")));
  block.SetNonce(parseInt64(nextField("nonce"), "nonce"));
  block.prevHash = nextField("prevHash");
  block.SetData(nextField("data"));
  block.SetHash(nextField("hash"));

  return block;
}

// construct newline-terminated application-layer message
inline std::string MakeFrame(MessageType type, const std::string& payload) {
  std::string frame;

  // prepares room for: message type + payload + end of frame
  frame.reserve(payload.size() + 2);

  frame.push_back(static_cast<char>(type)); // message type
  frame.append(payload);                    // payload
  frame.push_back('\n');                    // end of frame

  return frame;
}

#endif
