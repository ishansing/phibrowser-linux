// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The data core's read-only stores: each family's view, read by the model from
// canned snapshots, mapped to the client's types, and every write refused once
// with its line. The contract: the client's store interfaces (pin_store.h,
// bookmark_store.h, url_rule_store.h, space_host.h) and phi_host.proto of the
// data core; a host choice is marked "Choice:".

#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/bookmark_store.h"
#include "client/pin_store.h"
#include "client/pinned_rebind.h"
#include "client/pinned_tabs.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/account_defaults.h"
#include "client/store/data_core/bookmarks_source.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/data_core_source.h"
#include "client/store/data_core/pins_source.h"
#include "client/store/data_core/profile_answer.h"
#include "client/store/data_core/profile_record.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/rules_source.h"
#include "client/store/data_core/spaces_source.h"
#include "client/store/data_core/write_channel.h"
#include "client/store/data_core_host.h"
#include "client/stored_url.h"
#include "client/tab_backend.h"
#include "client/test/fake_shell_host.h"
#include "client/url_rule_store.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/fake_core_api.h"
#include "gtest/gtest.h"

namespace phi_client::data_core {
namespace {

namespace fs = std::filesystem;
namespace host_v1 = phi_datacore::host_v1;
namespace runtime = phi_datacore::runtime;
using model::ReadModel;

const std::string kStore(16, 's');

host_v1::PinOwner AppOwner() {
  host_v1::PinOwner owner;
  owner.kind.emplace<host_v1::PinOwner::kApp>();
  return owner;
}

host_v1::PinOwner ProfileOwner(const std::string& profile) {
  host_v1::PinOwner owner;
  owner.kind.emplace<host_v1::PinOwner::kProfile>(profile);
  return owner;
}

host_v1::SpaceOwner SpaceOwner(const std::string& profile,
                               const std::string& space) {
  host_v1::SpaceOwner owner;
  owner.profile = profile;
  host_v1::SpaceRef& ref = owner.space.emplace();
  if (space.empty()) {
    ref.kind.emplace<host_v1::SpaceRef::kDefaultSpace>();
  } else {
    ref.kind.emplace<host_v1::SpaceRef::kSpace>(space);
  }
  return owner;
}

host_v1::PinOwner PinSpaceOwner(const std::string& profile,
                                const std::string& space) {
  host_v1::PinOwner owner;
  owner.kind.emplace<host_v1::PinOwner::kSpace>(SpaceOwner(profile, space));
  return owner;
}

host_v1::PinRow Pin(const std::string& id, const host_v1::PinOwner& owner) {
  host_v1::PinRow row;
  row.id = id;
  row.owner = owner;
  row.title = "T " + id;
  row.url = "http://127.0.0.1/" + id;
  return row;
}

// A model whose reads are answered with |snapshots| (a family not there
// lists nothing): the first load is done when it is built.
class LoadedModel {
 public:
  explicit LoadedModel(std::map<host_v1::Family, host_v1::Snapshot> snapshots)
      : model_(
            kStore,
            [this](const host_v1::Submission& submission) {
              ReadModel::Submitted submitted;
              submitted.status = ReadModel::SubmitStatus::kAccepted;
              submitted.ticket = ++last_ticket_;
              reads_[submitted.ticket] =
                  std::get<host_v1::Submission::kRead>(submission.work).family;
              return submitted;
            },
            [](const std::string&) {}),
        access_(model_) {
    model_.Begin();
    const std::map<uint64_t, host_v1::Family> reads = reads_;
    for (const auto& [ticket, family] : reads) {
      host_v1::Completed completed;
      completed.ticket = ticket;
      host_v1::Snapshot& snapshot =
          completed.result.emplace<host_v1::Completed::kSnapshot>();
      const auto given = snapshots.find(family);
      if (given != snapshots.end()) {
        snapshot = given->second;
      } else {
        Empty(family, &snapshot);
      }
      snapshot.store = kStore;
      model_.OnCompleted(completed);
    }
    access_.set_usable(model_.loaded());
  }

  ReadModel& model() { return model_; }
  ReadAccess& access() { return access_; }
  // A channel without a mount: every write that reaches it is refused.
  WriteChannel& channel() { return channel_; }

 private:
  static void Empty(host_v1::Family family, host_v1::Snapshot* snapshot) {
    switch (family) {
      case host_v1::Family::kProfiles:
        snapshot->content.emplace<host_v1::Snapshot::kProfiles>();
        return;
      case host_v1::Family::kSpaces:
        snapshot->content.emplace<host_v1::Snapshot::kSpaces>();
        return;
      case host_v1::Family::kPins:
        snapshot->content.emplace<host_v1::Snapshot::kPins>();
        return;
      case host_v1::Family::kBookmarks:
        snapshot->content.emplace<host_v1::Snapshot::kBookmarks>();
        return;
      case host_v1::Family::kRules:
        snapshot->content.emplace<host_v1::Snapshot::kRules>();
        return;
      default:
        snapshot->content.emplace<host_v1::Snapshot::kSettings>();
        return;
    }
  }

  uint64_t last_ticket_ = 0;
  std::map<uint64_t, host_v1::Family> reads_;
  ReadModel model_;
  ReadAccess access_;
  WriteChannel channel_{nullptr, model_};
};

host_v1::Snapshot PinsOf(host_v1::PinScope scope,
                         const std::vector<host_v1::PinRow>& rows) {
  host_v1::Snapshot snapshot;
  host_v1::PinsSnapshot& pins =
      snapshot.content.emplace<host_v1::Snapshot::kPins>();
  pins.scope = scope;
  pins.pins = rows;
  return snapshot;
}

std::vector<std::string> Guids(const std::vector<PinRecord>& records) {
  std::vector<std::string> guids;
  guids.reserve(records.size());
  for (const PinRecord& record : records) {
    guids.push_back(record.guid);
  }
  return guids;
}

// --- Pins ---

TEST(DataCorePinsSourceTest, TheScopeDecidesWhoseRecordsASpaceSees) {
  const std::vector<host_v1::PinRow> rows = {
      Pin("a", PinSpaceOwner("Default", "")),
      Pin("b", PinSpaceOwner("Default", "s-2")),
      Pin("c", PinSpaceOwner("Work", "s-3"))};
  LoadedModel loaded(
      {{host_v1::Family::kPins, PinsOf(host_v1::PinScope::kSpace, rows)}});
  PinsSource pins(loaded.access(), loaded.channel(), nullptr);
  EXPECT_TRUE(pins.Usable());
  EXPECT_EQ(PinnedTabScope::kSpace, pins.Scope());
  // "default-space" is the Profile's default tree (data_read.rs:531-538).
  EXPECT_EQ(std::vector<std::string>{"a"},
            Guids(pins.Pins("Default", "default-space")));
  EXPECT_EQ(std::vector<std::string>{"b"}, Guids(pins.Pins("Default", "s-2")));
  EXPECT_TRUE(pins.Pins("Default", "s-3").empty());
  EXPECT_EQ(std::vector<std::string>{"c"}, Guids(pins.Pins("Work", "s-3")));
}

TEST(DataCorePinsSourceTest, ProfileAndAppScopesShareTheirRecords) {
  LoadedModel profile(
      {{host_v1::Family::kPins, PinsOf(host_v1::PinScope::kProfile,
                                       {Pin("p", ProfileOwner("Default")),
                                        Pin("w", ProfileOwner("Work"))})}});
  PinsSource by_profile(profile.access(), profile.channel(), nullptr);
  EXPECT_EQ(PinnedTabScope::kProfile, by_profile.Scope());
  EXPECT_EQ(std::vector<std::string>{"p"},
            Guids(by_profile.Pins("Default", "s-2")));
  EXPECT_EQ(std::vector<std::string>{"w"},
            Guids(by_profile.Pins("Work", "default-space")));

  LoadedModel app({{host_v1::Family::kPins,
                    PinsOf(host_v1::PinScope::kApp,
                           {Pin("x", AppOwner()), Pin("y", AppOwner())})}});
  PinsSource whole_app(app.access(), app.channel(), nullptr);
  EXPECT_EQ(PinnedTabScope::kApp, whole_app.Scope());
  EXPECT_EQ((std::vector<std::string>{"x", "y"}),
            Guids(whole_app.Pins("Work", "s-3")));
}

TEST(DataCorePinsSourceTest, ARecordCarriesItsFieldsAndItsPair) {
  host_v1::PinRow first = Pin("a", ProfileOwner("Default"));
  first.icon = "phi:phi-icon-mail";
  first.partner = "b";
  first.layout = "vertical";
  host_v1::PinRow second = Pin("b", ProfileOwner("Default"));
  second.partner = "a";
  second.layout = "vertical";
  LoadedModel loaded({{host_v1::Family::kPins,
                       PinsOf(host_v1::PinScope::kProfile, {first, second})}});
  PinsSource pins(loaded.access(), loaded.channel(), nullptr);
  const std::vector<PinRecord> records = pins.Pins("Default", "");
  ASSERT_EQ(2u, records.size());
  EXPECT_EQ((PinRecord{"a",
                       "http://127.0.0.1/a",
                       "T a",
                       "phi:phi-icon-mail",
                       {"a", "b"},
                       "vertical"}),
            records[0]);
  // An absent icon is "" (the favicon), pin_store.h / pinned_tabs.h.
  EXPECT_EQ(
      (PinRecord{"b", "http://127.0.0.1/b", "T b", "", {"a", "b"}, "vertical"}),
      records[1]);
}

// A split of three or four panes is one unit, its members in the grid's
// order (the model's display order) whatever their pane order, with its
// layout (DC AccountSession.swift gridUnit(of:)). A list that is not whole
// in the snapshot leaves each row a pin alone.
TEST(DataCorePinsSourceTest, ASplitOfThreeOrFourPanesIsOneUnit) {
  std::vector<host_v1::PinRow> rows;
  for (const char* id : {"a", "b", "c"}) {
    host_v1::PinRow row = Pin(id, ProfileOwner("Default"));
    row.panes = {"c", "a", "b"};
    row.layout = "horizontal";
    rows.push_back(row);
  }
  for (const char* id : {"m", "n", "o", "q"}) {
    host_v1::PinRow row = Pin(id, ProfileOwner("Default"));
    row.panes = {"m", "n", "o", "q"};
    row.layout = "vertical";
    rows.push_back(row);
  }
  for (const char* id : {"x", "y"}) {
    host_v1::PinRow row = Pin(id, ProfileOwner("Default"));
    row.panes = {"x", "y", "gone"};
    row.layout = "vertical";
    rows.push_back(row);
  }
  LoadedModel loaded(
      {{host_v1::Family::kPins, PinsOf(host_v1::PinScope::kProfile, rows)}});
  PinsSource pins(loaded.access(), loaded.channel(), nullptr);
  const std::vector<PinRecord> records = pins.Pins("Default", "");
  ASSERT_EQ(9u, records.size());
  for (size_t i = 0; i < 3; ++i) {
    EXPECT_EQ((std::vector<std::string>{"a", "b", "c"}), records[i].unit);
    EXPECT_EQ("horizontal", records[i].layout);
  }
  for (size_t i = 3; i < 7; ++i) {
    EXPECT_EQ((std::vector<std::string>{"m", "n", "o", "q"}), records[i].unit);
    EXPECT_EQ("vertical", records[i].layout);
  }
  for (size_t i = 7; i < 9; ++i) {
    EXPECT_TRUE(records[i].unit.empty()) << records[i].guid;
    EXPECT_EQ("", records[i].layout) << records[i].guid;
  }
}

TEST(DataCorePinsSourceTest, AnActivePinNamesItsOwnerAndResolvesToItself) {
  LoadedModel loaded({{host_v1::Family::kPins,
                       PinsOf(host_v1::PinScope::kSpace,
                              {Pin("a", PinSpaceOwner("Default", "")),
                               Pin("b", PinSpaceOwner("Work", "s-3"))})}});
  PinsSource pins(loaded.access(), loaded.channel(), nullptr);
  ASSERT_TRUE(pins.ActivePin("a").has_value());
  const ActivePinRecord a = pins.ActivePin("a").value_or(ActivePinRecord());
  EXPECT_EQ("Default", a.profile_id);
  EXPECT_EQ("default-space", a.space_id);
  EXPECT_EQ("a", a.record.guid);
  ASSERT_TRUE(pins.ActivePin("b").has_value());
  const ActivePinRecord b = pins.ActivePin("b").value_or(ActivePinRecord());
  EXPECT_EQ("Work", b.profile_id);
  EXPECT_EQ("s-3", b.space_id);
  EXPECT_FALSE(pins.ActivePin("z").has_value());
  EXPECT_EQ("b", pins.ResolvePin("b", "Work", "s-3"));
  EXPECT_EQ("", pins.ResolvePin("b", "Default", "default-space"));
  // Before any change of scope a Pin is its own lineage.
  const std::vector<PinVariant> variants = pins.Variants("Work", "s-3");
  ASSERT_EQ(1u, variants.size());
  EXPECT_EQ("b", variants[0].guid);
  EXPECT_EQ("b", variants[0].lineage);
}

TEST(DataCorePinsSourceTest, AnAppPinsOwnerIsNoProfileAndNoSpace) {
  LoadedModel loaded(
      {{host_v1::Family::kPins,
        PinsOf(host_v1::PinScope::kApp, {Pin("x", AppOwner())})}});
  PinsSource pins(loaded.access(), loaded.channel(), nullptr);
  ASSERT_TRUE(pins.ActivePin("x").has_value());
  const ActivePinRecord x = pins.ActivePin("x").value_or(ActivePinRecord());
  EXPECT_EQ("", x.profile_id);
  EXPECT_EQ("", x.space_id);
}

// ForgetProfile (the core's deletion removes the rows) is
// refused and says so once per call; the other writes go to the core
// (DataCoreWriteTest).
TEST(DataCorePinsSourceTest, TheWritesNotYetThroughTheCoreAreRefusedOnce) {
  LoadedModel loaded({});
  PinsSource pins(loaded.access(), loaded.channel(), nullptr);
  testing::internal::CaptureStderr();
  EXPECT_FALSE(pins.ForgetProfile("Work"));
  const std::string log = testing::internal::GetCapturedStderr();
  for (const char* call : {"ForgetProfile"}) {
    const std::string line = std::string("[PhiClient] data core: ") + call +
                             " is refused: the data core does not take "
                             "this write yet\n";
    const size_t at = log.find(line);
    EXPECT_NE(std::string::npos, at) << call;
    EXPECT_EQ(std::string::npos, log.find(line, at + 1)) << call;
  }
}

// --- Bookmarks ---

host_v1::BookmarkRow Row(const std::string& id,
                         const std::optional<std::string>& parent,
                         const host_v1::SpaceOwner& owner,
                         bool folder) {
  host_v1::BookmarkRow row;
  row.id = id;
  row.parent = parent;
  row.owner = owner;
  row.folder = folder;
  row.title = "T " + id;
  row.url = folder ? "placeholder" : "http://127.0.0.1/" + id;
  return row;
}

TEST(DataCoreBookmarksSourceTest, ASpacesTreeIsItsOwnersInPreOrder) {
  const host_v1::SpaceOwner work = SpaceOwner("Default", "s-2");
  host_v1::BookmarkRow split = Row("split", "root", work, false);
  split.secondary_url = "http://127.0.0.1/second";
  split.layout = "horizontal";
  split.extra_panes = {{"http://127.0.0.1/third", "Third"}};
  host_v1::Snapshot snapshot;
  snapshot.content.emplace<host_v1::Snapshot::kBookmarks>().bookmarks = {
      Row("root", std::nullopt, work, true),
      Row("folder", "root", work, true),
      split,
      Row("inner", "folder", work, false),
      Row("other-root", std::nullopt, SpaceOwner("Default", ""), true),
      Row("other", "other-root", SpaceOwner("Default", ""), false)};
  LoadedModel loaded({{host_v1::Family::kBookmarks, snapshot}});
  AccountDefaults defaults;
  WriteChannel channel(nullptr, loaded.model());
  BookmarksSource bookmarks(loaded.access(), defaults, channel, nullptr);
  EXPECT_TRUE(bookmarks.Usable());
  const std::vector<BookmarkNode> nodes = bookmarks.Nodes("Default", "s-2");
  ASSERT_EQ(3u, nodes.size());
  // The root is not listed; its children name "" as their parent; a
  // folder's url is "".
  EXPECT_EQ((BookmarkNode{"folder", "", "T folder", "", true}), nodes[0]);
  EXPECT_EQ((BookmarkNode{"inner", "folder", "T inner",
                          "http://127.0.0.1/inner", false}),
            nodes[1]);
  EXPECT_EQ("split", nodes[2].guid);
  EXPECT_EQ((std::vector<SplitPane>{{"http://127.0.0.1/second", ""},
                                    {"http://127.0.0.1/third", "Third"}}),
            nodes[2].panes);
  EXPECT_EQ("horizontal", nodes[2].layout);
  ASSERT_EQ(1u, bookmarks.Nodes("Default", "default-space").size());
  EXPECT_EQ("other", bookmarks.Nodes("Default", "default-space")[0].guid);
  EXPECT_TRUE(bookmarks.Nodes("Work", "s-2").empty());
}

// --- Rules ---

host_v1::RuleRow Rule(const std::string& id,
                      size_t target,
                      const std::string& space = "") {
  host_v1::RuleRow row;
  row.id = id;
  row.host = id + ".test";
  host_v1::RuleTarget& to = row.target.emplace();
  switch (target) {
    case host_v1::RuleTarget::kDefaultSpace:
      to.kind.emplace<host_v1::RuleTarget::kDefaultSpace>();
      break;
    case host_v1::RuleTarget::kSpace:
      to.kind.emplace<host_v1::RuleTarget::kSpace>(space);
      break;
    case host_v1::RuleTarget::kKiosk:
      to.kind.emplace<host_v1::RuleTarget::kKiosk>();
      break;
    default:
      to.kind.emplace<host_v1::RuleTarget::kIncognito>();
      break;
  }
  return row;
}

TEST(DataCoreRulesSourceTest, RulesNameTheClientsTargetsInTodaysOrder) {
  host_v1::RuleRow path = Rule("d1", host_v1::RuleTarget::kDefaultSpace);
  path.path_prefix = "/docs";
  path.ask = true;
  host_v1::Snapshot snapshot;
  // The core's order: by target kind, then position (data_read.rs).
  snapshot.content.emplace<host_v1::Snapshot::kRules>().rules = {
      Rule("d0", host_v1::RuleTarget::kDefaultSpace), path,
      Rule("a0", host_v1::RuleTarget::kSpace, "a-space"),
      Rule("k0", host_v1::RuleTarget::kKiosk),
      Rule("i0", host_v1::RuleTarget::kIncognito)};
  LoadedModel loaded({{host_v1::Family::kRules, snapshot}});
  WriteChannel channel(nullptr, loaded.model());
  RulesSource rules(loaded.access(), channel, nullptr);
  EXPECT_TRUE(rules.Usable());
  const std::vector<UrlRule> listed = rules.Rules();
  // The client core's order, the target's id, then
  // the position (the settings page keeps its order).
  ASSERT_EQ(5u, listed.size());
  EXPECT_EQ(
      (UrlRule{"k0", "", "__phi_kiosk__", "k0.test", std::nullopt, false, 0}),
      listed[0]);
  EXPECT_EQ((UrlRule{"a0", "", "a-space", "a0.test", std::nullopt, false, 0}),
            listed[1]);
  EXPECT_EQ(
      (UrlRule{"d0", "", "default-space", "d0.test", std::nullopt, false, 0}),
      listed[2]);
  EXPECT_EQ((UrlRule{"d1", "", "default-space", "d1.test",
                     std::optional<std::string>("/docs"), true, 1}),
            listed[3]);
  EXPECT_EQ(
      (UrlRule{"i0", "", "space.incognito", "i0.test", std::nullopt, false, 0}),
      listed[4]);
}

// --- Spaces ---

TEST(DataCoreSpacesSourceTest, TheStripIsTheCoresWithItsThemes) {
  host_v1::Snapshot snapshot;
  host_v1::SpacesSnapshot& spaces =
      snapshot.content.emplace<host_v1::Snapshot::kSpaces>();
  host_v1::SpaceRow second;
  second.id = "s-2";
  second.profile = "Work";
  second.name = "Work";
  second.color_hex = "#8AE25A";
  second.icon_name = "phi:phi-icon-mail";
  second.appearance.emplace().theme = "from-the-core";
  host_v1::SpaceRow first = second;
  first.id = "default-space";
  first.profile = "Default";
  first.name = "Default";
  first.appearance.reset();
  // The core's order is the strip's (SpacesSnapshot), not the id's.
  spaces.spaces = {second, first};
  spaces.default_space = "default-space";
  LoadedModel loaded({{host_v1::Family::kSpaces, snapshot}});
  AccountDefaults defaults;
  SpaceInfo built_in;
  built_in.id = "built-in";
  WriteChannel channel(nullptr, loaded.model());
  SpacesSource source(loaded.access(), defaults, built_in, channel,
                      [] { return int64_t{0}; });
  const std::vector<SpaceInfo> listed = source.LoadSpaces();
  ASSERT_EQ(2u, listed.size());
  EXPECT_EQ("s-2", listed[0].id);
  EXPECT_EQ("Work", listed[0].name);
  EXPECT_EQ("#8AE25A", listed[0].color);
  EXPECT_EQ("phi:phi-icon-mail", listed[0].icon);
  EXPECT_EQ("Work", listed[0].profile_id);
  // The theme is the core's (SpaceRow.appearance.theme; Mac
  // DataCoreSpaceThemes.swift:41-58); a row without one has none.
  EXPECT_EQ("from-the-core", listed[0].theme);
  EXPECT_EQ("", listed[1].theme);
  EXPECT_EQ("default-space", listed[1].id);
  EXPECT_EQ("default-space", source.DefaultSpace());
}

TEST(DataCoreSpacesSourceTest, AnEmptyStripIsTheBuiltInSpace) {
  LoadedModel loaded({});
  AccountDefaults defaults;
  SpaceInfo built_in;
  built_in.id = "built-in";
  WriteChannel channel(nullptr, loaded.model());
  SpacesSource source(loaded.access(), defaults, built_in, channel,
                      [] { return int64_t{0}; });
  ASSERT_EQ(1u, source.LoadSpaces().size());
  EXPECT_EQ("built-in", source.LoadSpaces()[0].id);
}

// --- Before the first load ---

// DIFFERENCE 3 (core_space_source_unittest.cc,
// TheRecordsAreUsableFromTheStart_Core): until the six families are read,
// the data core's stores are those of a store that did not open; the
// source makes them usable when the first load is done (data_core_source.cc
// Load), never before (Linux-differs: Mac has no data core source yet).
TEST(DataCoreFirstLoadTest, TheRecordsAreNotUsableBeforeTheFirstLoad_DataCore) {
  std::map<uint64_t, host_v1::Family> reads;
  ReadModel model(
      kStore,
      [&reads](const host_v1::Submission& submission) {
        ReadModel::Submitted submitted;
        submitted.status = ReadModel::SubmitStatus::kAccepted;
        submitted.ticket = reads.size() + 1;
        reads[submitted.ticket] =
            std::get<host_v1::Submission::kRead>(submission.work).family;
        return submitted;
      },
      [](const std::string&) {});
  ReadAccess access(model);
  AccountDefaults defaults;
  WriteChannel channel(nullptr, model);
  PinsSource pins(access, channel, nullptr);
  BookmarksSource bookmarks(access, defaults, channel, nullptr);
  RulesSource rules(access, channel, nullptr);
  model.Begin();
  ASSERT_EQ(6u, reads.size());
  EXPECT_FALSE(model.loaded());
  EXPECT_FALSE(pins.Usable());
  EXPECT_FALSE(bookmarks.Usable());
  EXPECT_FALSE(rules.Usable());
  EXPECT_TRUE(pins.Pins("Default", "default-space").empty());
  EXPECT_TRUE(rules.Rules().empty());
  // A write before the first load is refused with no line (the client
  // core's "store not open" answer, core_space_source.cc ApplyUrlRuleEdits).
  UrlRuleEdit edit;
  edit.space_id = "default-space";
  edit.host = "a.test";
  testing::internal::CaptureStderr();
  EXPECT_FALSE(rules.ApplyEdits({edit}, {"x"}));
  EXPECT_EQ("", testing::internal::GetCapturedStderr());
}

// --- A mount over the scripted core ---

// A mount over the kernel's scripted core (datacore/runtime/fake_core_api.h)
// driven on the test's thread: the core answers each submission at once,
// and the answer is pumped into the mount's queue from inside the
// submission, so that the start-up wait and a write's wait find it without
// a pump thread. The read model never sees an answer before its Submit
// returns (the mount hands it over from its queue later, read_model.h
// Submit). A command is answered by |on_execute|, or by Apply: the core's
// Changed (phi_host.proto Changed: "For a command the event comes before
// the completion of that command") and then its Completed.
// A PROFILES row of |id| (phi_host.proto ProfileRow).
host_v1::ProfileRow ProfileRowOf(const std::string& id, bool available = true) {
  host_v1::ProfileRow row;
  row.id = id;
  row.available = available;
  return row;
}

// What the core stores of a URL a command carries, as far as the tests
// need it: a serialized text as it is, a user_text in the core's stored
// form (DC crates/phi-core/src/bookmark_creation.rs UrlInput::resolve; the
// client's copy of that rule, which the contract test pins to the core).
std::string StoredUrlOf(const std::optional<host_v1::UrlInput>& url) {
  const host_v1::UrlInput input = url.value_or(host_v1::UrlInput());
  if (const std::string* text =
          std::get_if<host_v1::UrlInput::kSerialized>(&input.kind)) {
    return *text;
  }
  if (const std::string* text =
          std::get_if<host_v1::UrlInput::kUserText>(&input.kind)) {
    return StoredUrlForm(*text);
  }
  return std::string();
}

class OneThreadMount {
 public:
  explicit OneThreadMount(const std::string& account_dir) {
    core_.on_submit = [this] { Answer(); };
    core_.on_complete_effect = [this](std::string_view completion) {
      AnswerEffect(completion);
    };
    DataCoreMount::Options options;
    options.api = &core_;
    account_.storage_id = "default-account-id";
    account_.guest = true;
    account_.account_dir = account_dir;
    account_.root_title = "Bookmarks";
    options.account = account_;
    options.host.list_profiles_json = [this] { return profiles_json; };
    // The profiles' directories and the record of their incarnations.
    user_data_dir = account_dir + "/udd";
    std::filesystem::create_directories(user_data_dir + "/Phi");
    std::filesystem::create_directories(user_data_dir + "/Default");
    options.host.user_data_dir = user_data_dir;
    options.host.delete_native_profile = [this](const std::string& id) {
      native_deletions.push_back(id);
      if (after_native_delete) {
        profiles_json = *after_native_delete;
      }
    };
    options.host.post_from_any_thread = [this](DataCoreTask task,
                                               void* context) {
      return shell_.PostTaskFromAnyThread(task, context);
    };
    options.host.backend = "staging";
    options.registry = &registry_;
    options.start_thread = false;
    host_v1::SpaceRow row;
    row.id = "default-space";
    row.profile = "Default";
    row.name = "Default";
    spaces.push_back(row);
    host_v1::MountReady ready;
    ready.store = kStore;
    Queue(EventOf<host_v1::Event::kMountReady>(std::move(ready)), false);
    std::string why;
    mount_ = DataCoreMount::Open(std::move(options), &why);
    if (mount_) {
      mount_->PumpStep();
    }
  }
  ~OneThreadMount() {
    // The mount was released by its source: it ends, the worker joins.
    host_v1::Closed closed;
    closed.report = host_v1::CloseReport::kClean;
    Queue(EventOf<host_v1::Event::kClosed>(closed), false);
    while (mount_->PumpStep()) {
    }
    host_v1::JoinResult joined;
    joined.report = host_v1::CloseReport::kClean;
    core_.QueueJoin({runtime::CoreStatus::kOk, host_v1::Encode(joined)});
    mount_->Join();
    shell_.RunAnyThreadTasks();
  }

  const std::shared_ptr<DataCoreMount>& mount() { return mount_; }
  const DataCoreAccount& account() const { return account_; }
  runtime::FakeCoreApi& core() { return core_; }
  FakeShellHost& shell() { return shell_; }

  // The incarnation the mount's record holds for the profile |basename|,
  // whose directory is made here.
  std::string RecordedIncarnation(const std::string& basename) const {
    std::filesystem::create_directories(user_data_dir + "/" + basename);
    data_core::ProfileRecord::Options options;
    options.path =
        user_data_dir + "/Phi/" + data_core::ProfileRecord::kFileName;
    options.profiles_dir = user_data_dir;
    data_core::ProfileRecord record(options);
    return record.Incarnation(basename).value_or(std::string());
  }

  std::string user_data_dir;
  // What the next SPACES read lists, in order.
  std::vector<host_v1::SpaceRow> spaces;
  // The framework's profile list (list_profiles_json) and what the next
  // PROFILES read lists.
  std::string profiles_json =
      R"([{"id":"Default","name":"Person 1","loaded":true}])";
  std::vector<host_v1::ProfileRow> profile_rows = {ProfileRowOf("Default")};
  // Answers a submission that is neither a command nor a read instead of
  // Follow (the ticket the core gave it).
  std::function<void(const host_v1::Submission&, uint64_t ticket)>
      on_submission;
  // Those submissions so far.
  std::vector<host_v1::Submission> others;
  // The profiles delete_native_profile was asked for, and the framework's
  // list after it (none: the framework does not take it).
  std::vector<std::string> native_deletions;
  std::optional<std::string> after_native_delete;

  // An effect of the core, pumped into the mount's queue at once.
  template <size_t Index, class Member>
  void QueueEffect(uint64_t serial, Member member) {
    host_v1::Effect effect;
    host_v1::EffectToken token;
    token.mount = 1;
    token.serial = serial;
    effect.token = token;
    effect.kind.emplace<Index>(std::move(member));
    Queue(EventOf<host_v1::Event::kEffect>(std::move(effect)));
  }
  // The revision the next snapshot carries.
  int64_t revision = 1;
  // Answers a command instead of Apply (the ticket the core gave it).
  std::function<void(const host_v1::ExecuteCommand&, uint64_t ticket)>
      on_execute;
  // The commands submitted so far.
  std::vector<host_v1::ExecuteCommand> commands;
  // What the next BOOKMARKS read lists, in order.
  std::vector<host_v1::BookmarkRow> bookmarks;
  // What the next RULES read lists; each target's rows in
  // this order are its positions (rules_view.cc FromSnapshot).
  std::vector<host_v1::RuleRow> rules;
  // The seen marks submitted so far (a submission that is not a command:
  // on_execute, when set, answers it too, given an empty command).
  std::vector<host_v1::MarkRowSeen> marks;
  // The Space the SPACES read names with the default role.
  std::string default_space = "default-space";
  // What the next PINS read lists: the scope, its generation
  // and the rows in order.
  host_v1::PinScope pin_scope = host_v1::PinScope::kProfile;
  int64_t scope_generation = 7;
  std::vector<host_v1::PinRow> pins;
  // The SetPinIcon submissions so far (on_execute, when set, answers them
  // too, given an empty command).
  std::vector<host_v1::SetPinIcon> pin_icons;
  // The rows' primary images: what SetRowImages wrote and
  // ReadRowImages answers; a test may put any PaneImage there.
  std::map<std::string, host_v1::PaneImage> images;
  // ReadRowImages' complete.
  bool images_complete = true;
  // The SetRowImages and ReadRowImages submissions so far (on_execute, when
  // set, answers them too, given an empty command).
  std::vector<host_v1::SetRowImages> image_writes;
  std::vector<host_v1::ReadRowImages> image_reads;

  // --- The scope change (phi_host.proto ChangePinScope, CancelPinScope,
  // ApplyPinScope, PinScopeApplied, ReadPinIdChanges,
  // ReadLastPinScopeConversion; DC crates/phi-store/src/data_pin_scope.rs,
  // data_pin_scope_conversion.rs)
  // ---
  // The scope choice the next PINS read lists as pending (none: none).
  std::optional<host_v1::PendingPinScope> pin_pending;
  // The core's follower applies a requested scope by itself right after
  // the ChangePinScope that requested it, under |follower_operation|, and
  // announces it with PinScopeApplied before the command's answer.
  bool follower_applies = false;
  std::string follower_operation = std::string(16, 'f');
  // The owners a row of the old scope is copied to under |target| (the
  // conversion); by default the app, the row's profile, the profile's
  // default Space.
  std::function<std::vector<host_v1::PinOwner>(const host_v1::PinRow&,
                                               host_v1::PinScope target)>
      convert_owners;
  // The choices requested so far (each as the PINS read then lists it).
  std::vector<host_v1::PendingPinScope> requested;
  // The conversions so far by operation, and the operation of the last.
  std::map<std::string, host_v1::PinIdChanges> conversions;
  std::string last_conversion;

  // --- The deletion (phi_host.proto DeleteSpace; DC
  // crates/phi-runtime/src/worker.rs delete_space / answer) ---
  // The DeleteSpace submissions so far.
  std::vector<host_v1::DeleteSpace> deletes;
  // The host's answers to the Space effects, in order.
  std::vector<host_v1::EffectCompletion> effect_answers;
  // The core's records of the deletions that reached the dispatch, by
  // operation: their Space and stage (UNKNOWN until the host answered the
  // hide, then DELETED or NOT_DELETED).
  struct Record {
    std::string space;
    host_v1::SpaceDeletionState stage = host_v1::SpaceDeletionState::kUnknown;
  };
  std::map<std::string, Record> records;
  // What the review answers instead of the dispatch (kUnspecified: none):
  // kLastSpace or kImporting, before any record is written.
  host_v1::SpaceDeletionState review =
      host_v1::SpaceDeletionState::kUnspecified;
  // Answers the deletion with this Completed instead of the flow (a store
  // error, cancelled, retired, interrupted): at its start, or, when
  // |deletion_answer_after_dispatch|, once the host answered the hide (the
  // finish failed; the record stays UNKNOWN, data_local_space_deletion.rs
  // finish_local_space_deletion).
  std::optional<host_v1::Completed> deletion_answer;
  bool deletion_answer_after_dispatch = false;
  // Answers an operation sent again whose record is UNKNOWN with this
  // Completed before its lookup's hide (worker.rs delete_space: an Err of
  // lookup_local_space_deletion, or a store not the session's).
  std::optional<host_v1::Completed> lookup_answer;
  // The mount ends right after the core recorded the deletion, before the
  // host was asked to hide (a close or a kill then).
  bool end_before_hide = false;

  // What Submit answers from now on (the core numbers only the accepted).
  void SetSubmitStatus(runtime::CoreStatus status) {
    submit_status_ = status;
    core_.SetStatus("Submit", status);
  }

  // The core says SPACES changed; the "UI thread" runs what was posted
  // until |done| holds (at most 20 turns).
  void ChangeSpaces(const std::function<bool()>& done) {
    ++revision;
    QueueChanged({host_v1::Family::kSpaces});
    for (int i = 0; i < 20 && !done(); ++i) {
      shell_.RunAnyThreadTasks();
    }
  }

  // The core's events, pumped into the mount's queue at once.
  void QueueChanged(const std::vector<host_v1::Family>& families) {
    host_v1::Changed changed;
    changed.revision = revision;
    for (const host_v1::Family family : families) {
      changed.families.push_back({family});
    }
    Queue(EventOf<host_v1::Event::kChanged>(std::move(changed)));
  }
  template <size_t Index, class Member>
  void QueueCompleted(uint64_t ticket, Member member) {
    host_v1::Completed completed;
    completed.ticket = ticket;
    completed.result.emplace<Index>(std::move(member));
    Queue(EventOf<host_v1::Event::kCompleted>(std::move(completed)));
  }
  void QueueOutcome(uint64_t ticket, host_v1::Outcome outcome) {
    outcome.revision = revision;
    QueueCompleted<host_v1::Completed::kOutcome>(ticket, std::move(outcome));
  }
  // The core's own application of a scope choice (phi_host.proto
  // PinScopeApplied).
  void QueuePinScopeApplied(const host_v1::PinScopeApplied& applied) {
    Queue(EventOf<host_v1::Event::kPinScopeApplied>(applied));
  }
  // The mount ends (the core closed it).
  void QueueClosed() {
    host_v1::Closed closed;
    closed.report = host_v1::CloseReport::kUnclean;
    Queue(EventOf<host_v1::Event::kClosed>(closed));
  }

