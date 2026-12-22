// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/shell_json.h"

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/bookmark_tabs.h"
#include "client/extension_list.h"
#include "client/footer_buttons.h"
#include "client/json_write.h"
#include "client/layout_mode.h"
#include "client/overlay_content.h"
#include "client/peek.h"
#include "client/pinned_tabs.h"
#include "client/profile_list.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/space_model.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/tab_state.h"

namespace phi_client {

namespace {

constexpr int kMaxDepth = 32;

// What the top-level object says that the client reads.
struct TopLevel {
  std::string type;
  bool has_type = false;
  // The "v" member is valid when its last occurrence was a plain
  // non-negative integer within range; version_ is its value.
  int32_t version = 0;
  bool version_valid = false;
  // The rectangle members, in the order of kRectKeys. A member is valid when
  // its last occurrence was a plain non-negative integer within range.
  static constexpr int kRectCount = 4;
  int32_t rect[kRectCount] = {0, 0, 0, 0};
  bool rect_valid[kRectCount] = {false, false, false, false};
  // "view_width", "view_height" (the downloads popup's client area): as the
  // rectangle members.
  static constexpr int kViewCount = 2;
  int32_t view[kViewCount] = {0, 0};
  bool view_valid[kViewCount] = {false, false};
  // "menu_x", "menu_y" (an extension's menu point): as the rectangle members.
  static constexpr int kMenuCount = 2;
  int32_t menu[kMenuCount] = {0, 0};
  bool menu_valid[kMenuCount] = {false, false};
  // The action members. "id" is valid when its last occurrence was an integer
  // written as plain digits within [0, INT32_MAX]; "muted" when it was true or
  // false; "text" when it was a string.
  int32_t id = 0;
  bool id_valid = false;
  bool muted = false;
  bool muted_valid = false;
  // "share_metrics" (the onboarding page's usage-metrics tick).
  bool share_metrics = false;
  bool share_metrics_valid = false;
  // "consent" (the onboarding page's legal box).
  bool consent = false;
  bool consent_valid = false;
  std::string text;
  bool text_valid = false;
  // "line" (a suggestion row): valid when its last occurrence was a plain
  // non-negative integer within range.
  int32_t line = 0;
  bool line_valid = false;
  // "left", "duration_ms" (the cover of the web content): as "line".
  int32_t cover_left = 0;
  bool cover_left_valid = false;
  int32_t cover_duration = 0;
  bool cover_duration_valid = false;
  // "index" (the Space card's place in the strip): as "line".
  int32_t index = 0;
  bool index_valid = false;
  // "download" (a download's id): as "id".
  int32_t download = 0;
  bool download_valid = false;
  // "tab" (a group overview card's tab id): as "id".
  int32_t tab = 0;
  bool tab_valid = false;
  // "before" (the tab a dragged tab is to stand before, 0 for the end): as
  // "id".
  int32_t before = 0;
  bool before_valid = false;
  // Every other member whose last occurrence was true or false (the overlay
  // page's "prevent_inline", "switch_tab" and "checked", the page's "left"
  // and "footer").
  std::map<std::string, bool> bools;
  // "command_id" (a shortcut's command): as "id". "key": valid when it was
  // null (no key) or an object of a non-negative integer "vk" and the
  // booleans "ctrl", "shift" and "alt".
  int32_t command_id = 0;
  bool command_id_valid = false;
  std::optional<phi_framework::PhiShellChord> key;
  bool key_valid = false;
  // "space_id": valid when its last occurrence was a string.
  std::string space_id;
  bool space_id_valid = false;
  // "name", "icon", "theme", "color", "profile" (space_create): each valid
  // when its last occurrence was a string.
  static constexpr int kCreateCount = 5;
  std::string create[kCreateCount];
  bool create_valid[kCreateCount] = {false, false, false, false, false};
  // Every other top-level member whose last occurrence was a string (the
  // overlay page's "item", "button" and "reason").
  std::map<std::string, std::string> strings;
  // "panes" (the editor's Save): valid when its last occurrence was an
  // array of objects that each have the strings "name" and "url".
  std::vector<EditorPaneText> panes;
  bool panes_valid = false;
};

constexpr std::string_view kCreateKeys[TopLevel::kCreateCount] = {
    "name", "icon", "theme", "color", "profile"};
constexpr std::string_view kRectKeys[TopLevel::kRectCount] = {"x", "y", "width",
                                                              "height"};
constexpr std::string_view kViewKeys[TopLevel::kViewCount] = {"view_width",
                                                              "view_height"};
constexpr std::string_view kMenuKeys[TopLevel::kMenuCount] = {"menu_x",
                                                              "menu_y"};

// `value` is valid when it is an integer in [0, max].
bool ReadInteger(const base::Value& value, int32_t max, int32_t* out) {
  if (!value.is_int() || value.GetInt() < 0 || value.GetInt() > max) {
    return false;
  }
  *out = value.GetInt();
  return true;
}

// A string member: valid when it is a string.
bool ReadString(const base::Value& value, std::string* out) {
  const std::string* text = value.GetIfString();
  if (!text) {
    return false;
  }
  *out = *text;
  return true;
}

// A true-or-false member: valid when it is a boolean.
bool ReadBool(const base::Value& value, bool* out) {
  if (!value.is_bool()) {
    return false;
  }
  *out = value.GetBool();
  return true;
}

// "panes": valid when it is an array of objects that each have the strings
// "name" and "url"; `*panes` then holds them in order.
bool ReadPanes(const base::Value& value, std::vector<EditorPaneText>* panes) {
  panes->clear();
  if (!value.is_list()) {
    return false;
  }
  for (const base::Value& item : value.GetList()) {
    const base::DictValue* pane = item.GetIfDict();
    const std::string* name = pane ? pane->FindString("name") : nullptr;
    const std::string* url = pane ? pane->FindString("url") : nullptr;
    if (!name || !url) {
      panes->clear();
      return false;
    }
    panes->push_back({*name, *url});
  }
  return true;
}

// "key": valid when it is null or a whole key; `*key` then holds it.
bool ReadShortcutKey(const base::Value& value,
                     std::optional<phi_framework::PhiShellChord>* key) {
  key->reset();
  const base::DictValue* dict = value.GetIfDict();
  if (!dict) {
    return value.is_none();
  }
  const std::optional<int> vk = dict->FindInt("vk");
  const std::optional<bool> ctrl = dict->FindBool("ctrl");
  const std::optional<bool> shift = dict->FindBool("shift");
  const std::optional<bool> alt = dict->FindBool("alt");
  if (!vk || *vk < 0 || !ctrl || !shift || !alt) {
    return false;
  }
  *key = {*vk, (*ctrl ? phi_framework::kShellKeyCtrl : 0u) |
                   (*shift ? phi_framework::kShellKeyShift : 0u) |
                   (*alt ? phi_framework::kShellKeyAlt : 0u)};
  return true;
}

// Records in `*top` what the top-level member `key` says. A member the client
// reads whose value has another type is left invalid.
void ReadTopLevelMember(const std::string& key,
                        const base::Value& value,
                        TopLevel* top) {
  if (key == "type") {
    top->has_type = ReadString(value, &top->type);
    return;
  }
  if (key == "text") {
    top->text_valid = ReadString(value, &top->text);
    return;
  }
  if (key == "space_id") {
    top->space_id_valid = ReadString(value, &top->space_id);
    return;
  }
  if (key == "panes" && value.is_list()) {
    top->panes_valid = ReadPanes(value, &top->panes);
    return;
  }
  for (int i = 0; i < TopLevel::kCreateCount; ++i) {
    if (key == kCreateKeys[i]) {
      top->create_valid[i] = ReadString(value, &top->create[i]);
      return;
    }
  }
  if (key == "id") {
    top->id_valid = ReadInteger(value, INT32_MAX, &top->id);
    return;
  }
  if (key == "command_id") {
    top->command_id_valid = ReadInteger(value, INT32_MAX, &top->command_id);
    return;
  }
  if (key == "key") {
    top->key_valid = ReadShortcutKey(value, &top->key);
    return;
  }
  if (key == "download") {
    top->download_valid = ReadInteger(value, INT32_MAX, &top->download);
    return;
  }
  if (key == "tab") {
    top->tab_valid = ReadInteger(value, INT32_MAX, &top->tab);
    return;
  }
  if (key == "before") {
    top->before_valid = ReadInteger(value, INT32_MAX, &top->before);
    return;
  }
  if (key == "muted") {
    top->muted_valid = ReadBool(value, &top->muted);
    return;
  }
  if (key == "share_metrics") {
    top->share_metrics_valid = ReadBool(value, &top->share_metrics);
    return;
  }
  if (key == "consent") {
    top->consent_valid = ReadBool(value, &top->consent);
    return;
  }
  if (key == "left") {
    // Two messages' member: a press's button (true or false, read below) and
    // the cover's width.
    top->cover_left_valid =
        ReadInteger(value, kMaxContentRectValue, &top->cover_left);
  }
  if (key == "duration_ms") {
    top->cover_duration_valid =
        ReadInteger(value, kMaxContentRectValue, &top->cover_duration);
    return;
  }
  if (key == "index") {
    top->index_valid = ReadInteger(value, kMaxContentRectValue, &top->index);
    return;
  }
  if (key == "line") {
    top->line_valid = ReadInteger(value, kMaxContentRectValue, &top->line);
    return;
  }
  if (key == "v") {
    top->version_valid =
        ReadInteger(value, kMaxContentRectValue, &top->version);
    return;
  }
  const struct {
    const std::string_view* keys;
    int count;
    int32_t* values;
    bool* valid;
  } groups[] = {
      {kRectKeys, TopLevel::kRectCount, top->rect, top->rect_valid},
      {kViewKeys, TopLevel::kViewCount, top->view, top->view_valid},
      {kMenuKeys, TopLevel::kMenuCount, top->menu, top->menu_valid},
  };
  for (const auto& group : groups) {
    for (int i = 0; i < group.count; ++i) {
      if (key == group.keys[i]) {
        group.valid[i] =
            ReadInteger(value, kMaxContentRectValue, &group.values[i]);
        return;
      }
    }
  }
  if (key == "prevent_inline" || key == "switch_tab" || key == "site" ||
      key == "left" || key == "pinned" || key == "checked" || key == "ctrl" ||
      key == "shift" || key == "alt" || key == "meta" || key == "collapsed" ||
      key == "footer" || key == "dark" || key == "right" ||
      key == "register_new" || key == "add_as_new") {
    if (value.is_bool()) {
      top->bools[key] = value.GetBool();
    }
    return;
  }
  // Every other member, "panes" that is not an array among them.
  if (value.is_string()) {
    top->strings[key] = value.GetString();
  }
}

// Reads `json` as one JSON object (RFC 8259, nesting at most kMaxDepth deep,
// a broken UTF-8 sequence or lone surrogate read as U+FFFD) and records in
// `*top` what its top-level members say. A repeated member counts with its
// last value. False when `json` is not such an object.
bool ReadTopLevel(std::string_view json, TopLevel* top) {
  // The core's reader refuses a container at depth max_depth, counting the
  // outer object as 1: kMaxDepth levels need one more.
  const std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      json, base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS,
      static_cast<size_t>(kMaxDepth) + 1);
  if (!dict) {
    return false;
  }
  for (const auto [key, value] : *dict) {
    ReadTopLevelMember(key, value, top);
  }
  return true;
}

}  // namespace

int32_t ClampSidebarWidth(int32_t width, int32_t min_width) {
  return std::min(std::max(width, std::max(min_width, kMinSidebarWidth)),
                  kMaxSidebarWidth);
}

int32_t SidebarMinWidth(int32_t window_buttons, LayoutMode mode) {
  const int32_t buttons = mode == LayoutMode::kBalanced
                              ? kHeadRowButtonsBalanced
                              : kHeadRowButtonsPerformance;
  const int32_t row = 2 * kSidebarPadding +
                      window_buttons * kWindowButtonWidth +
                      (window_buttons > 0 ? kWindowButtonsMargin : 0) +
                      buttons * kHeadRowButtonWidth + buttons * kHeadRowGap +
                      kHeadRowDragStretch + kHeadRowEndPadding;
  return std::max(row, kMinSidebarWidth);
}

int32_t WindowButtonsInHeadRow(const ShellState& state) {
  if (!state.has_frame || state.frame.system || state.frame.fullscreen) {
    return 0;
  }
  return static_cast<int32_t>(state.frame.leading.size());
}

int32_t SidebarMinWidth(const ShellState& state) {
  return SidebarMinWidth(WindowButtonsInHeadRow(state), state.layout_mode);
}

int32_t SidebarWidthShown(const ShellState& state) {
  return ClampSidebarWidth(state.sidebar_width, SidebarMinWidth(state));
}

int32_t InitialSidebarWidth(int32_t stored) {
  return stored < kMinSidebarWidth ? kDefaultSidebarWidth
                                   : ClampSidebarWidth(stored);
}

