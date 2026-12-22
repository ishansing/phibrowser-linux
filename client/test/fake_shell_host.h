// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_SHELL_HOST_H_
#define CLIENT_TEST_FAKE_SHELL_HOST_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_ids.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

// A PhiLinuxShellHost that follows the header's rules (ids never reused, a
// dead id makes calls do nothing) and records what the client did. Each hook
// runs inside the matching call, before it returns, so a test can call the
// client back synchronously.
class FakeShellHost : public phi_framework::PhiLinuxShellHost {
 public:
  struct Post {
    phi_framework::ShellId shell;
    std::string json;
  };

  // Version 13: a shell of a kind. The kind is recorded by id; an unknown
  // kind makes no shell (the framework's rule).
  phi_framework::ShellId CreateShellOfKind(int32_t kind,
                                           int32_t width,
                                           int32_t height) override {
    if (kind != phi_framework::kShellKindPhi &&
        kind != phi_framework::kShellKindOnboarding &&
        kind != phi_framework::kShellKindSettings &&
        kind != phi_framework::kShellKindAbout) {
      return 0;
    }
    const phi_framework::ShellId shell = CreateShell(width, height);
    if (shell != 0) {
      kinds[shell] = kind;
    }
    return shell;
  }
  void RequestQuit() override { ++quit_requests; }
  // Rule 42: answers from `visited_json` ("[]" when the Browser has none)
  // and records the Browsers asked about. The text lives until the next call.
  const char* RecentVisitedPagesJson(int64_t window) override {
    visited_reads.push_back(window);
    const auto found = visited_json.find(window);
    visited_answer = found == visited_json.end() ? "[]" : found->second;
    return visited_answer.c_str();
  }
  // Rule 45: records the last margin set for each shell.
  void SetOverlayMargin(phi_framework::ShellId shell,
                        int32_t left,
                        int32_t top,
                        int32_t right,
                        int32_t bottom) override {
    overlay_margins[shell] = {left, top, right, bottom};
  }
  std::map<phi_framework::ShellId, std::array<int32_t, 4>> overlay_margins;
  // Rule 52: records each call the contract accepts (the placement, the
  // regions copied, focus) and answers as ShowOverlay does; refuses, without
  // recording, a dead shell, no placement, too many regions or none given
  // for a count.
  struct RegionsCall {
    phi_framework::ShellId shell;
    phi_framework::PhiOverlayPlacement placement;
    std::vector<phi_framework::PhiShellRect> regions;
    bool focus;
  };
  bool ShowOverlayWithRegions(
      phi_framework::ShellId shell,
      const phi_framework::PhiOverlayPlacement* placement,
      const phi_framework::PhiShellRect* regions,
      size_t count,
      bool focus) override {
    if (CountIfDead(shell) || !placement ||
        count > phi_framework::kMaxOverlayRegions || (!regions && count)) {
      return false;
    }
    std::vector<phi_framework::PhiShellRect> copied;
    for (size_t i = 0; i < count; ++i) {
      copied.push_back(regions[i]);
    }
    regions_calls.push_back({shell, *placement, std::move(copied), focus});
    return overlay_ready && placement->rect.width > 0 &&
           placement->rect.height > 0;
  }
  std::vector<RegionsCall> regions_calls;
  // Rule 53: (shell, on) in order; nothing for a dead shell.
  void RequestShellAttention(phi_framework::ShellId shell, bool on) override {
    if (CountIfDead(shell)) {
      return;
    }
    attention.emplace_back(shell, on);
  }
  std::vector<std::pair<phi_framework::ShellId, bool>> attention;
  // Rule 46: records each folder dialog asked for; a test answers it by
  // calling the delegate's OnFolderChosen itself.
  bool ChooseFolder(phi_framework::ShellId shell,
                    const char* title,
                    const char* start_folder) override {
    folder_asks.push_back(
        {shell, title ? title : "", start_folder ? start_folder : ""});
    return choose_folder_result;
  }
  // Shell interface 24 (rules 54-56).
  // CreateShellAt (rule 54): recorded in `creates` as a placed creation.
  phi_framework::ShellId CreateShellAt(int32_t kind,
                                       int32_t x,
                                       int32_t y,
                                       int32_t width,
                                       int32_t height) override {
    placing = true;
    creates.push_back({true, x, y, width, height});
    const phi_framework::ShellId shell = CreateShellOfKind(kind, width, height);
    placing = false;
    return shell;
  }
  // Every shell creation in order: placed (CreateShellAt) or not.
  struct Creation {
    bool placed;
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
  };
  std::vector<Creation> creates;
  // Version 24 (rules 55, 56): recorded; `choose_files_result` is the
  // answer.
  bool ChooseFiles(phi_framework::ShellId shell,
                   const char* title,
                   const char* start_folder) override {
    files_asks.push_back(
        {shell, title ? title : "", start_folder ? start_folder : ""});
    return choose_files_result;
  }
  bool ShowItemInFolder(const char* path) override {
    shown_items.push_back(path ? path : "");
    return true;
  }
  // Rule 57 (version 25): every panel call that reached a live shell, in
  // order, as "show:<shell>:<panel>:focus" or ":nofocus",
  // "hide:<shell>:<panel>" and "focus:<shell>:<panel>". ShowPanel answers
  // `show_panel_result`; `on_show_panel` runs inside it, before it returns,
  // so a test can call the client back synchronously.
  bool ShowPanel(phi_framework::ShellId shell,
                 int64_t panel,
                 bool focus) override {
    if (CountIfDead(shell)) {
      return false;
    }
    panel_log.push_back("show:" + std::to_string(shell) + ":" +
                        std::to_string(panel) +
                        (focus ? ":focus" : ":nofocus"));
    if (on_show_panel) {
      on_show_panel(shell, panel);
    }
    return show_panel_result;
  }
  void HidePanel(phi_framework::ShellId shell, int64_t panel) override {
    if (CountIfDead(shell)) {
      return;
    }
    panel_log.push_back("hide:" + std::to_string(shell) + ":" +
                        std::to_string(panel));
  }
  void FocusPanel(phi_framework::ShellId shell, int64_t panel) override {
    if (CountIfDead(shell)) {
      return;
    }
    panel_log.push_back("focus:" + std::to_string(shell) + ":" +
                        std::to_string(panel));
  }
  std::vector<std::string> panel_log;
  bool show_panel_result = true;
  // Version 27 (rules 58, 59), recorded in `panel_log` with the panel calls
  // above, in order: "create-page:<shell>:<path>",
  // "destroy-page:<shell>:<panel>", "show-page:<shell>:<panel>:<window>:
  // <tab>:<place>:focus|nofocus", "hide-page:<shell>:<panel>",
  // "focus-page:<shell>:<panel>", "post-page:<shell>:<panel>:<json>" (only
  // a post the page took) and "show-at:<shell>:<panel>:<x>,<y>,<w>,<h>:
  // <radius>:focus|nofocus". By default they answer as the framework's first
  // implementation does: no page panel is made and nothing is shown.
  // Each call that reaches a live shell is also logged in `page_panel_log`
  // ("create:<shell>:<path>:<id>", "destroy:<shell>:<panel>",
  // "show:<shell>:<panel>:<window>:<tab>:<place>:focus|nofocus",
  // "hide:<shell>:<panel>", "focus:<shell>:<panel>"). With
  // `show_page_panel_by_rule` Show answers as rule 58 says instead: false
  // for a panel that is not the shell's, a window that is not its presented
  // instance, an unknown place or a tab in `page_panel_off_screen`.
  int32_t CreatePagePanel(phi_framework::ShellId shell,
                          const char* page_path) override {
    if (CountIfDead(shell)) {
      return 0;
    }
    panel_log.push_back("create-page:" + std::to_string(shell) + ":" +
                        (page_path ? page_path : ""));
    if (next_page_panel == 0 || !create_page_panel_ok || page_path == nullptr ||
        *page_path == '\0') {
      return 0;
    }
    const int32_t panel = next_page_panel++;
    page_panels[panel] = shell;
    page_panel_log.push_back("create:" + std::to_string(shell) + ":" +
                             page_path + ":" + std::to_string(panel));
    if (on_create_page_panel) {
      on_create_page_panel(shell, panel);
    }
    return panel;
  }
  void DestroyPagePanel(phi_framework::ShellId shell, int32_t panel) override {
    if (CountIfDead(shell)) {
      return;
    }
    panel_log.push_back("destroy-page:" + std::to_string(shell) + ":" +
                        std::to_string(panel));
    page_panel_log.push_back("destroy:" + std::to_string(shell) + ":" +
                             std::to_string(panel));
    if (!IsPagePanelOf(shell, panel)) {
      ++dead_page_panel_calls;
      return;
    }
    page_panels.erase(panel);
  }
  bool ShowPagePanel(phi_framework::ShellId shell,
                     int32_t panel,
                     int64_t window_id,
                     phi_framework::TabId tab_id,
                     int32_t place,
                     bool focus) override {
    if (CountIfDead(shell)) {
      return false;
    }
    const std::string shown =
        std::to_string(shell) + ":" + std::to_string(panel) + ":" +
        std::to_string(window_id) + ":" + std::to_string(tab_id.value) + ":" +
        std::to_string(place) + (focus ? ":focus" : ":nofocus");
    panel_log.push_back("show-page:" + shown);
    page_panel_log.push_back("show:" + shown);
    if (!IsPagePanelOf(shell, panel)) {
      ++dead_page_panel_calls;
      return show_page_panel_by_rule ? false : show_page_panel_result;
    }
    if (!show_page_panel_by_rule) {
      return show_page_panel_result;
    }
    return window_id == presented_instance(shell) &&
           (place == phi_framework::kPagePanelOverTab ||
            place == phi_framework::kPagePanelOverContent) &&
           page_panel_off_screen.count(tab_id.value) == 0;
  }
  void HidePagePanel(phi_framework::ShellId shell, int32_t panel) override {
    if (CountIfDead(shell)) {
      return;
    }
    panel_log.push_back("hide-page:" + std::to_string(shell) + ":" +
                        std::to_string(panel));
    page_panel_log.push_back("hide:" + std::to_string(shell) + ":" +
                             std::to_string(panel));
  }
  void FocusPagePanel(phi_framework::ShellId shell, int32_t panel) override {
    if (CountIfDead(shell)) {
      return;
    }
    panel_log.push_back("focus-page:" + std::to_string(shell) + ":" +
                        std::to_string(panel));
    page_panel_log.push_back("focus:" + std::to_string(shell) + ":" +
                             std::to_string(panel));
    if (!IsPagePanelOf(shell, panel)) {
      ++dead_page_panel_calls;
    }
  }
  bool PostToPagePanel(phi_framework::ShellId shell,
                       int32_t panel,
                       const char* json) override {
    if (CountIfDead(shell) || !page_panel_ready) {
      return false;
    }
    panel_log.push_back("post-page:" + std::to_string(shell) + ":" +
                        std::to_string(panel) + ":" + (json ? json : ""));
    return true;
  }
  bool IsPagePanelOf(phi_framework::ShellId shell, int32_t panel) const {
    const auto found = page_panels.find(panel);
    return found != page_panels.end() && found->second == shell;
  }
  // Live page panels and their shells.
  std::map<int32_t, phi_framework::ShellId> page_panels;
  bool create_page_panel_ok = true;
  bool show_page_panel_by_rule = false;
  std::set<int32_t> page_panel_off_screen;
  std::vector<std::string> page_panel_log;
  // Destroy, Show or Focus with a panel id that is not (or no longer) the
  // shell's.
  int dead_page_panel_calls = 0;
  std::function<void(phi_framework::ShellId, int32_t)> on_create_page_panel;
  bool ShowPanelAt(phi_framework::ShellId shell,
                   int64_t panel,
                   int32_t x,
                   int32_t y,
                   int32_t width,
                   int32_t height,
                   int32_t corner_radius,
                   bool focus) override {
    if (CountIfDead(shell)) {
      return false;
    }
    panel_log.push_back(
        "show-at:" + std::to_string(shell) + ":" + std::to_string(panel) + ":" +
        std::to_string(x) + "," + std::to_string(y) + "," +
        std::to_string(width) + "," + std::to_string(height) + ":" +
        std::to_string(corner_radius) + (focus ? ":focus" : ":nofocus"));
    return show_panel_at_result;
  }
  // Rule 60 (version 28): each query is recorded in `download_queries` (its
  // JSON, "null" for a null) and answered with the next request id (above
  // 0, never reused); with `refuse_download_queries` 0. Each action is
  // recorded in `download_actions` as "<profile>:<guid>:<action>" and
  // answered with `download_action_result`. Replies and events are the
  // test's to send.
  int64_t QueryProfileDownloads(const char* profile_ids_json) override {
    download_queries.push_back(profile_ids_json ? profile_ids_json : "null");
    return refuse_download_queries ? 0 : ++last_download_request;
  }
  bool ProfileDownloadAction(const char* profile_id,
                             const char* guid,
                             const char* action) override {
    download_actions.push_back(std::string(profile_id ? profile_id : "") + ":" +
                               (guid ? guid : "") + ":" +
                               (action ? action : ""));
    return download_action_result;
  }
  std::vector<std::string> download_queries;
  bool refuse_download_queries = false;
  int64_t last_download_request = 0;
  std::vector<std::string> download_actions;
  bool download_action_result = true;
  // Rule 61 (version 28): the dialog of a tab as a test set it in
  // `tab_dialogs` (by window id and tab id); kTabDialogNone for any other.
  int32_t TabDialogState(int64_t window_id,
                         phi_framework::TabId tab_id) override {
    const auto found = tab_dialogs.find({window_id, tab_id.value});
    return found == tab_dialogs.end() ? phi_framework::kTabDialogNone
                                      : found->second;
  }
  std::map<std::pair<int64_t, int32_t>, int32_t> tab_dialogs;
  // The next page panel id CreatePagePanel gives (0: none, the default).
  int32_t next_page_panel = 0;
  bool show_page_panel_result = false;
  bool show_panel_at_result = false;
  // Whether page panels' pages said they are ready (PostToPagePanel).
  bool page_panel_ready = false;
  std::function<void(phi_framework::ShellId, int64_t)> on_show_panel;
  struct FolderAsk {
    phi_framework::ShellId shell;
    std::string title;
    std::string start_folder;
  };
  std::vector<FolderAsk> folder_asks;
  bool choose_folder_result = true;
  std::vector<FolderAsk> files_asks;
  bool choose_files_result = true;
  std::vector<std::string> shown_items;
  // Rule 49 (version 20): each action and menu asked, as "shell:window:id:x,y"
  // (and ",widthxheight" for an action); the answers are settable, and a
  // menu's completion runs at once (synchronously) when
  // `close_menus_at_once` is set.
  bool TriggerExtensionActionInShell(phi_framework::ShellId shell,
                                     int64_t window_id,
                                     const char* extension_id,
                                     int32_t x,
                                     int32_t y,
                                     int32_t width,
                                     int32_t height) override {
    extension_triggers.push_back(
        std::to_string(shell) + ":" + std::to_string(window_id) + ":" +
        (extension_id ? extension_id : "") + ":" + std::to_string(x) + "," +
        std::to_string(y) + "," + std::to_string(width) + "x" +
        std::to_string(height));
    if (on_extension_trigger) {
      on_extension_trigger();
    }
    return extension_trigger_result;
  }
  bool ShowExtensionContextMenuInShell(phi_framework::ShellId shell,
                                       int64_t window_id,
                                       const char* extension_id,
                                       int32_t x,
                                       int32_t y,
                                       uint64_t request_id,
                                       void (*closed)(uint64_t)) override {
    extension_menus.push_back(std::to_string(shell) + ":" +
                              std::to_string(window_id) + ":" +
                              (extension_id ? extension_id : "") + ":" +
                              std::to_string(x) + "," + std::to_string(y));
    menu_requests.push_back({request_id, closed});
    if (close_menus_at_once && closed && request_id) {
      closed(request_id);
    }
    return extension_menu_result;
  }
  struct MenuRequest {
    uint64_t id;
    void (*closed)(uint64_t);
  };
  // Each menu's request id and completion, in order: a test completes one by
  // calling `closed(id)` itself, as the framework would from a later task.
  std::vector<MenuRequest> menu_requests;
  std::function<void()> on_extension_trigger;
  std::vector<std::string> extension_triggers;
  std::vector<std::string> extension_menus;
  bool extension_trigger_result = true;
  bool extension_menu_result = true;
  bool close_menus_at_once = false;
  std::map<int64_t, std::string> visited_json;
  std::vector<int64_t> visited_reads;
  std::string visited_answer;
  int quit_requests = 0;
  void GetCommandLineArguments(phi_framework::PhiStringSink* sink) override {
    for (const std::string& argument : command_line) {
      sink->Append(argument.data(), argument.size());
      sink->Append("\0", 1);
    }
  }
  std::map<phi_framework::ShellId, int32_t> kinds;
  std::vector<std::string> command_line;
  // True while CreateShellAt runs, so its CreateShell call is not recorded
  // a second time in `creates`.
  bool placing = false;

