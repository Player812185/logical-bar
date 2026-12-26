#include "services/AudioSpectrumService.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;

namespace lbar {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr uint64_t kSilenceTimeoutMs = 250;
constexpr double kAttackTauSec = 0.028;
constexpr double kReleaseTauSec = 0.110;
constexpr double kZeroSnap = 0.002;
constexpr double kCavaMaxRange = 1000.0;
constexpr double kSampleRate = 44100.0;
constexpr double kMinFreqHz = 40.0;
constexpr double kMaxFreqHz = 14000.0;

std::string findExecutableInPath(const char *name) {
  const char *pathEnv = std::getenv("PATH");
  if (!pathEnv || !*pathEnv)
    return "";
  std::string_view p(pathEnv);
  size_t start = 0;
  while (start <= p.size()) {
    size_t colon = p.find(':', start);
    std::string_view dir = (colon == std::string_view::npos)
                               ? p.substr(start)
                               : p.substr(start, colon - start);
    if (!dir.empty()) {
      fs::path cand = fs::path(dir) / name;
      if (access(cand.c_str(), X_OK) == 0) {
        return cand.string();
      }
    }
    if (colon == std::string_view::npos)
      break;
    start = colon + 1;
  }
  return "";
}

void fftInPlace(std::vector<std::complex<double>> &buf) {
  size_t n = buf.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1)
      j ^= bit;
    j ^= bit;
    if (i < j)
      std::swap(buf[i], buf[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    double ang = -2.0 * kPi / static_cast<double>(len);
    std::complex<double> wlen(std::cos(ang), std::sin(ang));
    for (size_t i = 0; i < n; i += len) {
      std::complex<double> w(1.0, 0.0);
      size_t half = len >> 1;
      for (size_t j = 0; j < half; ++j) {
        std::complex<double> u = buf[i + j];
        std::complex<double> v = buf[i + j + half] * w;
        buf[i + j] = u + v;
        buf[i + j + half] = u - v;
        w *= wlen;
      }
    }
  }
}

bool spawnStdoutPipe(const std::vector<std::string> &args, pid_t &pidOut,
                     int &fdOut) {
  if (args.empty())
    return false;
  int pipefd[2];
  if (pipe2(pipefd, O_NONBLOCK | O_CLOEXEC) != 0)
    return false;

  // Build argv BEFORE fork() to avoid post-fork heap allocations.
  std::vector<char *> argv;
  argv.reserve(args.size() + 1);
  for (const auto &a : args)
    argv.push_back(const_cast<char *>(a.c_str()));
  argv.push_back(nullptr);

  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return false;
  }
  if (pid == 0) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    // Clear O_NONBLOCK on child stdout so cava/pw-cat writes cleanly.
    int flags = fcntl(pipefd[1], F_GETFL, 0);
    if (flags >= 0)
      fcntl(pipefd[1], F_SETFL, flags & ~O_NONBLOCK);
    dup2(pipefd[1], STDOUT_FILENO);
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO)
        close(devnull);
    }
    if (pipefd[0] > STDERR_FILENO)
      close(pipefd[0]);
    if (pipefd[1] > STDERR_FILENO)
      close(pipefd[1]);

    execvp(argv[0], argv.data());
    _exit(127);
  }

  close(pipefd[1]);
  pidOut = pid;
  fdOut = pipefd[0];
  return true;
}

} // namespace

AudioSpectrumService::AudioSpectrumService()
    : targetBands_(kNumBands, 0.0), displayBands_(kNumBands, 0.0),
      pcmRing_(kFftSize, 0.0), hannWindow_(kFftSize, 0.0),
      fftBuf_(kFftSize) {
  for (size_t i = 0; i < kFftSize; ++i) {
    hannWindow_[i] =
        0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) /
                              static_cast<double>(kFftSize - 1)));
  }
}

AudioSpectrumService::~AudioSpectrumService() { stop(); }

void AudioSpectrumService::start() {
  if (isRunning())
    return;
  snapshotMode_ = false;
  triedPwFallback_ = false;
  receivedAnyFrame_ = false;
  retryAtMs_ = 0;
  lineBuf_.clear();
  pcmBytes_.clear();
  pcmWritePos_ = 0;
  pcmSinceFft_ = 0;
  std::fill(pcmRing_.begin(), pcmRing_.end(), 0.0);
  std::fill(targetBands_.begin(), targetBands_.end(), 0.0);

  if (startCava())
    return;
  triedPwFallback_ = true;
  startPwCat();
}

