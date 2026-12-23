#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lbar {

struct QuickTileManifest {
  std::string id;
  std::string name;
  std::string icon = "apps";
  std::string iconOff;
  std::string tooltip;
  std::string kind = "action"; // "action" or "toggle"
  int defaultSize = 1;         // 1 or 2
  bool showInClassic = false;
  bool enabled = true;
  bool closeSidebarOnClick = false;
  std::string checkAvailable;
  std::string process;
  std::string statusCommand;
  std::string statusTextCommand;
  std::string statusOn = "On";
  std::string statusOff = "Off";
  std::string command;
  std::string toggleCommand;
  std::string onCommand;
  std::string offCommand;
  std::string menuCommand;
  int pollIntervalMs = 0;
  std::string sourcePath;
};

struct QuickTileManifestSet {
  std::vector<QuickTileManifest> tiles;
  std::unordered_map<std::string, size_t> indexById;
  std::unordered_set<std::string> disabledIds;
};

std::vector<std::string> defaultTileManifestDirs();
QuickTileManifestSet
loadTileManifestsFromDirs(const std::vector<std::string> &dirs);

} // namespace lbar