  phi_framework::ShellId CreateShell(int32_t width, int32_t height) override {
    ++create_calls;
    if (!placing) {
      creates.push_back({false, 0, 0, width, height});
    }
    last_width = width;
    last_height = height;
    if (on_create) {
      on_create();
    }
    if (!create_succeeds) {
      return 0;
    }
    return next_id++;
  }

  void ShowShell(phi_framework::ShellId shell, bool activate) override {
    if (CountIfDead(shell)) {
      return;
    }
    shows.push_back(shell);
    last_activate = activate;
    if (on_show) {
      on_show(shell);
    }
  }

  void CloseShell(phi_framework::ShellId shell) override {
    if (CountIfDead(shell)) {
      return;
    }
    dead.insert(shell);
    closes.push_back(shell);
  }

  // Header rule 17: the shell stays alive and visible; the test decides how
  // the request ends (Destroy for rule 18, nothing for a pending request).
  void RequestCloseShell(phi_framework::ShellId shell) override {
    if (CountIfDead(shell)) {
      return;
    }
    close_requests.push_back(shell);
    if (on_request_close) {
      on_request_close(shell);
    }
  }

  // Header rule 21: each call replaces the set whole.
  void SetReservedKeys(const phi_framework::PhiShellChord* chords,
                       size_t count) override {
    ++reserved_calls;
    reserved.clear();
    for (size_t i = 0; chords && i < count; ++i) {
      reserved.push_back(chords[i]);
    }
  }

