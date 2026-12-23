#include "services/ProcessRunner.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace lbar {

void ProcessRunner::SharedState::pushAndSignal(Completion c) {
  std::lock_guard<std::mutex> lk(mtx);
  if (closed)
    return;
  done.push_back(std::move(c));
  if (eventFd >= 0) {
    uint64_t v = 1;
    ssize_t n = write(eventFd, &v, sizeof(v));
    (void)n;
  }
}

ProcessRunner::ProcessRunner() : state_(std::make_shared<SharedState>()) {
  state_->eventFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

ProcessRunner::~ProcessRunner() {
  std::lock_guard<std::mutex> lk(state_->mtx);
  state_->closed = true;
  state_->done.clear();
  if (state_->eventFd >= 0) {
    close(state_->eventFd);
    state_->eventFd = -1;
  }
}

int ProcessRunner::wakeupFd() const { return state_->eventFd; }

std::string ProcessRunner::runSync(const std::vector<std::string> &args,
                                   int *exitCodeOut) {
  return runSyncWithStdin(args, {}, exitCodeOut);
}

std::string ProcessRunner::runSyncWithStdin(const std::vector<std::string> &args,
                                            std::string_view stdinData,
                                            int *exitCodeOut) {
  if (exitCodeOut)
    *exitCodeOut = -1;
  if (args.empty())
    return "";
  int outPipe[2]{-1, -1};
  if (pipe2(outPipe, O_CLOEXEC) != 0)
    return "";

  int inPipe[2]{-1, -1};
  bool useStdinPipe = !stdinData.empty();
  if (useStdinPipe) {
    if (pipe2(inPipe, O_CLOEXEC) != 0) {
      close(outPipe[0]);
      close(outPipe[1]);
      return "";
    }
  }

  pid_t pid = fork();
  if (pid < 0) {
    close(outPipe[0]);
    close(outPipe[1]);
    if (useStdinPipe) {
      close(inPipe[0]);
      close(inPipe[1]);
    }
    return "";
  }
  if (pid == 0) {
    if (useStdinPipe) {
      dup2(inPipe[0], STDIN_FILENO);
      close(inPipe[0]);
      close(inPipe[1]);
    } else {
      int devnullIn = open("/dev/null", O_RDONLY);
      if (devnullIn >= 0) {
        dup2(devnullIn, STDIN_FILENO);
        close(devnullIn);
      }
    }
    dup2(outPipe[1], STDOUT_FILENO);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    close(outPipe[0]);
    close(outPipe[1]);
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (const auto &a : args)
      argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
    _exit(127);
  }

  close(outPipe[1]);
  if (useStdinPipe) {
    close(inPipe[0]);
    int flags = fcntl(inPipe[1], F_GETFL, 0);
    if (flags >= 0)
      fcntl(inPipe[1], F_SETFL, flags | O_NONBLOCK);
  }
  int outFlags = fcntl(outPipe[0], F_GETFL, 0);
  if (outFlags >= 0)
    fcntl(outPipe[0], F_SETFL, outFlags | O_NONBLOCK);

  std::string out;
  char buf[4096];
  size_t writeOff = 0;
  bool outOpen = true;
  bool inOpen = useStdinPipe;

  while (outOpen || inOpen) {
    pollfd pfds[2];
    nfds_t nfds = 0;
    int outIdx = -1;
    int inIdx = -1;
    if (outOpen) {
      outIdx = static_cast<int>(nfds);
      pfds[nfds++] = {outPipe[0], POLLIN, 0};
    }
    if (inOpen) {
      inIdx = static_cast<int>(nfds);
      pfds[nfds++] = {inPipe[1], POLLOUT, 0};
    }
    int pr = poll(pfds, nfds, -1);
    if (pr < 0) {
      if (errno == EINTR)
        continue;
      break;
    }

    if (inOpen && inIdx >= 0 &&
        (pfds[inIdx].revents & (POLLOUT | POLLERR | POLLHUP))) {
      if (pfds[inIdx].revents & (POLLERR | POLLHUP)) {
        close(inPipe[1]);
        inPipe[1] = -1;
        inOpen = false;
      } else {
        while (writeOff < stdinData.size()) {
          ssize_t w = write(inPipe[1], stdinData.data() + writeOff,
                            stdinData.size() - writeOff);
          if (w > 0) {
            writeOff += static_cast<size_t>(w);
          } else if (w < 0 && errno == EINTR) {
            continue;
          } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
          } else {
            writeOff = stdinData.size();
            break;
          }
        }
        if (writeOff >= stdinData.size()) {
          close(inPipe[1]);
          inPipe[1] = -1;
          inOpen = false;
        }
      }
    }

    if (outOpen && outIdx >= 0 &&
        (pfds[outIdx].revents & (POLLIN | POLLERR | POLLHUP))) {
      while (true) {
        ssize_t n = read(outPipe[0], buf, sizeof(buf));
        if (n > 0) {
          out.append(buf, static_cast<size_t>(n));
        } else if (n == 0) {
          close(outPipe[0]);
          outPipe[0] = -1;
          outOpen = false;
          break;
        } else if (errno == EINTR) {
          continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
          break;
        } else {
          close(outPipe[0]);
          outPipe[0] = -1;
          outOpen = false;
          break;
        }
      }
    }
  }

  if (outPipe[0] >= 0)
    close(outPipe[0]);
  if (inPipe[1] >= 0)
    close(inPipe[1]);

  int status = 0;
  pid_t wr = -1;
  while ((wr = waitpid(pid, &status, 0)) < 0 && errno == EINTR) {
  }
  if (exitCodeOut && wr > 0) {
    *exitCodeOut = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  }
  return out;
}

void ProcessRunner::runAsync(
    const std::vector<std::string> &args,
    std::function<void(int exitCode, std::string output)> cb) {
  auto state = state_;
  std::thread([state, args, cb = std::move(cb)]() mutable {
    int code = -1;
    std::string out = runSyncWithStdin(args, {}, &code);
    state->pushAndSignal({code, std::move(out), std::move(cb), {}});
  }).detach();
}

void ProcessRunner::runAsyncWithStdin(
    const std::vector<std::string> &args, std::string stdinData,
    std::function<void(int exitCode, std::string output)> cb) {
  auto state = state_;
  std::thread([state, args, stdinData = std::move(stdinData),
               cb = std::move(cb)]() mutable {
    int code = -1;
    std::string out = runSyncWithStdin(args, stdinData, &code);
    state->pushAndSignal({code, std::move(out), std::move(cb), {}});
  }).detach();
}

void ProcessRunner::runJob(std::function<void()> work,
                           std::function<void()> onDone) {
  auto state = state_;
  std::thread([state, work = std::move(work),
               onDone = std::move(onDone)]() mutable {
    if (work)
      work();
    if (onDone) {
      state->pushAndSignal({0, {}, {}, std::move(onDone)});
    }
  }).detach();
}

void ProcessRunner::runShellAsync(
    const std::string &cmd,
    std::function<void(int exitCode, std::string output)> cb) {
  runAsync({"bash", "-c", cmd}, std::move(cb));
}

void ProcessRunner::processCompleted() {
  std::vector<Completion> items;
  {
    std::lock_guard<std::mutex> lk(state_->mtx);
    if (state_->closed)
      return;
    if (state_->eventFd >= 0) {
      uint64_t v = 0;
      while (read(state_->eventFd, &v, sizeof(v)) > 0) {
      }
    }
    items.swap(state_->done);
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
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
  }
}

void ProcessRunner::spawnShellDetached(const std::string &cmd) {
  spawnDetached({"bash", "-c", cmd});
}

} // namespace lbar
