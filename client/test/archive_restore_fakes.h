// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The fake account, shell and framework of the Archived Tabs restore's tests.
// RestoreTabs acts on `windows` as the framework's
// TabsProxy::RestoreTabs does on its strip, synchronously: each page goes
// before an anchor that follows it, else at the end; a split forms when its
// tabs are two to four and none is in a split yet, else it is skipped while
// its keys are still answered.

#ifndef CLIENT_TEST_ARCHIVE_RESTORE_FAKES_H_
#define CLIENT_TEST_ARCHIVE_RESTORE_FAKES_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/archive_restore.h"
#include "client/auto_archive.h"
#include "client/store/tab_archive_store.h"

namespace phi_client {

class ArchiveRestoreFakePort : public ArchiveRestorePort {
 public:
  // Null when the store is not open, as the port says.
  TabArchiveStore* Store() override {
    return store && store->is_open() ? store : nullptr;
  }
  std::set<std::string> ClosingRecordIds() override { return closing; }
  bool ProfileLoaded(const std::string& profile_id) override {
    return loaded.count(profile_id) > 0;
  }
  std::optional<std::map<std::string, std::string>> SpacesOf(
      const std::string& profile_id) override {
    if (!spaces_known) {
      return std::nullopt;
    }
    std::map<std::string, std::string> out;
    for (const auto& [id, space] : spaces) {
      if (space.first == profile_id) {
        out[id] = space.second;
      }
    }
    return out;
  }
  // `browser_for` names the window each Space's request answers with (0:
  // refused); with `hold_browser` the answer waits in `pending_browser`
  // until AnswerBrowser().
  void RequestBrowser(const std::string& space_id,
                      std::function<void(int64_t)> done) override {
    browser_requests.push_back(space_id);
    if (hold_browser) {
      pending_browser.push_back(std::move(done));
      return;
    }
    const auto it = browser_for.find(space_id);
    done(it == browser_for.end() ? 0 : it->second);
  }
  // Answers the oldest held request with `window`.
  void AnswerBrowser(int64_t window) {
    std::function<void(int64_t)> done = std::move(pending_browser.front());
    pending_browser.erase(pending_browser.begin());
    done(window);
  }
  std::optional<AutoArchiveWindow> LiveWindow(int64_t window) override {
    const auto it = windows.find(window);
    if (it == windows.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  int32_t NewTabAnchor(int64_t window) override {
    if (!new_tabs_at_top || !windows.count(window) ||
        windows[window].tabs.empty()) {
      return 0;
    }
    return windows[window].tabs.front().id;
  }
  std::string RestoreTabs(int64_t window,
                          const std::string& order_json,
                          const std::string& groups_json,
                          const std::string& splits_json) override {
    restores.push_back({window, order_json, groups_json, splits_json});
    std::string answer = Emulate(window, order_json, splits_json);
    if (on_restore) {
      on_restore();
    }
    return answer;
  }
  bool CloseTab(int64_t window, int32_t tab) override {
    closes.emplace_back(window, tab);
    if (windows.count(window)) {
      std::vector<AutoArchiveTab>& tabs = windows[window].tabs;
      tabs.erase(std::remove_if(
                     tabs.begin(), tabs.end(),
                     [tab](const AutoArchiveTab& t) { return t.id == tab; }),
                 tabs.end());
      for (AutoArchiveSplit& split : windows[window].splits) {
        split.tabs.erase(std::remove(split.tabs.begin(), split.tabs.end(), tab),
                         split.tabs.end());
      }
    }
    return true;
  }
  bool ActivateTab(int64_t window, int32_t tab) override {
    activations.emplace_back(window, tab);
    return true;
  }

  // The ids of `window`'s strip, in order.
  std::vector<int32_t> Strip(int64_t window) {
    std::vector<int32_t> out;
    for (const AutoArchiveTab& tab : windows[window].tabs) {
      out.push_back(tab.id);
    }
    return out;
  }

  TabArchiveStore* store = nullptr;
  std::set<std::string> closing;
  std::set<std::string> loaded;
  // Space id -> (profile id, name).
  std::map<std::string, std::pair<std::string, std::string>> spaces;
  bool spaces_known = true;
  std::map<std::string, int64_t> browser_for;
  bool hold_browser = false;
  std::vector<std::function<void(int64_t)>> pending_browser;
  std::vector<std::string> browser_requests;
  std::map<int64_t, AutoArchiveWindow> windows;
  bool new_tabs_at_top = false;
  struct Restore {
    int64_t window;
    std::string order;
    std::string groups;
    std::string splits;
  };
  std::vector<Restore> restores;
  // Keys the framework leaves out of its answer (a page it did not open).
  std::set<std::string> drop_keys;
  // The framework forms no split (it could not).
  bool skip_splits = false;
  // The framework restores nothing and answers "{}".
  bool answer_empty = false;
  // Runs after the batch, before the answer is returned.
  std::function<void()> on_restore;
  std::vector<std::pair<int64_t, int32_t>> closes;
  std::vector<std::pair<int64_t, int32_t>> activations;
  int32_t last_tab_id = 500;
  int split_ids = 0;

 private:
  std::string Emulate(int64_t window,
                      const std::string& order_json,
                      const std::string& splits_json) {
    if (answer_empty || !windows.count(window)) {
      return "{}";
    }
    std::vector<AutoArchiveTab>& tabs = windows[window].tabs;
    std::optional<base::ListValue> order =
        base::JSONReader::ReadList(order_json);
    std::optional<base::ListValue> splits =
        base::JSONReader::ReadList(splits_json);
    base::DictValue answer;
    if (!order || !splits) {
      return "{}";
    }
    int32_t previous = 0;
    for (size_t i = 0; i < order->size(); ++i) {
      const base::DictValue* entry = (*order)[i].GetIfDict();
      if (!entry) {
        continue;
      }
      if (std::optional<int> anchor = entry->FindInt("tabId")) {
        previous = *anchor;
        continue;
      }
      const std::string* key = entry->FindString("key");
      const std::string* url = entry->FindString("url");
      const std::string* title = entry->FindString("title");
      if (!key || !url || !title || drop_keys.count(*key)) {
        continue;
      }
      size_t at = tabs.size();
      if (previous) {
        at = IndexOf(tabs, previous) + 1;
      } else {
        for (size_t j = i + 1; j < order->size(); ++j) {
          const base::DictValue* next = (*order)[j].GetIfDict();
          if (std::optional<int> anchor =
                  next ? next->FindInt("tabId") : std::nullopt) {
            at = IndexOf(tabs, *anchor);
            break;
          }
        }
      }
      AutoArchiveTab tab;
      tab.id = ++last_tab_id;
      tab.url = *url;
      tab.title = *title;
      tabs.insert(tabs.begin() + static_cast<ptrdiff_t>(at), tab);
      answer.Set(*key, tab.id);
      previous = tab.id;
    }
    for (const base::Value& value : *splits) {
      const base::DictValue* split = value.GetIfDict();
      const base::ListValue* keys = split ? split->FindList("keys") : nullptr;
      if (skip_splits || !keys) {
        continue;
      }
      AutoArchiveSplit formed;
      for (const base::Value& key : *keys) {
        std::optional<int> id =
            key.is_string() ? answer.FindInt(key.GetString()) : std::nullopt;
        if (id) {
          formed.tabs.push_back(*id);
        }
      }
      if (formed.tabs.size() < 2 || formed.tabs.size() > 4) {
        continue;
      }
      formed.id = "split-" + std::to_string(++split_ids);
      formed.horizontal = *split->FindString("layout") == "horizontal";
      for (const base::Value& f : *split->FindList("fractions")) {
        formed.fractions.push_back(f.GetDouble());
      }
      windows[window].splits.push_back(formed);
    }
    std::string out;
    base::JSONWriter::Write(answer, &out);
    return out;
  }
  static size_t IndexOf(const std::vector<AutoArchiveTab>& tabs, int32_t id) {
    for (size_t i = 0; i < tabs.size(); ++i) {
      if (tabs[i].id == id) {
        return i;
      }
    }
    return tabs.size();
  }
};

}  // namespace phi_client

#endif  // CLIENT_TEST_ARCHIVE_RESTORE_FAKES_H_
