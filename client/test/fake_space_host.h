// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_SPACE_HOST_H_
#define CLIENT_TEST_FAKE_SPACE_HOST_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/session_restore/restore_record.h"
#include "client/space_host.h"
#include "client/test/fake_bookmark_store.h"
#include "client/test/fake_pin_store.h"
#include "client/test/fake_url_rule_store.h"

namespace phi_client {

class FakeSpaceSource : public SpaceSource {
 public:
  PinStore* Pins() override { return &pins; }
  FakePinStore pins;
  BookmarkStore* Bookmarks() override { return &bookmarks; }
  FakeBookmarkStore bookmarks;
  UrlRuleStore* UrlRules() override { return &url_rules; }
  FakeUrlRuleStore url_rules;
  std::vector<SpaceInfo> LoadSpaces() override {
    ++loads;
    return spaces;
  }
  std::string LastActiveSpace() override { return last_active; }
  void SaveLastActiveSpace(const std::string& space_id) override {
    saved.push_back(space_id);
    last_active = space_id;
  }
  std::string CreateSpace(const SpaceInfo& space,
                          const std::string& after_space_id) override {
    created.emplace_back(space, after_space_id);
    if (create_fails) {
      return "";
    }
    SpaceInfo made = space;
    made.id = "new-" + std::to_string(created.size());
    size_t at = spaces.size();
    for (size_t i = 0; i < spaces.size(); ++i) {
      if (spaces[i].id == after_space_id) {
        at = i + 1;
      }
    }
    spaces.insert(spaces.begin() + static_cast<std::ptrdiff_t>(at), made);
    return made.id;
  }
  bool UpdateSpace(const std::string& space_id,
                   const std::optional<std::string>& name,
                   const std::optional<std::string>& icon) override {
    updates.push_back(space_id + "|" + name.value_or("<keep>") + "|" +
                      icon.value_or("<keep>"));
    if (store_refuses) {
      return false;
    }
    for (SpaceInfo& space : spaces) {
      if (space.id == space_id) {
        if (name) {
          space.name = *name;
        }
        if (icon) {
          space.icon = *icon;
        }
        return true;
      }
    }
    return false;
  }
  bool SetSpaceTheme(const std::string& space_id,
                     const std::string& theme) override {
    themes.push_back(space_id + "|" + theme);
    if (store_refuses) {
      return false;
    }
    for (SpaceInfo& space : spaces) {
      if (space.id == space_id) {
        space.theme = theme;
        return true;
      }
    }
    return false;
  }
  bool DeleteSpace(const std::string& space_id,
                   const std::string& new_default_space) override {
    deletions.push_back(space_id + "|" + new_default_space);
    if (on_delete) {
      on_delete(space_id);
    }
    if (store_refuses) {
      return false;
    }
    for (size_t i = 0; i < spaces.size(); ++i) {
      if (spaces[i].id == space_id) {
        spaces.erase(spaces.begin() + static_cast<std::ptrdiff_t>(i));
        if (!new_default_space.empty()) {
          default_space = new_default_space;
        }
        if (last_active == space_id) {
          last_active.clear();
        }
        return true;
      }
    }
    return false;
  }
  bool ChangeSpaceProfile(const std::string& space_id,
                          const std::string& profile_id) override {
    profile_changes.push_back(space_id + "|" + profile_id);
    if (store_refuses) {
      return false;
    }
    for (SpaceInfo& space : spaces) {
      if (space.id == space_id && space.profile_id != profile_id) {
        space.profile_id = profile_id;
        return true;
      }
    }
    return false;
  }
  std::vector<std::string> profile_changes;
  std::string DefaultSpace() override { return default_space; }
  int32_t LastSidebarWidth() override { return sidebar_width; }
  void SaveSidebarWidth(int32_t width) override {
    saved_widths.push_back(width);
    sidebar_width = width;
  }
  int32_t sidebar_width = 0;
  std::vector<int32_t> saved_widths;
  // The observer the controller set, and a store change to tell it of.
  void SetObserver(SpaceSourceObserver* next) override { observer = next; }
  void FireStoreChanged(const StoreChange& change) {
    if (observer) {
      observer->OnStoreChanged(change);
    }
  }
  SpaceSourceObserver* observer = nullptr;
  StoreOpenFailure OpenFailure() const override { return open_failure; }
  // The session restore record: what the start reads, every record written
  // (in order), and a disk that refuses the write.
  session_restore::RestoreRecord LoadRestoreRecord() override { return record; }
  bool SaveRestoreRecord(
      const session_restore::RestoreRecord& written) override {
    if (record_write_fails) {
      ++refused_record_writes;
      return false;
    }
    record = written;
    record_writes.push_back(written);
    return true;
  }
  session_restore::RestoreRecord record;
  std::vector<session_restore::RestoreRecord> record_writes;
  bool record_write_fails = false;
  int refused_record_writes = 0;
  bool store_refuses = false;
  std::string default_space;
  std::vector<std::string> updates;
  std::vector<std::string> themes;
  std::vector<std::string> deletions;
  // Run inside DeleteSpace, as a store that asks the observer then would
  // (the data core's hide_space).
  std::function<void(const std::string&)> on_delete;
  StoreOpenFailure open_failure = StoreOpenFailure::kNone;
  std::vector<SpaceInfo> spaces;
  bool create_fails = false;
  std::vector<std::pair<SpaceInfo, std::string>> created;
  std::string last_active;
  std::vector<std::string> saved;
  int loads = 0;
};

class FakeInstanceHost : public InstanceHost {
 public:
  uint64_t RequestSpaceBrowser(const char* profile_id) override {
    requested_profiles.push_back(profile_id);
    return next_token_fails ? 0 : next_token++;
  }
  uint64_t RequestIncognitoSpaceBrowser() override {
    ++incognito_requests;
    const uint64_t token = next_incognito_fails ? 0 : next_token++;
    if (on_incognito_request) {
      on_incognito_request(token);  // A synchronous call back, if any.
    }
    return token;
  }
  void SetWindowSpace(int64_t window_id, const char* space_id) override {
    bound.emplace_back(window_id, space_id);
  }
  void SetSpaceRoutingTable(const char* json) override {
    routing_tables.emplace_back(json);
  }
  std::vector<std::string> routing_tables;
  void SetSpaceMenu(const char* json) override {
    space_menus.emplace_back(json);
  }
  std::vector<std::string> space_menus;
  // MaterializeGhostWindow answers `materialize_answer`, after calling
  // `on_materialize` (a synchronous call back, as the framework rebuilds the
  // window inside the call).
  int MaterializeGhostWindow(const char* profile_id, int window_id) override {
    materialized.emplace_back(profile_id, window_id);
    if (on_materialize) {
      on_materialize(window_id);
    }
    return materialize_answer;
  }
  bool DropGhostWindow(const char* profile_id, int window_id) override {
    dropped.emplace_back(profile_id, window_id);
    return drop_answer;
  }
  // One SetWindowClose call.
  struct WindowClose {
    std::string close_id;
    std::vector<int64_t> members;
    int64_t front = 0;
    std::vector<WindowCloseGhost> ghosts;
  };
  void SetWindowClose(const std::string& close_id,
                      const std::vector<int64_t>& members,
                      int64_t front,
                      const std::vector<WindowCloseGhost>& ghosts) override {
    window_closes.push_back({close_id, members, front, ghosts});
    if (on_window_close) {
      on_window_close();
    }
  }
  std::function<void()> on_window_close;
  void MarkWindowRecordsNothingOnClose(int64_t window_id) override {
    marked.push_back(window_id);
    if (on_mark) {
      on_mark();
    }
  }
  std::vector<int64_t> marked;  // MarkWindowRecordsNothingOnClose, in order.
  std::function<void()> on_mark;
  std::vector<WindowClose> window_closes;
  std::vector<std::pair<std::string, int>> materialized;
  std::function<void(int)> on_materialize;
  int materialize_answer = 0;
  std::vector<std::pair<std::string, int>> dropped;
  bool drop_answer = true;
  int incognito_requests = 0;
  bool next_incognito_fails = false;
  std::function<void(uint64_t)> on_incognito_request;
  uint64_t next_token = 1;
  bool next_token_fails = false;
  std::vector<std::string> requested_profiles;
  std::vector<std::pair<int64_t, std::string>> bound;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_SPACE_HOST_H_
