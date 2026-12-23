#include "services/DesktopEntries.hpp"
#include "core/Types.hpp"

#include <filesystem>
#include <fstream>
#include <regex>

namespace fs = std::filesystem;

namespace lbar {

void DesktopEntries::init() { reload(); }

void DesktopEntries::reload() {
  entries_.clear();
  byIdLower_.clear();
  byWmClassLower_.clear();
  guessCache_.clear();

  scanDir(homeDir() + "/.local/share/applications");
  scanDir("/usr/local/share/applications");
  scanDir("/usr/share/applications");
  scanDir("/var/lib/flatpak/exports/share/applications");
  scanDir(homeDir() + "/.local/share/flatpak/exports/share/applications");
}

void DesktopEntries::scanDir(const std::string &dirPath) {
  std::error_code ec;
  if (!fs::is_directory(dirPath, ec))
    return;
  for (const auto &entry : fs::directory_iterator(dirPath, ec)) {
    if (!entry.is_regular_file(ec))
      continue;
    auto path = entry.path();
    if (path.extension() != ".desktop")
      continue;
    std::ifstream f(path);
    if (!f.is_open())
      continue;
    bool inDesktop = false;
    DesktopEntryInfo info;
    info.id = path.stem().string();
    std::string line;
    while (std::getline(f, line)) {
      std::string t = trimCopy(line);
      if (t.empty() || t[0] == '#')
        continue;
      if (t[0] == '[') {
        inDesktop = (t == "[Desktop Entry]");
        continue;
      }
      if (!inDesktop)
        continue;
      size_t eq = t.find('=');
      if (eq == std::string::npos)
        continue;
      std::string k = trimCopy(t.substr(0, eq));
      std::string v = trimCopy(t.substr(eq + 1));
      if (k == "Name" && info.name.empty())
        info.name = v;
      else if (k == "Icon" && info.icon.empty())
        info.icon = v;
      else if (k == "StartupWMClass")
        info.startupWmClass = v;
    }
    if (!info.icon.empty()) {
      std::string idL = toLowerCopy(info.id);
      if (byIdLower_.find(idL) == byIdLower_.end()) {
        byIdLower_[idL] = info.icon;
      }
      if (!info.startupWmClass.empty()) {
        std::string wmL = toLowerCopy(info.startupWmClass);
        if (byWmClassLower_.find(wmL) == byWmClassLower_.end()) {
          byWmClassLower_[wmL] = info.icon;
        }
      }
      entries_.push_back(std::move(info));
    }
  }
}

std::string DesktopEntries::guessIcon(
    const std::string &appId,
    const std::function<bool(const std::string &)> &iconExists) const {
  if (appId.empty())
    return "application-x-executable";
  auto cit = guessCache_.find(appId);
  if (cit != guessCache_.end())
    return cit->second;

  auto cacheAndReturn = [&](const std::string &res) {
    guessCache_[appId] = res;
    return res;
  };

  std::string lower = toLowerCopy(appId);
  if (auto it = byIdLower_.find(lower); it != byIdLower_.end())
    return cacheAndReturn(it->second);
  if (auto it = byWmClassLower_.find(lower); it != byWmClassLower_.end())
    return cacheAndReturn(it->second);

  // Exact AppSearch.qml substitutions
  static const std::unordered_map<std::string, std::string> kSubs = {
      {"code-url-handler", "visual-studio-code"},
      {"code", "visual-studio-code"},
      {"gnome-tweaks", "org.gnome.tweaks"},
      {"pavucontrol-qt", "pavucontrol"},
      {"wps", "wps-office2019-kprometheus"},
      {"wpsoffice", "wps-office2019-kprometheus"},
      {"footclient", "foot"},
  };
  if (auto it = kSubs.find(lower); it != kSubs.end())
    return cacheAndReturn(it->second);

  if (lower.rfind("steam_app_", 0) == 0)
    return cacheAndReturn("steam_icon_" + lower.substr(10));
  if (appId.find("Minecraft") != std::string::npos)
    return cacheAndReturn("minecraft");
  if (lower.find("polkit") != std::string::npos ||
      lower.find("gcr.prompter") != std::string::npos)
    return cacheAndReturn("system-lock-screen");

  if (iconExists(appId))
    return cacheAndReturn(appId);
  if (iconExists(lower))
    return cacheAndReturn(lower);

  size_t lastDot = appId.rfind('.');
  if (lastDot != std::string::npos && lastDot + 1 < appId.size()) {
    std::string rev = appId.substr(lastDot + 1);
    if (iconExists(rev))
      return cacheAndReturn(rev);
    std::string revL = toLowerCopy(rev);
    if (iconExists(revL))
      return cacheAndReturn(revL);
  }

  std::string kebab = lower;
  for (char &c : kebab) {
    if (c == ' ' || c == '_')
      c = '-';
  }
  if (iconExists(kebab))
    return cacheAndReturn(kebab);

  // Substring search in desktop entries
  for (const auto &e : entries_) {
    std::string idL = toLowerCopy(e.id);
    std::string nmL = toLowerCopy(e.name);
    if ((idL.find(lower) != std::string::npos ||
         nmL.find(lower) != std::string::npos) &&
        iconExists(e.icon)) {
      return cacheAndReturn(e.icon);
    }
  }

  return cacheAndReturn("application-x-executable");
}

} // namespace lbar
