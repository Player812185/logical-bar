#include "services/ResourceUsageService.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace lbar {

void ResourceUsageService::init(int updateIntervalMs, int historyLen) {
  intervalMs_ = std::max(500, updateIntervalMs);
  historyLen_ = std::max(10, historyLen);
  pollNow();
  nextPollMs_ = steadyNowMs() + static_cast<uint64_t>(intervalMs_);
}

void ResourceUsageService::setUpdateInterval(int ms) {
  intervalMs_ = std::max(500, ms);
}

void ResourceUsageService::pollNow() {
  {
    std::ifstream f("/proc/meminfo");
    std::string line;
    double memTot = 0, memAvail = 0, swapTot = 0, swapFree = 0;
    while (std::getline(f, line)) {
      std::istringstream ss(line);
      std::string key;
      double val = 0;
      ss >> key >> val;
      if (key == "MemTotal:")
        memTot = val;
      else if (key == "MemAvailable:")
        memAvail = val;
      else if (key == "SwapTotal:")
        swapTot = val;
      else if (key == "SwapFree:")
        swapFree = val;
    }
    data_.memoryTotalKB = std::max(1.0, memTot);
    data_.memoryFreeKB = std::clamp(memAvail, 0.0, data_.memoryTotalKB);
    data_.memoryUsedKB = data_.memoryTotalKB - data_.memoryFreeKB;
    data_.memoryUsedPct = data_.memoryUsedKB / data_.memoryTotalKB;

    data_.swapTotalKB = std::max(0.0, swapTot);
    data_.swapFreeKB = std::clamp(swapFree, 0.0, data_.swapTotalKB);
    data_.swapUsedKB = data_.swapTotalKB - data_.swapFreeKB;
    data_.swapUsedPct = (data_.swapTotalKB > 0.0)
                            ? (data_.swapUsedKB / data_.swapTotalKB)
                            : 0.0;
  }

  {
    std::ifstream f("/proc/stat");
    std::string cpuTag;
    uint64_t vals[10]{};
    if (f >> cpuTag && cpuTag == "cpu") {
      uint64_t total = 0;
      for (int i = 0; i < 7; ++i) {
        if (!(f >> vals[i]))
          vals[i] = 0;
        total += vals[i];
      }
      uint64_t idle = vals[3];
      if (hasPrevCpu_) {
        uint64_t td = total - prevTotal_;
        uint64_t id = idle - prevIdle_;
        data_.cpuUsage =
            (td > 0) ? std::clamp(1.0 - static_cast<double>(id) / td, 0.0, 1.0)
                     : 0.0;
      }
      prevTotal_ = total;
      prevIdle_ = idle;
      hasPrevCpu_ = true;
    }
  }

  {
    std::ifstream f("/proc/uptime");
    double up = 0.0;
    if (f >> up) {
      data_.uptimeSeconds = up;
      data_.uptimeFormatted = formatUptime(up);
    }
  }

  auto pushHist = [&](std::vector<double> &v, double x) {
    v.push_back(x);
    if (static_cast<int>(v.size()) > historyLen_)
      v.erase(v.begin());
  };
  pushHist(memHistory_, data_.memoryUsedPct);
  pushHist(swapHistory_, data_.swapUsedPct);
  pushHist(cpuHistory_, data_.cpuUsage);

  if (onUpdated)
    onUpdated();
}

void ResourceUsageService::tick(uint64_t nowMs) {
  if (nowMs >= nextPollMs_) {
    pollNow();
    nextPollMs_ = nowMs + static_cast<uint64_t>(intervalMs_);
  }
}

uint64_t ResourceUsageService::nextWakeupMs(uint64_t nowMs) const {
  return (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
}

} // namespace lbar
