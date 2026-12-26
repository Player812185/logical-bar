#include "services/ProcessRunner.hpp"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <string_view>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#if __has_include(<linux/close_range.h>)
#include <linux/close_range.h>
#endif

namespace lbar {

namespace {

std::string resolveExecutable(const std::string &prog) {
  if (prog.empty())
    return {};
  if (prog.find('/') != std::string::npos)
    return prog;

  auto tryDir = [&](std::string_view dir) -> std::string {
    if (dir.empty())
      return {};
    std::string cand;
    cand.reserve(dir.size() + 1 + prog.size());
    cand.append(dir);
    if (cand.back() != '/')
      cand.push_back('/');
    cand.append(prog);
    if (access(cand.c_str(), X_OK) == 0)
      return cand;
    return {};
  };

  if (const char *pathEnv = std::getenv("PATH")) {
    std::string_view p(pathEnv);
    size_t start = 0;
    while (start <= p.size()) {
      size_t colon = p.find(':', start);
      std::string_view dir = (colon == std::string_view::npos)
                                 ? p.substr(start)
                                 : p.substr(start, colon - start);
      std::string found = tryDir(dir);
      if (!found.empty())
        return found;
      if (colon == std::string_view::npos)
        break;
      start = colon + 1;
    }
  }

  static constexpr std::string_view kFallbackDirs[] = {
      "/usr/local/bin",
      "/usr/bin",
      "/bin",
  };
  for (std::string_view dir : kFallbackDirs) {
    std::string found = tryDir(dir);
    if (!found.empty())
      return found;
  }
  if (const char *home = std::getenv("HOME"); home && *home) {
    std::string localBin = std::string(home) + "/.local/bin";
    std::string found = tryDir(localBin);
    if (!found.empty())
      return found;
  }
  return {};
}

// Async-signal-safe helper called only after fork().
void resetSignalsAndCloseFds(int keepFd) {
  sigset_t emptySet;
  sigemptyset(&emptySet);
  sigprocmask(SIG_SETMASK, &emptySet, nullptr);
  struct sigaction sa{};
  sa.sa_handler = SIG_DFL;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGPIPE, &sa, nullptr);
  sigaction(SIGCHLD, &sa, nullptr);
#ifdef CLOSE_RANGE_CLOEXEC
  if (syscall(SYS_close_range, 3, ~0U, CLOSE_RANGE_CLOEXEC) != 0)
#endif
  {
    for (int fd = 3; fd < 256; ++fd) {
      if (fd == keepFd)
        continue;
      int flags = fcntl(fd, F_GETFD);
      if (flags >= 0)
        fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
  }
}

void writeAllBestEffort(int fd, std::string_view data) {
  size_t off = 0;
  while (off < data.size()) {
    ssize_t w = write(fd, data.data() + off, data.size() - off);
    if (w > 0)
      off += static_cast<size_t>(w);
    else if (w < 0 && errno == EINTR)
      continue;
    else
      break;
  }
}

} // namespace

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

  // Build argv before fork() so the child performs zero heap allocations.
  std::string resolved = resolveExecutable(args[0]);
  const char *execPath = resolved.empty() ? args[0].c_str() : resolved.c_str();
  std::vector<char *> argv;
  argv.reserve(args.size() + 1);
  for (const auto &a : args)
    argv.push_back(const_cast<char *>(a.c_str()));
  argv.push_back(nullptr);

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
      if (inPipe[0] > STDERR_FILENO)
        close(inPipe[0]);
      if (inPipe[1] > STDERR_FILENO)
        close(inPipe[1]);
    } else {
      int devnullIn = open("/dev/null", O_RDONLY);
      if (devnullIn >= 0) {
        dup2(devnullIn, STDIN_FILENO);
        if (devnullIn > STDERR_FILENO)
          close(devnullIn);
      }
    }
    dup2(outPipe[1], STDOUT_FILENO);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO)
        close(devnull);
    }
    if (outPipe[0] > STDERR_FILENO)
      close(outPipe[0]);
    if (outPipe[1] > STDERR_FILENO)
      close(outPipe[1]);
    resetSignalsAndCloseFds(-1);
    execv(execPath, argv.data());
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