void AudioSpectrumService::stop() {
  closePipeAndReap();
  removeConfigFile();
  backend_ = Backend::None;
  lineBuf_.clear();
  pcmBytes_.clear();
  retryAtMs_ = 0;
  lastFrameMs_ = 0;
  std::fill(targetBands_.begin(), targetBands_.end(), 0.0);
}

void AudioSpectrumService::closePipeAndReap() {
  if (pipeFd_ >= 0) {
    close(pipeFd_);
    pipeFd_ = -1;
  }
  if (pid_ > 0) {
    pid_t pid = pid_;
    pid_ = -1;
    kill(pid, SIGTERM);
    int status = 0;
    pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == 0) {
      // Reap asynchronously so closing MediaControls never blocks the UI thread.
      std::thread([pid]() {
        int st = 0;
        for (int i = 0; i < 10; ++i) {
          pid_t wr = waitpid(pid, &st, WNOHANG);
          if (wr == pid || wr < 0)
            return;
          usleep(5000);
        }
        kill(pid, SIGKILL);
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
      }).detach();
    }
  }
}

void AudioSpectrumService::removeConfigFile() {
  if (!configPath_.empty()) {
    unlink(configPath_.c_str());
    configPath_.clear();
  }
}

bool AudioSpectrumService::startCava() {
  std::string cavaPath = findExecutableInPath("cava");
  if (cavaPath.empty())
    return false;

  std::string dir = runtimeDir();
  std::error_code ec;
  fs::create_directories(dir, ec);
  std::string cfgPath =
      dir + "/logical-bar-cava-" + std::to_string(getpid()) + ".conf";

  {
    std::ofstream out(cfgPath);
    if (!out.is_open())
      return false;
    out << "[general]\n"
        << "framerate = 60\n"
        << "autosens = 1\n"
        << "bars = " << kNumBands << "\n"
        << "sleep_timer = 0\n"
        << "\n"
        << "[output]\n"
        << "method = raw\n"
        << "raw_target = /dev/stdout\n"
        << "data_format = ascii\n"
        << "ascii_max_range = 1000\n"
        << "bar_delimiter = 59\n"
        << "frame_delimiter = 10\n"
        << "channels = mono\n"
        << "mono_option = average\n"
        << "\n"
        << "[smoothing]\n"
        << "waves = 1\n"
        << "noise_reduction = 35\n";
  }

  pid_t pid = -1;
  int fd = -1;
  if (!spawnStdoutPipe({cavaPath, "-p", cfgPath}, pid, fd)) {
    unlink(cfgPath.c_str());
    return false;
  }

  configPath_ = std::move(cfgPath);
  pid_ = pid;
  pipeFd_ = fd;
  backend_ = Backend::Cava;
  return true;
}

bool AudioSpectrumService::startPwCat() {
  std::string pwCatPath = findExecutableInPath("pw-cat");
  if (pwCatPath.empty())
    return false;

  pid_t pid = -1;
  int fd = -1;
  if (!spawnStdoutPipe({pwCatPath, "-r", "-a", "--format", "s16", "--rate",
                        "44100", "--channels", "1", "--latency", "25ms", "-P",
                        "{ stream.capture.sink = true }", "-"},
                       pid, fd)) {
    return false;
  }

  pid_ = pid;
  pipeFd_ = fd;
  backend_ = Backend::PipeWireCat;
  return true;
}

void AudioSpectrumService::processEvents() {
  if (pipeFd_ < 0)
    return;

  char buf[4096];
  bool eofOrErr = false;
  while (true) {
    ssize_t n = read(pipeFd_, buf, sizeof(buf));
    if (n > 0) {
      if (backend_ == Backend::Cava) {
        processCavaBytes(buf, static_cast<size_t>(n));
      } else if (backend_ == Backend::PipeWireCat) {
        processPcmBytes(buf, static_cast<size_t>(n));
      }
    } else if (n == 0) {
      eofOrErr = true;
      break;
    } else {
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        break;
      if (errno == EINTR)
        continue;
      eofOrErr = true;
      break;
    }
  }

  if (eofOrErr) {
    Backend prev = backend_;
    bool hadFrames = receivedAnyFrame_;
    closePipeAndReap();
    removeConfigFile();
    backend_ = Backend::None;
    std::fill(targetBands_.begin(), targetBands_.end(), 0.0);
    if (prev == Backend::Cava && !hadFrames && !triedPwFallback_) {
      triedPwFallback_ = true;
      startPwCat();
    } else {
      retryAtMs_ = steadyNowMs() + 2000;
    }
  }
}

