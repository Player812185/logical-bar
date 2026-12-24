#include "sidebar_left/SidebarLeftRender.hpp"

#include "ui/BarPrimitives.hpp"

#include <logical-ui/LogicalUI.hpp>

#include <algorithm>
#include <cmath>

namespace lbar::sl {

namespace {

constexpr double kSidebarPad = 10.0;
constexpr double kCardInsetEdge = 8.0;
constexpr double kCardInsetRight = 10.0;

void pushHit(SidebarLeftViewState &vs, SlHitKind kind, const Rect &r,
             int index = -1, const std::string &strData = "",
             int animId = 0) {
  if (animId == 0 && kind != SlHitKind::None && kind != SlHitKind::Card &&
      kind != SlHitKind::LangDialogScrim) {
    animId = slAnimId(kind, index);
  }
  vs.hits.push_back({kind, r, index, strData, animId});
}

void drawIntelligencePlaceholder(cairo_t *cr, const BarServices &svc,
                                 const Rect &area) {
  const auto &ap = svc.cfg.appearance();
  double cx = area.x + area.w * 0.5;
  double cy = area.y + area.h * 0.5;
  ui::drawMaterialShape(cr, ui::MaterialShapeKind::PixelCircle, cx, cy - 30.0,
                        80.0, ap.colors.colSecondaryContainer);
  ui::drawSymbol(cr, "neurology", 56.0, ap.colors.colOnSecondaryContainer, cx,
                 cy - 30.0, 1.0);

  ui::UiTextOptions tOpts;
  tOpts.family = ap.fontFamily.title;
  tOpts.sizePx = 19.0;
  tOpts.weight = 500;
  tOpts.align = ui::Align::Center;
  ui::drawUiText(cr, "Logical AI", ap.m3.m3outline,
                 Rect{area.x + 20.0, cy + 18.0, area.w - 40.0, 26.0}, tOpts);

  ui::UiTextOptions dOpts;
  dOpts.family = ap.fontFamily.main;
  dOpts.sizePx = ap.fontSize.small;
  dOpts.weight = 400;
  dOpts.align = ui::Align::Center;
  dOpts.wrap = true;
  dOpts.maxLines = 3;
  ui::drawUiText(cr, "Use the new Logical AI module", ap.m3.m3outline,
                 Rect{area.x + 24.0, cy + 48.0, area.w - 48.0, 48.0}, dOpts);
}

void drawTranslator(cairo_t *cr, const BarServices &svc, const Rect &area,
                    SidebarLeftViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &tr = svc.translator;
  double pad = 8.0;
  double ix = area.x + pad;
  double iw = area.w - pad * 2.0;

  auto drawLangBtn = [&](double y, const std::string &lang,
                         const std::string &prevLang, double switchFrac,
                         SlHitKind kind) {
    double bw = ui::measureUiText(cr, lang, ap.fontFamily.main,
                                  ap.fontSize.small, 500)
                    .x +
                46.0;
    bw = std::clamp(bw, 96.0, iw);
    Rect r{ix, y, bw, 34.0};
    int aid = slAnimId(kind);
    ui::drawRippleButton(cr, r, 17.0, ap.colors.colLayer2,
                         ap.colors.colLayer2Hover, ap.colors.colLayer2Active,
                         vs.hoverAnims.hover(aid), vs.hoverAnims.press(aid));
    Rect textR{r.x + 14.0, r.y, r.w - 40.0, r.h};
    cairo_save(cr);
    cairo_rectangle(cr, textR.x, r.y + 2.0, textR.w, r.h - 4.0);
    cairo_clip(cr);
    double f = std::clamp(switchFrac, 0.0, 1.0);
    if (f < 0.999 && !prevLang.empty()) {
      ui::UiTextOptions oldOpts;
      oldOpts.family = ap.fontFamily.main;
      oldOpts.sizePx = ap.fontSize.small;
      oldOpts.weight = 500;
      oldOpts.alpha = 1.0 - f;
      ui::drawUiText(cr, prevLang, ap.colors.colOnLayer1,
                     Rect{textR.x, textR.y - 10.0 * f, textR.w, textR.h},
                     oldOpts);
    }
    ui::UiTextOptions lopts;
    lopts.family = ap.fontFamily.main;
    lopts.sizePx = ap.fontSize.small;
    lopts.weight = 500;
    lopts.alpha = (f < 0.999 && !prevLang.empty()) ? f : 1.0;
    double dy = (f < 0.999 && !prevLang.empty()) ? (10.0 * (1.0 - f)) : 0.0;
    ui::drawUiText(cr, lang, ap.colors.colOnLayer1,
                   Rect{textR.x, textR.y + dy, textR.w, textR.h}, lopts);
    cairo_restore(cr);
    ui::drawSymbol(cr, "expand_more", 18.0, ap.colors.colSubtext,
                   r.x + r.w - 16.0, r.y + r.h * 0.5, 0.0);
    pushHit(vs, kind, r, -1, "", aid);
    return r;
  };

  double halfH = std::max(160.0, (area.h - pad * 2.0 - 34.0 * 2.0 - 24.0) * 0.5);

  // Target language selector + Output TextCanvas
  double curY = area.y + pad;
  drawLangBtn(curY, tr.targetLanguage(), vs.prevTargetLang,
              vs.targetLangSwitchFrac, SlHitKind::TransTargetBtn);
  curY += 40.0;

  Rect outCard{ix, curY, iw, halfH};
  lui::drawRoundedRect(cr, outCard.x, outCard.y, outCard.w, outCard.h,
                       ap.rounding.normal, ap.colors.colLayer2);
  bool hasOut = !trimCopy(tr.translatedText()).empty();
  ui::UiTextOptions oopts;
  oopts.family = ap.fontFamily.main;
  oopts.sizePx = ap.fontSize.small;
  oopts.weight = 450;
  oopts.wrap = true;
  oopts.maxLines = 40;
  ui::drawUiText(cr, hasOut ? tr.translatedText() : "Translation goes here...",
                 hasOut ? ap.colors.colOnLayer1 : ap.colors.colSubtext,
                 Rect{outCard.x + 15.0, outCard.y + 15.0, outCard.w - 30.0,
                      outCard.h - 62.0},
                 oopts);

  // Output action buttons (copy, search)
  double actY = outCard.y + outCard.h - 44.0;
  Rect searchR{outCard.x + outCard.w - 44.0, actY, 34.0, 34.0};
  Rect copyR{searchR.x - 38.0, actY, 34.0, 34.0};
  int copyAid = slAnimId(SlHitKind::TransCopy);
  int searchAid = slAnimId(SlHitKind::TransSearch);
  Color copyCol =
      Color::mix(ap.colors.colLayer3Active,
                 Color::mix(ap.colors.colLayer3Hover, ap.colors.colLayer3,
                            vs.hoverAnims.hover(copyAid)),
                 vs.hoverAnims.press(copyAid));
  Color searchCol =
      Color::mix(ap.colors.colLayer3Active,
                 Color::mix(ap.colors.colLayer3Hover, ap.colors.colLayer3,
                            vs.hoverAnims.hover(searchAid)),
                 vs.hoverAnims.press(searchAid));
  ui::drawRoundedRectCorners(cr, copyR.x, copyR.y, 34.0, 34.0, 17.0, 6.0, 6.0,
                             17.0, copyCol);
  ui::drawRoundedRectCorners(cr, searchR.x, searchR.y, 34.0, 34.0, 6.0, 17.0,
                             17.0, 6.0, searchCol);
  Color actFg = hasOut ? ap.colors.colOnLayer1 : ap.colors.colSubtext;
  ui::drawSymbol(cr, "content_copy", 18.0, actFg, copyR.x + 17.0,
                 copyR.y + 17.0, 0.0);
  ui::drawSymbol(cr, "travel_explore", 18.0, actFg, searchR.x + 17.0,
                 searchR.y + 17.0, 0.0);
  pushHit(vs, SlHitKind::TransCopy, copyR, -1, "", copyAid);
  pushHit(vs, SlHitKind::TransSearch, searchR, -1, "", searchAid);

  // Source language selector + Input TextCanvas
  curY = outCard.y + outCard.h + 12.0;
  drawLangBtn(curY, tr.sourceLanguage(), vs.prevSourceLang,
              vs.sourceLangSwitchFrac, SlHitKind::TransSourceBtn);
  curY += 40.0;

  Rect inCard{ix, curY, iw, std::max(150.0, area.y + area.h - pad - curY)};
  lui::drawRoundedRect(cr, inCard.x, inCard.y, inCard.w, inCard.h,
                       ap.rounding.normal, ap.colors.colLayer2);
  std::string inTxt = vs.transInput.text();
  ui::drawUiText(cr, inTxt.empty() ? "Enter text to translate..." : inTxt,
                 inTxt.empty() ? ap.colors.colSubtext : ap.colors.colOnLayer1,
                 Rect{inCard.x + 15.0, inCard.y + 15.0, inCard.w - 30.0,
                      inCard.h - 62.0},
                 oopts);
  pushHit(vs, SlHitKind::TransInput, inCard);

  double iActY = inCard.y + inCard.h - 44.0;
  ui::UiTextOptions cntOpts;
  cntOpts.family = ap.fontFamily.main;
  cntOpts.sizePx = ap.fontSize.smaller;
  ui::drawUiText(cr, std::to_string(inTxt.size()) + " characters",
                 ap.colors.colOnLayer1,
                 Rect{inCard.x + 18.0, iActY, 160.0, 34.0}, cntOpts);

  Rect clrR{inCard.x + inCard.w - 44.0, iActY, 34.0, 34.0};
  Rect pasteR{clrR.x - 38.0, iActY, 34.0, 34.0};
  int pasteAid = slAnimId(SlHitKind::TransPaste);
  int clrAid = slAnimId(SlHitKind::TransClear);
  Color pasteCol =
      Color::mix(ap.colors.colLayer3Active,
                 Color::mix(ap.colors.colLayer3Hover, ap.colors.colLayer3,
                            vs.hoverAnims.hover(pasteAid)),
                 vs.hoverAnims.press(pasteAid));
  Color clrCol =
      Color::mix(ap.colors.colLayer3Active,
                 Color::mix(ap.colors.colLayer3Hover, ap.colors.colLayer3,
                            vs.hoverAnims.hover(clrAid)),
                 vs.hoverAnims.press(clrAid));
  ui::drawRoundedRectCorners(cr, pasteR.x, pasteR.y, 34.0, 34.0, 17.0, 6.0, 6.0,
                             17.0, pasteCol);
  ui::drawRoundedRectCorners(cr, clrR.x, clrR.y, 34.0, 34.0, 6.0, 17.0, 17.0,
                             6.0, clrCol);
  ui::drawSymbol(cr, "content_paste", 18.0, ap.colors.colOnLayer1,
                 pasteR.x + 17.0, pasteR.y + 17.0, 0.0);
  ui::drawSymbol(cr, "close", 18.0,
                 inTxt.empty() ? ap.colors.colSubtext : ap.colors.colOnLayer1,
                 clrR.x + 17.0, clrR.y + 17.0, 0.0);
  pushHit(vs, SlHitKind::TransPaste, pasteR, -1, "", pasteAid);
  pushHit(vs, SlHitKind::TransClear, clrR, -1, "", clrAid);

  // Language SelectionDialog overlay (animated scrim + M3E spring scale)
  double dfRaw = vs.langDialogAnimating
                     ? vs.langDialogFrac
                     : (vs.showLangDialog ? 1.0 : 0.0);
  double df = std::clamp(dfRaw, 0.0, 1.0);
  double dfSpatial = std::clamp(dfRaw, 0.0, 1.06);
  if (df > 0.01) {
    lui::drawRoundedRect(cr, area.x, area.y, area.w, area.h, ap.rounding.normal,
                         ap.colors.colScrim.withAlpha(ap.colors.colScrim.a * df));
    if (vs.showLangDialog)
      pushHit(vs, SlHitKind::LangDialogScrim, area);
    double dw = area.w - 40.0;
    double dh = std::min(460.0, area.h - 48.0);
    Rect dlg{area.x + 20.0, area.y + (area.h - dh) * 0.5, dw, dh};
    double dcx = dlg.x + dlg.w * 0.5;
    double dcy = dlg.y + dlg.h * 0.5;
    double scale = 0.94 + 0.06 * dfSpatial;
    cairo_save(cr);
    cairo_translate(cr, dcx, dcy);
    cairo_scale(cr, scale, scale);
    cairo_translate(cr, -dcx, -dcy);
    if (df < 0.999)
      cairo_push_group(cr);

    lui::drawRoundedRect(cr, dlg.x, dlg.y, dlg.w, dlg.h, ap.rounding.large,
                         ap.m3.m3surfaceContainerHigh);
    ui::UiTextOptions hOpts;
    hOpts.family = ap.fontFamily.title;
    hOpts.sizePx = ap.fontSize.larger;
    hOpts.weight = 500;
    ui::drawUiText(cr, "Select Language", ap.m3.m3onSurface,
                   Rect{dlg.x + 18.0, dlg.y + 16.0, dlg.w - 36.0, 26.0}, hOpts);
    Rect listR{dlg.x + 10.0, dlg.y + 52.0, dlg.w - 20.0, dlg.h - 108.0};
    vs.langListRect = listR;
    const auto &langs = tr.languages();
    double totalH = langs.size() * 36.0;
    vs.langMaxScroll = std::max(0.0, totalH - listR.h);
    vs.langScrollY = std::clamp(vs.langScrollY, 0.0, vs.langMaxScroll);
    std::string cur =
        vs.langDialogIsTarget ? tr.targetLanguage() : tr.sourceLanguage();

    cairo_save(cr);
    cairo_rectangle(cr, listR.x, listR.y, listR.w, listR.h);
    cairo_clip(cr);
    double ly = listR.y - vs.langScrollY;
    for (size_t i = 0; i < langs.size(); ++i) {
      Rect lr{listR.x, ly, listR.w, 34.0};
      if (lr.y + lr.h >= listR.y && lr.y <= listR.y + listR.h) {
        bool sel = (langs[i] == cur);
        int itemAid = slAnimId(SlHitKind::LangDialogItem, static_cast<int>(i));
        double ihov = vs.hoverAnims.hover(itemAid);
        double iprs = vs.hoverAnims.press(itemAid);
        Color baseBg = sel ? ap.colors.colSecondaryContainer
                           : Color{0, 0, 0, 0};
        Color hovBg = sel ? ap.colors.colSecondaryContainerHover
                          : ap.colors.colOnSurface.withAlpha(0.06);
        Color actBg = sel ? ap.colors.colSecondaryContainerActive
                          : ap.colors.colOnSurface.withAlpha(0.12);
        ui::drawRippleButton(cr, lr, 10.0, baseBg, hovBg, actBg, ihov, iprs);
        ui::UiTextOptions lopts;
        lopts.family = ap.fontFamily.main;
        lopts.sizePx = ap.fontSize.small;
        lopts.weight = sel ? 600 : 450;
        ui::drawUiText(cr, langs[i],
                       sel ? ap.colors.colOnSecondaryContainer
                           : ap.m3.m3onSurface,
                       Rect{lr.x + 14.0, lr.y, lr.w - 28.0, lr.h}, lopts);
        if (vs.showLangDialog) {
          pushHit(vs, SlHitKind::LangDialogItem, lr, static_cast<int>(i),
                  langs[i], itemAid);
        }
      }
      ly += 36.0;
    }
    cairo_restore(cr);

    Rect cancelR{dlg.x + dlg.w - 86.0, dlg.y + dlg.h - 46.0, 72.0, 32.0};
    int cancelAid = slAnimId(SlHitKind::LangDialogCancel);
    ui::drawRippleButton(cr, cancelR, 16.0, Color{0, 0, 0, 0},
                         ap.colors.colPrimary.withAlpha(0.08),
                         ap.colors.colPrimary.withAlpha(0.16),
                         vs.hoverAnims.hover(cancelAid),
                         vs.hoverAnims.press(cancelAid));
    ui::UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.small;
    bOpts.weight = 500;
    bOpts.align = ui::Align::Center;
    ui::drawUiText(cr, "Cancel", ap.colors.colPrimary, cancelR, bOpts);
    if (vs.showLangDialog)
      pushHit(vs, SlHitKind::LangDialogCancel, cancelR, -1, "", cancelAid);

    if (df < 0.999) {
      cairo_pop_group_to_source(cr);
      cairo_paint_with_alpha(cr, df);
    }
    cairo_restore(cr);
  }
}

} // namespace

std::vector<SlTabKind> computeSidebarLeftTabs(const BarConfig &cfg) {
  std::vector<SlTabKind> tabs;
  if (cfg.policyAi != 0)
    tabs.push_back(SlTabKind::Intelligence);
  if (cfg.translatorEnable)
    tabs.push_back(SlTabKind::Translator);
  if (cfg.policyWeeb == 1)
    tabs.push_back(SlTabKind::Anime);
  return tabs;
}

void renderSidebarLeft(cairo_t *cr, const BarServices &svc, int winW, int winH,
                       SidebarLeftViewState &vs, uint64_t) {
  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  vs.hits.clear();
  vs.tabs = computeSidebarLeftTabs(cfg);
  if (!vs.tabs.empty()) {
    vs.activeTabIndex =
        std::clamp(vs.activeTabIndex, 0, static_cast<int>(vs.tabs.size()) - 1);
  } else {
    vs.activeTabIndex = 0;
  }

  Rect card;
  if (vs.detached) {
    card = {0.0, 0.0, static_cast<double>(winW), static_cast<double>(winH)};
    lui::drawRoundedRect(cr, card.x, card.y, card.w, card.h, 0.0,
                         ap.colors.colLayer0);
  } else {
    double targetW =
        (vs.cardWidthPx > 100.0) ? vs.cardWidthPx : (vs.extended ? 750.0 : 460.0);
    double cardW = std::min(static_cast<double>(winW) - kCardInsetEdge -
                                kCardInsetRight,
                            targetW - kCardInsetEdge - kCardInsetRight);
    card = {kCardInsetEdge + vs.slideOffsetX, kCardInsetEdge,
            std::max(100.0, cardW),
            std::max(200.0, static_cast<double>(winH) - kCardInsetEdge * 2.0)};
    lui::drawSoftShadow(cr, card.x, card.y, card.w, card.h, 19.0,
                        ap.colors.colShadow, 10.0, 2.0);
    lui::drawRoundedRect(cr, card.x, card.y, card.w, card.h, 19.0,
                         ap.colors.colLayer0, ap.colors.colLayer0Border, 1.0);
  }
  vs.cardRect = card;
  pushHit(vs, SlHitKind::Card, card);

  double ix = card.x + kSidebarPad;
  double iy = card.y + kSidebarPad;
  double iw = card.w - kSidebarPad * 2.0;

  // Top Toolbar (height 56, padding 8, radius 28) wrapping ToolbarTabBar (40px)
  vs.lastTabRects.clear();
  if (!vs.tabs.empty()) {
    constexpr double kToolbarH = 56.0;
    constexpr double kToolbarPad = 8.0;
    constexpr double kTabBarH = 40.0;
    constexpr double kTabSpacing = 4.0;
    std::vector<ui::TabBarItem> items;
    std::vector<double> rawWidths;
    std::vector<Rect> rects;
    std::vector<double> hovers(vs.tabs.size(), 0.0);
    double totalW = 0.0;
    for (size_t i = 0; i < vs.tabs.size(); ++i) {
      auto t = vs.tabs[i];
      std::string icon = (t == SlTabKind::Intelligence) ? "neurology"
                         : (t == SlTabKind::Translator) ? "translate"
                                                        : "bookmark_heart";
      std::string lbl = (t == SlTabKind::Intelligence) ? "Intelligence"
                        : (t == SlTabKind::Translator) ? "Translator"
                                                       : "Anime";
      double tw = ui::measureUiText(cr, lbl, ap.fontFamily.main,
                                    ap.fontSize.small, 450)
                      .x +
                  50.0;
      items.push_back({icon, lbl});
      rawWidths.push_back(tw);
      totalW += tw;
      if (i + 1 < vs.tabs.size())
        totalW += kTabSpacing;
      hovers[i] = vs.hoverAnims.hover(
          slAnimId(SlHitKind::TopTab, static_cast<int>(i)));
    }
    double maxInnerW = std::max(60.0, iw - kToolbarPad * 2.0);
    double barW = std::min(totalW, maxInnerW);
    double toolbarW = barW + kToolbarPad * 2.0;
    Rect toolbarR{ix + (iw - toolbarW) * 0.5, iy, toolbarW, kToolbarH};
    lui::drawRoundedRect(cr, toolbarR.x, toolbarR.y, toolbarR.w, toolbarR.h,
                         kToolbarH * 0.5, ap.m3.m3surfaceContainer);

    Rect barR{toolbarR.x + kToolbarPad, toolbarR.y + kToolbarPad, barW,
              kTabBarH};
    double itemScale =
        (totalW > barW && totalW > 0.0) ? (barW / totalW) : 1.0;
    double rx = barR.x;
    for (size_t i = 0; i < items.size(); ++i) {
      double tw = rawWidths[i] * itemScale;
      rects.push_back({rx, barR.y, tw, barR.h});
      rx += tw + kTabSpacing * itemScale;
    }
    vs.lastToolbarBarRect = barR;
    vs.lastTabRects = rects;

    const auto &actR = rects[vs.activeTabIndex];
    double indX = actR.x;
    double indW = actR.w;
    if (vs.hasTabIndicator && vs.tabIndicatorW > 1.0) {
      indX = barR.x + vs.tabIndicatorRelX;
      indW = vs.tabIndicatorW;
    }
    ui::drawToolbarTabBar(cr, ap, barR, items, rects, indX, indW,
                          vs.activeTabIndex, hovers);
    for (size_t i = 0; i < rects.size(); ++i) {
      int aid = slAnimId(SlHitKind::TopTab, static_cast<int>(i));
      pushHit(vs, SlHitKind::TopTab, rects[i], static_cast<int>(i), "", aid);
    }
    iy += kToolbarH + kSidebarPad;
  }

  // Main content container (colLayer1)
  Rect content{ix, iy, iw, std::max(100.0, card.y + card.h - kSidebarPad - iy)};
  lui::drawRoundedRect(cr, content.x, content.y, content.w, content.h,
                       ap.rounding.normal, ap.colors.colLayer1);

  if (vs.tabs.empty()) {
    ui::UiTextOptions popts;
    popts.family = ap.fontFamily.main;
    popts.sizePx = ap.fontSize.normal;
    popts.align = ui::Align::Center;
    ui::drawUiText(cr,
                   (cfg.policyWeeb == 2) ? "Nothing"
                                         : "Enjoy your empty sidebar...",
                   ap.colors.colSubtext, content, popts);
    return;
  }

  SlTabKind cur = vs.tabs[vs.activeTabIndex];
  if (cur == SlTabKind::Intelligence) {
    drawIntelligencePlaceholder(cr, svc, content);
  } else if (cur == SlTabKind::Translator) {
    drawTranslator(cr, svc, content, vs);
  } else {
    ui::UiTextOptions popts;
    popts.family = ap.fontFamily.main;
    popts.sizePx = ap.fontSize.normal;
    popts.align = ui::Align::Center;
    ui::drawUiText(cr, "Anime board (optional plugin tab)", ap.colors.colSubtext,
                   content, popts);
  }
}

SlHitZone hitTestSidebarLeft(const SidebarLeftViewState &vs, double x,
                             double y) {
  for (int i = static_cast<int>(vs.hits.size()) - 1; i >= 0; --i) {
    if (vs.hits[i].rect.contains(x, y))
      return vs.hits[i];
  }
  return {};
}

} // namespace lbar::sl