void ProcessRunner::spawnDetachedAsync(
    std::vector<std::string> args,
    std::function<void(bool ok, std::string err)> cb) {
  auto okPtr = std::make_shared<bool>(false);
  auto errPtr = std::make_shared<std::string>();
  runJob(
      [args = std::move(args), okPtr, errPtr]() {
        *okPtr = spawnDetached(args, errPtr.get());
      },
      cb ? std::function<void()>([cb = std::move(cb), okPtr, errPtr]() mutable {
        cb(*okPtr, std::move(*errPtr));
      })
         : std::function<void()>{});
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

bool ProcessRunner::spawnDetached(const std::vector<std::string> &args,
                                  std::string *errOut) {
  if (args.empty() || args[0].empty()) {
    if (errOut)
      *errOut = "empty command";
    return false;
  }

  std::string resolved = resolveExecutable(args[0]);
  if (resolved.empty()) {
    std::string msg = "failed to spawn '" + args[0] + "': " +
                      std::strerror(ENOENT);
    std::cerr << "logical-bar: " << msg << "\n";
    if (errOut)
      *errOut = std::move(msg);
    return false;
  }

  // Build argv BEFORE fork() to avoid post-fork malloc() deadlocks in a
  // multi-threaded process.
  std::vector<char *> argv;
  argv.reserve(args.size() + 1);
  for (const auto &a : args)
    argv.push_back(const_cast<char *>(a.c_str()));
  argv.push_back(nullptr);

  int errPipe[2]{-1, -1};
  if (pipe2(errPipe, O_CLOEXEC) != 0) {
    int e = errno;
    std::string msg = "failed to create error pipe for '" + args[0] +
                      "': " + std::strerror(e);
    std::cerr << "logical-bar: " << msg << "\n";
    if (errOut)
      *errOut = std::move(msg);
    return false;
  }

  pid_t pid = fork();
  if (pid < 0) {
    int e = errno;
    close(errPipe[0]);
    close(errPipe[1]);
    std::string msg =
        "fork failed for '" + args[0] + "': " + std::strerror(e);
    std::cerr << "logical-bar: " << msg << "\n";
    if (errOut)
      *errOut = std::move(msg);
    return false;
  }
  if (pid == 0) {
    close(errPipe[0]);
    setsid();
    pid_t pid2 = fork();
    if (pid2 == 0) {
      int devnull = open("/dev/null", O_RDWR);
      if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        dup2(devnull, STDOUT_FILENO);
        if (devnull > STDERR_FILENO)
          close(devnull);
      }
      resetSignalsAndCloseFds(errPipe[1]);
      execv(resolved.c_str(), argv.data());
      int err = errno;
      ssize_t ignored = write(errPipe[1], &err, sizeof(err));
      (void)ignored;
      _exit(127);
    }
    if (pid2 < 0) {
      int err = errno;
      ssize_t ignored = write(errPipe[1], &err, sizeof(err));
      (void)ignored;
      _exit(127);
    }
    _exit(0);
  }

  close(errPipe[1]);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }

  int childErrno = 0;
  size_t got = 0;
  char *dst = reinterpret_cast<char *>(&childErrno);
  while (got < sizeof(childErrno)) {
    ssize_t n = read(errPipe[0], dst + got, sizeof(childErrno) - got);
    if (n > 0) {
      got += static_cast<size_t>(n);
    } else if (n < 0 && errno == EINTR) {
      continue;
    } else {
      break;
    }
  }
  close(errPipe[0]);

  if (got == sizeof(childErrno) && childErrno != 0) {
    std::string msg =
        "failed to spawn '" + args[0] + "': " + std::strerror(childErrno);
    std::cerr << "logical-bar: " << msg << "\n";
    if (errOut)
      *errOut = std::move(msg);
    return false;
  }
  return true;
}

bool ProcessRunner::spawnShellDetached(const std::string &cmd,
                                       std::string *errOut) {
  return spawnDetached({"bash", "-c", cmd}, errOut);
}

void ProcessRunner::spawnDetachedWithStdin(std::vector<std::string> args,
                                           std::string stdinData) {
  if (args.empty() || args[0].empty())
    return;
  std::thread([args = std::move(args),
               stdinData = std::move(stdinData)]() mutable {
    std::string resolved = resolveExecutable(args[0]);
    if (resolved.empty())
      return;
    int inPipe[2]{-1, -1};
    if (pipe2(inPipe, O_CLOEXEC) != 0)
      return;
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (const auto &a : args)
      argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);

    pid_t pid = fork();
    if (pid < 0) {
      close(inPipe[0]);
      close(inPipe[1]);
      return;
    }
    if (pid == 0) {
      close(inPipe[1]);
      setsid();
      pid_t pid2 = fork();
      if (pid2 == 0) {
        dup2(inPipe[0], STDIN_FILENO);
        if (inPipe[0] > STDERR_FILENO)
          close(inPipe[0]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
          dup2(devnull, STDOUT_FILENO);
          if (devnull > STDERR_FILENO)
            close(devnull);
        }
        resetSignalsAndCloseFds(-1);
        execv(resolved.c_str(), argv.data());
        _exit(127);
      }
      _exit(0);
    }
    close(inPipe[0]);
    writeAllBestEffort(inPipe[1], stdinData);
    close(inPipe[1]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
  }).detach();
}

} // namespace lbar
