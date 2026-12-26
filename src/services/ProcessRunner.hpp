#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace lbar {

// Lightweight async subprocess helper with pollable eventfd wakeup.
class ProcessRunner {
public:
  ProcessRunner();
  ~ProcessRunner();

  ProcessRunner(const ProcessRunner &) = delete;
  ProcessRunner &operator=(const ProcessRunner &) = delete;

  int wakeupFd() const;
  void runAsync(const std::vector<std::string> &args,
                std::function<void(int exitCode, std::string output)> cb);
  void runAsyncWithStdin(
      const std::vector<std::string> &args, std::string stdinData,
      std::function<void(int exitCode, std::string output)> cb);
  void runShellAsync(const std::string &cmd,
                     std::function<void(int exitCode, std::string output)> cb);
  void runJob(std::function<void()> work, std::function<void()> onDone);
  void spawnDetachedAsync(
      std::vector<std::string> args,
      std::function<void(bool ok, std::string err)> cb = {});
  void processCompleted();

  static bool spawnDetached(const std::vector<std::string> &args,
                            std::string *errOut = nullptr);
  static bool spawnShellDetached(const std::string &cmd,
                                 std::string *errOut = nullptr);
  static void spawnDetachedWithStdin(std::vector<std::string> args,
                                     std::string stdinData);
  static std::string runSync(const std::vector<std::string> &args,
                             int *exitCodeOut = nullptr);
  static std::string runSyncWithStdin(const std::vector<std::string> &args,
                                      std::string_view stdinData,
                                      int *exitCodeOut = nullptr);

private:
  struct Completion {
    int exitCode = -1;
    std::string output;
    std::function<void(int, std::string)> cb;
    std::function<void()> jobCb;
  };
  struct SharedState {
    int eventFd = -1;
    std::mutex mtx;
    std::vector<Completion> done;
    bool closed = false;
    void pushAndSignal(Completion c);
  };
  std::shared_ptr<SharedState> state_;
};

} // namespace lbar
