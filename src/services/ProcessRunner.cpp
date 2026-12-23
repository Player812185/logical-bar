#include "services/ProcessRunner.hpp"

#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace lbar {

ProcessRunner::ProcessRunner() {
  eventFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

ProcessRunner::~ProcessRunner() {
  if (eventFd_ >= 0) {
    close(eventFd_);
    eventFd_ = -1;
  }
}

void ProcessRunner::signal() {
  if (eventFd_ >= 0) {
    uint64_t v = 1;
    ssize_t n = write(eventFd_, &v, sizeof(v));
    (void)n;
  }
}

std::string ProcessRunner::runSync(const std::vector<std::string> &args,
                                   int *exitCodeOut) {
  if (args.empty())
    return "";
  int pipefd[2];
  if (pipe2(pipefd, O_CLOEXEC) != 0)
    return "";

  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return "";
  }
  if (pid == 0) {
    dup2(pipefd[1], STDOUT_FILENO);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    close(pipefd[0]);
    close(pipefd[1]);
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (const auto &a : args)
      argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
    _exit(127);
  }
  close(pipefd[1]);
  std::string out;
  char buf[4096];
  while (true) {
    ssize_t n = read(pipefd[0], buf, sizeof(buf));
    if (n <= 0)
      break;
    out.append(buf, static_cast<size_t>(n));
  }
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  if (exitCodeOut) {
    *exitCodeOut = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  }
  return out;
}

void ProcessRunner::runAsync(
    const std::vector<std::string> &args,
    std::function<void(int exitCode, std::string output)> cb) {
  std::thread([this, args, cb = std::move(cb)]() mutable {
    int code = -1;
    std::string out = runSync(args, &code);
    {
      std::lock_guard<std::mutex> lk(mtx_);
      done_.push_back({code, std::move(out), std::move(cb), {}});
    }
    signal();
  }).detach();
}

void ProcessRunner::runJob(std::function<void()> work,
                           std::function<void()> onDone) {
  std::thread([this, work = std::move(work), onDone = std::move(onDone)]() mutable {
    if (work)
      work();
    if (onDone) {
      {
        std::lock_guard<std::mutex> lk(mtx_);
        done_.push_back({0, {}, {}, std::move(onDone)});
      }
      signal();
    }
  }).detach();
}

void ProcessRunner::runShellAsync(
    const std::string &cmd,
    std::function<void(int exitCode, std::string output)> cb) {
  runAsync({"bash", "-c", cmd}, std::move(cb));
}

void ProcessRunner::processCompleted() {
  if (eventFd_ >= 0) {
    uint64_t v = 0;
    while (read(eventFd_, &v, sizeof(v)) > 0) {
    }
  }
  std::vector<Completion> items;
  {
    std::lock_guard<std::mutex> lk(mtx_);
    items.swap(done_);
  }
  for (auto &c : items) {
    if (c.jobCb)
      c.jobCb();
    else if (c.cb)
      c.cb(c.exitCode, std::move(c.output));
  }
}

void ProcessRunner::spawnDetached(const std::vector<std::string> &args) {
  if (args.empty())
    return;
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    pid_t pid2 = fork();
    if (pid2 == 0) {
      int devnull = open("/dev/null", O_RDWR);
      if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        dup2(devnull, STDOUT_FILENO);
        dup2(devnull, STDERR_FILENO);
        close(devnull);
      }
      std::vector<char *> argv;
      argv.reserve(args.size() + 1);
      for (const auto &a : args)
        argv.push_back(const_cast<char *>(a.c_str()));
      argv.push_back(nullptr);
      execvp(argv[0], argv.data());
      _exit(127);
    }
    _exit(0);
  } else if (pid > 0) {
    int status = 0;
    waitpid(pid, &status, 0);
  }
}

void ProcessRunner::spawnShellDetached(const std::string &cmd) {
  spawnDetached({"bash", "-c", cmd});
}

} // namespace lbar
