#pragma once

#include <string>

namespace lbar {

struct SystemInfoData {
  std::string distroName = "Linux";
  std::string distroId = "linux";
  std::string distroIcon = "linux-symbolic";
  std::string username = "user";
};

class SystemInfoService {
public:
  void init();
  const SystemInfoData &data() const { return data_; }

private:
  SystemInfoData data_{};
};

} // namespace lbar