  // Header rules 24, 25.
  void FocusShellPage(phi_framework::ShellId shell) override {
    if (CountIfDead(shell)) {
      return;
    }
    focus_log.push_back("shell-page");
  }
  void FocusPresentedInstance(phi_framework::ShellId shell) override {
    if (CountIfDead(shell)) {
      return;
    }
    focus_log.push_back("instance");
  }

  // Header rule 26: hides the presented instance, presents none.
  void UnpresentInstance(phi_framework::ShellId shell) override {
    if (CountIfDead(shell)) {
      return;
    }
    calls.push_back("unpresent");
    presented_now.erase(shell);
    ++unpresents;
    if (on_unpresent) {
      on_unpresent(shell);
    }
  }

  // Header rules 29-33: refused for a dead shell, for a page that is not
  // ready and for an empty rectangle.
  bool ShowOverlay(phi_framework::ShellId shell,
                   int32_t x,
                   int32_t y,
                   int32_t width,
                   int32_t height,
                   bool focus) override {
    if (CountIfDead(shell)) {
      return false;
    }
    overlay_log.push_back("show:" + std::to_string(shell) + ":" +
                          std::to_string(x) + "," + std::to_string(y) + "," +
                          std::to_string(width) + "x" + std::to_string(height) +
                          (focus ? ":focus" : ":nofocus"));
    return overlay_ready && width > 0 && height > 0;
  }
  void HideOverlay(phi_framework::ShellId shell) override {
    if (CountIfDead(shell)) {
      return;
    }
    overlay_log.push_back("hide:" + std::to_string(shell));
  }
  // Header rule 35: nothing for a dead shell or an instance of another
  // shell; the Browser's end is the test's to announce.
  void CloseInstanceWithoutUnload(phi_framework::ShellId shell,
                                  int64_t window_id) override {
    if (CountIfDead(shell)) {
      return;
    }
    auto it = attached.find(window_id);
    if (it == attached.end() || it->second != shell) {
      return;
    }
    forced_closes.push_back(window_id);
    if (on_forced_close) {
      on_forced_close(window_id);
    }
  }
  // Header rule 36: nothing for a dead shell.
  void ShellWindowAction(phi_framework::ShellId shell,
                         int32_t action) override {
    if (CountIfDead(shell)) {
      return;
    }
    window_actions.emplace_back(shell, action);
  }
  // Header rule 51: nothing for a dead shell.
  void SetShellIslandColors(phi_framework::ShellId shell,
                            uint32_t ground_argb,
                            uint32_t glyph_argb,
                            uint32_t hover_argb) override {
    if (CountIfDead(shell)) {
      return;
    }
    island_colors.push_back({shell, {ground_argb, glyph_argb, hover_argb}});
  }
  // The (shell, {ground, glyph, hover}) of SetShellIslandColors, in order.
  std::vector<std::pair<phi_framework::ShellId, std::array<uint32_t, 3>>>
      island_colors;
  // Header rule 62: nothing for a dead shell.
  void SetShellIslandEnabled(phi_framework::ShellId shell,
                             bool enabled) override {
    if (CountIfDead(shell)) {
      return;
    }
    island_enabled.emplace_back(shell, enabled);
  }
  // The (shell, enabled) of SetShellIslandEnabled, in order.
  std::vector<std::pair<phi_framework::ShellId, bool>> island_enabled;
  // Header rule 64: answers `metrics_reporting`; appends `metrics_client_id`
  // only while it is true, the id is not empty and the sink is not null.
  bool GetMetricsReporting(phi_framework::PhiStringSink* client_id) override {
    ++metrics_reads;
    if (metrics_reporting && client_id && !metrics_client_id.empty()) {
      client_id->Append(metrics_client_id.data(), metrics_client_id.size());
    }
    return metrics_reporting;
  }
  bool metrics_reporting = false;
  std::string metrics_client_id;
  // Header rule 65: what was asked, "<window> <url>"; ids from 1, 0 for an
  // empty address.
  int64_t QueryStoredFavicon(int64_t window_id, const char* page_url) override {
    if (!page_url || !*page_url) {
      return 0;
    }
    stored_favicons_asked.push_back(std::to_string(window_id) + " " + page_url);
    return static_cast<int64_t>(stored_favicons_asked.size());
  }
  std::vector<std::string> stored_favicons_asked;
  // Header rule 66: nothing for a dead shell.
  void SetShellContentCover(phi_framework::ShellId shell,
                            int32_t left,
                            int32_t duration_ms) override {
    if (CountIfDead(shell)) {
      return;
    }
    content_covers.push_back({shell, left, duration_ms});
  }
  // The {shell, left, duration_ms} of SetShellContentCover, in order.
  std::vector<std::array<int64_t, 3>> content_covers;
  int metrics_reads = 0;
  // Header rule 67: appends `chromium_accelerators` (empty: no row) and
  // counts the reads. Rule 68 records nothing.
  void GetChromiumAccelerators(phi_framework::PhiStringSink* json) override {
    ++accelerator_reads;
    if (json) {
      json->Append(chromium_accelerators.data(), chromium_accelerators.size());
    }
  }
  std::string chromium_accelerators;
  int accelerator_reads = 0;
  void MovePinnedExtension(int64_t, const char*, int32_t) override {}
  bool PostToOverlay(phi_framework::ShellId shell,
                     const char* json_utf8) override {
    if (CountIfDead(shell)) {
      return false;
    }
    overlay_log.push_back("post:" + std::to_string(shell) + ":" + json_utf8);
    return overlay_ready;
  }

