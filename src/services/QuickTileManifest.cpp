#include "services/QuickTileManifest.hpp"

#include "core/Types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace lbar {

#ifndef LOGICAL_BAR_SYSCONF_DIR
#define LOGICAL_BAR_SYSCONF_DIR "/etc/logical-bar"
#endif

#ifndef LOGICAL_BAR_DATADIR
#define LOGICAL_BAR_DATADIR "/usr/share/logical-bar"
#endif

namespace {

std::string getStrField(const json &obj, const char *key,
                        const std::string &def = "") {
  auto it = obj.find(key);
  return (it != obj.end() && it->is_string()) ? it->get<std::string>() : def;
}

bool getBoolField(const json &obj, const char *key, bool def) {
  auto it = obj.find(key);
  return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
}

int getIntField(const json &obj, const char *key, int def) {
  auto it = obj.find(key);
  return (it != obj.end() && it->is_number()) ? it->get<int>() : def;
}

void applyManifestOverlay(QuickTileManifest &dst, const json &obj,
                          const std::string &sourcePath) {
  if (obj.contains("name") && obj["name"].is_string())
    dst.name = obj["name"].get<std::string>();
  if (obj.contains("icon") && obj["icon"].is_string())
    dst.icon = obj["icon"].get<std::string>();
  if (obj.contains("iconOff") && obj["iconOff"].is_string())
    dst.iconOff = obj["iconOff"].get<std::string>();
  if (obj.contains("tooltip") && obj["tooltip"].is_string())
    dst.tooltip = obj["tooltip"].get<std::string>();
  if (obj.contains("kind") && obj["kind"].is_string()) {
    std::string k = toLowerCopy(obj["kind"].get<std::string>());
    dst.kind = (k == "toggle") ? "toggle" : "action";
  }
  if (obj.contains("defaultSize") && obj["defaultSize"].is_number())
    dst.defaultSize = std::clamp(obj["defaultSize"].get<int>(), 1, 2);
  if (obj.contains("showInClassic") && obj["showInClassic"].is_boolean())
    dst.showInClassic = obj["showInClassic"].get<bool>();
  if (obj.contains("enabled") && obj["enabled"].is_boolean())
    dst.enabled = obj["enabled"].get<bool>();
  if (obj.contains("closeSidebarOnClick") &&
      obj["closeSidebarOnClick"].is_boolean())
    dst.closeSidebarOnClick = obj["closeSidebarOnClick"].get<bool>();
  if (obj.contains("checkAvailable") && obj["checkAvailable"].is_string())
    dst.checkAvailable = obj["checkAvailable"].get<std::string>();
  if (obj.contains("process") && obj["process"].is_string())
    dst.process = obj["process"].get<std::string>();
  if (obj.contains("statusCommand") && obj["statusCommand"].is_string())
    dst.statusCommand = obj["statusCommand"].get<std::string>();
  if (obj.contains("statusTextCommand") && obj["statusTextCommand"].is_string())
    dst.statusTextCommand = obj["statusTextCommand"].get<std::string>();
  if (obj.contains("statusOn") && obj["statusOn"].is_string())
    dst.statusOn = obj["statusOn"].get<std::string>();
  if (obj.contains("statusOff") && obj["statusOff"].is_string())
    dst.statusOff = obj["statusOff"].get<std::string>();
  if (obj.contains("command") && obj["command"].is_string())
    dst.command = obj["command"].get<std::string>();
  if (obj.contains("toggleCommand") && obj["toggleCommand"].is_string())
    dst.toggleCommand = obj["toggleCommand"].get<std::string>();
  if (obj.contains("onCommand") && obj["onCommand"].is_string())
    dst.onCommand = obj["onCommand"].get<std::string>();
  if (obj.contains("offCommand") && obj["offCommand"].is_string())
    dst.offCommand = obj["offCommand"].get<std::string>();
  if (obj.contains("menuCommand") && obj["menuCommand"].is_string())
    dst.menuCommand = obj["menuCommand"].get<std::string>();
  if (obj.contains("pollIntervalMs") && obj["pollIntervalMs"].is_number())
    dst.pollIntervalMs = std::max(0, obj["pollIntervalMs"].get<int>());
  dst.sourcePath = sourcePath;
}

QuickTileManifest parseFreshManifest(const json &obj,
                                     const std::string &fallbackId,
                                     const std::string &sourcePath) {
  QuickTileManifest m;
  m.id = trimCopy(getStrField(obj, "id", fallbackId));
  m.name = getStrField(obj, "name", toTitleCase(m.id));
  m.icon = getStrField(obj, "icon", "apps");
  m.iconOff = getStrField(obj, "iconOff", "");
  m.tooltip = getStrField(obj, "tooltip", "");
  std::string k = toLowerCopy(getStrField(obj, "kind", "action"));
  m.kind = (k == "toggle") ? "toggle" : "action";
  m.defaultSize = std::clamp(getIntField(obj, "defaultSize", 1), 1, 2);
  m.showInClassic = getBoolField(obj, "showInClassic", false);
  m.enabled = getBoolField(obj, "enabled", true);
  m.closeSidebarOnClick = getBoolField(obj, "closeSidebarOnClick", false);
  m.checkAvailable = getStrField(obj, "checkAvailable", "");
  m.process = getStrField(obj, "process", "");
  m.statusCommand = getStrField(obj, "statusCommand", "");
  m.statusTextCommand = getStrField(obj, "statusTextCommand", "");
  m.statusOn = getStrField(obj, "statusOn", "On");
  m.statusOff = getStrField(obj, "statusOff", "Off");
  m.command = getStrField(obj, "command", "");
  m.toggleCommand = getStrField(obj, "toggleCommand", "");
  m.onCommand = getStrField(obj, "onCommand", "");
  m.offCommand = getStrField(obj, "offCommand", "");
  m.menuCommand = getStrField(obj, "menuCommand", "");
  m.pollIntervalMs = std::max(0, getIntField(obj, "pollIntervalMs", 0));
  m.sourcePath = sourcePath;
  return m;
}

} // namespace

