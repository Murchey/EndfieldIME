#pragma once

#include <EndfieldInputStats.h>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <thread>

namespace weasel::endfield {

inline std::string InputStatsLocalDay() {
  SYSTEMTIME now{};
  GetLocalTime(&now);
  char date[11]{};
  std::snprintf(date, sizeof(date), "%04u-%02u-%02u", now.wYear, now.wMonth, now.wDay);
  return date;
}

// The input path only updates aggregate counters in memory. A separate worker
// persists them every two seconds, and maintenance/shutdown joins it before
// the profile can be copied or the input service can exit.
class InputStatsRecorder {
 public:
  explicit InputStatsRecorder(const std::filesystem::path& directory)
      : store_(directory), worker_([this] { Run(); }) {}
  ~InputStatsRecorder() {
    {
      std::lock_guard<std::mutex> lock(wait_mutex_);
      stopping_ = true;
    }
    wake_.notify_one();
    worker_.join();
    store_.Flush();
  }
  InputStatsRecorder(const InputStatsRecorder&) = delete;
  InputStatsRecorder& operator=(const InputStatsRecorder&) = delete;

  void Key(bool deletion) {
    store_.RecordKey(deletion, GetTickCount64(), InputStatsLocalDay());
  }
  void Commit(std::uint64_t characters) {
    store_.RecordCommit(characters, GetTickCount64(), InputStatsLocalDay());
  }
  void CommitDirect(std::uint64_t characters) {
    store_.RecordDirect(characters, GetTickCount64(), InputStatsLocalDay());
  }
  bool Flush() { return store_.Flush(); }

 private:
  void Run() {
    std::unique_lock<std::mutex> lock(wait_mutex_);
    while (!wake_.wait_for(lock, std::chrono::seconds(2), [this] { return stopping_; })) {
      lock.unlock();
      store_.Flush();
      lock.lock();
    }
  }
  InputStatsStore store_;
  std::mutex wait_mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  std::thread worker_;
};
}  // namespace weasel::endfield
