#include "sidebar_left/SidebarLeftRender.hpp"

#include "ui/BarPrimitives.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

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

std::string capitalizeFirst(const std::string &s) {
  if (s.empty())
    return s;
  std::string out = s;
  if (out[0] >= 'a' && out[0] <= 'z')
    out[0] = static_cast<char>(out[0] - 'a' + 'A');
  return out;
}

struct SplitThink {
  bool hasThink = false;
  std::string thinkText;
  std::string bodyText;
};

SplitThink extractThinkBlock(const std::string &raw) {
  SplitThink out;
  const std::string openTag = "<think>";
  const std::string closeTag = "</think>";
  size_t s = raw.find(openTag);
  if (s == std::string::npos) {
    out.bodyText = raw;
    return out;
  }
  out.hasThink = true;
  size_t contentStart = s + openTag.size();
  size_t e = raw.find(closeTag, contentStart);
  if (e == std::string::npos) {
    out.thinkText = trimCopy(raw.substr(contentStart));
    out.bodyText = trimCopy(raw.substr(0, s));
  } else {
    out.thinkText = trimCopy(raw.substr(contentStart, e - contentStart));
    out.bodyText =
        trimCopy(raw.substr(0, s) + "\n" + raw.substr(e + closeTag.size()));
  }
  return out;
}