  // What the core does with |execute| (the Space commands):
  // the rows change, Changed names the families, Completed answers.
  void Apply(const host_v1::ExecuteCommand& execute, uint64_t ticket) {
    const host_v1::Command command =
        execute.command.value_or(host_v1::Command());
    if (ApplyScope(execute, ticket)) {
      return;
    }
    host_v1::Outcome outcome;
    std::vector<host_v1::Family> changed = {host_v1::Family::kSpaces};
    if (ApplyRules(command, &outcome)) {
      changed = {host_v1::Family::kRules};
      if (outcome.kind.index() != host_v1::Outcome::kChanged &&
          outcome.kind.index() != host_v1::Outcome::kRulesCreated) {
        changed.clear();  // Nothing was written.
      }
    } else if (ApplyBookmarks(command, &outcome) ||
               ApplyPins(command, &outcome)) {
      changed = {
          std::get_if<host_v1::Command::kCreatePins>(&command.kind) ||
                  std::get_if<host_v1::Command::kEditPin>(&command.kind) ||
                  std::get_if<host_v1::Command::kDeletePin>(&command.kind) ||
                  std::get_if<host_v1::Command::kTransferPin>(&command.kind) ||
                  std::get_if<host_v1::Command::kSetPinSplit>(&command.kind)
              ? host_v1::Family::kPins
              : host_v1::Family::kBookmarks};
      if (outcome.kind.index() != host_v1::Outcome::kChanged &&
          outcome.kind.index() != host_v1::Outcome::kCreated) {
        changed.clear();  // Nothing was written.
      }
    } else if (const auto* edit =
                   std::get_if<host_v1::Command::kEditSpace>(&command.kind)) {
      host_v1::SpaceRow* row = Find(edit->space);
      if (edit->name) {
        row->name = *edit->name;
      }
      if (edit->icon_name) {
        row->icon_name = *edit->icon_name;
      }
      outcome.kind.emplace<host_v1::Outcome::kChanged>();
    } else if (const auto* theme =
                   std::get_if<host_v1::Command::kSetSpaceTheme>(
                       &command.kind)) {
      host_v1::SpaceRow* row = Find(theme->space);
      if (!row->appearance) {
        row->appearance.emplace();
      }
      row->appearance->theme.reset();
      if (theme->pinned) {
        row->appearance->theme = theme->pinned->theme;
        row->color_hex = theme->pinned->resolved_color_hex;
      }
      outcome.kind.emplace<host_v1::Outcome::kChanged>();
    } else if (const auto* create =
                   std::get_if<host_v1::Command::kCreateSpace>(&command.kind)) {
      host_v1::SpaceRow row;
      row.id = "S" + std::to_string(++created_);
      row.profile = create->profile;
      row.name = create->name;
      row.color_hex = create->color_hex;
      row.icon_name = create->icon_name;
      auto at = spaces.end();
      for (auto it = spaces.begin(); it != spaces.end(); ++it) {
        if (create->after && it->id == *create->after) {
          at = it + 1;
        }
      }
      spaces.insert(at, row);
      host_v1::SpaceCreated& made =
          outcome.kind.emplace<host_v1::Outcome::kSpaceCreated>();
      made.id = row.id;
      made.root = "R" + row.id;
      changed.push_back(host_v1::Family::kBookmarks);
    } else if (const auto* rebind =
                   std::get_if<host_v1::Command::kRebindSpace>(&command.kind)) {
      Find(rebind->space)->profile = rebind->profile;
      outcome.kind.emplace<host_v1::Outcome::kChanged>();
      changed.push_back(host_v1::Family::kPins);
      changed.push_back(host_v1::Family::kBookmarks);
    }
    if (!changed.empty()) {
      ++revision;
      QueueChanged(changed);
    }
    QueueOutcome(ticket, std::move(outcome));
  }

  // What the core does with a bookmark command, as far as the
  // tests need it: DC crates/phi-core bookmark_creation.rs,
  // bookmark_editing.rs, bookmark_movement.rs, bookmark_deletion.rs,
  // commands.rs (rename). False for any other command.
  bool ApplyBookmarks(const host_v1::Command& command,
                      host_v1::Outcome* outcome) {
    const auto reject = [outcome](host_v1::RejectionCode code) {
      outcome->kind.emplace<host_v1::Outcome::kRejected>().code = code;
    };
    const auto url_of = [](const std::optional<host_v1::UrlInput>& url) {
      return StoredUrlOf(url);
    };
    if (const auto* create =
            std::get_if<host_v1::Command::kCreateFolder>(&command.kind)) {
      std::string parent;
      if (!Parent(create->destination, &parent)) {
        reject(host_v1::RejectionCode::kInvalidParent);
        return true;
      }
      host_v1::BookmarkRow row;
      row.id = "B" + std::to_string(++created_);
      row.parent = parent;
      row.owner =
          create->destination.value_or(host_v1::BookmarkDestination()).owner;
      row.folder = true;
      row.title = create->title;
      row.url = "placeholder";
      bookmarks.push_back(row);
      outcome->kind.emplace<host_v1::Outcome::kCreated>().ids = {row.id};
      return true;
    }
    if (const auto* create =
            std::get_if<host_v1::Command::kCreateBookmark>(&command.kind)) {
      std::string parent;
      if (!Parent(create->destination, &parent)) {
        reject(host_v1::RejectionCode::kInvalidParent);
        return true;
      }
      host_v1::BookmarkRow row;
      row.id = "B" + std::to_string(++created_);
      row.parent = parent;
      row.owner =
          create->destination.value_or(host_v1::BookmarkDestination()).owner;
      row.url = url_of(create->url);
      row.title = create->title.value_or(std::string());
      if (row.title.empty() &&
          create->empty_title == host_v1::EmptyTitle::kUseUrl) {
        row.title = row.url;
      }
      if (create->secondary) {
        row.secondary_url = url_of(create->secondary->url);
        row.secondary_title = create->secondary->title;
        row.layout = create->secondary->layout;
      }
      for (const host_v1::ExtraPane& pane : create->extra_panes) {
        row.extra_panes.push_back({url_of(pane.url), pane.title});
      }
      row.image_primary = create->asset.has_value();
      bookmarks.push_back(row);
      outcome->kind.emplace<host_v1::Outcome::kCreated>().ids = {row.id};
      return true;
    }
    if (const auto* rename =
            std::get_if<host_v1::Command::kRenameBookmark>(&command.kind)) {
      host_v1::BookmarkRow* row = FindBookmark(rename->id);
      if (!row) {
        reject(host_v1::RejectionCode::kNotFound);
      } else if (row->title == rename->title) {
        outcome->kind.emplace<host_v1::Outcome::kUnchanged>();
      } else {
        row->title = rename->title;
        outcome->kind.emplace<host_v1::Outcome::kChanged>();
      }
      return true;
    }
    if (const auto* edit =
            std::get_if<host_v1::Command::kEditBookmark>(&command.kind)) {
      host_v1::BookmarkRow* row = FindBookmark(edit->id);
      if (!row) {
        reject(host_v1::RejectionCode::kNotFound);
        return true;
      }
      const host_v1::BookmarkRow before = *row;
      if (edit->title) {
        row->title = *edit->title;
      }
      if (edit->url) {
        row->url = url_of(edit->url);
      }
      if (edit->layout) {
        const std::string* set =
            std::get_if<host_v1::TextPatch::kSet>(&edit->layout->kind);
        row->layout = set ? std::optional<std::string>(*set) : std::nullopt;
      }
      if (*row == before) {
        outcome->kind.emplace<host_v1::Outcome::kUnchanged>();
      } else {
        outcome->kind.emplace<host_v1::Outcome::kChanged>();
      }
      return true;
    }
    if (const auto* move =
            std::get_if<host_v1::Command::kMoveBookmarks>(&command.kind)) {
      std::string parent;
      if (!Parent(move->destination, &parent)) {
        reject(host_v1::RejectionCode::kInvalidParent);
        return true;
      }
      for (const std::string& id : move->ids) {
        host_v1::BookmarkRow* row = FindBookmark(id);
        if (!row) {
          reject(host_v1::RejectionCode::kNotFound);
          return true;
        }
        host_v1::BookmarkRow moved = *row;
        moved.parent = parent;
        moved.owner =
            move->destination.value_or(host_v1::BookmarkDestination()).owner;
        bookmarks.erase(bookmarks.begin() + (row - bookmarks.data()));
        bookmarks.push_back(moved);  // Index absent: appended.
      }
      outcome->kind.emplace<host_v1::Outcome::kChanged>();
      return true;
    }
    if (const auto* remove =
            std::get_if<host_v1::Command::kDeleteBookmarks>(&command.kind)) {
      std::set<std::string> gone(remove->ids.begin(), remove->ids.end());
      for (const std::string& id : remove->ids) {
        if (!FindBookmark(id)) {
          reject(host_v1::RejectionCode::kNotFound);
          return true;
        }
      }
      // The whole subtree (rows come after their parents).
      for (const host_v1::BookmarkRow& row : bookmarks) {
        if (row.parent && gone.count(*row.parent) != 0) {
          gone.insert(row.id);
        }
      }
      std::erase_if(bookmarks, [&gone](const host_v1::BookmarkRow& row) {
        return gone.count(row.id) != 0;
      });
      outcome->kind.emplace<host_v1::Outcome::kChanged>();
      return true;
    }
    return false;
  }

  // What the core does with EditRules, as far as the tests
  // need it: DC crates/phi-core/src/rules.rs plan (an edit of an id it has
  // not got is NOT_FOUND for the whole batch; an absent member keeps its
  // value; a create is appended to its target, or put at its index; a
  // delete of an id it has not got is ignored; RulesCreated names the new
  // ids). False for any other command.
  bool ApplyRules(const host_v1::Command& command, host_v1::Outcome* outcome) {
    const auto* batch =
        std::get_if<host_v1::Command::kEditRules>(&command.kind);
    if (!batch) {
      return false;
    }
    std::vector<host_v1::RuleRow> next = rules;
    const auto find = [&next](const std::string& id) {
      return std::find_if(
          next.begin(), next.end(),
          [&id](const host_v1::RuleRow& row) { return row.id == id; });
    };
    const auto write = [](host_v1::RuleRow& row,
                          const host_v1::RuleContent& c) {
      row.host = c.host;
      row.path_prefix = c.path_prefix;
      row.ask = c.ask;
    };
    for (const host_v1::RuleEdit& edit : batch->edits) {
      auto row = find(edit.id);
      if (row == next.end()) {
        outcome->kind.emplace<host_v1::Outcome::kRejected>().code =
            host_v1::RejectionCode::kNotFound;
        return true;
      }
      if (edit.content) {
        write(*row, *edit.content);
      }
      if (edit.target) {
        row->target = *edit.target;
      }
      if (edit.index) {
        Place(next, row - next.begin(), *edit.index);
      }
    }
    std::vector<std::string> created;
    for (const host_v1::RuleCreate& create : batch->creates) {
      host_v1::RuleRow row;
      row.id = "r" + std::to_string(++created_);
      write(row, create.content.value_or(host_v1::RuleContent()));
      row.target = create.target;
      next.push_back(row);
      if (create.index) {
        Place(next, next.size() - 1, *create.index);
      }
      created.push_back(row.id);
    }
    for (const std::string& id : batch->deletes) {
      auto row = find(id);
      if (row != next.end()) {
        next.erase(row);
      }
    }
    if (next == rules) {
      outcome->kind.emplace<host_v1::Outcome::kUnchanged>();
    } else if (!created.empty()) {
      outcome->kind.emplace<host_v1::Outcome::kRulesCreated>().ids = created;
    } else {
      outcome->kind.emplace<host_v1::Outcome::kChanged>();
    }
    rules = std::move(next);
    return true;
  }

  // Moves |rows|[at] to position |index| among its target's rows (the
  // end when the target has fewer).
  static void Place(std::vector<host_v1::RuleRow>& rows,
                    size_t at,
                    int64_t index) {
    const host_v1::RuleRow row = rows[at];
    rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(at));
    int64_t seen = 0;
    auto it = rows.begin();
    for (; it != rows.end(); ++it) {
      if (it->target == row.target && seen++ == index) {
        break;
      }
    }
    rows.insert(it, row);
  }

  // What the core does with a Pin command, as far as the tests
  // need it: the gates of DC crates/phi-store/src/data_pins.rs (a command
  // under another generation is STALE_SCOPE, an unknown row NOT_FOUND, a row
  // of another owner WRONG_OWNER), crates/phi-core/src/pins.rs (an edit
  // always sets needs_metadata with a url; equal values are Unchanged;
  // only_this_pane leaves the partner alone with its layout cleared).
  // False for any other command.
  bool ApplyPins(const host_v1::Command& command, host_v1::Outcome* outcome) {
    const auto reject = [outcome](host_v1::RejectionCode code) {
      outcome->kind.emplace<host_v1::Outcome::kRejected>().code = code;
    };
    const auto url_of = [](const std::optional<host_v1::UrlInput>& url) {
      return StoredUrlOf(url);
    };
    // The gates every Pin command of a row has.
    const auto row_of = [&](const std::string& id,
                            const std::optional<host_v1::PinOwner>& owner,
                            int64_t generation) -> host_v1::PinRow* {
      // A pending choice: STALE_SCOPE (recorded on the real core).
      if (generation != scope_generation || pin_pending) {
        reject(host_v1::RejectionCode::kStaleScope);
        return nullptr;
      }
      host_v1::PinRow* row = FindPin(id);
      if (!row) {
        reject(host_v1::RejectionCode::kNotFound);
        return nullptr;
      }
      if (row->owner != owner) {
        reject(host_v1::RejectionCode::kWrongOwner);
        return nullptr;
      }
      return row;
    };
    if (const auto* create =
            std::get_if<host_v1::Command::kCreatePins>(&command.kind)) {
      if (create->scope_generation != scope_generation || pin_pending) {
        reject(host_v1::RejectionCode::kStaleScope);
        return true;
      }
      std::vector<std::string> ids;
      for (size_t i = 0; i < create->entries.size(); ++i) {
        ids.push_back("P" + std::to_string(++created_));
      }
      for (size_t i = 0; i < create->entries.size(); ++i) {
        const host_v1::NewPin& entry = create->entries[i];
        host_v1::PinRow row;
        row.id = ids[i];
        row.owner = create->owner;
        row.title = entry.title;
        row.url = url_of(entry.url);
        row.needs_metadata = true;
        // A pair names its partner's batch position, a split of three or
        // four every member's (phi_host.proto NewPin).
        if (entry.partner && *entry.partner < ids.size()) {
          row.partner = ids[*entry.partner];
        }
        for (const uint32_t at : entry.panes) {
          if (at < ids.size()) {
            row.panes.push_back(ids[at]);
          }
        }
        row.layout = entry.layout;
        pins.push_back(row);  // Index absent: appended.
      }
      outcome->kind.emplace<host_v1::Outcome::kCreated>().ids = ids;
      return true;
    }
    if (const auto* edit =
            std::get_if<host_v1::Command::kEditPin>(&command.kind)) {
      host_v1::PinRow* row =
          row_of(edit->id, edit->owner, edit->scope_generation);
      if (!row) {
        return true;
      }
      const host_v1::PinRow before = *row;
      if (edit->title) {
        row->title = *edit->title;
      }
      if (edit->url) {
        row->url = url_of(edit->url);
        row->needs_metadata = true;
      }
      if (*row == before) {
        outcome->kind.emplace<host_v1::Outcome::kUnchanged>();
      } else {
        ++row->revision;
        outcome->kind.emplace<host_v1::Outcome::kChanged>();
      }
      return true;
    }
    if (const auto* remove =
            std::get_if<host_v1::Command::kDeletePin>(&command.kind)) {
      host_v1::PinRow* row =
          row_of(remove->id, remove->owner, remove->scope_generation);
      if (!row) {
        return true;
      }
      const std::optional<std::string> partner = row->partner;
      std::set<std::string> gone = {remove->id};
      // A split of three or four goes whole (only_this_pane is not used on
      // one here).
      if (!remove->only_this_pane) {
        gone.insert(row->panes.begin(), row->panes.end());
      }
      if (partner) {
        if (host_v1::PinRow* other = FindPin(*partner)) {
          if (remove->only_this_pane) {
            other->partner.reset();
            other->layout.reset();
          } else {
            gone.insert(*partner);
          }
        }
      }
      std::erase_if(pins, [&gone](const host_v1::PinRow& pin) {
        return gone.count(pin.id) != 0;
      });
      outcome->kind.emplace<host_v1::Outcome::kChanged>();
      return true;
    }
    // Within one owner only: `index` is a row of the owner's list without the
    // unit's rows (phi_host.proto TransferPin).
    if (const auto* move =
            std::get_if<host_v1::Command::kTransferPin>(&command.kind)) {
      const host_v1::PinRow* row =
          row_of(move->id, move->source, move->scope_generation);
      if (!row) {
        return true;
      }
      std::set<std::string> unit = {row->id};
      unit.insert(row->panes.begin(), row->panes.end());
      if (row->partner) {
        unit.insert(*row->partner);
      }
      const std::vector<host_v1::PinRow> before = pins;
      std::vector<host_v1::PinRow> moved;
      std::vector<host_v1::PinRow> rest;
      size_t at = before.size();
      int64_t index = 0;
      for (const host_v1::PinRow& pin : before) {
        if (unit.count(pin.id) != 0) {
          moved.push_back(pin);
          continue;
        }
        if (pin.owner == move->target && index++ == move->index) {
          at = rest.size();
        }
        rest.push_back(pin);
      }
      rest.insert(
          rest.begin() + static_cast<std::ptrdiff_t>(std::min(at, rest.size())),
          moved.begin(), moved.end());
      pins = std::move(rest);
      if (pins == before) {
        outcome->kind.emplace<host_v1::Outcome::kUnchanged>();
      } else {
        outcome->kind.emplace<host_v1::Outcome::kChanged>();
      }
      return true;
    }
    if (const auto* split =
            std::get_if<host_v1::Command::kSetPinSplit>(&command.kind)) {
      host_v1::PinRow* row =
          row_of(split->id, split->owner, split->scope_generation);
      if (!row) {
        return true;
      }
      const std::string* partner =
          std::get_if<host_v1::SetPinSplit::kPartner>(&split->split);
      host_v1::PinRow* other = partner ? FindPin(*partner) : nullptr;
      if (!other) {
        reject(host_v1::RejectionCode::kNotFound);
        return true;
      }
      std::optional<std::string> layout = row->layout;
      if (split->layout) {
        const std::string* set =
            std::get_if<host_v1::TextPatch::kSet>(&split->layout->kind);
        layout = set ? std::optional<std::string>(*set) : std::nullopt;
      }
      const host_v1::PinRow before = *row;
      row->partner = other->id;
      row->layout = layout;
      other->partner = row->id;
      other->layout = layout;
      if (*row == before) {
        outcome->kind.emplace<host_v1::Outcome::kUnchanged>();
      } else {
        outcome->kind.emplace<host_v1::Outcome::kChanged>();
      }
      return true;
    }
    return false;
  }

  // The scope commands (DC data_pin_scope.rs request / cancel,
  // data_pin_scope_conversion.rs apply): a request under the actual scope
  // and generation sets the pending choice (its transition is the
  // command's operation, its revision the answer's) and answers
  // PinScopeRequested; the target it has is Unchanged; Apply of the pending
  // choice converts, of none STALE_SCOPE; Cancel of the pending choice
  // drops it, of another STALE_REVISION. Each change names PINS before the
  // answer. False for any other command.
  bool ApplyScope(const host_v1::ExecuteCommand& execute, uint64_t ticket) {
    const host_v1::Command command =
        execute.command.value_or(host_v1::Command());
    host_v1::Outcome outcome;
    const auto reject = [&outcome](host_v1::RejectionCode code) {
      outcome.kind.emplace<host_v1::Outcome::kRejected>().code = code;
    };
    if (const auto* change =
            std::get_if<host_v1::Command::kChangePinScope>(&command.kind)) {
      if (change->source != pin_scope ||
          change->generation != scope_generation) {
        reject(host_v1::RejectionCode::kStaleScope);
      } else if (change->target == pin_scope && !pin_pending) {
        outcome.kind.emplace<host_v1::Outcome::kUnchanged>();
      } else {
        ++revision;
        host_v1::PendingPinScope& pending = pin_pending.emplace();
        pending.transition = execute.operation;
        pending.target = change->target;
        pending.desired_revision = revision;
        requested.push_back(pending);
        host_v1::PinScopeIntent& intent =
            outcome.kind.emplace<host_v1::Outcome::kPinScopeRequested>();
        intent.source = change->source;
        intent.target = change->target;
        intent.generation = change->generation;
        intent.preferred_profile = change->preferred_profile;
        intent.preferred_space = change->preferred_space;
        if (follower_applies) {
          Convert(follower_operation);
        }
        QueueChanged({host_v1::Family::kPins});
        if (follower_applies) {
          host_v1::PinScopeApplied applied;
          applied.operation = follower_operation;
          applied.revision = revision;
          QueuePinScopeApplied(applied);
        }
      }
      QueueOutcome(ticket, std::move(outcome));
      return true;
    }
    const auto* cancel =
        std::get_if<host_v1::Command::kCancelPinScope>(&command.kind);
    const auto* apply =
        std::get_if<host_v1::Command::kApplyPinScope>(&command.kind);
    if (!cancel && !apply) {
      return false;
    }
    const std::string& transition =
        cancel ? cancel->transition : apply->transition;
    const int64_t desired =
        cancel ? cancel->desired_revision : apply->desired_revision;
    if (!pin_pending || pin_pending->transition != transition ||
        pin_pending->desired_revision != desired) {
      reject(cancel ? host_v1::RejectionCode::kStaleRevision
                    : host_v1::RejectionCode::kStaleScope);
    } else {
      if (cancel) {
        pin_pending.reset();
        ++revision;
      } else {
        Convert(execute.operation);
      }
      QueueChanged({host_v1::Family::kPins});
      outcome.kind.emplace<host_v1::Outcome::kChanged>();
    }
    QueueOutcome(ticket, std::move(outcome));
    return true;
  }

  // The conversion of the pending choice under |operation|: every row is
  // copied to the owners convert_owners names, with a new id; copies of
  // one owner with the same title and url and no partner merge into one
  // (a widening, phi_host.proto OwnerPinIdChanges); a pair's copies name
  // each other. The scope, a new generation, no pending choice.
  void Convert(const std::string& operation) {
    const host_v1::PinScope target =
        pin_pending.value_or(host_v1::PendingPinScope()).target;
    const auto owners_of = [&](const host_v1::PinRow& row) {
      if (convert_owners) {
        return convert_owners(row, target);
      }
      const host_v1::PinOwner owner = row.owner.value_or(host_v1::PinOwner());
      std::string profile = "Default";
      if (const auto* named =
              std::get_if<host_v1::PinOwner::kProfile>(&owner.kind)) {
        profile = *named;
      } else if (const auto* space =
                     std::get_if<host_v1::PinOwner::kSpace>(&owner.kind)) {
        profile = space->profile;
      }
      switch (target) {
        case host_v1::PinScope::kApp:
          return std::vector<host_v1::PinOwner>{AppOwner()};
        case host_v1::PinScope::kSpace:
          return std::vector<host_v1::PinOwner>{PinSpaceOwner(profile, "")};
        default:
          return std::vector<host_v1::PinOwner>{ProfileOwner(profile)};
      }
    };
    std::vector<host_v1::PinRow> made;
    host_v1::PinIdChanges changes;
    changes.converted = true;
    // Each owner's changes; a new id by old id and owner is in them.
    const auto owner_entry = [&changes](const host_v1::PinOwner& owner) {
      for (host_v1::OwnerPinIdChanges& entry : changes.owners) {
        if (entry.owner == owner) {
          return &entry;
        }
      }
      host_v1::OwnerPinIdChanges& entry = changes.owners.emplace_back();
      entry.owner = owner;
      return &entry;
    };
    for (const host_v1::PinRow& row : pins) {
      for (const host_v1::PinOwner& owner : owners_of(row)) {
        std::string id;
        for (const host_v1::PinRow& other : made) {
          if (!row.partner && !other.partner && other.owner == owner &&
              other.title == row.title && other.url == row.url) {
            id = other.id;
          }
        }
        if (id.empty()) {
          host_v1::PinRow copy = row;
          copy.id = "C" + std::to_string(++created_);
          copy.owner = owner;
          made.push_back(copy);
          id = copy.id;
        }
        host_v1::PinIdChange change;
        change.old_id = row.id;
        change.new_id = id;
        owner_entry(owner)->changes.push_back(change);
      }
    }
    for (host_v1::PinRow& row : made) {
      if (!row.partner) {
        continue;
      }
      const std::string old_partner = row.partner.value_or(std::string());
      std::optional<std::string> partner;
      for (const host_v1::PinIdChange& change :
           owner_entry(row.owner.value_or(host_v1::PinOwner()))->changes) {
        if (change.old_id == old_partner) {
          partner = change.new_id;
        }
      }
      row.partner = partner;
      if (!partner) {
        row.layout.reset();
      }
    }
    pins = std::move(made);
    pin_scope = target;
    ++scope_generation;
    pin_pending.reset();
    ++revision;
    conversions[operation] = changes;
    last_conversion = operation;
  }

  host_v1::PinRow* FindPin(const std::string& id) {
    for (host_v1::PinRow& row : pins) {
      if (row.id == id) {
        return &row;
      }
    }
    return nullptr;
  }

  // phi_host.proto SetPinIcon: device-local; the same icon again is
  // UNCHANGED, an unknown Pin REFUSED with NOT_FOUND ("also for a
  // bookmark"); a change names PINS before the answer (DC
  // crates/phi-store/src/data_pin_icon.rs).
  void ApplyPinIcon(const host_v1::SetPinIcon& set, uint64_t ticket) {
    host_v1::PinIconSet answer;
    host_v1::PinRow* row = FindPin(set.pin);
    if (!row) {
      answer.outcome = host_v1::PinIconOutcome::kRefused;
      answer.rejection.emplace().code = host_v1::RejectionCode::kNotFound;
    } else if (row->icon == set.icon) {
      answer.outcome = host_v1::PinIconOutcome::kUnchanged;
    } else {
      row->icon = set.icon;
      ++row->revision;
      ++revision;
      QueueChanged({host_v1::Family::kPins});
      answer.outcome = host_v1::PinIconOutcome::kSet;
    }
    answer.revision = revision;
    QueueCompleted<host_v1::Completed::kPinIconSet>(ticket, answer);
  }

  // phi_host.proto MarkRowSeen: the later time is kept; a folder or an
  // unknown row is NOT_FOUND; a time that changed the row names BOOKMARKS
  // before the answer (DC crates/phi-store/src/data_last_seen.rs,
  // crates/phi-runtime/src/worker.rs announce_local).
  void ApplyMark(const host_v1::MarkRowSeen& mark, uint64_t ticket) {
    host_v1::RowSeen seen;
    if (host_v1::PinRow* pin = FindPin(mark.row)) {
      // A Pin's mark names PINS (DC data_pins.rs seen_gate).
      pin->last_seen_ms = std::max(pin->last_seen_ms.value_or(0), mark.seen_ms);
      ++pin->revision;
      ++revision;
      QueueChanged({host_v1::Family::kPins});
      seen.outcome = host_v1::RowSeenOutcome::kMarked;
      seen.revision = revision;
      QueueCompleted<host_v1::Completed::kRowSeen>(ticket, seen);
      return;
    }
    host_v1::BookmarkRow* row = FindBookmark(mark.row);
    if (!row || row->folder) {
      seen.outcome = host_v1::RowSeenOutcome::kRefused;
      seen.rejection.emplace().code = host_v1::RejectionCode::kNotFound;
    } else if (row->last_seen_ms && *row->last_seen_ms >= mark.seen_ms) {
      seen.outcome = host_v1::RowSeenOutcome::kUnchanged;
    } else {
      row->last_seen_ms = mark.seen_ms;
      ++row->revision;  // The row's revision moves with the mark.
      ++revision;
      QueueChanged({host_v1::Family::kBookmarks});
      seen.outcome = host_v1::RowSeenOutcome::kMarked;
    }
    seen.revision = revision;
    QueueCompleted<host_v1::Completed::kRowSeen>(ticket, seen);
  }

  host_v1::BookmarkRow* FindBookmark(const std::string& id) {
    for (host_v1::BookmarkRow& row : bookmarks) {
      if (row.id == id && row.parent) {
        return &row;
      }
    }
    return nullptr;
  }

  // The image flag and the revision of the Pin or (not a folder) bookmark
  // |id|; false when there is none (phi_host.proto RowImagesRow.found: "A
  // folder is none").
  bool ImageRow(const std::string& id,
                bool** flag,
                int64_t** row_revision,
                host_v1::Family* family) {
    if (host_v1::PinRow* pin = FindPin(id)) {
      *flag = &pin->image_primary;
      *row_revision = &pin->revision;
      *family = host_v1::Family::kPins;
      return true;
    }
    host_v1::BookmarkRow* row = FindBookmark(id);
    if (!row || row->folder) {
      return false;
    }
    *flag = &row->image_primary;
    *row_revision = &row->revision;
    *family = host_v1::Family::kBookmarks;
    return true;
  }

  // phi_host.proto SetRowImages: each write its own outcome; the same
  // image again is UNCHANGED, an unknown row or a folder REFUSED with
  // NOT_FOUND; a change moves the row's revision and names its family
  // before the answer, a batch that changes nothing tells nothing (DC
  // crates/phi-store/src/data_images.rs).
  void ApplyRowImages(const host_v1::SetRowImages& set, uint64_t ticket) {
    host_v1::RowImagesWritten written;
    std::vector<host_v1::Family> changed;
    for (const host_v1::RowImageWrite& write : set.writes) {
      host_v1::RowImageResult& result = written.results.emplace_back();
      bool* flag = nullptr;
      int64_t* row_revision = nullptr;
      host_v1::Family family = host_v1::Family::kPins;
      if (!ImageRow(write.row, &flag, &row_revision, &family)) {
        result.outcome = host_v1::RowImageOutcome::kRefused;
        result.rejection.emplace().code = host_v1::RejectionCode::kNotFound;
        continue;
      }
      const auto* asset =
          std::get_if<host_v1::RowImageWrite::kImage>(&write.change);
      host_v1::PaneImage image;
      if (asset) {
        image.kind.emplace<host_v1::PaneImage::kImage>(*asset);
      }
      const auto held = images.find(write.row);
      if (asset ? held != images.end() && held->second == image
                : held == images.end()) {
        result.outcome = host_v1::RowImageOutcome::kUnchanged;
        continue;
      }
      if (asset) {
        images[write.row] = image;
      } else {
        images.erase(write.row);
      }
      *flag = asset != nullptr;
      ++*row_revision;
      changed.push_back(family);
      result.outcome = host_v1::RowImageOutcome::kChanged;
    }
    if (!changed.empty()) {
      ++revision;
      QueueChanged(changed);
    }
    written.revision = revision;
    QueueCompleted<host_v1::Completed::kRowImagesWritten>(ticket, written);
  }

  // phi_host.proto ReadRowImages: each row in request order, found or not,
  // its revision and its primary image (|images|); |images_complete| is the
  // answer's complete.
  void ReadImages(const host_v1::ReadRowImages& read, uint64_t ticket) {
    host_v1::RowImages answer;
    answer.revision = revision;
    answer.complete = images_complete;
    for (const std::string& id : read.rows) {
      host_v1::RowImagesRow& row = answer.rows.emplace_back();
      bool* flag = nullptr;
      int64_t* row_revision = nullptr;
      host_v1::Family family = host_v1::Family::kPins;
      row.found = ImageRow(id, &flag, &row_revision, &family);
      if (!row.found) {
        continue;
      }
      row.revision = *row_revision;
      const auto held = images.find(id);
      if (held != images.end()) {
        row.primary = held->second;
      }
    }
    QueueCompleted<host_v1::Completed::kRowImages>(ticket, answer);
  }

  // The parent a destination names (DC bookmark_creation.rs plan_position):
  // the owner's root for use_root, a folder row for folder; false when
  // there is none.
  bool Parent(const std::optional<host_v1::BookmarkDestination>& destination,
              std::string* parent) {
    if (!destination || !destination->owner) {
      return false;
    }
    if (destination->parent.index() == host_v1::BookmarkDestination::kFolder) {
      const std::string& folder =
          std::get<host_v1::BookmarkDestination::kFolder>(destination->parent);
      const host_v1::BookmarkRow* row = FindBookmark(folder);
      if (!row || !row->folder || row->owner != destination->owner) {
        return false;
      }
      *parent = folder;
      return true;
    }
    for (const host_v1::BookmarkRow& row : bookmarks) {
      if (!row.parent && row.owner == destination->owner) {
        *parent = row.id;
        return true;
      }
    }
    return false;
  }

  // What the core does with FollowNativeProfiles (phi_host.proto): the
  // rows follow the framework's list (a profile not known is taken in, a
  // row not listed is no longer available), a change is announced with
  // PROFILES and SPACES before the answer. Other submissions: nothing.
  void Follow(const host_v1::Submission& submission, uint64_t ticket) {
    if (const auto* read = std::get_if<host_v1::Submission::kReadPinIdChanges>(
            &submission.work)) {
      const auto found = conversions.find(read->operation);
      QueueCompleted<host_v1::Completed::kPinIdChanges>(
          ticket,
          found == conversions.end() ? host_v1::PinIdChanges() : found->second);
      return;
    }
    if (std::get_if<host_v1::Submission::kReadLastPinScopeConversion>(
            &submission.work)) {
      host_v1::LastPinScopeConversion last;
      last.converted = !last_conversion.empty();
      last.operation = last_conversion;
      QueueCompleted<host_v1::Completed::kLastPinScopeConversion>(ticket, last);
      return;
    }
    if (submission.work.index() != host_v1::Submission::kFollowNativeProfiles) {
      return;
    }
    const host_v1::NativeProfileList list = ProfileAnswer(profiles_json);
    const host_v1::NativeProfiles* native =
        std::get_if<host_v1::NativeProfileList::kObserved>(&list.kind);
    host_v1::NativeProfilesFollowed followed;
    followed.outcome = host_v1::NativeProfilesOutcome::kUnavailable;
    if (native) {
      std::set<std::string> listed;
      for (const host_v1::NativeProfile& profile : native->profiles) {
        listed.insert(profile.id);
      }
      bool changed = false;
      for (host_v1::ProfileRow& row : profile_rows) {
        const bool available = listed.erase(row.id) > 0;
        changed |= available != row.available;
        row.available = available;
      }
      for (const std::string& id : listed) {
        profile_rows.push_back(ProfileRowOf(id));
        followed.taken_in.push_back(id);
        changed = true;
      }
      followed.outcome = changed ? host_v1::NativeProfilesOutcome::kChanged
                                 : host_v1::NativeProfilesOutcome::kUnchanged;
      if (changed) {
        ++revision;
        QueueChanged({host_v1::Family::kProfiles, host_v1::Family::kSpaces});
      }
    }
    QueueCompleted<host_v1::Completed::kNativeProfilesFollowed>(ticket,
                                                                followed);
  }

  host_v1::SpaceRow* Find(const std::string& id) {
    for (host_v1::SpaceRow& row : spaces) {
      if (row.id == id) {
        return &row;
      }
    }
    return nullptr;
  }

