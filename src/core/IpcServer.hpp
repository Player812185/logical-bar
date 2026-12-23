#pragma once

#include <functional>
#include <string>

namespace lbar {

class IpcServer {
public:
  IpcServer();
  ~IpcServer();

  bool start();
  void stop();
  int fd() const { return listenFd_; }
  void processEvents();

  std::function<void(const std::string &)> onCommand;

  static std::string socketPath();
  static bool sendCommand(const std::string &cmd);

private:
  std::string sockPath_;
  int listenFd_ = -1;
};

} // namespace lbar
