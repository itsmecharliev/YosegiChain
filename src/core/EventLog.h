#ifndef CORE_EVENT_LOG_H
#define CORE_EVENT_LOG_H

#include <cstddef>  // size_t
#include <deque>    // bounded event buffer
#include <mutex>    // thread safety
#include <string>   // events
#include <vector>   // snapshot return type

// thread-safe, bounded event log shared by node and UI
class EventLog {
  public:
    //initialize log with max number of retained events
    explicit EventLog(size_t maxEntries = 20);

    // record new event
    void Add(const std::string& event);

    // return thread-safe copy of retained events
    std::vector<std::string> Snapshot() const;

    // enable or disable direct terminal output
    void SetEchoToStdout(bool echo);

  private:
    mutable std::mutex Mutex;       // protect shared log state
    std::deque<std::string> Buffer; // retained events in insertion order
    size_t MaxEntries;              // max retained events
    bool EchoToStdout = true;       // plain terminal enabled (default)
};

#endif