 private:
  template <size_t Index, class Member>
  static host_v1::Event EventOf(Member member) {
    host_v1::Event event;
    event.kind.emplace<Index>(std::move(member));
    return event;
  }

  void Queue(const host_v1::Event& event, bool pump = true) {
    core_.QueuePoll({runtime::CoreStatus::kOk, host_v1::Encode(event)});
    if (pump) {
      mount_->PumpStep();
    }
  }

  // Answers the submission just recorded and pumps the answer.
  void Answer() {
    if (submit_status_ != runtime::CoreStatus::kOk) {
      return;  // Not taken: no ticket, no answer.
    }
    const uint64_t ticket = ++accepted_;
    const std::vector<runtime::FakeCoreApi::Call> submits =
        core_.CallsOf("Submit");
    const std::optional<host_v1::Submission> submission =
        host_v1::Decode<host_v1::Submission>(submits.back().bytes);
    if (!submission) {
      return;
    }
    if (const auto* execute =
            std::get_if<host_v1::Submission::kExecute>(&submission->work)) {
      commands.push_back(*execute);
      if (on_execute) {
        on_execute(*execute, ticket);
      } else {
        Apply(*execute, ticket);
      }
      return;
    }
    if (const auto* mark =
            std::get_if<host_v1::Submission::kMarkRowSeen>(&submission->work)) {
      marks.push_back(*mark);
      if (on_execute) {
        on_execute(host_v1::ExecuteCommand(), ticket);
      } else {
        ApplyMark(*mark, ticket);
      }
      return;
    }
    if (const auto* icon =
            std::get_if<host_v1::Submission::kSetPinIcon>(&submission->work)) {
      pin_icons.push_back(*icon);
      if (on_execute) {
        on_execute(host_v1::ExecuteCommand(), ticket);
      } else {
        ApplyPinIcon(*icon, ticket);
      }
      return;
    }
    if (const auto* set = std::get_if<host_v1::Submission::kSetRowImages>(
            &submission->work)) {
      image_writes.push_back(*set);
      if (on_execute) {
        on_execute(host_v1::ExecuteCommand(), ticket);
      } else {
        ApplyRowImages(*set, ticket);
      }
      return;
    }
    if (const auto* read = std::get_if<host_v1::Submission::kReadRowImages>(
            &submission->work)) {
      image_reads.push_back(*read);
      if (on_execute) {
        on_execute(host_v1::ExecuteCommand(), ticket);
      } else {
        ReadImages(*read, ticket);
      }
      return;
    }
    if (const auto* deletion =
            std::get_if<host_v1::Submission::kDeleteSpace>(&submission->work)) {
      deletes.push_back(*deletion);
      StartDeletion(*deletion, ticket);
      return;
    }
    if (submission->work.index() != host_v1::Submission::kRead) {
      others.push_back(*submission);
      if (on_submission) {
        on_submission(*submission, ticket);
      } else {
        Follow(*submission, ticket);
      }
      return;
    }
    const host_v1::ReadSnapshot* read =
        std::get_if<host_v1::Submission::kRead>(&submission->work);
    if (!read) {
      return;
    }
    host_v1::Snapshot snapshot;
    snapshot.store = kStore;
    snapshot.revision = revision;
    switch (read->family) {
      case host_v1::Family::kSettings: {
        host_v1::SettingRow row;
        row.key = host_v1::SettingKey::kTheme;
        row.value.emplace<host_v1::SettingRow::kText>("default");
        // An account with its first rows: no InitializeAccount.
        snapshot.content.emplace<host_v1::Snapshot::kSettings>()
            .settings.push_back(row);
        break;
      }
      case host_v1::Family::kSpaces: {
        host_v1::SpacesSnapshot& listed =
            snapshot.content.emplace<host_v1::Snapshot::kSpaces>();
        listed.spaces = spaces;
        listed.default_space = default_space;
        break;
      }
      case host_v1::Family::kProfiles:
        snapshot.content.emplace<host_v1::Snapshot::kProfiles>().profiles =
            profile_rows;
        break;
      case host_v1::Family::kPins: {
        host_v1::PinsSnapshot& listed =
            snapshot.content.emplace<host_v1::Snapshot::kPins>();
        listed.scope = pin_scope;
        listed.scope_generation = scope_generation;
        listed.pending = pin_pending;
        listed.pins = pins;
        break;
      }
      case host_v1::Family::kBookmarks:
        snapshot.content.emplace<host_v1::Snapshot::kBookmarks>().bookmarks =
            bookmarks;
        break;
      default:
        snapshot.content.emplace<host_v1::Snapshot::kRules>().rules = rules;
        break;
    }
    QueueCompleted<host_v1::Completed::kSnapshot>(ticket, std::move(snapshot));
  }

  // The deletion that waits for the host's answer to an effect.
  struct Waiting {
    uint64_t ticket = 0;
    std::string operation;
    std::string space;
    bool hiding = false;  // Waits for the hide, else for the observation.
  };

  template <size_t Index, class Member>
  void QueueEffect(Member member) {
    host_v1::Effect effect;
    host_v1::EffectToken token;
    token.mount = 1;
    token.serial = ++effect_serial_;
    effect.token = token;
    effect.kind.emplace<Index>(std::move(member));
    Queue(EventOf<host_v1::Event::kEffect>(std::move(effect)));
  }
  void QueueHide(const Waiting& waiting, bool lookup) {
    host_v1::HideSpace hide;
    hide.operation = waiting.operation;
    hide.space = waiting.space;
    hide.profile = "Default";
    hide.lookup = lookup;
    QueueEffect<host_v1::Effect::kHideSpace>(std::move(hide));
  }
  void QueueDeletion(uint64_t ticket, host_v1::SpaceDeletionState state) {
    host_v1::SpaceDeletion deletion;
    deletion.state = state;
    if (state == host_v1::SpaceDeletionState::kDeleted) {
      deletion.revision = revision;
    }
    QueueCompleted<host_v1::Completed::kSpaceDeletion>(ticket, deletion);
  }
  void QueueDeletionAnswer(uint64_t ticket) {
    host_v1::Completed completed =
        deletion_answer.value_or(host_v1::Completed());
    completed.ticket = ticket;
    Queue(EventOf<host_v1::Event::kCompleted>(std::move(completed)));
  }

  // worker.rs delete_space: a new operation is reviewed (ObserveSpace); one
  // with a finished record answers from it; one whose record is UNKNOWN is
  // looked up (HideSpace with lookup).
  void StartDeletion(const host_v1::DeleteSpace& deletion, uint64_t ticket) {
    Waiting waiting{ticket, deletion.operation, deletion.space, false};
    const auto record = records.find(deletion.operation);
    if (record != records.end()) {
      if (record->second.stage != host_v1::SpaceDeletionState::kUnknown) {
        QueueDeletion(ticket, record->second.stage);
        return;
      }
      if (lookup_answer) {
        host_v1::Completed completed = *lookup_answer;
        completed.ticket = ticket;
        Queue(EventOf<host_v1::Event::kCompleted>(std::move(completed)));
        return;
      }
      waiting.hiding = true;
      waiting_ = waiting;
      QueueHide(waiting, /*lookup=*/true);
      return;
    }
    if (deletion_answer && !deletion_answer_after_dispatch) {
      QueueDeletionAnswer(ticket);
      return;
    }
    waiting_ = waiting;
    host_v1::ObserveSpace observe;
    observe.space = deletion.space;
    QueueEffect<host_v1::Effect::kObserveSpace>(std::move(observe));
  }

  // worker.rs answer: the observation decides the dispatch (the record is
  // written, the four families announced, then HideSpace); the hide's
  // answer finishes it.
  void AnswerEffect(std::string_view bytes) {
    const std::optional<host_v1::EffectCompletion> answer =
        host_v1::Decode<host_v1::EffectCompletion>(bytes);
    if (!answer || !waiting_) {
      return;
    }
    effect_answers.push_back(*answer);
    Waiting waiting = *waiting_;
    waiting_.reset();
    if (!waiting.hiding) {
      const auto* observed =
          std::get_if<host_v1::EffectCompletion::kSpaceObserved>(
              &answer->result);
      if (!observed ||
          !std::get_if<host_v1::SpaceObserved::kPresent>(&observed->kind)) {
        host_v1::StoreError error;
        error.code = host_v1::StoreErrorCode::kRecoveryRequired;
        QueueCompleted<host_v1::Completed::kFailed>(waiting.ticket, error);
        return;
      }
      if (review != host_v1::SpaceDeletionState::kUnspecified) {
        QueueDeletion(waiting.ticket, review);
        return;
      }
      records[waiting.operation] = {waiting.space,
                                    host_v1::SpaceDeletionState::kUnknown};
      ++revision;
      QueueChanged({host_v1::Family::kSpaces, host_v1::Family::kPins,
                    host_v1::Family::kBookmarks, host_v1::Family::kRules});
      if (end_before_hide) {
        QueueClosed();
        return;
      }
      waiting.hiding = true;
      waiting_ = waiting;
      QueueHide(waiting, /*lookup=*/false);
      return;
    }
    const auto* hidden =
        std::get_if<host_v1::EffectCompletion::kSpaceHidden>(&answer->result);
    const host_v1::SpaceHideOutcome outcome =
        hidden ? hidden->outcome : host_v1::SpaceHideOutcome::kUnknown;
    if (deletion_answer) {
      QueueDeletionAnswer(waiting.ticket);
      return;
    }
    Record& record = records[waiting.operation];
    if (outcome == host_v1::SpaceHideOutcome::kHidden) {
      record.stage = host_v1::SpaceDeletionState::kDeleted;
      for (auto it = spaces.begin(); it != spaces.end(); ++it) {
        if (it->id == waiting.space) {
          spaces.erase(it);
          break;
        }
      }
      // data_default_space.rs deletion_handoff: the first successor.
      if (default_space == waiting.space && !spaces.empty()) {
        default_space = spaces.front().id;
      }
    } else if (outcome == host_v1::SpaceHideOutcome::kNotHidden) {
      record.stage = host_v1::SpaceDeletionState::kNotDeleted;
    }
    ++revision;
    QueueChanged({host_v1::Family::kSpaces, host_v1::Family::kPins,
                  host_v1::Family::kBookmarks, host_v1::Family::kRules});
    QueueDeletion(waiting.ticket, record.stage);
  }

  std::optional<Waiting> waiting_;
  uint64_t effect_serial_ = 0;
  DataCoreAccount account_;
  runtime::FakeCoreApi core_;
  FakeShellHost shell_;
  MountRegistry registry_;
  std::shared_ptr<DataCoreMount> mount_;
  runtime::CoreStatus submit_status_ = runtime::CoreStatus::kOk;
  uint64_t accepted_ = 0;
  int created_ = 0;
};

class DestroyingObserver final : public SpaceSourceObserver {
 public:
  explicit DestroyingObserver(std::unique_ptr<SpaceSource>* source)
      : source_(source) {}
  void OnStoreChanged(const StoreChange& change) override {
    ++calls;
    spaces = change.spaces;
    source_->reset();
  }
  int calls = 0;
  bool spaces = false;

 private:
  std::unique_ptr<SpaceSource>* source_;
};

// read_model.h Listener and space_host.h SetObserver: the owner may
// destroy the source from inside OnStoreChanged (an account switch the
// notice led to); nothing of the source or its model is touched after the
// call (--sanitize: no use after free).
TEST(DataCoreSourceLifetimeTest, AnObserverMayDestroyTheSource) {
  const fs::path dir =
      fs::temp_directory_path() /
      ("phi_data_core_source_lifetime_" + std::to_string(::getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  {
    OneThreadMount core(dir.string());
    ASSERT_NE(nullptr, core.mount());
    SpaceInfo built_in;
    built_in.id = "built-in";
    std::unique_ptr<SpaceSource> source =
        DataCoreSourceOver(core.mount(), core.account(), built_in);
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    ASSERT_EQ("Default", source->LoadSpaces()[0].name);
    DestroyingObserver observer(&source);
    source->SetObserver(&observer);
    core.spaces[0].name = "Work";
    core.ChangeSpaces([&] { return observer.calls > 0; });
    EXPECT_EQ(1, observer.calls);
    EXPECT_TRUE(observer.spaces);
    EXPECT_EQ(nullptr, source);
  }
  fs::remove_all(dir);
}

// --- Space writes through the core ---
//
// The contract: space_host.h (each write's answer, the observer's "never
// from inside a call into the source"), phi_host.proto (ExecuteCommand,
// CreateSpace, EditSpace, RebindSpace, Outcome, Completed, Changed before
// the command's Completed); a write waits for the core, a BUSY submit is
// refused with one line, and the notice of the shell's own write is
// delivered after the call. Mac does not write through the data core: no
// Mac behaviour is claimed here.

// The command a submission carried (an empty one when it had none).
host_v1::Command CommandOf(const host_v1::ExecuteCommand& execute) {
  return execute.command.value_or(host_v1::Command());
}

// A Space as the New Space form makes it (space_source_contract.h NewSpace).
SpaceInfo NewSpaceInfo(const std::string& name) {
  SpaceInfo info;
  info.name = name;
  info.color = "#8AE25A";
  info.icon = "phi:phi-icon-mail";
  info.theme = "mint";
  info.profile_id = "Work";
  return info;
}

std::string ReadFileText(const fs::path& file) {
  std::ifstream in(file);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

class CountingObserver final : public SpaceSourceObserver {
 public:
  void OnStoreChanged(const StoreChange& change) override {
    ++calls;
    if (in_call) {
      ++during_call;
    }
    last = change;
    if (on_change) {
      on_change();
    }
  }
  SpaceHold Holds(const std::string& space_id) const override {
    if (on_holds) {
      on_holds(space_id);
    }
    return hold;
  }
  // The ends the source tells, and those told inside a call.
  void OnStoreEnded() override {
    ++ended;
    if (in_call) {
      ++ended_during_call;
    }
  }
  int ended = 0;
  int ended_during_call = 0;
  // Run at each notice, after it was counted.
  std::function<void()> on_change;
  bool in_call = false;
  int calls = 0;
  int during_call = 0;
  StoreChange last;
  // What the shell answers when asked whether it holds a Space, and a hook
  // run then.
  SpaceHold hold = SpaceHold::kNone;
  std::function<void(const std::string&)> on_holds;
};

// One account over the scripted core with a second Space "s2" (profile
// Default), its source loaded and observed.
class WriteHarness {
 public:
  explicit WriteHarness(
      const std::string& dir,
      const std::function<void(OneThreadMount&)>& before_load = nullptr)
      : core(dir) {
    if (before_load) {
      before_load(core);
    }
    // The account's layout (port::OpenAccountStore makes it for the client).
    fs::create_directories(fs::path(dir) / "defaults");
    host_v1::SpaceRow s2;
    s2.id = "s2";
    s2.profile = "Default";
    s2.name = "Two";
    s2.color_hex = "#112233";
    s2.icon_name = "icon-s2";
    core.spaces.push_back(s2);
    // The bookmark trees: the default Space's "F" { "b" }, "a"
    // and the split "sp"; s2's folder "g" and page "c".
    const host_v1::SpaceOwner home = SpaceOwner("Default", "");
    const host_v1::SpaceOwner two = SpaceOwner("Default", "s2");
    host_v1::BookmarkRow split = Row("sp", "root-d", home, false);
    split.secondary_url = "http://127.0.0.1/second";
    split.layout = "vertical";
    core.bookmarks = {Row("root-d", std::nullopt, home, true),
                      Row("f", "root-d", home, true),
                      Row("b", "f", home, false),
                      Row("a", "root-d", home, false),
                      split,
                      Row("root-s2", std::nullopt, two, true),
                      Row("g", "root-s2", two, true),
                      Row("c", "root-s2", two, false)};
    // The rules: one of the default Space, two of s2, one of
    // the generic Incognito.
    core.rules = {Rule("rd", host_v1::RuleTarget::kDefaultSpace),
                  Rule("r2", host_v1::RuleTarget::kSpace, "s2"),
                  Rule("r3", host_v1::RuleTarget::kSpace, "s2"),
                  Rule("ri", host_v1::RuleTarget::kIncognito)};
    SpaceInfo built_in;
    built_in.id = "built-in";
    source = DataCoreSourceOver(core.mount(), core.account(), built_in);
    source->SetObserver(&observer);
  }
  ~WriteHarness() {
    source->SetObserver(nullptr);
    source.reset();
  }

  // Runs |call| as the controller would, marking the observer's calls that
  // come from inside it; the log it wrote is returned.
  std::string Call(const std::function<void()>& call) {
    testing::internal::CaptureStderr();
    observer.in_call = true;
    call();
    observer.in_call = false;
    return testing::internal::GetCapturedStderr();
  }
  // The UI thread's later tasks (the mount's drain).
  void RunTasks() { core.shell().RunAnyThreadTasks(); }

  std::vector<std::string> Ids() {
    std::vector<std::string> ids;
    for (const SpaceInfo& info : source->LoadSpaces()) {
      ids.push_back(info.id);
    }
    return ids;
  }

  OneThreadMount core;
  CountingObserver observer;
  std::unique_ptr<SpaceSource> source;
};

class DataCoreWriteTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = fs::temp_directory_path() /
           ("phi_data_core_write_" + std::to_string(::getpid()) + "_" +
            testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(dir_);
    fs::create_directories(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }

  std::string Dir() const { return dir_.string(); }

  fs::path dir_;
};

size_t Count(const std::string& text, const std::string& part) {
  size_t count = 0;
  for (size_t at = text.find(part); at != std::string::npos;
       at = text.find(part, at + part.size())) {
    ++count;
  }
  return count;
}

TEST_F(DataCoreWriteTest, ARenameIsShownWhenTheCallReturns) {
  WriteHarness h(Dir());
  bool updated = false;
  const std::string log = h.Call(
      [&] { updated = h.source->UpdateSpace("s2", "Renamed", std::nullopt); });
  EXPECT_TRUE(updated);
  EXPECT_EQ("", log);
  // The re-read the command's Changed asked for was installed before the
  // call returned (RefreshSpaces right after it sees it).
  EXPECT_EQ("Renamed", h.source->LoadSpaces()[1].name);
  EXPECT_EQ("icon-s2", h.source->LoadSpaces()[1].icon);
  ASSERT_EQ(1u, h.core.commands.size());
  const host_v1::ExecuteCommand& sent = h.core.commands[0];
  EXPECT_EQ(16u, sent.operation.size());
  EXPECT_EQ(kStore, sent.store);
  EXPECT_FALSE(sent.expected_revision.has_value());
  const host_v1::Command command = CommandOf(sent);
  const auto* edit = std::get_if<host_v1::Command::kEditSpace>(&command.kind);
  ASSERT_NE(nullptr, edit);
  EXPECT_EQ("s2", edit->space);
  EXPECT_EQ(std::optional<std::string>("Renamed"), edit->name);
  // "An absent member keeps its value" (phi_host.proto EditSpace).
  EXPECT_FALSE(edit->color_hex.has_value());
  EXPECT_FALSE(edit->icon_name.has_value());
}

TEST_F(DataCoreWriteTest, TheNoticeOfAWriteComesAfterTheCallReturns) {
  WriteHarness h(Dir());
  h.Call([&] { h.source->UpdateSpace("s2", std::nullopt, "phi:mail"); });
  EXPECT_EQ(0, h.observer.during_call);
  EXPECT_EQ(0, h.observer.calls);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.spaces);
  EXPECT_EQ("phi:mail", h.source->LoadSpaces()[1].icon);
  ASSERT_EQ(1u, h.core.commands.size());
  const host_v1::Command command = CommandOf(h.core.commands[0]);
  const auto* edit = std::get_if<host_v1::Command::kEditSpace>(&command.kind);
  ASSERT_NE(nullptr, edit);
  EXPECT_FALSE(edit->name.has_value());
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);  // Once.
}

// The old store: equal values are a write that succeeds (phi_local_store.cc
// UpdateSpace); the core answers Unchanged and names no family.
TEST_F(DataCoreWriteTest, AnUnchangedEditIsTrue) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kUnchanged>();
    h.core.QueueOutcome(ticket, outcome);
  };
  bool updated = false;
  const std::string log = h.Call(
      [&] { updated = h.source->UpdateSpace("s2", "Two", std::nullopt); });
  EXPECT_TRUE(updated);
  EXPECT_EQ("", log);
  h.RunTasks();
  EXPECT_EQ(0, h.observer.calls);
}

// What the old store refuses at once is refused without a submission.
TEST_F(DataCoreWriteTest, ThePreChecksSubmitNothing) {
  WriteHarness h(Dir());
  SpaceInfo profileless = NewSpaceInfo("P");
  profileless.profile_id.clear();
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->UpdateSpace("nope", "x", std::nullopt));
    EXPECT_TRUE(h.source->UpdateSpace("s2", std::nullopt, std::nullopt));
    EXPECT_EQ("", h.source->CreateSpace(profileless, ""));
    EXPECT_FALSE(h.source->ChangeSpaceProfile("default-space", "Work"));
    EXPECT_FALSE(h.source->ChangeSpaceProfile("nope", "Work"));
    EXPECT_FALSE(h.source->ChangeSpaceProfile("s2", ""));
    EXPECT_FALSE(h.source->ChangeSpaceProfile("s2", "Default"));
    EXPECT_FALSE(h.source->SetSpaceTheme("nope", "coral"));
    // Neither has a row in the core (Mac DataCoreSpaceThemes.swift:147-158).
    EXPECT_FALSE(h.source->SetSpaceTheme("space.incognito", "coral"));
    EXPECT_FALSE(h.source->SetSpaceTheme("agentspace-1", "coral"));
  });
  EXPECT_EQ("", log);
  EXPECT_TRUE(h.core.commands.empty());
}

TEST_F(DataCoreWriteTest, ACreatedSpaceIsListedAfterItsAnchorWithItsTheme) {
  WriteHarness h(Dir());
  std::string id;
  const std::string log = h.Call([&] {
    id = h.source->CreateSpace(NewSpaceInfo("Fresh"), "default-space");
  });
  EXPECT_EQ("", log);
  // The core's id (Outcome.space_created), not one the client made.
  EXPECT_EQ("S1", id);
  EXPECT_EQ((std::vector<std::string>{"default-space", "S1", "s2"}), h.Ids());
  const SpaceInfo made = h.source->LoadSpaces()[1];
  EXPECT_EQ("Fresh", made.name);
  EXPECT_EQ("Work", made.profile_id);
  EXPECT_EQ("mint", made.theme);
  // Two writes: the Space, then its theme (Mac CreateSpacePanel.swift:453).
  ASSERT_EQ(2u, h.core.commands.size());
  const host_v1::Command themed = CommandOf(h.core.commands[1]);
  const auto* theme =
      std::get_if<host_v1::Command::kSetSpaceTheme>(&themed.kind);
  ASSERT_NE(nullptr, theme);
  EXPECT_EQ("S1", theme->space);
  if (!theme->pinned) {
    FAIL() << "no theme pinned";
  }
  EXPECT_EQ("mint", theme->pinned->theme);
  EXPECT_EQ("#8AE25A", theme->pinned->resolved_color_hex);
  EXPECT_FALSE(theme->keep_palette);
  const host_v1::Command command = CommandOf(h.core.commands[0]);
  const auto* create =
      std::get_if<host_v1::Command::kCreateSpace>(&command.kind);
  ASSERT_NE(nullptr, create);
  EXPECT_EQ("Work", create->profile);
  EXPECT_EQ("Fresh", create->name);
  EXPECT_EQ("#8AE25A", create->color_hex);
  EXPECT_EQ("phi:phi-icon-mail", create->icon_name);
  EXPECT_EQ("Bookmarks", create->root_title);  // DataCoreAccount.root_title.
  EXPECT_EQ(std::optional<std::string>("default-space"), create->after);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
}

// "Absent ... the new Space is appended" (phi_host.proto CreateSpace.after).
TEST_F(DataCoreWriteTest, ACreateWithoutAnAnchorSendsNone) {
  WriteHarness h(Dir());
  h.Call([&] { h.source->CreateSpace(NewSpaceInfo("Last"), ""); });
  ASSERT_EQ(2u, h.core.commands.size());
  const host_v1::Command command = CommandOf(h.core.commands[0]);
  const auto* create =
      std::get_if<host_v1::Command::kCreateSpace>(&command.kind);
  ASSERT_NE(nullptr, create);
  EXPECT_FALSE(create->after.has_value());
  EXPECT_EQ("S1", h.Ids().back());
}

TEST_F(DataCoreWriteTest, AReboundSpaceShowsItsNewProfile) {
  WriteHarness h(Dir());
  bool changed = false;
  const std::string log =
      h.Call([&] { changed = h.source->ChangeSpaceProfile("s2", "Work"); });
  EXPECT_TRUE(changed);
  EXPECT_EQ("", log);
  EXPECT_EQ("Work", h.source->LoadSpaces()[1].profile_id);
  ASSERT_EQ(1u, h.core.commands.size());
  const host_v1::Command command = CommandOf(h.core.commands[0]);
  const auto* rebind =
      std::get_if<host_v1::Command::kRebindSpace>(&command.kind);
  ASSERT_NE(nullptr, rebind);
  EXPECT_EQ("s2", rebind->space);
  EXPECT_EQ("Work", rebind->profile);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
}

// A Completed of another ticket that arrives while the write waits is not
// the write's answer: a refusal of someone else's command does
// not make the rename fail.
TEST_F(DataCoreWriteTest, AnotherTicketsCompletedIsNotTheWritesAnswer) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    host_v1::Outcome rejected;
    rejected.kind.emplace<host_v1::Outcome::kRejected>().code =
        host_v1::RejectionCode::kNotFound;
    h.core.QueueOutcome(ticket + 1000, rejected);
    h.core.Apply(execute, ticket);
  };
  bool updated = false;
  const std::string log = h.Call(
      [&] { updated = h.source->UpdateSpace("s2", "Renamed", std::nullopt); });
  EXPECT_TRUE(updated);
  EXPECT_EQ("", log);
  EXPECT_EQ("Renamed", h.source->LoadSpaces()[1].name);
}

// A Completed of a sync
// kind whose ticket the source never submitted changes nothing of the
// source; at most the applied-ids read goes out again (OnCompleted, by
// design). Guard test.
TEST_F(DataCoreWriteTest, AnUnknownTicketsSyncCompletedLeavesTheSourceAlone) {
  WriteHarness h(Dir());
  h.RunTasks();
  const std::vector<SpaceInfo> before = h.source->LoadSpaces();
  const int calls = h.observer.calls;
  const size_t submits = h.core.core().CallsOf("Submit").size();
  host_v1::SetupState state;
  state.stage = host_v1::SetupStage::kNotBegun;
  const std::string log = h.Call([&] {
    h.core.QueueCompleted<host_v1::Completed::kSetupState>(9999, state);
    h.RunTasks();
  });
  EXPECT_EQ("", log);
  EXPECT_EQ(before, h.source->LoadSpaces());
  EXPECT_EQ(calls, h.observer.calls);
  const std::vector<runtime::FakeCoreApi::Call> all =
      h.core.core().CallsOf("Submit");
  for (size_t i = submits; i < all.size(); ++i) {
    const std::optional<host_v1::Submission> submission =
        host_v1::Decode<host_v1::Submission>(all[i].bytes);
    if (!submission) {
      ADD_FAILURE() << "submission " << i << " does not decode";
      continue;
    }
    EXPECT_EQ(host_v1::Submission::kReadPinIdChanges, submission->work.index());
  }
}

// The command of the |index|th submission as a SetSpaceTheme.
host_v1::SetSpaceTheme ThemeCommandOf(const WriteHarness& h, size_t index) {
  EXPECT_LT(index, h.core.commands.size());
  if (index >= h.core.commands.size()) {
    return host_v1::SetSpaceTheme();
  }
  const host_v1::Command command = CommandOf(h.core.commands[index]);
  const auto* theme =
      std::get_if<host_v1::Command::kSetSpaceTheme>(&command.kind);
  EXPECT_NE(nullptr, theme) << "command " << index;
  return theme ? *theme : host_v1::SetSpaceTheme();
}

fs::path DefaultsFileOf(const std::string& account_dir) {
  return fs::path(account_dir) / "defaults" / "account_defaults.json";
}

// A theme the user chooses is one SetSpaceTheme with the colour it resolves
// to, and the palette goes (Mac SpaceManager.swift:7377-7396).
TEST_F(DataCoreWriteTest, AThemeIsWrittenThroughTheCoreWithItsColour) {
  WriteHarness h(Dir());
  bool set = false;
  const std::string log =
      h.Call([&] { set = h.source->SetSpaceTheme("s2", "coral"); });
  EXPECT_TRUE(set);
  EXPECT_EQ("", log);
  EXPECT_EQ("coral", h.source->LoadSpaces()[1].theme);
  EXPECT_EQ("#FF6666", h.source->LoadSpaces()[1].color);
  ASSERT_EQ(1u, h.core.commands.size());
  const host_v1::SetSpaceTheme sent = ThemeCommandOf(h, 0);
  EXPECT_EQ("s2", sent.space);
  if (!sent.pinned) {
    FAIL() << "no theme pinned";
  }
  EXPECT_EQ("coral", sent.pinned->theme);
  EXPECT_EQ("#FF6666", sent.pinned->resolved_color_hex);
  EXPECT_FALSE(sent.keep_palette);
  // Nothing of it in the account defaults.
  EXPECT_EQ(std::string::npos,
            ReadFileText(DefaultsFileOf(Dir())).find("coral"));
  // The notice follows the call, as every write's.
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.spaces);
}

// The colour is the theme's in the appearance the device's choice names,
// read at each write: dark for Dark (2), light for System (0) and Light (1).
TEST_F(DataCoreWriteTest, TheThemesColourFollowsTheAppearanceChoice) {
  // The account directory as the client lays it out, so that the device's
  // preference file is where the source looks: <user data dir>/Phi.
  const fs::path account = fs::path(Dir()) / "Phi" / "users" / "guest";
  WriteHarness h(account.string());
  const fs::path preferences = fs::path(Dir()) / "Phi" / "PhiPreferences.json";
  const std::vector<std::pair<int, std::string>> expected = {
      {2, "#380B0B"}, {1, "#FF6666"}, {0, "#FF6666"}};
  for (const auto& [choice, colour] : expected) {
    std::ofstream(preferences)
        << R"({"PhiUserAppearanceChoice":)" << choice << "}";
    h.Call([&] { EXPECT_TRUE(h.source->SetSpaceTheme("s2", "coral")); });
    EXPECT_EQ(colour, h.source->LoadSpaces()[1].color) << choice;
  }
}

// Every built-in theme's two overlay colours (ui/src/app/themes.ts:47-56,
// Mac ThemedColors.swift windowOverlayBackground).
TEST_F(DataCoreWriteTest, EveryBuiltInThemeHasItsTwoColours) {
  const fs::path account = fs::path(Dir()) / "Phi" / "users" / "guest";
  WriteHarness h(account.string());
  const fs::path preferences = fs::path(Dir()) / "Phi" / "PhiPreferences.json";
  const std::vector<std::array<std::string, 3>> themes = {
      {"pure", "#FFFFFF", "#383838"},  {"mint", "#8AE25A", "#1B380B"},
      {"mist", "#66CCFF", "#0B2938"},  {"aqua", "#5BDEE3", "#0B3738"},
      {"iris", "#7566FF", "#100B38"},  {"petal", "#D966FF", "#2D0B38"},
      {"coral", "#FF6666", "#380B0B"}, {"amber", "#FFD966", "#382D0B"}};
  for (const auto& [theme, light, dark] : themes) {
    std::ofstream(preferences) << R"({"PhiUserAppearanceChoice":1})";
    h.Call([&] { EXPECT_TRUE(h.source->SetSpaceTheme("s2", theme)); });
    EXPECT_EQ(light, h.source->LoadSpaces()[1].color) << theme;
    std::ofstream(preferences) << R"({"PhiUserAppearanceChoice":2})";
    h.Call([&] { EXPECT_TRUE(h.source->SetSpaceTheme("s2", theme)); });
    EXPECT_EQ(dark, h.source->LoadSpaces()[1].color) << theme;
  }
}

TEST_F(DataCoreWriteTest, AnUnchangedThemeIsTrue) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kUnchanged>();
    h.core.QueueOutcome(ticket, outcome);
  };
  bool set = false;
  const std::string log =
      h.Call([&] { set = h.source->SetSpaceTheme("s2", "coral"); });
  EXPECT_TRUE(set);
  EXPECT_EQ("", log);
}

// The Space is made, its theme is not taken: it stays without one.
TEST_F(DataCoreWriteTest, ANewSpaceWhoseThemeIsRefusedStays) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    if (execute.command &&
        std::get_if<host_v1::Command::kSetSpaceTheme>(&execute.command->kind)) {
      host_v1::Outcome rejected;
      rejected.kind.emplace<host_v1::Outcome::kRejected>().code =
          host_v1::RejectionCode::kUnavailableOwner;
      h.core.QueueOutcome(ticket, rejected);
      return;
    }
    h.core.Apply(execute, ticket);
  };
  std::string id;
  const std::string log =
      h.Call([&] { id = h.source->CreateSpace(NewSpaceInfo("Fresh"), ""); });
  EXPECT_EQ("S1", id);
  EXPECT_EQ("S1", h.Ids().back());
  EXPECT_EQ("", h.source->LoadSpaces().back().theme);
  EXPECT_EQ(2u, h.core.commands.size());
  EXPECT_NE(std::string::npos,
            log.find("SetSpaceTheme was not written (rejected 10)"))
      << log;
  EXPECT_NE(std::string::npos,
            log.find("the theme of the new Space is not kept"))
      << log;
}

// A new Space without a theme gets no second write.
TEST_F(DataCoreWriteTest, ANewSpaceWithoutAThemeSendsNone) {
  WriteHarness h(Dir());
  SpaceInfo plain = NewSpaceInfo("Plain");
  plain.theme.clear();
  h.Call([&] { h.source->CreateSpace(plain, ""); });
  EXPECT_EQ(1u, h.core.commands.size());
}

// A theme another device or the core changed reaches the strip with the
// SPACES notice.
TEST_F(DataCoreWriteTest, AThemeTheStoreChangedIsReadAndNoticed) {
  WriteHarness h(Dir());
  ASSERT_EQ("", h.source->LoadSpaces()[1].theme);
  h.core.spaces[1].appearance.emplace().theme = "iris";
  h.core.ChangeSpaces([&] { return h.observer.calls > 0; });
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.spaces);
  EXPECT_EQ("iris", h.source->LoadSpaces()[1].theme);
}

// --- The one-time carry-over of the themes the account defaults hold (an
// upgrade keeps what the user had) ---

constexpr char kCarriedKey[] = "linuxSpaceThemesInCore";

// Writes the account defaults before the source is opened over |dir|.
std::function<void(OneThreadMount&)> WithDefaults(const std::string& dir,
                                                  const std::string& json) {
  return [dir, json](OneThreadMount& core) {
    fs::create_directories(fs::path(dir) / "defaults");
    std::ofstream(DefaultsFileOf(dir)) << json;
  };
}

bool Carried(const std::string& dir) {
  const std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      ReadFileText(DefaultsFileOf(dir)), base::JSON_PARSE_RFC);
  return dict && dict->FindBool(kCarriedKey).value_or(false);
}

host_v1::SpaceRow SpaceRowOf(const std::string& id) {
  host_v1::SpaceRow row;
  row.id = id;
  row.profile = "Default";
  row.name = id;
  return row;
}

