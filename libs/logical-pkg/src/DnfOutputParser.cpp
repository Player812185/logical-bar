#include <logical-pkg/DnfStage.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <string>
#include <string_view>

namespace lpkg {

namespace {

bool isAsciiSpace(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' ||
         c == '\f';
}

std::string_view trimView(std::string_view sv) {
  while (!sv.empty() && isAsciiSpace(sv.front()))
    sv.remove_prefix(1);
  while (!sv.empty() && isAsciiSpace(sv.back()))
    sv.remove_suffix(1);
  return sv;
}

bool startsWith(std::string_view s, std::string_view prefix) {
  return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

bool contains(std::string_view s, std::string_view needle) {
  return s.find(needle) != std::string_view::npos;
}

bool parsePositiveInt(std::string_view sv, int &out) {
  sv = trimView(sv);
  if (sv.empty())
    return false;
  int val = 0;
  const char *begin = sv.data();
  const char *end = sv.data() + sv.size();
  auto res = std::from_chars(begin, end, val);
  if (res.ec != std::errc{} || res.ptr != end || val < 0)
    return false;
  out = val;
  return true;
}

// Parses "[i/n] rest" (dnf5) or "(i/n): rest" / "(i/n) rest" (dnf4).
bool parseItemFraction(std::string_view line, int &completedOut,
                       int &totalOut, std::string_view &restOut) {
  if (line.size() < 5)
    return false;
  char openCh = line[0];
  char closeCh = 0;
  if (openCh == '[')
    closeCh = ']';
  else if (openCh == '(')
    closeCh = ')';
  else
    return false;

  size_t closePos = line.find(closeCh, 1);
  if (closePos == std::string_view::npos)
    return false;
  std::string_view inside = line.substr(1, closePos - 1);
  size_t slash = inside.find('/');
  if (slash == std::string_view::npos)
    return false;
  int a = 0;
  int b = 0;
  if (!parsePositiveInt(inside.substr(0, slash), a) ||
      !parsePositiveInt(inside.substr(slash + 1), b) || b <= 0 || a > b) {
    return false;
  }
  completedOut = a;
  totalOut = b;
  std::string_view rest = line.substr(closePos + 1);
  if (!rest.empty() && rest.front() == ':')
    rest.remove_prefix(1);
  restOut = trimView(rest);
  return true;
}

// Finds the last percentage like "42%" or "100%" in a line.
bool parsePercentage(std::string_view line, double &outFrac) {
  size_t pos = line.size();
  while (pos > 0) {
    size_t pctPos = line.rfind('%', pos - 1);
    if (pctPos == std::string_view::npos)
      return false;
    size_t start = pctPos;
    while (start > 0 &&
           std::isdigit(static_cast<unsigned char>(line[start - 1]))) {
      --start;
    }
    if (start < pctPos) {
      // Allow optional decimal like "62.5%"
      if (start > 1 && line[start - 1] == '.' &&
          std::isdigit(static_cast<unsigned char>(line[start - 2]))) {
        --start;
        while (start > 0 &&
               std::isdigit(static_cast<unsigned char>(line[start - 1]))) {
          --start;
        }
      }
      int pctInt = 0;
      std::string_view num = line.substr(start, pctPos - start);
      size_t dot = num.find('.');
      std::string_view intPart =
          (dot == std::string_view::npos) ? num : num.substr(0, dot);
      if (parsePositiveInt(intPart, pctInt) && pctInt >= 0 && pctInt <= 100) {
        double frac = static_cast<double>(pctInt) / 100.0;
        if (dot != std::string_view::npos && dot + 1 < num.size()) {
          char tenths = num[dot + 1];
          if (std::isdigit(static_cast<unsigned char>(tenths)))
            frac += static_cast<double>(tenths - '0') / 1000.0;
        }
        outFrac = std::clamp(frac, 0.0, 1.0);
        return true;
      }
    }
    pos = pctPos;
  }
  return false;
}

std::string extractItemName(std::string_view text) {
  text = trimView(text);
  if (text.empty())
    return {};
  // Strip trailing pipe-separated progress bar or percentage columns.
  size_t pipePos = text.find('|');
  if (pipePos != std::string_view::npos)
    text = trimView(text.substr(0, pipePos));
  // Strip trailing tab or multi-space columns (e.g., dnf5/dnf4 stats).
  size_t tabPos = text.find('\t');
  if (tabPos != std::string_view::npos)
    text = trimView(text.substr(0, tabPos));
  size_t dblSpace = text.find("  ");
  if (dblSpace != std::string_view::npos)
    text = trimView(text.substr(0, dblSpace));
  // Remove leading colon if any (e.g. dnf4 "Installing : foo")
  while (!text.empty() && text.front() == ':')
    text = trimView(text.substr(1));
  if (text.size() > 96)
    text = text.substr(0, 96);
  return std::string(text);
}

bool isDnf4LabeledPrefix(std::string_view line, std::string_view label,
                         std::string_view &restOut) {
  if (!startsWith(line, label))
    return false;
  std::string_view after = line.substr(label.size());
  while (!after.empty() && after.front() == ' ')
    after.remove_prefix(1);
  if (after.empty() || after.front() != ':')
    return false;
  after.remove_prefix(1);
  restOut = trimView(after);
  return true;
}

std::string_view stripOptionalActionPrefix(std::string_view text) {
  static constexpr std::string_view kPrefixes[] = {
      "Installing ",
      "Upgrading ",
      "Reinstalling ",
      "Downgrading ",
      "Removing ",
      "Erasing ",
      "Cleanup ",
      "Verifying ",
      "Preparing ",
      "Running ",
  };
  for (std::string_view p : kPrefixes) {
    if (startsWith(text, p)) {
      std::string_view after = trimView(text.substr(p.size()));
      if (!after.empty() && after.front() == ':')
        after = trimView(after.substr(1));
      return after;
    }
  }
  return text;
}

bool isSummaryHeader(std::string_view line) {
  return line == "Installing:" || line == "Installing dependencies:" ||
         line == "Installing weak dependencies:" ||
         line == "Installing groups:" ||
         line == "Installing group/module packages:" ||
         line == "Installing environmental groups:" ||
         line == "Installing groups dependencies:" ||
         line == "Upgrading:" || line == "Upgrading groups:" ||
         line == "Upgrading environmental groups:" ||
         line == "Reinstalling:" || line == "Downgrading:" ||
         line == "Removing:" || line == "Removing dependent packages:" ||
         line == "Removing unused dependencies:" ||
         line == "Removing groups:" ||
         line == "Removing environmental groups:" ||
         line == "Transaction Summary:" || line == "Transaction Summary";
}

bool matchesErrorLine(std::string_view line) {
  return startsWith(line, "Error:") ||
         startsWith(line, "Failed to resolve") ||
         startsWith(line, "Transaction failed") ||
         startsWith(line, "No matches found") ||
         startsWith(line, "Unable to find a match") ||
         startsWith(line, "Problem:") || startsWith(line, "Curl error") ||
         startsWith(line, "Cannot download");
}

} // namespace

std::string stageLabel(DnfStage stage) {
  switch (stage) {
  case DnfStage::Idle:
    return "Idle";
  case DnfStage::Checking:
    return "Checking package status";
  case DnfStage::Authenticating:
    return "Authenticating with sudo";
  case DnfStage::LoadingMetadata:
    return "Updating repositories";
  case DnfStage::Resolving:
    return "Resolving dependencies";
  case DnfStage::Downloading:
    return "Downloading packages";
  case DnfStage::Verifying:
    return "Verifying packages";
  case DnfStage::Preparing:
    return "Preparing transaction";
  case DnfStage::Installing:
    return "Installing packages";
  case DnfStage::Removing:
    return "Removing packages";
  case DnfStage::RunningScriptlets:
    return "Running scriptlets";
  case DnfStage::Cleanup:
    return "Cleaning up";
  case DnfStage::Completed:
    return "Complete";
  case DnfStage::Failed:
    return "Failed";
  case DnfStage::Cancelled:
    return "Cancelled";
  }
  return "Working";
}

std::string stripAnsiSequences(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  size_t i = 0;
  const size_t n = input.size();
  while (i < n) {
    unsigned char c = static_cast<unsigned char>(input[i]);
    if (c == 0x1B) { // ESC
      if (i + 1 >= n) {
        ++i;
        break;
      }
      unsigned char next = static_cast<unsigned char>(input[i + 1]);
      if (next == '[') {
        // CSI sequence: ESC [ parameter/intermediate bytes, final byte 0x40..0x7E
        i += 2;
        while (i < n) {
          unsigned char b = static_cast<unsigned char>(input[i]);
          ++i;
          if (b >= 0x40 && b <= 0x7E)
            break;
        }
        continue;
      }
      if (next == ']') {
        // OSC sequence: ESC ] ... (BEL or ESC \)
        i += 2;
        while (i < n) {
          unsigned char b = static_cast<unsigned char>(input[i]);
          if (b == 0x07) {
            ++i;
            break;
          }
          if (b == 0x1B && i + 1 < n && input[i + 1] == '\\') {
            i += 2;
            break;
          }
          ++i;
        }
        continue;
      }
      // Other 2-byte escape sequence
      i += 2;
      continue;
    }
    if (c == '\t' || (c >= 0x20 && c != 0x7F)) {
      out.push_back(static_cast<char>(c));
    }
    ++i;
  }
  return out;
}

bool isValidPackageName(std::string_view name) {
  if (name.empty() || name.size() > 256)
    return false;
  auto isAlnum = [](char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9');
  };
  if (!isAlnum(name[0]))
    return false;
  for (char ch : name) {
    if (!isAlnum(ch) && ch != '.' && ch != '_' && ch != '+' && ch != '-')
      return false;
  }
  return true;
}

DnfOutputParser::DnfOutputParser() { reset(PackageAction::None, false); }

void DnfOutputParser::reset(PackageAction action, bool expectingSudoAuth) {
  action_ = action;
  expectingSudoAuth_ = expectingSudoAuth;
  inTransaction_ = false;
  downloadingSection_ = false;
  finished_ = false;
  prevWasCR_ = false;
  lineBuffer_.clear();
  progress_ = DnfProgress{};
  if (action == PackageAction::None) {
    setStage(DnfStage::Idle);
  } else if (expectingSudoAuth) {
    setStage(DnfStage::Authenticating);
  } else {
    setStage(DnfStage::LoadingMetadata);
  }
}

void DnfOutputParser::setStage(DnfStage stage, std::string_view textOverride) {
  progress_.stage = stage;
  progress_.stageText =
      textOverride.empty() ? stageLabel(stage) : std::string(textOverride);
}

void DnfOutputParser::appendLog(std::string_view line) {
  if (line.empty())
    return;
  if (!progress_.recentLog.empty() && progress_.recentLog.back() == line)
    return;
  progress_.recentLog.emplace_back(line);
  if (progress_.recentLog.size() > kMaxRecentLogLines) {
    size_t extra = progress_.recentLog.size() - kMaxRecentLogLines;
    progress_.recentLog.erase(progress_.recentLog.begin(),
                              progress_.recentLog.begin() +
                                  static_cast<std::ptrdiff_t>(extra));
  }
}

void DnfOutputParser::updateOverallProgress() {
  if (progress_.stage == DnfStage::Completed) {
    progress_.overallProgress = 1.0;
    progress_.stageProgress = 1.0;
    return;
  }
  if (progress_.stage == DnfStage::Idle ||
      progress_.stage == DnfStage::Checking ||
      progress_.stage == DnfStage::Authenticating ||
      progress_.stage == DnfStage::Failed ||
      progress_.stage == DnfStage::Cancelled) {
    return;
  }

  double sFrac = (progress_.stageProgress >= 0.0)
                     ? std::clamp(progress_.stageProgress, 0.0, 1.0)
                     : 0.35;

  double lo = 0.0;
  double hi = 0.0;
  if (action_ == PackageAction::Remove) {
    switch (progress_.stage) {
    case DnfStage::LoadingMetadata:
      lo = 0.05;
      hi = 0.15;
      break;
    case DnfStage::Resolving:
      lo = 0.15;
      hi = 0.30;
      break;
    case DnfStage::Downloading:
    case DnfStage::Verifying:
      lo = 0.30;
      hi = 0.36;
      break;
    case DnfStage::Preparing:
      lo = 0.30;
      hi = 0.42;
      break;
    case DnfStage::Installing:
    case DnfStage::Removing:
      lo = 0.42;
      hi = 0.85;
      break;
    case DnfStage::RunningScriptlets:
      lo = 0.85;
      hi = 0.94;
      break;
    case DnfStage::Cleanup:
      lo = 0.94;
      hi = 0.99;
      break;
    default:
      return;
    }
  } else {
    switch (progress_.stage) {
    case DnfStage::LoadingMetadata:
      lo = 0.05;
      hi = 0.15;
      break;
    case DnfStage::Resolving:
      lo = 0.15;
      hi = 0.22;
      break;
    case DnfStage::Downloading:
      lo = 0.22;
      hi = 0.60;
      break;
    case DnfStage::Verifying:
      lo = 0.60;
      hi = 0.66;
      break;
    case DnfStage::Preparing:
      lo = 0.66;
      hi = 0.72;
      break;
    case DnfStage::Installing:
    case DnfStage::Removing:
      lo = 0.72;
      hi = 0.92;
      break;
    case DnfStage::RunningScriptlets:
      lo = 0.92;
      hi = 0.96;
      break;
    case DnfStage::Cleanup:
      lo = 0.96;
      hi = 0.99;
      break;
    default:
      return;
    }
  }

  double candidate = lo + (hi - lo) * sFrac;
  if (progress_.overallProgress < 0.0)
    progress_.overallProgress = candidate;
  else
    progress_.overallProgress = std::max(progress_.overallProgress, candidate);
}

void DnfOutputParser::feedChunk(std::string_view chunk) {
  if (finished_)
    return;
  for (char c : chunk) {
    if (c == '\r') {
      if (!lineBuffer_.empty()) {
        feedLine(lineBuffer_);
        lineBuffer_.clear();
      }
      prevWasCR_ = true;
    } else if (c == '\n') {
      if (prevWasCR_) {
        prevWasCR_ = false;
        continue;
      }
      if (!lineBuffer_.empty()) {
        feedLine(lineBuffer_);
        lineBuffer_.clear();
      }
    } else {
      prevWasCR_ = false;
      if (lineBuffer_.size() < 4096)
        lineBuffer_.push_back(c);
    }
  }
}

void DnfOutputParser::feedLine(std::string_view rawLine) {
  std::string cleaned = stripAnsiSequences(rawLine);
  std::string_view line = trimView(cleaned);
  if (line.empty())
    return;

  // Suppress internal sudo prompt sentinel line (or strip prefixed sentinel).
  std::string_view sentinel = kSudoPromptSentinel;
  if (line == sentinel)
    return;
  size_t sPos = line.find(sentinel);
  if (sPos != std::string_view::npos) {
    std::string_view after = trimView(line.substr(sPos + sentinel.size()));
    if (after.empty())
      return;
    cleaned.erase(0, sPos + sentinel.size());
    line = trimView(cleaned);
    if (line.empty())
      return;
  }

  // Detect sudo authentication and privilege errors first.
  if (contains(line, "Sorry, try again") ||
      contains(line, "incorrect password attempt") ||
      contains(line, "Authentication failure") ||
      contains(line, "no password was provided") ||
      contains(line, "a password is required")) {
    progress_.authFailed = true;
    progress_.errorMessage = "Incorrect sudo password. Please try again.";
    appendLog(line);
    return;
  }
  if (contains(line, "not in the sudoers file")) {
    progress_.authFailed = true;
    progress_.errorMessage = "Your user account is not permitted to use sudo.";
    appendLog(line);
    return;
  }
  if (contains(line, "no new privileges")) {
    progress_.errorMessage =
        "sudo is blocked by the environment (no_new_privs).";
    appendLog(line);
    return;
  }

  // Capture sanitized log line and latest detail line.
  appendLog(line);
  progress_.detailLine = std::string(line);

  // Check DNF errors early.
  if (matchesErrorLine(line)) {
    std::string_view msg = line;
    if (startsWith(msg, "Error:"))
      msg = trimView(msg.substr(6));
    if (progress_.errorMessage.empty()) {
      progress_.errorMessage = std::string(msg.empty() ? line : msg);
    }
    return;
  }

  // Waiting for DNF repository lock.
  if (contains(line, "Waiting for a lock on the system repository")) {
    progress_.waitingForLock = true;
    setStage(DnfStage::LoadingMetadata, "Waiting for package manager lock");
    progress_.detailLine =
        "Waiting for another package manager process to finish...";
    updateOverallProgress();
    return;
  }

  // Completion markers.
  if (line == "Complete!" || line == "Nothing to do.") {
    progress_.waitingForLock = false;
    downloadingSection_ = false;
    setStage(DnfStage::Completed,
             line == "Nothing to do." ? "Nothing to do" : "Complete");
    progress_.stageProgress = 1.0;
    progress_.overallProgress = 1.0;
    return;
  }

  // Repository metadata loading.
  if (startsWith(line, "Updating and loading repositories:") ||
      startsWith(line, "Last metadata expiration check") ||
      startsWith(line, "Metadata cache created")) {
    progress_.waitingForLock = false;
    downloadingSection_ = false;
    setStage(DnfStage::LoadingMetadata);
    progress_.completedItems = 0;
    progress_.totalItems = 0;
    progress_.stageProgress = -1.0;
    updateOverallProgress();
    return;
  }

  // Dependency resolution & transaction summary.
  if (startsWith(line, "Repositories loaded.") ||
      startsWith(line, "Dependencies resolved.") ||
      startsWith(line, "Transaction Summary") ||
      startsWith(line, "Total size of inbound packages")) {
    progress_.waitingForLock = false;
    downloadingSection_ = false;
    if (progress_.stage != DnfStage::Resolving) {
      progress_.completedItems = 0;
      progress_.totalItems = 0;
      progress_.stageProgress = -1.0;
    }
    setStage(DnfStage::Resolving);
    updateOverallProgress();
    return;
  }

  // Downloading Packages header.
  if (startsWith(line, "Downloading Packages:")) {
    downloadingSection_ = true;
    progress_.waitingForLock = false;
    progress_.completedItems = 0;
    progress_.totalItems = 0;
    progress_.stageProgress = 0.0;
    setStage(DnfStage::Downloading);
    updateOverallProgress();
    return;
  }

  // Verification / GPG / transaction check.
  if (startsWith(line, "Verify package files") ||
      startsWith(line, "Importing OpenPGP key") ||
      startsWith(line, "Importing GPG key") ||
      startsWith(line, "Running transaction check") ||
      startsWith(line, "Running transaction test")) {
    downloadingSection_ = false;
    setStage(DnfStage::Verifying);
    progress_.stageProgress = -1.0;
    double pct = 0.0;
    if (parsePercentage(line, pct))
      progress_.stageProgress = pct;
    updateOverallProgress();
    return;
  }

  // Entering transaction execution.
  if (line == "Running transaction" || startsWith(line, "Running transaction")) {
    downloadingSection_ = false;
    inTransaction_ = true;
    progress_.completedItems = 0;
    progress_.totalItems = 0;
    progress_.stageProgress = -1.0;
    setStage(DnfStage::Preparing);
    updateOverallProgress();
    return;
  }

  if (startsWith(line, "Prepare transaction")) {
    downloadingSection_ = false;
    inTransaction_ = true;
    setStage(DnfStage::Preparing);
    double pct = 0.0;
    if (parsePercentage(line, pct))
      progress_.stageProgress = pct;
    updateOverallProgress();
    return;
  }

  // Scriptlets (check before generic Preparing/Installing lines).
  if (contains(line, "scriptlet") && startsWith(line, "Running ")) {
    downloadingSection_ = false;
    inTransaction_ = true;
    setStage(DnfStage::RunningScriptlets);
    size_t colon = line.find(':');
    if (colon != std::string_view::npos) {
      std::string item = extractItemName(line.substr(colon + 1));
      if (!item.empty())
        progress_.currentItem = std::move(item);
    }
    double pct = 0.0;
    if (parsePercentage(line, pct))
      progress_.stageProgress = pct;
    else
      progress_.stageProgress = -1.0;
    updateOverallProgress();
    return;
  }

  // Summary headers before transaction should never switch stage to Install/Remove.
  if (!inTransaction_ && isSummaryHeader(line)) {
    return;
  }

  // Check dnf4 labeled transaction rows ("Preparing        :", "Installing       :", etc.)
  {
    std::string_view rest;
    if (isDnf4LabeledPrefix(line, "Preparing", rest)) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Preparing);
      progress_.currentItem = extractItemName(rest);
      double pct = 0.0;
      progress_.stageProgress = parsePercentage(line, pct) ? pct : -1.0;
      updateOverallProgress();
      return;
    }
    if (isDnf4LabeledPrefix(line, "Installing", rest) ||
        isDnf4LabeledPrefix(line, "Upgrading", rest) ||
        isDnf4LabeledPrefix(line, "Reinstalling", rest) ||
        isDnf4LabeledPrefix(line, "Downgrading", rest)) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Installing);
      progress_.currentItem = extractItemName(rest);
      double pct = 0.0;
      if (parsePercentage(line, pct))
        progress_.stageProgress = pct;
      updateOverallProgress();
      return;
    }
    if (isDnf4LabeledPrefix(line, "Erasing", rest)) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Removing);
      progress_.currentItem = extractItemName(rest);
      double pct = 0.0;
      if (parsePercentage(line, pct))
        progress_.stageProgress = pct;
      updateOverallProgress();
      return;
    }
    if (isDnf4LabeledPrefix(line, "Cleanup", rest) ||
        isDnf4LabeledPrefix(line, "Verifying", rest)) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Cleanup);
      progress_.currentItem = extractItemName(rest);
      double pct = 0.0;
      if (parsePercentage(line, pct))
        progress_.stageProgress = pct;
      updateOverallProgress();
      return;
    }
  }

  // Parse "[i/n] ..." (dnf5) or "(i/n): ..." (dnf4) lines.
  int done = 0;
  int total = 0;
  std::string_view rest;
  if (parseItemFraction(line, done, total, rest)) {
    double pct = -1.0;
    bool hasPct = parsePercentage(rest, pct);

    if (startsWith(rest, "Verify package files")) {
      downloadingSection_ = false;
      setStage(DnfStage::Verifying);
    } else if (startsWith(rest, "Prepare transaction")) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Preparing);
    } else if (contains(rest, "scriptlet") && startsWith(rest, "Running ")) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::RunningScriptlets);
    } else if (startsWith(rest, "Installing ") ||
               startsWith(rest, "Upgrading ") ||
               startsWith(rest, "Reinstalling ") ||
               startsWith(rest, "Downgrading ")) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Installing);
    } else if (startsWith(rest, "Removing ") || startsWith(rest, "Erasing ")) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Removing);
    } else if (startsWith(rest, "Cleanup ") ||
               startsWith(rest, "Verify packages") ||
               startsWith(rest, "Obsoleting ")) {
      downloadingSection_ = false;
      inTransaction_ = true;
      setStage(DnfStage::Cleanup);
    } else if (downloadingSection_ ||
               progress_.stage == DnfStage::Downloading ||
               (!inTransaction_ &&
                (progress_.stage == DnfStage::Resolving ||
                 progress_.stage == DnfStage::Authenticating))) {
      downloadingSection_ = true;
      setStage(DnfStage::Downloading);
    } else if (progress_.stage == DnfStage::Preparing &&
               action_ == PackageAction::Install) {
      setStage(DnfStage::Installing);
    } else if (progress_.stage == DnfStage::Preparing &&
               action_ == PackageAction::Remove) {
      setStage(DnfStage::Removing);
    }

    progress_.completedItems = done;
    progress_.totalItems = total;
    if (hasPct) {
      progress_.stageProgress =
          std::clamp((static_cast<double>(std::max(0, done - 1)) + pct) /
                         static_cast<double>(total),
                     0.0, 1.0);
    } else {
      progress_.stageProgress =
          std::clamp(static_cast<double>(done) / static_cast<double>(total),
                     0.0, 1.0);
    }
    std::string_view itemSource = stripOptionalActionPrefix(rest);
    if (progress_.stage == DnfStage::RunningScriptlets) {
      size_t colon = rest.find(':');
      if (colon != std::string_view::npos)
        itemSource = rest.substr(colon + 1);
    }
    std::string item = extractItemName(itemSource);
    if (!item.empty())
      progress_.currentItem = std::move(item);
    updateOverallProgress();
    return;
  }

  // Non-indexed in-transaction stage lines (e.g. dnf5 summary/action lines).
  if (inTransaction_) {
    if (startsWith(line, "Installing ") || startsWith(line, "Upgrading ") ||
        startsWith(line, "Reinstalling ") || startsWith(line, "Downgrading ")) {
      setStage(DnfStage::Installing);
      progress_.currentItem = extractItemName(stripOptionalActionPrefix(line));
      double pct = 0.0;
      if (parsePercentage(line, pct))
        progress_.stageProgress = pct;
      updateOverallProgress();
      return;
    }
    if (startsWith(line, "Removing ") || startsWith(line, "Erasing ")) {
      setStage(DnfStage::Removing);
      progress_.currentItem = extractItemName(stripOptionalActionPrefix(line));
      double pct = 0.0;
      if (parsePercentage(line, pct))
        progress_.stageProgress = pct;
      updateOverallProgress();
      return;
    }
    if (startsWith(line, "Cleanup ") || startsWith(line, "Verify packages") ||
        startsWith(line, "Obsoleting ")) {
      setStage(DnfStage::Cleanup);
      progress_.currentItem = extractItemName(stripOptionalActionPrefix(line));
      double pct = 0.0;
      if (parsePercentage(line, pct))
        progress_.stageProgress = pct;
      updateOverallProgress();
      return;
    }
  }

  // Percentage updates during repo loading or download totals.
  double pct = 0.0;
  if (parsePercentage(line, pct)) {
    if (progress_.stage == DnfStage::LoadingMetadata) {
      progress_.stageProgress = pct;
      updateOverallProgress();
    } else if (downloadingSection_ && startsWith(line, "Total")) {
      progress_.stageProgress = pct;
      updateOverallProgress();
    } else if (downloadingSection_) {
      progress_.stageProgress = pct;
      updateOverallProgress();
    }
  }
}

void DnfOutputParser::finish(int exitCode) {
  if (finished_)
    return;
  if (!lineBuffer_.empty()) {
    feedLine(lineBuffer_);
    lineBuffer_.clear();
  }
  finished_ = true;
  progress_.waitingForLock = false;
  if (exitCode == 0 && !progress_.authFailed) {
    setStage(DnfStage::Completed);
    progress_.stageProgress = 1.0;
    progress_.overallProgress = 1.0;
  } else {
    setStage(DnfStage::Failed);
    if (progress_.errorMessage.empty()) {
      if (progress_.authFailed) {
        progress_.errorMessage = "Incorrect sudo password. Please try again.";
      } else {
        progress_.errorMessage =
            "dnf exited with code " + std::to_string(exitCode) + ".";
      }
    }
  }
}

} // namespace lpkg
