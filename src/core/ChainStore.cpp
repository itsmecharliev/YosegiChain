#include "ChainStore.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <exception>
#include <sstream>
#include <stdexcept>

using namespace std;

namespace chainstore {

  namespace {
    // encode escape special characters for storage in JSON string
    string JsonEscape(const string& s) {
      string out;
      out.reserve(s.size());

      for (char c : s) {
        switch (c) {
          case'"':  out += "\\\"";  break;
          case'\\': out += "\\\\";  break;
          case'\b': out += "\\b";   break;
          case'\f': out += "\\f";   break;
          case'\n': out += "\\n";   break;
          case'\r': out += "\\r";   break;
          case'\t': out += "\\t";   break;
          default:
            // encode remaining control characters as \u00XX
            if (static_cast<unsigned char>(c) < 0x20) {
              char buf[7];
              snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c) & 0xFF);
              out += buf;
            }
            // no-escape-needed keys, place directly
            else { out += c; }

        }
      }

      return out;
    } // end of JsonEscape

    // decode escaped characters from stored JSON string
    string JsonUnescape(const string& s) {
      string out;
      out.reserve(s.size());

      for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];

        // no-escape-needed keys, copy directly
        if (c != '\\') { out += c; continue; }
        // edge case: deal with random trailing backslash
        if (i + 1 >= s.size()) { throw runtime_error("JsonUnescape: trailing backslash"); }

        // consume the char after escape backslash
        char next = s[++i];
        switch (next) {
          case '"':  out += '"';  break;
          case '\\': out += '\\'; break;
          case 'b':  out += '\b'; break;
          case 'f':  out += '\f'; break;
          case 'n':  out += '\n'; break;
          case 'r':  out += '\r'; break;
          case 't':  out += '\t'; break;
          case 'u': {
            // unicode escape must contain 4 hexadecimal digits
            if (i + 4 >= s.size()) {
              throw runtime_error("JsonUnescape: truncated \\u escape");
            }

            // 4 digits after 'u'
            string hex = s.substr(i + 1, 4);
            for (char h : hex) {
              if (!isxdigit(static_cast<unsigned char>(h))) {
                throw runtime_error("JsonUnescape: non-hex in \\u escape: " + hex);
              }
            }

            // parser only supports single-byte escape values
            unsigned code = static_cast<unsigned>(stoul(hex, nullptr, 16));
            if (code > 0xFF) {
              throw runtime_error("JsonUnescape: \\u escape >0xFF unsupported");
            }

            out += static_cast<char>(code);

            // 4 digit consumption for outer loop
            i += 4;
            break;
          }
          default:
            throw runtime_error(string("JsonUnescape: unknown escape \\") + next);
        }
      }

      return out;
    } // end of JsonUnescape

    // extract field's raw value and advance parsing position
    string NextFieldValue(const string& line, size_t& pos, const string& key) {
      // obtain key
      const string needle = "\"" + key + "\":";

      // address missing field
      size_t k = line.find(needle, pos);
      if (k == string::npos) { throw runtime_error("missing field \"" + key + "\""); }

      size_t v = k + needle.size();

      // string val: scan to closing quotation
      if (v < line.size() && line[v] == '"') {
        size_t start = ++v; // start after opening quotation

        while (v < line.size()) {
          // count 2, one for \ and one for char
          if (line[v] == '\\') { v += 2; continue; }

          // found closing quotation
          if (line[v] == '"') break;

          ++v; // traverse
        }

        // reject unterminated string values
        if (v >= line.size()) { 
          throw runtime_error("unterminated string for field \"" + key + "\"");
        }

        // store key successfully
        string raw = line.substr(start, v - start);

        // reposition pos past closing quotation
        pos = v + 1;

        // caller decides whether to unescape
        return raw;
      }
      // num val: scan to comma or '}'
      else {
        size_t  start = v;

        while (v < line.size() && line[v] != ',' && line[v] != '}') ++v;

        string raw = line.substr(start, v - start);
        pos = v;

        // caller parses as int
        return raw;
      }
    } // end of NextFieldValue

    // deserialize one NDJSON line into a Block object
    Block ParseBlockLine(const string& line) {
      if (line.empty() || line[0] != '{') {
        throw runtime_error("line does not start with '{'");
      }

      size_t pos = 0;
      Block b;

      // read fields in order
      b.SetIndex(static_cast<uint32_t>(stoul(NextFieldValue(line, pos, "index"))));
      b.SetTime(static_cast<time_t>(stol(NextFieldValue(line, pos, "time"))));
      b.SetNonce(stoll(NextFieldValue(line, pos, "nonce")));
      b.prevHash = NextFieldValue(line, pos, "prevHash"); // hex, no escapes
      b.SetData(JsonUnescape(NextFieldValue(line, pos, "data")));
      b.SetHash(NextFieldValue(line, pos, "hash")); // hex, no escapes

      return b;
    } // end of ParseBlockLine

    // serialize Block object as a single JSON line
    string BlockToJsonLine(const Block& b) {
      ostringstream oss;

      oss << "{\"index\":" << b.GetIndex()
          << ",\"time\":" << b.GetTime()
          << ",\"nonce\":" << b.GetNonce()
          << ",\"prevHash\":\"" << JsonEscape(b.prevHash) << "\""
          << ",\"data\":\"" << JsonEscape(b.GetData()) << "\""
          << ",\"hash\":\"" << JsonEscape(b.GetHash()) << "\"}";

      return oss.str();
    } // end of BlockToJsonLine

  } // end of anonymous helper namespace

  // load a Blockchain from an NDJSON file, one block per line
  vector<Block> LoadFromFile(const string& path) {
    ifstream in(path);

    // return empty chain if file cannot be opened
    if (!in) { return {}; }

    vector<Block> chain;
    string line;
    size_t lineNum = 0;

    // deserialize each non-empty line into a block
    while (getline(in, line)) {
      ++lineNum;

      // deal with blank lines
      if (line.empty()) { continue; }

      try {
        chain.push_back(ParseBlockLine(line));
      }
      catch (const exception& e) {
        throw runtime_error("LoadFromFile: " + path + ":" + to_string(lineNum) + ": " + e.what());
      }
    }

    // detect underlying file read errors
    if (in.bad()) {
      throw runtime_error("LoadFromFile: I/O error reading " + path);
    }

    return chain;
  } // end of LoadFromFile

  // persist blockchain using temporary file replacement
  void SaveToFile(const string& path, const vector<Block>& chain) {
    const string tmpPath = path + ".tmp";

    // write complete chain to a temporary file first
    {
      ofstream out(tmpPath, ios::trunc);

      if (!out) {
        throw runtime_error("SaveToFile: cannot open '" + tmpPath + "' for writing");
      }

      // store one JSON object per line
      for (const Block& b : chain) {
        out << BlockToJsonLine(b) << '\n';
      }

      // flush buffered output and check for write errors
      out.flush();

      if (!out) {
        throw runtime_error("SaveToFile: write failed for '" + tmpPath + "'");
      }
    } // close temporary file before rename

    // replace existing chain file after writing completes
    if (rename(tmpPath.c_str(), path.c_str()) != 0) {
      throw runtime_error("SaveToFile: rename '" + tmpPath + "' -> '" + path + "' failed");
    }
  }

} // end of chainstore namespace
