#pragma once

#include <logical-pkg/DnfStage.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lpkg {

enum class PackageStatus {
  Unknown,
  Checking,
  Installed,
  NotInstalled,
};

struct PackageState {
  std::string packageName;
  PackageStatus status = PackageStatus::Unknown;
  std::string installedVersion;
  bool passwordlessSudo = false;
  bool sudoProbed = false;
  PackageAction activeAction = PackageAction::None;
  DnfProgress progress{};
  std::string lastError;
  bool lastAuthFailed = false;
  std::string lastSuccessMessage;

  bool isBusy() const { return activeAction != PackageAction::None; }
};

struct CommandHooks {
  std::function<std::vector<std::string>(const std::string &pkg)>
      buildCheckCommand;
  std::function<std::vector<std::string>()> buildSudoProbeCommand;
  std::function<std::vector<std::string>(PackageAction action,
                                         const std::string &pkg,
                                         bool withPassword)>
      buildActionCommand;
};

// Overwrites string storage with zeroes using volatile access and clears it.
void secureWipe(std::string &s);

class PackageManager {
public:
  PackageManager();
  ~PackageManager();

  PackageManager(const PackageManager &) = delete;
  PackageManager &operator=(const PackageManager &) = delete;

  int wakeupFd() const;
  void processEvents();

  void checkInstalled(const std::string &packageName,
                      bool forceIndicator = false);
  bool install(const std::string &packageName, std::string sudoPassword);
  bool remove(const std::string &packageName, std::string sudoPassword);
  bool startAction(PackageAction action, const std::string &packageName,
                   std::string sudoPassword);
  void clearFeedback(const std::string &packageName);

  PackageState stateFor(const std::string &packageName) const;
  bool hasActiveOperation() const;
  std::string activePackage() const;

  void setSnapshotState(const std::string &packageName, PackageState state);
  void setCommandHooks(CommandHooks hooks);

  std::function<void(const std::string &packageName)> onStateChanged;

private:
  struct SharedState;
  std::shared_ptr<SharedState> state_;
};

} // namespace lpkg
