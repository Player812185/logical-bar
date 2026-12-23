#include "services/MprisService.hpp"
#include "core/Types.hpp"

#include <systemd/sd-bus.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace lbar {

MprisService::MprisService(ProcessRunner &runner) : runner_(runner) {}
MprisService::~MprisService() { *alive_ = false; }

void MprisService::init(bool filterDuplicates) {
  filterDuplicates_ = filterDuplicates;
  refresh();
  nextPollMs_ = steadyNowMs() + (fastPoll_ ? 1000 : 2500);
}

void MprisService::setFastPoll(bool fast) {
  if (fastPoll_ == fast)
    return;
  fastPoll_ = fast;
  if (fast) {
    nextPollMs_ = std::min(nextPollMs_, steadyNowMs() + 250);
  }
}

bool MprisService::isRealPlayer(const std::string &name, bool hasPlasma) const {
  if (!filterDuplicates_)
    return true;
  if (hasPlasma &&
      (name.rfind("org.mpris.MediaPlayer2.firefox", 0) == 0 ||
       name.rfind("org.mpris.MediaPlayer2.chromium", 0) == 0))
    return false;
  if (name.rfind("org.mpris.MediaPlayer2.playerctld", 0) == 0)
    return false;
  return true;
}

std::vector<MprisState>
MprisService::filterDuplicatePlayers(const std::vector<MprisState> &raw) const {
  if (!filterDuplicates_)
    return raw;
  std::vector<MprisState> filtered;
  std::vector<bool> used(raw.size(), false);
  for (size_t i = 0; i < raw.size(); ++i) {
    if (used[i])
      continue;
    std::vector<size_t> group = {i};
    const auto &p1 = raw[i];
    for (size_t j = i + 1; j < raw.size(); ++j) {
      if (used[j])
        continue;
      const auto &p2 = raw[j];
      bool titleMatch = !p1.trackTitle.empty() && !p2.trackTitle.empty() &&
                        (p1.trackTitle.find(p2.trackTitle) != std::string::npos ||
                         p2.trackTitle.find(p1.trackTitle) != std::string::npos);
      bool timeMatch = p1.lengthSec > 1.0 && p2.lengthSec > 1.0 &&
                       std::abs(p1.positionSec - p2.positionSec) <= 2.0 &&
                       std::abs(p1.lengthSec - p2.lengthSec) <= 2.0;
      if (titleMatch || timeMatch)
        group.push_back(j);
    }
    size_t chosen = group[0];
    for (size_t idx : group) {
      if (!raw[idx].artUrl.empty()) {
        chosen = idx;
        break;
      }
    }
    filtered.push_back(raw[chosen]);
    for (size_t idx : group)
      used[idx] = true;
  }
  return filtered;
}

