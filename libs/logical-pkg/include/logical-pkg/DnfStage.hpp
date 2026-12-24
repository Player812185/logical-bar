#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lpkg {

enum class DnfStage {
  Idle,
  Checking,
  Authenticating,
  LoadingMetadata,
  Resolving,
  Downloading,
  Verifying,
  Preparing,
  Installing,
  Removing,
  RunningScriptlets,
  Cleanup,
  Completed,
  Failed,
  Cancelled,
};

enum class PackageAction {
  None,
  Install,
  Remove,
};

struct DnfProgress {
  DnfStage stage = DnfStage::Idle;
  std::string stageText;
  std::string currentItem;
  std::string detailLine;
  int completedItems = 0;
  int totalItems = 0;
  double stageProgress = -1.0;   // -1.0 = indeterminate, else 0.0..1.0
  double overallProgress = -1.0; // -1.0 = indeterminate, else 0.0..1.0
  bool authFailed = false;
  bool waitingForLock = false;
  std::string errorMessage;
  std::vector<std::string> recentLog; // bounded to last 40 sanitized lines
};

std::string stageLabel(DnfStage stage);
std::string stripAnsiSequences(std::string_view input);
bool isValidPackageName(std::string_view name);

class DnfOutputParser {
public:
  static constexpr const char *kSudoPromptSentinel = "__LPKG_SUDO_PROMPT__";
  static constexpr size_t kMaxRecentLogLines = 40;

  DnfOutputParser();

  void reset(PackageAction action, bool expectingSudoAuth);
  void feedChunk(std::string_view chunk);
  void finish(int exitCode);

  const DnfProgress &progress() const { return progress_; }

private:
  void feedLine(std::string_view rawLine);
  void setStage(DnfStage stage, std::string_view textOverride = {});
  void updateOverallProgress();
  void appendLog(std::string_view line);

  PackageAction action_ = PackageAction::None;
  bool expectingSudoAuth_ = false;
  bool inTransaction_ = false;
  bool downloadingSection_ = false;
  bool finished_ = false;
  bool prevWasCR_ = false;
  std::string lineBuffer_;
  DnfProgress progress_{};
};

} // namespace lpkg
