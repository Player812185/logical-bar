#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"
#include "ui/BarPrimitives.hpp"
#include "ui/TextFieldController.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <cairo/cairo.h>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace lbar::sl {

enum class SlTabKind { Intelligence, Translator, Anime, Empty };

enum class SlHitKind {
  None,
  Card,
  TopTab,
  AiMsgRegen,
  AiMsgCopy,
  AiMsgToggleMd,
  AiMsgDelete,
  AiMsgThinkToggle,
  AiAttachRemove,
  AiSuggestion,
  AiInput,
  AiSend,
  AiCmdSlash,
  AiCmdClear,
  TransTargetBtn,
  TransSourceBtn,
  TransCopy,
  TransSearch,
  TransInput,
  TransPaste,
  TransClear,
  LangDialogScrim,
  LangDialogItem,
  LangDialogCancel,
};

struct SlHitZone {
  SlHitKind kind = SlHitKind::None;
  Rect rect{};
  int index = -1;
  std::string strData;
  int animId = 0;
};

inline int slAnimId(SlHitKind kind, int index = 0) {
  int idx = (index < 0) ? 0 : (index & 0xfffff);
  return ((static_cast<int>(kind) & 0x7f) << 20) + 1 + idx;
}

struct CachedMdEntry {
  std::string source;
  double width = 0.0;
  std::unique_ptr<lui::MarkdownDoc> doc;
};

struct SidebarLeftViewState {
  int activeTabIndex = 0;
  bool extended = false;
  bool pinned = false;
  bool detached = false;
  double slideOffsetX = 0.0;
  double cardWidthPx = 0.0; // 0 = snap to extended ? 750 : 460

  bool hasTabIndicator = false;
  double tabIndicatorRelX = 0.0;
  double tabIndicatorW = 0.0;
  double statusScrollFrac = 0.0;
  bool statusScrollAnimating = false;
  double langDialogFrac = 0.0;
  bool langDialogAnimating = false;
  std::string prevTargetLang;
  double targetLangSwitchFrac = 1.0;
  std::string prevSourceLang;
  double sourceLangSwitchFrac = 1.0;

  ui::TextFieldController aiInput;
  int selectedSuggestion = 0;
  double aiScrollY = 0.0;
  double aiMaxScroll = 0.0;
  bool focusAiInput = true;

  ui::TextFieldController transInput;
  bool showLangDialog = false;
  bool langDialogIsTarget = false;
  double langScrollY = 0.0;
  double langMaxScroll = 0.0;

  Rect cardRect{};
  Rect lastToolbarBarRect{};
  std::vector<Rect> lastTabRects;
  Rect aiListRect{};
  Rect langListRect{};
  std::vector<SlTabKind> tabs;
  std::vector<SlHitZone> hits;
  std::unordered_map<int, CachedMdEntry> mdCache;
  ui::HoverAnimSet hoverAnims;
};

std::vector<SlTabKind> computeSidebarLeftTabs(const BarConfig &cfg);

void renderSidebarLeft(cairo_t *cr, const BarServices &svc, int winW, int winH,
                       SidebarLeftViewState &vs, uint64_t nowMs = 0);

SlHitZone hitTestSidebarLeft(const SidebarLeftViewState &vs, double x,
                             double y);

} // namespace lbar::sl
