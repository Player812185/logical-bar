#include "services/WeatherService.hpp"
#include "core/Types.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <limits>
#include <string_view>

using json = nlohmann::json;

namespace lbar {

namespace {
std::string urlEncode(std::string_view s) {
  std::string out;
  out.reserve(s.size() * 2);
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
        c == '~') {
      out.push_back(static_cast<char>(c));
    } else if (c == ' ') {
      out.push_back('+');
    } else {
      char buf[4];
      std::snprintf(buf, sizeof(buf), "%%%02X", c);
      out.append(buf, 3);
    }
  }
  return out;
}
} // namespace

WeatherService::WeatherService(ProcessRunner &runner) : runner_(runner) {}
WeatherService::~WeatherService() { *alive_ = false; }

void WeatherService::configure(bool enabled, bool useGps,
                               const std::string &city, bool useUscs,
                               int fetchIntervalMin) {
  bool changed = (enabled_ != enabled || city_ != city || useUscs_ != useUscs);
  enabled_ = enabled;
  useGps_ = useGps;
  city_ = city;
  useUscs_ = useUscs;
  intervalMs_ = std::max(1, fetchIntervalMin) * 60 * 1000;
  if (enabled_ && (changed || nextFetchMs_ == 0)) {
    refresh();
  }
}

void WeatherService::refresh() {
  if (!enabled_ || fetching_)
    return;
  fetching_ = true;
  nextFetchMs_ = steadyNowMs() + static_cast<uint64_t>(intervalMs_);

  std::string cityQuery = urlEncode(trimCopy(city_));
  std::string url = "https://wttr.in/" + cityQuery + "?format=j1";
  auto alive = alive_;
  runner_.runAsync({"curl", "-s", "--max-time", "10", "--", url},
                   [this, alive](int code, std::string out) {
                     if (!*alive)
                       return;
                     fetching_ = false;
                     if (code == 0 && !out.empty()) {
                       parseJson(out);
                     }
                   });
}

void WeatherService::parseJson(const std::string &raw) {
  try {
    json j = json::parse(raw);
    const json cur = j.contains("current_condition") &&
                             j["current_condition"].is_array() &&
                             !j["current_condition"].empty()
                         ? j["current_condition"][0]
                         : json::object();
    const json loc = j.contains("nearest_area") &&
                             j["nearest_area"].is_array() &&
                             !j["nearest_area"].empty()
                         ? j["nearest_area"][0]
                         : json::object();
    const json astro = j.contains("weather") && j["weather"].is_array() &&
                               !j["weather"].empty() &&
                               j["weather"][0].contains("astronomy") &&
                               j["weather"][0]["astronomy"].is_array() &&
                               !j["weather"][0]["astronomy"].empty()
                           ? j["weather"][0]["astronomy"][0]
                           : json::object();

    data_.uv = cur.value("uvIndex", "0");
    data_.humidity = cur.value("humidity", "0") + "%";
    data_.windDir = cur.value("winddir16Point", "N");
    data_.wCode = cur.value("weatherCode", "113");
    data_.sunrise = astro.value("sunrise", "00:00");
    data_.sunset = astro.value("sunset", "00:00");
    if (loc.contains("areaName") && loc["areaName"].is_array() &&
        !loc["areaName"].empty()) {
      data_.city = loc["areaName"][0].value("value", city_);
    } else {
      data_.city = city_;
    }
    if (useUscs_) {
      data_.wind = cur.value("windspeedMiles", "0") + " mph";
      data_.precip = cur.value("precipInches", "0") + " in";
      data_.visib = cur.value("visibilityMiles", "0") + " mi";
      data_.press = cur.value("pressureInches", "0") + " psi";
      data_.temp = cur.value("temp_F", "0") + "°F";
      data_.tempFeelsLike = cur.value("FeelsLikeF", "0") + "°F";
    } else {
      data_.wind = cur.value("windspeedKmph", "0") + " km/h";
      data_.precip = cur.value("precipMM", "0") + " mm";
      data_.visib = cur.value("visibility", "0") + " km";
      data_.press = cur.value("pressure", "0") + " hPa";
      data_.temp = cur.value("temp_C", "0") + "°C";
      data_.tempFeelsLike = cur.value("FeelsLikeC", "0") + "°C";
    }

    std::time_t nowT = std::time(nullptr);
    std::tm lt{};
    localtime_r(&nowT, &lt);
    data_.lastRefresh = formatTimeFromQtPattern(lt, "hh:mm") + " • " +
                        formatTimeFromQtPattern(lt, "dd/MM/yyyy");
    data_.valid = true;
    if (onChanged)
      onChanged();
  } catch (...) {
  }
}

void WeatherService::tick(uint64_t nowMs) {
  if (!enabled_)
    return;
  if (nowMs >= nextFetchMs_) {
    refresh();
  }
}

uint64_t WeatherService::nextWakeupMs(uint64_t nowMs) const {
  if (!enabled_)
    return std::numeric_limits<uint64_t>::max();
  return (nextFetchMs_ <= nowMs) ? 0 : (nextFetchMs_ - nowMs);
}

} // namespace lbar