void AudioSpectrumService::processCavaBytes(const char *data, size_t len) {
  lineBuf_.append(data, len);
  uint64_t now = steadyNowMs();
  bool gotFrame = false;
  size_t start = 0;
  size_t nl = 0;
  while ((nl = lineBuf_.find('\n', start)) != std::string::npos) {
    std::string_view line(lineBuf_.data() + start, nl - start);
    if (parseCavaLine(line, now))
      gotFrame = true;
    start = nl + 1;
  }
  if (start > 0)
    lineBuf_.erase(0, start);
  if (lineBuf_.size() > 65536)
    lineBuf_.clear();
  if (gotFrame && onUpdated)
    onUpdated();
}

bool AudioSpectrumService::parseCavaLine(std::string_view line,
                                         uint64_t nowMs) {
  size_t idx = 0;
  size_t start = 0;
  double parsed[kNumBands]{};
  while (start < line.size() && idx < kNumBands) {
    size_t semi = line.find(';', start);
    std::string_view tok = (semi == std::string_view::npos)
                               ? line.substr(start)
                               : line.substr(start, semi - start);
    while (!tok.empty() &&
           (tok.front() == ' ' || tok.front() == '\t' || tok.front() == '\r'))
      tok.remove_prefix(1);
    while (!tok.empty() &&
           (tok.back() == ' ' || tok.back() == '\t' || tok.back() == '\r'))
      tok.remove_suffix(1);
    if (!tok.empty()) {
      char numBuf[32];
      size_t copyLen = std::min(tok.size(), sizeof(numBuf) - 1);
      std::memcpy(numBuf, tok.data(), copyLen);
      numBuf[copyLen] = '\0';
      char *endPtr = nullptr;
      double val = std::strtod(numBuf, &endPtr);
      if (endPtr != numBuf && std::isfinite(val)) {
        parsed[idx++] = std::clamp(val / kCavaMaxRange, 0.0, 1.0);
      }
    }
    if (semi == std::string_view::npos)
      break;
    start = semi + 1;
  }

  if (idx == 0)
    return false;

  if (idx == kNumBands) {
    for (size_t i = 0; i < kNumBands; ++i)
      targetBands_[i] = parsed[i];
  } else {
    for (size_t i = 0; i < kNumBands; ++i) {
      double u = static_cast<double>(i) / static_cast<double>(kNumBands - 1);
      double src = u * static_cast<double>(idx - 1);
      size_t i0 = static_cast<size_t>(src);
      size_t i1 = std::min(i0 + 1, idx - 1);
      double frac = src - static_cast<double>(i0);
      targetBands_[i] = parsed[i0] * (1.0 - frac) + parsed[i1] * frac;
    }
  }
  receivedAnyFrame_ = true;
  lastFrameMs_ = nowMs;
  return true;
}

bool AudioSpectrumService::parseCavaLineForTest(std::string_view line) {
  return parseCavaLine(line, steadyNowMs());
}

void AudioSpectrumService::processPcmBytes(const char *data, size_t len) {
  auto *u8 = reinterpret_cast<const uint8_t *>(data);
  pcmBytes_.insert(pcmBytes_.end(), u8, u8 + len);
  size_t sampleCount = pcmBytes_.size() / 2;
  if (sampleCount == 0)
    return;

  bool updated = false;
  uint64_t now = steadyNowMs();
  for (size_t i = 0; i < sampleCount; ++i) {
    uint16_t raw = static_cast<uint16_t>(pcmBytes_[i * 2]) |
                   (static_cast<uint16_t>(pcmBytes_[i * 2 + 1]) << 8);
    int16_t s = static_cast<int16_t>(raw);
    pcmRing_[pcmWritePos_] = static_cast<double>(s) / 32768.0;
    pcmWritePos_ = (pcmWritePos_ + 1) % kFftSize;
    ++pcmSinceFft_;
    if (pcmSinceFft_ >= kFftSize / 2) {
      pcmSinceFft_ = 0;
      computeFftBands(now);
      updated = true;
    }
  }
  pcmBytes_.erase(pcmBytes_.begin(),
                  pcmBytes_.begin() + static_cast<ptrdiff_t>(sampleCount * 2));
  if (updated && onUpdated)
    onUpdated();
}