TEST_F(DataCoreWriteTest, TheDefaultsThemesAreCarriedIntoTheCoreOnce) {
  const std::string json =
      R"({"spaceThemeIds":{"default-space":"coral","s2":"iris"}})";
  const auto defaults = WithDefaults(Dir(), json);
  WriteHarness h(Dir(), [&](OneThreadMount& core) {
    defaults(core);
    core.spaces.push_back(SpaceRowOf("s3"));  // Has no entry.
  });
  // In strip order; keep_palette: not a theme the user chooses now (Mac
  // DataCoreSpaceThemes.swift:260-284).
  ASSERT_EQ(2u, h.core.commands.size());
  const host_v1::SetSpaceTheme first = ThemeCommandOf(h, 0);
  EXPECT_EQ("default-space", first.space);
  if (!first.pinned) {
    FAIL() << "no theme pinned";
  }
  EXPECT_EQ("coral", first.pinned->theme);
  EXPECT_EQ("#FF6666", first.pinned->resolved_color_hex);
  EXPECT_TRUE(first.keep_palette);
  const host_v1::SetSpaceTheme second = ThemeCommandOf(h, 1);
  EXPECT_EQ("s2", second.space);
  if (!second.pinned) {
    FAIL() << "no theme pinned";
  }
  EXPECT_EQ("iris", second.pinned->theme);
  EXPECT_TRUE(second.keep_palette);
  const std::vector<SpaceInfo> spaces = h.source->LoadSpaces();
  ASSERT_EQ(3u, spaces.size());
  EXPECT_EQ("coral", spaces[0].theme);
  EXPECT_EQ("", spaces[1].theme);
  EXPECT_EQ("iris", spaces[2].theme);
  EXPECT_TRUE(Carried(Dir()));
  // The entries stay, unread.
  EXPECT_NE(std::string::npos,
            ReadFileText(DefaultsFileOf(Dir())).find("spaceThemeIds"));
  // The source was not handed out yet: nobody is told of these writes.
  h.RunTasks();
  EXPECT_EQ(0, h.observer.calls);
}

TEST_F(DataCoreWriteTest, AnAccountWithNoThemesToCarryIsMarked) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.core.commands.empty());
  EXPECT_TRUE(Carried(Dir()));
}

TEST_F(DataCoreWriteTest, AMarkedAccountCarriesNothing) {
  WriteHarness h(Dir(),
                 WithDefaults(Dir(), R"({"spaceThemeIds":{"s2":"iris"},)"
                                     R"("linuxSpaceThemesInCore":true})"));
  EXPECT_TRUE(h.core.commands.empty());
  EXPECT_EQ("", h.source->LoadSpaces()[1].theme);
}

// The core's theme stands, and an id that is no built-in theme is not sent.
TEST_F(DataCoreWriteTest, OnlyASpaceWithoutAThemeGetsABuiltInOne) {
  const auto defaults = WithDefaults(
      Dir(), R"({"spaceThemeIds":{"default-space":"ocean","s2":"iris"}})");
  WriteHarness h(Dir(), [&](OneThreadMount& core) {
    defaults(core);
    core.spaces.push_back(SpaceRowOf("s3"));
    core.spaces.back().appearance.emplace().theme = "amber";
  });
  ASSERT_EQ(1u, h.core.commands.size());
  EXPECT_EQ("s2", ThemeCommandOf(h, 0).space);
  EXPECT_TRUE(Carried(Dir()));
}

TEST_F(DataCoreWriteTest, ARefusedCarryIsTriedAgainAtTheNextOpen) {
  const std::string json =
      R"({"spaceThemeIds":{"default-space":"coral","s2":"iris"}})";
  {
    const auto defaults = WithDefaults(Dir(), json);
    testing::internal::CaptureStderr();
    WriteHarness h(Dir(), [&](OneThreadMount& core) {
      defaults(core);
      core.on_execute = [&core](const host_v1::ExecuteCommand& execute,
                                uint64_t ticket) {
        const host_v1::Command command = CommandOf(execute);
        const auto* theme =
            std::get_if<host_v1::Command::kSetSpaceTheme>(&command.kind);
        if (theme && theme->space == "s2") {
          host_v1::Outcome rejected;
          rejected.kind.emplace<host_v1::Outcome::kRejected>().code =
              host_v1::RejectionCode::kUnavailableOwner;
          core.QueueOutcome(ticket, rejected);
          return;
        }
        core.Apply(execute, ticket);
      };
    });
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_NE(std::string::npos, log.find("SetSpaceTheme was not written"))
        << log;
    EXPECT_EQ(2u, h.core.commands.size());  // The other is still sent.
    EXPECT_FALSE(Carried(Dir()));
  }
  // The second open: the default Space has its theme in the core by now.
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    core.spaces[0].appearance.emplace().theme = "coral";
  });
  EXPECT_EQ(1u, h.core.commands.size());
  EXPECT_EQ("s2", ThemeCommandOf(h, 0).space);
  EXPECT_TRUE(Carried(Dir()));
}

// A defaults file that cannot be read carries nothing and is not marked.
TEST_F(DataCoreWriteTest, ADefaultsFileThatCannotBeReadCarriesNothing) {
  const std::string json = R"({"spaceThemeIds":{"s2":"iris"}})";
  const auto defaults = WithDefaults(Dir(), json);
  testing::internal::CaptureStderr();
  WriteHarness h(Dir(), [&](OneThreadMount& core) {
    defaults(core);
    fs::permissions(DefaultsFileOf(Dir()), fs::perms::none);
  });
  testing::internal::GetCapturedStderr();
  EXPECT_TRUE(h.core.commands.empty());
  fs::permissions(DefaultsFileOf(Dir()),
                  fs::perms::owner_read | fs::perms::owner_write);
  EXPECT_EQ(json, ReadFileText(DefaultsFileOf(Dir())));
}

// --- Every way a write is not written: the answer is the
// refusal, the views are as they were, one line, no notice. ---

struct Refusal {
  const char* name;
  // Scripts the core; returns nothing.
  std::function<void(OneThreadMount&)> script;
  // The words in the line.
  const char* what;
};

template <size_t Index, class Member>
std::function<void(OneThreadMount&)> AnswerWith(Member member) {
  return [member](OneThreadMount& core) {
    core.on_execute = [&core, member](const host_v1::ExecuteCommand&,
                                      uint64_t ticket) {
      core.QueueCompleted<Index>(ticket, member);
    };
  };
}

std::vector<Refusal> Refusals() {
  host_v1::Outcome rejected;
  rejected.kind.emplace<host_v1::Outcome::kRejected>().code =
      host_v1::RejectionCode::kUnavailableOwner;
  host_v1::StoreError error;
  error.code = host_v1::StoreErrorCode::kStorage;
  return {
      {"rejected", AnswerWith<host_v1::Completed::kOutcome>(rejected),
       "rejected 10"},
      {"failed", AnswerWith<host_v1::Completed::kFailed>(error),
       "store error 17"},
      {"cancelled",
       AnswerWith<host_v1::Completed::kCancelled>(host_v1::Empty()),
       "cancelled"},
      {"interrupted",
       AnswerWith<host_v1::Completed::kInterrupted>(host_v1::Empty()),
       "interrupted"},
      {"retired", AnswerWith<host_v1::Completed::kRetired>(host_v1::Empty()),
       "retired"},
      {"busy",
       [](OneThreadMount& core) {
         core.SetSubmitStatus(runtime::CoreStatus::kBusy);
       },
       "not accepted (BUSY)"},
      {"not mounted",
       [](OneThreadMount& core) {
         core.SetSubmitStatus(runtime::CoreStatus::kNotMounted);
       },
       "not accepted (NOT_MOUNTED)"},
      {"ended while waiting",
       [](OneThreadMount& core) {
         core.on_execute = [&core](const host_v1::ExecuteCommand&, uint64_t) {
           core.QueueClosed();
         };
       },
       "the mount ended"},
  };
}

// Runs |call| against each refusal on a fresh account; |call| answers
// whether the write was refused.
void ExpectEachRefusal(const std::string& dir,
                       const char* call_name,
                       const std::function<bool(SpaceSource&)>& call) {
  for (const Refusal& refusal : Refusals()) {
    SCOPED_TRACE(refusal.name);
    WriteHarness h(dir);
    const std::vector<SpaceInfo> before = h.source->LoadSpaces();
    refusal.script(h.core);
    bool refused = false;
    const std::string log = h.Call([&] { refused = call(*h.source); });
    EXPECT_TRUE(refused);
    EXPECT_EQ(1u, Count(log, " was not written ")) << log;
    EXPECT_NE(std::string::npos,
              log.find(std::string("[PhiClient] data core: ") + call_name +
                       " was not written (" + refusal.what + ")\n"))
        << log;
    const std::vector<SpaceInfo> after = h.source->LoadSpaces();
    ASSERT_EQ(before.size(), after.size());
    for (size_t i = 0; i < before.size(); ++i) {
      EXPECT_EQ(before[i].id, after[i].id);
      EXPECT_EQ(before[i].name, after[i].name);
      EXPECT_EQ(before[i].profile_id, after[i].profile_id);
      EXPECT_EQ(before[i].theme, after[i].theme);
    }
    h.RunTasks();
    EXPECT_EQ(0, h.observer.calls);
  }
}

TEST_F(DataCoreWriteTest, ARenameThatIsNotWrittenIsRefused) {
  ExpectEachRefusal(Dir(), "UpdateSpace", [](SpaceSource& source) {
    return !source.UpdateSpace("s2", "Renamed", std::nullopt);
  });
}

TEST_F(DataCoreWriteTest, ACreateThatIsNotWrittenIsRefused) {
  ExpectEachRefusal(Dir(), "CreateSpace", [](SpaceSource& source) {
    return source.CreateSpace(NewSpaceInfo("Fresh"), "default-space").empty();
  });
}

TEST_F(DataCoreWriteTest, ARebindThatIsNotWrittenIsRefused) {
  ExpectEachRefusal(Dir(), "ChangeSpaceProfile", [](SpaceSource& source) {
    return !source.ChangeSpaceProfile("s2", "Work");
  });
}

TEST_F(DataCoreWriteTest, AThemeThatIsNotWrittenIsRefused) {
  ExpectEachRefusal(Dir(), "SetSpaceTheme", [](SpaceSource& source) {
    return !source.SetSpaceTheme("s2", "coral");
  });
}

// A refused create pins no theme (the old store writes the theme only for
// a Space it made).
TEST_F(DataCoreWriteTest, ARefusedCreateKeepsNoTheme) {
  WriteHarness h(Dir());
  Refusals()[0].script(h.core);
  h.Call([&] { h.source->CreateSpace(NewSpaceInfo("Fresh"), ""); });
  const fs::path file = fs::path(Dir()) / "defaults" / "account_defaults.json";
  EXPECT_FALSE(fs::exists(file) &&
               ReadFileText(file).find("mint") != std::string::npos);
}

// After the end the last views stay, read-only; a
// write is refused with its line and nothing is submitted.
TEST_F(DataCoreWriteTest, AfterTheMountEndedAWriteIsNotSubmitted) {
  WriteHarness h(Dir());
  h.core.QueueClosed();
  h.RunTasks();
  const size_t submits = h.core.core().CallsOf("Submit").size();
  bool updated = true;
  const std::string log = h.Call(
      [&] { updated = h.source->UpdateSpace("s2", "Renamed", std::nullopt); });
  EXPECT_FALSE(updated);
  EXPECT_NE(std::string::npos,
            log.find("UpdateSpace was not written (the mount ended)"))
      << log;
  EXPECT_EQ(submits, h.core.core().CallsOf("Submit").size());
  EXPECT_EQ("Two", h.source->LoadSpaces()[1].name);
}

// space_host.h OnStoreEnded: an end that comes while a write
// waits (write_channel.cc WaitUntil) is told from inside the call, once;
// the write is refused and the source tells no store change from inside
// it (the views stay).
TEST_F(DataCoreWriteTest, StoreEndedInsideAWriteIsToldOnceWithoutAChange) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t) {
    h.core.QueueClosed();
  };
  bool updated = true;
  const std::string log = h.Call(
      [&] { updated = h.source->UpdateSpace("s2", "Renamed", std::nullopt); });
  EXPECT_FALSE(updated);
  EXPECT_NE(std::string::npos,
            log.find("UpdateSpace was not written (the mount ended)"))
      << log;
  EXPECT_EQ(1, h.observer.ended);
  EXPECT_EQ(1, h.observer.ended_during_call);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.ended);
  EXPECT_EQ("Two", h.source->LoadSpaces()[1].name);
}

// A Changed of another writer that comes during the write is held with the
// write's own and told once after the call.
TEST_F(DataCoreWriteTest, AChangeDuringTheWriteIsToldAfterIt) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    ++h.core.revision;
    h.core.QueueChanged({host_v1::Family::kRules});
    h.core.Apply(execute, ticket);
  };
  h.Call([&] { h.source->UpdateSpace("s2", "Renamed", std::nullopt); });
  EXPECT_EQ(0, h.observer.calls);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.spaces);
}

// --- Bookmark writes through the core ---
//
// The contract: bookmark_store.h (each write's answer), space_host.h (the
// observer is never called from inside a call into the source),
// phi_host.proto (RenameBookmark, MoveBookmarks, DeleteBookmarks,
// CreateFolder, CreateBookmark, EditBookmark, MarkRowSeen, RowSeen,
// Outcome); a write waits for the core. Mac does not write through the
// data core: no Mac behaviour is claimed here; the old store's answers are
// the expectation.

std::vector<std::string> GuidsOf(const std::vector<BookmarkNode>& nodes) {
  std::vector<std::string> guids;
  guids.reserve(nodes.size());
  for (const BookmarkNode& node : nodes) {
    guids.push_back(node.guid);
  }
  return guids;
}

std::vector<BookmarkNode> HomeNodes(WriteHarness& h) {
  return h.source->Bookmarks()->Nodes("Default", "default-space");
}

std::vector<BookmarkNode> TwoNodes(WriteHarness& h) {
  return h.source->Bookmarks()->Nodes("Default", "s2");
}

// The one command a bookmark write submitted.
host_v1::Command OnlyCommand(WriteHarness& h) {
  EXPECT_EQ(1u, h.core.commands.size());
  return h.core.commands.empty() ? host_v1::Command()
                                 : CommandOf(h.core.commands.back());
}

// The last command submitted; an empty one (and a failure) when none was.
host_v1::Command LastCommand(WriteHarness& h) {
  if (h.core.commands.empty()) {
    ADD_FAILURE() << "nothing was submitted";
    return host_v1::Command();
  }
  return CommandOf(h.core.commands.back());
}

// Runs |call| against each way a write is not written (Refusals) on a
// fresh account: refused, the trees as they were, exactly one
// line naming |call_name|, no notice.
void ExpectEachBookmarkRefusal(
    const std::string& dir,
    const char* call_name,
    const std::function<bool(BookmarkStore&)>& call) {
  for (const Refusal& refusal : Refusals()) {
    SCOPED_TRACE(refusal.name);
    WriteHarness h(dir);
    const std::vector<BookmarkNode> home = HomeNodes(h);
    const std::vector<BookmarkNode> two = TwoNodes(h);
    refusal.script(h.core);
    bool refused = false;
    const std::string log =
        h.Call([&] { refused = call(*h.source->Bookmarks()); });
    EXPECT_TRUE(refused);
    EXPECT_EQ(1u, Count(log, " was not written ")) << log;
    EXPECT_NE(std::string::npos,
              log.find(std::string("[PhiClient] data core: ") + call_name +
                       " was not written (" + refusal.what + ")\n"))
        << log;
    EXPECT_EQ(home, HomeNodes(h));
    EXPECT_EQ(two, TwoNodes(h));
    h.RunTasks();
    EXPECT_EQ(0, h.observer.calls);
  }
}

// What a write refuses before the core (the old store's own refusals):
// nothing is submitted and no line is written.
void ExpectNothingSubmitted(WriteHarness& h, const std::string& log) {
  EXPECT_EQ("", log);
  EXPECT_TRUE(h.core.commands.empty());
  EXPECT_TRUE(h.core.marks.empty());
}

// A folder goes with everything inside it (bookmark_store.h Delete); the
// tree shows it when the call returns, the notice comes after it.
TEST_F(DataCoreWriteTest, ADeletedFolderTakesItsContentsWhenTheCallReturns) {
  WriteHarness h(Dir());
  bool deleted = false;
  const std::string log =
      h.Call([&] { deleted = h.source->Bookmarks()->Delete("f"); });
  EXPECT_TRUE(deleted);
  EXPECT_EQ("", log);
  EXPECT_EQ((std::vector<std::string>{"a", "sp"}), GuidsOf(HomeNodes(h)));
  EXPECT_EQ((std::vector<std::string>{"g", "c"}), GuidsOf(TwoNodes(h)));
  const host_v1::Command command = OnlyCommand(h);
  const auto* remove =
      std::get_if<host_v1::Command::kDeleteBookmarks>(&command.kind);
  ASSERT_NE(nullptr, remove);
  EXPECT_EQ((std::vector<std::string>{"f"}), remove->ids);
  // The row's own owner: the default Space is SpaceRef.default_space.
  EXPECT_EQ(std::optional<host_v1::SpaceOwner>(SpaceOwner("Default", "")),
            remove->owner);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.bookmarks);
}

TEST_F(DataCoreWriteTest, ADeleteNamesTheRowsNamedSpace) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->Bookmarks()->Delete("c"));
  EXPECT_EQ((std::vector<std::string>{"g"}), GuidsOf(TwoNodes(h)));
  const host_v1::Command command = OnlyCommand(h);
  const auto* remove =
      std::get_if<host_v1::Command::kDeleteBookmarks>(&command.kind);
  ASSERT_NE(nullptr, remove);
  EXPECT_EQ(std::optional<host_v1::SpaceOwner>(SpaceOwner("Default", "s2")),
            remove->owner);
}

// The old store: an unknown row and a root are false (phi_local_store.cc
// DeleteBookmark).
TEST_F(DataCoreWriteTest, ADeleteOfNoRowSubmitsNothing) {
  WriteHarness h(Dir());
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Bookmarks()->Delete("nope"));
    EXPECT_FALSE(h.source->Bookmarks()->Delete("root-d"));
    EXPECT_FALSE(h.source->Bookmarks()->Delete(""));
  });
  ExpectNothingSubmitted(h, log);
}

TEST_F(DataCoreWriteTest, ADeleteThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(
      Dir(), "Delete", [](BookmarkStore& marks) { return !marks.Delete("f"); });
}

// An existing row is never answered Unchanged: such an answer is a refusal.
TEST_F(DataCoreWriteTest, ADeleteAnsweredUnchangedIsRefused) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kUnchanged>();
    h.core.QueueOutcome(ticket, outcome);
  };
  bool deleted = true;
  const std::string log =
      h.Call([&] { deleted = h.source->Bookmarks()->Delete("f"); });
  EXPECT_FALSE(deleted);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: Delete was not written "
                     "(unchanged)\n"))
      << log;
}

// --- Creates ---

const host_v1::CreateBookmark* CreateOf(const host_v1::Command& command) {
  return std::get_if<host_v1::Command::kCreateBookmark>(&command.kind);
}

// A URL as Mac's data-core branch sends it: the text as it is, as user_text
// (DataCoreBookmarks.swift:203-207, DataCorePins.swift:138-140).
host_v1::UrlInput Typed(const std::string& url) {
  host_v1::UrlInput input;
  input.kind.emplace<host_v1::UrlInput::kUserText>(url);
  return input;
}

host_v1::BookmarkDestination UseRoot(const host_v1::SpaceOwner& owner) {
  host_v1::BookmarkDestination destination;
  destination.owner = owner;
  destination.parent.emplace<host_v1::BookmarkDestination::kUseRoot>();
  return destination;
}

host_v1::BookmarkDestination InFolder(const host_v1::SpaceOwner& owner,
                                      const std::string& folder) {
  host_v1::BookmarkDestination destination;
  destination.owner = owner;
  destination.parent.emplace<host_v1::BookmarkDestination::kFolder>(folder);
  return destination;
}

// Appended at the end of its folder (bookmark_store.h CreateBookmark), the
// core's id, shown when the call returns, the notice after it.
TEST_F(DataCoreWriteTest, ACreatedBookmarkIsListedWhenTheCallReturns) {
  WriteHarness h(Dir());
  std::string id;
  const std::string log = h.Call([&] {
    id = h.source->Bookmarks()->CreateBookmark(
        "Default", "default-space", "f", "http://127.0.0.1/n", "N", nullptr);
  });
  EXPECT_EQ("B1", id);  // Outcome.created.ids[0] (no PlanIds).
  EXPECT_EQ("", log);
  const std::vector<BookmarkNode> nodes = HomeNodes(h);
  EXPECT_EQ((std::vector<std::string>{"f", "b", "B1", "a", "sp"}),
            GuidsOf(nodes));
  EXPECT_EQ((BookmarkNode{"B1", "f", "N", "http://127.0.0.1/n", false}),
            nodes[2]);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::CreateBookmark* create = CreateOf(command);
  ASSERT_NE(nullptr, create);
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/n")),
            create->url);
  EXPECT_EQ(std::optional<std::string>("N"), create->title);
  // UNSPECIFIED is INVALID_ARGUMENT at submit.
  EXPECT_EQ(host_v1::EmptyTitle::kUseUrl, create->empty_title);
  EXPECT_EQ(std::optional<host_v1::BookmarkDestination>(
                InFolder(SpaceOwner("Default", ""), "f")),
            create->destination);
  EXPECT_FALSE(create->index.has_value());  // Appended.
  EXPECT_FALSE(create->secondary.has_value());
  EXPECT_FALSE(create->asset.has_value());
  EXPECT_TRUE(create->extra_panes.empty());
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.bookmarks);
}

// The old store names an untitled bookmark after its url
// (phi_local_store.cc CreateBookmark); the core does with USE_URL.
TEST_F(DataCoreWriteTest, AnUntitledBookmarkIsNamedAfterItsUrl) {
  WriteHarness h(Dir());
  const std::string id = h.source->Bookmarks()->CreateBookmark(
      "Default", "s2", "", "http://127.0.0.1/u", "", nullptr);
  ASSERT_EQ("B1", id);
  EXPECT_EQ("http://127.0.0.1/u", TwoNodes(h).back().title);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::CreateBookmark* create = CreateOf(command);
  ASSERT_NE(nullptr, create);
  EXPECT_FALSE(create->title.has_value());
  EXPECT_EQ(host_v1::EmptyTitle::kUseUrl, create->empty_title);
  EXPECT_EQ(std::optional<host_v1::BookmarkDestination>(
                UseRoot(SpaceOwner("Default", "s2"))),
            create->destination);
}

// No parent, an unknown one, a page and a folder of another
// Space are the Space's root (phi_local_store.cc ResolveParent; Mac
// LocalStore+Bookmark.swift resolveParent, non-strict).
TEST_F(DataCoreWriteTest, AParentThatIsNoFolderOfTheSpaceIsItsRoot) {
  WriteHarness h(Dir());
  for (const char* parent : {"", "nope", "a", "g"}) {
    SCOPED_TRACE(parent);
    EXPECT_FALSE(h.source->Bookmarks()
                     ->CreateBookmark("Default", "default-space", parent,
                                      "http://127.0.0.1/x", "X", nullptr)
                     .empty());
    const host_v1::Command command = LastCommand(h);
    const host_v1::CreateBookmark* create = CreateOf(command);
    ASSERT_NE(nullptr, create);
    EXPECT_EQ(std::optional<host_v1::BookmarkDestination>(
                  UseRoot(SpaceOwner("Default", ""))),
              create->destination);
    EXPECT_EQ("", HomeNodes(h).back().parent);
  }
}

// A valid favicon goes as BGRA (FaviconBitmap is premultiplied
// BGRA, phi_host.proto BgraImage); an invalid one is left out and the
// bookmark is still made (the old store, ABookmarksFaviconIsKept...).
TEST_F(DataCoreWriteTest, OnlyAValidFaviconIsSent) {
  WriteHarness h(Dir());
  FaviconBitmap bitmap;
  bitmap.width = 2;
  bitmap.height = 2;
  bitmap.bgra.assign(16, 5);
  ASSERT_FALSE(h.source->Bookmarks()
                   ->CreateBookmark("Default", "default-space", "",
                                    "http://127.0.0.1/i", "I", &bitmap)
                   .empty());
  const host_v1::Command first = LastCommand(h);
  ASSERT_NE(nullptr, CreateOf(first));
  host_v1::LocalAsset expected;
  host_v1::BgraImage& image =
      expected.kind.emplace<host_v1::LocalAsset::kBgra>();
  image.pixels = std::string(16, '\x05');
  image.width = 2;
  image.height = 2;
  EXPECT_EQ(std::optional<host_v1::LocalAsset>(expected),
            CreateOf(first)->asset);
  FaviconBitmap bad = bitmap;
  bad.bgra.resize(3);
  ASSERT_FALSE(h.source->Bookmarks()
                   ->CreateBookmark("Default", "default-space", "",
                                    "http://127.0.0.1/j", "J", &bad)
                   .empty());
  const host_v1::Command second = LastCommand(h);
  ASSERT_NE(nullptr, CreateOf(second));
  EXPECT_FALSE(CreateOf(second)->asset.has_value());
}

// Pane 1 in secondary with the layout, panes 2 and 3 as extra
// panes; an empty title or layout is none (the read side reads none as "").
TEST_F(DataCoreWriteTest, ASplitBookmarkCarriesItsPanesAndLayout) {
  WriteHarness h(Dir());
  BookmarkNode node;
  node.parent = "f";
  node.url = "http://127.0.0.1/1";
  node.title = "One";
  node.panes = {{"http://127.0.0.1/2", "Two"},
                {"http://127.0.0.1/3", ""},
                {"http://127.0.0.1/4", "Four"}};
  node.layout = "horizontal";
  const std::string id = h.source->Bookmarks()->CreateSplitBookmark(
      "Default", "default-space", node, nullptr);
  ASSERT_EQ("B1", id);
  const std::vector<BookmarkNode> nodes = HomeNodes(h);
  ASSERT_EQ(5u, nodes.size());
  EXPECT_EQ("f", nodes[2].parent);
  EXPECT_EQ(node.panes, nodes[2].panes);
  EXPECT_EQ("horizontal", nodes[2].layout);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::CreateBookmark* create = CreateOf(command);
  ASSERT_NE(nullptr, create);
  ASSERT_TRUE(create->secondary.has_value());
  const host_v1::SecondaryBookmark secondary =
      create->secondary.value_or(host_v1::SecondaryBookmark());
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/2")),
            secondary.url);
  EXPECT_EQ(std::optional<std::string>("Two"), secondary.title);
  EXPECT_EQ(std::optional<std::string>("horizontal"), secondary.layout);
  ASSERT_EQ(2u, create->extra_panes.size());
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/3")),
            create->extra_panes[0].url);
  EXPECT_FALSE(create->extra_panes[0].title.has_value());
  EXPECT_EQ(std::optional<std::string>("Four"), create->extra_panes[1].title);
  EXPECT_EQ(host_v1::EmptyTitle::kUseUrl, create->empty_title);

  node.panes = {{"http://127.0.0.1/2", ""}};
  node.layout.clear();
  node.parent.clear();
  ASSERT_FALSE(
      h.source->Bookmarks()
          ->CreateSplitBookmark("Default", "default-space", node, nullptr)
          .empty());
  const host_v1::Command pair = LastCommand(h);
  ASSERT_NE(nullptr, CreateOf(pair));
  const host_v1::SecondaryBookmark second =
      CreateOf(pair)->secondary.value_or(host_v1::SecondaryBookmark());
  EXPECT_FALSE(second.title.has_value());
  EXPECT_FALSE(second.layout.has_value());
  EXPECT_TRUE(CreateOf(pair)->extra_panes.empty());
}

TEST_F(DataCoreWriteTest, ACreatedFolderIsListedWhenTheCallReturns) {
  WriteHarness h(Dir());
  std::string id;
  const std::string log = h.Call([&] {
    id = h.source->Bookmarks()->CreateFolder("Default", "s2", "g", "Inner");
  });
  EXPECT_EQ("B1", id);
  EXPECT_EQ("", log);
  const std::vector<BookmarkNode> nodes = TwoNodes(h);
  EXPECT_EQ((std::vector<std::string>{"g", "B1", "c"}), GuidsOf(nodes));
  EXPECT_EQ((BookmarkNode{"B1", "g", "Inner", "", true}), nodes[1]);
  const host_v1::Command command = OnlyCommand(h);
  const auto* create =
      std::get_if<host_v1::Command::kCreateFolder>(&command.kind);
  ASSERT_NE(nullptr, create);
  EXPECT_EQ("Inner", create->title);
  EXPECT_EQ(std::optional<host_v1::BookmarkDestination>(
                InFolder(SpaceOwner("Default", "s2"), "g")),
            create->destination);
  EXPECT_FALSE(create->index.has_value());
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
}

// The old store refuses an empty url and a split without a second pane
// before writing (phi_local_store.cc CreateBookmark, core_space_source.cc
// CreateSplitBookmark).
TEST_F(DataCoreWriteTest, ACreateWithoutAUrlOrPaneSubmitsNothing) {
  WriteHarness h(Dir());
  BookmarkNode no_panes;
  no_panes.url = "http://127.0.0.1/1";
  BookmarkNode no_url;
  no_url.panes = {{"http://127.0.0.1/2", ""}};
  const std::string log = h.Call([&] {
    EXPECT_EQ("", h.source->Bookmarks()->CreateBookmark(
                      "Default", "default-space", "", "", "T", nullptr));
    EXPECT_EQ("", h.source->Bookmarks()->CreateSplitBookmark(
                      "Default", "default-space", no_panes, nullptr));
    EXPECT_EQ("", h.source->Bookmarks()->CreateSplitBookmark(
                      "Default", "default-space", no_url, nullptr));
  });
  ExpectNothingSubmitted(h, log);
}

// A Created with other than one id is a refusal.
TEST_F(DataCoreWriteTest, ACreatedAnswerWithTwoIdsIsRefused) {
  WriteHarness h(Dir());
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kCreated>().ids = {"x", "y"};
    h.core.QueueOutcome(ticket, outcome);
  };
  std::string id = "?";
  const std::string log = h.Call([&] {
    id = h.source->Bookmarks()->CreateFolder("Default", "s2", "", "F");
  });
  EXPECT_EQ("", id);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreateFolder was not written "
                     "(unexpected answer)\n"))
      << log;
}

TEST_F(DataCoreWriteTest, ABookmarkCreateThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "CreateBookmark", [](BookmarkStore& marks) {
    return marks
        .CreateBookmark("Default", "default-space", "f", "http://127.0.0.1/n",
                        "N", nullptr)
        .empty();
  });
}

// A tab's URL goes as Mac sends it, user_text with the text as it is
// (Mac DataCoreBookmarks.swift:203-207, :245-258); the core stores it in
// its form (url_input.rs parse), which the tree then lists.
TEST_F(DataCoreWriteTest, ADataPageGoesAsTheTabShowsIt) {
  WriteHarness h(Dir());
  std::string id;
  const std::string log = h.Call([&] {
    id = h.source->Bookmarks()->CreateBookmark("Default", "default-space", "f",
                                               "data:text/html,<h1>phi</h1>",
                                               "P", nullptr);
  });
  EXPECT_FALSE(id.empty());
  EXPECT_EQ("", log);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::CreateBookmark* create = CreateOf(command);
  ASSERT_NE(nullptr, create);
  EXPECT_EQ(
      std::optional<host_v1::UrlInput>(Typed("data:text/html,<h1>phi</h1>")),
      create->url);
  bool listed = false;
  for (const BookmarkNode& node : HomeNodes(h)) {
    if (node.guid == id) {
      listed = true;
      EXPECT_EQ("data:text/html,%3Ch1%3Ephi%3C/h1%3E", node.url);
    }
  }
  EXPECT_TRUE(listed);
}

// Guard (Mac DataCoreBookmarks.swift:427-435 maps the refusal and
// tells the user nothing): a URL the core still refuses is no bookmark,
// one line, no row.
TEST_F(DataCoreWriteTest, AnInvalidUrlIsNoBookmarkWithOneLine) {
  WriteHarness h(Dir());
  const std::vector<BookmarkNode> home = HomeNodes(h);
  host_v1::Outcome rejected;
  rejected.kind.emplace<host_v1::Outcome::kRejected>().code =
      host_v1::RejectionCode::kInvalidUrl;
  AnswerWith<host_v1::Completed::kOutcome>(rejected)(h.core);
  std::string id = "x";
  const std::string log = h.Call([&] {
    id = h.source->Bookmarks()->CreateBookmark("Default", "default-space", "f",
                                               "1a:b", "P", nullptr);
  });
  EXPECT_EQ("", id);
  EXPECT_EQ(1u, Count(log, " was not written ")) << log;
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreateBookmark was not written "
                     "(rejected 11)\n"))
      << log;
  EXPECT_EQ(home, HomeNodes(h));
}

TEST_F(DataCoreWriteTest, ASplitCreateThatIsNotWrittenIsRefused) {
  BookmarkNode node;
  node.url = "http://127.0.0.1/1";
  node.panes = {{"http://127.0.0.1/2", ""}};
  ExpectEachBookmarkRefusal(
      Dir(), "CreateSplitBookmark", [&node](BookmarkStore& marks) {
        return marks.CreateSplitBookmark("Default", "s2", node, nullptr)
            .empty();
      });
}

TEST_F(DataCoreWriteTest, AFolderCreateThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "CreateFolder", [](BookmarkStore& marks) {
    return marks.CreateFolder("Default", "default-space", "", "F").empty();
  });
}

// --- Rename, url, the editor's save, the layout ---

const host_v1::EditBookmark* EditOf(const host_v1::Command& command) {
  return std::get_if<host_v1::Command::kEditBookmark>(&command.kind);
}

TEST_F(DataCoreWriteTest, ARenamedBookmarkIsShownWhenTheCallReturns) {
  WriteHarness h(Dir());
  bool renamed = false;
  const std::string log =
      h.Call([&] { renamed = h.source->Bookmarks()->Rename("b", "New"); });
  EXPECT_TRUE(renamed);
  EXPECT_EQ("", log);
  EXPECT_EQ("New", HomeNodes(h)[1].title);
  const host_v1::Command command = OnlyCommand(h);
  const auto* rename =
      std::get_if<host_v1::Command::kRenameBookmark>(&command.kind);
  ASSERT_NE(nullptr, rename);
  EXPECT_EQ("b", rename->id);
  EXPECT_EQ(std::optional<host_v1::SpaceOwner>(SpaceOwner("Default", "")),
            rename->owner);
  EXPECT_EQ("New", rename->title);
  EXPECT_EQ(host_v1::EmptyTitle::kPreserve, rename->empty_title);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
}

// Equal values are a write that succeeds (phi_local_store.cc
// UpdateBookmark); the core answers Unchanged and names no family.
TEST_F(DataCoreWriteTest, AnUnchangedRenameIsTrue) {
  WriteHarness h(Dir());
  bool renamed = false;
  const std::string log =
      h.Call([&] { renamed = h.source->Bookmarks()->Rename("a", "T a"); });
  EXPECT_TRUE(renamed);
  EXPECT_EQ("", log);
  EXPECT_EQ(1u, h.core.commands.size());
  h.RunTasks();
  EXPECT_EQ(0, h.observer.calls);
}

TEST_F(DataCoreWriteTest, AChangedUrlNamesTheRowsOwnerAndNoTitle) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->Bookmarks()->UpdateUrl("c", "http://127.0.0.1/c2"));
  EXPECT_EQ("http://127.0.0.1/c2", TwoNodes(h)[1].url);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::EditBookmark* edit = EditOf(command);
  ASSERT_NE(nullptr, edit);
  EXPECT_EQ("c", edit->id);
  EXPECT_EQ(std::optional<host_v1::SpaceOwner>(SpaceOwner("Default", "s2")),
            edit->owner);
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/c2")),
            edit->url);
  EXPECT_FALSE(edit->title.has_value());
  EXPECT_FALSE(edit->layout.has_value());
  EXPECT_EQ(host_v1::EmptyTitle::kPreserve, edit->empty_title);
}

