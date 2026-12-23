#include "core/IpcServer.hpp"
#include "core/Types.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace lbar {

IpcServer::IpcServer() : sockPath_(socketPath()) {}
IpcServer::~IpcServer() { stop(); }

std::string IpcServer::socketPath() {
  const char *xdg = std::getenv("XDG_RUNTIME_DIR");
  if (xdg && *xdg)
    return std::string(xdg) + "/logical-bar.sock";
  return "/tmp/logical-bar-" + std::to_string(getuid()) + ".sock";
}

bool IpcServer::sendCommand(const std::string &cmd) {
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0)
    return false;

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::string path = socketPath();
  if (path.size() >= sizeof(addr.sun_path)) {
    close(fd);
    return false;
  }
  std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);

  if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    close(fd);
    return false;
  }

  std::string msg = cmd + "\n";
  ssize_t written = write(fd, msg.data(), msg.size());
  close(fd);
  return written > 0;
}

bool IpcServer::start() {
  stop();
  unlink(sockPath_.c_str());

  listenFd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (listenFd_ < 0)
    return false;

  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (sockPath_.size() >= sizeof(addr.sun_path)) {
    close(listenFd_);
    listenFd_ = -1;
    return false;
  }
  std::strncpy(addr.sun_path, sockPath_.c_str(), sizeof(addr.sun_path) - 1);

  if (bind(listenFd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    close(listenFd_);
    listenFd_ = -1;
    return false;
  }
  chmod(sockPath_.c_str(), 0600);
  if (listen(listenFd_, 8) < 0) {
    close(listenFd_);
    listenFd_ = -1;
    unlink(sockPath_.c_str());
    return false;
  }
  return true;
}

void IpcServer::stop() {
  if (listenFd_ >= 0) {
    close(listenFd_);
    listenFd_ = -1;
    unlink(sockPath_.c_str());
  }
}

void IpcServer::processEvents() {
  if (listenFd_ < 0)
    return;
  while (true) {
    int cfd = accept4(listenFd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (cfd < 0)
      break;
    char buf[256];
    ssize_t n = read(cfd, buf, sizeof(buf) - 1);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      pollfd pfd{cfd, POLLIN, 0};
      if (poll(&pfd, 1, 5) > 0)
        n = read(cfd, buf, sizeof(buf) - 1);
    }
    close(cfd);
    if (n > 0) {
      buf[n] = '\0';
      std::string cmd(buf);
      while (!cmd.empty() &&
             (cmd.back() == '\n' || cmd.back() == '\r' || cmd.back() == ' ')) {
        cmd.pop_back();
      }
      if (!cmd.empty() && onCommand) {
        onCommand(cmd);
      }
    }
  }
}

} // namespace lbar
