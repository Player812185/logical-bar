#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lbar {

struct TodoItem {
  std::string content;
  bool done = false;
};

class TodoService {
public:
  TodoService();
  ~TodoService();

  void init();
  void reload();
  void save();
  int inotifyFd() const { return inotifyFd_; }
  void processInotifyEvents();

  const std::vector<TodoItem> &items() const { return items_; }
  int unfinishedCount() const;

  void addTask(const std::string &content);
  void toggleDone(size_t index);
  void removeTask(size_t index);

  void setSnapshotItems(const std::vector<TodoItem> &items) { items_ = items; }

  std::function<void()> onChanged;

private:
  std::string dirPath_;
  std::string filePath_;
  std::vector<TodoItem> items_;
  int inotifyFd_ = -1;
  int wd_ = -1;
  uint64_t suppressReloadUntilMs_ = 0;
};

} // namespace lbar
