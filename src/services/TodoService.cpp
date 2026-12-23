#include "services/TodoService.hpp"
#include "core/Types.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sys/inotify.h>
#include <unistd.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace lbar {

TodoService::TodoService() {
  dirPath_ = stateDir() + "/quickshell/user";
  filePath_ = dirPath_ + "/todo.json";
}

TodoService::~TodoService() {
  if (inotifyFd_ >= 0) {
    close(inotifyFd_);
    inotifyFd_ = -1;
  }
}

void TodoService::init() {
  reload();
  inotifyFd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (inotifyFd_ >= 0) {
    std::error_code ec;
    fs::create_directories(dirPath_, ec);
    wd_ = inotify_add_watch(inotifyFd_, dirPath_.c_str(),
                            IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
  }
}

void TodoService::processInotifyEvents() {
  if (inotifyFd_ < 0)
    return;
  char buf[2048] __attribute__((aligned(__alignof__(struct inotify_event))));
  bool changed = false;
  while (true) {
    ssize_t len = read(inotifyFd_, buf, sizeof(buf));
    if (len <= 0)
      break;
    for (char *ptr = buf; ptr < buf + len;) {
      auto *ev = reinterpret_cast<struct inotify_event *>(ptr);
      if (ev->wd == wd_ && ev->len > 0 &&
          std::string_view(ev->name) == "todo.json") {
        changed = true;
      }
      ptr += sizeof(struct inotify_event) + ev->len;
    }
  }
  if (changed && steadyNowMs() >= suppressReloadUntilMs_) {
    reload();
    if (onChanged)
      onChanged();
  }
}

void TodoService::reload() {
  std::ifstream f(filePath_);
  if (!f.is_open()) {
    items_.clear();
    return;
  }
  try {
    json j = json::parse(f);
    if (!j.is_array())
      return;
    items_.clear();
    for (const auto &el : j) {
      if (!el.is_object())
        continue;
      TodoItem item;
      item.content = el.value("content", "");
      item.done = el.value("done", false);
      if (!item.content.empty())
        items_.push_back(std::move(item));
    }
  } catch (...) {
  }
}

void TodoService::save() {
  std::error_code ec;
  fs::create_directories(dirPath_, ec);
  json j = json::array();
  for (const auto &it : items_) {
    j.push_back({{"content", it.content}, {"done", it.done}});
  }
  std::string tmp = filePath_ + ".lbar.tmp";
  suppressReloadUntilMs_ = steadyNowMs() + 250;
  {
    std::ofstream out(tmp);
    if (!out.is_open())
      return;
    out << j.dump(2) << "\n";
    out.flush();
    if (!out.good()) {
      out.close();
      fs::remove(tmp, ec);
      return;
    }
  }
  fs::rename(tmp, filePath_, ec);
  if (onChanged)
    onChanged();
}

int TodoService::unfinishedCount() const {
  int c = 0;
  for (const auto &it : items_) {
    if (!it.done)
      ++c;
  }
  return c;
}

void TodoService::addTask(const std::string &content) {
  std::string t = trimCopy(content);
  if (t.empty())
    return;
  items_.push_back({t, false});
  save();
}

void TodoService::toggleDone(size_t index) {
  if (index >= items_.size())
    return;
  items_[index].done = !items_[index].done;
  save();
}

void TodoService::removeTask(size_t index) {
  if (index >= items_.size())
    return;
  items_.erase(items_.begin() + static_cast<ptrdiff_t>(index));
  save();
}

} // namespace lbar