void MprisService::refresh() {
  if (inFlight_)
    return;
  inFlight_ = true;
  auto alive = alive_;
  auto rawOut = std::make_shared<std::vector<MprisState>>();
  bool filterDup = filterDuplicates_;
  (void)filterDup;

  runner_.runJob(
      [rawOut]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 1500000ULL);

        sd_bus_message *reply = nullptr;
        if (sd_bus_call_method(bus, "org.freedesktop.DBus",
                               "/org/freedesktop/DBus", "org.freedesktop.DBus",
                               "ListNames", nullptr, &reply, "") < 0) {
          sd_bus_unref(bus);
          return;
        }

        std::vector<std::string> names;
        if (sd_bus_message_enter_container(reply, 'a', "s") >= 0) {
          const char *s = nullptr;
          while (sd_bus_message_read(reply, "s", &s) > 0) {
            std::string name(s);
            if (name.rfind("org.mpris.MediaPlayer2.", 0) == 0) {
              names.push_back(std::move(name));
            }
          }
          sd_bus_message_exit_container(reply);
        }
        sd_bus_message_unref(reply);

        for (const auto &p : names) {
          MprisState cur{};
          cur.hasPlayer = true;
          cur.dbusName = p;

          char *identity = nullptr;
          if (sd_bus_get_property_string(
                  bus, p.c_str(), "/org/mpris/MediaPlayer2",
                  "org.mpris.MediaPlayer2", "Identity", nullptr,
                  &identity) >= 0 &&
              identity) {
            cur.identity = identity;
            free(identity);
          }

          char *playStatus = nullptr;
          if (sd_bus_get_property_string(
                  bus, p.c_str(), "/org/mpris/MediaPlayer2",
                  "org.mpris.MediaPlayer2.Player", "PlaybackStatus", nullptr,
                  &playStatus) >= 0 &&
              playStatus) {
            cur.isPlaying = (std::strcmp(playStatus, "Playing") == 0);
            free(playStatus);
          }

          int canSeek = 0;
          if (sd_bus_get_property_trivial(
                  bus, p.c_str(), "/org/mpris/MediaPlayer2",
                  "org.mpris.MediaPlayer2.Player", "CanSeek", nullptr, 'b',
                  &canSeek) >= 0) {
            cur.canSeek = (canSeek != 0);
          }

          int64_t posUsec = 0;
          if (sd_bus_get_property_trivial(
                  bus, p.c_str(), "/org/mpris/MediaPlayer2",
                  "org.mpris.MediaPlayer2.Player", "Position", nullptr, 'x',
                  &posUsec) >= 0) {
            cur.positionSec = std::max(0.0, static_cast<double>(posUsec) / 1e6);
          }

          sd_bus_message *metaMsg = nullptr;
          if (sd_bus_get_property(bus, p.c_str(), "/org/mpris/MediaPlayer2",
                                  "org.mpris.MediaPlayer2.Player", "Metadata",
                                  nullptr, &metaMsg, "a{sv}") >= 0) {
            if (sd_bus_message_enter_container(metaMsg, 'a', "{sv}") >= 0) {
              while (sd_bus_message_enter_container(metaMsg, 'e', "sv") > 0) {
                const char *k = nullptr;
                if (sd_bus_message_read(metaMsg, "s", &k) > 0 && k) {
                  if (std::strcmp(k, "xesam:title") == 0) {
                    const char *v = nullptr;
                    if (sd_bus_message_read(metaMsg, "v", "s", &v) > 0 && v)
                      cur.trackTitle = v;
                    else
                      sd_bus_message_skip(metaMsg, "v");
                  } else if (std::strcmp(k, "xesam:album") == 0) {
                    const char *v = nullptr;
                    if (sd_bus_message_read(metaMsg, "v", "s", &v) > 0 && v)
                      cur.trackAlbum = v;
                    else
                      sd_bus_message_skip(metaMsg, "v");
                  } else if (std::strcmp(k, "mpris:artUrl") == 0) {
                    const char *v = nullptr;
                    if (sd_bus_message_read(metaMsg, "v", "s", &v) > 0 && v)
                      cur.artUrl = v;
                    else
                      sd_bus_message_skip(metaMsg, "v");
                  } else if (std::strcmp(k, "mpris:trackid") == 0) {
                    const char *vContents = nullptr;
                    if (sd_bus_message_peek_type(metaMsg, nullptr, &vContents) >=
                            0 &&
                        vContents &&
                        (std::strcmp(vContents, "o") == 0 ||
                         std::strcmp(vContents, "s") == 0)) {
                      if (sd_bus_message_enter_container(metaMsg, 'v',
                                                         vContents) >= 0) {
                        const char *v = nullptr;
                        if (sd_bus_message_read_basic(metaMsg, vContents[0],
                                                      &v) >= 0 &&
                            v) {
                          cur.trackId = v;
                        }
                        sd_bus_message_exit_container(metaMsg);
                      }
                    } else {
                      sd_bus_message_skip(metaMsg, "v");
                    }
                  } else if (std::strcmp(k, "xesam:artist") == 0) {
                    if (sd_bus_message_enter_container(metaMsg, 'v', "as") >=
                        0) {
                      if (sd_bus_message_enter_container(metaMsg, 'a', "s") >=
                          0) {
                        const char *a = nullptr;
                        if (sd_bus_message_read(metaMsg, "s", &a) > 0 && a)
                          cur.trackArtist = a;
                        while (sd_bus_message_read(metaMsg, "s", &a) > 0) {
                        }
                        sd_bus_message_exit_container(metaMsg);
                      }
                      sd_bus_message_exit_container(metaMsg);
                    } else {
                      sd_bus_message_skip(metaMsg, "v");
                    }
                  } else if (std::strcmp(k, "mpris:length") == 0) {
                    const char *vContents = nullptr;
                    if (sd_bus_message_peek_type(metaMsg, nullptr, &vContents) >=
                            0 &&
                        vContents &&
                        (std::strcmp(vContents, "x") == 0 ||
                         std::strcmp(vContents, "t") == 0 ||
                         std::strcmp(vContents, "d") == 0)) {
                      if (sd_bus_message_enter_container(metaMsg, 'v',
                                                         vContents) >= 0) {
                        if (vContents[0] == 'x') {
                          int64_t lenUsec = 0;
                          if (sd_bus_message_read_basic(metaMsg, 'x',
                                                        &lenUsec) >= 0) {
                            cur.lengthSec = std::max(
                                0.0, static_cast<double>(lenUsec) / 1e6);
                          }
                        } else if (vContents[0] == 't') {
                          uint64_t ulen = 0;
                          if (sd_bus_message_read_basic(metaMsg, 't', &ulen) >=
                              0) {
                            cur.lengthSec =
                                std::max(0.0, static_cast<double>(ulen) / 1e6);
                          }
                        } else if (vContents[0] == 'd') {
                          double dlen = 0.0;
                          if (sd_bus_message_read_basic(metaMsg, 'd', &dlen) >=
                              0) {
                            cur.lengthSec = std::max(0.0, dlen / 1e6);
                          }
                        }
                        sd_bus_message_exit_container(metaMsg);
                      }
                    } else {
                      sd_bus_message_skip(metaMsg, "v");
                    }
                  } else {
                    sd_bus_message_skip(metaMsg, "v");
                  }
                }
                sd_bus_message_exit_container(metaMsg);
              }
              sd_bus_message_exit_container(metaMsg);
            }
            sd_bus_message_unref(metaMsg);
          }

          rawOut->push_back(std::move(cur));
        }

        sd_bus_unref(bus);
      },
      [this, alive, rawOut]() {
        if (!*alive)
          return;
        inFlight_ = false;
        bool hasPlasma = false;
        for (const auto &p : *rawOut) {
          if (p.dbusName.rfind(
                  "org.mpris.MediaPlayer2.plasma-browser-integration", 0) == 0)
            hasPlasma = true;
        }
        std::vector<MprisState> kept;
        for (const auto &p : *rawOut) {
          if (isRealPlayer(p.dbusName, hasPlasma))
            kept.push_back(p);
        }
        std::vector<MprisState> nextPlayers = filterDuplicatePlayers(kept);
        MprisState best{};
        for (const auto &cur : nextPlayers) {
          if (!best.hasPlayer || (cur.isPlaying && !best.isPlaying)) {
            best = cur;
            if (best.isPlaying)
              break;
          }
        }
        auto mprisEq = [&](const MprisState &a, const MprisState &b) {
          if (a.hasPlayer != b.hasPlayer || a.isPlaying != b.isPlaying ||
              a.canSeek != b.canSeek || a.dbusName != b.dbusName ||
              a.identity != b.identity || a.trackId != b.trackId ||
              a.artUrl != b.artUrl || a.trackTitle != b.trackTitle ||
              a.trackArtist != b.trackArtist || a.trackAlbum != b.trackAlbum ||
              std::abs(a.lengthSec - b.lengthSec) > 0.05) {
            return false;
          }
          double posTol = fastPoll_ ? 0.05 : 0.4;
          return std::abs(a.positionSec - b.positionSec) <= posTol;
        };
        bool changed = (nextPlayers.size() != players_.size()) ||
                       !mprisEq(state_, best);
        if (!changed) {
          for (size_t i = 0; i < nextPlayers.size(); ++i) {
            if (!mprisEq(players_[i], nextPlayers[i])) {
              changed = true;
              break;
            }
          }
        }
        players_ = std::move(nextPlayers);
        state_ = std::move(best);
        if (changed && onChanged)
          onChanged();
      });
}

