#pragma once

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace lbar {

struct DesktopEntryInfo {
  std::string id;
  std::string idLower;
  std::string name;
  std::string nameLower;
  std::string icon;
  std::string startupWmClass;
};

class DesktopEntries {
public:
  void init();
  void reload();
  std::string
  guessIcon(const std::string &appId,
            const std::function<bool(const std::string &)> &iconExists) const;

private:
  void scanDir(const std::string &dirPath);
  std::vector<DesktopEntryInfo> entries_;
  std::unordered_map<std::string, std::string> byIdLower_;
  std::unordered_map<std::string, std::string> byWmClassLower_;
  mutable std::unordered_map<std::string, std::string> guessCache_;
};

} // namespace lbar
