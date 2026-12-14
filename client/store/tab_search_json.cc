// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// TabSearchEntriesJson (client/tab_search_ui.h). It sits in client/store
// because it reads the framework's JSON with the core's reader, whose include
// roots only that directory is compiled with.

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/pinned_bookmarks_ui.h"
#include "client/tab_search_ui.h"

namespace phi_client {

namespace {

// A whole number from 1 to the largest int (the framework's ids are
// SessionID values, int32, written as doubles); 0 for anything else.
int PositiveId(const base::Value* value) {
  if (!value || !(value->is_int() || value->is_double())) {
    return 0;
  }
  const double number = value->is_int() ? value->GetInt() : value->GetDouble();
  return number >= 1 && number == std::floor(number) &&
                 number <= std::numeric_limits<int>::max()
             ? static_cast<int>(number)
             : 0;
}

// The string member `key` of `dict`, or `fallback`.
std::string StringOr(const base::DictValue& dict,
                     std::string_view key,
                     std::string_view fallback) {
  const std::string* value = dict.FindString(key);
  return value ? *value : std::string(fallback);
}

}  // namespace

std::string TabSearchEntriesJson(
    std::string_view framework_json,
    TabSearchRuns* runs,
    const std::vector<PinnedBookmarksUi::SearchRow>& sidebar,
    const TabSearchClosable& closable) {
  base::ListValue rows;
  std::optional<base::DictValue> root =
      base::JSONReader::ReadDict(framework_json, base::JSON_PARSE_RFC);
  const base::ListValue* tabs = root ? root->FindList("openTabs") : nullptr;
  if (tabs) {
    for (const base::Value& value : *tabs) {
      const base::DictValue* tab = value.GetIfDict();
      if (!tab) {
        continue;
      }
      // Mac SearchTabsChromiumProvider.swift:71-91: both ids above 0, the
      // rest defaulted.
      const int tab_id = PositiveId(tab->Find("tabId"));
      const int window_id = PositiveId(tab->Find("windowId"));
      if (tab_id == 0 || window_id == 0) {
        continue;
      }
      base::DictValue row;
      row.Set("kind", "open");
      row.Set("tabId", tab_id);
      row.Set("windowId", window_id);
      row.Set("index", tab->FindInt("index").value_or(0));
      row.Set("title", StringOr(*tab, "title", ""));
      row.Set("url", StringOr(*tab, "url", "about:blank"));
      row.Set("active", tab->FindBool("active").value_or(false));
      // Only a row that can be closed says so.
      const bool can_close = closable && closable(window_id, tab_id);
      if (can_close) {
        row.Set("closable", true);
      }
      row.Set("hostWindow", tab->FindBool("hostWindow").value_or(false));
      row.Set("lastActiveText", StringOr(*tab, "lastActiveText", ""));
      rows.Append(std::move(row));
      if (runs) {
        runs->insert_or_assign(std::to_string(tab_id),
                               TabSearchRun{TabSearchRun::Kind::kOpen, tab_id,
                                            "", window_id, can_close});
      }
    }
  }
  const base::ListValue* closed =
      root ? root->FindList("recentlyClosed") : nullptr;
  if (closed) {
    for (const base::Value& value : *closed) {
      const base::DictValue* entry = value.GetIfDict();
      // Mac SearchTabsChromiumProvider.swift:92-109: a session id above 0,
      // the rest defaulted.
      const int session_id = entry ? PositiveId(entry->Find("sessionId")) : 0;
      if (session_id == 0) {
        continue;
      }
      base::DictValue row;
      row.Set("kind", "closed");
      row.Set("sessionId", session_id);
      row.Set("title", StringOr(*entry, "title", ""));
      row.Set("url", StringOr(*entry, "url", ""));
      row.Set("lastActiveText", StringOr(*entry, "lastActiveText", ""));
      rows.Append(std::move(row));
      if (runs) {
        runs->insert_or_assign(
            "closed:" + std::to_string(session_id),
            TabSearchRun{TabSearchRun::Kind::kClosed, session_id, ""});
      }
    }
  }
  // The current Space's pinned tabs and bookmarks, known by their guid.
  for (const PinnedBookmarksUi::SearchRow& item : sidebar) {
    const char* kind = item.bookmark ? "bookmark" : "pin";
    base::DictValue row;
    row.Set("kind", kind);
    row.Set("guid", item.guid);
    row.Set("title", item.title);
    row.Set("url", item.url);
    row.Set("open", item.tab != 0);
    row.Set("active", item.active);
    row.Set("tab", item.tab);
    // An icon revision is an unsigned 32-bit number: exact as a double,
    // written without a fraction (below).
    row.Set("favicon", static_cast<double>(item.favicon));
    row.Set("stored", static_cast<double>(item.stored));
    rows.Append(std::move(row));
    if (runs) {
      runs->insert_or_assign(
          std::string(kind) + ":" + item.guid,
          TabSearchRun{item.bookmark ? TabSearchRun::Kind::kBookmark
                                     : TabSearchRun::Kind::kPin,
                       0, item.guid});
    }
  }
  std::string out;
  base::JSONWriter::WriteWithOptions(
      rows, base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION, &out);
  return out;
}

}  // namespace phi_client
