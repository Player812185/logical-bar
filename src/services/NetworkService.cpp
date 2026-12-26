#include "services/NetworkService.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace lbar {

std::string NetworkState::materialSymbol() const {
  if (ethernet)
    return "lan";
  if (wifiEnabled && wifiStatus == "connected") {
    if (networkStrength > 83)
      return "signal_wifi_4_bar";
    if (networkStrength > 67)
      return "network_wifi";
    if (networkStrength > 50)
      return "network_wifi_3_bar";
    if (networkStrength > 33)
      return "network_wifi_2_bar";
    if (networkStrength > 17)
      return "network_wifi_1_bar";
    return "signal_wifi_0_bar";
  }
  if (wifiStatus == "connecting")
    return "signal_wifi_statusbar_not_connected";
  if (wifiStatus == "disconnected")
    return "wifi_find";
  if (wifiStatus == "disabled")
    return "signal_wifi_off";
  return "signal_wifi_bad";
}

NetworkService::NetworkService(ProcessRunner &runner) : runner_(runner) {}
NetworkService::~NetworkService() { *alive_ = false; }

void NetworkService::init() {
  refresh();
  nextPollMs_ = steadyNowMs() + 5000;
}

void NetworkService::refresh() {
  if (polling_)
    return;
  polling_ = true;
  auto alive = alive_;
  runner_.runShellAsync(
      "LC_ALL=C nmcli -t -f TYPE,STATE d status 2>/dev/null; echo '---CON---';"
      "LC_ALL=C nmcli -t -f CONNECTIVITY g 2>/dev/null; echo '---RAD---';"
      "LC_ALL=C nmcli radio wifi 2>/dev/null; echo '---NAM---';"
      "LC_ALL=C nmcli -t -f NAME c show --active 2>/dev/null | head -1; echo '---STR---';"
      "LC_ALL=C nmcli -f IN-USE,SIGNAL device wifi 2>/dev/null | awk '/^\\*/{print $2; exit}'",
      [this, alive](int, std::string out) {
        if (!*alive)
          return;
        polling_ = false;
        auto cut = [&](const std::string &marker, size_t &pos) -> std::string {
          size_t m = out.find(marker, pos);
          if (m == std::string::npos) {
            std::string r = out.substr(pos);
            pos = out.size();
            return trimCopy(r);
          }
          std::string r = out.substr(pos, m - pos);
          pos = m + marker.size();
          return trimCopy(r);
        };
        size_t pos = 0;
        std::string devStatus = cut("---CON---", pos);
        std::string conn = cut("---RAD---", pos);
        std::string radio = cut("---NAM---", pos);
        std::string name = cut("---STR---", pos);
        std::string strength = trimCopy(out.substr(pos));

        bool nextWifiEnabled = (radio == "enabled");
        int nextStrength = 0;
        try {
          nextStrength = strength.empty() ? 0 : std::stoi(strength);
        } catch (...) {
          nextStrength = 0;
        }

        bool hasEth = false;
        bool hasWifi = false;
        std::string wStat = "disconnected";
        std::istringstream ss(devStatus);
        std::string line;
        while (std::getline(ss, line)) {
          if (line.find("ethernet") != std::string::npos &&
              line.find(":connected") != std::string::npos) {
            hasEth = true;
          } else if (line.find("wifi:") != std::string::npos) {
            if (line.find("disconnected") != std::string::npos)
              wStat = "disconnected";
            else if (line.find(":connected") != std::string::npos) {
              hasWifi = true;
              wStat = (conn == "limited") ? "limited" : "connected";
              if (conn == "limited")
                hasWifi = false;
            } else if (line.find("connecting") != std::string::npos)
              wStat = "connecting";
            else if (line.find("unavailable") != std::string::npos)
              wStat = "disabled";
          }
        }
        bool changed = (state_.wifiEnabled != nextWifiEnabled ||
                        state_.networkName != name ||
                        state_.networkStrength != nextStrength ||
                        state_.ethernet != hasEth || state_.wifi != hasWifi ||
                        state_.wifiStatus != wStat);
        state_.wifiEnabled = nextWifiEnabled;
        state_.networkName = std::move(name);
        state_.networkStrength = nextStrength;
        state_.ethernet = hasEth;
        state_.wifi = hasWifi;
        state_.wifiStatus = std::move(wStat);
        if (changed && onChanged)
          onChanged();
      });
}

