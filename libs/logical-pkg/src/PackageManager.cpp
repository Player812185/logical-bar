#include <logical-pkg/PackageManager.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <utility>

extern "C" char **environ;

namespace lpkg {

namespace {

std::string trimOutput(std::string s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' ||
                        s.back() == ' ' || s.back() == '\t')) {
    s.pop_back();
  }
  size_t start = 0;
  while (start < s.size() &&
         (s[start] == ' ' || s[start] == '\t' || s[start] == '\n' ||
          s[start] == '\r')) {
    ++start;
  }
  if (start > 0)
    s.erase(0, start);
  return s;
}

struct PrebuiltExec {
  std::vector<std::string> envStorage;
  std::vector<char *> argv;
  std::vector<char *> envp;
};

PrebuiltExec buildExecArgsAndEnv(const std::vector<std::string> &args) {
  PrebuiltExec out;
  out.argv.reserve(args.size() + 1);
  for (const auto &a : args)
    out.argv.push_back(const_cast<char *>(a.c_str()));
  out.argv.push_back(nullptr);

  if (::environ) {
    for (char **e = ::environ; *e != nullptr; ++e) {
      std::string_view kv(*e);
      if (kv.rfind("LC_ALL=", 0) == 0 || kv.rfind("LANG=", 0) == 0 ||
          kv.rfind("NO_COLOR=", 0) == 0 || kv.rfind("TERM=", 0) == 0) {
        continue;
      }
      out.envStorage.emplace_back(kv);
    }
  }
  out.envStorage.emplace_back("LC_ALL=C");
  out.envStorage.emplace_back("LANG=C");
  out.envStorage.emplace_back("NO_COLOR=1");
  out.envStorage.emplace_back("TERM=xterm-256color");
  out.envp.reserve(out.envStorage.size() + 1);
  for (auto &s : out.envStorage)
    out.envp.push_back(s.data());
  out.envp.push_back(nullptr);
  return out;
}

std::string runSimpleSync(const std::vector<std::string> &args,
                          int *exitCodeOut) {
  if (exitCodeOut)
    *exitCodeOut = -1;
  if (args.empty())
    return {};

  int outPipe[2]{-1, -1};
  if (pipe2(outPipe, O_CLOEXEC) != 0)
    return {};

  // Build argv/envp BEFORE fork() so the child performs zero heap allocations.
  PrebuiltExec exec = buildExecArgsAndEnv(args);

  pid_t pid = fork();
  if (pid < 0) {
    close(outPipe[0]);
    close(outPipe[1]);
    return {};
  }
  if (pid == 0) {
    int devnullIn = open("/dev/null", O_RDONLY);
    if (devnullIn >= 0) {
      dup2(devnullIn, STDIN_FILENO);
      if (devnullIn > STDERR_FILENO)
        close(devnullIn);
    }
    dup2(outPipe[1], STDOUT_FILENO);
    int devnullErr = open("/dev/null", O_WRONLY);
    if (devnullErr >= 0) {
      dup2(devnullErr, STDERR_FILENO);
      if (devnullErr > STDERR_FILENO)
        close(devnullErr);
    }
    if (outPipe[0] > STDERR_FILENO)
      close(outPipe[0]);
    if (outPipe[1] > STDERR_FILENO)
      close(outPipe[1]);
    execvpe(exec.argv[0], exec.argv.data(), exec.envp.data());
    _exit(127);
  }

  close(outPipe[1]);
  std::string out;
  char buf[2048];
  while (true) {
    ssize_t n = read(outPipe[0], buf, sizeof(buf));
    if (n > 0) {
      out.append(buf, static_cast<size_t>(n));
    } else if (n == 0) {
      break;
    } else if (errno == EINTR) {
      continue;
    } else {
      break;
    }
  }
  close(outPipe[0]);

  int status = 0;
  pid_t wr = -1;
  while ((wr = waitpid(pid, &status, 0)) < 0 && errno == EINTR) {
  }
  if (exitCodeOut && wr > 0) {
    *exitCodeOut = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  }
  return out;
}