std::vector<std::string> defaultTileManifestDirs() {
  return {
      std::string(LOGICAL_BAR_DATADIR) + "/tiles.d",
      std::string(LOGICAL_BAR_SYSCONF_DIR) + "/tiles.d",
      configDir() + "/logical-bar/tiles.d",
  };
}

QuickTileManifestSet
loadTileManifestsFromDirs(const std::vector<std::string> &dirs) {
  std::unordered_map<std::string, QuickTileManifest> merged;
  std::vector<std::string> order;
  std::unordered_set<std::string> disabledIds;

  auto mergeOne = [&](const json &obj, const std::string &fallbackId,
                      const std::string &sourcePath) {
    if (!obj.is_object())
      return;
    std::string id = trimCopy(getStrField(obj, "id", fallbackId));
    if (id.empty())
      return;
    auto it = merged.find(id);
    if (it == merged.end()) {
      QuickTileManifest m = parseFreshManifest(obj, fallbackId, sourcePath);
      if (!m.enabled) {
        disabledIds.insert(id);
      } else {
        disabledIds.erase(id);
      }
      order.push_back(id);
      merged.emplace(id, std::move(m));
    } else {
      applyManifestOverlay(it->second, obj, sourcePath);
      if (it->second.name.empty())
        it->second.name = toTitleCase(id);
      if (!it->second.enabled) {
        disabledIds.insert(id);
      } else {
        disabledIds.erase(id);
      }
    }
  };

  for (const auto &dir : dirs) {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec))
      continue;
    std::vector<fs::path> files;
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
      if (ec)
        break;
      if (!entry.is_regular_file(ec) && !entry.is_symlink(ec))
        continue;
      if (entry.path().extension() == ".json")
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());

    for (const auto &path : files) {
      std::ifstream f(path);
      if (!f.is_open())
        continue;
      try {
        json j = json::parse(f);
        std::string stem = path.stem().string();
        std::string src = path.string();
        if (j.is_object() && j.contains("tiles") && j["tiles"].is_array()) {
          for (const auto &el : j["tiles"]) {
            mergeOne(el, "", src);
          }
        } else if (j.is_array()) {
          for (const auto &el : j) {
            mergeOne(el, "", src);
          }
        } else if (j.is_object()) {
          mergeOne(j, stem, src);
        }
      } catch (...) {
      }
    }
  }

  QuickTileManifestSet out;
  out.disabledIds = std::move(disabledIds);
  for (const auto &id : order) {
    auto it = merged.find(id);
    if (it == merged.end() || !it->second.enabled)
      continue;
    out.indexById[id] = out.tiles.size();
    out.tiles.push_back(std::move(it->second));
  }
  return out;
}

} // namespace lbar