// bookmark_store.h Update: the name and the address in one write; a blank
// name keeps the old one (sent as no title).
TEST_F(DataCoreWriteTest, AnUpdateSendsTheTitleOnlyWhenItIsNotBlank) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->Bookmarks()->Update("a", "Mail", "http://127.0.0.1/m"));
  EXPECT_EQ((BookmarkNode{"a", "", "Mail", "http://127.0.0.1/m", false}),
            HomeNodes(h)[2]);
  host_v1::Command command = LastCommand(h);
  ASSERT_NE(nullptr, EditOf(command));
  EXPECT_EQ(std::optional<std::string>("Mail"), EditOf(command)->title);
  EXPECT_EQ(host_v1::EmptyTitle::kPreserve, EditOf(command)->empty_title);
  EXPECT_TRUE(h.source->Bookmarks()->Update("a", "", "http://127.0.0.1/n"));
  EXPECT_EQ((BookmarkNode{"a", "", "Mail", "http://127.0.0.1/n", false}),
            HomeNodes(h)[2]);
  command = LastCommand(h);
  ASSERT_NE(nullptr, EditOf(command));
  EXPECT_FALSE(EditOf(command)->title.has_value());
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/n")),
            EditOf(command)->url);
}

TEST_F(DataCoreWriteTest, ASplitBookmarksLayoutIsSentAlone) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->Bookmarks()->SetSplitLayout("sp", "horizontal"));
  EXPECT_EQ("horizontal", HomeNodes(h)[3].layout);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::EditBookmark* edit = EditOf(command);
  ASSERT_NE(nullptr, edit);
  host_v1::TextPatch layout;
  layout.kind.emplace<host_v1::TextPatch::kSet>("horizontal");
  EXPECT_EQ(std::optional<host_v1::TextPatch>(layout), edit->layout);
  EXPECT_FALSE(edit->url.has_value());
  EXPECT_FALSE(edit->title.has_value());
  EXPECT_EQ(host_v1::EmptyTitle::kPreserve, edit->empty_title);
}

// The old store's refusals before the store, and a folder's url is never
// edited; a layout needs a second pane.
TEST_F(DataCoreWriteTest, AnEditTheOldStoreRefusesSubmitsNothing) {
  WriteHarness h(Dir());
  BookmarkStore* marks = h.source->Bookmarks();
  const std::string log = h.Call([&] {
    EXPECT_FALSE(marks->Rename("a", ""));
    EXPECT_FALSE(marks->Rename("nope", "x"));
    EXPECT_FALSE(marks->Rename("root-d", "x"));
    EXPECT_FALSE(marks->UpdateUrl("a", ""));
    EXPECT_FALSE(marks->UpdateUrl("nope", "http://127.0.0.1/x"));
    EXPECT_FALSE(marks->UpdateUrl("f", "http://127.0.0.1/x"));
    EXPECT_FALSE(marks->Update("a", "X", ""));
    EXPECT_FALSE(marks->Update("nope", "X", "http://127.0.0.1/x"));
    EXPECT_FALSE(marks->Update("f", "X", "http://127.0.0.1/x"));
    EXPECT_FALSE(marks->SetSplitLayout("a", "horizontal"));
    EXPECT_FALSE(marks->SetSplitLayout("f", "horizontal"));
    EXPECT_FALSE(marks->SetSplitLayout("nope", "horizontal"));
  });
  ExpectNothingSubmitted(h, log);
}

TEST_F(DataCoreWriteTest, ARenameOfABookmarkThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "Rename", [](BookmarkStore& marks) {
    return !marks.Rename("b", "New");
  });
}

TEST_F(DataCoreWriteTest, AUrlChangeThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "UpdateUrl", [](BookmarkStore& marks) {
    return !marks.UpdateUrl("c", "http://127.0.0.1/c2");
  });
}

TEST_F(DataCoreWriteTest, AnUpdateThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "Update", [](BookmarkStore& marks) {
    return !marks.Update("a", "Mail", "http://127.0.0.1/m");
  });
}

TEST_F(DataCoreWriteTest, ALayoutChangeThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "SetSplitLayout", [](BookmarkStore& marks) {
    return !marks.SetSplitLayout("sp", "horizontal");
  });
}

// --- Move and the seen mark ---

const host_v1::MoveBookmarks* MoveOf(const host_v1::Command& command) {
  return std::get_if<host_v1::Command::kMoveBookmarks>(&command.kind);
}

// bookmark_store.h Move: to the end of the folder; the row's own owner is
// the source, the folder's owner the destination's.
TEST_F(DataCoreWriteTest,
       AMovedBookmarkIsAtTheEndOfItsFolderWhenTheCallReturns) {
  WriteHarness h(Dir());
  bool moved = false;
  const std::string log =
      h.Call([&] { moved = h.source->Bookmarks()->Move("Default", "a", "f"); });
  EXPECT_TRUE(moved);
  EXPECT_EQ("", log);
  const std::vector<BookmarkNode> nodes = HomeNodes(h);
  EXPECT_EQ((std::vector<std::string>{"f", "b", "a", "sp"}), GuidsOf(nodes));
  EXPECT_EQ("f", nodes[2].parent);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::MoveBookmarks* move = MoveOf(command);
  ASSERT_NE(nullptr, move);
  EXPECT_EQ((std::vector<std::string>{"a"}), move->ids);
  EXPECT_EQ(std::optional<host_v1::SpaceOwner>(SpaceOwner("Default", "")),
            move->source);
  EXPECT_EQ(std::optional<host_v1::BookmarkDestination>(
                InFolder(SpaceOwner("Default", ""), "f")),
            move->destination);
  EXPECT_FALSE(move->index.has_value());  // Appended.
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
}

// "" and an unknown parent are the row's own Space's root (the old store;
// Mac moveBookmark's fallback).
TEST_F(DataCoreWriteTest, AMoveWithoutAFolderGoesToTheRowsOwnRoot) {
  WriteHarness h(Dir());
  for (const char* parent : {"", "nope", "a"}) {
    SCOPED_TRACE(parent);
    EXPECT_TRUE(h.source->Bookmarks()->Move("Default", "b", parent));
    const host_v1::Command command = LastCommand(h);
    ASSERT_NE(nullptr, MoveOf(command));
    EXPECT_EQ(std::optional<host_v1::BookmarkDestination>(
                  UseRoot(SpaceOwner("Default", ""))),
              MoveOf(command)->destination);
    EXPECT_EQ("b", HomeNodes(h).back().guid);
    EXPECT_EQ("", HomeNodes(h).back().parent);
  }
}

TEST_F(DataCoreWriteTest, AMoveIntoAnotherSpacesFolderNamesItsOwner) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->Bookmarks()->Move("Default", "a", "g"));
  const host_v1::Command command = OnlyCommand(h);
  ASSERT_NE(nullptr, MoveOf(command));
  EXPECT_EQ(std::optional<host_v1::SpaceOwner>(SpaceOwner("Default", "")),
            MoveOf(command)->source);
  EXPECT_EQ(std::optional<host_v1::BookmarkDestination>(
                InFolder(SpaceOwner("Default", "s2"), "g")),
            MoveOf(command)->destination);
  EXPECT_EQ((std::vector<std::string>{"g", "a", "c"}), GuidsOf(TwoNodes(h)));
}

TEST_F(DataCoreWriteTest, AMoveTheOldStoreRefusesSubmitsNothing) {
  WriteHarness h(Dir());
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Bookmarks()->Move("Default", "nope", "f"));
    EXPECT_FALSE(h.source->Bookmarks()->Move("Default", "root-d", "f"));
    EXPECT_FALSE(h.source->Bookmarks()->Move("Default", "f", "f"));
  });
  ExpectNothingSubmitted(h, log);
}

TEST_F(DataCoreWriteTest, AMoveThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "Move", [](BookmarkStore& marks) {
    return !marks.Move("Default", "a", "f");
  });
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

// bookmark_store.h SetLastSeen: a click stamps the row with the wall clock
// (core_space_source.cc SetLastSeen); phi_host.proto MarkRowSeen takes no
// operation and names BOOKMARKS when it changed the row.
TEST_F(DataCoreWriteTest, ASeenMarkIsTheWallClockAndToldAfterTheCall) {
  WriteHarness h(Dir());
  bool seen = false;
  const int64_t before = NowMs();
  const std::string log =
      h.Call([&] { seen = h.source->Bookmarks()->SetLastSeen("a"); });
  const int64_t after = NowMs();
  EXPECT_TRUE(seen);
  EXPECT_EQ("", log);
  EXPECT_TRUE(h.core.commands.empty());
  ASSERT_EQ(1u, h.core.marks.size());
  EXPECT_EQ(kStore, h.core.marks[0].store);
  EXPECT_EQ("a", h.core.marks[0].row);
  EXPECT_LE(before, h.core.marks[0].seen_ms);
  EXPECT_GE(after, h.core.marks[0].seen_ms);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.bookmarks);
}

// RowSeenOutcome UNCHANGED: "Nothing was written", the mark is still true
// (the old store always writes); REFUSED is false with its line.
TEST_F(DataCoreWriteTest, AnUnchangedMarkIsTrueAndARefusedOneFalse) {
  WriteHarness h(Dir());
  host_v1::RowSeen answer;
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    h.core.QueueCompleted<host_v1::Completed::kRowSeen>(ticket, answer);
  };
  answer.outcome = host_v1::RowSeenOutcome::kUnchanged;
  bool seen = false;
  std::string log =
      h.Call([&] { seen = h.source->Bookmarks()->SetLastSeen("a"); });
  EXPECT_TRUE(seen);
  EXPECT_EQ("", log);
  answer.outcome = host_v1::RowSeenOutcome::kRefused;
  answer.rejection.emplace().code = host_v1::RejectionCode::kUnavailableOwner;
  log = h.Call([&] { seen = h.source->Bookmarks()->SetLastSeen("a"); });
  EXPECT_FALSE(seen);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: SetLastSeen was not written "
                     "(rejected 10)\n"))
      << log;
  h.RunTasks();
  EXPECT_EQ(0, h.observer.calls);
}

TEST_F(DataCoreWriteTest, AMarkOfAFolderOrOfNoRowSubmitsNothing) {
  WriteHarness h(Dir());
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Bookmarks()->SetLastSeen("f"));
    EXPECT_FALSE(h.source->Bookmarks()->SetLastSeen("nope"));
  });
  ExpectNothingSubmitted(h, log);
}

TEST_F(DataCoreWriteTest, AMarkThatIsNotWrittenIsRefused) {
  ExpectEachBookmarkRefusal(Dir(), "SetLastSeen", [](BookmarkStore& marks) {
    return !marks.SetLastSeen("a");
  });
}

// --- The Pin writes through the core. The contract: pin_store.h,
// phi_host.proto CreatePins, EditPin, DeletePin, SetPinSplit, SetPinIcon,
// MarkRowSeen. ---

// The account's Pins under Profile scope: "Default"'s "p1", the pair "pa" +
// "pb" (vertical) and "pc"; "Work"'s "w1". Ids differ from the bookmark
// rows' (SetLastSeen through PinStore takes both).
void SeedPins(OneThreadMount& core) {
  host_v1::PinRow pa = Pin("pa", ProfileOwner("Default"));
  pa.partner = "pb";
  pa.layout = "vertical";
  host_v1::PinRow pb = Pin("pb", ProfileOwner("Default"));
  pb.partner = "pa";
  pb.layout = "vertical";
  core.pins = {Pin("p1", ProfileOwner("Default")), pa, pb,
               Pin("pc", ProfileOwner("Default")),
               Pin("w1", ProfileOwner("Work"))};
}

std::vector<PinRecord> DefaultPins(WriteHarness& h) {
  return h.source->Pins()->Pins("Default", "default-space");
}

// What a Pin write refuses before the core: nothing submitted, no line.
void ExpectNoPinSubmission(WriteHarness& h, const std::string& log) {
  EXPECT_EQ("", log);
  EXPECT_TRUE(h.core.commands.empty());
  EXPECT_TRUE(h.core.marks.empty());
  EXPECT_TRUE(h.core.pin_icons.empty());
  EXPECT_TRUE(h.core.image_writes.empty());
  EXPECT_TRUE(h.core.image_reads.empty());
}

// Runs |call| against each way a write is not written (Refusals) on a
// fresh account with SeedPins: refused, the Pins as they were,
// exactly one line naming |call_name|, no notice.
void ExpectEachPinRefusal(const std::string& dir,
                          const char* call_name,
                          const std::function<bool(PinStore&)>& call) {
  for (const Refusal& refusal : Refusals()) {
    SCOPED_TRACE(refusal.name);
    WriteHarness h(dir, SeedPins);
    const std::vector<PinRecord> before = DefaultPins(h);
    refusal.script(h.core);
    bool refused = false;
    const std::string log = h.Call([&] { refused = call(*h.source->Pins()); });
    EXPECT_TRUE(refused);
    EXPECT_EQ(1u, Count(log, " was not written ")) << log;
    EXPECT_NE(std::string::npos,
              log.find(std::string("[PhiClient] data core: ") + call_name +
                       " was not written (" + refusal.what + ")\n"))
        << log;
    EXPECT_EQ(before, DefaultPins(h));
    h.RunTasks();
    EXPECT_EQ(0, h.observer.calls);
  }
}

// --- CreatePin ---

const host_v1::CreatePins* CreatePinsOf(const host_v1::Command& command) {
  return std::get_if<host_v1::Command::kCreatePins>(&command.kind);
}

// Appended (pin_store.h CreatePin), the core's id, shown when the call
// returns, the notice after it.
TEST_F(DataCoreWriteTest, ACreatedPinIsListedWhenTheCallReturns) {
  WriteHarness h(Dir(), SeedPins);
  std::string id;
  const std::string log = h.Call([&] {
    id = h.source->Pins()->CreatePin("Default", "default-space",
                                     "http://127.0.0.1/n", "N");
  });
  EXPECT_EQ("P1", id);
  EXPECT_EQ("", log);
  const std::vector<PinRecord> pins = DefaultPins(h);
  ASSERT_EQ(5u, pins.size());
  EXPECT_EQ("P1", pins.back().guid);
  EXPECT_EQ("http://127.0.0.1/n", pins.back().url);
  EXPECT_EQ("N", pins.back().title);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::CreatePins* create = CreatePinsOf(command);
  ASSERT_NE(nullptr, create);
  EXPECT_EQ(std::optional<host_v1::PinOwner>(ProfileOwner("Default")),
            create->owner);
  EXPECT_EQ(7, create->scope_generation);   // The view's generation.
  EXPECT_FALSE(create->index.has_value());  // Appended.
  ASSERT_EQ(1u, create->entries.size());
  EXPECT_EQ("N", create->entries[0].title);
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/n")),
            create->entries[0].url);
  EXPECT_FALSE(create->entries[0].partner.has_value());
  EXPECT_FALSE(create->entries[0].layout.has_value());
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
}

// The owner is the scope's (the old store's OwnerFor, pins_source.cc
// OwnerUnder): the app, the profile, the default Space as
// SpaceRef.default_space, a named Space.
TEST_F(DataCoreWriteTest, ACreatedPinsOwnerIsTheScopes) {
  struct Case {
    host_v1::PinScope scope;
    const char* space;
    host_v1::PinOwner owner;
  };
  for (const Case& c :
       {Case{host_v1::PinScope::kApp, "s2", AppOwner()},
        Case{host_v1::PinScope::kProfile, "s2", ProfileOwner("Default")},
        Case{host_v1::PinScope::kSpace, "default-space",
             PinSpaceOwner("Default", "")},
        Case{host_v1::PinScope::kSpace, "s2",
             PinSpaceOwner("Default", "s2")}}) {
    SCOPED_TRACE(c.space);
    WriteHarness h(Dir(),
                   [&c](OneThreadMount& core) { core.pin_scope = c.scope; });
    EXPECT_EQ("P1", h.source->Pins()->CreatePin("Default", c.space,
                                                "http://127.0.0.1/n", "N"));
    const host_v1::Command create_command = OnlyCommand(h);
    const host_v1::CreatePins* create = CreatePinsOf(create_command);
    ASSERT_NE(nullptr, create);
    EXPECT_EQ(std::optional<host_v1::PinOwner>(c.owner), create->owner);
    EXPECT_EQ(1u, h.source->Pins()->Pins("Default", c.space).size());
  }
}

// The old store refuses an empty url (phi_local_store.cc CreatePin).
TEST_F(DataCoreWriteTest, ACreateWithoutAUrlSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  const std::string log = h.Call([&] {
    EXPECT_EQ("",
              h.source->Pins()->CreatePin("Default", "default-space", "", "N"));
  });
  ExpectNoPinSubmission(h, log);
}

TEST_F(DataCoreWriteTest, APinCreatedAnswerWithTwoIdsIsRefused) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kCreated>().ids = {"x", "y"};
    h.core.QueueOutcome(ticket, outcome);
  };
  std::string id = "?";
  const std::string log = h.Call([&] {
    id = h.source->Pins()->CreatePin("Default", "default-space",
                                     "http://127.0.0.1/n", "N");
  });
  EXPECT_EQ("", id);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreatePin was not written "
                     "(unexpected answer)\n"))
      << log;
}

TEST_F(DataCoreWriteTest, APinCreateThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "CreatePin", [](PinStore& pins) {
    return pins.CreatePin("Default", "default-space", "http://127.0.0.1/n", "N")
        .empty();
  });
}

// As bookmarks (Mac DataCorePins.swift:138-140, :150): user_text, the
// tab's text as it is; the list shows the core's form.
TEST_F(DataCoreWriteTest, APinOfADataPageGoesAsTheTabShowsIt) {
  WriteHarness h(Dir(), SeedPins);
  std::string id;
  h.Call([&] {
    id = h.source->Pins()->CreatePin("Default", "default-space",
                                     "data:text/html,<h1>phi</h1>", "P");
  });
  ASSERT_FALSE(id.empty());
  const host_v1::Command command = LastCommand(h);
  const host_v1::CreatePins* create = CreatePinsOf(command);
  ASSERT_NE(nullptr, create);
  ASSERT_EQ(1u, create->entries.size());
  EXPECT_EQ(
      std::optional<host_v1::UrlInput>(Typed("data:text/html,<h1>phi</h1>")),
      create->entries[0].url);
  bool listed = false;
  for (const PinRecord& pin : DefaultPins(h)) {
    if (pin.guid == id) {
      listed = true;
      EXPECT_EQ("data:text/html,%3Ch1%3Ephi%3C/h1%3E", pin.url);
    }
  }
  EXPECT_TRUE(listed);
}

// Guard: a pin URL the core still refuses is no pin, one line.
TEST_F(DataCoreWriteTest, AnInvalidPinUrlIsNoPinWithOneLine) {
  WriteHarness h(Dir(), SeedPins);
  const std::vector<PinRecord> before = DefaultPins(h);
  host_v1::Outcome rejected;
  rejected.kind.emplace<host_v1::Outcome::kRejected>().code =
      host_v1::RejectionCode::kInvalidUrl;
  AnswerWith<host_v1::Completed::kOutcome>(rejected)(h.core);
  std::string id = "x";
  const std::string log = h.Call([&] {
    id = h.source->Pins()->CreatePin("Default", "default-space", "1a:b", "P");
  });
  EXPECT_EQ("", id);
  EXPECT_EQ(1u, Count(log, " was not written ")) << log;
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreatePin was not written "
                     "(rejected 11)\n"))
      << log;
  EXPECT_EQ(before.size(), DefaultPins(h).size());
}

// A command under a generation the core has moved past is STALE_SCOPE
// (phi_host.proto PinOwner: "A command under an older generation is
// rejected"): the core's answer, with its line.
TEST_F(DataCoreWriteTest, AStaleGenerationIsTheCoresRefusal) {
  WriteHarness h(Dir(), SeedPins);
  h.core.scope_generation = 8;  // Not read again yet.
  std::string id = "?";
  const std::string log = h.Call([&] {
    id = h.source->Pins()->CreatePin("Default", "default-space",
                                     "http://127.0.0.1/n", "N");
  });
  EXPECT_EQ("", id);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: CreatePin was not written "
                     "(rejected 14)\n"))
      << log;
}

// The core's own refusals of a row (DC data_pins.rs: NOT_FOUND for a Pin
// that is gone, WRONG_OWNER for one under another owner) are false with
// their line, the Pins as they were.
TEST_F(DataCoreWriteTest, ACoreRefusalOfTheRowIsFalseWithItsLine) {
  for (const host_v1::RejectionCode code :
       {host_v1::RejectionCode::kNotFound,
        host_v1::RejectionCode::kWrongOwner}) {
    WriteHarness h(Dir(), SeedPins);
    const std::vector<PinRecord> before = DefaultPins(h);
    h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
      host_v1::Outcome outcome;
      outcome.kind.emplace<host_v1::Outcome::kRejected>().code = code;
      h.core.QueueOutcome(ticket, outcome);
    };
    bool updated = true;
    const std::string log = h.Call([&] {
      updated = h.source->Pins()->UpdatePin("p1", "http://127.0.0.1/x", "X");
    });
    EXPECT_FALSE(updated);
    EXPECT_NE(std::string::npos,
              log.find("[PhiClient] data core: UpdatePin was not written "
                       "(rejected " +
                       std::to_string(static_cast<unsigned>(code)) + ")\n"))
        << log;
    EXPECT_EQ(before, DefaultPins(h));
  }
}

// --- RemovePin (only_this_pane) ---

const host_v1::DeletePin* DeletePinOf(const host_v1::Command& command) {
  return std::get_if<host_v1::Command::kDeletePin>(&command.kind);
}

// One half of a pinned split goes; the other stays alone with its layout
// cleared (pin_store.h RemovePin: "keeps the rest of its unit"; the old
// store's RemovePin; Mac removeActivePinnedTabBody,
// LocalStore+PinnedTabScope.swift:502-517 deletes one row).
TEST_F(DataCoreWriteTest, RemovingHalfOfAPinnedSplitLeavesTheOtherAlone) {
  WriteHarness h(Dir(), SeedPins);
  bool removed = false;
  const std::string log = h.Call(
      [&] { removed = h.source->Pins()->RemovePin("pa", "Default", "s2"); });
  EXPECT_TRUE(removed);
  EXPECT_EQ("", log);
  const std::vector<PinRecord> pins = DefaultPins(h);
  EXPECT_EQ((std::vector<std::string>{"p1", "pb", "pc"}), Guids(pins));
  ASSERT_EQ(3u, pins.size());
  EXPECT_TRUE(pins[1].unit.empty());
  EXPECT_EQ("", pins[1].layout);
  const host_v1::Command remove_command = OnlyCommand(h);
  const host_v1::DeletePin* remove = DeletePinOf(remove_command);
  ASSERT_NE(nullptr, remove);
  EXPECT_EQ("pa", remove->id);
  EXPECT_EQ(std::optional<host_v1::PinOwner>(ProfileOwner("Default")),
            remove->owner);
  EXPECT_EQ(7, remove->scope_generation);
  EXPECT_TRUE(remove->only_this_pane);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
}

// The old store resolves the guid in (profile, Space) first
// (phi_local_store.cc RemovePin, ResolveActivePin): another profile's Pin
// and an unknown one are false.
TEST_F(DataCoreWriteTest, ARemoveOfAPinNotOfThatSpaceSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Pins()->RemovePin("w1", "Default", "s2"));
    EXPECT_FALSE(h.source->Pins()->RemovePin("nope", "Default", "s2"));
    EXPECT_FALSE(h.source->Pins()->RemovePin("", "Default", "s2"));
  });
  ExpectNoPinSubmission(h, log);
}

TEST_F(DataCoreWriteTest, APinRemoveThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "RemovePin", [](PinStore& pins) {
    return !pins.RemovePin("p1", "Default", "default-space");
  });
}

// An existing Pin is never answered Unchanged: such an answer is a refusal.
TEST_F(DataCoreWriteTest, APinRemoveAnsweredUnchangedIsRefused) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kUnchanged>();
    h.core.QueueOutcome(ticket, outcome);
  };
  bool removed = true;
  const std::string log = h.Call([&] {
    removed = h.source->Pins()->RemovePin("p1", "Default", "default-space");
  });
  EXPECT_FALSE(removed);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: RemovePin was not written "
                     "(unchanged)\n"))
      << log;
}

// --- UpdatePinUrl, UpdatePin ---

const host_v1::EditPin* EditPinOf(const host_v1::Command& command) {
  return std::get_if<host_v1::Command::kEditPin>(&command.kind);
}

// Replace Saved URL: the address alone ("An absent member keeps its
// value", phi_host.proto EditPin), the row's owner and the generation.
TEST_F(DataCoreWriteTest, AChangedPinUrlSendsNoTitle) {
  WriteHarness h(Dir(), SeedPins);
  bool updated = false;
  const std::string log = h.Call([&] {
    updated = h.source->Pins()->UpdatePinUrl("w1", "http://127.0.0.1/next");
  });
  EXPECT_TRUE(updated);
  EXPECT_EQ("", log);
  const std::vector<PinRecord> work = h.source->Pins()->Pins("Work", "");
  ASSERT_EQ(1u, work.size());
  EXPECT_EQ("http://127.0.0.1/next", work[0].url);
  EXPECT_EQ("T w1", work[0].title);
  const host_v1::Command edit_command = OnlyCommand(h);
  const host_v1::EditPin* edit = EditPinOf(edit_command);
  ASSERT_NE(nullptr, edit);
  EXPECT_EQ("w1", edit->id);
  EXPECT_EQ(std::optional<host_v1::PinOwner>(ProfileOwner("Work")),
            edit->owner);
  EXPECT_EQ(7, edit->scope_generation);
  EXPECT_FALSE(edit->title.has_value());
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/next")),
            edit->url);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
}

// The editor's Save: the address and the title in one write, an empty title
// included (the old store writes it, phi_local_store.cc UpdatePin).
TEST_F(DataCoreWriteTest, AnUpdatedPinSendsItsTitleEvenWhenEmpty) {
  WriteHarness h(Dir(), SeedPins);
  EXPECT_TRUE(h.source->Pins()->UpdatePin("p1", "http://127.0.0.1/m", "Mail"));
  const host_v1::Command edit_command = LastCommand(h);
  const host_v1::EditPin* edit = EditPinOf(edit_command);
  ASSERT_NE(nullptr, edit);
  EXPECT_EQ(std::optional<std::string>("Mail"), edit->title);
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/m")),
            edit->url);
  EXPECT_EQ("Mail", DefaultPins(h)[0].title);
  EXPECT_TRUE(h.source->Pins()->UpdatePin("p1", "http://127.0.0.1/m", ""));
  const host_v1::Command edit_again = LastCommand(h);
  edit = EditPinOf(edit_again);
  ASSERT_NE(nullptr, edit);
  EXPECT_EQ(std::optional<std::string>(""), edit->title);
  EXPECT_EQ("", DefaultPins(h)[0].title);
}

// Equal values: the core answers Unchanged (DC pins.rs plan_edit), true.
TEST_F(DataCoreWriteTest, AnUnchangedPinEditIsTrue) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kUnchanged>();
    h.core.QueueOutcome(ticket, outcome);
  };
  std::string log = h.Call([&] {
    EXPECT_TRUE(h.source->Pins()->UpdatePinUrl("p1", "http://127.0.0.1/p1"));
    EXPECT_TRUE(
        h.source->Pins()->UpdatePin("p1", "http://127.0.0.1/p1", "T p1"));
  });
  EXPECT_EQ("", log);
}

// The old store: an empty url and an unknown row are false.
TEST_F(DataCoreWriteTest, APinEditTheOldStoreRefusesSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Pins()->UpdatePinUrl("p1", ""));
    EXPECT_FALSE(h.source->Pins()->UpdatePinUrl("nope", "http://127.0.0.1/"));
    EXPECT_FALSE(h.source->Pins()->UpdatePin("p1", "", "T"));
    EXPECT_FALSE(h.source->Pins()->UpdatePin("nope", "http://127.0.0.1/", "T"));
  });
  ExpectNoPinSubmission(h, log);
}

TEST_F(DataCoreWriteTest, APinUrlChangeThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "UpdatePinUrl", [](PinStore& pins) {
    return !pins.UpdatePinUrl("p1", "http://127.0.0.1/next");
  });
}

TEST_F(DataCoreWriteTest, APinUpdateThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "UpdatePin", [](PinStore& pins) {
    return !pins.UpdatePin("p1", "http://127.0.0.1/next", "N");
  });
}

// --- CreatePinUnit and RemovePinUnit ---

// Pin Split of two: ONE CreatePins whose two entries name each other's batch
// position as partner, each with the layout (Mac DataCorePins.swift:152-160);
// appended; listed as one unit when the call returns.
TEST_F(DataCoreWriteTest, APinnedPairIsCreatedByOneCommand) {
  WriteHarness h(Dir(), SeedPins);
  std::vector<std::string> ids;
  const std::string log = h.Call([&] {
    ids = h.source->Pins()->CreatePinUnit(
        "Default", "default-space",
        {{"http://127.0.0.1/l", "L"}, {"http://127.0.0.1/r", "R"}},
        "horizontal", std::nullopt);
  });
  EXPECT_EQ((std::vector<std::string>{"P1", "P2"}), ids);
  EXPECT_EQ("", log);
  const std::vector<PinRecord> pins = DefaultPins(h);
  EXPECT_EQ((std::vector<std::string>{"p1", "pa", "pb", "pc", "P1", "P2"}),
            Guids(pins));
  ASSERT_EQ(6u, pins.size());
  EXPECT_EQ((std::vector<std::string>{"P1", "P2"}), pins[4].unit);
  EXPECT_EQ("horizontal", pins[5].layout);
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::CreatePins* create = CreatePinsOf(command);
  ASSERT_NE(nullptr, create);
  EXPECT_EQ(std::optional<host_v1::PinOwner>(ProfileOwner("Default")),
            create->owner);
  EXPECT_EQ(7, create->scope_generation);
  EXPECT_FALSE(create->index.has_value());
  ASSERT_EQ(2u, create->entries.size());
  EXPECT_EQ("L", create->entries[0].title);
  EXPECT_EQ(std::optional<host_v1::UrlInput>(Typed("http://127.0.0.1/r")),
            create->entries[1].url);
  EXPECT_EQ(std::optional<uint32_t>(1), create->entries[0].partner);
  EXPECT_EQ(std::optional<uint32_t>(0), create->entries[1].partner);
  for (const host_v1::NewPin& entry : create->entries) {
    EXPECT_EQ(std::optional<std::string>("horizontal"), entry.layout);
    EXPECT_TRUE(entry.panes.empty());
  }
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
}

// Three or four: ONE CreatePins, every entry stating the same batch positions
// in pane order and the same layout, no partner (Mac DataCorePins.swift:
// 161-162; DC AccountSession.swift splitPins).
TEST_F(DataCoreWriteTest, AUnitOfThreeOrFourIsCreatedByOneCommand) {
  for (const size_t count : {3u, 4u}) {
    SCOPED_TRACE(count);
    WriteHarness h(Dir(), SeedPins);
    std::vector<PinStore::PinPane> panes;
    std::vector<uint32_t> positions;
    for (size_t i = 0; i < count; ++i) {
      panes.push_back({"http://127.0.0.1/" + std::to_string(i), "T"});
      positions.push_back(static_cast<uint32_t>(i));
    }
    std::vector<std::string> ids;
    h.Call([&] {
      ids = h.source->Pins()->CreatePinUnit("Default", "default-space", panes,
                                            "vertical", std::nullopt);
    });
    ASSERT_EQ(count, ids.size());
    const std::vector<PinRecord> pins = DefaultPins(h);
    ASSERT_EQ(4u + count, pins.size());
    for (size_t i = 0; i < count; ++i) {
      EXPECT_EQ(ids[i], pins[4 + i].guid);
      EXPECT_EQ(ids, pins[4 + i].unit);
      EXPECT_EQ("vertical", pins[4 + i].layout);
    }
    const host_v1::Command command = OnlyCommand(h);
    const host_v1::CreatePins* create = CreatePinsOf(command);
    ASSERT_NE(nullptr, create);
    ASSERT_EQ(count, create->entries.size());
    for (const host_v1::NewPin& entry : create->entries) {
      EXPECT_EQ(positions, entry.panes);
      EXPECT_FALSE(entry.partner.has_value());
      EXPECT_EQ(std::optional<std::string>("vertical"), entry.layout);
    }
  }
}

// Fewer than two panes, more than four (Mac SplitGroup.maxPaneCount,
// BrowserState+Split.swift:111; the core refuses other lists), an empty
// address: refused before the core, nothing submitted.
TEST_F(DataCoreWriteTest, AUnitTheCoreWouldRefuseSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  const PinStore::PinPane pane = {"http://127.0.0.1/x", "X"};
  const std::string log = h.Call([&] {
    PinStore* pins = h.source->Pins();
    EXPECT_TRUE(pins->CreatePinUnit("Default", "default-space", {pane}, "",
                                    std::nullopt)
                    .empty());
    EXPECT_TRUE(pins->CreatePinUnit("Default", "default-space",
                                    {pane, pane, pane, pane, pane}, "",
                                    std::nullopt)
                    .empty());
    EXPECT_TRUE(pins->CreatePinUnit("Default", "default-space",
                                    {pane, {"", "E"}}, "", std::nullopt)
                    .empty());
  });
  ExpectNoPinSubmission(h, log);
}

TEST_F(DataCoreWriteTest, AUnitThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "CreatePinUnit", [](PinStore& pins) {
    return pins
        .CreatePinUnit(
            "Default", "default-space",
            {{"http://127.0.0.1/l", "L"}, {"http://127.0.0.1/r", "R"}},
            "vertical", std::nullopt)
        .empty();
  });
}

// Unpin Split: ONE DeletePin of the whole unit (only_this_pane false; Mac
// BrowserState.swift:9038, DataCorePinStore.swift:390-397).
TEST_F(DataCoreWriteTest, AWholeUnitIsDeletedByOneCommand) {
  WriteHarness h(Dir(), SeedPins);
  bool removed = false;
  const std::string log = h.Call([&] {
    removed = h.source->Pins()->RemovePinUnit("pb", "Default", "s2");
  });
  EXPECT_TRUE(removed);
  EXPECT_EQ("", log);
  EXPECT_EQ((std::vector<std::string>{"p1", "pc"}), Guids(DefaultPins(h)));
  const host_v1::Command command = OnlyCommand(h);
  const host_v1::DeletePin* remove = DeletePinOf(command);
  ASSERT_NE(nullptr, remove);
  EXPECT_EQ("pb", remove->id);
  EXPECT_EQ(std::optional<host_v1::PinOwner>(ProfileOwner("Default")),
            remove->owner);
  EXPECT_EQ(7, remove->scope_generation);
  EXPECT_FALSE(remove->only_this_pane);
}

TEST_F(DataCoreWriteTest, AUnitOfThreeGoesWhole) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    SeedPins(core);
    for (const char* id : {"u1", "u2", "u3"}) {
      host_v1::PinRow row = Pin(id, ProfileOwner("Default"));
      row.panes = {"u1", "u2", "u3"};
      core.pins.push_back(row);
    }
  });
  EXPECT_TRUE(h.source->Pins()->RemovePinUnit("u2", "Default", "s2"));
  EXPECT_EQ((std::vector<std::string>{"p1", "pa", "pb", "pc"}),
            Guids(DefaultPins(h)));
  EXPECT_FALSE(DeletePinOf(OnlyCommand(h))->only_this_pane);
}

TEST_F(DataCoreWriteTest, AUnitDeleteThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "RemovePinUnit", [](PinStore& pins) {
    return !pins.RemovePinUnit("pa", "Default", "default-space");
  });
}

// --- MovePinUnit ---

