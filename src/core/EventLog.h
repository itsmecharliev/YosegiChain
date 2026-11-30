#ifndef CORE_EVENT_LOG_H
#define CORE_EVENT_LOG_H

#include <deque>  // ring buffer
#include <mutex>  // thread safety
#include <string> // events
#include <vector> // snapshot return type

class EventLog {
  public:
    explicit EventLog(size_t maxEntries = 20);
    void Add(const std::string& event);
    std::vector<std::string> Snapshot() const;
    void SetEchoToStdout(bool echo);

  private:
    mutable std::mutex Mutex;
    std::deque<std::string> Buffer;
    size_t MaxEntries;
    bool EchoToStdout = true;
};

#endif