void MprisService::callMethod(const char *method,
                              const std::string &dbusName) {
  std::string target = dbusName.empty() ? state_.dbusName : dbusName;
  if (target.empty())
    return;
  if (std::strcmp(method, "PlayPause") == 0) {
    for (auto &p : players_) {
      if (p.dbusName == target)
        p.isPlaying = !p.isPlaying;
    }
    if (state_.dbusName == target)
      state_.isPlaying = !state_.isPlaying;
    if (onChanged)
      onChanged();
  }
  std::string mName(method);
  auto alive = alive_;
  runner_.runJob(
      [target, mName]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 1500000ULL);
        sd_bus_call_method(bus, target.c_str(), "/org/mpris/MediaPlayer2",
                           "org.mpris.MediaPlayer2.Player", mName.c_str(),
                           nullptr, nullptr, "");
        sd_bus_unref(bus);
      },
      [this, alive]() {
        if (!*alive)
          return;
        refresh();
      });
}

void MprisService::togglePlaying(const std::string &dbusName) {
  callMethod("PlayPause", dbusName);
}
void MprisService::next(const std::string &dbusName) {
  callMethod("Next", dbusName);
}
void MprisService::previous(const std::string &dbusName) {
  callMethod("Previous", dbusName);
}

void MprisService::seekTo(double positionSec, const std::string &dbusName) {
  std::string targetName = dbusName.empty() ? state_.dbusName : dbusName;
  if (targetName.empty())
    return;
  const MprisState *targetPlayer = nullptr;
  for (const auto &p : players_) {
    if (p.dbusName == targetName) {
      targetPlayer = &p;
      break;
    }
  }
  if (!targetPlayer)
    targetPlayer = &state_;

  double clamped =
      std::clamp(positionSec, 0.0, std::max(0.0, targetPlayer->lengthSec));
  int64_t posUsec = static_cast<int64_t>(std::llround(clamped * 1e6));
  int64_t deltaUsec = static_cast<int64_t>(
      std::llround((clamped - targetPlayer->positionSec) * 1e6));
  std::string trackId = targetPlayer->trackId;

  for (auto &p : players_) {
    if (p.dbusName == targetName)
      p.positionSec = clamped;
  }
  if (state_.dbusName == targetName)
    state_.positionSec = clamped;
  if (onChanged)
    onChanged();

  auto alive = alive_;
  runner_.runJob(
      [targetName, trackId, posUsec, deltaUsec]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 1500000ULL);
        if (!trackId.empty() && trackId[0] == '/') {
          sd_bus_call_method(bus, targetName.c_str(), "/org/mpris/MediaPlayer2",
                             "org.mpris.MediaPlayer2.Player", "SetPosition",
                             nullptr, nullptr, "ox", trackId.c_str(), posUsec);
        } else {
          sd_bus_call_method(bus, targetName.c_str(), "/org/mpris/MediaPlayer2",
                             "org.mpris.MediaPlayer2.Player", "Seek", nullptr,
                             nullptr, "x", deltaUsec);
        }
        sd_bus_unref(bus);
      },
      [this, alive]() {
        if (!*alive)
          return;
        refresh();
      });
}

void MprisService::setSnapshotState(const MprisState &s) {
  state_ = s;
  players_.clear();
  if (s.hasPlayer)
    players_.push_back(s);
}

void MprisService::setSnapshotPlayers(std::vector<MprisState> list) {
  players_ = std::move(list);
  state_ = {};
  for (const auto &p : players_) {
    if (!state_.hasPlayer || (p.isPlaying && !state_.isPlaying)) {
      state_ = p;
      if (state_.isPlaying)
        break;
    }
  }
}

void MprisService::tick(uint64_t nowMs) {
  if (nowMs >= nextPollMs_) {
    nextPollMs_ = nowMs + (fastPoll_ ? 1000 : 2000);
    refresh();
  }
}

uint64_t MprisService::nextWakeupMs(uint64_t nowMs) const {
  return (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
}

} // namespace lbar
