#include "Dashboard.h"
#include "../core/ChainStore.h"

#include <ncurses.h>
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

using namespace std;

// dashboard set for 80x24
namespace {
  // draw pane borders
  void DrawPaneBorder(int top, int left, int width, int height, const string& title) {
    if (height < 2 || width < 2) return; // no room for border

    // top border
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

  // pad or truncate
  string FitToWidth(const string& s, int width) {
    if (width <= 0) { return ""; }
    if (static_cast<int>(s.size()) <= width) { return s + string(width - s.size(), ' '); }
    if (width <= 3) { return s.substr(0, width); }

    return s.substr(0, width - 3) + "...";
  }

  // replace newlines with spaces for multi-line EventLog entry
  string FlattenForDisplay(const string& s) {
    string out = s;
    replace(out.begin(), out.end(), '\n', ' ');

    return out;
  }
} // end of namespace

// drawing functions

// draw header pane
static void DrawHeader(int top, int left, int width,
                       Blockchain& chain, const string& chainPath,
                       const string& myIp, uint16_t myPort) {
  auto snap = chain.Snapshot();

  mvprintw(top + 1, left + 1, "address: %s:%u", myIp.c_str(), myPort);
  // right-align
  string chainStr = "chain: " + to_string(snap.size()) + " blocks";

  int chainCol = left + width - static_cast<int>(chainStr.size()) - 2;
  // deal with overlapping of address on narrow terminals
  if (chainCol > left + 40) { mvprintw(top + 1, chainCol, "%s", chainStr.c_str()); }
  else { mvprintw(top + 1, left + 40, "%s", chainStr.c_str()); }

  string tip = snap.empty() ? "(empty)" : snap.back().GetHash().substr(0, 32) + "...";
  mvprintw(top + 2, left + 1, "tip:     %s", tip.c_str());

  // in-memory chain status
  auto memResult = Blockchain::ValidateChain(snap);
  if (memResult.valid) {
    attron(COLOR_PAIR(1)); // green on
    mvprintw(top + 3, left + 1, "memory:  OK");
    attroff(COLOR_PAIR(1));// green off
  }
  else {
    attron(COLOR_PAIR(2)); // red on
    mvprintw(top + 3, left + 1, "memory:  INVALID at block #%zu: %s",
             memResult.failedIndex, memResult.reason.c_str());
    attroff(COLOR_PAIR(2));// red off
  }

  // on-disk chain status
  try {
    auto diskChain = chainstore::LoadFromFile(chainPath);
    auto diskResult = Blockchain::ValidateChain(diskChain);

    if (diskResult.valid) {
      attron(COLOR_PAIR(1)); // green on
      mvprintw(top + 4, left + 1, "disk:  OK (%zu blocks)", diskChain.size());
      attroff(COLOR_PAIR(1)); // green off
    }
    else {
      attron(COLOR_PAIR(2)); // red on
      mvprintw(top + 4, left + 1, "disk:  INVALID at block #%zu: %s",
               diskResult.failedIndex, diskResult.reason.c_str());
      attroff(COLOR_PAIR(2));// red off
    }
  }
  catch (const std::exception&) {
      attron(COLOR_PAIR(2)); // red on
      mvprintw(top + 4, left + 1, "disk:  (unreadable)");
      attroff(COLOR_PAIR(2));// red off
  }
}

// draw peers pane
static void DrawPeers(int top, int left, int width, int height, P2PServer& p2p) {
  auto peers = p2p.PeerList();

  if (peers.empty()) {
    mvprintw(top + 1, left + 2, "(no peers connected)");
    return;
  }

  int maxRows = height - 2;
  int shown = 0;
  for (const auto& [fd, addr] : peers) {
    if (shown >= maxRows) break;
    int row = top + 1 + shown;
    if (row >= top + height - 1) break;

    attron(COLOR_PAIR(4)); // cyan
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

  // newest first up to max rows
  int maxRows = height - 2;
  int shown = 0;
  int snapSize = static_cast<int>(snap.size());
  for (int i = snapSize - 1; i >= 0 && shown < maxRows; --i, ++shown) {
    int row = top + 1 + shown;
    if (row >= top + height - 1) break;

    const auto& b = snap[i];
    string line = "#" + to_string(b.GetIndex())
                + " " + b.GetHash().substr(0, 16) + "..."
                + " \"" + b.GetData() + "\"";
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

  // newest first
  int maxRows = height - 2;
  int shown = 0;
  int logSize = static_cast<int>(log.size());
  for (int i = logSize - 1; i >= 0 && shown < maxRows; --i, ++shown) {
    int row = top + 1 + shown;
    if (row >= top + height - 1) break;

    string line = FlattenForDisplay(log[i]);
    mvprintw(row, left + 2, "%s", FitToWidth(line, width - 4).c_str());
  }
}

// Draw bottom menu bar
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
  // events go to dashboard
  events.SetEchoToStdout(false);

  initscr();
  cbreak();             // disable line buffer; getch returns on each key
  noecho();             // dont echo types keys
  keypad(stdscr, TRUE); // enable arrow keys
  curs_set(0);          // hide cursor
  timeout(500);         // getch() returns ERR after 500ms

  start_color();
  use_default_colors();          // allow -1 as "default" in init_pair
  init_pair(1, COLOR_GREEN, -1); // OK / adopted
  init_pair(2, COLOR_RED, -1);   // invalid / rejected
  init_pair(3, COLOR_YELLOW, -1);// tie / orphan
  init_pair(4, COLOR_CYAN, -1);  // peers

  int rc = 0;

  try {
    while (true) {
      int rows, cols;
      getmaxyx(stdscr, rows, cols);
      erase();

      // Layout: header(6 rows), peers(dynamic rows), remaining split between blocks and events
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
                    auto snap = chain.Snapshot();
                    uint32_t nextIndex = snap.empty() ? 1 : snap.back().GetIndex() + 1;
                    Block block(nextIndex, "Block " + to_string(nextIndex) + " Data");
                    chain.AddBlock(block);
                    Block tip = chain.Snapshot().back();
                    p2p.BroadcastNewBlock(tip);
                    events.Add("[node] mines block " + to_string(nextIndex)
                        + " (hash " + tip.GetHash().substr(0, 16) + "...)");
                    break;
                  }
        case 's': {
                    p2p.BroadcastMissingBlocksRequest();
                    events.Add("[node] requested chains from all peers");
                    break;
                  }
        case 'c': {
                    auto result = Blockchain::ValidateChain(chain.Snapshot());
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
                      auto fresh = chainstore::LoadFromFile(chainPath);
                      auto result = Blockchain::ValidateChain(fresh);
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
                    auto snap = chain.Snapshot();
                    events.Add("--- chain (" + to_string(snap.size()) + " blocks) ---");
                    for (const auto& b : snap) {
                      events.Add("  #" + to_string(b.GetIndex())
                        + " " + b.GetHash().substr(0, 16)
                        + " \"" + b.GetData() + "\"");
                    }
                    break;
                  }
        case 'e': {
                    auto now = chrono::system_clock::now();
                    auto ts = chrono::system_clock::to_time_t(now);
                    string filename = "export_" + to_string(myPort) + "_" 
                      + to_string(ts) + ".txt";
                    FILE* f = fopen(filename.c_str(), "w");
                    if (f) {
                      auto snap = chain.Snapshot();
                      fprintf(f, "chain export for port %u\nblocks: %zu\n\n"
                          , myPort, snap.size());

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

                      events.Add("[export] wrote " + to_string(snap.size())
                          + " blocks to " + filename);
                    }
                    else {
                      events.Add("[export] cannot open " + filename);
                    }
                    break;
                  }
        case 'q': { goto done; }
        default: break;
      }
    }
done:
    ;
  }
  catch (const std::exception& e) {
    endwin();
    fprintf(stderr, "dashboard error: %s\n", e.what());
    rc = 1;
    events.SetEchoToStdout(true);
    return rc;
  }

  endwin();
  events.SetEchoToStdout(true);
  return rc;
}
