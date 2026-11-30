#include "EventLog.h"

#include <iostream>

EventLog::EventLog(size_t maxEntries) : MaxEntries(maxEntries) {}

void EventLog::Add(const std::string& event) {
  std::lock_guard<std::mutex> lock(Mutex);
  Buffer.push_back(event);

  while (Buffer.size() > MaxEntries) {
    Buffer.pop_front();
  }
  if (EchoToStdout) std::cout << event << std::endl;
}

std::vector<std::string> EventLog::Snapshot() const {
  std::lock_guard<std::mutex> lock(Mutex);
  return std::vector<std::string>(Buffer.begin(), Buffer.end());
}

void EventLog::SetEchoToStdout(bool echo) {
  std::lock_guard<std::mutex> lock(Mutex);
  EchoToStdout = echo;
}