void NetworkService::tick(uint64_t nowMs) {
  if (nowMs >= nextPollMs_) {
    nextPollMs_ = nowMs + 5000;
    refresh();
  }
}

uint64_t NetworkService::nextWakeupMs(uint64_t nowMs) const {
  return (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
}

void NetworkService::enableWifi(bool enable) {
  state_.wifiEnabled = enable;
  auto alive = alive_;
  runner_.spawnDetachedAsync(
      {"nmcli", "radio", "wifi", enable ? "on" : "off"},
      [this, alive](bool, std::string) {
        if (*alive)
          refresh();
      });
  if (onChanged)
    onChanged();
}

void NetworkService::toggleWifi() { enableWifi(!state_.wifiEnabled); }

void NetworkService::rescanWifi() {
  state_.wifiScanning = true;
  if (onChanged)
    onChanged();
  auto alive = alive_;
  runner_.runShellAsync(
      "LC_ALL=C nmcli -t -f TYPE,NAME connection show 2>/dev/null; echo '---SAVED---';"
      "LC_ALL=C nmcli -g ACTIVE,SIGNAL,FREQ,SSID,BSSID,SECURITY dev wifi list --rescan yes 2>/dev/null",
      [this, alive](int, std::string out) {
        if (!*alive)
          return;
        state_.wifiScanning = false;

        std::string savedSection;
        std::string wifiSection = out;
        size_t marker = out.find("---SAVED---");
        if (marker != std::string::npos) {
          savedSection = out.substr(0, marker);
          wifiSection = out.substr(marker + 11);
        }

        std::set<std::string> savedSet;
        {
          std::istringstream sss(savedSection);
          std::string sline;
          while (std::getline(sss, sline)) {
            if (sline.empty())
              continue;
            size_t col = std::string::npos;
            for (size_t i = 0; i < sline.size(); ++i) {
              if (sline[i] == '\\' && i + 1 < sline.size()) {
                ++i;
                continue;
              }
              if (sline[i] == ':') {
                col = i;
                break;
              }
            }
            if (col == std::string::npos)
              continue;
            std::string type = sline.substr(0, col);
            if (type.find("wireless") == std::string::npos)
              continue;
            std::string rawName = sline.substr(col + 1);
            std::string name;
            name.reserve(rawName.size());
            for (size_t i = 0; i < rawName.size(); ++i) {
              if (rawName[i] == '\\' && i + 1 < rawName.size()) {
                name.push_back(rawName[i + 1]);
                ++i;
              } else {
                name.push_back(rawName[i]);
              }
            }
            if (!name.empty())
              savedSet.insert(std::move(name));
          }
        }

        std::map<std::string, WifiAccessPoint> bySsid;
        std::istringstream ss(wifiSection);
        std::string line;
        while (std::getline(ss, line)) {
          if (line.empty())
            continue;
          // Replace escaped colons
          std::string tmp;
          for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '\\' && i + 1 < line.size() && line[i + 1] == ':') {
              tmp.push_back('\x01');
              ++i;
            } else {
              tmp.push_back(line[i]);
            }
          }
          std::vector<std::string> parts;
          size_t start = 0;
          while (start <= tmp.size()) {
            size_t c = tmp.find(':', start);
            std::string tok = (c == std::string::npos) ? tmp.substr(start)
                                                      : tmp.substr(start, c - start);
            for (char &ch : tok) {
              if (ch == '\x01')
                ch = ':';
            }
            parts.push_back(std::move(tok));
            if (c == std::string::npos)
              break;
            start = c + 1;
          }
          if (parts.size() < 4 || parts[3].empty())
            continue;
          WifiAccessPoint ap;
          ap.active = (parts[0] == "yes");
          try {
            ap.strength = std::stoi(parts[1]);
          } catch (...) {
          }
          try {
            ap.frequency = std::stoi(parts[2]);
          } catch (...) {
          }
          ap.ssid = parts[3];
          if (parts.size() >= 5)
            ap.bssid = parts[4];
          if (parts.size() >= 6)
            ap.security = parts[5];
          ap.saved = ap.active || (savedSet.count(ap.ssid) > 0);

          auto it = bySsid.find(ap.ssid);
          if (it == bySsid.end() || (ap.active && !it->second.active) ||
              (!it->second.active && !ap.active &&
               ap.strength > it->second.strength)) {
            bySsid[ap.ssid] = std::move(ap);
          }
        }
        state_.wifiNetworks.clear();
        for (auto &[k, v] : bySsid)
          state_.wifiNetworks.push_back(std::move(v));
        std::sort(state_.wifiNetworks.begin(), state_.wifiNetworks.end(),
                  [](const WifiAccessPoint &a, const WifiAccessPoint &b) {
                    if (a.active != b.active)
                      return a.active;
                    if (a.saved != b.saved)
                      return a.saved;
                    return a.strength > b.strength;
                  });
        if (onChanged)
          onChanged();
      });
}

