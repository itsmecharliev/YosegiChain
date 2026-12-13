#include "Dashboard.h"
#include "../core/ChainStore.h"

// C++ standard library
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

// Terminal Interface
#include <ncurses.h>

using namespace std;

// Internal dashboard rendering helpers
namespace {
  // draw pane borders
  void DrawPaneBorder(int top, int left, int width, int height, const string& title) {
    // ensure sufficient space for complete border
    if (height < 2 || width < 2) return;

    // top border + pane title
    mvaddch(top, left, ACS_ULCORNER);
    mvhline(top, left + 1, ACS_HLINE, width - 2);
    mvaddch(top, left + width - 1, ACS_URCORNER);
    if (!title.empty()) { mvprintw(top, left + 2, " %s ", title.c_str()); }

    // side borders
    for (int y = top + 1; y < top + height - 1; ++y) {
      mvaddch(y, left, ACS_VLINE);
      mvaddch(y, left + width - 1, ACS_VLINE);
    }

    // bottom border
    mvaddch(top + height - 1, left, ACS_LLCORNER);
    mvhline(top + height - 1, left + 1, ACS_HLINE, width - 2);
    mvaddch(top + height - 1, left + width - 1, ACS_LRCORNER);
  }

  // pad or truncate text to fit within available pane width
  string FitToWidth(const string& s, int width) {
    // return emtpy string when no display space available
    if (width <= 0) { return ""; }

    // pad shorter strings to requested width
    if (static_cast<int>(s.size()) <= width) { return s + string(width - s.size(), ' '); }

    // truncate when insufficient room for an ellipsis
    if (width <= 3) { return s.substr(0, width); }

    // reserve 3 characters to indicate truncated content
    return s.substr(0, width - 3) + "...";
  }

  // convert multi-line event messages into single-line dashboard entries
  string FlattenForDisplay(const string& s) {
    string out = s;
    replace(out.begin(), out.end(), '\n', ' ');

    return out;
  }
} // end of anonymous namespace

// drawing functions

// draw header pane: node identity, chain summary, blockchain integrity status
static void DrawHeader(int top, int left, int width,
                       Blockchain& chain, const string& chainPath,
                       const string& myIp, uint16_t myPort) {
  auto snap = chain.Snapshot();

  // display node's advertised listening address
  mvprintw(top + 1, left + 1, "address: %s:%u", myIp.c_str(), myPort);

  // right-align
  string chainStr = "chain: " + to_string(snap.size()) + " blocks";

  int chainCol = left + width - static_cast<int>(chainStr.size()) - 2;

  // maintain minimum separation from node address
  if (chainCol > left + 40) { mvprintw(top + 1, chainCol, "%s", chainStr.c_str()); }
  else { mvprintw(top + 1, left + 40, "%s", chainStr.c_str()); }

  // display abbreviated hash of current chain tip
  string tip = snap.empty() ? "(empty)" : snap.back().GetHash().substr(0, 32) + "...";
  mvprintw(top + 2, left + 1, "tip:     %s", tip.c_str());

  // validate and display in-memory chain status
  auto memResult = Blockchain::ValidateChain(snap);
  if (memResult.valid) {
    attron(COLOR_PAIR(1));
    mvprintw(top + 3, left + 1, "memory:  OK");
    attroff(COLOR_PAIR(1));
  }
  else {
    attron(COLOR_PAIR(2));
    mvprintw(top + 3, left + 1, "memory:  INVALID at block #%zu: %s",
             memResult.failedIndex, memResult.reason.c_str());
    attroff(COLOR_PAIR(2));
  }

  // display on-disk chain status
  try {
    auto diskChain = chainstore::LoadFromFile(chainPath);
    auto diskResult = Blockchain::ValidateChain(diskChain);

    if (diskResult.valid) {
      attron(COLOR_PAIR(1));
      mvprintw(top + 4, left + 1, "disk:  OK (%zu blocks)", diskChain.size());
      attroff(COLOR_PAIR(1));
    }
    else {
      attron(COLOR_PAIR(2));
      mvprintw(top + 4, left + 1, "disk:  INVALID at block #%zu: %s",
               diskResult.failedIndex, diskResult.reason.c_str());
      attroff(COLOR_PAIR(2));
    }
  }
  catch (const std::exception&) {
      attron(COLOR_PAIR(2));
      mvprintw(top + 4, left + 1, "disk:  (unreadable)");
      attroff(COLOR_PAIR(2));
  }
}

// display registered peer connections
static void DrawPeers(int top, int left, int width, int height, P2PServer& p2p) {
  auto peers = p2p.PeerList();

  if (peers.empty()) {
    mvprintw(top + 1, left + 2, "(no peers connected)");
    return;
  }

  // exclude top and bottom borders from available rows
  int maxRows = height - 2;
  int shown = 0;

  for (const auto& [fd, addr] : peers) {
    // stop when pane reaches display capacity
    if (shown >= maxRows) break;

    int row = top + 1 + shown;

    // prevent rendering over bottom border
    if (row >= top + height - 1) break;

    // limit address width to leave space for descriptor
    attron(COLOR_PAIR(4));
    mvprintw(row, left + 2, "%.*s", width - 20, addr.c_str());
    attroff(COLOR_PAIR(4));
    mvprintw(row, left + width - 12, "(fd %d)", fd);
    ++shown;
  }
}

