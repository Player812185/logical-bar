#include "services/ResourceUsageService.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace lbar {

void ResourceUsageService::init(int updateIntervalMs, int historyLen) {
  (void)historyLen;
  intervalMs_ = std::max(500, updateIntervalMs);
  pollNow();
  nextPollMs_ = steadyNowMs() + static_cast<uint64_t>(intervalMs_);
}

void ResourceUsageService::setUpdateInterval(int ms) {
  intervalMs_ = std::max(500, ms);
}

void ResourceUsageService::pollNow() {
  ResourceUsageData prev = data_;

  {
    std::ifstream f("/proc/meminfo");
    std::string line;
    double memTot = 0, memAvail = 0, swapTot = 0, swapFree = 0;
    int foundMask = 0;
    while (foundMask != 0x0f && std::getline(f, line)) {
      const char *s = line.c_str();
      if (std::strncmp(s, "MemTotal:", 9) == 0) {
        memTot = std::strtod(s + 9, nullptr);
        foundMask |= 1;
      } else if (std::strncmp(s, "MemAvailable:", 13) == 0) {
        memAvail = std::strtod(s + 13, nullptr);
        foundMask |= 2;
      } else if (std::strncmp(s, "SwapTotal:", 10) == 0) {
        swapTot = std::strtod(s + 10, nullptr);
        foundMask |= 4;
      } else if (std::strncmp(s, "SwapFree:", 9) == 0) {
        swapFree = std::strtod(s + 9, nullptr);
        foundMask |= 8;
      }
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
      if (hasPrevCpu_ && total > prevTotal_ && idle >= prevIdle_ &&
          (total - prevTotal_) >= (idle - prevIdle_)) {
        uint64_t td = total - prevTotal_;
        uint64_t id = idle - prevIdle_;
        data_.cpuUsage =
            std::clamp(1.0 - static_cast<double>(id) / td, 0.0, 1.0);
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

  constexpr double kKbPerGb = 1024.0 * 1024.0;
  bool changed =
      (std::llround(data_.cpuUsage * 100.0) !=
       std::llround(prev.cpuUsage * 100.0)) ||
      (std::llround(data_.memoryUsedPct * 100.0) !=
       std::llround(prev.memoryUsedPct * 100.0)) ||
      (std::llround(data_.swapUsedPct * 100.0) !=
       std::llround(prev.swapUsedPct * 100.0)) ||
      (std::llround((data_.memoryUsedKB / kKbPerGb) * 10.0) !=
       std::llround((prev.memoryUsedKB / kKbPerGb) * 10.0)) ||
      (std::llround((data_.swapUsedKB / kKbPerGb) * 10.0) !=
       std::llround((prev.swapUsedKB / kKbPerGb) * 10.0)) ||
      (data_.uptimeFormatted != prev.uptimeFormatted) ||
      ((data_.swapTotalKB > 0.0) != (prev.swapTotalKB > 0.0));

  if (changed && onUpdated)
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