// ONE TransferPin within the owner, the index a row of the list without the
// unit's rows (Mac DataCorePinStore.swift:407-416).
TEST_F(DataCoreWriteTest, AUnitMovesByOneTransferWithinItsOwner) {
  struct Case {
    const char* guid;
    const char* before;
    int64_t index;
    std::vector<std::string> order;
  };
  const std::vector<Case> cases = {
      {"p1", "pc", 2, {"pa", "pb", "p1", "pc"}},
      {"p1", "", 3, {"pa", "pb", "pc", "p1"}},
      {"pb", "p1", 0, {"pa", "pb", "p1", "pc"}},
      {"pa", "", 2, {"p1", "pc", "pa", "pb"}},
      {"pc", "pb", 1, {"p1", "pc", "pa", "pb"}},
      // Where it is: Unchanged, a success.
      {"p1", "pa", 0, {"p1", "pa", "pb", "pc"}},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(std::string(c.guid) + " before " + c.before);
    WriteHarness h(Dir(), SeedPins);
    bool moved = false;
    const std::string log = h.Call([&] {
      moved = h.source->Pins()->MovePinUnit(c.guid, c.before, "Default", "s2");
    });
    EXPECT_TRUE(moved);
    EXPECT_EQ("", log);
    EXPECT_EQ(c.order, Guids(DefaultPins(h)));
    ASSERT_EQ(1u, h.core.commands.size());
    const host_v1::Command command = OnlyCommand(h);
    const auto* transfer =
        std::get_if<host_v1::Command::kTransferPin>(&command.kind);
    ASSERT_NE(nullptr, transfer);
    host_v1::TransferPin expected;
    expected.id = c.guid;
    expected.source = ProfileOwner("Default");
    expected.target = ProfileOwner("Default");
    expected.index = c.index;
    expected.scope_generation = 7;
    EXPECT_EQ(expected, *transfer);
  }
}

TEST_F(DataCoreWriteTest, AUnitMoveOfNoRecordOrIntoItselfIsNotSent) {
  WriteHarness h(Dir(), SeedPins);
  const std::string log = h.Call([&] {
    PinStore* pins = h.source->Pins();
    EXPECT_FALSE(pins->MovePinUnit("none", "", "Default", "s2"));
    EXPECT_FALSE(pins->MovePinUnit("p1", "none", "Default", "s2"));
    EXPECT_FALSE(pins->MovePinUnit("p1", "w1", "Default", "s2"));
    EXPECT_FALSE(pins->MovePinUnit("pa", "pb", "Default", "s2"));
    EXPECT_FALSE(pins->MovePinUnit("p1", "p1", "Default", "s2"));
  });
  ExpectNoPinSubmission(h, log);
}

TEST_F(DataCoreWriteTest, AUnitMoveThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "MovePinUnit", [](PinStore& pins) {
    return !pins.MovePinUnit("p1", "", "Default", "default-space");
  });
}

// --- UpdatePinIcon ---

// An icon is set on this device (phi_host.proto SetPinIcon: no operation,
// the mount's store); "default" resets it (the icon is absent).
TEST_F(DataCoreWriteTest, APinsIconIsSetAndResetByDefault) {
  WriteHarness h(Dir(), SeedPins);
  bool set = false;
  const std::string log =
      h.Call([&] { set = h.source->Pins()->UpdatePinIcon("pc", "phi:star"); });
  EXPECT_TRUE(set);
  EXPECT_EQ("", log);
  EXPECT_TRUE(h.core.commands.empty());
  ASSERT_EQ(1u, h.core.pin_icons.size());
  EXPECT_EQ(kStore, h.core.pin_icons[0].store);
  EXPECT_EQ("pc", h.core.pin_icons[0].pin);
  EXPECT_EQ(std::optional<std::string>("phi:star"), h.core.pin_icons[0].icon);
  EXPECT_EQ("phi:star", DefaultPins(h)[3].icon);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
  EXPECT_TRUE(h.source->Pins()->UpdatePinIcon("pc", "default"));
  ASSERT_EQ(2u, h.core.pin_icons.size());
  EXPECT_FALSE(h.core.pin_icons[1].icon.has_value());
  EXPECT_EQ("", DefaultPins(h)[3].icon);
}

// DIFFERENCE with the old store (which answers false for the icon the Pin
// has): the core's UNCHANGED is true; the one caller ignores
// the answer (pinned_actions.cc ChangeIcon).
TEST_F(DataCoreWriteTest, ThePinsOwnIconAgainIsTrue) {
  WriteHarness h(Dir(), SeedPins);
  ASSERT_TRUE(h.source->Pins()->UpdatePinIcon("pc", "phi:star"));
  bool set = false;
  const std::string log =
      h.Call([&] { set = h.source->Pins()->UpdatePinIcon("pc", "phi:star"); });
  EXPECT_TRUE(set);
  EXPECT_EQ("", log);
  EXPECT_EQ(2u, h.core.pin_icons.size());
}

// What the core would refuse at the submit (phi_host.proto SetPinIcon: 1 to
// 256 UTF-8 bytes, no control character; DC data_pin_icon.rs
// valid_pin_icon), an empty icon (the old store's refusal) and an unknown
// Pin: false, nothing submitted, no line.
TEST_F(DataCoreWriteTest, AnIconTheCoreWouldRefuseSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Pins()->UpdatePinIcon("pc", ""));
    EXPECT_FALSE(h.source->Pins()->UpdatePinIcon("nope", "phi:star"));
    EXPECT_FALSE(h.source->Pins()->UpdatePinIcon("pc", std::string(257, 'x')));
    EXPECT_FALSE(h.source->Pins()->UpdatePinIcon("pc", "phi:\nstar"));
    EXPECT_FALSE(h.source->Pins()->UpdatePinIcon("pc", "phi:\x7f"));
    EXPECT_FALSE(h.source->Pins()->UpdatePinIcon("pc", "phi:\xc2\x85"));
  });
  ExpectNoPinSubmission(h, log);
  // 256 bytes and a character that is not a control one are sent.
  EXPECT_TRUE(h.source->Pins()->UpdatePinIcon("pc", std::string(256, 'x')));
  EXPECT_TRUE(h.source->Pins()->UpdatePinIcon("pc", "emoji:\xc3\xa9"));
  EXPECT_EQ(2u, h.core.pin_icons.size());
}

// PinIconSet REFUSED: false with its line (the rejection's code).
TEST_F(DataCoreWriteTest, ARefusedPinIconIsFalseWithItsLine) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::PinIconSet answer;
    answer.outcome = host_v1::PinIconOutcome::kRefused;
    answer.rejection.emplace().code = host_v1::RejectionCode::kStaleScope;
    h.core.QueueCompleted<host_v1::Completed::kPinIconSet>(ticket, answer);
  };
  bool set = true;
  const std::string log =
      h.Call([&] { set = h.source->Pins()->UpdatePinIcon("pc", "phi:star"); });
  EXPECT_FALSE(set);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: UpdatePinIcon was not written "
                     "(rejected 14)\n"))
      << log;
}

TEST_F(DataCoreWriteTest, APinIconThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "UpdatePinIcon", [](PinStore& pins) {
    return !pins.UpdatePinIcon("pc", "phi:star");
  });
}

// --- SetLastSeen through PinStore ---

// A Pin's mark: the wall clock, the store set by the channel, PINS read
// again, the notice after the call.
TEST_F(DataCoreWriteTest, APinsSeenMarkIsTheWallClockAndToldAfterTheCall) {
  WriteHarness h(Dir(), SeedPins);
  bool seen = false;
  const int64_t before = NowMs();
  const std::string log =
      h.Call([&] { seen = h.source->Pins()->SetLastSeen("p1"); });
  const int64_t after = NowMs();
  EXPECT_TRUE(seen);
  EXPECT_EQ("", log);
  EXPECT_TRUE(h.core.commands.empty());
  ASSERT_EQ(1u, h.core.marks.size());
  EXPECT_EQ(kStore, h.core.marks[0].store);
  EXPECT_EQ("p1", h.core.marks[0].row);
  EXPECT_LE(before, h.core.marks[0].seen_ms);
  EXPECT_GE(after, h.core.marks[0].seen_ms);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
}

// A bookmark's id through PinStore is marked too (the old
// source's SetLastSeen is shared with BookmarkStore, core_space_source.cc).
TEST_F(DataCoreWriteTest, ABookmarksSeenMarkThroughThePinStoreIsTrue) {
  WriteHarness h(Dir(), SeedPins);
  bool seen = false;
  const std::string log =
      h.Call([&] { seen = h.source->Pins()->SetLastSeen("a"); });
  EXPECT_TRUE(seen);
  EXPECT_EQ("", log);
  ASSERT_EQ(1u, h.core.marks.size());
  EXPECT_EQ("a", h.core.marks[0].row);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.bookmarks);
}

TEST_F(DataCoreWriteTest, APinStoreMarkOfAFolderOrOfNoRowSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Pins()->SetLastSeen("f"));
    EXPECT_FALSE(h.source->Pins()->SetLastSeen("nope"));
    EXPECT_FALSE(h.source->Pins()->SetLastSeen(""));
  });
  ExpectNoPinSubmission(h, log);
}

// RowSeenOutcome UNCHANGED is true; REFUSED (a pending scope choice is
// STALE_SCOPE, DC data_pins.rs seen_gate) is false with its line.
TEST_F(DataCoreWriteTest, AnUnchangedPinMarkIsTrueAndARefusedOneFalse) {
  WriteHarness h(Dir(), SeedPins);
  host_v1::RowSeen answer;
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    h.core.QueueCompleted<host_v1::Completed::kRowSeen>(ticket, answer);
  };
  answer.outcome = host_v1::RowSeenOutcome::kUnchanged;
  bool seen = false;
  std::string log = h.Call([&] { seen = h.source->Pins()->SetLastSeen("p1"); });
  EXPECT_TRUE(seen);
  EXPECT_EQ("", log);
  answer.outcome = host_v1::RowSeenOutcome::kRefused;
  answer.rejection.emplace().code = host_v1::RejectionCode::kStaleScope;
  log = h.Call([&] { seen = h.source->Pins()->SetLastSeen("p1"); });
  EXPECT_FALSE(seen);
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: SetLastSeen was not written "
                     "(rejected 14)\n"))
      << log;
}

TEST_F(DataCoreWriteTest, APinMarkThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "SetLastSeen",
                       [](PinStore& pins) { return !pins.SetLastSeen("p1"); });
}

// An App Pin's write names the app (the row's own owner).
TEST_F(DataCoreWriteTest, AnAppPinsWriteNamesTheApp) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    core.pin_scope = host_v1::PinScope::kApp;
    core.pins = {Pin("x", AppOwner())};
  });
  EXPECT_TRUE(h.source->Pins()->UpdatePinUrl("x", "http://127.0.0.1/y"));
  const host_v1::Command edit_command = OnlyCommand(h);
  const host_v1::EditPin* edit = EditPinOf(edit_command);
  ASSERT_NE(nullptr, edit);
  EXPECT_EQ(std::optional<host_v1::PinOwner>(AppOwner()), edit->owner);
}

// --- The scope change through the core. The contract: pin_store.h ChangeScope,
// Variants, ResolvePin; phi_host.proto ChangePinScope ("The answer is
// PinScopeRequested when the scope changes; the conversion itself is
// ApplyPinScope"), ApplyPinScope ("The core can also apply a requested scope by
// itself, and then announces it with PinScopeApplied"), CancelPinScope,
// ReadPinIdChanges, ReadLastPinScopeConversion, PinIdChanges. ---

// The |index|th command submitted, of kind |Index|; an empty one (and a
// failure) when there is none such.
template <size_t Index>
auto NthCommand(WriteHarness& h, size_t index) {
  using Member =
      std::variant_alternative_t<Index, decltype(host_v1::Command::kind)>;
  if (index >= h.core.commands.size()) {
    ADD_FAILURE() << "no command " << index;
    return Member();
  }
  const host_v1::Command command = CommandOf(h.core.commands[index]);
  const Member* member = std::get_if<Index>(&command.kind);
  EXPECT_NE(nullptr, member) << "command " << index;
  return member ? *member : Member();
}

// The id reads submitted (ReadLastPinScopeConversion "L", ReadPinIdChanges
// "R:<operation>"), in order.
std::vector<std::string> IdReads(WriteHarness& h) {
  std::vector<std::string> reads;
  for (const host_v1::Submission& submission : h.core.others) {
    if (const auto* last =
            std::get_if<host_v1::Submission::kReadLastPinScopeConversion>(
                &submission.work)) {
      reads.push_back(last->store == kStore ? "L" : "L:?");
    } else if (const auto* ids =
                   std::get_if<host_v1::Submission::kReadPinIdChanges>(
                       &submission.work)) {
      reads.push_back("R:" + ids->operation);
    }
  }
  return reads;
}

// The new id of |old| in |owner| after the last conversion ("" for none).
std::string CopyOf(WriteHarness& h,
                   const std::string& old,
                   const host_v1::PinOwner& owner) {
  const auto found = h.core.conversions.find(h.core.last_conversion);
  if (found == h.core.conversions.end()) {
    return std::string();
  }
  for (const host_v1::OwnerPinIdChanges& entry : found->second.owners) {
    if (entry.owner == owner) {
      for (const host_v1::PinIdChange& change : entry.changes) {
        if (change.old_id == old) {
          return change.new_id;
        }
      }
    }
  }
  return std::string();
}

// Copies every row of the old scope into the default Space and "s2" of
// its profile (a narrowing to Space, phi_host.proto OwnerPinIdChanges).
void IntoBothSpaces(OneThreadMount& core) {
  core.convert_owners = [](const host_v1::PinRow& row, host_v1::PinScope) {
    const host_v1::PinOwner owner = row.owner.value_or(host_v1::PinOwner());
    const std::string* profile =
        std::get_if<host_v1::PinOwner::kProfile>(&owner.kind);
    const std::string name = profile ? *profile : "Default";
    return std::vector<host_v1::PinOwner>{PinSpaceOwner(name, ""),
                                          PinSpaceOwner(name, "s2")};
  };
}

// Two steps in one call: the request under the view's
// scope and generation with the preferred owner, then ApplyPinScope of the
// pending choice the re-read shows (its transition is the request's
// operation, phi_host.proto CancelPinScope); then the id map of the
// conversion (ReadLastPinScopeConversion, then ReadPinIdChanges with its
// operation). The new scope is shown when the call returns; the notice
// comes after it.
TEST_F(DataCoreWriteTest, AScopeChangeIsRequestedThenAppliedInOneCall) {
  WriteHarness h(Dir(), SeedPins);
  PinScopeChange result = PinScopeChange::kFailed;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kChanged, result);
  EXPECT_EQ("", log);
  ASSERT_EQ(2u, h.core.commands.size());
  const host_v1::ChangePinScope change =
      NthCommand<host_v1::Command::kChangePinScope>(h, 0);
  EXPECT_EQ(host_v1::PinScope::kProfile, change.source);
  EXPECT_EQ(host_v1::PinScope::kApp, change.target);
  EXPECT_EQ(7, change.generation);
  EXPECT_EQ(std::optional<std::string>("Default"), change.preferred_profile);
  EXPECT_EQ(std::optional<std::string>("s2"), change.preferred_space);
  const host_v1::ApplyPinScope apply =
      NthCommand<host_v1::Command::kApplyPinScope>(h, 1);
  ASSERT_EQ(1u, h.core.requested.size());
  EXPECT_EQ(h.core.commands[0].operation, apply.transition);
  EXPECT_EQ(h.core.requested[0].desired_revision, apply.desired_revision);
  EXPECT_EQ(
      (std::vector<std::string>{"L", "R:" + h.core.commands[1].operation}),
      IdReads(h));
  EXPECT_EQ(PinnedTabScope::kApp, h.source->Pins()->Scope());
  EXPECT_EQ(5u, h.source->Pins()->Pins("Work", "elsewhere").size());
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
}

// The default Space is not sent as the preferred Space; no
// profile, no preferred profile.
TEST_F(DataCoreWriteTest, TheDefaultSpaceIsNoPreferredSpace) {
  WriteHarness h(Dir(), SeedPins);
  EXPECT_EQ(PinScopeChange::kChanged,
            h.source->Pins()->ChangeScope(PinnedTabScope::kSpace, "",
                                          "default-space"));
  const host_v1::ChangePinScope change =
      NthCommand<host_v1::Command::kChangePinScope>(h, 0);
  EXPECT_EQ(host_v1::PinScope::kSpace, change.target);
  EXPECT_FALSE(change.preferred_profile.has_value());
  EXPECT_FALSE(change.preferred_space.has_value());
}

// The scope it has, nothing pending: Unchanged before the core, as the
// old source (core_space_source.cc ChangeScope).
TEST_F(DataCoreWriteTest, TheScopeItHasSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  const std::string log = h.Call([&] {
    EXPECT_EQ(PinScopeChange::kUnchanged,
              h.source->Pins()->ChangeScope(PinnedTabScope::kProfile, "Default",
                                            "s2"));
  });
  ExpectNoPinSubmission(h, log);
  EXPECT_TRUE(h.core.others.empty());
}

// The core's Unchanged for the request (the target is its desired scope
// already, DC data_pin_scope.rs) is Unchanged; nothing is applied.
TEST_F(DataCoreWriteTest, AnUnchangedRequestIsUnchanged) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kUnchanged>();
    h.core.QueueOutcome(ticket, outcome);
  };
  EXPECT_EQ(
      PinScopeChange::kUnchanged,
      h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2"));
  EXPECT_EQ(1u, h.core.commands.size());
  EXPECT_TRUE(h.core.others.empty());
}

// A choice pending at entry (a kill between the steps
// left it) fails with its line, nothing submitted.
TEST_F(DataCoreWriteTest, AChoicePendingAtEntryFailsAndSubmitsNothing) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    SeedPins(core);
    host_v1::PendingPinScope& pending = core.pin_pending.emplace();
    pending.transition = std::string(16, 't');
    pending.target = host_v1::PinScope::kApp;
    pending.desired_revision = 1;
  });
  PinScopeChange result = PinScopeChange::kChanged;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kSpace, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kFailed, result);
  EXPECT_EQ(
      "[PhiClient] data core: ChangeScope was not written (a scope "
      "change is pending)\n",
      log);
  EXPECT_TRUE(h.core.commands.empty());
}

// The core's follower applied the choice during the request
// (its PinScopeApplied came before the answer): the re-read shows the
// target and nothing pending, so nothing is left to apply; the map is the
// follower's operation's.
TEST_F(DataCoreWriteTest, AChoiceTheFollowerAppliedDuringTheRequestChanged) {
  WriteHarness h(Dir(), SeedPins);
  h.core.follower_applies = true;
  PinScopeChange result = PinScopeChange::kFailed;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kChanged, result);
  EXPECT_EQ("", log);
  EXPECT_EQ(1u, h.core.commands.size());
  EXPECT_EQ((std::vector<std::string>{"L", "R:" + h.core.follower_operation}),
            IdReads(h));
  EXPECT_EQ(PinnedTabScope::kApp, h.source->Pins()->Scope());
  const std::string copy = CopyOf(h, "p1", AppOwner());
  ASSERT_FALSE(copy.empty());
  EXPECT_EQ(copy, h.source->Pins()->ResolvePin("p1", "Default", "s2"));
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_EQ((std::vector<std::string>{"L", "R:" + h.core.follower_operation}),
            IdReads(h));
}

// The follower applied between the request and the host's
// Apply, which the core then answers STALE_SCOPE; the re-read shows the
// target and nothing pending: converted, no line.
TEST_F(DataCoreWriteTest, AnApplyTheFollowerWasFirstToIsAChange) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    if (CommandOf(execute).kind.index() != host_v1::Command::kApplyPinScope) {
      h.core.Apply(execute, ticket);
      return;
    }
    h.core.Convert(h.core.follower_operation);
    h.core.QueueChanged({host_v1::Family::kPins});
    host_v1::PinScopeApplied applied;
    applied.operation = h.core.follower_operation;
    applied.revision = h.core.revision;
    h.core.QueuePinScopeApplied(applied);
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kRejected>().code =
        host_v1::RejectionCode::kStaleScope;
    h.core.QueueOutcome(ticket, outcome);
  };
  PinScopeChange result = PinScopeChange::kFailed;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kChanged, result);
  EXPECT_EQ("", log);
  EXPECT_EQ(2u, h.core.commands.size());
  EXPECT_EQ((std::vector<std::string>{"L", "R:" + h.core.follower_operation}),
            IdReads(h));
  EXPECT_EQ(CopyOf(h, "p1", AppOwner()),
            h.source->Pins()->ResolvePin("p1", "Default", "s2"));
}

// An Apply the core refused is cancelled (the same transition
// and revision), with one line; the scope and the Pins are as they were
// ("the store is as it was before", pin_store.h PinScopeChange). Refused
// as SCOPE_APPLICATION_BLOCKED (22) it is kBlocked.
TEST_F(DataCoreWriteTest, ARefusedApplyIsCancelledAndTheScopeStays) {
  WriteHarness h(Dir(), SeedPins);
  const std::vector<PinRecord> before = DefaultPins(h);
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    if (CommandOf(execute).kind.index() == host_v1::Command::kApplyPinScope) {
      host_v1::Outcome outcome;
      outcome.kind.emplace<host_v1::Outcome::kRejected>().code =
          host_v1::RejectionCode::kScopeApplicationBlocked;
      h.core.QueueOutcome(ticket, outcome);
      return;
    }
    h.core.Apply(execute, ticket);
  };
  PinScopeChange result = PinScopeChange::kChanged;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kBlocked, result);
  EXPECT_EQ(
      "[PhiClient] data core: ChangeScope was not written (rejected "
      "22)\n",
      log);
  ASSERT_EQ(3u, h.core.commands.size());
  const host_v1::CancelPinScope cancel =
      NthCommand<host_v1::Command::kCancelPinScope>(h, 2);
  EXPECT_EQ(h.core.commands[0].operation, cancel.transition);
  EXPECT_EQ(h.core.requested[0].desired_revision, cancel.desired_revision);
  EXPECT_FALSE(h.core.pin_pending.has_value());
  EXPECT_TRUE(h.core.others.empty());
  EXPECT_EQ(PinnedTabScope::kProfile, h.source->Pins()->Scope());
  EXPECT_EQ(before, DefaultPins(h));
}

// Guard: an Apply refused with any other code than 22 stays kFailed,
// with the same line, cancel and unchanged store.
TEST_F(DataCoreWriteTest, AnApplyRefusedForAnotherReasonStaysFailed) {
  WriteHarness h(Dir(), SeedPins);
  const std::vector<PinRecord> before = DefaultPins(h);
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    if (CommandOf(execute).kind.index() == host_v1::Command::kApplyPinScope) {
      host_v1::Outcome outcome;
      outcome.kind.emplace<host_v1::Outcome::kRejected>().code =
          host_v1::RejectionCode::kStaleRevision;
      h.core.QueueOutcome(ticket, outcome);
      return;
    }
    h.core.Apply(execute, ticket);
  };
  PinScopeChange result = PinScopeChange::kChanged;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kFailed, result);
  EXPECT_EQ(
      "[PhiClient] data core: ChangeScope was not written (rejected "
      "1)\n",
      log);
  ASSERT_EQ(3u, h.core.commands.size());
  const host_v1::CancelPinScope cancel =
      NthCommand<host_v1::Command::kCancelPinScope>(h, 2);
  EXPECT_EQ(h.core.commands[0].operation, cancel.transition);
  EXPECT_EQ(h.core.requested[0].desired_revision, cancel.desired_revision);
  EXPECT_FALSE(h.core.pin_pending.has_value());
  EXPECT_TRUE(h.core.others.empty());
  EXPECT_EQ(PinnedTabScope::kProfile, h.source->Pins()->Scope());
  EXPECT_EQ(before, DefaultPins(h));
}

// The cancel refused too: one line more; the choice stays pending.
TEST_F(DataCoreWriteTest, ARefusedCancelIsOneLineMore) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    if (CommandOf(execute).kind.index() == host_v1::Command::kChangePinScope) {
      h.core.Apply(execute, ticket);
      return;
    }
    host_v1::Outcome outcome;
    outcome.kind.emplace<host_v1::Outcome::kRejected>().code =
        host_v1::RejectionCode::kStaleRevision;
    h.core.QueueOutcome(ticket, outcome);
  };
  PinScopeChange result = PinScopeChange::kChanged;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kFailed, result);
  EXPECT_EQ(
      "[PhiClient] data core: ChangeScope was not written (rejected "
      "1)\n[PhiClient] data core: CancelPinScope was not written "
      "(rejected 1)\n",
      log);
  EXPECT_EQ(3u, h.core.commands.size());
  EXPECT_TRUE(h.core.pin_pending.has_value());
}

// A request the core refused applies nothing: kFailed, one line.
TEST_F(DataCoreWriteTest, ARefusedRequestAppliesNothing) {
  WriteHarness h(Dir(), SeedPins);
  h.core.scope_generation = 8;  // Not read again yet: STALE_SCOPE.
  PinScopeChange result = PinScopeChange::kChanged;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kFailed, result);
  EXPECT_EQ(
      "[PhiClient] data core: ChangeScope was not written (rejected "
      "14)\n",
      log);
  EXPECT_EQ(1u, h.core.commands.size());
}

TEST_F(DataCoreWriteTest, ARequestThatIsNotWrittenFails) {
  ExpectEachPinRefusal(Dir(), "ChangeScope", [](PinStore& pins) {
    return pins.ChangeScope(PinnedTabScope::kApp, "Default", "s2") ==
           PinScopeChange::kFailed;
  });
}

// An Apply without an answer (the mount ended; the conversion may be on
// disk) is not cancelled: kFailed, one line.
TEST_F(DataCoreWriteTest, TheMountEndingDuringTheApplyFails) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_execute = [&](const host_v1::ExecuteCommand& execute,
                          uint64_t ticket) {
    if (CommandOf(execute).kind.index() == host_v1::Command::kApplyPinScope) {
      h.core.QueueClosed();
      return;
    }
    h.core.Apply(execute, ticket);
  };
  PinScopeChange result = PinScopeChange::kChanged;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kFailed, result);
  EXPECT_EQ(1u, Count(log, " was not written ")) << log;
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: ChangeScope was not written (the "
                     "mount ended)\n"))
      << log;
  EXPECT_EQ(2u, h.core.commands.size());
}

// The scope DID change when the id reads fail:
// kChanged with one line; an old id then resolves to nothing.
TEST_F(DataCoreWriteTest, AFailedIdReadStillChangesTheScope) {
  WriteHarness h(Dir(), SeedPins);
  h.core.on_submission = [&](const host_v1::Submission&, uint64_t ticket) {
    host_v1::StoreError error;
    error.code = host_v1::StoreErrorCode::kStorage;
    h.core.QueueCompleted<host_v1::Completed::kFailed>(ticket, error);
  };
  PinScopeChange result = PinScopeChange::kFailed;
  const std::string log = h.Call([&] {
    result =
        h.source->Pins()->ChangeScope(PinnedTabScope::kApp, "Default", "s2");
  });
  EXPECT_EQ(PinScopeChange::kChanged, result);
  EXPECT_EQ(
      "[PhiClient] data core: the pin ids of a scope change were not "
      "read (store error 17)\n",
      log);
  EXPECT_EQ(PinnedTabScope::kApp, h.source->Pins()->Scope());
  EXPECT_EQ("", h.source->Pins()->ResolvePin("p1", "Default", "s2"));
  // The map the open tabs are paired by is empty, not missing: they are
  // left unresolved, never paired by a guess on their variants.
  using IdMap = std::map<std::string, std::string>;
  EXPECT_EQ(std::optional<IdMap>(IdMap()),
            h.source->Pins()->ScopeIdChanges("Default", "s2"));
}

// pin_store.h ResolvePin: "the copy of its pin a change of scope made":
// from the kept map, in the owner (profile, Space) names; a current id is
// itself; another owner's current Pin is never redirected; an unknown id
// is nothing.
TEST_F(DataCoreWriteTest, AnOldIdResolvesToItsCopyInTheOwnerThatAsks) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    SeedPins(core);
    IntoBothSpaces(core);
  });
  PinStore* pins = h.source->Pins();
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kSpace, "Default", "s2"));
  const std::string home = CopyOf(h, "p1", PinSpaceOwner("Default", ""));
  const std::string two = CopyOf(h, "p1", PinSpaceOwner("Default", "s2"));
  ASSERT_FALSE(home.empty() || two.empty());
  EXPECT_NE(home, two);
  EXPECT_EQ(two, pins->ResolvePin("p1", "Default", "s2"));
  EXPECT_EQ(home, pins->ResolvePin("p1", "Default", "default-space"));
  EXPECT_EQ(two, pins->ResolvePin(two, "Default", "s2"));
  EXPECT_EQ("", pins->ResolvePin(home, "Default", "s2"));
  EXPECT_EQ("", pins->ResolvePin("nope", "Default", "s2"));
  // RemovePin resolves first (pin_store.h RemovePin, the old store's
  // ResolveActivePin): the old id removes the copy of that owner.
  EXPECT_TRUE(pins->RemovePin("p1", "Default", "s2"));
  const host_v1::DeletePin removed =
      NthCommand<host_v1::Command::kDeletePin>(h, 2);
  EXPECT_EQ(two, removed.id);
}

// The map is that of the last conversion only (pin_store.h ResolvePin;
// the shared AGuidFromTwoChangesAgoResolvesToNothing).
TEST_F(DataCoreWriteTest, AnIdFromTwoChangesAgoResolvesToNothing) {
  WriteHarness h(Dir(), SeedPins);
  PinStore* pins = h.source->Pins();
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kApp, "Default", "s2"));
  ASSERT_NE("", pins->ResolvePin("p1", "Default", "s2"));
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kProfile, "Default", "s2"));
  EXPECT_EQ("", pins->ResolvePin("p1", "Default", "s2"));
}

// Variants answers from the kept map, so that the caller's
// pairing (pinned_rebind.h PairAcrossScopeChange, unchanged) pairs each
// Pin a Space instance saw with its copy: before a change a Pin's lineage
// is its own id; after it, each copy carries the lineage of the Pin it
// came from.
TEST_F(DataCoreWriteTest, TheVariantsPairEachPinWithItsCopy) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    SeedPins(core);
    IntoBothSpaces(core);
  });
  PinStore* pins = h.source->Pins();
  const std::vector<PinVariant> before = pins->Variants("Default", "s2");
  ASSERT_EQ(4u, before.size());
  EXPECT_EQ("p1", before[0].guid);
  EXPECT_EQ("p1", before[0].lineage);
  EXPECT_EQ("http://127.0.0.1/p1", before[0].url);
  EXPECT_EQ("T p1", before[0].title);
  // The pair's fields (pinned_rebind.h PinVariant).
  EXPECT_EQ("pa", before[1].guid);
  EXPECT_EQ("pb", before[1].partner_lineage);
  EXPECT_EQ("http://127.0.0.1/pb", before[1].partner_url);
  EXPECT_EQ("T pb", before[1].partner_title);
  EXPECT_EQ("vertical", before[1].layout);
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kSpace, "Default", "s2"));
  const std::vector<PinVariant> after = pins->Variants("Default", "s2");
  ASSERT_EQ(4u, after.size());
  EXPECT_EQ("p1", after[0].lineage);
  EXPECT_EQ("pb", after[1].partner_lineage);
  const std::map<std::string, std::string> pairs =
      PairAcrossScopeChange(before, after);
  ASSERT_EQ(4u, pairs.size());
  for (const char* old : {"p1", "pa", "pb", "pc"}) {
    EXPECT_EQ(CopyOf(h, old, PinSpaceOwner("Default", "s2")), pairs.at(old))
        << old;
  }
}

// A widening merges equal copies (phi_host.proto OwnerPinIdChanges:
// "several old IDs map to one new ID"): the merged Pin is listed once per
// Pin it came from, so that each Space instance pairs its own copy with
// it.
TEST_F(DataCoreWriteTest, AWideningPairsEveryCopyWithTheMergedPin) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    core.pin_scope = host_v1::PinScope::kSpace;
    host_v1::PinRow home = Pin("d1", PinSpaceOwner("Default", ""));
    host_v1::PinRow two = Pin("s1", PinSpaceOwner("Default", "s2"));
    two.title = home.title;
    two.url = home.url;
    core.pins = {home, two};
  });
  PinStore* pins = h.source->Pins();
  const std::vector<PinVariant> home =
      pins->Variants("Default", "default-space");
  const std::vector<PinVariant> two = pins->Variants("Default", "s2");
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kProfile, "Default", "s2"));
  const std::string merged = CopyOf(h, "d1", ProfileOwner("Default"));
  ASSERT_FALSE(merged.empty());
  ASSERT_EQ(merged, CopyOf(h, "s1", ProfileOwner("Default")));
  const std::vector<PinVariant> after = pins->Variants("Default", "s2");
  ASSERT_EQ(2u, after.size());
  EXPECT_EQ(merged, after[0].guid);
  EXPECT_EQ(merged, after[1].guid);
  EXPECT_EQ((std::map<std::string, std::string>{{"d1", merged}}),
            PairAcrossScopeChange(home, after));
  EXPECT_EQ((std::map<std::string, std::string>{{"s1", merged}}),
            PairAcrossScopeChange(two, after));
}

// A second change in the same run: the lineage carries over (the old
// store's lineage is shared by all copies of one pin, pinned_rebind.h), so
// the copies of the first change pair with theirs of the second.
TEST_F(DataCoreWriteTest, TheLineageCarriesOverASecondChange) {
  WriteHarness h(Dir(), SeedPins);
  PinStore* pins = h.source->Pins();
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kApp, "Default", "s2"));
  const std::vector<PinVariant> before = pins->Variants("Default", "s2");
  ASSERT_EQ(5u, before.size());
  EXPECT_EQ("p1", before[0].lineage);
  ASSERT_EQ(PinScopeChange::kChanged,
            pins->ChangeScope(PinnedTabScope::kProfile, "Default", "s2"));
  const std::vector<PinVariant> after = pins->Variants("Default", "s2");
  ASSERT_EQ(5u, after.size());
  EXPECT_EQ("p1", after[0].lineage);
  const std::map<std::string, std::string> pairs =
      PairAcrossScopeChange(before, after);
  EXPECT_EQ(CopyOf(h, before[0].guid, ProfileOwner("Default")),
            pairs.at(before[0].guid));
}

// A conversion the core applied by itself (after a kill
// between the steps, at the next mount) is announced with PinScopeApplied:
// one ReadPinIdChanges with its operation, the map kept, and the PINS
// notice only after the map is there (so that the controller's view,
// which resolves the marks it does not know, finds the copies).
TEST_F(DataCoreWriteTest, APinScopeAppliedKeepsItsMapBeforeTheNotice) {
  WriteHarness h(Dir(), SeedPins);
  host_v1::PendingPinScope& pending = h.core.pin_pending.emplace();
  pending.transition = std::string(16, 't');
  pending.target = host_v1::PinScope::kApp;
  pending.desired_revision = h.core.revision;
  h.core.Convert(h.core.follower_operation);
  const std::string copy = CopyOf(h, "p1", AppOwner());
  std::string resolved_at_notice = "?";
  h.observer.on_change = [&] {
    resolved_at_notice = h.source->Pins()->ResolvePin("p1", "Default", "s2");
  };
  testing::internal::CaptureStderr();
  h.core.QueueChanged({host_v1::Family::kPins});
  host_v1::PinScopeApplied applied;
  applied.operation = h.core.follower_operation;
  applied.revision = h.core.revision;
  h.core.QueuePinScopeApplied(applied);
  for (int i = 0; i < 20 && h.observer.calls == 0; ++i) {
    h.RunTasks();
  }
  EXPECT_EQ("", testing::internal::GetCapturedStderr());
  EXPECT_EQ((std::vector<std::string>{"R:" + h.core.follower_operation}),
            IdReads(h));
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
  EXPECT_EQ(copy, resolved_at_notice);
  EXPECT_EQ(PinnedTabScope::kApp, h.source->Pins()->Scope());
}