// Draws the recent-blocks pane
static void DrawBlocks(int top, int left, int width, int height,
                       Blockchain& chain) {
  auto snap = chain.Snapshot();

  if (snap.empty()) {
    mvprintw(top + 1, left + 2, "(empty chain)");
    return;
  }

  // determine number of rows available inside pane
  int maxRows = height - 2;
  int shown = 0;
  int snapSize = static_cast<int>(snap.size());

  // traverse blockchain backward to display newest blocks first
  for (int i = snapSize - 1; i >= 0 && shown < maxRows; --i, ++shown) {
    int row = top + 1 + shown;

    // prevent rendering over bottom border
    if (row >= top + height - 1) break;

    const auto& b = snap[i];

    // construct compact block summary
    string line = "#" + to_string(b.GetIndex())
                + " " + b.GetHash().substr(0, 16) + "..."
                + " \"" + b.GetData() + "\"";

    // fit summary within pane's interior width
    mvprintw(row, left + 2, "%s", FitToWidth(line, width - 4).c_str());
  }
}

// Draw events pane: newest first, one line per event
static void DrawEvents(int top, int left, int width, int height, EventLog& events) {
  auto log = events.Snapshot();

  if (log.empty()) {
    mvprintw(top + 1, left + 2, "(no events yet)");
    return;
  }

  // determine number of rows available inside pane
  int maxRows = height - 2;
  int shown = 0;
  int logSize = static_cast<int>(log.size());

  // traverse retained events backward to display newest first
  for (int i = logSize - 1; i >= 0 && shown < maxRows; --i, ++shown) {
    int row = top + 1 + shown;

    // prevent rendering of bottom border
    if (row >= top + height - 1) break;

    // conver multi-line events into single-line display entries
    string line = FlattenForDisplay(log[i]);

    //fit event within pane's interior width
    mvprintw(row, left + 2, "%s", FitToWidth(line, width - 4).c_str());
  }
}

// Draw bottom menu bar: keyboard commands in highlighted menu bar
static void DrawMenuBar(int row, int width) {
  attron(A_REVERSE); // inverted colors for the menu bar
  mvhline(row, 0, ' ', width); // clear row
  mvprintw(row, 1, "[M]ine [S]ync [C]heck [V]iew [E]xport [R]eload [Q]uit");
  attroff(A_REVERSE);
}