bool openPtyPair(int &masterFdOut, int &slaveFdOut) {
  masterFdOut = -1;
  slaveFdOut = -1;
  int masterFd = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (masterFd < 0)
    return false;
  if (grantpt(masterFd) != 0 || unlockpt(masterFd) != 0) {
    close(masterFd);
    return false;
  }
  char slaveName[128]{};
  if (ptsname_r(masterFd, slaveName, sizeof(slaveName)) != 0) {
    close(masterFd);
    return false;
  }
  int slaveFd = open(slaveName, O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (slaveFd < 0) {
    close(masterFd);
    return false;
  }
  termios tio{};
  if (tcgetattr(slaveFd, &tio) == 0) {
    tio.c_lflag &= ~static_cast<tcflag_t>(ECHO);
    tcsetattr(slaveFd, TCSANOW, &tio);
  }
  winsize ws{};
  ws.ws_col = 120;
  ws.ws_row = 24;
  ioctl(slaveFd, TIOCSWINSZ, &ws);

  masterFdOut = masterFd;
  slaveFdOut = slaveFd;
  return true;
}

int runStreamingWithPtyOrPipe(
    const std::vector<std::string> &args, std::string &stdinPasswordLine,
    const std::function<void(std::string_view)> &onChunk) {
  if (args.empty()) {
    secureWipe(stdinPasswordLine);
    return -1;
  }

  bool useStdinPipe = !stdinPasswordLine.empty();
  int inPipe[2]{-1, -1};
  if (useStdinPipe && pipe2(inPipe, O_CLOEXEC) != 0) {
    secureWipe(stdinPasswordLine);
    return -1;
  }

  int readFd = -1;
  int childOutFd = -1;
  bool isPty = openPtyPair(readFd, childOutFd);
  int outPipe[2]{-1, -1};
  if (!isPty) {
    if (pipe2(outPipe, O_CLOEXEC) != 0) {
      if (useStdinPipe) {
        close(inPipe[0]);
        close(inPipe[1]);
      }
      secureWipe(stdinPasswordLine);
      return -1;
    }
    readFd = outPipe[0];
    childOutFd = outPipe[1];
  }

  // Build argv/envp BEFORE fork() to avoid post-fork heap allocations.
  PrebuiltExec exec = buildExecArgsAndEnv(args);

  pid_t pid = fork();
  if (pid < 0) {
    if (useStdinPipe) {
      close(inPipe[0]);
      close(inPipe[1]);
    }
    close(readFd);
    close(childOutFd);
    secureWipe(stdinPasswordLine);
    return -1;
  }

  if (pid == 0) {
    // New session with no controlling terminal prevents sudo -S from using /dev/tty.
    setsid();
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
    dup2(childOutFd, STDOUT_FILENO);
    dup2(childOutFd, STDERR_FILENO);
    if (childOutFd > STDERR_FILENO)
      close(childOutFd);
    if (readFd > STDERR_FILENO)
      close(readFd);
    execvpe(exec.argv[0], exec.argv.data(), exec.envp.data());
    _exit(127);
  }

  close(childOutFd);
  if (useStdinPipe) {
    close(inPipe[0]);
    int fl = fcntl(inPipe[1], F_GETFL, 0);
    if (fl >= 0)
      fcntl(inPipe[1], F_SETFL, fl | O_NONBLOCK);
  }
  int rfl = fcntl(readFd, F_GETFL, 0);
  if (rfl >= 0)
    fcntl(readFd, F_SETFL, rfl | O_NONBLOCK);

  size_t writeOff = 0;
  bool inOpen = useStdinPipe;
  bool outOpen = true;
  char buf[4096];

  while (outOpen || inOpen) {
    pollfd pfds[2]{};
    nfds_t nfds = 0;
    int outIdx = -1;
    int inIdx = -1;
    if (outOpen) {
      outIdx = static_cast<int>(nfds);
      pfds[nfds++] = {readFd, POLLIN, 0};
    }
    if (inOpen) {
      inIdx = static_cast<int>(nfds);
      pfds[nfds++] = {inPipe[1], POLLOUT, 0};
    }

    int pr = poll(pfds, nfds, 100);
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
        secureWipe(stdinPasswordLine);
      } else {
        while (writeOff < stdinPasswordLine.size()) {
          ssize_t w = write(inPipe[1], stdinPasswordLine.data() + writeOff,
                            stdinPasswordLine.size() - writeOff);
          if (w > 0) {
            writeOff += static_cast<size_t>(w);
          } else if (w < 0 && errno == EINTR) {
            continue;
          } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
          } else {
            writeOff = stdinPasswordLine.size();
            break;
          }
        }
        if (writeOff >= stdinPasswordLine.size()) {
          close(inPipe[1]);
          inPipe[1] = -1;
          inOpen = false;
          secureWipe(stdinPasswordLine);
        }
      }
    }

    if (outOpen && outIdx >= 0 &&
        (pfds[outIdx].revents & (POLLIN | POLLERR | POLLHUP))) {
      while (true) {
        ssize_t n = read(readFd, buf, sizeof(buf));
        if (n > 0) {
          onChunk(std::string_view(buf, static_cast<size_t>(n)));
        } else if (n == 0) {
          close(readFd);
          readFd = -1;
          outOpen = false;
          break;
        } else if (errno == EINTR) {
          continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
          break;
        } else if (isPty && errno == EIO) {
          // Linux PTY master returns EIO once the slave side closes.
          close(readFd);
          readFd = -1;
          outOpen = false;
          break;
        } else {
          close(readFd);
          readFd = -1;
          outOpen = false;
          break;
        }
      }
    }
  }

  secureWipe(stdinPasswordLine);
  if (readFd >= 0)
    close(readFd);
  if (inPipe[1] >= 0)
    close(inPipe[1]);

  int status = 0;
  pid_t wr = -1;
  while ((wr = waitpid(pid, &status, 0)) < 0 && errno == EINTR) {
  }
  if (wr > 0 && WIFEXITED(status))
    return WEXITSTATUS(status);
  return -1;
}