void drawAiChat(cairo_t *cr, const BarServices &svc, const Rect &area,
                SidebarLeftViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &ai = svc.ai;
  double pad = 4.0;
  Rect inner{area.x + pad, area.y + pad, area.w - pad * 2.0,
             area.h - pad * 2.0};

  // Bottom Input Area height computation
  std::string inputText = vs.aiInput.text();
  auto suggestions = ai.suggestionsFor(inputText);
  bool showSug = !suggestions.empty() && !inputText.empty();
  if (showSug) {
    vs.selectedSuggestion = std::clamp(
        vs.selectedSuggestion, 0, static_cast<int>(suggestions.size()) - 1);
  } else {
    vs.selectedSuggestion = 0;
  }

  double sugH = 0.0;
  if (showSug) {
    sugH = 30.0 + 5.0; // chips row
    if (!suggestions[vs.selectedSuggestion].description.empty())
      sugH += 26.0 + 4.0; // description box
  }

  double attachH = ai.pendingFilePath().empty() ? 0.0 : 34.0;
  double inputTextW = inner.w - 64.0;
  double measuredInputH =
      inputText.empty()
          ? 40.0
          : ui::measureUiTextWrapped(inputText, ap.fontFamily.main,
                                     ap.fontSize.small, inputTextW, 450)
                .y +
                20.0;
  double inputBoxH = std::clamp(measuredInputH, 42.0, 140.0);
  double cmdRowH = 30.0;
  double inputCardH = attachH + inputBoxH + 5.0 + cmdRowH + 10.0;
  Rect inputCard{inner.x, inner.y + inner.h - inputCardH, inner.w, inputCardH};

  double msgAreaH =
      std::max(80.0, inputCard.y - inner.y - sugH - 6.0);
  Rect msgArea{inner.x, inner.y, inner.w, msgAreaH};
  vs.aiListRect = msgArea;

  // Messages or Empty PagePlaceholder
  const auto &msgs = ai.messages();
  double statusTopH = 46.0;

  if (msgs.empty()) {
    double cx = msgArea.x + msgArea.w * 0.5;
    double cy = msgArea.y + msgArea.h * 0.5;
    ui::drawMaterialShape(cr, ui::MaterialShapeKind::PixelCircle, cx, cy - 36.0,
                          80.0, ap.colors.colSecondaryContainer);
    ui::drawSymbol(cr, "neurology", 56.0, ap.colors.colOnSecondaryContainer, cx,
                   cy - 36.0, 1.0);
    ui::UiTextOptions tOpts;
    tOpts.family = ap.fontFamily.title;
    tOpts.sizePx = 19.0;
    tOpts.weight = 500;
    tOpts.align = ui::Align::Center;
    ui::drawUiText(cr, "Large language models", ap.m3.m3outline,
                   Rect{msgArea.x + 12.0, cy + 12.0, msgArea.w - 24.0, 26.0},
                   tOpts);

    const std::string desc = "Type /key to get started with online models\n"
                             "Ctrl+O to expand sidebar\n"
                             "Ctrl+P to pin sidebar\n"
                             "Ctrl+D to detach sidebar";
    double maxLineW = 0.0;
    for (const char *line : {"Type /key to get started with online models",
                             "Ctrl+O to expand sidebar",
                             "Ctrl+P to pin sidebar",
                             "Ctrl+D to detach sidebar"}) {
      maxLineW =
          std::max(maxLineW, ui::measureUiText(cr, line, ap.fontFamily.main,
                                               ap.fontSize.small, 400)
                                 .x);
    }
    double descW = std::min(msgArea.w - 36.0, maxLineW + 4.0);
    double descX = cx - descW * 0.5;
    ui::UiTextOptions dOpts;
    dOpts.family = ap.fontFamily.main;
    dOpts.sizePx = ap.fontSize.small;
    dOpts.weight = 400;
    dOpts.align = ui::Align::Left;
    dOpts.wrap = true;
    dOpts.maxLines = 6;
    ui::drawUiText(cr, desc, ap.m3.m3outline,
                   Rect{descX, cy + 43.0, descW, 84.0}, dOpts);
    vs.aiMaxScroll = 0.0;
    vs.mdCache.clear();
  } else {
    cairo_save(cr);
    lui::roundedRectPath(cr, msgArea.x, msgArea.y, msgArea.w, msgArea.h,
                         ap.rounding.small);
    cairo_clip(cr);

    struct MsgLayout {
      const AiMessageEntry *m;
      SplitThink split;
      double totalH;
      double thinkH;
      double bodyH;
      double bodyW;
    };
    std::vector<MsgLayout> layouts;
    layouts.reserve(msgs.size());
    double sumH = statusTopH + 6.0;
    double msgPad = 7.0;
    double headerH = 38.0;
    double bodyW = std::max(80.0, msgArea.w - msgPad * 2.0 - 8.0);

    for (const auto &m : msgs) {
      if (!m.visibleToUser)
        continue;
      auto sp = extractThinkBlock(m.content);
      double thinkH = 0.0;
      if (sp.hasThink) {
        if (m.thinkExpanded && !sp.thinkText.empty()) {
          double th =
              ui::measureUiTextWrapped(sp.thinkText, ap.fontFamily.main,
                                       ap.fontSize.smaller, bodyW - 20.0, 400)
                  .y;
          thinkH = 28.0 + th + 12.0;
        } else {
          thinkH = 28.0;
        }
      }
      double bodyH = 0.0;
      if (!m.done && sp.bodyText.empty() && !sp.hasThink) {
        bodyH = 30.0;
      } else if (m.renderMarkdown && !sp.bodyText.empty()) {
        auto &entry = vs.mdCache[m.id];
        if (!entry.doc)
          entry.doc = std::make_unique<lui::MarkdownDoc>();
        if (entry.source != sp.bodyText ||
            std::abs(entry.width - bodyW) > 0.5) {
          entry.source = sp.bodyText;
          entry.width = bodyW;
          entry.doc->update(sp.bodyText, bodyW, ap.luiTheme, 13.5);
        }
        bodyH = entry.doc->totalHeight() + 6.0;
      } else if (!sp.bodyText.empty()) {
        bodyH =
            ui::measureUiTextWrapped(sp.bodyText, ap.fontFamily.monospace,
                                     12.5, bodyW - 8.0, 400)
                .y +
            10.0;
      }
      double cardH = msgPad * 2.0 + headerH + 6.0 +
                     (thinkH > 0.0 ? thinkH + 6.0 : 0.0) + bodyH;
      layouts.push_back({&m, std::move(sp), cardH, thinkH, bodyH, bodyW});
      sumH += cardH + 10.0;
    }

    // Drop markdown docs for messages that no longer exist / no longer render
    // markdown, so the cache cannot grow without bound.
    for (auto it = vs.mdCache.begin(); it != vs.mdCache.end();) {
      bool used = false;
      for (const auto &ml : layouts) {
        if (ml.m->id == it->first && ml.m->renderMarkdown &&
            !ml.split.bodyText.empty()) {
          used = true;
          break;
        }
      }
      it = used ? std::next(it) : vs.mdCache.erase(it);
    }

    vs.aiMaxScroll = std::max(0.0, sumH - msgArea.h);
    vs.aiScrollY = std::clamp(vs.aiScrollY, 0.0, vs.aiMaxScroll);

    double my = msgArea.y + statusTopH + 6.0 - vs.aiScrollY;
    for (const auto &ml : layouts) {
      const auto &m = *ml.m;
      Rect card{msgArea.x, my, msgArea.w, ml.totalH};
      if (card.y + card.h >= msgArea.y - 4.0 &&
          card.y <= msgArea.y + msgArea.h + 4.0) {
        lui::drawRoundedRect(cr, card.x, card.y, card.w, card.h,
                             ap.rounding.normal, ap.colors.colLayer1);

        // Header pill (colSecondaryContainer)
        Rect hdr{card.x + msgPad, card.y + msgPad, card.w - msgPad * 2.0,
                 headerH};
        lui::drawRoundedRect(cr, hdr.x, hdr.y, hdr.w, hdr.h, ap.rounding.small,
                             ap.colors.colSecondaryContainer);

        // Role icon
        const auto *modelInfo = ai.findModel(m.modelId);
        cairo_surface_t *ico = nullptr;
        if (m.role == "assistant" && modelInfo && !modelInfo->icon.empty()) {
          ico = const_cast<IconTheme &>(svc.icons)
                    .getTintedSymbolicAsset(modelInfo->icon, 36,
                                            ap.m3.m3onSecondaryContainer);
        }
        if (ico) {
          cairo_save(cr);
          cairo_translate(cr, hdr.x + 12.0, hdr.y + (hdr.h - 18.0) * 0.5);
          double sc =
              18.0 / static_cast<double>(cairo_image_surface_get_width(ico));
          cairo_scale(cr, sc, sc);
          cairo_set_source_surface(cr, ico, 0, 0);
          cairo_paint(cr);
          cairo_restore(cr);
        } else {
          const char *sym = (m.role == "user")        ? "person"
                            : (m.role == "interface") ? "settings"
                                                      : "neurology";
          ui::drawSymbol(cr, sym, 19.0, ap.m3.m3onSecondaryContainer,
                         hdr.x + 21.0, hdr.y + hdr.h * 0.5, 0.0);
        }

        // Action buttons right-aligned
        double bx = hdr.x + hdr.w - 4.0;
        auto drawHdrBtn = [&](SlHitKind kind, const char *icon, bool active) {
          bx -= 26.0;
          Rect br{bx, hdr.y + (hdr.h - 26.0) * 0.5, 26.0, 26.0};
          int aid = slAnimId(kind, m.id);
          double hov = vs.hoverAnims.hover(aid);
          double prs = vs.hoverAnims.press(aid);
          Color baseBg = active ? ap.colors.colPrimary
                                : Color{0, 0, 0, 0};
          Color hovBg = active ? ap.colors.colPrimaryHover
                               : ap.m3.m3onSecondaryContainer.withAlpha(0.10);
          Color actBg = active ? ap.colors.colPrimaryActive
                               : ap.m3.m3onSecondaryContainer.withAlpha(0.18);
          ui::drawRippleButton(cr, br, 13.0, baseBg, hovBg, actBg, hov, prs);
          ui::drawSymbol(cr, icon, 15.0 - prs * 1.0,
                         active ? ap.colors.colOnPrimary
                                : ap.m3.m3onSecondaryContainer,
                         br.x + 13.0, br.y + 13.0, 0.0);
          pushHit(vs, kind, br, m.id, "", aid);
          bx -= 3.0;
        };
        drawHdrBtn(SlHitKind::AiMsgDelete, "close", false);
        drawHdrBtn(SlHitKind::AiMsgToggleMd, "code", !m.renderMarkdown);
        drawHdrBtn(SlHitKind::AiMsgCopy, "content_copy", false);
        if (m.role == "assistant")
          drawHdrBtn(SlHitKind::AiMsgRegen, "refresh", false);
        if (m.role == "interface") {
          bx -= 18.0;
          ui::drawSymbol(cr, "visibility_off", 14.0, ap.colors.colSubtext,
                         bx + 9.0, hdr.y + hdr.h * 0.5, 0.0);
          bx -= 4.0;
        }

        std::string author =
            (m.role == "assistant" && modelInfo)
                ? modelInfo->name
                : ((m.role == "user" && !svc.sysInfo.data().username.empty())
                       ? svc.sysInfo.data().username
                       : (m.role == "user" ? "User" : "Interface"));
        ui::UiTextOptions aopts;
        aopts.family = ap.fontFamily.main;
        aopts.sizePx = ap.fontSize.normal;
        aopts.weight = 500;
        ui::drawUiText(cr, author, ap.m3.m3onSecondaryContainer,
                       Rect{hdr.x + 38.0, hdr.y,
                            std::max(10.0, bx - (hdr.x + 42.0)), hdr.h},
                       aopts);

        double curY = hdr.y + hdr.h + 6.0;
        double contentX = card.x + msgPad + 4.0;

        // Think block
        if (ml.split.hasThink) {
          Rect tb{contentX, curY, ml.bodyW, ml.thinkH};
          lui::drawRoundedRect(cr, tb.x, tb.y, tb.w, tb.h, ap.rounding.small,
                               ap.colors.colLayer2);
          Rect tbh{tb.x, tb.y, tb.w, 28.0};
          int thAid = slAnimId(SlHitKind::AiMsgThinkToggle, m.id);
          double thHov = vs.hoverAnims.hover(thAid);
          double thPrs = vs.hoverAnims.press(thAid);
          ui::drawRippleButton(cr, tbh, ap.rounding.small, Color{0, 0, 0, 0},
                               ap.colors.colLayer2Hover,
                               ap.colors.colLayer2Active, thHov, thPrs);
          ui::drawSymbol(cr, "psychology", 15.0, ap.colors.colSubtext,
                         tbh.x + 14.0, tbh.y + 14.0, 0.0);
          ui::UiTextOptions thopts;
          thopts.family = ap.fontFamily.main;
          thopts.sizePx = ap.fontSize.smaller;
          thopts.weight = 600;
          ui::drawUiText(cr, "Thought", ap.colors.colSubtext,
                         Rect{tbh.x + 28.0, tbh.y, tbh.w - 58.0, 28.0}, thopts);
          ui::drawSymbol(cr, m.thinkExpanded ? "expand_less" : "expand_more",
                         16.0, ap.colors.colSubtext, tbh.x + tbh.w - 16.0,
                         tbh.y + 14.0, 0.0);
          pushHit(vs, SlHitKind::AiMsgThinkToggle, tbh, m.id, "", thAid);
          if (m.thinkExpanded && !ml.split.thinkText.empty()) {
            ui::UiTextOptions txtopts;
            txtopts.family = ap.fontFamily.main;
            txtopts.sizePx = ap.fontSize.smaller;
            txtopts.weight = 400;
            txtopts.wrap = true;
            txtopts.maxLines = 40;
            ui::drawUiText(cr, ml.split.thinkText, ap.colors.colSubtext,
                           Rect{tb.x + 10.0, tb.y + 28.0, tb.w - 20.0,
                                ml.thinkH - 34.0},
                           txtopts);
          }
          curY += ml.thinkH + 6.0;
        }

        // Body (MarkdownDoc or raw monospace or loading)
        if (!m.done && ml.split.bodyText.empty() && !ml.split.hasThink) {
          ui::UiTextOptions lopts;
          lopts.family = ap.fontFamily.main;
          lopts.sizePx = ap.fontSize.small;
          ui::drawUiText(cr, "Thinking…", ap.colors.colSubtext,
                         Rect{contentX, curY, ml.bodyW, 24.0}, lopts);
        } else if (m.renderMarkdown && !ml.split.bodyText.empty()) {
          auto it = vs.mdCache.find(m.id);
          if (it != vs.mdCache.end() && it->second.doc) {
            it->second.doc->draw(cr, contentX, curY, msgArea.y - 40.0,
                                 msgArea.y + msgArea.h + 40.0, ap.luiTheme,
                                 1.0);
          }
        } else if (!ml.split.bodyText.empty()) {
          ui::UiTextOptions ropts;
          ropts.family = ap.fontFamily.monospace;
          ropts.sizePx = 12.5;
          ropts.weight = 400;
          ropts.wrap = true;
          ropts.maxLines = 200;
          ui::drawUiText(cr, ml.split.bodyText, ap.colors.colOnLayer1,
                         Rect{contentX + 4.0, curY + 2.0, ml.bodyW - 8.0,
                              ml.bodyH},
                         ropts);
        }
      }
      my += ml.totalH + 10.0;
    }
    cairo_restore(cr);
  }

  // Floating status pill top-center
  {
    std::string tempStr;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.1f", ai.temperature());
    tempStr = buf;
    bool hasKey = ai.currentModelHasApiKey();
    bool hasTok = (ai.tokenCount().total > 0);
    double stW = 20.0 + 20.0 + 24.0 + 20.0 + 26.0 + (hasTok ? 76.0 : 0.0);
    double stH = 38.0;
    double stRad = std::max(8.0, ap.rounding.normal - pad);
    double scrollFrac =
        vs.statusScrollAnimating ? std::clamp(vs.statusScrollFrac, 0.0, 1.0)
                                 : (vs.aiScrollY > 2.0 ? 1.0 : 0.0);
    Rect stR{msgArea.x + (msgArea.w - stW) * 0.5, msgArea.y + 4.0, stW, stH};
    if (scrollFrac > 0.01) {
      lui::drawSoftShadow(cr, stR.x, stR.y, stR.w, stR.h, stRad,
                          ap.colors.colShadow.withAlpha(ap.colors.colShadow.a *
                                                        scrollFrac),
                          8.0, 2.0);
    }
    Color stBg = Color::mix(ap.colors.colLayer2Base, ap.colors.colLayer2,
                            scrollFrac);
    lui::drawRoundedRect(cr, stR.x, stR.y, stR.w, stR.h, stRad, stBg);
    double sx = stR.x + 12.0;
    double cy = stR.y + stR.h * 0.5;
    ui::drawSymbol(cr, hasKey ? "key" : "key_off", 18.0, ap.colors.colSubtext,
                   sx + 9.0, cy, 0.0);
    sx += 26.0;
    lui::drawRoundedRect(cr, sx, cy - 2.0, 4.0, 4.0, 2.0,
                         ap.colors.colOutlineVariant);
    sx += 12.0;
    ui::drawSymbol(cr, "device_thermostat", 18.0, ap.colors.colSubtext,
                   sx + 9.0, cy, 0.0);
    ui::UiTextOptions sopts;
    sopts.family = ap.fontFamily.main;
    sopts.sizePx = ap.fontSize.small;
    sopts.weight = 450;
    sopts.elideRight = false;
    ui::drawUiText(cr, tempStr, ap.colors.colSubtext,
                   Rect{sx + 20.0, stR.y, 28.0, stR.h}, sopts);
    sx += 50.0;
    if (hasTok) {
      lui::drawRoundedRect(cr, sx, cy - 2.0, 4.0, 4.0, 2.0,
                           ap.colors.colOutlineVariant);
      sx += 12.0;
      ui::drawSymbol(cr, "token", 18.0, ap.colors.colSubtext, sx + 9.0, cy,
                     0.0);
      ui::drawUiText(cr, std::to_string(ai.tokenCount().total),
                     ap.colors.colSubtext,
                     Rect{sx + 22.0, stR.y, 44.0, stR.h}, sopts);
    }
  }

  // Suggestions autocomplete bar
  if (showSug) {
    double sy = msgArea.y + msgArea.h + 4.0;
    const auto &sel = suggestions[vs.selectedSuggestion];
    if (!sel.description.empty()) {
      Rect descR{inner.x, sy, inner.w, 26.0};
      lui::drawRoundedRect(cr, descR.x, descR.y, descR.w, descR.h, 8.0,
                           ap.colors.colLayer2);
      ui::UiTextOptions dopts;
      dopts.family = ap.fontFamily.main;
      dopts.sizePx = ap.fontSize.smaller;
      ui::drawUiText(cr, sel.description, ap.colors.colSubtext,
                     Rect{descR.x + 10.0, descR.y, descR.w - 20.0, descR.h},
                     dopts);
      sy += 30.0;
    }
    double cx = inner.x;
    for (size_t i = 0; i < suggestions.size() && i < 6; ++i) {
      const auto &s = suggestions[i];
      std::string lbl = s.displayName.empty() ? s.name : s.displayName;
      double cw = ui::measureUiText(cr, lbl, ap.fontFamily.main,
                                    ap.fontSize.small, 500)
                      .x +
                  20.0;
      if (cx + cw > inner.x + inner.w)
        break;
      Rect chip{cx, sy, cw, 28.0};
      bool isSel = (static_cast<int>(i) == vs.selectedSuggestion);
      int chipAid = slAnimId(SlHitKind::AiSuggestion, static_cast<int>(i));
      double chipHov = vs.hoverAnims.hover(chipAid);
      double chipPrs = vs.hoverAnims.press(chipAid);
      ui::drawRippleButton(
          cr, chip, 14.0,
          isSel ? ap.colors.colSecondaryContainerHover
                : ap.colors.colSecondaryContainer,
          ap.colors.colSecondaryContainerHover,
          ap.colors.colSecondaryContainerActive, chipHov, chipPrs);
      ui::UiTextOptions copts;
      copts.family = ap.fontFamily.main;
      copts.sizePx = ap.fontSize.small;
      copts.weight = 500;
      copts.align = ui::Align::Center;
      ui::drawUiText(cr, lbl, ap.m3.m3onSurface, chip, copts);
      pushHit(vs, SlHitKind::AiSuggestion, chip, static_cast<int>(i), s.name,
              chipAid);
      cx += cw + 5.0;
    }
  }

  // Bottom colLayer2 Input Card
  lui::drawRoundedRect(cr, inputCard.x, inputCard.y, inputCard.w, inputCard.h,
                       ap.rounding.normal - pad, ap.colors.colLayer2);
  double iy = inputCard.y;

  if (!ai.pendingFilePath().empty()) {
    Rect af{inputCard.x + 6.0, iy + 5.0, inputCard.w - 12.0, 26.0};
    lui::drawRoundedRect(cr, af.x, af.y, af.w, af.h, 8.0,
                         ap.colors.colLayer3);
    ui::drawSymbol(cr, "attach_file", 14.0, ap.colors.colOnLayer2, af.x + 12.0,
                   af.y + 13.0, 0.0);
    std::string fname = fs::path(ai.pendingFilePath()).filename().string();
    ui::UiTextOptions fopts;
    fopts.family = ap.fontFamily.main;
    fopts.sizePx = ap.fontSize.smaller;
    ui::drawUiText(cr, fname, ap.colors.colOnLayer2,
                   Rect{af.x + 24.0, af.y, af.w - 50.0, af.h}, fopts);
    Rect rmR{af.x + af.w - 24.0, af.y + 2.0, 22.0, 22.0};
    int rmAid = slAnimId(SlHitKind::AiAttachRemove);
    ui::drawRippleButton(cr, rmR, 11.0, Color{0, 0, 0, 0},
                         ap.colors.colLayer3Hover, ap.colors.colLayer3Active,
                         vs.hoverAnims.hover(rmAid),
                         vs.hoverAnims.press(rmAid));
    ui::drawSymbol(cr, "close", 14.0, ap.colors.colSubtext, rmR.x + 11.0,
                   rmR.y + 11.0, 0.0);
    pushHit(vs, SlHitKind::AiAttachRemove, rmR, -1, "", rmAid);
    iy += attachH;
  }

  Rect inpR{inputCard.x + 6.0, iy + 4.0, inputCard.w - 58.0, inputBoxH};
  ui::UiTextOptions iopts;
  iopts.family = ap.fontFamily.main;
  iopts.sizePx = ap.fontSize.small;
  iopts.weight = 450;
  iopts.wrap = !inputText.empty();
  iopts.maxLines = 6;
  ui::drawUiText(
      cr, inputText.empty() ? "Message the model... \"/\" for commands" : inputText,
      inputText.empty() ? ap.colors.colSubtext : ap.m3.m3onSurface,
      Rect{inpR.x + 6.0, inpR.y + 6.0, inpR.w - 10.0, inpR.h - 10.0}, iopts);
  pushHit(vs, SlHitKind::AiInput, inpR);

  // Send button 40x40
  bool canSend = !trimCopy(inputText).empty();
  Rect sendR{inputCard.x + inputCard.w - 45.0,
             iy + inputBoxH - 40.0 + 2.0, 40.0, 40.0};
  int sendAid = slAnimId(SlHitKind::AiSend);
  double sendHov = vs.hoverAnims.hover(sendAid);
  double sendPrs = vs.hoverAnims.press(sendAid);
  double inset = sendPrs * 1.5;
  Rect sendDraw{sendR.x + inset, sendR.y + inset, sendR.w - inset * 2.0,
                sendR.h - inset * 2.0};
  ui::drawRippleButton(cr, sendDraw, ap.rounding.small,
                       canSend ? ap.colors.colPrimary : ap.colors.colLayer3,
                       canSend ? ap.colors.colPrimaryHover
                               : ap.colors.colLayer3Hover,
                       canSend ? ap.colors.colPrimaryActive
                               : ap.colors.colLayer3Active,
                       sendHov, sendPrs);
  ui::drawSymbol(cr, "arrow_upward", 22.0 - sendPrs * 1.5,
                 canSend ? ap.m3.m3onPrimary : ap.colors.colSubtext,
                 sendR.x + 20.0, sendR.y + 20.0, 0.0);
  pushHit(vs, SlHitKind::AiSend, sendR, -1, "", sendAid);

  // Bottom badges & quick command buttons row
  double browY = inputCard.y + inputCard.h - cmdRowH - 5.0;
  double bx = inputCard.x + 10.0;
  auto drawBadge = [&](const char *icon, const std::string &lbl) {
    double tw = ui::measureUiText(cr, lbl, ap.fontFamily.main,
                                  ap.fontSize.smaller, 500)
                    .x;
    double bw = 16.0 + 4.0 + tw + 14.0;
    Rect br{bx, browY + 2.0, bw, 24.0};
    lui::drawRoundedRect(cr, br.x, br.y, br.w, br.h, 12.0,
                         ap.colors.colLayer1);
    ui::drawSymbol(cr, icon, 14.0, ap.colors.colSubtext, br.x + 12.0,
                   br.y + 12.0, 0.0);
    ui::UiTextOptions bopts;
    bopts.family = ap.fontFamily.main;
    bopts.sizePx = ap.fontSize.smaller;
    bopts.weight = 500;
    bopts.elideRight = false;
    ui::drawUiText(cr, lbl, ap.colors.colOnLayer1,
                   Rect{br.x + 22.0, br.y, tw + 2.0, br.h}, bopts);
    bx += bw + 5.0;
  };
  drawBadge("api", ai.currentModel().name);
  if (bx + 80.0 < inputCard.x + inputCard.w - 92.0)
    drawBadge("service_toolbox", capitalizeFirst(ai.currentTool()));

  // Right / and /clear buttons
  Rect clearR{inputCard.x + inputCard.w - 58.0, browY + 2.0, 52.0, 24.0};
  Rect slashR{clearR.x - 32.0, browY + 2.0, 28.0, 24.0};
  int slashAid = slAnimId(SlHitKind::AiCmdSlash);
  int clearAid = slAnimId(SlHitKind::AiCmdClear);
  Color slashCol =
      Color::mix(ap.colors.colLayer3Active,
                 Color::mix(ap.colors.colLayer3Hover, ap.colors.colLayer3,
                            vs.hoverAnims.hover(slashAid)),
                 vs.hoverAnims.press(slashAid));
  Color clearCol =
      Color::mix(ap.colors.colLayer3Active,
                 Color::mix(ap.colors.colLayer3Hover, ap.colors.colLayer3,
                            vs.hoverAnims.hover(clearAid)),
                 vs.hoverAnims.press(clearAid));
  ui::drawRoundedRectCorners(cr, slashR.x, slashR.y, slashR.w, slashR.h, 12.0,
                             4.0, 4.0, 12.0, slashCol);
  ui::drawRoundedRectCorners(cr, clearR.x, clearR.y, clearR.w, clearR.h, 4.0,
                             12.0, 12.0, 4.0, clearCol);
  ui::UiTextOptions copts;
  copts.family = ap.fontFamily.main;
  copts.sizePx = ap.fontSize.smaller;
  copts.weight = 500;
  copts.align = ui::Align::Center;
  copts.elideRight = false;
  ui::drawUiText(cr, "/", ap.colors.colOnLayer2, slashR, copts);
  ui::drawUiText(cr, "/clear", ap.colors.colOnLayer2, clearR, copts);
  pushHit(vs, SlHitKind::AiCmdSlash, slashR, -1, "", slashAid);
  pushHit(vs, SlHitKind::AiCmdClear, clearR, -1, "", clearAid);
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
    drawAiChat(cr, svc, content, vs);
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
