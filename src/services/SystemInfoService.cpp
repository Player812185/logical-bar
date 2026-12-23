#include "services/SystemInfoService.hpp"
#include "core/Types.hpp"

#include <fstream>
#include <pwd.h>
#include <unistd.h>

namespace lbar {

void SystemInfoService::init() {
  if (auto *pw = getpwuid(getuid()); pw && pw->pw_name) {
    data_.username = pw->pw_name;
  }

  std::ifstream f("/etc/os-release");
  std::string all;
  std::string line;
  while (std::getline(f, line)) {
    all += line + "\n";
    auto stripQuotes = [](std::string v) {
      v = trimCopy(v);
      if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') ||
                            (v.front() == '\'' && v.back() == '\''))) {
        return v.substr(1, v.size() - 2);
      }
      return v;
    };
    if (line.rfind("PRETTY_NAME=", 0) == 0) {
      data_.distroName = stripQuotes(line.substr(12));
    } else if (line.rfind("ID=", 0) == 0) {
      data_.distroId = toLowerCopy(stripQuotes(line.substr(3)));
    }
  }

  const auto &id = data_.distroId;
  if (id == "artix" || id == "arch")
    data_.distroIcon = "arch-symbolic";
  else if (id == "manjaro")
    data_.distroIcon = "manjaro-symbolic";
  else if (id == "endeavouros")
    data_.distroIcon = "endeavouros-symbolic";
  else if (id == "cachyos")
    data_.distroIcon = "cachyos-symbolic";
  else if (id == "nixos")
    data_.distroIcon = "nixos-symbolic";
  else if (id == "fedora")
    data_.distroIcon = "fedora-symbolic";
  else if (id == "linuxmint" || id == "ubuntu" || id == "zorin" ||
           id == "popos")
    data_.distroIcon = "ubuntu-symbolic";
  else if (id == "debian" || id == "raspbian" || id == "kali")
    data_.distroIcon = "debian-symbolic";
  else if (id == "funtoo" || id == "gentoo")
    data_.distroIcon = "gentoo-symbolic";
  else
    data_.distroIcon = "linux-symbolic";

  if (toLowerCopy(all).find("nyarch") != std::string::npos) {
    data_.distroIcon = "nyarch-symbolic";
  }
}

} // namespace lbar