std::vector<std::string> defaultCheckCommand(const std::string &pkg) {
  return {"rpm", "-q", "--qf", "%{VERSION}-%{RELEASE}\n", "--", pkg};
}

std::vector<std::string> defaultSudoProbeCommand() {
  return {"sudo", "-n", "true"};
}

std::vector<std::string> defaultActionCommand(PackageAction action,
                                              const std::string &pkg,
                                              bool withPassword) {
  std::string subcmd = (action == PackageAction::Install) ? "install" : "remove";
  if (withPassword) {
    return {"sudo",
            "-S",
            "-p",
            std::string(DnfOutputParser::kSudoPromptSentinel) + "\n",
            "--",
            "dnf",
            "-y",
            "--setopt=color=never",
            subcmd,
            "--",
            pkg};
  }
  return {"sudo",
          "-n",
          "--",
          "dnf",
          "-y",
          "--setopt=color=never",
          subcmd,
          "--",
          pkg};
}

} // namespace

void secureWipe(std::string &s) {
  if (!s.empty()) {
    volatile char *p = s.data();
    for (size_t i = 0; i < s.size(); ++i)
      p[i] = '\0';
  }
  s.clear();
  s.shrink_to_fit();
}

struct PackageManager::SharedState {
  int eventFd = -1;
  mutable std::mutex mtx;
  bool closed = false;
  std::unordered_map<std::string, PackageState> packages;
  std::string activePkg;
  std::vector<std::string> dirtyPackages;
  CommandHooks hooks;

  PackageState &ensureLocked(const std::string &pkg) {
    auto &st = packages[pkg];
    if (st.packageName.empty())
      st.packageName = pkg;
    return st;
  }

  void markDirtyLocked(const std::string &pkg) {
    if (closed)
      return;
    bool found = std::find(dirtyPackages.begin(), dirtyPackages.end(), pkg) !=
                 dirtyPackages.end();
    if (!found)
      dirtyPackages.push_back(pkg);
    if (eventFd >= 0) {
      uint64_t v = 1;
      ssize_t n = write(eventFd, &v, sizeof(v));
      (void)n;
    }
  }
};

