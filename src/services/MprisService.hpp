#pragma once

#include "services/ProcessRunner.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lbar {

struct MprisState {
  bool hasPlayer = false;
  bool isPlaying = false;
  bool canSeek = false;
  std::string dbusName;
  std::string identity;
  std::string trackId;
  std::string artUrl;
  std::string trackTitle;
  std::string trackArtist;
  std::string trackAlbum;
  double positionSec = 0.0;
  double lengthSec = 0.0;
};

class MprisService {
public:
  explicit MprisService(ProcessRunner &runner);
  ~MprisService();

  void init(bool filterDuplicates = true);
  void setFilterDuplicates(bool f) { filterDuplicates_ = f; }
  void setFastPoll(bool fast);
  void refresh();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  void togglePlaying(const std::string &dbusName = "");
  void next(const std::string &dbusName = "");
  void previous(const std::string &dbusName = "");
  void seekTo(double positionSec, const std::string &dbusName = "");

  const MprisState &state() const { return state_; }
  const std::vector<MprisState> &players() const { return players_; }
  void setSnapshotState(const MprisState &s);
  void setSnapshotPlayers(std::vector<MprisState> list);

  std::function<void()> onChanged;

private:
  bool isRealPlayer(const std::string &name, bool hasPlasma) const;
  std::vector<MprisState>
  filterDuplicatePlayers(const std::vector<MprisState> &raw) const;
  void callMethod(const char *method, const std::string &dbusName);

  ProcessRunner &runner_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  bool inFlight_ = false;
  MprisState state_{};
  std::vector<MprisState> players_;
  bool filterDuplicates_ = true;
  bool fastPoll_ = false;
  uint64_t nextPollMs_ = 0;
};

} // namespace lbar
