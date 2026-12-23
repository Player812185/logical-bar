#include "ui/TextFieldController.hpp"
#include "wayland/WaylandApp.hpp"

#include <algorithm>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar::ui {

void TextFieldController::setText(const std::string &s, bool moveToEnd) {
  text_ = lui::sanitizeUtf8(s);
  if (moveToEnd) {
    cursor_ = text_.size();
    anchor_ = cursor_;
  } else {
    cursor_ = std::min(cursor_, text_.size());
    anchor_ = std::min(anchor_, text_.size());
  }
  preferredX_ = -1.0;
  layoutSynced_ = false;
}

void TextFieldController::clear() {
  text_.clear();
  cursor_ = 0;
  anchor_ = 0;
  scrollX_ = 0.0;
  scrollY_ = 0.0;
  preferredX_ = -1.0;
  layoutSynced_ = false;
}

std::string TextFieldController::selectedText() const {
  if (!hasSelection())
    return "";
  return text_.substr(selStart(), selEnd() - selStart());
}

void TextFieldController::selectAll() {
  anchor_ = 0;
  cursor_ = text_.size();
}

bool TextFieldController::deleteSelection() {
  if (!hasSelection())
    return false;
  size_t a = selStart();
  size_t b = selEnd();
  text_.erase(a, b - a);
  cursor_ = anchor_ = a;
  preferredX_ = -1.0;
  layoutSynced_ = false;
  return true;
}

void TextFieldController::insertText(const std::string &utf8, uint64_t nowMs) {
  if (utf8.empty())
    return;
  std::string clean = lui::sanitizeUtf8(utf8);
  if (clean.empty())
    return;
  deleteSelection();
  text_.insert(cursor_, clean);
  cursor_ += clean.size();
  anchor_ = cursor_;
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
  layoutSynced_ = false;
}