namespace {

// Parses `json` and checks the envelope: a version-1 object of `type`.
bool ParseEnvelope(std::string_view json,
                   std::string_view type,
                   TopLevel* top) {
  return ReadTopLevel(json, top) && top->version_valid &&
         top->version == kProtocolVersion && top->has_type && top->type == type;
}

}  // namespace

bool ParseContentRect(std::string_view json, ContentRect* rect) {
  TopLevel top;
  if (!rect || !ParseEnvelope(json, "content_rect", &top)) {
    return false;
  }
  for (bool valid : top.rect_valid) {
    if (!valid) {
      return false;
    }
  }
  rect->x = top.rect[0];
  rect->y = top.rect[1];
  rect->width = top.rect[2];
  rect->height = top.rect[3];
  return true;
}

bool ParseContentCover(std::string_view json, ContentCover* cover) {
  TopLevel top;
  if (!cover || !ParseEnvelope(json, "content_cover", &top) ||
      !top.cover_left_valid || !top.cover_duration_valid) {
    return false;
  }
  cover->left = top.cover_left;
  cover->duration_ms = top.cover_duration;
  return true;
}

bool ParseSetSidebarWidth(std::string_view json, int32_t* width) {
  TopLevel top;
  // The width is the "width" member, index 2 of the rectangle members.
  if (!width || !ParseEnvelope(json, "set_sidebar_width", &top) ||
      !top.rect_valid[2]) {
    return false;
  }
  *width = top.rect[2];
  return true;
}