void AudioSpectrumService::computeFftBands(uint64_t nowMs) {
  for (size_t i = 0; i < kFftSize; ++i) {
    size_t pos = (pcmWritePos_ + i) % kFftSize;
    fftBuf_[i] = std::complex<double>(pcmRing_[pos] * hannWindow_[i], 0.0);
  }
  fftInPlace(fftBuf_);

  size_t half = kFftSize / 2;
  double binHz = kSampleRate / static_cast<double>(kFftSize);
  double norm = 2.0 / static_cast<double>(kFftSize);
  double logRatio = std::log(kMaxFreqHz / kMinFreqHz);

  for (size_t b = 0; b < kNumBands; ++b) {
    double f0 =
        kMinFreqHz * std::exp(logRatio * (static_cast<double>(b) / kNumBands));
    double f1 = kMinFreqHz *
                std::exp(logRatio * (static_cast<double>(b + 1) / kNumBands));
    size_t k0 = std::clamp<size_t>(static_cast<size_t>(std::floor(f0 / binHz)),
                                   1, half - 1);
    size_t k1 = std::clamp<size_t>(static_cast<size_t>(std::ceil(f1 / binHz)),
                                   k0, half - 1);
    double peak = 0.0;
    for (size_t k = k0; k <= k1; ++k) {
      double mag = std::abs(fftBuf_[k]) * norm;
      if (mag > peak)
        peak = mag;
    }
    double db = 20.0 * std::log10(std::max(peak, 1e-7));
    double level = (db + 58.0) / 52.0; // -58 dB floor .. -6 dB peak
    targetBands_[b] = (level < 0.04) ? 0.0 : std::clamp(level, 0.0, 1.0);
  }
  receivedAnyFrame_ = true;
  lastFrameMs_ = nowMs;
}

void AudioSpectrumService::tick(uint64_t nowMs) {
  if (snapshotMode_)
    return;

  if (!isRunning() && retryAtMs_ > 0 && nowMs >= retryAtMs_) {
    retryAtMs_ = 0;
    start();
  }

  if (lastFrameMs_ == 0 || nowMs > lastFrameMs_ + kSilenceTimeoutMs) {
    std::fill(targetBands_.begin(), targetBands_.end(), 0.0);
  }

  double dt = (lastTickMs_ > 0 && nowMs > lastTickMs_)
                  ? std::min(0.05,
                             static_cast<double>(nowMs - lastTickMs_) / 1000.0)
                  : 0.016;
  lastTickMs_ = nowMs;

  double attackAlpha = 1.0 - std::exp(-dt / kAttackTauSec);
  double releaseAlpha = 1.0 - std::exp(-dt / kReleaseTauSec);
  bool changed = false;

  for (size_t i = 0; i < kNumBands; ++i) {
    double cur = displayBands_[i];
    double tgt = targetBands_[i];
    double alpha = (tgt > cur) ? attackAlpha : releaseAlpha;
    double next = cur + (tgt - cur) * alpha;
    if (tgt <= kZeroSnap && next < kZeroSnap)
      next = 0.0;
    if (std::abs(next - cur) > 1e-4) {
      displayBands_[i] = next;
      changed = true;
    }
  }

  if (changed && onUpdated)
    onUpdated();
}

uint64_t AudioSpectrumService::nextWakeupMs(uint64_t nowMs) const {
  if (snapshotMode_)
    return std::numeric_limits<uint64_t>::max();
  if (isRunning()) {
    if (hasEnergy())
      return 16;
    for (double t : targetBands_) {
      if (t > kZeroSnap)
        return 16;
    }
  } else if (hasEnergy()) {
    return 16;
  }
  if (retryAtMs_ > 0) {
    return (retryAtMs_ <= nowMs) ? 0 : (retryAtMs_ - nowMs);
  }
  return std::numeric_limits<uint64_t>::max();
}

bool AudioSpectrumService::hasEnergy() const {
  for (double v : displayBands_) {
    if (v > kZeroSnap)
      return true;
  }
  return false;
}

void AudioSpectrumService::setSnapshotBands(std::vector<double> bands) {
  snapshotMode_ = true;
  targetBands_.assign(kNumBands, 0.0);
  displayBands_.assign(kNumBands, 0.0);
  size_t n = std::min(kNumBands, bands.size());
  for (size_t i = 0; i < n; ++i) {
    double v = std::clamp(bands[i], 0.0, 1.0);
    targetBands_[i] = v;
    displayBands_[i] = v;
  }
}

} // namespace lbar