  bool PostToShellPage(phi_framework::ShellId shell,
                       const char* json_utf8) override {
    if (CountIfDead(shell)) {
      return false;
    }
    ++post_attempts;
    focus_log.push_back("post");
    if (!page_ready) {
      return false;  // Header rule 9: dropped before the page is ready.
    }
    posts.push_back({shell, json_utf8});
    if (on_post) {
      on_post(shell);
    }
    return true;
  }

  void PostTask(phi_framework::ShellTask task,
                void* context,
                int32_t delay_ms) override {
    tasks.push_back({task, context, delay_ms});
  }

  // Version 30 (rule 63): ANY thread may call this. The call is recorded in
  // order under a lock and answers what SetAnyThreadPostResult set (true by
  // default); a task refused with false is not recorded, as it would never
  // run.
  bool PostTaskFromAnyThread(phi_framework::ShellTask task,
                             void* context) override {
    std::lock_guard<std::mutex> lock(any_thread_mutex_);
    ++any_thread_post_calls_;
    if (!any_thread_post_result_) {
      return false;
    }
    any_thread_tasks_.push_back({task, context, 0});
    return true;
  }

  // Header rules 11-14: an instance is attached to the shell that answered
  // OnBrowserNeedsShell (the test calls Attach for it, as the framework
  // would), and PresentInstance refuses a dead shell, a window that is gone
  // or one that belongs to another shell.
  bool PresentInstance(phi_framework::ShellId shell,
                       int64_t window_id) override {
    if (CountIfDead(shell)) {
      return false;
    }
    calls.push_back("present");
    if (gone_windows.count(window_id) != 0) {
      ++dead_window_calls;
      return false;
    }
    auto it = attached.find(window_id);
    if (it == attached.end() || it->second != shell) {
      ++bad_instance_calls;
      return false;
    }
    presents.push_back({shell, window_id});
    if (present_succeeds) {
      presented_now[shell] = window_id;
    }
    if (on_present) {
      on_present(shell, window_id);
    }
    return present_succeeds;
  }