// The mount ends while the read of a PinScopeApplied's ids is out: no
// answer comes, and the PINS notice it held still goes out (the last views
// stay readable).
TEST_F(DataCoreWriteTest, AMountEndingDuringAnIdReadReleasesTheNotice) {
  WriteHarness h(Dir(), SeedPins);
  host_v1::PendingPinScope& pending = h.core.pin_pending.emplace();
  pending.transition = std::string(16, 't');
  pending.target = host_v1::PinScope::kApp;
  pending.desired_revision = h.core.revision;
  h.core.Convert(h.core.follower_operation);
  h.core.on_submission = [&](const host_v1::Submission&, uint64_t) {
    h.core.QueueClosed();  // The id read gets no answer.
  };
  testing::internal::CaptureStderr();
  h.core.QueueChanged({host_v1::Family::kPins});
  host_v1::PinScopeApplied applied;
  applied.operation = h.core.follower_operation;
  applied.revision = h.core.revision;
  h.core.QueuePinScopeApplied(applied);
  for (int i = 0; i < 20 && h.observer.calls == 0; ++i) {
    h.RunTasks();
  }
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
}

// The answer of a pin write while the view shows a pending choice is the
// core's (no client-side block): STALE_SCOPE, as recorded on the real
// core.
TEST_F(DataCoreWriteTest, APinWriteUnderAPendingChoiceIsTheCoresAnswer) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    SeedPins(core);
    host_v1::PendingPinScope& pending = core.pin_pending.emplace();
    pending.transition = std::string(16, 't');
    pending.target = host_v1::PinScope::kApp;
    pending.desired_revision = 1;
  });
  std::string id = "?";
  const std::string log = h.Call([&] {
    id = h.source->Pins()->CreatePin("Default", "default-space",
                                     "http://127.0.0.1/n", "N");
  });
  EXPECT_EQ("", id);
  EXPECT_EQ(1u, h.core.commands.size());
  EXPECT_EQ(
      "[PhiClient] data core: CreatePin was not written (rejected "
      "14)\n",
      log);
}

// --- Favicon and SetFavicon through the core, pins and bookmarks. The
// contract: pin_store.h Favicon / SetFavicon (a bookmark's icon is read and
// written the same way), phi_host.proto SetRowImages, ReadRowImages. ---

FaviconBitmap Solid(int width, int height, uint8_t value) {
  FaviconBitmap bitmap;
  bitmap.width = width;
  bitmap.height = height;
  bitmap.bgra.assign(static_cast<size_t>(width) * height * 4, value);
  return bitmap;
}

host_v1::PaneImage BgraPane(const FaviconBitmap& bitmap) {
  host_v1::PaneImage pane;
  host_v1::BgraImage& image = pane.kind.emplace<host_v1::PaneImage::kImage>()
                                  .kind.emplace<host_v1::LocalAsset::kBgra>();
  image.pixels.assign(bitmap.bgra.begin(), bitmap.bgra.end());
  image.width = static_cast<uint32_t>(bitmap.width);
  image.height = static_cast<uint32_t>(bitmap.height);
  return pane;
}

// SeedPins, with "pc" holding an image (2x2 of 9) at row revision 3.
void SeedPinsWithAnImage(OneThreadMount& core) {
  SeedPins(core);
  core.pins[3].image_primary = true;
  core.pins[3].revision = 3;
  core.images["pc"] = BgraPane(Solid(2, 2, 9));
}

// A written favicon is one write of pane 0 as BGRA, on the mount's store,
// with no expected URL and not only-if-missing (the old store
// writes over); PINS is read again, the notice comes after the call, and a
// read right after needs no ReadRowImages (the written bitmap is the
// cache's).
TEST_F(DataCoreWriteTest, APinsFaviconIsOneWriteAndReadBackWithoutARead) {
  WriteHarness h(Dir(), SeedPins);
  const FaviconBitmap bitmap = Solid(2, 2, 7);
  bool set = false;
  const std::string log =
      h.Call([&] { set = h.source->Pins()->SetFavicon("pc", bitmap); });
  EXPECT_TRUE(set);
  EXPECT_EQ("", log);
  EXPECT_TRUE(h.core.commands.empty());
  ASSERT_EQ(1u, h.core.image_writes.size());
  const host_v1::SetRowImages& write = h.core.image_writes[0];
  EXPECT_EQ(kStore, write.store);
  ASSERT_EQ(1u, write.writes.size());
  EXPECT_EQ("pc", write.writes[0].row);
  EXPECT_EQ(0u, write.writes[0].pane);
  EXPECT_FALSE(write.writes[0].only_if_missing);
  EXPECT_FALSE(write.writes[0].expected_url.has_value());
  const auto* asset =
      std::get_if<host_v1::RowImageWrite::kImage>(&write.writes[0].change);
  ASSERT_NE(nullptr, asset);
  EXPECT_EQ(std::get<host_v1::PaneImage::kImage>(BgraPane(bitmap).kind),
            *asset);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.pins);
  FaviconBitmap read;
  ASSERT_TRUE(h.source->Pins()->Favicon("pc", &read));
  EXPECT_EQ(2, read.width);
  EXPECT_EQ(2, read.height);
  EXPECT_EQ(bitmap.bgra, read.bgra);
  EXPECT_TRUE(h.core.image_reads.empty());
}

// A bookmark's favicon goes through PinStore too; BOOKMARKS is read
// again and told.
TEST_F(DataCoreWriteTest, ABookmarksFaviconIsWrittenThroughThePinStore) {
  WriteHarness h(Dir(), SeedPins);
  const FaviconBitmap bitmap = Solid(16, 16, 5);
  bool set = false;
  const std::string log =
      h.Call([&] { set = h.source->Pins()->SetFavicon("a", bitmap); });
  EXPECT_TRUE(set);
  EXPECT_EQ("", log);
  ASSERT_EQ(1u, h.core.image_writes.size());
  EXPECT_EQ("a", h.core.image_writes[0].writes[0].row);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.bookmarks);
  FaviconBitmap read;
  ASSERT_TRUE(h.source->Pins()->Favicon("a", &read));
  EXPECT_EQ(bitmap.bgra, read.bgra);
  EXPECT_TRUE(h.core.image_reads.empty());
}

// The same image again: the core's UNCHANGED is true (the old store
// answers true without a write), nothing told.
TEST_F(DataCoreWriteTest, TheSameFaviconAgainIsTrue) {
  WriteHarness h(Dir(), SeedPins);
  ASSERT_TRUE(h.source->Pins()->SetFavicon("pc", Solid(2, 2, 7)));
  h.RunTasks();
  const int calls = h.observer.calls;
  bool set = false;
  const std::string log =
      h.Call([&] { set = h.source->Pins()->SetFavicon("pc", Solid(2, 2, 7)); });
  EXPECT_TRUE(set);
  EXPECT_EQ("", log);
  EXPECT_EQ(2u, h.core.image_writes.size());
  h.RunTasks();
  EXPECT_EQ(calls, h.observer.calls);
}

// Before the core: a bitmap that is not Valid (the old source's rule), no
// Pin or bookmark of that id, a folder, and an image over 256x256 BGRA
// (262144 bytes, phi_host.proto RowImageWrite; not stored, silent, since
// SaveFavicons tries again at every send) submit nothing and write no line.
// 256x256 is sent.
TEST_F(DataCoreWriteTest, AFaviconTheCoreWouldRefuseSubmitsNothing) {
  WriteHarness h(Dir(), SeedPins);
  FaviconBitmap bad = Solid(2, 2, 7);
  bad.bgra.resize(15);
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Pins()->SetFavicon("pc", bad));
    EXPECT_FALSE(h.source->Pins()->SetFavicon("nope", Solid(2, 2, 7)));
    EXPECT_FALSE(h.source->Pins()->SetFavicon("f", Solid(2, 2, 7)));
    EXPECT_FALSE(h.source->Pins()->SetFavicon("pc", Solid(257, 256, 7)));
  });
  ExpectNoPinSubmission(h, log);
  EXPECT_TRUE(h.source->Pins()->SetFavicon("pc", Solid(256, 256, 7)));
  EXPECT_EQ(1u, h.core.image_writes.size());
}

// RowImagesWritten with REFUSED (its rejection's code), URL_MISMATCH, or
// not one result: false with one line, the cache not filled.
TEST_F(DataCoreWriteTest, ARefusedFaviconWriteIsFalseWithItsLine) {
  struct Answer {
    const char* name;
    std::vector<host_v1::RowImageResult> results;
    const char* what;
  };
  host_v1::RowImageResult refused;
  refused.outcome = host_v1::RowImageOutcome::kRefused;
  refused.rejection.emplace().code = host_v1::RejectionCode::kStaleScope;
  host_v1::RowImageResult mismatch;
  mismatch.outcome = host_v1::RowImageOutcome::kUrlMismatch;
  host_v1::RowImageResult changed;
  changed.outcome = host_v1::RowImageOutcome::kChanged;
  for (const Answer& answer :
       std::vector<Answer>{{"refused", {refused}, "rejected 14"},
                           {"url mismatch", {mismatch}, "url mismatch"},
                           {"none", {}, "unexpected answer"},
                           {"two", {changed, changed}, "unexpected answer"}}) {
    SCOPED_TRACE(answer.name);
    WriteHarness h(Dir(), SeedPins);
    h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
      host_v1::RowImagesWritten written;
      written.results = answer.results;
      h.core.QueueCompleted<host_v1::Completed::kRowImagesWritten>(ticket,
                                                                   written);
    };
    bool set = true;
    const std::string log = h.Call(
        [&] { set = h.source->Pins()->SetFavicon("pc", Solid(2, 2, 7)); });
    EXPECT_FALSE(set);
    EXPECT_EQ(1u, Count(log, " was not written ")) << log;
    EXPECT_NE(std::string::npos,
              log.find(std::string("[PhiClient] data core: SetFavicon was not "
                                   "written (") +
                       answer.what + ")\n"))
        << log;
    FaviconBitmap read;
    EXPECT_FALSE(h.source->Pins()->Favicon("pc", &read));
  }
}

TEST_F(DataCoreWriteTest, AFaviconWriteThatIsNotWrittenIsRefused) {
  ExpectEachPinRefusal(Dir(), "SetFavicon", [](PinStore& pins) {
    return !pins.SetFavicon("pc", Solid(2, 2, 7));
  });
}

// A row with an image is read once on a miss (ReadRowImages of
// that row, the mount's store) and kept by its revision: a second read
// needs none, a row whose revision moved is read again. Nothing is told
// and no line written.
TEST_F(DataCoreWriteTest, AFaviconIsReadOncePerRowRevision) {
  WriteHarness h(Dir(), SeedPinsWithAnImage);
  FaviconBitmap read;
  const std::string log = h.Call([&] {
    ASSERT_TRUE(h.source->Pins()->Favicon("pc", &read));
    EXPECT_EQ(Solid(2, 2, 9).bgra, read.bgra);
    EXPECT_EQ(2, read.width);
    FaviconBitmap again;
    ASSERT_TRUE(h.source->Pins()->Favicon("pc", &again));
    EXPECT_EQ(read.bgra, again.bgra);
  });
  EXPECT_EQ("", log);
  ASSERT_EQ(1u, h.core.image_reads.size());
  EXPECT_EQ(kStore, h.core.image_reads[0].store);
  EXPECT_EQ((std::vector<std::string>{"pc"}), h.core.image_reads[0].rows);
  h.RunTasks();
  EXPECT_EQ(0, h.observer.calls);
  // Any edit of the row moves its revision (phi_host.proto RowImagesRow).
  ASSERT_TRUE(h.source->Pins()->UpdatePinIcon("pc", "phi:star"));
  ASSERT_TRUE(h.source->Pins()->Favicon("pc", &read));
  EXPECT_EQ(2u, h.core.image_reads.size());
}

// A bookmark's image is read the same way.
TEST_F(DataCoreWriteTest, ABookmarksFaviconIsReadThroughThePinStore) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    SeedPins(core);
    core.images["a"] = BgraPane(Solid(2, 2, 4));
  });
  // The rows of WriteHarness come after |before_load|: flag "a" now and
  // let the core tell BOOKMARKS changed.
  h.core.FindBookmark("a")->image_primary = true;
  ++h.core.revision;
  h.core.QueueChanged({host_v1::Family::kBookmarks});
  for (int i = 0; i < 20 && h.observer.calls == 0; ++i) {
    h.RunTasks();
  }
  ASSERT_EQ(1, h.observer.calls);
  FaviconBitmap read;
  ASSERT_TRUE(h.source->Pins()->Favicon("a", &read));
  EXPECT_EQ(Solid(2, 2, 4).bgra, read.bgra);
  EXPECT_EQ(1u, h.core.image_reads.size());
}

// A row whose image flag is not set, no row and a folder are
// false without a read.
TEST_F(DataCoreWriteTest, ARowWithoutAnImageIsNotRead) {
  WriteHarness h(Dir(), SeedPinsWithAnImage);
  FaviconBitmap read;
  const std::string log = h.Call([&] {
    EXPECT_FALSE(h.source->Pins()->Favicon("p1", &read));
    EXPECT_FALSE(h.source->Pins()->Favicon("a", &read));
    EXPECT_FALSE(h.source->Pins()->Favicon("f", &read));
    EXPECT_FALSE(h.source->Pins()->Favicon("nope", &read));
  });
  ExpectNoPinSubmission(h, log);
}

// An encoded image counts as none (this client writes BGRA
// only and decodes nothing), as do one too large to send, a BGRA image
// whose size does not match (the old source's Valid rule), an empty pane
// and a row the core does not find; silent, and kept by the row's
// revision (no second read).
TEST_F(DataCoreWriteTest, AnImageThatIsNotAValidBgraOneIsNone) {
  host_v1::PaneImage encoded;
  encoded.kind.emplace<host_v1::PaneImage::kImage>()
      .kind.emplace<host_v1::LocalAsset::kEncoded>("\x89PNG");
  host_v1::PaneImage too_large;
  too_large.kind.emplace<host_v1::PaneImage::kTooLarge>();
  host_v1::PaneImage short_bgra = BgraPane(Solid(2, 2, 9));
  std::get<host_v1::LocalAsset::kBgra>(
      std::get<host_v1::PaneImage::kImage>(short_bgra.kind).kind)
      .pixels.resize(15);
  struct Case {
    const char* name;
    std::optional<host_v1::PaneImage> image;
  };
  for (const Case& c : std::vector<Case>{{"encoded", encoded},
                                         {"too large", too_large},
                                         {"short", short_bgra},
                                         {"empty", std::nullopt}}) {
    SCOPED_TRACE(c.name);
    WriteHarness h(Dir(), [&c](OneThreadMount& core) {
      SeedPinsWithAnImage(core);
      core.images.erase("pc");
      if (c.image) {
        core.images["pc"] = *c.image;
      }
    });
    FaviconBitmap read;
    const std::string log = h.Call([&] {
      EXPECT_FALSE(h.source->Pins()->Favicon("pc", &read));
      EXPECT_FALSE(h.source->Pins()->Favicon("pc", &read));
    });
    EXPECT_EQ("", log);
    EXPECT_EQ(1u, h.core.image_reads.size());
  }
  // Not found: the row went between the view and the read.
  WriteHarness h(Dir(), SeedPinsWithAnImage);
  h.core.on_execute = [&](const host_v1::ExecuteCommand&, uint64_t ticket) {
    host_v1::RowImages answer;
    answer.complete = true;
    answer.rows.emplace_back();  // found false.
    h.core.QueueCompleted<host_v1::Completed::kRowImages>(ticket, answer);
  };
  FaviconBitmap read;
  const std::string log =
      h.Call([&] { EXPECT_FALSE(h.source->Pins()->Favicon("pc", &read)); });
  EXPECT_EQ("", log);
}

// 3.5: an answer that is not complete, or names no row, is none with a
// line ("was not read").
TEST_F(DataCoreWriteTest, AnIncompleteImageReadIsNoneWithALine) {
  WriteHarness h(Dir(), SeedPinsWithAnImage);
  h.core.images_complete = false;
  FaviconBitmap read;
  const std::string log =
      h.Call([&] { EXPECT_FALSE(h.source->Pins()->Favicon("pc", &read)); });
  EXPECT_EQ("[PhiClient] data core: Favicon was not read (unexpected answer)\n",
            log);
}

// Each way the read is not answered (Refusals, 3.2): false, one line, not
// kept (the next call reads again), nothing told.
TEST_F(DataCoreWriteTest, AFaviconReadThatIsNotAnsweredIsFalseWithItsLine) {
  for (const Refusal& refusal : Refusals()) {
    SCOPED_TRACE(refusal.name);
    WriteHarness h(Dir(), SeedPinsWithAnImage);
    refusal.script(h.core);
    FaviconBitmap read;
    bool got = true;
    const std::string log =
        h.Call([&] { got = h.source->Pins()->Favicon("pc", &read); });
    EXPECT_FALSE(got);
    EXPECT_EQ(1u, Count(log, " was not read ")) << log;
    EXPECT_NE(std::string::npos,
              log.find(std::string("[PhiClient] data core: Favicon was not "
                                   "read (") +
                       refusal.what + ")\n"))
        << log;
    h.RunTasks();
    EXPECT_EQ(0, h.observer.calls);
  }
  WriteHarness h(Dir(), SeedPinsWithAnImage);
  Refusals()[2].script(h.core);  // cancelled
  FaviconBitmap read;
  EXPECT_FALSE(h.source->Pins()->Favicon("pc", &read));
  h.core.on_execute = nullptr;
  EXPECT_TRUE(h.source->Pins()->Favicon("pc", &read));
  EXPECT_EQ(2u, h.core.image_reads.size());
}

// --- DeleteSpace through the core ---
//
// The contract: phi_host.proto DeleteSpace (observe, a durable record, then
// HideSpace; "the same operation sent again answers from its record"),
// SpaceObserved, SpaceHidden, SpaceDeletion's states; the operation of a
// deletion is kept in the account defaults file before the submit, sent again
// for the same Space, and dropped when the core would need a new operation or
// none.

// The defaults file's map of open deletions (the key is Linux's own:
// account_defaults.cc kSpaceDeletionsKey).
constexpr char kDeletionsKey[] = "linuxSpaceDeletionOperations";

std::string DefaultsText(const std::string& dir) {
  return ReadFileText(fs::path(dir) / "defaults" / "account_defaults.json");
}

// Whether the defaults file keeps an open deletion of |space|.
bool KeepsOperation(const std::string& dir, const std::string& space) {
  const std::string text = DefaultsText(dir);
  const size_t key = text.find(kDeletionsKey);
  if (key == std::string::npos) {
    return false;
  }
  const size_t end = text.find('}', key);
  return text.substr(key, end - key).find("\"" + space + "\"") !=
         std::string::npos;
}

TEST_F(DataCoreWriteTest, ASpaceNoWindowHoldsIsDeleted) {
  WriteHarness h(Dir());
  bool kept_before_hide = false;
  h.observer.on_holds = [&](const std::string&) {
    kept_before_hide = KeepsOperation(Dir(), "s2");
  };
  bool deleted = false;
  const std::string log =
      h.Call([&] { deleted = h.source->DeleteSpace("s2", ""); });
  EXPECT_TRUE(deleted);
  EXPECT_EQ("", log);
  EXPECT_EQ((std::vector<std::string>{"default-space"}), h.Ids());
  ASSERT_EQ(1u, h.core.deletes.size());
  EXPECT_EQ("s2", h.core.deletes[0].space);
  EXPECT_EQ(kStore, h.core.deletes[0].store);
  EXPECT_EQ(16u, h.core.deletes[0].operation.size());
  ASSERT_EQ(2u, h.core.effect_answers.size());
  const auto* observed = std::get_if<host_v1::EffectCompletion::kSpaceObserved>(
      &h.core.effect_answers[0].result);
  ASSERT_NE(nullptr, observed);
  const auto* present =
      std::get_if<host_v1::SpaceObserved::kPresent>(&observed->kind);
  ASSERT_NE(nullptr, present);
  EXPECT_EQ("s2", present->space);
  EXPECT_FALSE(present->importing);  // No import into an account.
  const auto* hidden = std::get_if<host_v1::EffectCompletion::kSpaceHidden>(
      &h.core.effect_answers[1].result);
  ASSERT_NE(nullptr, hidden);
  EXPECT_EQ(host_v1::SpaceHideOutcome::kHidden, hidden->outcome);
  // Kept before the submit, gone once DELETED.
  EXPECT_TRUE(kept_before_hide);
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.spaces);
}

// The core hands the default role on itself (DC data_default_space.rs
// deletion_handoff; the controller's and Mac's rule, SpaceManager.swift:
// 6827-6846): DefaultSpace() reads the new holder; new_default_space is
// not sent.
TEST_F(DataCoreWriteTest, DeletingTheDefaultSpaceMovesTheRole) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->DeleteSpace("default-space", "s2"));
  EXPECT_EQ("s2", h.source->DefaultSpace());
  EXPECT_EQ((std::vector<std::string>{"s2"}), h.Ids());
}

// A deletion ends the Space's records in the defaults file only when it
// was DELETED (the old store's ForgetSpace): theme and active Space.
TEST_F(DataCoreWriteTest, OnlyADeletionForgetsTheSpacesDefaults) {
  WriteHarness h(Dir());
  ASSERT_TRUE(h.source->SetSpaceTheme("s2", "coral"));
  h.source->SaveLastActiveSpace("s2");
  h.observer.hold = SpaceHold::kHeld;
  EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
  EXPECT_EQ("coral", h.source->LoadSpaces()[1].theme);
  EXPECT_EQ("s2", h.source->LastActiveSpace());
  h.observer.hold = SpaceHold::kNone;
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  EXPECT_EQ(std::string::npos, DefaultsText(Dir()).find("coral"));
  EXPECT_EQ("", h.source->LastActiveSpace());
}

// A window still shows the Space (the controller could not move it):
// NOT_HIDDEN, nothing deleted, "a new deletion needs a new operation".
TEST_F(DataCoreWriteTest, ASpaceAWindowHoldsIsNotDeleted) {
  WriteHarness h(Dir());
  h.observer.hold = SpaceHold::kHeld;
  bool deleted = true;
  const std::string log =
      h.Call([&] { deleted = h.source->DeleteSpace("s2", ""); });
  EXPECT_FALSE(deleted);
  EXPECT_EQ(1u, Count(log, " was not written ")) << log;
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: DeleteSpace was not written "
                     "(NOT_DELETED)\n"))
      << log;
  EXPECT_EQ((std::vector<std::string>{"default-space", "s2"}), h.Ids());
  ASSERT_EQ(2u, h.core.effect_answers.size());
  const auto* hidden = std::get_if<host_v1::EffectCompletion::kSpaceHidden>(
      &h.core.effect_answers[1].result);
  ASSERT_NE(nullptr, hidden);
  EXPECT_EQ(host_v1::SpaceHideOutcome::kNotHidden, hidden->outcome);
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
  h.observer.hold = SpaceHold::kNone;
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  ASSERT_EQ(2u, h.core.deletes.size());
  EXPECT_NE(h.core.deletes[0].operation, h.core.deletes[1].operation);
}

// A shell that cannot tell (none bound): UNKNOWN, the deletion stays open
// and fences the Space; the same operation, sent again, is looked up and
// resolves it (phi_host.proto SpaceDeletion UNKNOWN).
TEST_F(DataCoreWriteTest, AnOpenDeletionIsResolvedByTheSameOperation) {
  WriteHarness h(Dir());
  h.observer.hold = SpaceHold::kUnknown;
  bool deleted = true;
  const std::string log =
      h.Call([&] { deleted = h.source->DeleteSpace("s2", ""); });
  EXPECT_FALSE(deleted);
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (UNKNOWN)\n"))
      << log;
  EXPECT_EQ((std::vector<std::string>{"default-space", "s2"}), h.Ids());
  EXPECT_TRUE(KeepsOperation(Dir(), "s2"));
  h.observer.hold = SpaceHold::kNone;
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  ASSERT_EQ(2u, h.core.deletes.size());
  EXPECT_EQ(h.core.deletes[0].operation, h.core.deletes[1].operation);
  ASSERT_EQ(3u, h.core.effect_answers.size());  // No second observation.
  EXPECT_EQ((std::vector<std::string>{"default-space"}), h.Ids());
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
}

// The open deletion's operation survives a restart of the
// source (a new object over the same defaults file; the core keeps its
// record on disk), and the next DeleteSpace sends it.
TEST_F(DataCoreWriteTest, AnOpenDeletionIsResolvedAfterARestart) {
  std::string operation;
  std::map<std::string, OneThreadMount::Record> records;
  {
    WriteHarness h(Dir());
    h.observer.hold = SpaceHold::kUnknown;
    EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
    ASSERT_EQ(1u, h.core.deletes.size());
    operation = h.core.deletes[0].operation;
    records = h.core.records;
  }
  WriteHarness h(Dir());
  h.core.records = records;
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  ASSERT_EQ(1u, h.core.deletes.size());
  EXPECT_EQ(operation, h.core.deletes[0].operation);
  EXPECT_EQ((std::vector<std::string>{"default-space"}), h.Ids());
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
}

// The states the review answers before any record (DC
// data_local_space_deletion.rs finish_local_space_deletion_review):
// LAST_SPACE needs a new operation or none (dropped); IMPORTING "send the
// same operation again later" (kept; Linux never answers importing).
TEST_F(DataCoreWriteTest, LastSpaceDropsTheOperationAndImportingKeepsIt) {
  {
    WriteHarness h(Dir());
    h.core.review = host_v1::SpaceDeletionState::kLastSpace;
    const std::string log =
        h.Call([&] { EXPECT_FALSE(h.source->DeleteSpace("s2", "")); });
    EXPECT_NE(std::string::npos,
              log.find("DeleteSpace was not written (LAST_SPACE)\n"))
        << log;
    EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
    EXPECT_EQ(2u, h.Ids().size());
  }
  WriteHarness h(Dir());
  h.core.review = host_v1::SpaceDeletionState::kImporting;
  const std::string log =
      h.Call([&] { EXPECT_FALSE(h.source->DeleteSpace("s2", "")); });
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (IMPORTING)\n"))
      << log;
  EXPECT_TRUE(KeepsOperation(Dir(), "s2"));
}

// A Completed that is not a SpaceDeletion: the core has a record of the
// deletion only when it reached the dispatch (the host was asked to hide),
// and then the same operation must be sent again; before it, none is left
// and the operation is dropped (the core would answer it from nothing:
// data_local_space_deletion.rs request_local_space_deletion, `unused`).
TEST_F(DataCoreWriteTest, AnAnswerWithoutRecordDropsTheOperation) {
  host_v1::StoreError error;
  error.code = host_v1::StoreErrorCode::kStaleSession;
  std::vector<std::pair<const char*, host_v1::Completed>> answers;
  host_v1::Completed failed;
  failed.result.emplace<host_v1::Completed::kFailed>(error);
  answers.emplace_back("store error 10", failed);
  host_v1::Completed cancelled;
  cancelled.result.emplace<host_v1::Completed::kCancelled>();
  answers.emplace_back("cancelled", cancelled);
  host_v1::Completed retired;
  retired.result.emplace<host_v1::Completed::kRetired>();
  answers.emplace_back("retired", retired);
  host_v1::Completed interrupted;
  interrupted.result.emplace<host_v1::Completed::kInterrupted>();
  answers.emplace_back("interrupted", interrupted);
  for (const bool after_dispatch : {false, true}) {
    for (const auto& [what, answer] : answers) {
      SCOPED_TRACE(std::string(what) + (after_dispatch ? " after" : ""));
      fs::remove_all(fs::path(Dir()) / "defaults");
      WriteHarness h(Dir());
      h.core.deletion_answer = answer;
      h.core.deletion_answer_after_dispatch = after_dispatch;
      bool deleted = true;
      const std::string log =
          h.Call([&] { deleted = h.source->DeleteSpace("s2", ""); });
      EXPECT_FALSE(deleted);
      EXPECT_NE(
          std::string::npos,
          log.find(std::string("DeleteSpace was not written (") + what + ")\n"))
          << log;
      EXPECT_EQ(after_dispatch, KeepsOperation(Dir(), "s2"));
      EXPECT_EQ(2u, h.Ids().size());
    }
  }
}

// An observation answered "unavailable" (no shell bound: the source has no
// observer) fails the deletion before any record: nothing written, the
// operation dropped.
TEST_F(DataCoreWriteTest, WithoutAnObserverTheDeletionFailsAndWritesNothing) {
  WriteHarness h(Dir());
  h.source->SetObserver(nullptr);
  bool deleted = true;
  const std::string log =
      h.Call([&] { deleted = h.source->DeleteSpace("s2", ""); });
  EXPECT_FALSE(deleted);
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (store error 8)\n"))
      << log;
  ASSERT_EQ(1u, h.core.effect_answers.size());
  const auto* observed = std::get_if<host_v1::EffectCompletion::kSpaceObserved>(
      &h.core.effect_answers[0].result);
  ASSERT_NE(nullptr, observed);
  EXPECT_EQ(host_v1::SpaceObserved::kUnavailable, observed->kind.index());
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
  EXPECT_EQ(2u, h.Ids().size());
}

// The old store's "already gone" (false) needs no submission; a submission
// the core does not take is refused with its line, nothing kept.
TEST_F(DataCoreWriteTest, AnUnknownOrUntakenDeletionIsRefused) {
  WriteHarness h(Dir());
  const std::string quiet =
      h.Call([&] { EXPECT_FALSE(h.source->DeleteSpace("nope", "")); });
  EXPECT_EQ("", quiet);
  EXPECT_TRUE(h.core.deletes.empty());
  h.core.SetSubmitStatus(runtime::CoreStatus::kBusy);
  const std::string log =
      h.Call([&] { EXPECT_FALSE(h.source->DeleteSpace("s2", "")); });
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (not accepted (BUSY))\n"))
      << log;
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
  EXPECT_EQ(2u, h.Ids().size());
}

// The mount ends after the core recorded the deletion and before the hide
// reached the host: the outcome is unknown, the operation is kept (the next
// start's DeleteSpace sends it and the core looks it up).
TEST_F(DataCoreWriteTest, AMountThatEndsDuringTheDeletionKeepsTheOperation) {
  WriteHarness h(Dir());
  h.core.end_before_hide = true;
  bool deleted = true;
  const std::string log =
      h.Call([&] { deleted = h.source->DeleteSpace("s2", ""); });
  EXPECT_FALSE(deleted);
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (the mount ended)\n"))
      << log;
  EXPECT_TRUE(KeepsOperation(Dir(), "s2"));
}

host_v1::Completed StoreFailure(host_v1::StoreErrorCode code) {
  host_v1::StoreError error;
  error.code = code;
  host_v1::Completed failed;
  failed.result.emplace<host_v1::Completed::kFailed>(error);
  return failed;
}

constexpr char kKeptLine[] =
    "[PhiClient] data core: the deletion's operation is kept for a later "
    "deletion\n";

// An operation sent again: its open record is looked up with a hide, and
// a failure after it keeps the operation.
TEST_F(DataCoreWriteTest, AFailureAfterTheLookupsHideKeepsTheOperation) {
  WriteHarness h(Dir());
  h.observer.hold = SpaceHold::kUnknown;
  EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
  h.observer.hold = SpaceHold::kNone;
  h.core.deletion_answer = StoreFailure(host_v1::StoreErrorCode::kStaleSession);
  h.core.deletion_answer_after_dispatch = true;
  EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
  EXPECT_EQ(3u, h.core.effect_answers.size());  // The lookup's hide.
  EXPECT_TRUE(KeepsOperation(Dir(), "s2"));
}

// An operation sent again that fails before its lookup (worker.rs
// delete_space: a store not the session's, an Err of the lookup) leaves
// the core's record UNKNOWN; only that operation can resolve it
// (phi_host.proto SpaceDeletion UNKNOWN), so it is kept, and the next
// DeleteSpace of the Space sends it.
TEST_F(DataCoreWriteTest, AResentDeletionThatFailsBeforeItsLookupKeepsIt) {
  WriteHarness h(Dir());
  h.observer.hold = SpaceHold::kUnknown;
  EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
  h.observer.hold = SpaceHold::kNone;
  h.core.lookup_answer = StoreFailure(host_v1::StoreErrorCode::kStaleSession);
  bool deleted = true;
  const std::string log =
      h.Call([&] { deleted = h.source->DeleteSpace("s2", ""); });
  EXPECT_FALSE(deleted);
  EXPECT_EQ(2u, h.core.effect_answers.size());  // No hide this time.
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (store error 10)\n"))
      << log;
  EXPECT_NE(std::string::npos, log.find(kKeptLine)) << log;
  EXPECT_TRUE(KeepsOperation(Dir(), "s2"));
  h.core.lookup_answer.reset();
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  ASSERT_EQ(3u, h.core.deletes.size());
  EXPECT_EQ(h.core.deletes[0].operation, h.core.deletes[2].operation);
  EXPECT_EQ((std::vector<std::string>{"default-space"}), h.Ids());
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
}

// The same after a restart: a new source over the same defaults file sends
// the kept operation.
TEST_F(DataCoreWriteTest, AResentDeletionKeptAfterAFailureSurvivesARestart) {
  std::string operation;
  std::map<std::string, OneThreadMount::Record> records;
  {
    WriteHarness h(Dir());
    h.observer.hold = SpaceHold::kUnknown;
    EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
    h.core.lookup_answer = StoreFailure(host_v1::StoreErrorCode::kStaleSession);
    EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
    ASSERT_EQ(2u, h.core.deletes.size());
    operation = h.core.deletes[0].operation;
    records = h.core.records;
  }
  WriteHarness h(Dir());
  h.core.records = records;
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  ASSERT_EQ(1u, h.core.deletes.size());
  EXPECT_EQ(operation, h.core.deletes[0].operation);
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
}

// OperationIdConflict is final (data_local_space_deletion.rs `read`: the id
// belongs to another kind of effect; request_local_space_deletion: its
// record is of another Space; `unused`: the id is used elsewhere): the
// operation can never succeed, so it is dropped and the next deletion
// submits a new one.
TEST_F(DataCoreWriteTest, AResentDeletionThatConflictsDropsTheOperation) {
  WriteHarness h(Dir());
  h.observer.hold = SpaceHold::kUnknown;
  EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
  h.core.lookup_answer =
      StoreFailure(host_v1::StoreErrorCode::kOperationIdConflict);
  const std::string log =
      h.Call([&] { EXPECT_FALSE(h.source->DeleteSpace("s2", "")); });
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (store error 11)\n"))
      << log;
  EXPECT_EQ(std::string::npos, log.find(kKeptLine)) << log;
  EXPECT_FALSE(KeepsOperation(Dir(), "s2"));
  h.core.lookup_answer.reset();
  h.observer.hold = SpaceHold::kNone;
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  ASSERT_EQ(3u, h.core.deletes.size());
  EXPECT_NE(h.core.deletes[0].operation, h.core.deletes[2].operation);
}

// An operation sent again to a core that has no record of it (the first
// send never reached the dispatch: the mount ended) and refused before the
// review: kept too; sent again it is reviewed afresh.
TEST_F(DataCoreWriteTest, AResentDeletionRefusedBeforeItsReviewKeepsIt) {
  {
    WriteHarness h(Dir());
    h.core.end_before_hide = true;
    EXPECT_FALSE(h.source->DeleteSpace("s2", ""));
    ASSERT_TRUE(KeepsOperation(Dir(), "s2"));
  }
  WriteHarness h(Dir());  // A core without the record.
  h.core.deletion_answer = StoreFailure(host_v1::StoreErrorCode::kStaleSession);
  const std::string log =
      h.Call([&] { EXPECT_FALSE(h.source->DeleteSpace("s2", "")); });
  EXPECT_NE(std::string::npos,
            log.find("DeleteSpace was not written (store error 10)\n"))
      << log;
  EXPECT_TRUE(KeepsOperation(Dir(), "s2"));
  h.core.deletion_answer.reset();
  EXPECT_TRUE(h.source->DeleteSpace("s2", ""));
  ASSERT_EQ(2u, h.core.deletes.size());
  EXPECT_EQ(h.core.deletes[0].operation, h.core.deletes[1].operation);
}

