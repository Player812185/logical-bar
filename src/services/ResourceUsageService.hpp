#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lbar {

struct ResourceUsageData {
  double memoryTotalKB = 1.0;
  double memoryFreeKB = 0.0;
  double memoryUsedKB = 0.0;
  double memoryUsedPct = 0.0;

  double swapTotalKB = 0.0;
  double swapFreeKB = 0.0;
  double swapUsedKB = 0.0;
  double swapUsedPct = 0.0;

  double cpuUsage = 0.0;
  double uptimeSeconds = 0.0;
  std::string uptimeFormatted = "0m";
};

class ResourceUsageService {
public:
  void init(int updateIntervalMs = 3000, int historyLen = 60);
  void setUpdateInterval(int ms);
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void pollNow();

  const ResourceUsageData &data() const { return data_; }
  void setSnapshotData(const ResourceUsageData &d) { data_ = d; }

  std::function<void()> onUpdated;

private:
  ResourceUsageData data_{};
  int intervalMs_ = 3000;
  int historyLen_ = 60;
  uint64_t nextPollMs_ = 0;

  bool hasPrevCpu_ = false;
  uint64_t prevTotal_ = 0;
  uint64_t prevIdle_ = 0;

  std::vector<double> cpuHistory_;
  std::vector<double> memHistory_;
  std::vector<double> swapHistory_;
};

} // namespace lbar