  void SetShellContentRect(phi_framework::ShellId shell,
                           int32_t x,
                           int32_t y,
                           int32_t width,
                           int32_t height) override {
    if (CountIfDead(shell)) {
      return;
    }
    calls.push_back("rect");
    rects.push_back({shell, x, y, width, height});
    if (on_rect) {
      on_rect(shell);
    }
  }

  // The shell is destroyed after a close request (rule 18): its id is dead.
  void Destroy(phi_framework::ShellId shell) { dead.insert(shell); }

  // The framework attached `window_id` to `shell` (Browser creation).
  void Attach(int64_t window_id, phi_framework::ShellId shell) {
    attached[window_id] = shell;
  }
  // The Browser behind `window_id` is gone: its id is dead (never reused).
  void KillWindow(int64_t window_id) {
    attached.erase(window_id);
    gone_windows.insert(window_id);
  }

  // Runs (and forgets) the tasks posted so far, as the framework would from a
  // later UI-thread task.
  void RunTasks() {
    std::vector<Task> pending;
    pending.swap(tasks);
    for (const Task& task : pending) {
      task.fn(task.context);
    }
  }

  // What PostTaskFromAnyThread answers from now on (any thread).
  void SetAnyThreadPostResult(bool result) {
    std::lock_guard<std::mutex> lock(any_thread_mutex_);
    any_thread_post_result_ = result;
  }
  // Every PostTaskFromAnyThread call so far, refused ones included.
  int AnyThreadPostCalls() {
    std::lock_guard<std::mutex> lock(any_thread_mutex_);
    return any_thread_post_calls_;
  }
  // The accepted tasks not yet run.
  size_t AnyThreadTaskCount() {
    std::lock_guard<std::mutex> lock(any_thread_mutex_);
    return any_thread_tasks_.size();
  }
  // Runs (and forgets) the tasks accepted by PostTaskFromAnyThread so far, on
  // the calling thread, in the order they were posted, as the framework would
  // on the UI thread. The lock is not held while they run, so a task may post
  // again (it runs at the next call).
  void RunAnyThreadTasks() {
    std::vector<Task> pending;
    {
      std::lock_guard<std::mutex> lock(any_thread_mutex_);
      pending.swap(any_thread_tasks_);
    }
    for (const Task& task : pending) {
      task.fn(task.context);
    }
  }

