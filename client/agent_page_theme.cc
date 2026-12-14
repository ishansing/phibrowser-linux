// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_page_theme.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/agent_channel.h"
#include "client/json_write.h"

namespace phi_client {

namespace {

struct Hsl {
  double h = 0;
  double s = 0;
  double l = 0;
};

int HexDigit(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

// "#RRGGBB" into `rgb`; false for anything else.
bool ParseHex(std::string_view text, int rgb[3]) {
  if (text.size() != 7 || text[0] != '#') {
    return false;
  }
  for (int i = 0; i < 3; ++i) {
    const int high = HexDigit(text[1 + 2 * i]);
    const int low = HexDigit(text[2 + 2 * i]);
    if (high < 0 || low < 0) {
      return false;
    }
    rgb[i] = high * 16 + low;
  }
  return true;
}

std::string Hex(int r, int g, int b) {
  char buffer[8];
  std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X", r, g, b);
  return buffer;
}

// Mac rgbToHSL (AgentPageTheme.swift:302-320); degrees and percents.
Hsl RgbToHsl(int r, int g, int b) {
  const double red = r / 255.0;
  const double green = g / 255.0;
  const double blue = b / 255.0;
  const double max_v = std::max({red, green, blue});
  const double min_v = std::min({red, green, blue});
  const double delta = max_v - min_v;
  const double l = (max_v + min_v) / 2;
  double h = 0;
  if (delta != 0) {
    if (max_v == red) {
      h = 60 * std::fmod((green - blue) / delta, 6);
    } else if (max_v == green) {
      h = 60 * ((blue - red) / delta + 2);
    } else {
      h = 60 * ((red - green) / delta + 4);
    }
  }
  const double s = delta == 0 ? 0 : delta / (1 - std::abs(2 * l - 1));
  return {std::fmod(h + 360, 360), s * 100, l * 100};
}

// Mac hslToHex (:322-340); Swift's rounded() is std::round.
std::string HslToHex(double h, double s, double l) {
  const double sat = s / 100;
  const double light = l / 100;
  const double c = (1 - std::abs(2 * light - 1)) * sat;
  const double x = c * (1 - std::abs(std::fmod(h / 60, 2) - 1));
  const double m = light - c / 2;
  double rgb[3];
  if (h < 60) {
    rgb[0] = c, rgb[1] = x, rgb[2] = 0;
  } else if (h < 120) {
    rgb[0] = x, rgb[1] = c, rgb[2] = 0;
  } else if (h < 180) {
    rgb[0] = 0, rgb[1] = c, rgb[2] = x;
  } else if (h < 240) {
    rgb[0] = 0, rgb[1] = x, rgb[2] = c;
  } else if (h < 300) {
    rgb[0] = x, rgb[1] = 0, rgb[2] = c;
  } else {
    rgb[0] = c, rgb[1] = 0, rgb[2] = x;
  }
  return Hex(static_cast<int>(std::round((rgb[0] + m) * 255)),
             static_cast<int>(std::round((rgb[1] + m) * 255)),
             static_cast<int>(std::round((rgb[2] + m) * 255)));
}

std::string Rgba(const int rgb[3], const char* alpha) {
  return "rgba(" + std::to_string(rgb[0]) + ", " + std::to_string(rgb[1]) +
         ", " + std::to_string(rgb[2]) + ", " + alpha + ")";
}

}  // namespace

AgentPagePalette AgentPagePaletteFor(std::string_view theme_color, bool dark) {
  int rgb[3] = {0, 0, 0};
  if (!ParseHex(theme_color, rgb)) {
    rgb[0] = rgb[1] = rgb[2] = 0;
  }
  AgentPagePalette p;
  // Mac Palette.init (:255-300).
  p.primary = Hex(rgb[0], rgb[1], rgb[2]);
  const Hsl hsl = RgbToHsl(rgb[0], rgb[1], rgb[2]);
  const double saturation = std::max(42.0, std::min(78.0, hsl.s));
  p.deep =
      HslToHex(hsl.h, saturation, std::max(20.0, std::min(35.0, hsl.l * 0.62)));
  p.secondary =
      HslToHex(std::fmod(hsl.h + 28, 360), std::max(36.0, saturation - 10), 48);
  p.accent = HslToHex(std::fmod(hsl.h + 330, 360),
                      std::min(86.0, saturation + 10), 61);
  p.on_primary = hsl.l > 66 ? "#17151A" : "#FFFFFF";
  if (!dark) {
    p.soft = HslToHex(hsl.h, std::max(24.0, saturation * 0.45), 94);
    p.heading1 = "var(--chroma-deep)";
    p.heading2 = "var(--chroma-primary)";
    p.subheading = "var(--chroma-secondary)";
    p.link = "var(--chroma-primary)";
    p.accent_line = "var(--chroma-accent)";
    p.table_head_text = "var(--chroma-deep)";
    p.scrollbar = "var(--chroma-primary) var(--chroma-soft)";
    p.button_shadow = "0 7px 20px " + Rgba(rgb, ".18");
  } else {
    p.soft = Rgba(rgb, ".14");
    p.heading1 = "color-mix(in srgb, var(--chroma-primary) 48%, white)";
    p.heading2 = "color-mix(in srgb, var(--chroma-primary) 46%, white)";
    p.subheading = "color-mix(in srgb, var(--chroma-secondary) 70%, white)";
    p.link = "color-mix(in srgb, var(--chroma-primary) 70%, white)";
    p.accent_line = "color-mix(in srgb, var(--chroma-accent) 70%, white)";
    p.table_head_text = "color-mix(in srgb, var(--chroma-primary) 64%, white)";
    p.scrollbar = Rgba(rgb, ".45") + " transparent";
    p.button_shadow = "0 8px 24px " + Rgba(rgb, ".24");
  }
  return p;
}

std::string AgentPageStyleSheet(const AgentPagePalette& p) {
  // Mac styleSheet(for:) (AgentPageTheme.swift:360-393): `:where()` keeps
  // the page's own structure winning; only the colours are forced.
  return ":root{--chroma-primary:" + p.primary + ";--chroma-deep:" + p.deep +
         ";--chroma-secondary:" + p.secondary + ";--chroma-accent:" + p.accent +
         ";--chroma-soft:" + p.soft + ";--chroma-on:" + p.on_primary +
         ";accent-color:var(--chroma-primary)!important}\n"
         "html{scrollbar-color:" +
         p.scrollbar +
         "}\n"
         ":where(h1){color:" +
         p.heading1 + "!important;text-decoration-color:" + p.accent_line +
         "!important}\n"
         ":where(h2){color:" +
         p.heading2 + "!important;text-decoration-color:" + p.subheading +
         "!important}\n"
         ":where(h3,h4,h5,h6){color:" +
         p.subheading +
         "!important}\n"
         ":where(a:not([class*=\"button\" i]):not([class*=\"btn\" i])){"
         "color:" +
         p.link + "!important;text-decoration-color:" + p.accent_line +
         "!important;text-decoration-thickness:.09em}\n"
         ":where(button[type=\"submit\"],input[type=\"submit\"],"
         "input[type=\"button\"]){"
         "background-color:var(--chroma-primary)!important;"
         "border-color:var(--chroma-deep)!important;"
         "color:var(--chroma-on)!important;box-shadow:" +
         p.button_shadow +
         "!important}\n"
         ":where(button:not([type=\"submit\"]),[role=\"button\"],"
         "a[class*=\"button\" i],a[class*=\"btn\" i]){"
         "border-color:var(--chroma-primary)!important}\n"
         ":where(blockquote){border-color:var(--chroma-primary)!important;"
         "background:var(--chroma-soft)!important}\n"
         ":where(mark){background:var(--chroma-accent)!important;"
         "color:#17151a!important}\n"
         ":where(hr){border-color:var(--chroma-secondary)!important;"
         "opacity:.35}\n"
         ":where(input,textarea,select):focus{"
         "outline-color:var(--chroma-primary)!important;"
         "border-color:var(--chroma-primary)!important}\n"
         ":where(th){background-color:var(--chroma-soft)!important;color:" +
         p.table_head_text +
         "!important}\n"
         "::selection{background:var(--chroma-primary);"
         "color:var(--chroma-on)}";
}

std::string AgentPageThemeSheet(const std::string& theme_id) {
  // The built-in themes' theme colour, light and dark (Mac ThemedColors.
  // swift:199-302; the page's ui/src/app/themes.ts), Pure first: Mac's
  // Theme.default (Theme.swift:787).
  static constexpr struct {
    const char* id;
    const char* light;
    const char* dark;
  } kThemes[] = {
      {"pure", "#3AA4D5", "#1E7099"},  {"mint", "#73BD4B", "#48802A"},
      {"mist", "#57AED9", "#1E7099"},  {"aqua", "#4BB9BD", "#2A7D80"},
      {"iris", "#6357D9", "#3D339C"},  {"petal", "#B857D9", "#82339C"},
      {"coral", "#D95757", "#9C3E3E"}, {"amber", "#D9B857", "#9C8133"},
  };
  const auto* theme = &kThemes[0];
  for (const auto& candidate : kThemes) {
    if (theme_id == candidate.id) {
      theme = &candidate;
    }
  }
  return AgentPageStyleSheet(AgentPagePaletteFor(theme->light, false)) +
         "\n@media (prefers-color-scheme: dark){\n" +
         AgentPageStyleSheet(AgentPagePaletteFor(theme->dark, true)) + "\n}";
}

std::string AgentPageInjectionScript(const std::string& css) {
  // Mac injectionScript(css:) (:191-212); the sheet as a JSON string, which
  // is a JS string literal (:215-222).
  const std::string literal = JsonQuoted(css);
  return std::string("(() => {\n  const id = '") + kAgentPageThemeStyleId +
         "';\n"
         "  const css = " +
         literal +
         ";\n"
         "  const apply = () => {\n"
         "    const root = document.documentElement;\n"
         "    if (!root) return;\n"
         "    let el = document.getElementById(id);\n"
         "    if (!el) {\n"
         "      el = document.createElement('style');\n"
         "      el.id = id;\n"
         "      root.appendChild(el);\n"
         "    }\n"
         "    if (el.textContent !== css) el.textContent = css;\n"
         "  };\n"
         "  apply();\n"
         "  if (document.readyState === 'loading') {\n"
         "    document.addEventListener('DOMContentLoaded', apply, { once: "
         "true });\n"
         "  }\n"
         "})();";
}

AgentPageTheme::AgentPageTheme(AgentDevTools* devtools, PostDelayed post)
    : devtools_(devtools), post_(std::move(post)) {}

AgentPageTheme::~AgentPageTheme() {
  for (const auto& [id, session] : sessions_) {
    devtools_->CloseSession(id);
  }
}

void AgentPageTheme::Sync(const std::map<int64_t, std::string>& wanted) {
  std::vector<uint64_t> unwanted;
  for (const auto& [window, id] : live_) {
    if (!wanted.contains(window)) {
      unwanted.push_back(id);
    }
  }
  for (const uint64_t id : unwanted) {
    Clear(id);
  }
  for (const auto& [window, css] : wanted) {
    const auto live = live_.find(window);
    if (live == live_.end()) {
      Open(window, css);
      continue;
    }
    Session& session = sessions_[live->second];
    if (session.css == css) {
      continue;  // Mac :122.
    }
    // Mac :124-149: restyle through the held session.
    session.css = css;
    for (auto& [page, identifier] : session.pages) {
      if (!identifier.empty()) {
        RemoveScript(live->second, page, identifier);
        identifier.clear();
      }
      // An older script not answered yet goes when its answer comes.
      for (const auto& [request, of] : session.adding) {
        if (of == page) {
          session.stale.insert(request);
        }
      }
      Style(live->second, session, page, /*enable=*/false);
    }
  }
}

void AgentPageTheme::Open(int64_t window, const std::string& css) {
  const uint64_t id = devtools_->OpenSession("", this);
  if (id == 0) {
    return;  // The framework is shutting down.
  }
  Session& session = sessions_[id];
  session.window = window;
  session.css = css;
  live_[window] = id;
  // Only this Browser's targets (phi_framework_api.h:1688-1706): a page of
  // the user's Spaces can never be reached.
  devtools_->SetSessionScope(id, &window, 1);
  // Its pages now and every later one (a new tab), as flat child sessions.
  // Not held at their start: a page is never left waiting on the client.
  base::ListValue filter;
  filter.Append(base::DictValue().Set("type", "page"));
  Send(id, "", "Target.setAutoAttach",
       WriteJson(base::DictValue()
                     .Set("autoAttach", true)
                     .Set("waitForDebuggerOnStart", false)
                     .Set("flatten", true)
                     .Set("filter", std::move(filter))));
}

void AgentPageTheme::Style(uint64_t id,
                           Session& session,
                           const std::string& page,
                           bool enable) {
  // Mac :164-175.
  const std::string script = AgentPageInjectionScript(session.css);
  if (enable) {
    Send(id, page, "Page.enable", "{}");
  }
  session.adding[Send(id, page, "Page.addScriptToEvaluateOnNewDocument",
                      WriteJson(base::DictValue().Set("source", script)))] =
      page;
  Send(id, page, "Runtime.evaluate",
       WriteJson(base::DictValue()
                     .Set("expression", script)
                     .Set("returnByValue", true)));
}

void AgentPageTheme::Clear(uint64_t id) {
  Session& session = sessions_[id];
  live_.erase(session.window);
  session.clearing = true;
  // Mac clear (:77-93): per page, the script and the element.
  for (const auto& [page, identifier] : session.pages) {
    ClearPage(id, session, page, identifier);
  }
  if (session.removing.empty()) {
    Close(id);
    return;
  }
  // Mac's commands give up after 15 s (AppDevToolsPageSession.swift:
  // 247-248).
  post_(kClearWaitMs, [this, alive = std::weak_ptr<int>(alive_), id] {
    if (alive.lock() && sessions_.contains(id)) {
      Close(id);
    }
  });
}

void AgentPageTheme::ClearPage(uint64_t id,
                               Session& session,
                               const std::string& page,
                               const std::string& identifier) {
  if (!identifier.empty()) {
    session.removing[RemoveScript(id, page, identifier)] = page;
  }
  session.removing[Send(
      id, page, "Runtime.evaluate",
      WriteJson(
          base::DictValue()
              .Set("expression", std::string("document.getElementById('") +
                                     kAgentPageThemeStyleId + "')?.remove()")
              .Set("returnByValue", true)))] = page;
}

void AgentPageTheme::FinishIfCleared(uint64_t id) {
  const auto it = sessions_.find(id);
  if (it != sessions_.end() && it->second.clearing &&
      it->second.removing.empty()) {
    Close(id);
  }
}

void AgentPageTheme::Close(uint64_t id) {
  const auto it = sessions_.find(id);
  if (it == sessions_.end()) {
    return;
  }
  const auto live = live_.find(it->second.window);
  if (live != live_.end() && live->second == id) {
    live_.erase(live);
  }
  sessions_.erase(it);
  devtools_->CloseSession(id);
}

int AgentPageTheme::RemoveScript(uint64_t id,
                                 const std::string& page,
                                 const std::string& identifier) {
  return Send(id, page, "Page.removeScriptToEvaluateOnNewDocument",
              WriteJson(base::DictValue().Set("identifier", identifier)));
}

int AgentPageTheme::Send(uint64_t id,
                         const std::string& page,
                         const char* method,
                         const std::string& params_json) {
  const int request = next_id_++;
  base::DictValue message;
  message.Set("id", request);
  if (!page.empty()) {
    message.Set("sessionId", page);
  }
  message.Set("method", method);
  // The params are text another function wrote: an object.
  std::optional<base::DictValue> params =
      base::JSONReader::ReadDict(params_json, base::JSON_PARSE_RFC);
  message.Set("params", params ? std::move(*params) : base::DictValue());
  const std::string json = WriteJson(message);
  devtools_->SendMessage(id, json.data(), json.size());
  return request;
}

void AgentPageTheme::OnDevToolsMessage(uint64_t session_id,
                                       const char* json,
                                       size_t length) {
  const auto it = sessions_.find(session_id);
  if (it == sessions_.end()) {
    return;
  }
  const std::optional<AgentPageCdpMessage> message =
      ParseAgentPageCdpMessage(std::string_view(json, length));
  if (!message) {
    return;
  }
  Session& session = it->second;
  if (message->method == "Target.attachedToTarget") {
    // Mac :120: pages only (the filter asks for no other kind).
    if (!session.clearing && message->target_type == "page" &&
        !message->param_session_id.empty()) {
      session.pages[message->param_session_id];
      Style(session_id, session, message->param_session_id, /*enable=*/true);
    }
    return;
  }
  if (message->method == "Target.detachedFromTarget") {
    const std::string& page = message->param_session_id;
    session.pages.erase(page);
    std::erase_if(session.adding, [&session, &page](const auto& entry) {
      if (entry.second != page) {
        return false;
      }
      session.stale.erase(entry.first);
      return true;
    });
    std::erase_if(session.removing,
                  [&page](const auto& entry) { return entry.second == page; });
    FinishIfCleared(session_id);
    return;
  }
  if (!message->id) {
    return;
  }
  if (const auto adding = session.adding.find(*message->id);
      adding != session.adding.end()) {
    const std::string page = adding->second;
    session.adding.erase(adding);
    const bool stale = session.stale.erase(*message->id) != 0;
    const auto known = session.pages.find(page);
    if (known == session.pages.end() || message->identifier.empty()) {
      return;
    }
    if (!stale && !session.clearing) {
      known->second = message->identifier;
      return;
    }
    // Answered after a restyle replaced it, or after the clearing began:
    // its script goes.
    const int request = RemoveScript(session_id, page, message->identifier);
    if (session.clearing) {
      session.removing[request] = page;
    }
    return;
  }
  if (session.removing.erase(*message->id) != 0) {
    FinishIfCleared(session_id);
  }
}

void AgentPageTheme::OnDevToolsSessionClosed(uint64_t session_id) {
  // Terminal (phi_framework_api.h:1999-2003): released here; a Browser
  // still wanted is styled again by the next Sync.
  Close(session_id);
}

}  // namespace phi_client