void TextFieldController::backspace(uint64_t nowMs) {
  if (!deleteSelection() && cursor_ > 0) {
    size_t prev = lui::utf8PrevChar(text_, cursor_);
    text_.erase(prev, cursor_ - prev);
    cursor_ = anchor_ = prev;
    layoutSynced_ = false;
  }
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::del(uint64_t nowMs) {
  if (!deleteSelection() && cursor_ < text_.size()) {
    size_t next = lui::utf8NextChar(text_, cursor_);
    text_.erase(cursor_, next - cursor_);
    layoutSynced_ = false;
  }
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::deleteWordBack(uint64_t nowMs) {
  if (!deleteSelection() && cursor_ > 0) {
    size_t prev = lui::utf8PrevWord(text_, cursor_);
    text_.erase(prev, cursor_ - prev);
    cursor_ = anchor_ = prev;
    layoutSynced_ = false;
  }
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::moveLeft(bool select, bool byWord, uint64_t nowMs) {
  if (!select && hasSelection()) {
    cursor_ = anchor_ = selStart();
  } else {
    cursor_ = byWord ? lui::utf8PrevWord(text_, cursor_)
                     : lui::utf8PrevChar(text_, cursor_);
    if (!select)
      anchor_ = cursor_;
  }
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::moveRight(bool select, bool byWord, uint64_t nowMs) {
  if (!select && hasSelection()) {
    cursor_ = anchor_ = selEnd();
  } else {
    cursor_ = byWord ? lui::utf8NextWord(text_, cursor_)
                     : lui::utf8NextChar(text_, cursor_);
    if (!select)
      anchor_ = cursor_;
  }
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::moveHome(bool select, uint64_t nowMs) {
  if (layoutSynced_) {
    cursor_ = layout_.visualLineBounds(cursor_).first;
  } else {
    size_t clamped = std::min(cursor_, text_.size());
    size_t nl = text_.rfind('\n', clamped > 0 ? clamped - 1 : 0);
    cursor_ = (clamped == 0 || nl == std::string::npos) ? 0 : (nl + 1);
  }
  if (!select)
    anchor_ = cursor_;
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::moveEnd(bool select, uint64_t nowMs) {
  if (layoutSynced_) {
    cursor_ = layout_.visualLineBounds(cursor_).second;
  } else {
    size_t clamped = std::min(cursor_, text_.size());
    size_t nl = text_.find('\n', clamped);
    cursor_ = (nl == std::string::npos) ? text_.size() : nl;
  }
  if (!select)
    anchor_ = cursor_;
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::moveVertical(int deltaLines, bool select,
                                       uint64_t nowMs) {
  if (preferredX_ < 0.0) {
    preferredX_ = layout_.caretRect(cursor_).x;
  }
  cursor_ = layout_.moveVertically(cursor_, deltaLines, preferredX_);
  if (!select)
    anchor_ = cursor_;
  lastEditMs_ = nowMs;
}

bool TextFieldController::handleKey(uint32_t keysym, uint32_t mods,
                                    const std::string &utf8, bool multiline,
                                    uint64_t nowMs) {
  bool ctrl = (mods & kModCtrl) != 0;
  bool shift = (mods & kModShift) != 0;

  if (ctrl) {
    if (keysym == XKB_KEY_a || keysym == XKB_KEY_A) {
      selectAll();
      return true;
    }
    if (keysym == XKB_KEY_c || keysym == XKB_KEY_C) {
      if (hasSelection())
        WaylandApp::setClipboardText(selectedText());
      return true;
    }
    if (keysym == XKB_KEY_x || keysym == XKB_KEY_X) {
      if (hasSelection()) {
        WaylandApp::setClipboardText(selectedText());
        deleteSelection();
        lastEditMs_ = nowMs;
      }
      return true;
    }
    if (keysym == XKB_KEY_v || keysym == XKB_KEY_V) {
      std::string clip = WaylandApp::getClipboardText();
      if (!multiline) {
        for (char &c : clip) {
          if (c == '\n' || c == '\r')
            c = ' ';
        }
      }
      insertText(clip, nowMs);
      return true;
    }
    if (keysym == XKB_KEY_BackSpace) {
      deleteWordBack(nowMs);
      return true;
    }
    if (keysym == XKB_KEY_Left) {
      moveLeft(shift, true, nowMs);
      return true;
    }
    if (keysym == XKB_KEY_Right) {
      moveRight(shift, true, nowMs);
      return true;
    }
    return false;
  }

  switch (keysym) {
  case XKB_KEY_BackSpace:
    backspace(nowMs);
    return true;
  case XKB_KEY_Delete:
    del(nowMs);
    return true;
  case XKB_KEY_Left:
    moveLeft(shift, false, nowMs);
    return true;
  case XKB_KEY_Right:
    moveRight(shift, false, nowMs);
    return true;
  case XKB_KEY_Up:
    if (multiline) {
      moveVertical(-1, shift, nowMs);
      return true;
    }
    return false;
  case XKB_KEY_Down:
    if (multiline) {
      moveVertical(1, shift, nowMs);
      return true;
    }
    return false;
  case XKB_KEY_Home:
    moveHome(shift, nowMs);
    return true;
  case XKB_KEY_End:
    moveEnd(shift, nowMs);
    return true;
  case XKB_KEY_Return:
  case XKB_KEY_KP_Enter:
    if (multiline && shift) {
      insertText("\n", nowMs);
      return true;
    }
    return false;
  default:
    break;
  }

  if (!utf8.empty()) {
    unsigned char b0 = static_cast<unsigned char>(utf8[0]);
    if (b0 >= 0x20 && b0 != 0x7F) {
      insertText(utf8, nowMs);
      return true;
    }
  }
  return false;
}

void TextFieldController::handleClick(double localX, double localY, bool shift,
                                      uint64_t nowMs) {
  size_t pos = layout_.hitTest(localX + scrollX_, localY + scrollY_);
  cursor_ = pos;
  if (!shift)
    anchor_ = pos;
  preferredX_ = -1.0;
  lastEditMs_ = nowMs;
}

void TextFieldController::handleDrag(double localX, double localY) {
  cursor_ = layout_.hitTest(localX + scrollX_, localY + scrollY_);
  preferredX_ = -1.0;
}

void TextFieldController::syncLayout(const std::string &fontFamily,
                                     double sizePx, double maxWidth, int weight,
                                     bool multiline, double spacingPx) {
  layout_.update(text_, fontFamily, sizePx, maxWidth, weight, multiline,
                 spacingPx);
  layoutSynced_ = true;
}

void TextFieldController::ensureCaretVisible(double viewportW,
                                             double viewportH) {
  Rect cr = layout_.caretRect(cursor_);
  if (viewportW > 0.0) {
    if (cr.x < scrollX_)
      scrollX_ = std::max(0.0, cr.x - 4.0);
    else if (cr.x + 2.0 > scrollX_ + viewportW)
      scrollX_ = cr.x + 6.0 - viewportW;
  }
  if (viewportH > 0.0) {
    if (cr.y < scrollY_)
      scrollY_ = std::max(0.0, cr.y - 2.0);
    else if (cr.y + cr.h > scrollY_ + viewportH)
      scrollY_ = cr.y + cr.h + 2.0 - viewportH;
  }
}

} // namespace lbar::ui
