#include "EventLog.h"

#include <iostream>

using namespace std;

// initialize the event log with a fixed retention limit
EventLog::EventLog(size_t maxEntries) : MaxEntries(maxEntries) {}

// record an event while protecting shared log state
void EventLog::Add(const string& event) {
  lock_guard<mutex> lock(Mutex);
  Buffer.push_back(event);

  // discard oldest events when retention limit is exceeded
  while (Buffer.size() > MaxEntries) {
    Buffer.pop_front();
  }

  // echo events directly to the terminal in plain menu mode
  if (EchoToStdout) { cout << event << endl; }
}

// return a consistent copy without exposing shared buffer
vector<string> EventLog::Snapshot() const {
  lock_guard<mutex> lock(Mutex);

  return vector<string>(Buffer.begin(), Buffer.end());
}

// control terminal output when switching between UI modes
void EventLog::SetEchoToStdout(bool echo) {
  lock_guard<mutex> lock(Mutex);

  EchoToStdout = echo;
}