  struct Present {
    phi_framework::ShellId shell;
    int64_t window;
  };
  struct Rect {
    phi_framework::ShellId shell;
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
  };
  struct Task {
    phi_framework::ShellTask fn;
    void* context;
    int32_t delay_ms;
  };

  bool create_succeeds = true;
  // Whether the overlay page said it is ready (header rule 29).
  bool overlay_ready = true;
  // Every overlay call that reached a live shell, in order.
  std::vector<std::string> overlay_log;
  // Whether the page called chrome.send('ready') as far as the host knows;
  // PostToShellPage returns false until it did (header rule 9). Defaults to
  // true so a test that does not care about readiness need not set it.
  bool page_ready = true;
  // The (shell, action) pairs of ShellWindowAction, in order.
  std::vector<std::pair<phi_framework::ShellId, int32_t>> window_actions;
  phi_framework::ShellId next_id = 1;
  std::function<void()> on_create;
  std::function<void(phi_framework::ShellId)> on_show;
  std::function<void(phi_framework::ShellId)> on_post;
  std::function<void(phi_framework::ShellId, int64_t)> on_present;
  std::function<void(phi_framework::ShellId)> on_rect;
  std::function<void(phi_framework::ShellId)> on_unpresent;
  int unpresents = 0;
  std::function<void(phi_framework::ShellId)> on_request_close;
  bool present_succeeds = true;

