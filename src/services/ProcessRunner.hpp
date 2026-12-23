#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace lbar {

// Lightweight async subprocess helper with pollable eventfd wakeup.
class ProcessRunner {
public:
  ProcessRunner();
  ~ProcessRunner();

  int wakeupFd() const { return eventFd_; }
  void runAsync(const std::vector<std::string> &args,
                std::function<void(int exitCode, std::string output)> cb);
  void runShellAsync(const std::string &cmd,
                     std::function<void(int exitCode, std::string output)> cb);
  void runJob(std::function<void()> work, std::function<void()> onDone);
  void processCompleted();

  static void spawnDetached(const std::vector<std::string> &args);
  static void spawnShellDetached(const std::string &cmd);
  static std::string runSync(const std::vector<std::string> &args,
                             int *exitCodeOut = nullptr);

private:
  struct Completion {
    int exitCode = -1;
    std::string output;
    std::function<void(int, std::string)> cb;
    std::function<void()> jobCb;
  };
  void signal();
  int eventFd_ = -1;
  std::mutex mtx_;
  std::vector<Completion> done_;
};

} // namespace lbar
