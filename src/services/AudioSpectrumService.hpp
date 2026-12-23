#pragma once

#include <complex>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace lbar {

class AudioSpectrumService {
public:
  static constexpr size_t kNumBands = 48;

  AudioSpectrumService();
  ~AudioSpectrumService();

  AudioSpectrumService(const AudioSpectrumService &) = delete;
  AudioSpectrumService &operator=(const AudioSpectrumService &) = delete;

  void start();
  void stop();
  bool isRunning() const { return pid_ > 0 || pipeFd_ >= 0; }

  int fd() const { return pipeFd_; }
  void processEvents();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  const std::vector<double> &bands() const { return displayBands_; }
  bool hasEnergy() const;

  void setSnapshotBands(std::vector<double> bands);
  bool parseCavaLineForTest(std::string_view line);

  std::function<void()> onUpdated;

private:
  enum class Backend { None, Cava, PipeWireCat };

  bool startCava();
  bool startPwCat();
  void closePipeAndReap();
  void removeConfigFile();
  void processCavaBytes(const char *data, size_t len);
  bool parseCavaLine(std::string_view line, uint64_t nowMs);
  void processPcmBytes(const char *data, size_t len);
  void computeFftBands(uint64_t nowMs);

  Backend backend_ = Backend::None;
  pid_t pid_ = -1;
  int pipeFd_ = -1;
  std::string configPath_;

  std::vector<double> targetBands_;
  std::vector<double> displayBands_;
  std::string lineBuf_;

  // PipeWire s16 PCM -> 1024-point Hann-windowed radix-2 FFT fallback
  static constexpr size_t kFftSize = 1024;
  std::vector<uint8_t> pcmBytes_;
  std::vector<double> pcmRing_;
  size_t pcmWritePos_ = 0;
  size_t pcmSinceFft_ = 0;
  std::vector<double> hannWindow_;
  std::vector<std::complex<double>> fftBuf_;
  bool triedPwFallback_ = false;
  bool receivedAnyFrame_ = false;
  bool snapshotMode_ = false;

  uint64_t lastFrameMs_ = 0;
  uint64_t lastTickMs_ = 0;
  uint64_t retryAtMs_ = 0;
};

} // namespace lbar