  int create_calls = 0;
  int32_t last_width = 0;
  int32_t last_height = 0;
  bool last_activate = false;
  std::vector<phi_framework::ShellId> shows;
  std::vector<phi_framework::ShellId> closes;
  // The instances CloseInstanceWithoutUnload closed, in order.
  std::vector<int64_t> forced_closes;
  std::function<void(int64_t)> on_forced_close;
  std::vector<phi_framework::ShellId> close_requests;
  std::vector<Post> posts;  // Delivered to the page.
  int post_attempts = 0;    // Including those refused for a page not ready.
  std::vector<Task> tasks;
  std::vector<phi_framework::PhiShellChord> reserved;
  // FocusShellPage ("shell-page"), FocusPresentedInstance ("instance") and
  // every PostToShellPage that reached a live shell ("post"), in call order.
  std::vector<std::string> focus_log;
  int reserved_calls = 0;
  std::vector<Present> presents;
  // What PresentInstance last showed in each shell and UnpresentInstance did
  // not take away.
  std::map<phi_framework::ShellId, int64_t> presented_now;
  int64_t presented_instance(phi_framework::ShellId shell) const {
    auto it = presented_now.find(shell);
    return it == presented_now.end() ? 0 : it->second;
  }
  std::vector<Rect> rects;
  // Every PresentInstance / SetShellContentRect that reached a live shell, in
  // order: "present" or "rect".
  std::vector<std::string> calls;
  std::map<int64_t, phi_framework::ShellId> attached;
  std::set<int64_t> gone_windows;
  // PresentInstance with a window that is gone (rule 6 of the shared ABI: an
  // id is dead after OnBrowserWindowClosing) and with one that is not an
  // instance of that shell; both must stay 0.
  int dead_window_calls = 0;
  int bad_instance_calls = 0;
  std::set<phi_framework::ShellId> dead;
  // Calls the client made with a dead id (rule 6): must stay 0.
  int dead_id_calls = 0;

 private:
  bool CountIfDead(phi_framework::ShellId shell) {
    if (dead.count(shell) == 0) {
      return false;
    }
    ++dead_id_calls;
    return true;
  }

  // PostTaskFromAnyThread's state: other threads reach it, so only under the
  // lock.
  std::mutex any_thread_mutex_;
  std::vector<Task> any_thread_tasks_;
  bool any_thread_post_result_ = true;
  int any_thread_post_calls_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_SHELL_HOST_H_
