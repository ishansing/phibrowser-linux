// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_PAGE_THEME_H_
#define CLIENT_AGENT_PAGE_THEME_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/access_controller.h"

namespace phi_client {

class AgentDevTools;

// Layer 2 of the agent operating mask (Mac AgentPageTheme.swift,
// adb9b209): while an agent holds control of its task, the pages of the
// task's Browser have their own headings, links, buttons and selection
// recoloured from the agent Space's theme. The client styles its own pages
// through a DevTools session of its own; nothing goes through the agent
// (Mac :15-18).

// "Show operated pages exactly as rendered" (Mac
// PhiPreferences.swift:497, :617-623, default off), the Developer pane's
// switch for web developers: while it is on no agent's page is recoloured,
// the fog draws nothing (it still takes the user's input) and the pill
// starts minimised. It applies at once to the tasks that exist.
inline constexpr BoolSettingKey kAgentUnstyledOperatingPage{
    "PhiAgentUnstyledOperatingPage", false};

// The id of the injected <style> element (Mac :37).
inline constexpr char kAgentPageThemeStyleId[] = "phi-agent-page-theme";

// The shades one theme colour fans out into, and the rule values that differ
// between the light and the dark appearance (Mac Palette, :235-300).
struct AgentPagePalette {
  std::string primary;
  std::string deep;
  std::string secondary;
  std::string accent;
  std::string soft;
  std::string on_primary;
  std::string heading1;
  std::string heading2;
  std::string subheading;
  std::string link;
  std::string accent_line;
  std::string table_head_text;
  std::string scrollbar;
  std::string button_shadow;
  bool operator==(const AgentPagePalette&) const = default;
};

// Mac's derivation (:255-340) of the theme colour `theme_color` ("#RRGGBB";
// anything else is taken as black) for the light or the dark appearance.
AgentPagePalette AgentPagePaletteFor(std::string_view theme_color, bool dark);

// Mac's style sheet (:360-393) with `palette`'s values.
std::string AgentPageStyleSheet(const AgentPagePalette& palette);

// The sheet a page of an agent Space with the built-in theme `theme_id` gets
// (an unknown id: the default theme, Pure): the light palette of the theme's
// light colour, and the dark palette of its dark colour under
// `@media (prefers-color-scheme: dark)`. Linux-differs: Mac generates the
// sheet for the window's current appearance and re-issues it when that flips
// (:12-13, AgentSpaceManager.swift:416-425); the client cannot read the
// system's light or dark, while web pages' prefers-color-scheme follows Phi's
// appearance (phi_framework_api.h:1966-1975), so the page picks.
std::string AgentPageThemeSheet(const std::string& theme_id);

// The script that installs or updates the style element with `css`, both as
// a new-document script and on a loaded document (Mac :191-222).
std::string AgentPageInjectionScript(const std::string& css);

// What the client reads of one DevTools message (client/store/
// agent_page_theme_json.cc, which has the core's JSON reader).
struct AgentPageCdpMessage {
  std::optional<int> id;
  std::string method;
  // params.sessionId (Target.attachedToTarget, Target.detachedFromTarget).
  std::string param_session_id;
  // params.targetInfo.type (Target.attachedToTarget).
  std::string target_type;
  // result.identifier (Page.addScriptToEvaluateOnNewDocument).
  std::string identifier;
};
std::optional<AgentPageCdpMessage> ParseAgentPageCdpMessage(
    std::string_view json);

// The sessions that carry the sheet. One browser-level session per styled
// Browser, scoped to that Browser alone (SetDevToolsSessionScope), which
// auto-attaches to its pages, the ones there now and every later one (a new
// tab), as flat child sessions; each page gets Page.enable, the new-document
// script and an evaluation of it (Mac :164-175). The session stays open
// while the Browser is styled: Chromium drops a new-document script when its
// session detaches (Mac :25-28). Clearing removes the script and the
// element on every page, waits for the answers (at most kClearWaitMs, Mac's
// command timeout, AppDevToolsPageSession.swift:247-248) and closes the
// session (Mac :77-93). UI thread; the DevTools callbacks arrive there.
class AgentPageTheme final : public phi_framework::PhiDevToolsClient {
 public:
  static constexpr int kClearWaitMs = 15 * 1000;
  // Runs `task` on the UI thread after `delay_ms`.
  using PostDelayed = std::function<void(int delay_ms, std::function<void()>)>;

  AgentPageTheme(AgentDevTools* devtools, PostDelayed post);
  ~AgentPageTheme() override;
  AgentPageTheme(const AgentPageTheme&) = delete;
  AgentPageTheme& operator=(const AgentPageTheme&) = delete;

  // The Browsers to style now, each with its sheet; every other styled
  // Browser is cleared. A Browser whose sheet changed is restyled in place
  // (Mac :124-149).
  void Sync(const std::map<int64_t, std::string>& wanted);

  // PhiDevToolsClient.
  void OnDevToolsMessage(uint64_t session_id,
                         const char* json,
                         size_t length) override;
  void OnDevToolsSessionClosed(uint64_t session_id) override;

 private:
  struct Session {
    int64_t window = 0;
    std::string css;
    bool clearing = false;
    // The pages' child sessions -> their new-document script's identifier
    // ("" until Page.addScriptToEvaluateOnNewDocument answered).
    std::map<std::string, std::string> pages;
    // Page.addScriptToEvaluateOnNewDocument requests -> their page.
    std::map<int, std::string> adding;
    // Those of `adding` a restyle replaced: their script is removed when
    // they answer.
    std::set<int> stale;
    // The removals sent while clearing and not answered -> their page.
    std::map<int, std::string> removing;
  };

  void Open(int64_t window, const std::string& css);
  void Style(uint64_t session_id,
             Session& session,
             const std::string& page,
             bool enable);
  void Clear(uint64_t session_id);
  void ClearPage(uint64_t session_id,
                 Session& session,
                 const std::string& page,
                 const std::string& identifier);
  // Closes a clearing session once nothing it waits for is left.
  void FinishIfCleared(uint64_t session_id);
  void Close(uint64_t session_id);
  // Page.removeScriptToEvaluateOnNewDocument; its request id.
  int RemoveScript(uint64_t session_id,
                   const std::string& page,
                   const std::string& identifier);
  int Send(uint64_t session_id,
           const std::string& page,
           const char* method,
           const std::string& params_json);

  AgentDevTools* const devtools_;
  const PostDelayed post_;
  std::map<uint64_t, Session> sessions_;
  // The live (not clearing) session of each styled Browser.
  std::map<int64_t, uint64_t> live_;
  int next_id_ = 1;
  // What a posted clearing timeout checks first: the theme may be gone.
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_PAGE_THEME_H_