void NetworkService::clearError() {
  state_.lastErrorSsid.clear();
  state_.lastErrorMsg.clear();
}

void NetworkService::connectToWifi(const std::string &ssid,
                                   const std::string &password) {
  bool isSaved = false;
  for (const auto &n : state_.wifiNetworks) {
    if (n.ssid == ssid) {
      isSaved = n.saved;
      break;
    }
  }
  state_.connectingSsid = ssid;
  clearError();
  if (onChanged)
    onChanged();

  std::vector<std::string> args;
  if (password.empty() && isSaved) {
    args = {"nmcli", "connection", "up", "id", ssid};
  } else {
    args = {"nmcli", "dev", "wifi", "connect", ssid};
    if (!password.empty()) {
      args.push_back("password");
      args.push_back(password);
    }
  }
  auto alive = alive_;
  runner_.runAsync(args, [this, alive, ssid](int code, std::string out) {
    if (!*alive)
      return;
    if (state_.connectingSsid == ssid)
      state_.connectingSsid.clear();
    if (code != 0) {
      state_.lastErrorSsid = ssid;
      std::string low = toLowerCopy(out);
      if (low.find("secret") != std::string::npos ||
          low.find("password") != std::string::npos ||
          low.find("auth") != std::string::npos) {
        state_.lastErrorMsg = "Wrong password";
      } else {
        state_.lastErrorMsg = "Wrong password or connection failed";
      }
    }
    refresh();
    rescanWifi();
    if (onChanged)
      onChanged();
  });
}

void NetworkService::disconnectWifi(const std::string &ssid) {
  state_.connectingSsid = ssid;
  clearError();
  if (onChanged)
    onChanged();
  auto alive = alive_;
  runner_.runAsync({"nmcli", "connection", "down", "id", ssid},
                   [this, alive, ssid](int, std::string) {
                     if (!*alive)
                       return;
                     if (state_.connectingSsid == ssid)
                       state_.connectingSsid.clear();
                     refresh();
                     rescanWifi();
                     if (onChanged)
                       onChanged();
                   });
}

void NetworkService::forgetWifi(const std::string &ssid) {
  state_.connectingSsid = ssid;
  clearError();
  if (onChanged)
    onChanged();
  auto alive = alive_;
  runner_.runAsync({"nmcli", "connection", "delete", "id", ssid},
                   [this, alive, ssid](int, std::string) {
                     if (!*alive)
                       return;
                     if (state_.connectingSsid == ssid)
                       state_.connectingSsid.clear();
                     refresh();
                     rescanWifi();
                     if (onChanged)
                       onChanged();
                   });
}

} // namespace lbar
