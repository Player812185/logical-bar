#include "services/TranslatorService.hpp"

#include "core/Types.hpp"

#include <algorithm>
#include <limits>
#include <sstream>

namespace lbar {

TranslatorService::TranslatorService(ProcessRunner &runner) : runner_(runner) {}
TranslatorService::~TranslatorService() { *alive_ = false; }

void TranslatorService::init(const BarConfig &cfg) {
  configure(cfg.translatorSourceLang, cfg.translatorTargetLang,
            cfg.translatorDelay);
  auto alive = alive_;
  runner_.runAsync({"trans", "-list-languages", "-no-bidi"},
                   [this, alive](int code, std::string out) {
                     if (!*alive || code != 0 || out.empty())
                       return;
                     std::vector<std::string> langs;
                     std::istringstream ss(out);
                     std::string line;
                     while (std::getline(ss, line)) {
                       std::string t = trimCopy(line);
                       if (!t.empty() && t != "auto")
                         langs.push_back(std::move(t));
                     }
                     std::sort(langs.begin(), langs.end());
                     langs.insert(langs.begin(), "auto");
                     languages_ = std::move(langs);
                     notify();
                   });
}

void TranslatorService::configure(const std::string &src,
                                  const std::string &tgt, int delayMs) {
  sourceLang_ = src.empty() ? "auto" : src;
  targetLang_ = tgt.empty() ? "auto" : tgt;
  delayMs_ = std::max(100, delayMs);
}

void TranslatorService::setInputText(const std::string &text, uint64_t nowMs) {
  inputText_ = text;
  if (trimCopy(text).empty()) {
    translatedText_.clear();
    pending_ = false;
    notify();
    return;
  }
  pending_ = true;
  runAtMs_ = nowMs + static_cast<uint64_t>(delayMs_);
}

void TranslatorService::setSourceLanguage(const std::string &lang,
                                          ConfigManager *cfg) {
  sourceLang_ = lang.empty() ? "auto" : lang;
  if (cfg)
    cfg->setTranslatorLanguages(sourceLang_, targetLang_);
  if (!trimCopy(inputText_).empty()) {
    pending_ = true;
    runAtMs_ = steadyNowMs() + 50;
  }
  notify();
}

void TranslatorService::setTargetLanguage(const std::string &lang,
                                          ConfigManager *cfg) {
  targetLang_ = lang.empty() ? "auto" : lang;
  if (cfg)
    cfg->setTranslatorLanguages(sourceLang_, targetLang_);
  if (!trimCopy(inputText_).empty()) {
    pending_ = true;
    runAtMs_ = steadyNowMs() + 50;
  }
  notify();
}

void TranslatorService::tick(uint64_t nowMs) {
  if (pending_ && nowMs >= runAtMs_) {
    pending_ = false;
    runTranslate();
  }
}

uint64_t TranslatorService::nextWakeupMs(uint64_t nowMs) const {
  if (!pending_)
    return std::numeric_limits<uint64_t>::max();
  return (runAtMs_ > nowMs) ? (runAtMs_ - nowMs) : 0;
}

void TranslatorService::runTranslate() {
  std::string text = trimCopy(inputText_);
  if (text.empty()) {
    translatedText_.clear();
    notify();
    return;
  }
  uint64_t mySeq = ++seq_;
  busy_ = true;
  auto alive = alive_;
  runner_.runAsync(
      {"trans", "-brief", "-no-bidi", "-source", sourceLang_, "-target",
       targetLang_, "--", text},
      [this, alive, mySeq](int code, std::string out) {
        if (!*alive || mySeq != seq_)
          return;
        busy_ = false;
        if (code == 0)
          translatedText_ = trimCopy(out);
        notify();
      });
}

void TranslatorService::setSnapshotState(const std::string &src,
                                         const std::string &tgt,
                                         const std::string &translated,
                                         std::vector<std::string> langs) {
  sourceLang_ = src;
  targetLang_ = tgt;
  translatedText_ = translated;
  if (!langs.empty())
    languages_ = std::move(langs);
}

} // namespace lbar