// --- The core follows the framework's profiles
//
// The contract: phi_host.proto FollowNativeProfiles ("after a native change
// that the host knows of ... A change is announced with the Profiles and
// the Spaces before the answer") and NativeProfilesFollowed; space_host.h
// FollowNativeProfiles (submitted only when the native ids differ from the
// available rows, Mac's "the set of ids changed",
// ProfileManager.swift:165-169; HELD and UNAVAILABLE say one line; the
// write path's refusals say their usual line; no resubmit). ---

constexpr char kDefaultOnlyJson[] =
    R"([{"id":"Default","name":"Person 1","loaded":true}])";
constexpr char kDefaultAndWork[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Work","name":"Work","loaded":false}])";

size_t CountFollows(const OneThreadMount& core) {
  size_t count = 0;
  for (const host_v1::Submission& submission : core.others) {
    count +=
        submission.work.index() == host_v1::Submission::kFollowNativeProfiles;
  }
  return count;
}

TEST_F(DataCoreWriteTest, EqualProfileListsSubmitNothing) {
  WriteHarness h(Dir());
  const std::string log = h.Call([&] { h.source->FollowNativeProfiles(); });
  EXPECT_EQ(0u, CountFollows(h.core));
  EXPECT_EQ(std::string::npos, log.find("data core:")) << log;
}

// An unreadable list proves nothing (phi_host.proto NativeProfileList).
TEST_F(DataCoreWriteTest, AnUnreadableProfileListSubmitsNothing) {
  WriteHarness h(Dir());
  h.core.profiles_json = "";
  h.Call([&] { h.source->FollowNativeProfiles(); });
  EXPECT_EQ(0u, CountFollows(h.core));
}

TEST_F(DataCoreWriteTest, ANewNativeProfileIsTakenInBeforeTheCallReturns) {
  WriteHarness h(Dir());
  h.core.profiles_json = kDefaultAndWork;
  const std::string log = h.Call([&] { h.source->FollowNativeProfiles(); });
  ASSERT_EQ(1u, CountFollows(h.core));
  EXPECT_EQ(kStore, std::get<host_v1::Submission::kFollowNativeProfiles>(
                        h.core.others[0].work)
                        .store);
  EXPECT_EQ(std::string::npos, log.find("data core:")) << log;
  // The PROFILES view was installed before the call returned: the same
  // list again submits nothing.
  h.Call([&] { h.source->FollowNativeProfiles(); });
  EXPECT_EQ(1u, CountFollows(h.core));
  EXPECT_EQ(0, h.observer.during_call);
}

TEST_F(DataCoreWriteTest, ANativeProfileGoneIsFollowed) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    core.profiles_json = kDefaultAndWork;
    core.profile_rows.push_back(ProfileRowOf("Work"));
  });
  h.core.profiles_json = kDefaultOnlyJson;
  h.Call([&] { h.source->FollowNativeProfiles(); });
  ASSERT_EQ(1u, CountFollows(h.core));
  EXPECT_FALSE(h.core.profile_rows[1].available);
  h.Call([&] { h.source->FollowNativeProfiles(); });
  EXPECT_EQ(1u, CountFollows(h.core));
}

std::function<void(const host_v1::Submission&, uint64_t)> FollowedWith(
    OneThreadMount& core,
    host_v1::NativeProfilesOutcome outcome,
    host_v1::NativeProfilesHold hold) {
  return [&core, outcome, hold](const host_v1::Submission&, uint64_t ticket) {
    host_v1::NativeProfilesFollowed followed;
    followed.outcome = outcome;
    followed.hold = hold;
    core.QueueCompleted<host_v1::Completed::kNativeProfilesFollowed>(ticket,
                                                                     followed);
  };
}

TEST_F(DataCoreWriteTest, AFollowThatIsHeldOrUnavailableSaysSoOnce) {
  struct Case {
    host_v1::NativeProfilesOutcome outcome;
    host_v1::NativeProfilesHold hold;
    const char* line;  // "" for none.
  };
  for (const Case& c : std::vector<Case>{
           {host_v1::NativeProfilesOutcome::kChanged,
            host_v1::NativeProfilesHold::kUnspecified, ""},
           {host_v1::NativeProfilesOutcome::kUnchanged,
            host_v1::NativeProfilesHold::kUnspecified, ""},
           {host_v1::NativeProfilesOutcome::kHeld,
            host_v1::NativeProfilesHold::kSync,
            "[PhiClient] data core: the profile list was not followed "
            "(held 6)\n"},
           {host_v1::NativeProfilesOutcome::kUnavailable,
            host_v1::NativeProfilesHold::kUnspecified,
            "[PhiClient] data core: the profile list was not followed "
            "(the list was unavailable)\n"}}) {
    SCOPED_TRACE(static_cast<int>(c.outcome));
    WriteHarness h(Dir());
    h.core.profiles_json = kDefaultAndWork;
    h.core.on_submission = FollowedWith(h.core, c.outcome, c.hold);
    const std::string log = h.Call([&] { h.source->FollowNativeProfiles(); });
    EXPECT_EQ(1u, CountFollows(h.core));
    if (*c.line) {
      EXPECT_EQ(c.line, log);
    } else {
      EXPECT_EQ(std::string::npos, log.find("data core:")) << log;
    }
  }
}

TEST_F(DataCoreWriteTest, AFollowThatIsNotWrittenSaysTheWritePathsLine) {
  host_v1::StoreError error;
  error.code = host_v1::StoreErrorCode::kStorage;
  struct Case {
    const char* name;
    std::function<void(OneThreadMount&)> script;
    const char* what;
  };
  for (const Case& c : std::vector<Case>{
           {"failed",
            [error](OneThreadMount& core) {
              core.on_submission = [&core, error](const host_v1::Submission&,
                                                  uint64_t ticket) {
                core.QueueCompleted<host_v1::Completed::kFailed>(ticket, error);
              };
            },
            "store error 17"},
           {"interrupted",
            [](OneThreadMount& core) {
              core.on_submission = [&core](const host_v1::Submission&,
                                           uint64_t ticket) {
                core.QueueCompleted<host_v1::Completed::kInterrupted>(
                    ticket, host_v1::Empty());
              };
            },
            "interrupted"},
           {"busy",
            [](OneThreadMount& core) {
              core.SetSubmitStatus(runtime::CoreStatus::kBusy);
            },
            "not accepted (BUSY)"},
           {"not mounted",
            [](OneThreadMount& core) {
              core.SetSubmitStatus(runtime::CoreStatus::kNotMounted);
            },
            "not accepted (NOT_MOUNTED)"},
           {"ended while waiting",
            [](OneThreadMount& core) {
              core.on_submission = [&core](const host_v1::Submission&,
                                           uint64_t) { core.QueueClosed(); };
            },
            "the mount ended"}}) {
    SCOPED_TRACE(c.name);
    WriteHarness h(Dir());
    h.core.profiles_json = kDefaultAndWork;
    c.script(h.core);
    const size_t submits = h.core.core().CallsOf("Submit").size();
    const std::string log = h.Call([&] { h.source->FollowNativeProfiles(); });
    const std::string line =
        std::string(
            "[PhiClient] data core: FollowNativeProfiles was not "
            "written (") +
        c.what + ")\n";
    EXPECT_NE(std::string::npos, log.find(line)) << log;
    EXPECT_EQ(1u, Count(log, " was not written ")) << log;
    // No resubmit: one Submit call at most.
    EXPECT_LE(h.core.core().CallsOf("Submit").size(), submits + 1);
  }
}

// A store that did not open follows nothing and says nothing.
TEST_F(DataCoreWriteTest, AStoreThatDidNotOpenFollowsNothing) {
  SpaceInfo built_in;
  built_in.id = "built-in";
  std::unique_ptr<SpaceSource> source = UnopenedDataCoreSource(
      built_in, StoreOpenFailure::kAccountDataUnavailable);
  testing::internal::CaptureStderr();
  source->FollowNativeProfiles();
  EXPECT_EQ("", testing::internal::GetCapturedStderr());
}

// --- SaveProfileNames on the data core: its purpose is that every profile has
// its row (pin_store.h); the core keeps no name (FollowNativeProfiles writes
// none), so it follows the list and answers whether every named profile is an
// available row. ---

TEST_F(DataCoreWriteTest, SavingTheNamesFollowsAndIsTrueForEveryRow) {
  WriteHarness h(Dir());
  h.core.profiles_json = kDefaultAndWork;
  bool saved = false;
  const std::string log = h.Call([&] {
    saved = h.source->Pins()->SaveProfileNames(
        {{"Default", "Person 1"}, {"Work", "Work"}});
  });
  EXPECT_TRUE(saved);
  EXPECT_EQ(1u, CountFollows(h.core));
  EXPECT_EQ(std::string::npos, log.find("data core:")) << log;
}

TEST_F(DataCoreWriteTest, SavingTheNameOfAProfileWithoutARowIsFalse) {
  WriteHarness h(Dir());
  bool saved = true;
  h.Call([&] {
    saved = h.source->Pins()->SaveProfileNames(
        {{"Default", "Person 1"}, {"Lone", "Lone"}});
  });
  EXPECT_FALSE(saved);
  EXPECT_EQ(0u, CountFollows(h.core));
}

// The write's notices are held during it and told after (the Space writes'
// rule, for a call that does not pass through the source's own
// forwarders).
TEST_F(DataCoreWriteTest, SavingTheNamesTellsNothingFromInsideTheCall) {
  WriteHarness h(Dir());
  h.core.profiles_json = kDefaultAndWork;
  h.core.on_submission = [&](const host_v1::Submission& submission,
                             uint64_t ticket) {
    // Another writer renames a Space meanwhile.
    h.core.spaces[1].name = "Renamed elsewhere";
    ++h.core.revision;
    h.core.QueueChanged({host_v1::Family::kSpaces});
    h.core.Follow(submission, ticket);
  };
  h.Call([&] {
    h.source->Pins()->SaveProfileNames(
        {{"Default", "Person 1"}, {"Work", "Work"}});
  });
  EXPECT_EQ(0, h.observer.calls);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.spaces);
}

// --- The user's deletion of a profile through the core (a profile a Space
// uses is refused before the core is asked, so `spaces` is empty). The
// contract: phi_host.proto DeleteLocalProfile, LocalProfileDeletion,
// ListProfileDeletions; space_host.h DeleteProfile; an UNRESOLVED deletion
// is resumed with its operation, from memory or from ListProfileDeletions,
// and a profile the core does not list is the delegate's, kNotHandled. Mac
// deletes natively first and its rows after (ProfileManager.swift:393,
// 435-445); the core keeps that order itself (it asks delete_profile before it
// removes the rows). ---

void WithWork(OneThreadMount& core) {
  core.profiles_json = kDefaultAndWork;
  core.profile_rows.push_back(ProfileRowOf("Work"));
}

const host_v1::DeleteLocalProfile* DeletionOf(
    const host_v1::Submission& submission) {
  return std::get_if<host_v1::Submission::kDeleteLocalProfile>(
      &submission.work);
}

std::vector<host_v1::DeleteLocalProfile> Deletions(const OneThreadMount& core) {
  std::vector<host_v1::DeleteLocalProfile> deletions;
  for (const host_v1::Submission& submission : core.others) {
    if (const host_v1::DeleteLocalProfile* deletion = DeletionOf(submission)) {
      deletions.push_back(*deletion);
    }
  }
  return deletions;
}

// Answers a DeleteLocalProfile with |outcome| (and |refusal|); the follow
// as the core does.
void AnswerDeletion(OneThreadMount& core,
                    host_v1::LocalProfileDeletionOutcome outcome,
                    host_v1::ProfileDeletionRefusal refusal =
                        host_v1::ProfileDeletionRefusal::kUnspecified) {
  core.on_submission = [&core, outcome, refusal](
                           const host_v1::Submission& submission,
                           uint64_t ticket) {
    if (!DeletionOf(submission)) {
      core.Follow(submission, ticket);
      return;
    }
    host_v1::LocalProfileDeletion answer;
    answer.outcome = outcome;
    answer.refusal = refusal;
    core.QueueCompleted<host_v1::Completed::kLocalProfileDeletion>(ticket,
                                                                   answer);
  };
}

TEST_F(DataCoreWriteTest, AProfileIsDeletedThroughTheCoresEffects) {
  WriteHarness h(Dir(), WithWork);
  h.core.after_native_delete = kDefaultOnlyJson;
  // The record's value, as the core got it from observe_profile (was
  // ProfileIncarnation, the basename hash).
  const std::string incarnation = h.core.RecordedIncarnation("Work");
  // The core observes the profile, asks for its deletion, then removes
  // its row and its Profile-scope pins and announces it before the answer.
  h.core.on_submission = [&](const host_v1::Submission& submission,
                             uint64_t ticket) {
    if (!DeletionOf(submission)) {
      h.core.Follow(submission, ticket);
      return;
    }
    host_v1::ObserveProfile observe;
    observe.profile = "Work";
    h.core.QueueEffect<host_v1::Effect::kObserveProfile>(1, observe);
    host_v1::DeleteProfile effect;
    effect.operation = DeletionOf(submission)->operation;
    effect.profile = "Work";
    effect.incarnation = incarnation;
    h.core.QueueEffect<host_v1::Effect::kDeleteProfile>(2, effect);
    h.core.profile_rows.pop_back();
    ++h.core.revision;
    h.core.QueueChanged({host_v1::Family::kProfiles, host_v1::Family::kPins});
    host_v1::LocalProfileDeletion answer;
    answer.outcome = host_v1::LocalProfileDeletionOutcome::kDeleted;
    h.core.QueueCompleted<host_v1::Completed::kLocalProfileDeletion>(ticket,
                                                                     answer);
  };
  ProfileDeletion result = ProfileDeletion::kNotHandled;
  const std::string log =
      h.Call([&] { result = h.source->DeleteProfile("Work"); });
  EXPECT_EQ(ProfileDeletion::kDeleted, result);
  EXPECT_EQ(std::string::npos, log.find("not written")) << log;
  const std::vector<host_v1::DeleteLocalProfile> deletions = Deletions(h.core);
  ASSERT_EQ(1u, deletions.size());
  EXPECT_EQ("Work", deletions[0].profile);
  EXPECT_EQ(kStore, deletions[0].store);
  EXPECT_EQ(16u, deletions[0].operation.size());
  EXPECT_TRUE(deletions[0].spaces.empty());
  // Both effects were answered inside the call, the native profile
  // deleted through the host.
  EXPECT_EQ(2u, h.core.core().CallsOf("CompleteEffect").size());
  EXPECT_EQ(std::vector<std::string>{"Work"}, h.core.native_deletions);
  // The row is gone when the call returns.
  EXPECT_FALSE(h.source->Pins()->SaveProfileNames({{"Work", "Work"}}));
  EXPECT_EQ(0, h.observer.during_call);
}

TEST_F(DataCoreWriteTest, EachAnswerOfTheDeletionIsItsResult) {
  using Outcome = host_v1::LocalProfileDeletionOutcome;
  using Refusal = host_v1::ProfileDeletionRefusal;
  struct Case {
    Outcome outcome;
    Refusal refusal;
    ProfileDeletion result;
    const char* what;  // "" for no line.
  };
  for (const Case& c : std::vector<Case>{
           {Outcome::kDeleted, Refusal::kUnspecified, ProfileDeletion::kDeleted,
            ""},
           // A live Space the shell did not count (a small choice).
           {Outcome::kRefused, Refusal::kSpacesChanged, ProfileDeletion::kInUse,
            ""},
           {Outcome::kRefused, Refusal::kDefaultProfile,
            ProfileDeletion::kFailed, "refused 4"},
           {Outcome::kRefused, Refusal::kLastProfile, ProfileDeletion::kFailed,
            "refused 5"},
           {Outcome::kNotDeleted, Refusal::kUnspecified,
            ProfileDeletion::kFailed, "outcome 3"},
           {Outcome::kUnresolved, Refusal::kUnspecified,
            ProfileDeletion::kFailed, "outcome 4"},
           {Outcome::kUnavailable, Refusal::kUnspecified,
            ProfileDeletion::kFailed, "outcome 5"},
           {Outcome::kOperationReused, Refusal::kUnspecified,
            ProfileDeletion::kFailed, "outcome 6"}}) {
    SCOPED_TRACE(static_cast<int>(c.outcome) * 100 +
                 static_cast<int>(c.refusal));
    WriteHarness h(Dir(), WithWork);
    AnswerDeletion(h.core, c.outcome, c.refusal);
    ProfileDeletion result = ProfileDeletion::kNotHandled;
    const std::string log =
        h.Call([&] { result = h.source->DeleteProfile("Work"); });
    EXPECT_EQ(c.result, result);
    if (*c.what) {
      EXPECT_EQ(std::string("[PhiClient] data core: DeleteProfile was not "
                            "written (") +
                    c.what + ")\n",
                log);
    } else {
      EXPECT_EQ(std::string::npos, log.find("data core:")) << log;
    }
  }
}

TEST_F(DataCoreWriteTest, ADeletionThatIsNotWrittenFails) {
  for (const Refusal& refusal : Refusals()) {
    if (std::string(refusal.name) == "rejected") {
      continue;  // A command's outcome; the deletion has its own.
    }
    SCOPED_TRACE(refusal.name);
    WriteHarness h(Dir(), WithWork);
    refusal.script(h.core);
    // The Refusals script commands; the deletion is answered the same way.
    if (h.core.on_execute) {
      auto on_execute = h.core.on_execute;
      h.core.on_submission = [on_execute](const host_v1::Submission& submission,
                                          uint64_t ticket) {
        on_execute(host_v1::ExecuteCommand(), ticket);
      };
    }
    ProfileDeletion result = ProfileDeletion::kNotHandled;
    const std::string log =
        h.Call([&] { result = h.source->DeleteProfile("Work"); });
    EXPECT_EQ(ProfileDeletion::kFailed, result);
    EXPECT_NE(std::string::npos,
              log.find(std::string("[PhiClient] data core: DeleteProfile was "
                                   "not written (") +
                       refusal.what + ")\n"))
        << log;
    EXPECT_EQ(1u, Count(log, " was not written ")) << log;
  }
}

// The core holds nothing of a profile it does not list;
// the delegate deletes it natively as today.
TEST_F(DataCoreWriteTest, AProfileTheCoreDoesNotListIsNotHandled) {
  WriteHarness h(Dir());
  ProfileDeletion result = ProfileDeletion::kDeleted;
  h.Call([&] { result = h.source->DeleteProfile("Ghost"); });
  EXPECT_EQ(ProfileDeletion::kNotHandled, result);
  EXPECT_TRUE(Deletions(h.core).empty());
}

// A data-core account whose store did not open does not delete the native
// profile behind a store it could not read (a small choice).
TEST_F(DataCoreWriteTest, AStoreThatDidNotOpenRefusesTheDeletion) {
  SpaceInfo built_in;
  built_in.id = "built-in";
  std::unique_ptr<SpaceSource> source = UnopenedDataCoreSource(
      built_in, StoreOpenFailure::kAccountDataUnavailable);
  EXPECT_EQ(ProfileDeletion::kFailed, source->DeleteProfile("Work"));
}

// "An effect has no answer, or the mount closed: the deletion is open.
// Send the same operation again" (LocalProfileDeletionOutcome UNRESOLVED).
TEST_F(DataCoreWriteTest, AnUnresolvedDeletionGoesOnWithItsOperation) {
  WriteHarness h(Dir(), WithWork);
  AnswerDeletion(h.core, host_v1::LocalProfileDeletionOutcome::kUnresolved);
  h.Call([&] { h.source->DeleteProfile("Work"); });
  AnswerDeletion(h.core, host_v1::LocalProfileDeletionOutcome::kDeleted);
  ProfileDeletion result = ProfileDeletion::kNotHandled;
  h.Call([&] { result = h.source->DeleteProfile("Work"); });
  EXPECT_EQ(ProfileDeletion::kDeleted, result);
  const std::vector<host_v1::DeleteLocalProfile> deletions = Deletions(h.core);
  ASSERT_EQ(2u, deletions.size());
  EXPECT_EQ(deletions[0].operation, deletions[1].operation);
}

// A deletion left open by an earlier run (its row is
// unavailable) is found with ListProfileDeletions at the user's next
// deletion, and its operation is sent again.
TEST_F(DataCoreWriteTest, AnOpenDeletionOfAnEarlierRunGoesOnWithItsOperation) {
  WriteHarness h(Dir(), [](OneThreadMount& core) {
    core.profiles_json = kDefaultAndWork;
    core.profile_rows.push_back(ProfileRowOf("Work", /*available=*/false));
  });
  const std::string open(16, '\x0c');
  h.core.on_submission = [&](const host_v1::Submission& submission,
                             uint64_t ticket) {
    if (submission.work.index() == host_v1::Submission::kFollowNativeProfiles) {
      // The core keeps a row being deleted unavailable.
      host_v1::NativeProfilesFollowed followed;
      followed.outcome = host_v1::NativeProfilesOutcome::kUnchanged;
      h.core.QueueCompleted<host_v1::Completed::kNativeProfilesFollowed>(
          ticket, followed);
    } else if (submission.work.index() ==
               host_v1::Submission::kListProfileDeletions) {
      host_v1::ProfileDeletions listed;
      host_v1::OpenProfileDeletion deletion;
      deletion.profile = "Work";
      deletion.operation = open;
      deletion.stage = host_v1::OpenProfileDeletionStage::kPrepared;
      listed.deletions.push_back(deletion);
      h.core.QueueCompleted<host_v1::Completed::kProfileDeletions>(ticket,
                                                                   listed);
    } else {
      host_v1::LocalProfileDeletion answer;
      answer.outcome = host_v1::LocalProfileDeletionOutcome::kDeleted;
      h.core.QueueCompleted<host_v1::Completed::kLocalProfileDeletion>(ticket,
                                                                       answer);
    }
  };
  ProfileDeletion result = ProfileDeletion::kNotHandled;
  h.Call([&] { result = h.source->DeleteProfile("Work"); });
  EXPECT_EQ(ProfileDeletion::kDeleted, result);
  const std::vector<host_v1::DeleteLocalProfile> deletions = Deletions(h.core);
  ASSERT_EQ(1u, deletions.size());
  EXPECT_EQ(open, deletions[0].operation);
}

// --- Rule writes through the core ---
//
// The contract: url_rule_store.h (ApplyEdits: one all-or-nothing write,
// false when refused and nothing changed), space_host.h (no observer call
// from inside a call into the source), phi_host.proto (EditRules,
// RuleEdit, RuleCreate, RuleTarget, Outcome.rules_created). Mac does not
// write through the data core: the old store's answers are the
// expectation.

std::vector<std::string> RuleIdsOf(WriteHarness& h) {
  std::vector<std::string> ids;
  for (const UrlRule& rule : h.source->UrlRules()->Rules()) {
    ids.push_back(rule.id);
  }
  return ids;
}

// The EditRules of the one command a rule write submitted; empty (and a
// failure) when it is not one.
host_v1::EditRules OnlyEditRules(WriteHarness& h) {
  const host_v1::Command command = OnlyCommand(h);
  const auto* batch = std::get_if<host_v1::Command::kEditRules>(&command.kind);
  if (!batch) {
    ADD_FAILURE() << "not an EditRules";
    return host_v1::EditRules();
  }
  return *batch;
}

UrlRuleEdit RuleEditOf(const std::string& id,
                       const std::string& space_id,
                       const std::string& host) {
  UrlRuleEdit edit;
  edit.id = id;
  edit.space_id = space_id;
  edit.host = host;
  return edit;
}

// Runs |call| against each way a write is not written (Refusals) on a
// fresh account: refused, the rules as they were, exactly one ApplyEdits
// line, no notice.
void ExpectEachRuleRefusal(const std::string& dir,
                           const std::function<bool(UrlRuleStore&)>& call) {
  for (const Refusal& refusal : Refusals()) {
    SCOPED_TRACE(refusal.name);
    WriteHarness h(dir);
    const std::vector<UrlRule> before = h.source->UrlRules()->Rules();
    refusal.script(h.core);
    bool refused = false;
    const std::string log =
        h.Call([&] { refused = call(*h.source->UrlRules()); });
    EXPECT_TRUE(refused);
    EXPECT_EQ(1u, Count(log, " was not written ")) << log;
    EXPECT_NE(std::string::npos,
              log.find(std::string("[PhiClient] data core: ApplyEdits was "
                                   "not written (") +
                       refusal.what + ")\n"))
        << log;
    EXPECT_EQ(before, h.source->UrlRules()->Rules());
    h.RunTasks();
    EXPECT_EQ(0, h.observer.calls);
  }
}

// A deleted rule is gone when the call returns; one EditRules, the notice
// after the call.
TEST_F(DataCoreWriteTest, ADeletedRuleIsGoneWhenTheCallReturns) {
  WriteHarness h(Dir());
  bool written = false;
  const std::string log =
      h.Call([&] { written = h.source->UrlRules()->ApplyEdits({}, {"r2"}); });
  EXPECT_TRUE(written);
  EXPECT_EQ("", log);
  EXPECT_EQ((std::vector<std::string>{"rd", "r3", "ri"}), RuleIdsOf(h));
  const host_v1::EditRules batch = OnlyEditRules(h);
  EXPECT_TRUE(batch.edits.empty());
  EXPECT_TRUE(batch.creates.empty());
  EXPECT_EQ((std::vector<std::string>{"r2"}), batch.deletes);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.rules);
}

// Deletes go as given: one the core has not got is ignored there, as the
// old store ignores it (phi_local_store.cc ApplyUrlRuleEdits step 7), so
// the answer is Unchanged, which is true.
TEST_F(DataCoreWriteTest, ADeleteOfNoRuleIsTrue) {
  WriteHarness h(Dir());
  bool written = false;
  const std::string log =
      h.Call([&] { written = h.source->UrlRules()->ApplyEdits({}, {"nope"}); });
  EXPECT_TRUE(written);
  EXPECT_EQ("", log);
  EXPECT_EQ((std::vector<std::string>{"nope"}), OnlyEditRules(h).deletes);
  EXPECT_EQ((std::vector<std::string>{"rd", "r2", "r3", "ri"}), RuleIdsOf(h));
}

// An empty batch is true with no
// line; an upsert without a target or a host is false with one line that
// names no rule; nothing is submitted.
TEST_F(DataCoreWriteTest, TheRulePreChecksSubmitNothing) {
  WriteHarness h(Dir());
  EXPECT_EQ("", h.Call([&] {
    EXPECT_TRUE(h.source->UrlRules()->ApplyEdits({}, {}));
  }));
  const std::string log = h.Call([&] {
    UrlRuleStore* rules = h.source->UrlRules();
    EXPECT_FALSE(rules->ApplyEdits({RuleEditOf("", "", "a.test")}, {"r2"}));
    EXPECT_FALSE(rules->ApplyEdits({RuleEditOf("r2", "s2", "")}, {}));
    EXPECT_FALSE(rules->ApplyEdits(
        {RuleEditOf("", "s2", "a.test"), RuleEditOf("", "s2", "")}, {}));
  });
  EXPECT_EQ(3u, Count(log,
                      "[PhiClient] data core: ApplyEdits was not written (a "
                      "rule without a target or a host)\n"))
      << log;
  EXPECT_EQ(std::string::npos, log.find("a.test")) << log;
  EXPECT_TRUE(h.core.commands.empty());
  EXPECT_EQ((std::vector<std::string>{"rd", "r2", "r3", "ri"}), RuleIdsOf(h));
}

TEST_F(DataCoreWriteTest, ARuleWriteThatIsNotWrittenIsRefused) {
  ExpectEachRuleRefusal(
      Dir(), [](UrlRuleStore& rules) { return !rules.ApplyEdits({}, {"r2"}); });
}

host_v1::RuleTarget RuleTargetOf(size_t kind, const std::string& space = "") {
  return Rule("x", kind, space).target.value_or(host_v1::RuleTarget());
}

host_v1::RuleContent RuleContentOf(const std::string& host,
                                   std::optional<std::string> path,
                                   bool ask) {
  host_v1::RuleContent content;
  content.host = host;
  content.path_prefix = std::move(path);
  content.ask = ask;
  return content;
}

// A new rule is a RuleCreate with its content and its
// target, no index (appended); it is listed under the core's id when the
// call returns, the notice after it.
TEST_F(DataCoreWriteTest, ACreatedRuleIsListedWhenTheCallReturns) {
  WriteHarness h(Dir());
  UrlRuleEdit edit = RuleEditOf("", "s2", "new.test");
  edit.path_prefix = "/p";
  edit.ask = true;
  bool written = false;
  const std::string log =
      h.Call([&] { written = h.source->UrlRules()->ApplyEdits({edit}, {}); });
  EXPECT_TRUE(written);
  EXPECT_EQ("", log);
  const host_v1::EditRules batch = OnlyEditRules(h);
  EXPECT_TRUE(batch.edits.empty());
  EXPECT_TRUE(batch.deletes.empty());
  ASSERT_EQ(1u, batch.creates.size());
  EXPECT_EQ(std::optional<host_v1::RuleContent>(
                RuleContentOf("new.test", "/p", true)),
            batch.creates[0].content);
  EXPECT_EQ(std::optional<host_v1::RuleTarget>(
                RuleTargetOf(host_v1::RuleTarget::kSpace, "s2")),
            batch.creates[0].target);
  EXPECT_EQ(std::nullopt, batch.creates[0].index);
  const std::vector<UrlRule> rules = h.source->UrlRules()->Rules();
  ASSERT_EQ(5u, rules.size());
  EXPECT_EQ((UrlRule{"r1", "", "s2", "new.test",
                     std::optional<std::string>("/p"), true, 2}),
            rules[3]);
  EXPECT_EQ(0, h.observer.during_call);
  h.RunTasks();
  EXPECT_EQ(1, h.observer.calls);
  EXPECT_TRUE(h.observer.last.rules);
}

// A rule the core has is a RuleEdit with its content and
// its target always set, and its place as the index.
TEST_F(DataCoreWriteTest, AnEditedRuleSendsItsContentTargetAndPlace) {
  WriteHarness h(Dir());
  UrlRuleEdit edit = RuleEditOf("r3", "default-space", "moved.test");
  edit.sort_order = 0;
  EXPECT_TRUE(h.source->UrlRules()->ApplyEdits({edit}, {}));
  const host_v1::EditRules batch = OnlyEditRules(h);
  EXPECT_TRUE(batch.creates.empty());
  ASSERT_EQ(1u, batch.edits.size());
  EXPECT_EQ("r3", batch.edits[0].id);
  EXPECT_EQ(std::optional<host_v1::RuleContent>(
                RuleContentOf("moved.test", std::nullopt, false)),
            batch.edits[0].content);
  EXPECT_EQ(std::optional<host_v1::RuleTarget>(
                RuleTargetOf(host_v1::RuleTarget::kDefaultSpace)),
            batch.edits[0].target);
  EXPECT_EQ(std::optional<int64_t>(0), batch.edits[0].index);
  const std::vector<UrlRule> rules = h.source->UrlRules()->Rules();
  ASSERT_EQ(4u, rules.size());
  EXPECT_EQ((UrlRule{"r3", "", "default-space", "moved.test", std::nullopt,
                     false, 0}),
            rules[0]);
  EXPECT_EQ("rd", rules[1].id);
  EXPECT_EQ(1, rules[1].sort_order);
}

// An edit without a place keeps the rule's: no index is sent.
TEST_F(DataCoreWriteTest, AnEditWithoutAPlaceSendsNoIndex) {
  WriteHarness h(Dir());
  EXPECT_TRUE(
      h.source->UrlRules()->ApplyEdits({RuleEditOf("r2", "s2", "b.test")}, {}));
  const host_v1::EditRules batch = OnlyEditRules(h);
  ASSERT_EQ(1u, batch.edits.size());
  EXPECT_EQ(std::nullopt, batch.edits[0].index);
}

// Mac SpaceURLRulesEditor.swift:424-439 writes a touched rule that is gone
// as a complete draft: an edit of an
// id the core has not got is sent as a create; the rule comes back under
// the core's id.
TEST_F(DataCoreWriteTest, AnEditOfARuleThatIsGoneIsACreate) {
  WriteHarness h(Dir());
  UrlRuleEdit edit = RuleEditOf("gone", "s2", "back.test");
  edit.sort_order = 1;
  EXPECT_TRUE(h.source->UrlRules()->ApplyEdits({edit}, {}));
  const host_v1::EditRules batch = OnlyEditRules(h);
  EXPECT_TRUE(batch.edits.empty());
  ASSERT_EQ(1u, batch.creates.size());
  EXPECT_EQ(std::optional<host_v1::RuleContent>(
                RuleContentOf("back.test", std::nullopt, false)),
            batch.creates[0].content);
  EXPECT_EQ(std::optional<int64_t>(1), batch.creates[0].index);
  EXPECT_EQ((std::vector<std::string>{"rd", "r2", "r1", "r3", "ri"}),
            RuleIdsOf(h));
}

// The client's four target names are the core's four kinds.
TEST_F(DataCoreWriteTest, TheFourTargetsAreTheCoresFourKinds) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->UrlRules()->ApplyEdits(
      {RuleEditOf("", "default-space", "a.test"),
       RuleEditOf("", "s2", "b.test"),
       RuleEditOf("", "space.incognito", "c.test"),
       RuleEditOf("", "__phi_kiosk__", "d.test")},
      {}));
  const host_v1::EditRules batch = OnlyEditRules(h);
  ASSERT_EQ(4u, batch.creates.size());
  EXPECT_EQ(std::optional<host_v1::RuleTarget>(
                RuleTargetOf(host_v1::RuleTarget::kDefaultSpace)),
            batch.creates[0].target);
  EXPECT_EQ(std::optional<host_v1::RuleTarget>(
                RuleTargetOf(host_v1::RuleTarget::kSpace, "s2")),
            batch.creates[1].target);
  EXPECT_EQ(std::optional<host_v1::RuleTarget>(
                RuleTargetOf(host_v1::RuleTarget::kIncognito)),
            batch.creates[2].target);
  EXPECT_EQ(std::optional<host_v1::RuleTarget>(
                RuleTargetOf(host_v1::RuleTarget::kKiosk)),
            batch.creates[3].target);
}

// url_rule_store.h ApplyEdits: one write for the whole call; a create, an
// edit and a delete go in one EditRules and land together.
TEST_F(DataCoreWriteTest, ACreateAnEditAndADeleteAreOneSubmission) {
  WriteHarness h(Dir());
  EXPECT_TRUE(h.source->UrlRules()->ApplyEdits(
      {RuleEditOf("", "s2", "new.test"), RuleEditOf("rd", "s2", "rd.test")},
      {"ri"}));
  const host_v1::EditRules batch = OnlyEditRules(h);
  EXPECT_EQ(1u, batch.creates.size());
  EXPECT_EQ(1u, batch.edits.size());
  EXPECT_EQ((std::vector<std::string>{"ri"}), batch.deletes);
  std::vector<std::string> ids;
  for (const UrlRule& rule : h.source->UrlRules()->Rules()) {
    EXPECT_EQ("s2", rule.space_id) << rule.id;
    ids.push_back(rule.id);
  }
  std::sort(ids.begin(), ids.end());
  EXPECT_EQ((std::vector<std::string>{"r1", "r2", "r3", "rd"}), ids);
}

TEST_F(DataCoreWriteTest, ARuleCreateThatIsNotWrittenIsRefused) {
  ExpectEachRuleRefusal(Dir(), [](UrlRuleStore& rules) {
    return !rules.ApplyEdits({RuleEditOf("", "s2", "new.test")}, {});
  });
}

}  // namespace
}  // namespace phi_client::data_core
