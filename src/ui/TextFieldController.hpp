#pragma once

#include "core/Types.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

namespace lbar::ui {

class TextFieldController {
public:
  TextFieldController() = default;

  void setText(const std::string &s, bool moveToEnd = true);
  const std::string &text() const { return text_; }
  void clear();

  size_t cursor() const { return cursor_; }
  size_t anchor() const { return anchor_; }
  bool hasSelection() const { return cursor_ != anchor_; }
  size_t selStart() const { return std::min(cursor_, anchor_); }
  size_t selEnd() const { return std::max(cursor_, anchor_); }
  std::string selectedText() const;
  void clearSelection() { anchor_ = cursor_; }
  void selectAll();

  void insertText(const std::string &utf8, uint64_t nowMs);
  bool deleteSelection();
  void backspace(uint64_t nowMs);
  void del(uint64_t nowMs);
  void deleteWordBack(uint64_t nowMs);
  void moveLeft(bool select, bool byWord, uint64_t nowMs);
  void moveRight(bool select, bool byWord, uint64_t nowMs);
  void moveHome(bool select, uint64_t nowMs);
  void moveEnd(bool select, uint64_t nowMs);
  void moveVertical(int deltaLines, bool select, uint64_t nowMs);

  // Returns true if key was handled
  bool handleKey(uint32_t keysym, uint32_t mods, const std::string &utf8,
                 bool multiline, uint64_t nowMs);

  void handleClick(double localX, double localY, bool shift, uint64_t nowMs);
  void handleDrag(double localX, double localY);

  void syncLayout(const std::string &fontFamily, double sizePx, double maxWidth,
                  int weight = 450, bool multiline = false,
                  double spacingPx = 3.0);
  void ensureCaretVisible(double viewportW, double viewportH);

  lui::InputTextLayout &layout() { return layout_; }
  const lui::InputTextLayout &layout() const { return layout_; }
  double scrollX() const { return scrollX_; }
  double scrollY() const { return scrollY_; }
  uint64_t lastEditMs() const { return lastEditMs_; }

private:
  std::string text_;
  size_t cursor_ = 0;
  size_t anchor_ = 0;
  double preferredX_ = -1.0;
  double scrollX_ = 0.0;
  double scrollY_ = 0.0;
  uint64_t lastEditMs_ = 0;
  bool layoutSynced_ = false;
  lui::InputTextLayout layout_;
};

} // namespace lbar::ui