namespace {

// "#RRGGBBAA" (CSS order) as 0xAARRGGBB.
std::optional<uint32_t> ParseCssHexColor(const std::string& text) {
  if (text.size() != 9 || text[0] != '#') {
    return std::nullopt;
  }
  uint32_t rgba = 0;
  for (size_t i = 1; i < text.size(); ++i) {
    const char c = text[i];
    uint32_t digit = 0;
    if (c >= '0' && c <= '9') {
      digit = static_cast<uint32_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      digit = static_cast<uint32_t>(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      digit = static_cast<uint32_t>(c - 'A' + 10);
    } else {
      return std::nullopt;
    }
    rgba = (rgba << 4) | digit;
  }
  return (rgba >> 8) | (rgba << 24);
}

}  // namespace

bool ParseIslandColors(std::string_view json, IslandColors* colors) {
  TopLevel top;
  if (!colors || !ParseEnvelope(json, "island_colors", &top)) {
    return false;
  }
  const auto color = [&top](const char* key) -> std::optional<uint32_t> {
    const auto it = top.strings.find(key);
    if (it == top.strings.end()) {
      return std::nullopt;
    }
    return ParseCssHexColor(it->second);
  };
  const std::optional<uint32_t> ground = color("ground");
  const std::optional<uint32_t> glyph = color("glyph");
  const std::optional<uint32_t> hover = color("hover");
  if (!ground || !glyph || !hover) {
    return false;
  }
  *colors = {*ground, *glyph, *hover};
  return true;
}

bool ParseSplitStyle(std::string_view json,
                     phi_framework::SplitViewStyle* style) {
  TopLevel top;
  if (!style || !ParseEnvelope(json, "split_style", &top)) {
    return false;
  }
  const auto color = [&top](const char* key) -> std::optional<uint32_t> {
    const auto it = top.strings.find(key);
    if (it == top.strings.end()) {
      return std::nullopt;
    }
    return ParseCssHexColor(it->second);
  };
  const std::optional<uint32_t> focus = color("focus");
  const std::optional<uint32_t> background = color("background");
  const std::optional<uint32_t> divider = color("divider");
  const std::optional<uint32_t> border = color("border");
  if (!focus || !background || !divider || !border) {
    return false;
  }
  phi_framework::SplitViewStyle parsed;
  parsed.focus_argb = *focus;
  parsed.background_argb = *background;
  parsed.divider_ground_argb = *divider;
  parsed.border_argb = *border;
  parsed.top_inset = 0;  // Flush in the content area.
  *style = parsed;
  return true;
}

bool SameSplitViewStyle(const phi_framework::SplitViewStyle& a,
                        const phi_framework::SplitViewStyle& b) {
  return a.background_argb == b.background_argb &&
         a.border_argb == b.border_argb && a.focus_argb == b.focus_argb &&
         a.top_inset == b.top_inset &&
         a.divider_ground_argb == b.divider_ground_argb;
}

bool ParseOverlayPageMessage(std::string_view json,
                             OverlayPageMessage* message) {
  struct Type {
    std::string_view name;
    OverlayPageMessage::Type type;
    const char* member;  // The string member that names the answer, if any.
  };
  static constexpr Type kTypes[] = {
      {"choose", OverlayPageMessage::Type::kChoose, "item"},
      {"button", OverlayPageMessage::Type::kButton, "button"},
      {"dismiss", OverlayPageMessage::Type::kDismiss, "reason"},
      {"notice_closed", OverlayPageMessage::Type::kNoticeClosed, "reason"},
      {"omnibox_query", OverlayPageMessage::Type::kOmniboxQuery, nullptr},
      {"omnibox_stop", OverlayPageMessage::Type::kOmniboxStop, nullptr},
      {"omnibox_delete", OverlayPageMessage::Type::kOmniboxDelete, nullptr},
      {"input_size", OverlayPageMessage::Type::kInputSize, nullptr},
      {"download_action", OverlayPageMessage::Type::kDownloadAction, "action"},
      {"toast_closed", OverlayPageMessage::Type::kToastClosed, "reason"},
      {"extension_pin", OverlayPageMessage::Type::kExtensionPin, "extension"},
      {"extension_action", OverlayPageMessage::Type::kExtensionAction,
       "extension"},
      {"extension_context", OverlayPageMessage::Type::kExtensionContext,
       "extension"},
      {"site_settings", OverlayPageMessage::Type::kSiteSettings, nullptr},
      {"site_certificate", OverlayPageMessage::Type::kSiteCertificate, nullptr},
      {"site_content_blocking", OverlayPageMessage::Type::kSiteContentBlocking,
       nullptr},
      {"pill_box", OverlayPageMessage::Type::kPillBox, nullptr},
      {"space_card_gone", OverlayPageMessage::Type::kSpaceCardGone, nullptr},
      {"overview_card", OverlayPageMessage::Type::kOverviewCard, "action"},
      {"overview_title", OverlayPageMessage::Type::kOverviewTitle, "action"},
      {"overview_color", OverlayPageMessage::Type::kOverviewColor, "value"},
      {"feedback", OverlayPageMessage::Type::kFeedback, "action"},
      {"tab_search_close", OverlayPageMessage::Type::kTabSearchClose, "item"},
  };
  TopLevel top;
  if (!message || !ReadTopLevel(json, &top) || !top.version_valid ||
      top.version != kProtocolVersion || !top.has_type || !top.id_valid) {
    return false;
  }
  for (const Type& type : kTypes) {
    if (top.type != type.name) {
      continue;
    }
    std::string name;
    if (type.member) {
      const auto found = top.strings.find(type.member);
      if (found == top.strings.end()) {
        return false;
      }
      name = found->second;
    }
    if (type.type == OverlayPageMessage::Type::kInputSize &&
        !(top.rect_valid[3] && top.rect[3] > 0)) {
      return false;
    }
    if (type.type == OverlayPageMessage::Type::kSiteSettings &&
        !(top.rect_valid[0] && top.rect_valid[1])) {
      return false;
    }
    if (type.type == OverlayPageMessage::Type::kPillBox &&
        !(top.rect_valid[0] && top.rect_valid[1] && top.rect_valid[2] &&
          top.rect_valid[3] && top.rect[2] > 0 && top.rect[3] > 0)) {
      return false;
    }
    if (((type.type == OverlayPageMessage::Type::kOmniboxQuery ||
          type.type == OverlayPageMessage::Type::kOverviewTitle ||
          type.type == OverlayPageMessage::Type::kFeedback) &&
         !top.text_valid) ||
        (type.type == OverlayPageMessage::Type::kOmniboxDelete &&
         !top.line_valid) ||
        (type.type == OverlayPageMessage::Type::kOverviewCard &&
         !(top.tab_valid && top.tab > 0)) ||
        ((type.type == OverlayPageMessage::Type::kDownloadAction ||
          type.type == OverlayPageMessage::Type::kToastClosed) &&
         !(top.download_valid && top.download > 0)) ||
        (type.type == OverlayPageMessage::Type::kExtensionPin &&
         top.bools.count("pinned") == 0) ||
        ((type.type == OverlayPageMessage::Type::kExtensionAction ||
          type.type == OverlayPageMessage::Type::kExtensionContext) &&
         (name.empty() || !top.rect_valid[0] || !top.rect_valid[1]))) {
      return false;
    }
    OverlayPageMessage result;
    result.type = type.type;
    result.id = top.id;
    result.name = name;
    result.line = top.line_valid ? top.line : -1;
    const auto flag = [&top](const char* key) {
      const auto found = top.bools.find(key);
      return found != top.bools.end() && found->second;
    };
    result.prevent_inline = flag("prevent_inline");
    result.switch_tab = flag("switch_tab");
    result.site = flag("site");
    result.pinned = flag("pinned");
    result.checked = flag("checked");
    const auto keyword = top.strings.find("keyword");
    if (keyword != top.strings.end()) {
      result.keyword = keyword->second;
    }
    const auto url = top.strings.find("url");
    if (url != top.strings.end()) {
      result.url = url->second;
    }
    const auto attachment = top.strings.find("attachment");
    if (attachment != top.strings.end()) {
      result.attachment = attachment->second;
    }
    const auto data = top.strings.find("data");
    if (data != top.strings.end()) {
      result.data = data->second;
    }
    result.has_text = top.text_valid;
    result.text = top.text_valid ? top.text : std::string();
    result.height = top.rect_valid[3] ? top.rect[3] : 0;
    result.x = top.rect_valid[0] ? top.rect[0] : 0;
    result.y = top.rect_valid[1] ? top.rect[1] : 0;
    result.width = top.rect_valid[2] ? top.rect[2] : 0;
    result.download =
        top.download_valid ? static_cast<uint32_t>(top.download) : 0;
    result.tab = top.tab_valid ? top.tab : 0;
    result.has_panes = top.panes_valid;
    result.panes = top.panes;
    const auto folder = top.strings.find("folder");
    result.has_folder = folder != top.strings.end();
    result.folder = result.has_folder ? folder->second : std::string();
    const auto new_folder = top.strings.find("new_folder");
    result.has_new_folder = new_folder != top.strings.end();
    result.new_folder =
        result.has_new_folder ? new_folder->second : std::string();
    *message = result;
    return true;
  }
  return false;
}

namespace {

// The "guid" member of a pin action: a string, not empty.
const std::string* Guid(const TopLevel& top) {
  const auto it = top.strings.find("guid");
  return it != top.strings.end() && !it->second.empty() ? &it->second : nullptr;
}

}  // namespace

bool ParseOnboardingMessage(std::string_view json, OnboardingMessage* message) {
  struct Type {
    std::string_view name;
    OnboardingMessage::Type type;
    bool needs_metrics;
    bool needs_text;
    bool needs_rect;
    bool needs_consent = false;
  };
  static constexpr Type kTypes[] = {
      {"onb_sign_in", OnboardingMessage::Type::kSignIn, false, false, false},
      {"onb_cancel_sign_in", OnboardingMessage::Type::kCancelSignIn, false,
       false, false},
      {"onb_guest_view", OnboardingMessage::Type::kGuestView, false, false,
       false},
      {"onb_guest", OnboardingMessage::Type::kGuest, true, false, false, true},
      {"onb_name", OnboardingMessage::Type::kName, false, true, false},
      {"onb_layout", OnboardingMessage::Type::kLayout, false, true, false},
      {"onb_finish", OnboardingMessage::Type::kFinish, true, false, false},
      {"onb_back", OnboardingMessage::Type::kBack, false, false, false},
      {"onb_link", OnboardingMessage::Type::kLink, false, true, false},
      {"onb_login_area", OnboardingMessage::Type::kLoginArea, false, false,
       true},
      {"onb_close", OnboardingMessage::Type::kClose, false, false, false},
  };
  TopLevel top;
  if (!message || !ReadTopLevel(json, &top) || !top.version_valid ||
      top.version != kProtocolVersion || !top.has_type) {
    return false;
  }
  for (const Type& type : kTypes) {
    if (top.type != type.name) {
      continue;
    }
    if ((type.needs_metrics && !top.share_metrics_valid) ||
        (type.needs_text && !top.text_valid) ||
        (type.needs_consent && !top.consent_valid) ||
        (type.needs_rect && !(top.rect_valid[0] && top.rect_valid[1] &&
                              top.rect_valid[2] && top.rect_valid[3]))) {
      return false;
    }
    OnboardingMessage result;
    result.type = type.type;
    result.share_metrics = type.needs_metrics && top.share_metrics;
    result.consent = type.needs_consent && top.consent;
    if (type.needs_text) {
      result.text = top.text;
    }
    if (type.needs_rect) {
      result.rect = {top.rect[0], top.rect[1], top.rect[2], top.rect[3]};
    }
    *message = result;
    return true;
  }
  return false;
}

namespace {

// The members every message to a page starts from.
base::DictValue PageMessage(std::string_view type) {
  return base::DictValue().Set("v", kProtocolVersion).Set("type", type);
}

}  // namespace

std::string MakeOnboardingState(const OnboardingView& view) {
  return WriteJson(PageMessage("onb_state")
                       .Set("page", view.page)
                       .Set("sign_in_failed", view.sign_in_failed)
                       .Set("sign_in_timed_out", view.sign_in_timed_out)
                       .Set("prefilled_name", view.prefilled_name)
                       .Set("name_status", view.name_status)
                       .Set("metrics_default", view.metrics_default)
                       .Set("busy", view.busy)
                       .Set("token_save_failed", view.token_save_failed)
                       .Set("session_may_return", view.session_may_return)
                       .Set("guest_offered", view.guest_offered)
                       .Set("close_button", view.close_button));
}

namespace {

// A page message of a small window (settings, About): the envelope checked,
// its type looked up in `table`, and `text` required where the entry says so.
// False, and `message` untouched, for anything else.
template <typename Message>
struct MessageEntry {
  std::string_view name;
  typename Message::Type type;
  bool needs_text;
  // A non-empty string member "profile_id" is required and kept (settings).
  bool needs_profile_id = false;
  // A non-empty string member "space_id" is required and kept (settings).
  bool needs_space_id = false;
  // The strings "icon", "theme", "color" and a non-empty "request" are
  // required and kept (settings, a new Space).
  bool needs_look = false;
  // A string member "code" of 1 to 4096 bytes is required and kept as typed
  // (settings, the setup of sync's recovery code: a
  // secret).
  bool needs_code = false;
  // A string member "request_id" of 1 to 128 bytes, and one
  // "verification_code" of 1 to 64 bytes, each required and kept where its
  // flag says so (settings, the decision on a request to join).
  bool needs_request_id = false;
  bool needs_verification_code = false;
  // As needs_request_id, from the member "join_request_id" (the answer to
  // a request to start sync over).
  bool needs_join_request_id = false;
  // A string "request" of 1 to 128 bytes and exactly one of the strings
  // "url" and "rules" (the other absent, "" or no string) are required and
  // kept as they came (settings, a custom filter list).
  bool needs_custom_list = false;
  // An integer "command_id", and a "key" that is a key or null, are required
  // and kept (settings, a shortcut).
  bool needs_command_id = false;
  bool needs_key = false;
};

// The longest recovery code a setup message carries.
constexpr size_t kMaxSetupCodeBytes = 4096;
// The longest request id (the core's valid_request_id bound, keys/join.rs)
// and compared code a decision message carries. The page's token of a custom
// filter list has the same bound.
constexpr size_t kMaxRequestIdBytes = 128;
constexpr size_t kMaxVerificationCodeBytes = 64;

// The string member |key| of 1 to |max| bytes; null for anything else.
const std::string* BoundedString(const TopLevel& top,
                                 std::string_view key,
                                 size_t max) {
  const auto it = top.strings.find(std::string(key));
  if (it == top.strings.end() || it->second.empty() ||
      it->second.size() > max) {
    return nullptr;
  }
  return &it->second;
}

template <typename Message, size_t N>
bool ParseByTable(std::string_view json,
                  const MessageEntry<Message> (&table)[N],
                  Message* message) {
  TopLevel top;
  if (!message || !ReadTopLevel(json, &top) || !top.version_valid ||
      top.version != kProtocolVersion || !top.has_type) {
    return false;
  }
  for (const MessageEntry<Message>& entry : table) {
    if (top.type != entry.name) {
      continue;
    }
    if (entry.needs_text && !top.text_valid) {
      return false;
    }
    Message result;
    result.type = entry.type;
    if (entry.needs_text) {
      result.text = top.text;
    }
    if constexpr (requires { result.profile_id; }) {
      if (entry.needs_profile_id) {
        const auto id = top.strings.find("profile_id");
        if (id == top.strings.end() || id->second.empty()) {
          return false;
        }
        result.profile_id = id->second;
      }
    }
    if constexpr (requires { result.space_id; }) {
      if (entry.needs_space_id) {
        if (!top.space_id_valid || top.space_id.empty()) {
          return false;
        }
        result.space_id = top.space_id;
      }
    }
    if constexpr (requires { result.request; }) {
      if (entry.needs_look) {
        const auto request = top.strings.find("request");
        // "icon", "theme" and "color" are the create keys (slots 1 to 3).
        if (request == top.strings.end() || request->second.empty() ||
            !top.create_valid[1] || !top.create_valid[2] ||
            !top.create_valid[3]) {
          return false;
        }
        result.request = request->second;
        result.icon = top.create[1];
        result.theme = top.create[2];
        result.color = top.create[3];
      }
    }
    if constexpr (requires { result.shortcut_key; }) {
      if ((entry.needs_command_id && !top.command_id_valid) ||
          (entry.needs_key && !top.key_valid)) {
        return false;
      }
      if (entry.needs_command_id) {
        result.command_id = top.command_id;
      }
      if (entry.needs_key) {
        result.shortcut_key = top.key;
      }
    }
    if constexpr (requires { result.rules; }) {
      if (entry.needs_custom_list) {
        const std::string* request =
            BoundedString(top, "request", kMaxRequestIdBytes);
        std::string url = std::move(top.strings["url"]);
        std::string rules = std::move(top.strings["rules"]);
        if (!request || url.empty() == rules.empty()) {
          return false;
        }
        result.request = *request;
        result.url = std::move(url);
        result.rules = std::move(rules);
      }
    }
    if constexpr (requires { result.code; }) {
      if (entry.needs_code) {
        const auto code = top.strings.find("code");
        if (code == top.strings.end()) {
          return false;
        }
        if (code->second.empty() || code->second.size() > kMaxSetupCodeBytes) {
          WipeSecret(&code->second);
          return false;
        }
        result.code = code->second;
        // The parser's own copy goes now.
        WipeSecret(&code->second);
      }
    }
    if constexpr (requires { result.request_id; }) {
      if (entry.needs_request_id) {
        const std::string* id =
            BoundedString(top, "request_id", kMaxRequestIdBytes);
        if (!id) {
          return false;
        }
        result.request_id = *id;
      }
      if (entry.needs_join_request_id) {
        const std::string* id =
            BoundedString(top, "join_request_id", kMaxRequestIdBytes);
        if (!id) {
          return false;
        }
        result.request_id = *id;
      }
      if (entry.needs_verification_code) {
        const std::string* code =
            BoundedString(top, "verification_code", kMaxVerificationCodeBytes);
        if (!code) {
          return false;
        }
        result.verification_code = *code;
      }
    }
    *message = result;
    if constexpr (requires { result.code; }) {
      WipeSecret(&result.code);
    }
    return true;
  }
  return false;
}

}  // namespace

void WipeSecret(std::string* text) {
  // Volatile stores: not dropped as dead before the clear.
  volatile char* const bytes = text->data();
  for (size_t i = 0; i < text->size(); ++i) {
    bytes[i] = 0;
  }
  text->clear();
}

namespace {

// The menus of the pairing pages: nullopt
// when |json| is none of them; otherwise whether it parsed (|message|
// untouched when not). A row's id and its target are non-empty strings;
// "register_new" / "add_as_new" stand for the target and must be true; a
// row has one target. Members a message does not name are ignored, as with
// every intent.
std::optional<bool> ParsePairingChoice(std::string_view json,
                                       SettingsMessage* message) {
  TopLevel top;
  if (!message || !ReadTopLevel(json, &top) || !top.has_type) {
    return std::nullopt;
  }
  SettingsMessage result;
  if (top.type == "set_sync_setup_choose_profile") {
    result.type = SettingsMessage::Type::kSyncSetupChooseProfile;
  } else if (top.type == "set_sync_setup_choose_account_profile") {
    result.type = SettingsMessage::Type::kSyncSetupChooseAccountProfile;
  } else if (top.type == "set_sync_setup_choose_space") {
    result.type = SettingsMessage::Type::kSyncSetupChooseSpace;
  } else {
    return std::nullopt;
  }
  if (!top.version_valid || top.version != kProtocolVersion) {
    return false;
  }
  // A string member: absent (nullopt), or its text (maybe empty).
  const auto string = [&](const char* key) -> std::optional<std::string> {
    const auto found = top.strings.find(key);
    if (found == top.strings.end()) {
      return std::nullopt;
    }
    return found->second;
  };
  // One target: the string |key| (not empty), or |as_new| true.
  const auto target = [&](const char* key, const char* as_new,
                          std::string* id) {
    const std::optional<std::string> named = string(key);
    const auto flag = top.bools.find(as_new);
    if (flag != top.bools.end()) {
      if (!flag->second || named) {
        return false;
      }
      result.as_new = true;
      return true;
    }
    if (!named || named->empty()) {
      return false;
    }
    *id = *named;
    return true;
  };
  switch (result.type) {
    case SettingsMessage::Type::kSyncSetupChooseProfile:
      // "profile" is one of the new Space's keys (TopLevel::create[4]).
      if (!top.create_valid[4] || top.create[4].empty() ||
          !target("account_profile", "register_new", &result.account_profile)) {
        return false;
      }
      result.profile_id = top.create[4];
      break;
    case SettingsMessage::Type::kSyncSetupChooseAccountProfile: {
      const std::optional<std::string> account = string("account_profile");
      const std::optional<std::string> choice = string("choice");
      if (!account || account->empty() || !choice ||
          (*choice != "none" && *choice != "create" && *choice != "adopt")) {
        return false;
      }
      if (*choice == "adopt") {
        const std::optional<std::string> adopter = string("adopted_by");
        if (!adopter || adopter->empty()) {
          return false;
        }
        result.adopted_by = *adopter;
      }
      result.account_profile = *account;
      result.text = *choice;
      break;
    }
    default: {
      const std::optional<std::string> space = string("space");
      if (!space || space->empty() ||
          !target("account_space", "add_as_new", &result.account_space)) {
        return false;
      }
      result.space_id = *space;
      break;
    }
  }
  *message = std::move(result);
  return true;
}

}  // namespace

bool ParseSettingsMessage(std::string_view json, SettingsMessage* message) {
  if (const std::optional<bool> choice = ParsePairingChoice(json, message)) {
    return *choice;
  }
  using Entry = MessageEntry<SettingsMessage>;
  static constexpr Entry kTypes[] = {
      {"set_sign_out", SettingsMessage::Type::kSignOut, false},
      {"set_close", SettingsMessage::Type::kClose, false},
      {"set_new_tab", SettingsMessage::Type::kNewTab, true},
      {"set_new_tabs_at_top", SettingsMessage::Type::kNewTabsAtTop, true},
      {"set_layout_mode", SettingsMessage::Type::kLayoutMode, true},
      {"set_engine", SettingsMessage::Type::kEngine, true, true},
      {"set_open", SettingsMessage::Type::kOpenPage, true, true},
      {"set_open_settings", SettingsMessage::Type::kOpenSettings, false},
      {"set_default_browser", SettingsMessage::Type::kSetDefaultBrowser, false},
      {"set_default_browser_check", SettingsMessage::Type::kCheckDefaultBrowser,
       false},
      {"set_folder", SettingsMessage::Type::kChooseFolder, false, true},
      {"set_profile_show", SettingsMessage::Type::kShowProfile, false, true},
      {"set_profile_hide", SettingsMessage::Type::kHideProfile, false, true},
      {"set_profile_create", SettingsMessage::Type::kCreateProfile, true},
      {"set_profile_rename", SettingsMessage::Type::kRenameProfile, true, true},
      {"set_profile_delete", SettingsMessage::Type::kDeleteProfile, false,
       true},
      {"set_space_rename", SettingsMessage::Type::kRenameSpace, true, false,
       true},
      {"set_space_delete", SettingsMessage::Type::kDeleteSpace, false, false,
       true},
      {"set_space_profile", SettingsMessage::Type::kSpaceProfile, false, true,
       true},
      {"set_developer_mode", SettingsMessage::Type::kDeveloperMode, true},
      {"set_double_click_close", SettingsMessage::Type::kDoubleClickClose,
       true},
      {"set_group_tabs_from_links", SettingsMessage::Type::kGroupTabsFromLinks,
       true},
      {"set_restore_last_session", SettingsMessage::Type::kRestoreLastSession,
       true},
      {"set_always_show_url_path", SettingsMessage::Type::kAlwaysShowUrlPath,
       true},
      {"set_open_tab_indicators", SettingsMessage::Type::kOpenTabIndicators,
       true},
      {"set_unloaded_tab_indicators",
       SettingsMessage::Type::kUnloadedTabIndicators, true},
      {"set_keep_pinned_tabs_loaded",
       SettingsMessage::Type::kKeepPinnedTabsLoaded, true},
      {"set_auto_picture_in_picture",
       SettingsMessage::Type::kAutoPictureInPicture, true},
      {"set_peek_view", SettingsMessage::Type::kPeekView, true},
      {"set_auto_peek_view", SettingsMessage::Type::kAutoPeekView, true},
      {"set_auto_peek_same_site", SettingsMessage::Type::kAutoPeekSameSite,
       true},
      {"set_peek_panel_size", SettingsMessage::Type::kPeekPanelSize, true},
      {"set_appearance", SettingsMessage::Type::kAppearance, true},
      {"set_agent_access", SettingsMessage::Type::kAgentAccess, true},
      {"set_unstyled_operating_page",
       SettingsMessage::Type::kUnstyledOperatingPage, true},
      {"set_user_space_operations", SettingsMessage::Type::kUserSpaceOperations,
       true},
      {"set_agent_profile", SettingsMessage::Type::kAgentProfile, true, true},
      {"set_skill_install", SettingsMessage::Type::kSkillInstall, true},
      {"set_skill_answer", SettingsMessage::Type::kSkillAnswer, true},
      {"set_space_icon", SettingsMessage::Type::kSpaceIcon, true, false, true},
      {"set_space_theme", SettingsMessage::Type::kSpaceTheme, true, false,
       true},
      {"set_space_create", SettingsMessage::Type::kCreateSpace, true, true,
       false, true},
      {"set_pin_scope", SettingsMessage::Type::kPinScope, true, false, true},
      {"set_archive_after", SettingsMessage::Type::kArchiveAfter, true, true},
      {"set_content_blocking_on", SettingsMessage::Type::kContentBlockingOn,
       true, true},
      {"set_content_blocking_off", SettingsMessage::Type::kContentBlockingOff,
       true, true},
      {"set_content_blocking_list_on",
       SettingsMessage::Type::kContentBlockingListOn, true, true},
      {"set_content_blocking_list_off",
       SettingsMessage::Type::kContentBlockingListOff, true, true},
      {"set_content_blocking_download",
       SettingsMessage::Type::kContentBlockingDownload, true, true},
      {"set_content_blocking_open_source",
       SettingsMessage::Type::kContentBlockingOpenSource, true, true},
      {.name = "set_content_blocking_add",
       .type = SettingsMessage::Type::kContentBlockingAdd,
       .needs_text = true,
       .needs_profile_id = true,
       .needs_custom_list = true},
      {"set_content_blocking_remove",
       SettingsMessage::Type::kContentBlockingRemove, true, true},
      // The Sync pane.
      {"set_sync_pane_show", SettingsMessage::Type::kSyncPaneShow, false},
      {"set_sync_pane_hide", SettingsMessage::Type::kSyncPaneHide, false},
      {"set_sync_now", SettingsMessage::Type::kSyncNow, false},
      {"set_sync_set_up", SettingsMessage::Type::kSyncSetUp, false},
      {"set_sync_sign_in", SettingsMessage::Type::kSyncSignIn, false},
      {"set_sync_key_retry", SettingsMessage::Type::kSyncKeyRetry, false},
      // The cleanup.
      {"set_sync_remove_this_device",
       SettingsMessage::Type::kSyncRemoveThisDevice, false},
      {"set_sync_reset", SettingsMessage::Type::kSyncReset, false},
      {"set_sync_set_up_again", SettingsMessage::Type::kSyncSetUpAgain, false},
      {"set_sync_cleanup_retry", SettingsMessage::Type::kSyncCleanupRetry,
       false},
      // The decision on a request to join.
      {"set_sync_request_approve", SettingsMessage::Type::kSyncRequestApprove,
       false, false, false, false, false, true, true},
      {"set_sync_request_deny", SettingsMessage::Type::kSyncRequestDeny, false,
       false, false, false, false, true},
      // The answer to a request to start sync over.
      {.name = "set_sync_start_over_approve",
       .type = SettingsMessage::Type::kSyncStartOverApprove,
       .needs_text = false,
       .needs_verification_code = true,
       .needs_join_request_id = true},
      {.name = "set_sync_start_over_decline",
       .type = SettingsMessage::Type::kSyncStartOverDecline,
       .needs_text = false,
       .needs_join_request_id = true},
      {"set_sync_start_over_answer_seen",
       SettingsMessage::Type::kSyncStartOverAnswerSeen, false},
      {"set_sync_open_account_page",
       SettingsMessage::Type::kSyncOpenAccountPage, false},
      // The setup of sync.
      {"set_sync_setup_begin", SettingsMessage::Type::kSyncSetupBegin, false},
      {"set_sync_setup_code_saved", SettingsMessage::Type::kSyncSetupCodeSaved,
       false},
      {"set_sync_setup_show_again", SettingsMessage::Type::kSyncSetupShowAgain,
       false},
      {"set_sync_setup_confirm", SettingsMessage::Type::kSyncSetupConfirm,
       false, false, false, false, true},
      {"set_sync_setup_retry", SettingsMessage::Type::kSyncSetupRetry, false},
      {"set_sync_setup_cancel", SettingsMessage::Type::kSyncSetupCancel, false},
      {"set_sync_setup_done", SettingsMessage::Type::kSyncSetupDone, false},
      // The pairing pages' buttons (the
      // menus: ParsePairingChoice).
      {"set_sync_setup_pairing_continue",
       SettingsMessage::Type::kSyncSetupPairingContinue, false},
      {"set_sync_setup_pairing_back",
       SettingsMessage::Type::kSyncSetupPairingBack, false},
      {"set_sync_setup_finish", SettingsMessage::Type::kSyncSetupFinish, false},
      // "Use your account's data".
      {"set_sync_setup_merge", SettingsMessage::Type::kSyncSetupMerge, false},
      {"set_sync_setup_use_account",
       SettingsMessage::Type::kSyncSetupUseAccount, false},
      {"set_sync_setup_back_to_method",
       SettingsMessage::Type::kSyncSetupBackToMethod, false},
      {"set_sync_setup_replace", SettingsMessage::Type::kSyncSetupReplace,
       false},
      {"set_sync_setup_replace_retry",
       SettingsMessage::Type::kSyncSetupReplaceRetry, false},
      // The join of this device.
      {"set_sync_setup_request_approval",
       SettingsMessage::Type::kSyncSetupRequestApproval, false},
      {"set_sync_setup_choose_code",
       SettingsMessage::Type::kSyncSetupChooseCode, false},
      {"set_sync_setup_use_code", SettingsMessage::Type::kSyncSetupUseCode,
       false},
      {"set_sync_setup_join", SettingsMessage::Type::kSyncSetupJoin, false,
       false, false, false, true},
      // Starting sync over.
      {"set_sync_setup_start_over", SettingsMessage::Type::kSyncSetupStartOver,
       false},
      {"set_sync_setup_start_over_back",
       SettingsMessage::Type::kSyncSetupStartOverBack, false},
      {"set_sync_setup_start_over_again",
       SettingsMessage::Type::kSyncSetupStartOverAgain, false},
      {"set_sync_setup_start_over_continue",
       SettingsMessage::Type::kSyncSetupStartOverContinue, false},
      {"set_sync_setup_start_over_sign_in_cancel",
       SettingsMessage::Type::kSyncSetupStartOverSignInCancel, false},
      {"set_sync_setup_start_over_cancel_request",
       SettingsMessage::Type::kSyncSetupStartOverCancelRequest, false},
      {"set_sync_setup_start_over_finish",
       SettingsMessage::Type::kSyncSetupStartOverFinish, false},
      {"set_shortcut_recording", SettingsMessage::Type::kShortcutRecording,
       true},
      {.name = "set_shortcut",
       .type = SettingsMessage::Type::kSetShortcut,
       .needs_text = false,
       .needs_command_id = true,
       .needs_key = true},
      {.name = "set_shortcut_reset",
       .type = SettingsMessage::Type::kResetShortcut,
       .needs_text = false,
       .needs_command_id = true},
  };
  return ParseByTable(json, kTypes, message);
}

namespace {

// A percent of the pairing rows as an int (base::Value's), clamped; the
// core's stay within 0-100. The counts are doubles.
int ClampedInt(int64_t value) {
  return static_cast<int>(std::clamp<int64_t>(
      value, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

base::DictValue PairingValueMember(const SyncPairingValue& value) {
  base::DictValue member;
  if (value.kind == "text" || value.kind == "icon") {
    member.Set(value.kind, value.text);
  } else if (value.kind == "percent") {
    member.Set("percent", ClampedInt(value.percent));
  } else {
    member.Set("default", true);
  }
  return member;
}

base::ListValue Strings(const std::vector<std::string>& strings) {
  base::ListValue list;
  for (const std::string& string : strings) {
    list.Append(string);
  }
  return list;
}

// The pairing rows (protocol/README.md).
base::DictValue PairingMember(const SyncPairingRows& rows) {
  base::DictValue member;
  member.Set("skipped", static_cast<double>(rows.skipped));
  base::ListValue profiles;
  for (const SyncPairingProfile& profile : rows.profiles) {
    base::DictValue row;
    row.Set("id", profile.id);
    row.Set("name", profile.name);
    row.Set("fixed", profile.fixed);
    if (profile.register_new) {
      row.Set("selection", base::DictValue().Set("register_new", true));
    } else if (!profile.selection.empty()) {
      row.Set("selection",
              base::DictValue().Set("account_profile", profile.selection));
    }
    row.Set("options", Strings(profile.options));
    profiles.Append(std::move(row));
  }
  member.Set("profiles", std::move(profiles));
  base::ListValue account_profiles;
  for (const SyncPairingAccountProfile& profile : rows.account_profiles) {
    base::DictValue row;
    row.Set("id", profile.id);
    if (profile.name) {
      row.Set("name", *profile.name);
    }
    account_profiles.Append(std::move(row));
  }
  member.Set("account_profiles", std::move(account_profiles));
  base::ListValue account_rows;
  for (const SyncPairingAccountRow& account : rows.account_rows) {
    base::DictValue row;
    row.Set("account_profile", account.account_profile);
    if (account.choice == "adopt") {
      row.Set("choice",
              base::DictValue().Set("adopted_by", account.adopted_by));
    } else {
      row.Set("choice", account.choice);
    }
    row.Set("creatable", account.creatable);
    row.Set("adopters", Strings(account.adopters));
    account_rows.Append(std::move(row));
  }
  member.Set("account_rows", std::move(account_rows));
  base::ListValue spaces;
  for (const SyncPairingSpace& space : rows.spaces) {
    base::DictValue row;
    row.Set("id", space.id);
    row.Set("name", space.name);
    if (space.add_as_new) {
      row.Set("choice", base::DictValue().Set("add_as_new", true));
    } else if (!space.account_space.empty()) {
      row.Set("choice",
              base::DictValue().Set("account_space", space.account_space));
    }
    row.Set("options", Strings(space.options));
    spaces.Append(std::move(row));
  }
  member.Set("spaces", std::move(spaces));
  base::ListValue account_spaces;
  for (const SyncPairingAccountSpace& space : rows.account_spaces) {
    account_spaces.Append(
        base::DictValue().Set("id", space.id).Set("name", space.name));
  }
  member.Set("account_spaces", std::move(account_spaces));
  base::ListValue overwrites;
  for (const SyncPairingOverwrite& overwrite : rows.overwrites) {
    base::ListValue changes;
    for (const SyncPairingChange& change : overwrite.changes) {
      changes.Append(base::DictValue()
                         .Set("field", change.field)
                         .Set("local", PairingValueMember(change.local))
                         .Set("account", PairingValueMember(change.account)));
    }
    overwrites.Append(base::DictValue()
                          .Set("space", overwrite.space)
                          .Set("name", overwrite.name)
                          .Set("changes", std::move(changes)));
  }
  member.Set("overwrites", std::move(overwrites));
  member.Set("unassigned_account_spaces",
             static_cast<double>(rows.unassigned_account_spaces));
  member.Set("complete", rows.complete);
  return member;
}

// The offer of "Use your account's data";
// counts as numbers from doubles, as the pairing's; the account's items
// left out when unknown.
base::DictValue OfferMember(const SyncReplaceOffer& offer) {
  const auto count = [](uint64_t value) { return static_cast<double>(value); };
  base::DictValue account;
  account.Set("profiles", count(offer.account_profiles));
  account.Set("spaces", count(offer.account_spaces));
  if (offer.account_items) {
    account.Set("items",
                base::DictValue()
                    .Set("bookmarks", count(offer.account_items->bookmarks))
                    .Set("pins", count(offer.account_items->pins))
                    .Set("rules", count(offer.account_items->rules)));
  }
  base::ListValue removed;
  for (const std::string& name : offer.removed_profiles) {
    removed.Append(name);
  }
  return base::DictValue()
      .Set("replaceable", offer.replaceable)
      .Set("default_unavailable", !offer.replaceable)
      .Set("device", base::DictValue()
                         .Set("profiles", count(offer.device_profiles))
                         .Set("spaces", count(offer.device_spaces))
                         .Set("bookmarks", count(offer.device_bookmarks))
                         .Set("pins", count(offer.device_pins))
                         .Set("rules", count(offer.device_rules)))
      .Set("account", std::move(account))
      .Set("removed_profiles", std::move(removed));
}

// The Sync pane's member. Milliseconds are
// numbers written from a double (base::Value has no 64-bit integer; exact
// below 2^53); the service's strings pass unchanged.
base::DictValue SyncMember(const SettingsSync& sync) {
  const SyncPaneSnapshot& pane = sync.pane;
  base::DictValue member;
  member.Set("state", pane.state);
  if (pane.report) {
    base::DictValue report;
    report.Set("problem", pane.report->problem);
    report.Set("status", pane.report->status);
    // A count of rounds: an int (base::Value's), clamped.
    report.Set("failed_rounds",
               static_cast<int>(std::min<uint32_t>(
                   pane.report->failed_rounds,
                   static_cast<uint32_t>(std::numeric_limits<int>::max()))));
    if (pane.report->last_success_ms) {
      report.Set("last_success_ms",
                 static_cast<double>(*pane.report->last_success_ms));
    }
    member.Set("report", std::move(report));
  }
  if (pane.sync_now) {
    member.Set("sync_now", true);
  }
  member.Set("set_up", sync.set_up);
  member.Set("keyring", sync.keyring);
  if (pane.key_store_locked) {
    member.Set("key_store_locked", true);
  }
  member.Set("devices", pane.listing);
  base::ListValue devices;
  for (const SyncPaneDevice& device : pane.devices) {
    base::DictValue row;
    row.Set("name", device.name);
    row.Set("platform", device.platform);
    row.Set("status", device.status);
    row.Set("created_ms", static_cast<double>(device.created_ms));
    if (device.revoked_ms) {
      row.Set("revoked_ms", static_cast<double>(*device.revoked_ms));
    }
    if (device.this_device) {
      row.Set("this_device", true);
    }
    devices.Append(std::move(row));
  }
  member.Set("device_list", std::move(devices));
  // The requests that wait for this device's approval and the last
  // decision's note (each left out while there is none).
  if (!pane.requests.empty()) {
    base::ListValue requests;
    for (const SyncPaneRequest& request : pane.requests) {
      base::DictValue row;
      row.Set("request_id", request.request_id);
      row.Set("name", request.name);
      row.Set("platform", request.platform);
      row.Set("verification_code", request.verification_code);
      row.Set("expires_ms", static_cast<double>(request.expires_ms));
      if (request.busy) {
        row.Set("busy", true);
      }
      requests.Append(std::move(row));
    }
    member.Set("requests", std::move(requests));
  }
  if (!pane.request_note.empty()) {
    member.Set("request_note", pane.request_note);
  }
  // Another device's request to start sync over and the answer to it:
  // each left out while there is
  // none; the code left out when empty, the note only with "failed".
  if (pane.start_over) {
    base::DictValue request;
    request.Set("join_request_id", pane.start_over->join_request_id);
    request.Set("name", pane.start_over->name);
    request.Set("platform", pane.start_over->platform);
    if (!pane.start_over->verification_code.empty()) {
      request.Set("verification_code", pane.start_over->verification_code);
    }
    request.Set("created_ms", static_cast<double>(pane.start_over->created_ms));
    request.Set("execute_after_ms",
                static_cast<double>(pane.start_over->execute_after_ms));
    request.Set("approvable", pane.start_over->approvable);
    member.Set("start_over", std::move(request));
  }
  if (pane.start_over_answering) {
    member.Set("start_over_answering", true);
  }
  if (!pane.start_over_answer.empty()) {
    member.Set("start_over_answer", pane.start_over_answer);
    if (pane.start_over_answer == "failed" &&
        !pane.start_over_answer_note.empty()) {
      member.Set("start_over_answer_note", pane.start_over_answer_note);
    }
  }
  // The cleanup: flags only when true,
  // the message only when set.
  if (sync.cleanup) {
    base::DictValue cleanup;
    if (sync.cleanup->remove_and_reset) {
      cleanup.Set("remove_and_reset", true);
    }
    if (sync.cleanup->set_up_again) {
      cleanup.Set("set_up_again", true);
    }
    if (sync.cleanup->pending) {
      cleanup.Set("pending", true);
    }
    if (sync.cleanup->running) {
      cleanup.Set("running", true);
    }
    if (!sync.cleanup->message.empty()) {
      cleanup.Set("message", sync.cleanup->message);
    }
    member.Set("cleanup", std::move(cleanup));
  }
  // The open setup: flags only when true,
  // the problem, the code and device_stays only as the pane fills them.
  if (sync.setup) {
    const SyncSetupSnapshot& snapshot = sync.setup->snapshot;
    base::DictValue setup;
    setup.Set("page", snapshot.page);
    if (snapshot.wrong_code) {
      setup.Set("wrong_code", true);
    }
    if (snapshot.can_show_again) {
      setup.Set("can_show_again", true);
    }
    if (!snapshot.problem.empty()) {
      setup.Set("problem", snapshot.problem);
    }
    if (snapshot.device_stays) {
      setup.Set("device_stays", true);
    }
    // With the waiting page only; the expiry once known, a
    // double as the pane's milliseconds.
    if (snapshot.page == "waiting_for_approval") {
      if (!snapshot.verification_code.empty()) {
        setup.Set("verification_code", snapshot.verification_code);
      }
      if (snapshot.expires_ms > 0) {
        setup.Set("expires_ms", static_cast<double>(snapshot.expires_ms));
      }
    }
    // Each start-over member with its page;
    // the code with the waiting and ready pages when not empty; the date
    // always with the waiting page, with request_exists when known.
    if (snapshot.page == "join_method" && snapshot.offers_start_over) {
      setup.Set("offers_start_over", true);
    }
    if (snapshot.page == "start_over_explanation" &&
        !snapshot.start_over_note.empty()) {
      setup.Set("start_over_note", snapshot.start_over_note);
    }
    if (snapshot.page == "start_over_waiting" ||
        snapshot.page == "start_over_ready") {
      if (!snapshot.verification_code.empty()) {
        setup.Set("verification_code", snapshot.verification_code);
      }
    }
    if (snapshot.page == "start_over_waiting" ||
        (snapshot.page == "start_over_ended" &&
         snapshot.start_over_end == "request_exists" &&
         snapshot.execute_after_ms > 0)) {
      setup.Set("execute_after_ms",
                static_cast<double>(snapshot.execute_after_ms));
    }
    if (snapshot.page == "start_over_ended") {
      setup.Set("start_over_end", snapshot.start_over_end);
      if ((snapshot.start_over_end == "devices_active" ||
           snapshot.start_over_end == "blocked") &&
          snapshot.last_active_ms > 0) {
        setup.Set("last_active_ms",
                  static_cast<double>(snapshot.last_active_ms));
      }
    }
    // With the pairing page only; the note and
    // `evaluating` only when there is one.
    if (snapshot.page == "pairing") {
      setup.Set("step", snapshot.step);
      if (!snapshot.note.empty()) {
        setup.Set("note", snapshot.note);
      }
      if (snapshot.evaluating) {
        setup.Set("evaluating", true);
      }
      if (snapshot.pairing) {
        setup.Set("pairing", PairingMember(*snapshot.pairing));
      }
    }
    // Each with its pages only (the snapshot holds them so).
    if (snapshot.offer) {
      setup.Set("offer", OfferMember(*snapshot.offer));
    }
    if (snapshot.plan_changed) {
      setup.Set("plan_changed", true);
    }
    if (!snapshot.refusal.empty()) {
      setup.Set("refusal", snapshot.refusal);
    }
    if (!sync.setup->recovery_code.empty()) {
      setup.Set("recovery_code", sync.setup->recovery_code);
    }
    member.Set("setup", std::move(setup));
  }
  return member;
}

base::DictValue ContentBlockingMember(const SettingsContentBlocking& blocking) {
  base::ListValue lists;
  for (const SettingsContentBlockingList& list : blocking.lists) {
    lists.Append(base::DictValue()
                     .Set("id", list.id)
                     .Set("category", list.category)
                     .Set("name", list.name)
                     .Set("custom", list.custom)
                     .Set("checked", list.checked)
                     .Set("available", list.available)
                     .Set("downloading", list.downloading)
                     .Set("last_error", list.last_error)
                     .Set("source_url", list.source_url)
                     .Set("homepage", list.homepage)
                     .Set("license", list.license)
                     .Set("downloaded_bytes", JsonNumber(list.downloaded_bytes))
                     .Set("total_bytes", JsonNumber(list.total_bytes))
                     .Set("fetched_at", JsonNumber(list.fetched_at_ms)));
  }
  return base::DictValue()
      .Set("block_ads", blocking.block_ads)
      .Set("block_cookie_banners", blocking.block_cookie_banners)
      .Set("block_trackers", blocking.block_trackers)
      .Set("status", blocking.status)
      .Set("status_detail", blocking.status_detail)
      .Set("lists", std::move(lists));
}

base::DictValue KeycapMember(const SettingsKeycap& keycap) {
  return base::DictValue()
      .Set("vk", keycap.vk)
      .Set("ctrl", keycap.ctrl)
      .Set("shift", keycap.shift)
      .Set("alt", keycap.alt)
      .Set("key", keycap.key);
}

base::ListValue ShortcutsMember(
    const std::vector<SettingsShortcutGroup>& groups) {
  base::ListValue list;
  for (const SettingsShortcutGroup& group : groups) {
    base::ListValue rows;
    for (const SettingsShortcutRow& row : group.rows) {
      base::ListValue aliases;
      for (const SettingsKeycap& alias : row.aliases) {
        aliases.Append(KeycapMember(alias));
      }
      base::DictValue member;
      member.Set("command_id", row.command_id);
      if (row.key) {
        member.Set("key", KeycapMember(*row.key));
      } else {
        member.Set("key", base::Value());
      }
      member.Set("aliases", std::move(aliases));
      member.Set("overridden", row.overridden);
      if (!row.space_name.empty()) {
        member.Set("space_name", row.space_name);
      }
      rows.Append(std::move(member));
    }
    list.Append(
        base::DictValue().Set("id", group.id).Set("rows", std::move(rows)));
  }
  return list;
}

}  // namespace

std::string MakeSettingsState(const SettingsView& view) {
  base::DictValue state =
      PageMessage("set_state")
          .Set("account", view.signed_in ? "signedIn" : "guest")
          .Set("new_tab", view.new_tab_omnibox ? "omnibox" : "ntp")
          .Set("settings_profile", view.settings_profile)
          .Set("engine", view.engine)
          .Set("download_dir", view.download_dir)
          .Set("default_space", view.default_space)
          .Set("pin_scope", view.pin_scope);
  // Only a build without sign-in says so.
  if (!view.sign_in_supported) {
    state.Set("sign_in_supported", false);
  }
  // "layout_mode" only while not Performance.
  if (view.layout_mode != LayoutMode::kPerformance) {
    state.Set("layout_mode", LayoutModeName(view.layout_mode));
  }
  // The switches are left out at their defaults: these are written when true,
  const std::pair<const char*, bool> written_when_true[] = {
      {"new_tabs_at_top", view.new_tabs_at_top},
      {"settings_loading", view.settings_loading},
      {"archive_error", view.archive_error},
      {"rename_failed", view.rename_failed},
      {"shortcut_save_failed", view.shortcut_save_failed},
      {"developer_mode", view.developer_mode},
      {"double_click_close", view.double_click_close},
      {"group_tabs_from_links", view.group_tabs_from_links},
      {"always_show_url_path", view.always_show_url_path},
      {"open_tab_indicators", view.open_tab_indicators},
      {"auto_peek_same_site", view.auto_peek_same_site},
      {"agent_access", view.agent_access},
      {"unstyled_operating_page", view.unstyled_operating_page},
      {"user_space_operations", view.user_space_operations},
  };
  for (const auto& [name, on] : written_when_true) {
    if (on) {
      state.Set(name, true);
    }
  }
  // and these when false.
  const std::pair<const char*, bool> written_when_false[] = {
      {"restore_last_session", view.restore_last_session},
      {"unloaded_tab_indicators", view.unloaded_tab_indicators},
      {"keep_pinned_tabs_loaded", view.keep_pinned_tabs_loaded},
      {"auto_picture_in_picture", view.auto_picture_in_picture},
      {"peek_view", view.peek_view},
      {"auto_peek_view", view.auto_peek_view},
  };
  for (const auto& [name, on] : written_when_false) {
    if (!on) {
      state.Set(name, false);
    }
  }
  base::ListValue engines;
  for (const SettingsSearchEngine& engine : view.engines) {
    engines.Append(base::DictValue()
                       .Set("keyword", engine.keyword)
                       .Set("name", engine.name));
  }
  state.Set("engines", std::move(engines));
  if (view.archive_after) {
    state.Set("archive_after", *view.archive_after);
  }
  if (view.content_blocking) {
    state.Set("content_blocking",
              ContentBlockingMember(*view.content_blocking));
  }
  if (!view.shortcuts.empty()) {
    state.Set("shortcuts", ShortcutsMember(view.shortcuts));
  }
  if (view.shortcut_key) {
    const phi_framework::PhiShellChord& chord = *view.shortcut_key;
    state.Set(
        "shortcut_key",
        base::DictValue()
            .Set("vk", chord.vk)
            .Set("ctrl", (chord.modifiers & phi_framework::kShellKeyCtrl) != 0)
            .Set("shift",
                 (chord.modifiers & phi_framework::kShellKeyShift) != 0)
            .Set("alt", (chord.modifiers & phi_framework::kShellKeyAlt) != 0));
  }
  if (view.content_blocking_add) {
    state.Set("content_blocking_add",
              base::DictValue()
                  .Set("request", view.content_blocking_add->request)
                  .Set("ok", view.content_blocking_add->ok)
                  .Set("error", view.content_blocking_add->error));
  }
  base::ListValue profiles;
  for (const ProfileEntry& profile : view.profiles) {
    profiles.Append(base::DictValue()
                        .Set("id", profile.id)
                        .Set("name", profile.name)
                        .Set("default", profile.is_default)
                        .Set("spaces", profile.space_count));
  }
  state.Set("profiles", std::move(profiles));
  base::ListValue spaces;
  for (const SettingsSpace& space : view.spaces) {
    spaces.Append(base::DictValue()
                      .Set("id", space.id)
                      .Set("name", space.name)
                      .Set("icon", space.icon)
                      .Set("theme", space.theme)
                      .Set("profile_id", space.profile_id)
                      .Set("deletable", space.deletable)
                      .Set("profile_locked", space.profile_locked));
  }
  state.Set("spaces", std::move(spaces));
  if (!view.created.empty()) {
    state.Set("created", view.created);
  }
  if (!view.space_create_request.empty()) {
    state.Set("space_create", base::DictValue()
                                  .Set("request", view.space_create_request)
                                  .Set("ok", view.space_create_ok));
  }
  if (view.delete_failed == SettingsView::DeleteFailure::kInUse) {
    state.Set("delete_failed", "in_use");
  } else if (view.delete_failed == SettingsView::DeleteFailure::kUnknown) {
    state.Set("delete_failed", "unknown");
  }
  if (!view.pin_scope_result.empty()) {
    state.Set("pin_scope_result", view.pin_scope_result);
  }
  if (view.peek_panel_size != PeekSize::kLarge) {
    state.Set("peek_panel_size", PeekSizeName(view.peek_panel_size));
  }
  if (view.appearance == 1) {
    state.Set("appearance", "light");
  } else if (view.appearance == 2) {
    state.Set("appearance", "dark");
  }
  if (!view.default_browser.empty()) {
    state.Set("default_browser", view.default_browser);
  }
  base::ListValue agent_profiles;
  for (const SettingsAgentProfile& profile : view.agent_profiles) {
    agent_profiles.Append(base::DictValue()
                              .Set("id", profile.id)
                              .Set("name", profile.name)
                              .Set("allowed", profile.allowed));
  }
  state.Set("agent_profiles", std::move(agent_profiles));
  base::ListValue skill_targets;
  for (const SettingsSkillTarget& target : view.skill_targets) {
    base::DictValue row = base::DictValue()
                              .Set("id", target.id)
                              .Set("name", target.name)
                              .Set("folder", target.folder)
                              .Set("installed", target.installed);
    if (!target.image.empty()) {
      row.Set("image", target.image);
    }
    skill_targets.Append(std::move(row));
  }
  state.Set("skill_targets", std::move(skill_targets));
  if (!view.skill_question.empty()) {
    state.Set("skill_question", view.skill_question);
  }
  const bool installed = !view.skill_installed.empty();
  if (installed || !view.skill_failed.empty()) {
    base::ListValue lines;
    for (const std::string& line :
         installed ? view.skill_installed : view.skill_failed) {
      lines.Append(line);
    }
    state.Set("skill_notice",
              base::DictValue().Set(installed ? "installed" : "failed",
                                    std::move(lines)));
  }
  if (view.sync) {
    state.Set("sync", SyncMember(*view.sync));
  }
  return WriteJson(state);
}

bool ParseAboutMessage(std::string_view json, AboutMessage* message) {
  using Entry = MessageEntry<AboutMessage>;
  static constexpr Entry kTypes[] = {
      {"about_close", AboutMessage::Type::kClose, false},
      {"about_open", AboutMessage::Type::kOpenLink, true},
  };
  return ParseByTable(json, kTypes, message);
}

bool ParsePeekPageMessage(std::string_view json, PeekPageMessage* message) {
  using Entry = MessageEntry<PeekPageMessage>;
  static constexpr Entry kTypes[] = {
      {"peek_outside", PeekPageMessage::Type::kOutside, false},
      {"peek_close", PeekPageMessage::Type::kClose, false},
      {"peek_open_tab", PeekPageMessage::Type::kOpenAsTab, false},
      {"peek_open_split", PeekPageMessage::Type::kOpenAsSplit, false},
      {"peek_focus_card", PeekPageMessage::Type::kFocusCard, false},
  };
  return ParseByTable(json, kTypes, message);
}

namespace {

base::DictValue PeekRectValue(const PeekRect& rect) {
  return base::DictValue()
      .Set("x", rect.x)
      .Set("y", rect.y)
      .Set("width", rect.width)
      .Set("height", rect.height);
}

}  // namespace

std::string MakePeekLayoutMessage(const PeekLayout& layout,
                                  PeekSize size,
                                  const std::string& theme) {
  return WriteJson(PageMessage("peek_layout")
                       .Set("card", PeekRectValue(layout.card))
                       .Set("strip", PeekRectValue(layout.strip))
                       .Set("size", PeekSizeName(size))
                       .Set("theme", theme));
}

std::string MakeAboutState(const AboutView& view) {
  return WriteJson(PageMessage("about_state")
                       .Set("name", view.name)
                       .Set("version", view.version)
                       .Set("build", view.build));
}

namespace {

// "#rrggbb": the only form the overlay page takes as the Space card's accent
// (it goes into a style there).
bool IsHexColour(std::string_view text) {
  if (text.size() != 7 || text[0] != '#') {
    return false;
  }
  for (const char c : text.substr(1)) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

// The space_card action has every member it needs (x and y are checked with
// the table).
bool SpaceCard(const TopLevel& top) {
  const auto accent = top.strings.find("accent");
  return top.create_valid[0] && top.create_valid[4] && top.index_valid &&
         accent != top.strings.end() && IsHexColour(accent->second) &&
         top.bools.count("dark") != 0;
}

}  // namespace

bool ParsePageAction(std::string_view json, PageAction* action) {
  struct Type {
    std::string_view name;
    PageActionKind kind;
    bool needs_id;
    bool needs_muted;
    bool needs_text;
    bool needs_space_id = false;
    bool needs_create = false;
    bool needs_xy = false;
    bool needs_icon = false;
    bool needs_theme = false;
    bool needs_guid = false;
    bool needs_width = false;
  };
  static constexpr Type kTypes[] = {
      {"tab_select", PageActionKind::kTabSelect, true, false, false},
      {"tab_close", PageActionKind::kTabClose, true, false, false},
      {"tab_double_click", PageActionKind::kTabDoubleClick, true, false, false},
      {"tab_remove_from_split", PageActionKind::kTabRemoveFromSplit, true,
       false, false},
      {"tab_new", PageActionKind::kTabNew, false, false, false},
      {"tab_set_muted", PageActionKind::kTabSetMuted, true, true, false},
      {"tab_move", PageActionKind::kTabMove, true, false, false},
      {"tab_reopen", PageActionKind::kTabReopen, false, false, false},
      {"window_minimize", PageActionKind::kWindowMinimize, false, false, false},
      {"window_maximize", PageActionKind::kWindowMaximize, false, false, false},
      {"window_restore", PageActionKind::kWindowRestore, false, false, false},
      {"window_close", PageActionKind::kWindowClose, false, false, false},
      {"nav_back", PageActionKind::kNavBack, false, false, false},
      {"nav_forward", PageActionKind::kNavForward, false, false, false},
      {"nav_reload", PageActionKind::kNavReload, false, false, false},
      {"nav_stop", PageActionKind::kNavStop, false, false, false},
      {"navigate", PageActionKind::kNavigate, false, false, true},
      {"address_panel", PageActionKind::kAddressPanel, false, false, true,
       false, false, true, false, false, false, true},
      {"focus_content", PageActionKind::kFocusContent, false, false, false},
      {"reader_toggle", PageActionKind::kReaderToggle, false, false, false},
      {"space_select", PageActionKind::kSpaceSelect, false, false, false, true},
      {"space_create", PageActionKind::kSpaceCreate, false, false, false, false,
       true},
      {"tab_menu", PageActionKind::kTabMenu, true, false, false, false, false,
       true},
      {"group_menu", PageActionKind::kGroupMenu, false, false, false, false,
       false, true, false, false, true},
      {"group_collapse", PageActionKind::kGroupCollapse, false, false, false,
       false, false, false, false, false, true},
      {"group_close", PageActionKind::kGroupClose, false, false, false, false,
       false, false, false, false, true},
      {"group_overview", PageActionKind::kGroupOverview, false, false, false,
       false, false, false, false, false, true},
      {"area_menu", PageActionKind::kAreaMenu, false, false, false, false,
       false, true},
      {"space_overflow", PageActionKind::kSpaceOverflow, false, false, false,
       false, false, true},
      {"app_menu", PageActionKind::kAppMenu, false, false, false, false, false,
       true, false, false, false, true},
      {"site_menu", PageActionKind::kSiteMenu, false, false, false, false,
       false, true, false, false, false, true},
      {"downloads", PageActionKind::kDownloads, false, false, false, false,
       false, true, false, false, false, true},
      {"more_press", PageActionKind::kMorePress, false, false, false},
      {"search_tabs", PageActionKind::kSearchTabs, false, false, false, false,
       false, true, false, false, false, true},
      {"search_tabs_press", PageActionKind::kSearchTabsPress, false, false,
       false, false, false, true, false, false, false, true},
      {"toggle_sidebar", PageActionKind::kToggleSidebar, false, false, false},
      {"icon_picker", PageActionKind::kIconPicker, false, false, false, true,
       false, true, false, false, false, true},
      {"theme_picker", PageActionKind::kThemePicker, false, false, false, true,
       false, true, false, false, false, true},
      {"pin_click", PageActionKind::kPinClick, false, false, false, false,
       false, false, false, false, true},
      {"pin_return", PageActionKind::kPinReturn, false, false, false, false,
       false, false, false, false, true},
      {"pin_close", PageActionKind::kPinClose, false, false, false, false,
       false, false, false, false, true},
      {"pin_menu", PageActionKind::kPinMenu, false, false, false, false, false,
       true, false, false, true},
      {"pin_icon_picker", PageActionKind::kPinIconPicker, false, false, false,
       false, false, true, false, false, true, true},
      {"pin_move", PageActionKind::kPinMove, false, false, false, false, false,
       false, false, false, true},
      {"bm_click", PageActionKind::kBmClick, false, false, false, false, false,
       false, false, false, true},
      {"bm_root_toggle", PageActionKind::kBmRootToggle, false, false, false},
      {"bm_menu", PageActionKind::kBmMenu, false, false, false, false, false,
       true, false, false, true},
      {"bm_rename", PageActionKind::kBmRename, false, false, true, false, false,
       false, false, false, true},
      {"bm_edit_end", PageActionKind::kBmEditEnd, false, false, false},
      {"group_overview_close", PageActionKind::kGroupOverviewClose, false,
       false, false},
      {"space_profile_menu", PageActionKind::kSpaceProfileMenu, false, false,
       false, false, false, true},
      {"space_profile_create", PageActionKind::kSpaceProfileCreate, false,
       false, true},
      {"extensions_menu", PageActionKind::kExtensionsMenu, false, false, false,
       false, false, true, false, false, false, true},
      {"extensions_press", PageActionKind::kExtensionsPress, false, false,
       false},
      {"extension_action", PageActionKind::kExtensionAction, false, false,
       false, false, false, true, false, false, false, true},
      {"extension_context", PageActionKind::kExtensionContext, false, false,
       false, false, false, true},
      {"extensions_button", PageActionKind::kExtensionsButton, false, false,
       false, false, false, true, false, false, false, true},
      {"notification_accept", PageActionKind::kNotificationAccept, false, false,
       false, false, false, false, false, false, true},
      {"notification_reject", PageActionKind::kNotificationReject, false, false,
       false, false, false, false, false, false, true},
      {"notification_previous", PageActionKind::kNotificationPrevious, false,
       false, false},
      {"notification_next", PageActionKind::kNotificationNext, false, false,
       false},
      {"notification_hide", PageActionKind::kNotificationHide, false, false,
       false},
      {"notification_show", PageActionKind::kNotificationShow, false, false,
       false},
      {"notification_menu", PageActionKind::kNotificationMenu, false, false,
       false, false, false, true},
      {"downloads_button", PageActionKind::kDownloadsButton, false, false,
       false, false, false, true, false, false, false, true},
      {"downloads_button_press", PageActionKind::kDownloadsButtonPress, false,
       false, false},
      {"feedback_button", PageActionKind::kFeedbackButton, false, false, false},
      {"profile_menu", PageActionKind::kProfileMenu, false, false, false, false,
       false, true, false, false, false, true},
      {"space_card", PageActionKind::kSpaceCard, false, false, false, false,
       false, true},
      {"space_card_hide", PageActionKind::kSpaceCardHide, false, false, false},
  };
  TopLevel top;
  if (!action || !ReadTopLevel(json, &top) || !top.version_valid ||
      top.version != kProtocolVersion || !top.has_type) {
    return false;
  }
  for (const Type& type : kTypes) {
    if (top.type != type.name) {
      continue;
    }
    if ((type.needs_id && !top.id_valid) ||
        (type.needs_muted && !top.muted_valid) ||
        (type.needs_text && !top.text_valid) ||
        (type.needs_space_id &&
         (!top.space_id_valid || top.space_id.empty())) ||
        (type.needs_create &&
         !(top.create_valid[0] && top.create_valid[1] && top.create_valid[2] &&
           top.create_valid[3] && top.create_valid[4])) ||
        (type.needs_xy && !(top.rect_valid[0] && top.rect_valid[1])) ||
        (type.needs_icon && (!top.create_valid[1] || top.create[1].empty())) ||
        (type.needs_theme && (!top.create_valid[2] || top.create[2].empty())) ||
        (type.needs_width && !top.rect_valid[2]) ||
        ((type.kind == PageActionKind::kDownloads ||
          type.kind == PageActionKind::kDownloadsButton ||
          type.kind == PageActionKind::kExtensionsMenu ||
          type.kind == PageActionKind::kIconPicker ||
          type.kind == PageActionKind::kThemePicker ||
          type.kind == PageActionKind::kPinIconPicker) &&
         !(top.rect_valid[3] && top.view_valid[0] && top.view_valid[1])) ||
        (type.needs_guid && !Guid(top))) {
      return false;
    }
    const auto extension = top.strings.find("extension");
    const bool icon_press = type.kind == PageActionKind::kExtensionAction ||
                            type.kind == PageActionKind::kExtensionContext;
    if ((icon_press &&
         (extension == top.strings.end() || extension->second.empty())) ||
        (type.kind == PageActionKind::kExtensionAction &&
         !(top.rect_valid[3] && top.menu_valid[0] && top.menu_valid[1])) ||
        (type.kind == PageActionKind::kExtensionsButton &&
         !top.rect_valid[3]) ||
        ((type.kind == PageActionKind::kAppMenu ||
          type.kind == PageActionKind::kSiteMenu ||
          type.kind == PageActionKind::kProfileMenu ||
          type.kind == PageActionKind::kSearchTabs ||
          type.kind == PageActionKind::kSearchTabsPress) &&
         !top.rect_valid[3]) ||
        (type.kind == PageActionKind::kGroupCollapse &&
         !top.bools.count("collapsed")) ||
        (type.kind == PageActionKind::kSpaceCard && !SpaceCard(top)) ||
        (type.kind == PageActionKind::kTabMove && !top.before_valid) ||
        (type.kind == PageActionKind::kPinMove &&
         !top.strings.count("before_guid")) ||
        // A double click is decided on its keys: none may be missing.
        (type.kind == PageActionKind::kTabDoubleClick &&
         (!top.bools.count("ctrl") || !top.bools.count("shift") ||
          !top.bools.count("alt") || !top.bools.count("meta")))) {
      return false;
    }
    PageAction result;
    result.kind = type.kind;
    result.id = type.needs_id ? top.id : 0;
    result.muted = type.needs_muted && top.muted;
    if (type.kind == PageActionKind::kTabMove) {
      result.before = top.before;
    }
    if (type.kind == PageActionKind::kPinMove) {
      result.before_guid = top.strings.at("before_guid");
    }
    if (type.kind == PageActionKind::kTabDoubleClick) {
      result.ctrl = top.bools.at("ctrl");
      result.shift = top.bools.at("shift");
      result.alt = top.bools.at("alt");
      result.meta = top.bools.at("meta");
    }
    if (type.needs_text) {
      result.text = top.text;
    }
    if (type.needs_space_id) {
      result.space_id = top.space_id;
    }
    if (type.needs_xy) {
      result.x = top.rect[0];
      result.y = top.rect[1];
    }
    if (type.needs_width) {
      result.width = top.rect[2];
    }
    if (type.kind == PageActionKind::kGroupCollapse) {
      result.collapsed = top.bools.at("collapsed");
    }
    if (type.kind == PageActionKind::kSpaceCard) {
      result.name = top.create[0];
      result.profile = top.create[4];
      result.index = top.index;
      result.accent = top.strings.at("accent");
      result.dark = top.bools.at("dark");
    }
    if (type.kind == PageActionKind::kMorePress ||
        type.kind == PageActionKind::kSearchTabsPress ||
        type.kind == PageActionKind::kExtensionsPress ||
        type.kind == PageActionKind::kDownloadsButtonPress) {
      const auto left = top.bools.find("left");
      result.left = left != top.bools.end() && left->second;
    }
    if (icon_press) {
      result.extension = extension->second;
    }
    if (type.kind == PageActionKind::kExtensionAction) {
      result.height = top.rect[3];
      result.menu_x = top.menu[0];
      result.menu_y = top.menu[1];
    }
    if (type.kind == PageActionKind::kExtensionsButton ||
        type.kind == PageActionKind::kAppMenu ||
        type.kind == PageActionKind::kSiteMenu ||
        type.kind == PageActionKind::kProfileMenu ||
        type.kind == PageActionKind::kSearchTabs ||
        type.kind == PageActionKind::kSearchTabsPress) {
      result.height = top.rect[3];
    }
    if (type.kind == PageActionKind::kAppMenu) {
      const auto right = top.bools.find("right");
      result.right = right != top.bools.end() && right->second;
    }
    if (type.kind == PageActionKind::kDownloads) {
      const auto footer = top.bools.find("footer");
      result.footer = footer != top.bools.end() && footer->second;
    }
    if (type.kind == PageActionKind::kDownloads ||
        type.kind == PageActionKind::kDownloadsButton ||
        type.kind == PageActionKind::kExtensionsMenu ||
        type.kind == PageActionKind::kIconPicker ||
        type.kind == PageActionKind::kThemePicker ||
        type.kind == PageActionKind::kPinIconPicker) {
      result.height = top.rect[3];
      result.view_width = top.view[0];
      result.view_height = top.view[1];
    }
    if (type.needs_icon) {
      result.icon = top.create[1];
    }
    if (type.needs_theme) {
      result.theme = top.create[2];
    }
    if (type.needs_guid) {
      result.guid = *Guid(top);
    }
    if (type.needs_create) {
      result.name = top.create[0];
      result.icon = top.create[1];
      result.theme = top.create[2];
      result.color = top.create[3];
      result.profile = top.create[4];
    }
    *action = result;
    return true;
  }
  return false;
}

namespace {

const char* GroupColorName(phi_framework::TabGroupColor color) {
  switch (color) {
    case phi_framework::TabGroupColor::kGrey:
      return "grey";
    case phi_framework::TabGroupColor::kBlue:
      return "blue";
    case phi_framework::TabGroupColor::kRed:
      return "red";
    case phi_framework::TabGroupColor::kYellow:
      return "yellow";
    case phi_framework::TabGroupColor::kGreen:
      return "green";
    case phi_framework::TabGroupColor::kPink:
      return "pink";
    case phi_framework::TabGroupColor::kPurple:
      return "purple";
    case phi_framework::TabGroupColor::kCyan:
      return "cyan";
    case phi_framework::TabGroupColor::kOrange:
      return "orange";
  }
  return "grey";  // An unknown value reads as grey (Mac GroupColor.swift).
}

// A tab's agent mark: the member only while an agent drives
// the tab; a row, cell or pane without it leaves it out.
void SetAgentMark(bool agent, base::DictValue* dict) {
  if (agent) {
    dict->Set("agent", true);
  }
}

base::DictValue TabsSlice(const std::vector<TabItem>& tabs,
                          const std::vector<TabGroup>& groups,
                          const std::vector<TabSplit>& splits,
                          const std::string& overview) {
  base::ListValue items;
  for (const TabItem& tab : tabs) {
    base::DictValue item;
    item.Set("id", tab.id);
    item.Set("title", tab.title);
    item.Set("url", tab.url);
    item.Set("visible_url", tab.visible_url);
    item.Set("active", tab.active);
    item.Set("loading", tab.loading);
    item.Set("unloaded", tab.unloaded);
    item.Set("audible", tab.audible);
    item.Set("muted", tab.muted);
    item.Set("favicon", JsonNumber(tab.favicon));
    if (!tab.group_id.empty()) {
      item.Set("group", tab.group_id);
    }
    if (!tab.split_id.empty()) {
      item.Set("split", tab.split_id);
    }
    SetAgentMark(tab.agent, &item);
    items.Append(std::move(item));
  }
  base::DictValue slice;
  slice.Set("items", std::move(items));
  if (!groups.empty()) {
    base::ListValue list;
    for (const TabGroup& group : groups) {
      list.Append(base::DictValue()
                      .Set("id", group.id)
                      .Set("title", group.title)
                      .Set("color", GroupColorName(group.color))
                      .Set("collapsed", group.collapsed));
    }
    slice.Set("groups", std::move(list));
  }
  if (!splits.empty()) {
    base::ListValue list;
    for (const TabSplit& split : splits) {
      base::ListValue panes;
      for (const int32_t pane : split.tabs) {
        panes.Append(pane);
      }
      list.Append(
          base::DictValue()
              .Set("id", split.id)
              .Set("layout", split.horizontal ? "horizontal" : "vertical")
              .Set("tabs", std::move(panes)));
    }
    slice.Set("splits", std::move(list));
  }
  if (!overview.empty()) {
    slice.Set("overview", overview);
  }
  return slice;
}

namespace {

// A cell's members.
base::DictValue PinCellDict(const PinCell& cell) {
  base::DictValue dict;
  dict.Set("guid", cell.record.guid);
  // The record's title wins whenever it is not empty, open or not (Mac's
  // storedTitle, Tab.swift:231, :525-531, :1080); else the open page's.
  dict.Set("title", cell.record.title.empty() && cell.tab != 0
                        ? cell.tab_title
                        : cell.record.title);
  dict.Set("url", cell.Url());
  dict.Set("icon", cell.record.icon);
  dict.Set("tab", cell.tab);
  dict.Set("active", cell.active);
  dict.Set("unloaded", cell.unloaded);
  dict.Set("favicon", JsonNumber(cell.favicon));
  dict.Set("stored", JsonNumber(cell.stored));
  SetAgentMark(cell.agent, &dict);
  return dict;
}

}  // namespace

base::DictValue PinnedSlice(const std::vector<PinCell>& cells) {
  base::ListValue items;
  for (const PinCell& cell : cells) {
    // A pinned split is one item, at its first record's place: the first
    // pane shown, the others in `panes`.
    const std::vector<PinCell> unit = PinnedUnit(cells, cell);
    if (!unit.empty() && unit[0].record.guid != cell.record.guid) {
      continue;
    }
    const std::vector<PinCell> shown = InShownOrder(unit);
    base::DictValue item = PinCellDict(shown.empty() ? cell : shown[0]);
    if (!shown.empty()) {
      base::ListValue panes;
      for (size_t i = 1; i < shown.size(); ++i) {
        panes.Append(PinCellDict(shown[i]));
      }
      item.Set("panes", std::move(panes));
    }
    items.Append(std::move(item));
  }
  return base::DictValue().Set("items", std::move(items));
}

base::DictValue BookmarksSlice(const BookmarkSection& section) {
  base::ListValue items;
  for (const BookmarkRow& row : section.rows) {
    base::DictValue item;
    item.Set("guid", row.node.guid);
    item.Set("title", row.node.title);
    item.Set("url", row.node.url);
    item.Set("folder", row.node.folder);
    item.Set("level", row.level);
    item.Set("expanded", row.expanded);
    item.Set("tab", row.tab);
    item.Set("active", row.active);
    item.Set("unloaded", row.unloaded);
    item.Set("audible", row.audible);
    item.Set("muted", row.muted);
    item.Set("favicon", JsonNumber(row.favicon));
    item.Set("stored", JsonNumber(row.stored));
    SetAgentMark(row.agent, &item);
    // A split bookmark: the panes after the first, each
    // with its icon's revision (/pinfavicon/<guid>~<slot>/<rev>.png), and
    // its tab's state while the split is bound.
    if (!row.node.panes.empty()) {
      base::ListValue panes;
      for (size_t p = 0; p < row.node.panes.size(); ++p) {
        base::DictValue pane;
        pane.Set("url", row.node.panes[p].url);
        pane.Set("title", row.node.panes[p].title);
        const uint32_t stored =
            p < row.pane_stored.size() ? row.pane_stored[p] : 0;
        pane.Set("stored", JsonNumber(stored));
        // Its tab while the split is bound.
        if (p < row.pane_tabs.size()) {
          const BookmarkPaneTab& tab = row.pane_tabs[p];
          pane.Set("tab", tab.tab);
          pane.Set("favicon", JsonNumber(tab.favicon));
          pane.Set("unloaded", tab.unloaded);
          pane.Set("audible", tab.audible);
          pane.Set("muted", tab.muted);
          SetAgentMark(tab.agent, &pane);
        }
        panes.Append(std::move(pane));
      }
      item.Set("panes", std::move(panes));
    }
    items.Append(std::move(item));
  }
  return base::DictValue()
      .Set("shown", section.shown)
      .Set("title", section.title)
      .Set("expanded", section.expanded)
      .Set("items", std::move(items));
}

base::DictValue NavSlice(const NavState& nav) {
  return base::DictValue()
      .Set("url", nav.url)
      .Set("copy_url", nav.copy_url)
      .Set("title", nav.title)
      .Set("not_secure", nav.not_secure)
      .Set("can_go_back", nav.can_go_back)
      .Set("can_go_forward", nav.can_go_forward)
      .Set("loading", nav.loading)
      .Set("reader", nav.reader)
      .Set("page_color", nav.page_color)
      .Set("progress", nav.progress);
}

}  // namespace

std::string TabGroupColorName(phi_framework::TabGroupColor color) {
  return GroupColorName(color);
}

namespace {

base::DictValue SpacesSlice(const ShellState& state) {
  base::ListValue items;
  for (const SpaceInfo& space : state.spaces) {
    base::DictValue item;
    item.Set("id", space.id);
    item.Set("name", space.name);
    item.Set("color", space.color);
    item.Set("icon", space.icon);
    item.Set("theme", space.theme);
    item.Set("profile", space.profile_name);
    item.Set("profile_id", space.profile_id);
    if (IsIncognitoSpaceId(space.id)) {
      item.Set("kind", "incognito");
    } else if (IsAgentSpaceId(space.id)) {
      item.Set("kind", "agent");
    }
    if (!space.badge.empty()) {
      item.Set("badge", space.badge);
    }
    if (!space.agent_image.empty()) {
      item.Set("agent_image", space.agent_image);
    }
    items.Append(std::move(item));
  }
  base::ListValue profiles;
  for (const ProfileInfo& profile : state.profiles) {
    profiles.Append(
        base::DictValue().Set("id", profile.id).Set("name", profile.name));
  }
  return base::DictValue()
      .Set("items", std::move(items))
      .Set("current", state.current_space)
      .Set("profiles", std::move(profiles));
}

}  // namespace

namespace {

// The names of the caption buttons the page knows.
bool IsCaptionButton(std::string_view name) {
  return name == "minimize" || name == "maximize" || name == "close";
}

// One side of the layout: the known names, each once over both sides.
void ReadSide(std::string_view side,
              std::vector<std::string>* out,
              std::vector<std::string>* seen) {
  while (!side.empty()) {
    const size_t comma = side.find(',');
    const std::string_view name = side.substr(0, comma);
    side = comma == std::string_view::npos ? std::string_view()
                                           : side.substr(comma + 1);
    if (!IsCaptionButton(name) ||
        std::find(seen->begin(), seen->end(), name) != seen->end()) {
      continue;
    }
    seen->emplace_back(name);
    out->emplace_back(name);
  }
}

base::ListValue NamesArray(const std::vector<std::string>& names) {
  base::ListValue list;
  for (const std::string& name : names) {
    list.Append(name);
  }
  return list;
}

base::DictValue FrameSlice(const WindowFrame& frame) {
  return base::DictValue()
      .Set("maximized", frame.maximized)
      .Set("fullscreen", frame.fullscreen)
      .Set("active", frame.active)
      .Set("tiled", frame.tiled)
      .Set("system", frame.system)
      .Set("leading", NamesArray(frame.leading))
      .Set("trailing", NamesArray(frame.trailing));
}

base::ListValue ExtensionItemsList(const std::vector<ExtensionItem>& items) {
  base::ListValue list;
  for (const ExtensionItem& item : items) {
    list.Append(base::DictValue()
                    .Set("id", item.id)
                    .Set("name", item.name)
                    .Set("pinned", item.pinned)
                    .Set("pinned_index", item.pinned_index)
                    .Set("badge_text", item.badge_text)
                    .Set("badge_background", item.badge_background)
                    .Set("badge_text_color", item.badge_text_color)
                    .Set("visible", item.visible)
                    .Set("enabled", item.enabled)
                    .Set("grayscale", item.grayscale)
                    .Set("icon", item.icon));
  }
  return list;
}

}  // namespace

std::string ExtensionItemsJson(const std::vector<ExtensionItem>& items) {
  return WriteJson(ExtensionItemsList(items));
}

WindowFrame MakeWindowFrame(uint32_t state, std::string_view layout) {
  WindowFrame frame;
  frame.maximized = (state & phi_framework::kShellFrameMaximized) != 0;
  frame.fullscreen = (state & phi_framework::kShellFrameFullscreen) != 0;
  frame.active = (state & phi_framework::kShellFrameActive) != 0;
  frame.tiled = (state & phi_framework::kShellFrameTiled) != 0;
  frame.system = (state & phi_framework::kShellFrameSystem) != 0;
  const size_t colon = layout.find(':');
  std::vector<std::string> seen;
  ReadSide(layout.substr(0, colon), &frame.leading, &seen);
  if (colon != std::string_view::npos) {
    ReadSide(layout.substr(colon + 1), &frame.trailing, &seen);
  }
  return frame;
}

std::string MakeStateMessage(const ShellState& state, StateSlices slices) {
  base::DictValue body;
  const bool all = slices == StateSlices::kAll;
  if (all) {
    body.Set("versions",
             base::DictValue()
                 .Set("framework_abi", JsonNumber(state.framework_abi))
                 .Set("shell_abi", JsonNumber(state.shell_abi)));
    if (state.mode == WindowMode::kIncognito) {
      body.Set("window", base::DictValue().Set("mode", "incognito"));
    }
  }
  if (all || slices == StateSlices::kSidebar) {
    // "min_width" only when it is more than Mac's 193 (protocol/README.md).
    const int32_t min_width = SidebarMinWidth(state);
    base::DictValue sidebar;
    sidebar.Set("width", SidebarWidthShown(state));
    if (state.sidebar_hidden) {
      sidebar.Set("hidden", true);
    }
    if (min_width > kMinSidebarWidth) {
      sidebar.Set("min_width", min_width);
    }
    body.Set("sidebar", std::move(sidebar));
  }
  if (all || slices == StateSlices::kPlaceholder) {
    body.Set("placeholder",
             base::DictValue().Set("active", state.placeholder_active));
  }
  if ((all && state.content_fullscreen) ||
      slices == StateSlices::kContentFullscreen) {
    body.Set("content_fullscreen",
             base::DictValue().Set("active", state.content_fullscreen));
  }
  if ((all && state.has_tabs) || slices == StateSlices::kTabs ||
      slices == StateSlices::kTabsAndNav) {
    body.Set("tabs", TabsSlice(state.tabs, state.groups, state.splits,
                               state.overview_group));
  }
  if ((all && state.has_tabs) || slices == StateSlices::kNav ||
      slices == StateSlices::kTabsAndNav) {
    body.Set("nav", NavSlice(state.nav));
  }
  if ((all && state.has_pinned) || slices == StateSlices::kPinned) {
    body.Set("pinned", PinnedSlice(state.pinned));
  }
  if ((all && state.has_bookmarks) || slices == StateSlices::kBookmarks) {
    body.Set("bookmarks", BookmarksSlice(state.bookmarks));
  }
  if ((all && state.has_spaces) || slices == StateSlices::kSpaces) {
    body.Set("spaces", SpacesSlice(state));
  }
  if ((all && state.has_frame) || slices == StateSlices::kFrame) {
    body.Set("frame", FrameSlice(state.frame));
  }
  if ((all && state.has_footer_buttons) ||
      slices == StateSlices::kFooterButtons) {
    const FooterButtons& buttons = state.footer_buttons;
    body.Set("footer_buttons",
             base::DictValue()
                 .Set("profile", buttons.profile)
                 .Set("downloads", buttons.downloads)
                 .Set("feedback", buttons.feedback)
                 .Set("account", buttons.signed_in ? "signed_in" : "guest")
                 .Set("avatar", buttons.avatar));
  }
  if ((all && state.has_tab_indicators) ||
      slices == StateSlices::kTabIndicators) {
    body.Set("tab_indicators",
             base::DictValue()
                 .Set("open", state.tab_indicators.open)
                 .Set("unloaded", state.tab_indicators.unloaded));
  }
  if ((all && state.has_new_tabs_at_top) ||
      slices == StateSlices::kNewTabsAtTop) {
    body.Set("new_tabs_at_top", state.new_tabs_at_top);
  }
  if ((all && state.has_layout_mode) || slices == StateSlices::kLayoutMode) {
    body.Set("layout_mode", LayoutModeName(state.layout_mode));
  }
  // The full state names "always_show_url_path" only while it is on.
  if ((all && state.has_always_show_url_path && state.always_show_url_path) ||
      (slices == StateSlices::kAlwaysShowUrlPath &&
       state.has_always_show_url_path)) {
    body.Set("always_show_url_path", state.always_show_url_path);
  }
  if ((all && state.has_download_indicator) ||
      slices == StateSlices::kDownloadIndicator) {
    const DownloadIndicatorView& view = state.download_indicator;
    body.Set("download_indicator",
             base::DictValue()
                 .Set("active", view.active)
                 .Set("permille", view.permille)
                 .Set("started", JsonNumber(view.started)));
  }
  if ((all && state.has_agent_notifications) ||
      slices == StateSlices::kAgentNotifications) {
    base::ListValue cards;
    for (const AgentNotificationsView::Card& card :
         state.agent_notifications.cards) {
      cards.Append(base::DictValue()
                       .Set("id", card.id)
                       .Set("title", card.title)
                       .Set("message", card.message)
                       .Set("button", card.button));
    }
    body.Set("agent_notifications",
             base::DictValue()
                 .Set("cards", std::move(cards))
                 .Set("current", JsonNumber(state.agent_notifications.current))
                 .Set("shown", state.agent_notifications.shown));
  }
  if ((all && state.has_extensions) || slices == StateSlices::kExtensions) {
    body.Set("extensions", base::DictValue().Set(
                               "items", ExtensionItemsList(state.extensions)));
  }
  return WriteJson(base::DictValue()
                       .Set("v", kProtocolVersion)
                       .Set("type", "state")
                       .Set("state", std::move(body)));
}

std::string MakeFocusAddressBarMessage() {
  return WriteJson(PageMessage("focus_address_bar"));
}

std::string MakeCopyUrlMessage(const std::string& text) {
  return WriteJson(PageMessage("copy_url").Set("text", text));
}

std::string MakeAddressPanelStateMessage(bool open) {
  return WriteJson(PageMessage("address_panel_state").Set("open", open));
}

std::string MakeAddressPanelClosedByPressMessage() {
  return WriteJson(PageMessage("address_panel_closed_by_press"));
}

std::string MakeExtensionsPopupMessage(bool open) {
  return WriteJson(PageMessage("extensions_popup").Set("open", open));
}

std::string MakeSiteMenuOpenMessage(bool open) {
  return WriteJson(PageMessage("site_menu_open").Set("open", open));
}

std::string MakeOverlayOpenMessage(bool open) {
  return WriteJson(PageMessage("overlay_open").Set("open", open));
}

std::string MakePointerZoneMessage(int32_t zone) {
  const char* name = "elsewhere";
  switch (zone) {
    case phi_framework::kShellPointerLeftEdge:
      name = "left_edge";
      break;
    case phi_framework::kShellPointerBesideCover:
      name = "beside_cover";
      break;
    case phi_framework::kShellPointerPastLeft:
      name = "past_left";
      break;
    default:
      break;
  }
  return WriteJson(PageMessage("pointer_zone").Set("zone", name));
}

std::string MakeOpenDownloadsMessage() {
  return WriteJson(PageMessage("open_downloads"));
}

std::string MakeOpenIconPickerMessage() {
  return WriteJson(PageMessage("open_icon_picker"));
}

std::string MakeIconPickerStateMessage(bool open) {
  return WriteJson(PageMessage("icon_picker_state").Set("open", open));
}

std::string MakeOpenThemePickerMessage() {
  return WriteJson(PageMessage("open_theme_picker"));
}

std::string MakeOpenCreateFormMessage() {
  return WriteJson(PageMessage("open_create_form"));
}

std::string MakeOpenPinIconPickerMessage(const std::string& guid) {
  return WriteJson(PageMessage("open_pin_icon_picker").Set("guid", guid));
}

std::string MakePinIconPickerStateMessage(const std::string& guid, bool open) {
  return WriteJson(
      PageMessage("pin_icon_picker_state").Set("open", open).Set("guid", guid));
}

std::string MakeBookmarkEditMessage(const std::string& guid) {
  return WriteJson(PageMessage("bookmark_edit").Set("guid", guid));
}

std::string MakeSpaceCreateResultMessage(bool ok) {
  return WriteJson(PageMessage("space_create_result").Set("ok", ok));
}

std::string MakeSpaceProfileMessage(const std::string& profile_id) {
  return WriteJson(PageMessage("space_profile").Set("profile", profile_id));
}

std::string MakeOpenProfileDialogMessage() {
  return WriteJson(PageMessage("open_profile_dialog"));
}

}  // namespace phi_client