// main dashboard loop
int RunNcursesDashboard(Blockchain& chain,
                        P2PServer& p2p,
                        EventLog& events,
                        const string& myIp,
                        uint16_t myPort,
                        const string& chainPath) {
  // events go to dashboard rather than console
  events.SetEchoToStdout(false);

  // initialize and configure terminal interface
  initscr();
  cbreak();             // process input without waiting for Enter
  noecho();             // dont echo types keys
  keypad(stdscr, TRUE); // enable arrow keys
  curs_set(0);          // hide cursor
  timeout(500);         // getch() returns ERR after 500ms

  // initialize dashboard color pairs
  start_color();
  use_default_colors();          // allow -1 as "default" in init_pair
  init_pair(1, COLOR_GREEN, -1); // valid chain status: OK / adopted
  init_pair(2, COLOR_RED, -1);   // invalid chain status: invalid / rejected
  init_pair(3, COLOR_YELLOW, -1);// warnings: tie / orphan
  init_pair(4, COLOR_CYAN, -1);  // peers: peer addresses

  int rc = 0;

  try {
    while (true) {
      // obtain current terminal dimensions
      int rows, cols;
      getmaxyx(stdscr, rows, cols);

      // clear previous dashboard contents
      erase();

      // determine pane heights based on terminal size and peer count
      int peerCount = static_cast<int>(p2p.PeerList().size());

      // general row distribution
      int headerH = 6;
      int peersH = min(max(3, peerCount + 2), 8);
      int menuRow = rows - 1;

      // blocks and events row distribution
      int panesAvailable = menuRow - headerH - peersH;
      if (panesAvailable < 6) panesAvailable = 6; // small terminal
      int blocksH = panesAvailable * 2 / 5;
      int eventsH = panesAvailable - blocksH;

      // top to bottom of each pane size value
      int headerTop = 0;
      int peersTop = headerTop + headerH;
      int blocksTop = peersTop + peersH;
      int eventsTop = blocksTop + blocksH;

      // header pane
      DrawPaneBorder(headerTop, 0, cols, headerH, "blockchain node");
      DrawHeader(headerTop, 0, cols, chain, chainPath, myIp, myPort);

      // peers pane
      DrawPaneBorder(peersTop, 0, cols, peersH, "peers");
      DrawPeers(peersTop, 0, cols, peersH, p2p);

      // blocks pane
      DrawPaneBorder(blocksTop, 0, cols, blocksH, "recent blocks");
      DrawBlocks(blocksTop, 0, cols, blocksH, chain);

      // events pane
      DrawPaneBorder(eventsTop, 0, cols, eventsH, "events");
      DrawEvents(eventsTop, 0, cols, eventsH, events);

      // menu bar
      DrawMenuBar(menuRow, cols);

      // push to screen
      refresh();

      // wait for a key else timeout
      int ch = getch();
      if (ch == ERR) continue; // timeout: redraw

      int c = tolower(ch);
      switch (c) {
        case 'm': {
                    // determine next block index from current chain
                    auto snap = chain.Snapshot();
                    uint32_t nextIndex = snap.empty() ? 1 : snap.back().GetIndex() + 1;
                    // mine and append new local block
                    Block block(nextIndex, "Block " + to_string(nextIndex) + " Data");
                    chain.AddBlock(block);
                    // announce current chain tip to connected peers
                    Block tip = chain.Snapshot().back();
                    p2p.BroadcastNewBlock(tip);
                    // push event
                    events.Add("[node] mines block " + to_string(nextIndex)
                        + " (hash " + tip.GetHash().substr(0, 16) + "...)");
                    break;
                  }
        case 's': {
                    // request full blockchain from all connected peers
                    p2p.BroadcastMissingBlocksRequest();
                    // push event
                    events.Add("[node] requested chains from all peers");
                    break;
                  }
        case 'c': {
                    // validate a snapshot of in-memory blockchain
                    auto result = Blockchain::ValidateChain(chain.Snapshot());
                    // push event
                    if (result.valid) {
                      events.Add("[check] chain OK ("
                          + to_string(chain.Snapshot().size()) + " blocks)");
                    }
                    else {
                      events.Add("[check] chain INVALID at block #"
                          + to_string(result.failedIndex) + ": " + result.reason);
                    }
                    break;
                  }
        case 'r': {
                    try {
                      // load and validate persisted blockchain before replacing memory
                      auto fresh = chainstore::LoadFromFile(chainPath);
                      auto result = Blockchain::ValidateChain(fresh);
                      // push event
                      if (result.valid) {
                        chain.ReplaceChain(std::move(fresh));
                        events.Add("[reload] loaded " + to_string(chain.Snapshot().size())
                            + " blocks from disk, validated OK");
                      }
                      else {
                        events.Add("[reload] chain in disk INVALID at block #"
                            + to_string(result.failedIndex) + ": " + result.reason
                            + "; keeping chain in memory");
                      }
                    }
                    catch (const exception& e) {
                      events.Add("[reload] failed: " + string(e.what()));
                    }
                    break;
                  }
        case 'v': {
                    // record compact blockchain summary in event log
                    auto snap = chain.Snapshot();
                    // push event
                    events.Add("--- chain (" + to_string(snap.size()) + " blocks) ---");
                    for (const auto& b : snap) {
                      events.Add("  #" + to_string(b.GetIndex())
                        + " " + b.GetHash().substr(0, 16)
                        + " \"" + b.GetData() + "\"");
                    }
                    break;
                  }
        case 'e': {
                    // construct node-specific, timestamped export filename
                    auto now = chrono::system_clock::now();
                    auto ts = chrono::system_clock::to_time_t(now);
                    string filename = "export_" + to_string(myPort) + "_" 
                      + to_string(ts) + ".txt";
                    FILE* f = fopen(filename.c_str(), "w");
                    if (f) {
                      // obtain consistent blockchain snapshot for export
                      auto snap = chain.Snapshot();
                      fprintf(f, "chain export for port %u\nblocks: %zu\n\n"
                          , myPort, snap.size());

                      // write complete fields of each block in readable form
                      for (const auto& b : snap) {
                        fprintf(f, 
                            "block #%u\n"
                            "time:     %ld \n"
                            "nonce:    %lld\n"
                            "prevHash: %s\n"
                            "data:    \"%s\"\n"
                            "hash:     %s\n\n",
                            b.GetIndex(), (long)b.GetTime(), (long long)b.GetNonce(),
                            b.prevHash.c_str(), b.GetData().c_str(), b.GetHash().c_str());
                      }

                      fclose(f);

                      // push event
                      events.Add("[export] wrote " + to_string(snap.size())
                          + " blocks to " + filename);
                    }
                    else {
                      events.Add("[export] cannot open " + filename);
                    }
                    break;
                  }
        case 'q': { goto done; } // exit dashboard loop
        default: break; // ignore unsupported keyboard commands
      }
    }
done:
    ;
  }
  catch (const std::exception& e) {
    // restore terminal before reporting dashboard failure
    endwin();
    fprintf(stderr, "dashboard error: %s\n", e.what());
    rc = 1;

    // restore direct terminal output for subsequent events
    events.SetEchoToStdout(true);

    return rc;
  }

  // restore terminal after normal dashboard termination
  endwin();

  // re-enable direct terminal output
  events.SetEchoToStdout(true);

  return rc;
}
