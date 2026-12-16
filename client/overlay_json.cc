// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/overlay_json.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/json_write.h"
#include "client/overlay_content.h"
#include "client/overlay_port.h"
#include "client/shell_json.h"

namespace phi_client {

namespace {

// A member that is left out when it is empty.
void SetUnlessEmpty(const char* key,
                    const std::string& value,
                    base::DictValue* dict) {
  if (!value.empty()) {
    dict->Set(key, value);
  }
}

// Submenus nest, to the depth of the menu's.
base::ListValue Items(const std::vector<MenuItem>& items) {
  base::ListValue list;
  for (const MenuItem& item : items) {
    base::DictValue entry;
    if (item.separator) {
      entry.Set("separator", true);
      list.Append(std::move(entry));
      continue;
    }
    entry.Set("id", item.id);
    entry.Set("label", item.label);
    SetUnlessEmpty("icon", item.icon, &entry);
    SetUnlessEmpty("agent_image", item.agent_image, &entry);
    SetUnlessEmpty("detail", item.detail, &entry);
    SetUnlessEmpty("shortcut", item.shortcut, &entry);
    SetUnlessEmpty("copy", item.copy, &entry);
    SetUnlessEmpty("page_url", item.page_url, &entry);
    SetUnlessEmpty("swatch", item.swatch, &entry);
    SetUnlessEmpty("tooltip", item.tooltip, &entry);
    if (!item.enabled) {
      entry.Set("enabled", false);
    }
    if (item.checked) {
      entry.Set("checked", true);
    }
    if (item.critical) {
      entry.Set("critical", true);
    }
    if (!item.submenu.empty()) {
      entry.Set("items", Items(item.submenu));
    }
    list.Append(std::move(entry));
  }
  return list;
}

// The members every message has, and those one about an item has.
base::DictValue Message(const char* type) {
  return base::DictValue().Set("v", 1).Set("type", type);
}

base::DictValue Head(const char* type, uint32_t id) {
  return Message(type).Set("id", JsonNumber(id));
}

base::DictValue Open(uint32_t id, const char* kind) {
  return Head("open", id).Set("kind", kind);
}

// A box as {x, y, width, height}.
base::DictValue RectDict(const OverlayRect& rect) {
  return base::DictValue()
      .Set("x", rect.x)
      .Set("y", rect.y)
      .Set("width", rect.width)
      .Set("height", rect.height);
}

// The open message of an item that lies over `area`.
base::DictValue OpenOver(uint32_t id,
                         const char* kind,
                         const OverlayRect& area) {
  base::DictValue message = Open(id, kind);
  message.Merge(RectDict(area));
  return message;
}

}  // namespace

size_t CountJsonArrayItems(std::string_view json) {
  const std::optional<base::ListValue> list = base::JSONReader::ReadList(
      json, base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS);
  return list ? list->size() : 0;
}

std::string MakeOverlayOpenMenu(uint32_t id,
                                const MenuSpec& menu,
                                uint32_t over) {
  base::DictValue message = Open(id, "menu")
                                .Set("x", menu.x)
                                .Set("y", menu.y)
                                .Set("items", Items(menu.items));
  if (over != 0) {
    message.Set("over", JsonNumber(over));
  }
  return WriteJson(message);
}

std::string MakeOverlayOpenDialog(uint32_t id, const DialogSpec& dialog) {
  base::ListValue buttons;
  for (const DialogButton& button : dialog.buttons) {
    base::DictValue entry =
        base::DictValue().Set("id", button.id).Set("label", button.label);
    if (button.is_default) {
      entry.Set("default", true);
    }
    if (button.destructive) {
      entry.Set("destructive", true);
    }
    buttons.Append(std::move(entry));
  }
  base::DictValue message = Open(id, "dialog")
                                .Set("title", dialog.title)
                                .Set("body", dialog.body)
                                .Set("buttons", std::move(buttons));
  if (dialog.theme) {
    message.Set("theme", *dialog.theme);
  }
  if (dialog.field) {
    base::DictValue field = base::DictValue()
                                .Set("value", dialog.field->value)
                                .Set("select_all", dialog.field->select_all);
    SetUnlessEmpty("placeholder", dialog.field->placeholder, &field);
    message.Set("field", std::move(field));
  }
  if (dialog.checkbox) {
    message.Set("checkbox",
                base::DictValue().Set("label", dialog.checkbox->label));
  }
  return WriteJson(message);
}

std::string MakeOverlayOpenEditor(uint32_t id, const EditorSpec& editor) {
  base::ListValue panes;
  for (const EditorPane& pane : editor.panes) {
    panes.Append(base::DictValue()
                     .Set("name", pane.name)
                     .Set("url", pane.url)
                     .Set("name_label", pane.name_label)
                     .Set("url_label", pane.url_label)
                     .Set("name_placeholder", pane.name_placeholder)
                     .Set("url_placeholder", pane.url_placeholder)
                     .Set("name_required", pane.name_required)
                     .Set("url_required", pane.url_required));
  }
  base::DictValue message = Open(id, "editor")
                                .Set("icon_url", editor.icon_url)
                                .Set("title", editor.title)
                                .Set("subtitle", editor.subtitle)
                                .Set("panes", std::move(panes))
                                .Set("cancel", editor.cancel)
                                .Set("save", editor.save);
  if (!editor.folders.empty()) {
    base::ListValue folders;
    for (const EditorFolder& folder : editor.folders) {
      folders.Append(base::DictValue()
                         .Set("id", folder.id)
                         .Set("text", folder.text)
                         .Set("depth", folder.depth));
    }
    message.Set("folder_label", editor.folder_label);
    message.Set("folders", std::move(folders));
    message.Set("folder", editor.folder);
    if (editor.new_folder) {
      const EditorNewFolder& page = *editor.new_folder;
      message.Set("new_folder", base::DictValue()
                                    .Set("entry", page.entry)
                                    .Set("title", page.title)
                                    .Set("subtitle", page.subtitle)
                                    .Set("label", page.label)
                                    .Set("placeholder", page.placeholder));
    }
  }
  return WriteJson(message);
}

std::string MakeOverlayOpenInput(uint32_t id, const InputPanelSpec& panel) {
  return WriteJson(Open(id, "input")
                       .Set("text", panel.text)
                       .Set("placeholder", panel.placeholder)
                       .Set("x", panel.x)
                       .Set("y", panel.y)
                       .Set("width", panel.width)
                       .Set("keyword_space", panel.keyword_space));
}

std::string MakeOverlayOpenNotice(uint32_t id,
                                  const NoticeSpec& notice,
                                  int x,
                                  int y) {
  base::DictValue message = Open(id, "notice")
                                .Set("text", notice.text)
                                .Set("timeout_ms", notice.timeout_ms)
                                .Set("x", x)
                                .Set("y", y);
  SetUnlessEmpty("action", notice.action, &message);
  return WriteJson(message);
}

std::string MakeOverlayOmniboxResults(uint32_t id, const std::string& json) {
  return WriteJson(Head("omnibox_results", id).Set("json", json));
}

std::string MakeOverlayOpenFog(uint32_t id,
                               const FogSpec& fog,
                               const OverlayRect& area) {
  return WriteJson(OpenOver(id, "fog", area)
                       .Set("theme", fog.theme)
                       .Set("transparent", fog.transparent));
}

std::string MakeOverlayOpenGroupOverview(uint32_t id,
                                         const GroupOverviewSpec& overview,
                                         const OverlayRect& area) {
  base::ListValue cards;
  for (const OverviewCard& card : overview.cards) {
    base::DictValue entry = base::DictValue()
                                .Set("tab", card.tab)
                                .Set("title", card.title)
                                .Set("url", card.url)
                                .Set("favicon", JsonNumber(card.favicon))
                                .Set("picture", JsonNumber(card.picture));
    SetUnlessEmpty("split", card.split, &entry);
    cards.Append(std::move(entry));
  }
  return WriteJson(OpenOver(id, "group_overview", area)
                       .Set("group", overview.group)
                       .Set("name", overview.name)
                       .Set("title", overview.title)
                       .Set("color", overview.color)
                       .Set("cards", std::move(cards)));
}

std::string MakeOverlayOpenAgentPill(uint32_t id,
                                     const AgentPillSpec& pill,
                                     const OverlayRect& area) {
  return WriteJson(OpenOver(id, "agent_pill", area)
                       .Set("name", pill.name)
                       .Set("mark", pill.mark)
                       .Set("caption", pill.caption)
                       .Set("error", pill.error)
                       .Set("user", pill.user)
                       .Set("minimised", pill.minimised));
}

std::string MakeOverlayOpenHandoffCard(uint32_t id,
                                       const HandoffCardSpec& card,
                                       const OverlayRect& area) {
  return WriteJson(OpenOver(id, "handoff_card", area).Set("body", card.body));
}

std::string MakeOverlayOpenSpaceCard(uint32_t id, const SpaceCardSpec& card) {
  return WriteJson(Open(id, "space_card")
                       .Set("x", card.x)
                       .Set("y", card.y)
                       .Set("name", card.name)
                       .Set("profile", card.profile)
                       .Set("index", card.index)
                       .Set("accent", card.accent)
                       .Set("dark", card.dark));
}

std::string MakeOverlayClose(uint32_t id) {
  return WriteJson(Head("close", id));
}

std::string MakeOverlayAgentCursor(double x, double y) {
  return WriteJson(
      Message("agent_cursor").Set("x", JsonFixed3(x)).Set("y", JsonFixed3(y)));
}

std::string MakeOverlayAgentEffect(const AgentEffectSpec& effect) {
  base::DictValue message = Message("agent_effect")
                                .Set("kind", effect.kind)
                                .Set("x", JsonFixed3(effect.x))
                                .Set("y", JsonFixed3(effect.y));
  if (effect.w && effect.h) {
    message.Set("w", JsonFixed3(*effect.w));
    message.Set("h", JsonFixed3(*effect.h));
  }
  if (effect.dy) {
    message.Set("dy", JsonFixed3(*effect.dy));
  }
  return WriteJson(message);
}

std::string MakeOverlayLayout(int x, int y) {
  return WriteJson(Message("layout").Set("x", x).Set("y", y));
}

std::string MakeOverlayShell(int64_t shell,
                             WindowMode mode,
                             bool in_incognito_space) {
  base::DictValue message = Message("shell").Set("shell", JsonNumber(shell));
  if (mode == WindowMode::kIncognito) {
    message.Set("mode", "incognito");
  }
  if (in_incognito_space) {
    message.Set("space", "incognito");
  }
  return WriteJson(message);
}

namespace {

// What the two items that carry the downloads rows share: "kind", "x", "y"
// and the rows as the string "json".
base::DictValue OpenWithRows(uint32_t id,
                             const char* kind,
                             const DownloadsPanelSpec& at) {
  return Open(id, kind).Set("x", at.x).Set("y", at.y).Set("json", at.rows_json);
}

}  // namespace

std::string MakeOverlayOpenDownloads(uint32_t id,
                                     const DownloadsPanelSpec& panel) {
  base::DictValue message = OpenWithRows(id, "downloads", panel);
  message.Set("max_height", panel.max_height);
  if (panel.fill) {
    message.Set("fill", true);
  }
  return WriteJson(message);
}

std::string MakeOverlayOpenToasts(uint32_t id,
                                  const DownloadsPanelSpec& stack) {
  return WriteJson(OpenWithRows(id, "toasts", stack));
}

std::string MakeOverlayOpenExtensions(uint32_t id,
                                      const ExtensionsPanelSpec& panel) {
  base::DictValue message = Open(id, "extensions")
                                .Set("x", panel.x)
                                .Set("y", panel.y)
                                .Set("max_height", panel.max_height)
                                .Set("json", panel.items_json);
  SetUnlessEmpty("site", panel.site, &message);
  SetUnlessEmpty("certificate", panel.certificate, &message);
  SetUnlessEmpty("content_blocking", panel.content_blocking, &message);
  return WriteJson(message);
}

std::string MakeOverlayOpenIconPicker(uint32_t id,
                                      const IconPickerSpec& picker) {
  base::DictValue message = Open(id, "icon_picker")
                                .Set("x", picker.x)
                                .Set("y", picker.y)
                                .Set("selected", picker.selected);
  if (picker.reset) {
    message.Set("reset", true);
  }
  return WriteJson(message);
}

std::string MakeOverlayOpenTabSearch(uint32_t id, const TabSearchSpec& search) {
  base::DictValue message = Open(id, "tab_search")
                                .Set("hint", search.hint)
                                .Set("json", search.entries_json);
  if (search.anchor) {
    // The button it hangs under; absent, the page centres it.
    message.Set("anchor", RectDict(*search.anchor));
  }
  return WriteJson(message);
}

std::string MakeOverlayTabSearchClosed(uint32_t id, const std::string& item) {
  return WriteJson(Head("tab_search_closed", id).Set("item", item));
}

std::string MakeOverlayOpenThemePicker(uint32_t id,
                                       const ThemePickerSpec& picker) {
  return WriteJson(Open(id, "theme_picker")
                       .Set("x", picker.x)
                       .Set("y", picker.y)
                       .Set("selected", picker.selected));
}

std::string MakeOverlayOpenSpaceChooser(uint32_t id,
                                        const SpaceChooserSpec& chooser) {
  base::ListValue items;
  for (const SpaceChooserItem& item : chooser.items) {
    items.Append(base::DictValue()
                     .Set("id", item.id)
                     .Set("name", item.name)
                     .Set("icon", item.icon)
                     .Set("theme", item.theme)
                     .Set("current", item.current));
  }
  return WriteJson(Open(id, "space_chooser")
                       .Set("theme", chooser.theme)
                       .Set("items", std::move(items)));
}

namespace {

base::ListValue Attachments(
    const std::vector<FeedbackAttachmentItem>& attachments) {
  base::ListValue list;
  for (const FeedbackAttachmentItem& item : attachments) {
    list.Append(base::DictValue()
                    .Set("id", item.id)
                    .Set("name", item.name)
                    .Set("image", item.image)
                    .Set("show", item.show));
  }
  return list;
}

}  // namespace

std::string MakeOverlayOpenFeedbackForm(uint32_t id,
                                        const FeedbackFormSpec& form) {
  return WriteJson(Open(id, "feedback")
                       .Set("description", form.description)
                       .Set("url", form.url)
                       .Set("attachments", Attachments(form.attachments)));
}

std::string MakeOverlayFeedbackAttachments(
    uint32_t id,
    const std::vector<FeedbackAttachmentItem>& attachments,
    const std::string& error) {
  return WriteJson(Head("feedback_attachments", id)
                       .Set("attachments", Attachments(attachments))
                       .Set("error", error));
}

std::string MakeOverlayFeedbackState(uint32_t id,
                                     bool submitting,
                                     const std::string& error) {
  return WriteJson(Head("feedback_state", id)
                       .Set("submitting", submitting)
                       .Set("error", error));
}

std::string MakeOverlayExtensionsSite(uint32_t id,
                                      const std::string& site,
                                      const std::string& certificate,
                                      const std::string& content_blocking) {
  return WriteJson(Head("extensions_site", id)
                       .Set("site", site)
                       .Set("certificate", certificate)
                       .Set("content_blocking", content_blocking));
}

std::string MakeOverlayExtensionsList(uint32_t id,
                                      const std::string& items_json) {
  return WriteJson(Head("extensions_list", id).Set("json", items_json));
}

std::string MakeOverlayDownloadsRows(uint32_t id,
                                     const std::string& rows_json) {
  return WriteJson(Head("downloads_rows", id).Set("json", rows_json));
}

}  // namespace phi_client