PackageManager::PackageManager() : state_(std::make_shared<SharedState>()) {
  state_->eventFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

PackageManager::~PackageManager() {
  std::lock_guard<std::mutex> lk(state_->mtx);
  state_->closed = true;
  state_->dirtyPackages.clear();
  if (state_->eventFd >= 0) {
    close(state_->eventFd);
    state_->eventFd = -1;
  }
}

int PackageManager::wakeupFd() const {
  std::lock_guard<std::mutex> lk(state_->mtx);
  return state_->eventFd;
}

void PackageManager::processEvents() {
  std::vector<std::string> dirty;
  {
    std::lock_guard<std::mutex> lk(state_->mtx);
    if (state_->closed)
      return;
    if (state_->eventFd >= 0) {
      uint64_t v = 0;
      while (read(state_->eventFd, &v, sizeof(v)) > 0) {
      }
    }
    dirty.swap(state_->dirtyPackages);
  }
  if (!onStateChanged)
    return;
  for (const auto &pkg : dirty)
    onStateChanged(pkg);
}

void PackageManager::checkInstalled(const std::string &packageName,
                                    bool forceIndicator) {
  if (!isValidPackageName(packageName)) {
    std::lock_guard<std::mutex> lk(state_->mtx);
    auto &st = state_->ensureLocked(packageName);
    st.status = PackageStatus::NotInstalled;
    st.lastError = "Invalid package name.";
    state_->markDirtyLocked(packageName);
    return;
  }

  std::vector<std::string> checkCmd;
  std::vector<std::string> probeCmd;
  bool shouldProbeSudo = false;
  {
    std::lock_guard<std::mutex> lk(state_->mtx);
    auto &st = state_->ensureLocked(packageName);
    if (st.isBusy())
      return;
    if (st.status == PackageStatus::Unknown || forceIndicator) {
      st.status = PackageStatus::Checking;
      state_->markDirtyLocked(packageName);
    }
    shouldProbeSudo = !st.sudoProbed;
    checkCmd = state_->hooks.buildCheckCommand
                   ? state_->hooks.buildCheckCommand(packageName)
                   : defaultCheckCommand(packageName);
    if (shouldProbeSudo) {
      probeCmd = state_->hooks.buildSudoProbeCommand
                     ? state_->hooks.buildSudoProbeCommand()
                     : defaultSudoProbeCommand();
    }
  }

  auto state = state_;
  std::thread([state, packageName, checkCmd = std::move(checkCmd),
               shouldProbeSudo, probeCmd = std::move(probeCmd)]() {
    int rpmCode = -1;
    std::string version = trimOutput(runSimpleSync(checkCmd, &rpmCode));
    bool installed = (rpmCode == 0);
    bool passwordless = false;
    if (shouldProbeSudo) {
      int sudoCode = -1;
      runSimpleSync(probeCmd, &sudoCode);
      passwordless = (sudoCode == 0);
    }

    std::lock_guard<std::mutex> lk(state->mtx);
    if (state->closed)
      return;
    auto &st = state->ensureLocked(packageName);
    if (st.isBusy())
      return;
    st.status = installed ? PackageStatus::Installed : PackageStatus::NotInstalled;
    st.installedVersion = installed ? std::move(version) : std::string{};
    if (shouldProbeSudo) {
      st.sudoProbed = true;
      st.passwordlessSudo = passwordless;
    }
    state->markDirtyLocked(packageName);
  }).detach();
}

bool PackageManager::install(const std::string &packageName,
                             std::string sudoPassword) {
  return startAction(PackageAction::Install, packageName,
                     std::move(sudoPassword));
}

bool PackageManager::remove(const std::string &packageName,
                            std::string sudoPassword) {
  return startAction(PackageAction::Remove, packageName,
                     std::move(sudoPassword));
}

bool PackageManager::startAction(PackageAction action,
                                 const std::string &packageName,
                                 std::string sudoPassword) {
  if (action == PackageAction::None) {
    secureWipe(sudoPassword);
    return false;
  }

  if (!isValidPackageName(packageName)) {
    secureWipe(sudoPassword);
    std::lock_guard<std::mutex> lk(state_->mtx);
    auto &st = state_->ensureLocked(packageName);
    st.lastError = "Invalid package name.";
    st.lastAuthFailed = false;
    st.lastSuccessMessage.clear();
    state_->markDirtyLocked(packageName);
    return false;
  }

  std::vector<std::string> actionCmd;
  std::vector<std::string> checkCmd;
  bool withPassword = false;
  {
    std::lock_guard<std::mutex> lk(state_->mtx);
    auto &st = state_->ensureLocked(packageName);
    if (!state_->activePkg.empty()) {
      secureWipe(sudoPassword);
      st.lastError = "Another package operation is already in progress.";
      st.lastAuthFailed = false;
      state_->markDirtyLocked(packageName);
      return false;
    }

    withPassword = !sudoPassword.empty();
    actionCmd = state_->hooks.buildActionCommand
                    ? state_->hooks.buildActionCommand(action, packageName,
                                                       withPassword)
                    : defaultActionCommand(action, packageName, withPassword);
    checkCmd = state_->hooks.buildCheckCommand
                   ? state_->hooks.buildCheckCommand(packageName)
                   : defaultCheckCommand(packageName);

    state_->activePkg = packageName;
    st.activeAction = action;
    st.lastError.clear();
    st.lastAuthFailed = false;
    st.lastSuccessMessage.clear();
    DnfOutputParser initParser;
    initParser.reset(action, withPassword);
    st.progress = initParser.progress();
    state_->markDirtyLocked(packageName);
  }

  std::string stdinPayload;
  if (withPassword) {
    stdinPayload = std::move(sudoPassword);
    stdinPayload.push_back('\n');
  }
  secureWipe(sudoPassword);

  auto state = state_;
  std::thread([state, action, packageName, withPassword,
               actionCmd = std::move(actionCmd), checkCmd = std::move(checkCmd),
               stdinPayload = std::move(stdinPayload)]() mutable {
    DnfOutputParser parser;
    parser.reset(action, withPassword);

    int exitCode = runStreamingWithPtyOrPipe(
        actionCmd, stdinPayload, [&](std::string_view chunk) {
          parser.feedChunk(chunk);
          std::lock_guard<std::mutex> lk(state->mtx);
          if (state->closed)
            return;
          auto &st = state->ensureLocked(packageName);
          st.progress = parser.progress();
          state->markDirtyLocked(packageName);
        });

    parser.finish(exitCode);
    const DnfProgress finalProg = parser.progress();

    int rpmCode = -1;
    std::string version = trimOutput(runSimpleSync(checkCmd, &rpmCode));
    bool installedNow = (rpmCode == 0);

    std::lock_guard<std::mutex> lk(state->mtx);
    if (state->closed)
      return;
    auto &st = state->ensureLocked(packageName);
    st.progress = finalProg;
    st.activeAction = PackageAction::None;
    st.status =
        installedNow ? PackageStatus::Installed : PackageStatus::NotInstalled;
    st.installedVersion = installedNow ? std::move(version) : std::string{};
    if (exitCode == 0 && !finalProg.authFailed) {
      st.lastError.clear();
      st.lastAuthFailed = false;
      st.lastSuccessMessage =
          (action == PackageAction::Install)
              ? (packageName + " installed successfully.")
              : (packageName + " removed successfully.");
    } else {
      st.lastSuccessMessage.clear();
      st.lastAuthFailed = finalProg.authFailed;
      st.lastError = finalProg.errorMessage.empty()
                         ? ("Operation failed (exit code " +
                            std::to_string(exitCode) + ").")
                         : finalProg.errorMessage;
    }
    if (state->activePkg == packageName)
      state->activePkg.clear();
    state->markDirtyLocked(packageName);
  }).detach();

  return true;
}

void PackageManager::clearFeedback(const std::string &packageName) {
  std::lock_guard<std::mutex> lk(state_->mtx);
  auto it = state_->packages.find(packageName);
  if (it == state_->packages.end())
    return;
  it->second.lastError.clear();
  it->second.lastAuthFailed = false;
  it->second.lastSuccessMessage.clear();
  state_->markDirtyLocked(packageName);
}

PackageState PackageManager::stateFor(const std::string &packageName) const {
  std::lock_guard<std::mutex> lk(state_->mtx);
  auto it = state_->packages.find(packageName);
  if (it != state_->packages.end())
    return it->second;
  PackageState empty;
  empty.packageName = packageName;
  return empty;
}

bool PackageManager::hasActiveOperation() const {
  std::lock_guard<std::mutex> lk(state_->mtx);
  return !state_->activePkg.empty();
}

std::string PackageManager::activePackage() const {
  std::lock_guard<std::mutex> lk(state_->mtx);
  return state_->activePkg;
}

void PackageManager::setSnapshotState(const std::string &packageName,
                                      PackageState state) {
  std::lock_guard<std::mutex> lk(state_->mtx);
  state.packageName = packageName;
  state_->packages[packageName] = std::move(state);
}

void PackageManager::setCommandHooks(CommandHooks hooks) {
  std::lock_guard<std::mutex> lk(state_->mtx);
  state_->hooks = std::move(hooks);
}

} // namespace lpkg
