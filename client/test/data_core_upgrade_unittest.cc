// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A store an older data core wrote opens in place with the core linked now
// (a local store must upgrade in place in every later version, a release
// requirement). Each fixture under
// client/test/data/datacore-store-<revision>/ holds the dataCore/
// directory of a guest account that the core of <revision> wrote through
// the client's real path, and manifest.json, what the client and
// the core read from it right after it was written. The test copies a
// fixture into a temporary user data directory, opens it as the client
// opens an account on the data core, compares what it reads with
// the manifest, writes one bookmark, closes, opens again and compares once
// more. Every fixture that exists is opened: a later pin bump adds none by
// itself (client/test/data/datacore-store-580d488/README.md).
//
// DISABLED_WriteFixture writes a fixture; it is run by hand only, with the
// core of the revision the fixture is named after:
//
//   PHI_DATACORE_FIXTURE_OUT=<empty directory> out/x64/phi_client_tests \
//     --gtest_also_run_disabled_tests \
//     --gtest_filter='DataCoreUpgradeTest.DISABLED_WriteFixture'

#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/bookmark_store.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/write_channel.h"
#include "client/store/data_core_host.h"
#include "client/test/fake_shell_host.h"
#include "client/url_rule_store.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/phi_core_api.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;
namespace host_v1 = phi_datacore::host_v1;
namespace runtime = phi_datacore::runtime;

constexpr char kFixturePrefix[] = "datacore-store-";
constexpr char kManifest[] = "manifest.json";
constexpr char kStoreDir[] = "dataCore";

// The framework's profile list while the fixture is written, and from its
// profile deletion on (the list the test opens with).
constexpr char kProfilesBefore[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Work","name":"Work","loaded":true},)"
    R"({"id":"Profile 9","name":"Late","loaded":true}])";
constexpr char kProfilesAfter[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Work","name":"Work","loaded":true}])";

// The real core, tapped: the last snapshot of PROFILES and SPACES it
// delivered (what the client's views leave out: the profile rows, a Space's
// appearance), and the commands the fixture's writer submits beside the
// source (as data_core_scale_unittest.cc fills a store).
class TappedCoreApi final : public runtime::CoreApi {
 public:
  runtime::CoreStatus Info(std::string* out) override {
    return real_.Info(out);
  }
  runtime::CoreStatus PlannedIds(std::string_view submission,
                                 std::string* out) override {
    return real_.PlannedIds(submission, out);
  }
  runtime::CoreStatus Open(std::string_view request,
                           uint64_t* handle) override {
    const runtime::CoreStatus status = real_.Open(request, handle);
    std::lock_guard<std::mutex> lock(mutex_);
    handle_ = *handle;
    store_.clear();
    // A reopened store is compared with what this mount delivers only.
    profiles_.reset();
    spaces_.reset();
    return status;
  }
  runtime::CoreStatus Submit(uint64_t handle,
                             std::string_view submission,
                             uint64_t* ticket) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (store_.empty()) {
        const std::optional<host_v1::Submission> decoded =
            host_v1::Decode<host_v1::Submission>(submission);
        const auto* execute =
            decoded ? std::get_if<host_v1::Submission::kExecute>(&decoded->work)
                    : nullptr;
        if (execute) {
          store_ = execute->store;
        }
      }
    }
    return real_.Submit(handle, submission, ticket);
  }
  runtime::CoreStatus CompleteEffect(uint64_t handle,
                                     std::string_view completion) override {
    return real_.CompleteEffect(handle, completion);
  }
  runtime::CoreStatus Poll(uint64_t handle,
                           uint32_t wait_ms,
                           std::string* out) override {
    const runtime::CoreStatus status = real_.Poll(handle, wait_ms, out);
    if (status == runtime::CoreStatus::kOk) {
      Keep(*out);
    }
    return status;
  }
  runtime::CoreStatus Cancel(uint64_t handle,
                             uint64_t ticket,
                             bool* cancelled) override {
    return real_.Cancel(handle, ticket, cancelled);
  }
  runtime::CoreStatus CancelMount(uint64_t handle) override {
    return real_.CancelMount(handle);
  }
  runtime::CoreStatus BeginClose(uint64_t handle,
                                 uint32_t deadline_ms) override {
    return real_.BeginClose(handle, deadline_ms);
  }
  runtime::CoreStatus JoinClose(uint64_t handle,
                                uint32_t wait_ms,
                                std::string* out) override {
    return real_.JoinClose(handle, wait_ms, out);
  }

  // Submits |command| as the ExecuteCommand of a new operation on the last
  // opened mount's store and waits for its Completed. Nullopt when the core
  // did not take it.
  std::optional<host_v1::Completed> Execute(host_v1::Command command) {
    host_v1::Submission submission;
    host_v1::ExecuteCommand& execute =
        submission.work.emplace<host_v1::Submission::kExecute>();
    if (!data_core::RandomOperation(&execute.operation)) {
      return std::nullopt;
    }
    execute.command = std::move(command);
    uint64_t handle = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      execute.store = store_;
      handle = handle_;
      watch_ = true;
    }
    uint64_t ticket = 0;
    if (real_.Submit(handle, host_v1::Encode(submission), &ticket) !=
        runtime::CoreStatus::kOk) {
      return std::nullopt;
    }
    std::unique_lock<std::mutex> lock(mutex_);
    completed_changed_.wait(lock,
                            [&] { return completed_.count(ticket) != 0; });
    std::optional<host_v1::Completed> answer = std::move(completed_[ticket]);
    completed_.clear();
    watch_ = false;
    return answer;
  }

  std::optional<host_v1::ProfilesSnapshot> profiles() {
    std::lock_guard<std::mutex> lock(mutex_);
    return profiles_;
  }
  std::optional<host_v1::SpacesSnapshot> spaces() {
    std::lock_guard<std::mutex> lock(mutex_);
    return spaces_;
  }

 private:
  void Keep(const std::string& bytes) {
    const std::optional<host_v1::Event> event =
        host_v1::Decode<host_v1::Event>(bytes);
    const host_v1::Completed* completed =
        event ? std::get_if<host_v1::Event::kCompleted>(&event->kind) : nullptr;
    if (!completed) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto* snapshot =
            std::get_if<host_v1::Completed::kSnapshot>(&completed->result)) {
      if (const auto* profiles =
              std::get_if<host_v1::Snapshot::kProfiles>(&snapshot->content)) {
        profiles_ = *profiles;
      }
      if (const auto* spaces =
              std::get_if<host_v1::Snapshot::kSpaces>(&snapshot->content)) {
        spaces_ = *spaces;
      }
    }
    if (watch_) {
      completed_[completed->ticket] = *completed;
      completed_changed_.notify_all();
    }
  }

  runtime::CoreApi& real_ = runtime::RealCoreApi();
  std::mutex mutex_;
  std::condition_variable completed_changed_;
  uint64_t handle_ = 0;
  std::string store_;
  bool watch_ = false;
  std::map<uint64_t, std::optional<host_v1::Completed>> completed_;
  std::optional<host_v1::ProfilesSnapshot> profiles_;
  std::optional<host_v1::SpacesSnapshot> spaces_;
};

// The shell bound to the source, showing none of the Spaces.
class NoWindows final : public SpaceSourceObserver {
 public:
  void OnStoreChanged(const StoreChange& /*change*/) override {}
  SpaceHold Holds(const std::string& /*space_id*/) const override {
    return SpaceHold::kNone;
  }
};

// The built-in default Space of core_space_source.cc.
SpaceInfo BuiltIn() {
  SpaceInfo info;
  info.id = "default-space";
  info.name = "Default";
  info.color = "#3A6FF8";
  info.icon = "phi:phi-icon-view-grid-add";
  info.profile_id = "Default";
  return info;
}

// The source opened as the client opens the guest account on the data
// core (data_core_contract_unittest.cc's
// DataCoreImplementation, on the tapped core).
class UpgradeCore {
 public:
  std::unique_ptr<SpaceSource> Open(const std::string& user_data_dir) {
    DataCoreHost host;
    host.user_data_dir = user_data_dir;
    host.list_profiles_json = [this] { return profiles_json_; };
    host.delete_native_profile = [this](const std::string& /*id*/) {
      profiles_json_ = kProfilesAfter;
    };
    host.post_from_any_thread = [this](DataCoreTask task, void* context) {
      std::lock_guard<std::mutex> lock(mutex_);
      return shell_.PostTaskFromAnyThread(task, context);
    };
    host.backend = "staging";
    host.open_for_testing = [this](const DataCoreAccount& account,
                                   const DataCoreHost& with) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        directories_.push_back(account.account_dir + "/" + kStoreDir);
      }
      return data_core::OpenDataCoreSpaceSourceOn(api_, registry_, account,
                                                  with, BuiltIn());
    };
    ::setenv(kPhiDataCoreSwitch, "1", 1);
    std::unique_ptr<SpaceSource> source =
        OpenCoreSpaceSource(user_data_dir, std::string(), &host);
    ::unsetenv(kPhiDataCoreSwitch);
    source->SetObserver(&no_windows_);
    return source;
  }
  // After a source is gone: waits for its mount to close.
  void Settle() {
    std::vector<std::string> directories;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      directories.swap(directories_);
    }
    for (const std::string& directory : directories) {
      registry_.WaitForClosed(directory);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    shell_.RunAnyThreadTasks();
  }
  void set_profiles(std::string json) { profiles_json_ = std::move(json); }
  TappedCoreApi& api() { return api_; }

 private:
  TappedCoreApi api_;
  NoWindows no_windows_;
  std::mutex mutex_;
  FakeShellHost shell_;
  data_core::MountRegistry registry_;
  std::vector<std::string> directories_;
  std::string profiles_json_ = kProfilesAfter;
};

fs::path AccountDir(const fs::path& root) {
  return root / "Phi" / "users" /
         port::AccountDirName(std::string(port::kGuestAccountId));
}

const char* ScopeName(PinnedTabScope scope) {
  switch (scope) {
    case PinnedTabScope::kSpace:
      return "space";
    case PinnedTabScope::kProfile:
      return "profile";
    case PinnedTabScope::kApp:
      return "app";
  }
  return "?";
}

base::DictValue NodeValue(const BookmarkNode& node) {
  base::DictValue value;
  value.Set("guid", node.guid);
  value.Set("parent", node.parent);
  value.Set("title", node.title);
  value.Set("url", node.url);
  value.Set("folder", node.folder);
  if (!node.panes.empty()) {
    base::ListValue panes;
    for (const SplitPane& pane : node.panes) {
      base::DictValue p;
      p.Set("url", pane.url);
      p.Set("title", pane.title);
      panes.Append(std::move(p));
    }
    value.Set("panes", std::move(panes));
    value.Set("layout", node.layout);
  }
  return value;
}

// What the client (and, for the profile rows and the appearances, the
// core's snapshots) reads from the open store: the manifest's form.
base::DictValue Describe(SpaceSource& source, TappedCoreApi& api) {
  base::DictValue all;
  const std::vector<SpaceInfo> spaces = source.LoadSpaces();
  base::ListValue space_list;
  for (const SpaceInfo& space : spaces) {
    base::DictValue value;
    value.Set("id", space.id);
    value.Set("name", space.name);
    value.Set("color", space.color);
    value.Set("icon", space.icon);
    value.Set("profile", space.profile_id);
    space_list.Append(std::move(value));
  }
  all.Set("spaces", std::move(space_list));
  all.Set("default_space", source.DefaultSpace());

  // A Space's theme and palette: the core's SpaceAppearance (the client's
  // view reads the theme from the account defaults).
  base::DictValue appearances;
  if (const std::optional<host_v1::SpacesSnapshot> snapshot = api.spaces()) {
    for (const host_v1::SpaceRow& row : snapshot->spaces) {
      if (!row.appearance) {
        continue;
      }
      base::DictValue value;
      if (row.appearance->theme) {
        value.Set("theme", *row.appearance->theme);
      }
      if (const auto& palette = row.appearance->palette) {
        base::DictValue p;
        p.Set("hue", palette->hue);
        p.Set("saturation", palette->saturation);
        p.Set("brightness", palette->brightness);
        p.Set("harmony", static_cast<int>(palette->harmony));
        if (palette->mac_json) {
          p.Set("mac_json", *palette->mac_json);
        }
        value.Set("palette", std::move(p));
      }
      appearances.Set(row.id, std::move(value));
    }
  }
  all.Set("appearances", std::move(appearances));

  base::ListValue profiles;
  if (const std::optional<host_v1::ProfilesSnapshot> snapshot =
          api.profiles()) {
    for (const host_v1::ProfileRow& row : snapshot->profiles) {
      base::DictValue value;
      value.Set("id", row.id);
      value.Set("display_name", row.display_name.value_or("(absent)"));
      value.Set("available", row.available);
      profiles.Append(std::move(value));
    }
  }
  all.Set("profiles", std::move(profiles));

  base::DictValue bookmarks;
  base::DictValue pins;
  int bookmark_count = 0;
  int folder_count = 0;
  int pin_count = 0;
  for (const SpaceInfo& space : spaces) {
    const std::string key = space.profile_id + "/" + space.id;
    base::ListValue nodes;
    for (const BookmarkNode& node :
         source.Bookmarks()->Nodes(space.profile_id, space.id)) {
      ++(node.folder ? folder_count : bookmark_count);
      nodes.Append(NodeValue(node));
    }
    bookmarks.Set(key, std::move(nodes));
    base::ListValue records;
    for (const PinRecord& pin :
         source.Pins()->Pins(space.profile_id, space.id)) {
      ++pin_count;
      base::DictValue value;
      value.Set("guid", pin.guid);
      value.Set("url", pin.url);
      value.Set("title", pin.title);
      records.Append(std::move(value));
    }
    pins.Set(key, std::move(records));
  }
  all.Set("bookmarks", std::move(bookmarks));
  all.Set("pin_scope", ScopeName(source.Pins()->Scope()));
  all.Set("pins", std::move(pins));

  base::ListValue rules;
  for (const UrlRule& rule : source.UrlRules()->Rules()) {
    base::DictValue value;
    value.Set("id", rule.id);
    value.Set("space", rule.space_id);
    value.Set("host", rule.host);
    value.Set("path_prefix", rule.path_prefix.value_or("(any)"));
    value.Set("ask", rule.ask);
    value.Set("sort_order", rule.sort_order);
    rules.Append(std::move(value));
  }
  const int rule_count = static_cast<int>(rules.size());
  all.Set("rules", std::move(rules));

  base::DictValue counts;
  counts.Set("spaces", static_cast<int>(spaces.size()));
  counts.Set("bookmarks", bookmark_count);
  counts.Set("folders", folder_count);
  counts.Set("pins", pin_count);
  counts.Set("rules", rule_count);
  all.Set("counts", std::move(counts));
  return all;
}

std::string ToJson(const base::DictValue& value) {
  std::string text;
  base::JSONWriter::WriteWithOptions(
      value, base::JSONWriter::OPTIONS_PRETTY_PRINT, &text);
  return text;
}

// Each top-level member on its own, so that a failure names it.
void ExpectSame(const base::DictValue& expected,
                const base::DictValue& found,
                const std::string& when) {
  for (const auto [key, value] : expected) {
    const base::Value* other = found.Find(key);
    std::string want;
    std::string got = "(absent)";
    base::JSONWriter::Write(value, &want);
    if (other) {
      base::JSONWriter::Write(*other, &got);
    }
    EXPECT_EQ(want, got) << when << ": manifest member \"" << key << "\"";
  }
  EXPECT_EQ(expected.size(), found.size()) << when;
}

std::vector<fs::path> Fixtures() {
  const fs::path data = fs::path(__FILE__).parent_path() / "data";
  std::vector<fs::path> fixtures;
  std::error_code error;
  for (const fs::directory_entry& entry : fs::directory_iterator(data, error)) {
    if (entry.is_directory() &&
        entry.path().filename().string().starts_with(kFixturePrefix)) {
      fixtures.push_back(entry.path());
    }
  }
  std::sort(fixtures.begin(), fixtures.end());
  return fixtures;
}

// Whether |done| is a Completed whose Outcome is CHANGED.
bool IsChanged(const std::optional<host_v1::Completed>& done) {
  if (!done) {
    return false;
  }
  const auto* outcome =
      std::get_if<host_v1::Completed::kOutcome>(&done->result);
  return outcome && outcome->kind.index() == host_v1::Outcome::kChanged;
}

class DataCoreUpgradeTest : public testing::Test {
 protected:
  void SetUp() override {
    std::error_code error;
    const fs::path base = fs::canonical(fs::temp_directory_path(), error);
    ASSERT_FALSE(error);
    root_ =
        base / ("phi_data_core_upgrade_" + std::to_string(::getpid()) + "_" +
                testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override {
    core_.Settle();
    fs::remove_all(root_);
  }

  // The fixture at |fixture|: opened, compared, written to, reopened.
  void Upgrade(const fs::path& fixture);

  UpgradeCore core_;
  fs::path root_;
};

void DataCoreUpgradeTest::Upgrade(const fs::path& fixture) {
  const std::string name = fixture.filename().string();
  const fs::path user_data = root_ / name;
  const fs::path account = AccountDir(user_data);
  fs::create_directories(account);
  std::error_code error;
  fs::copy(fixture / kStoreDir, account / kStoreDir,
           fs::copy_options::recursive, error);
  ASSERT_FALSE(error) << name << ": " << error.message();
  std::ifstream in(fixture / kManifest);
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  if (!parsed) {
    ADD_FAILURE() << name << ": no " << kManifest;
    return;
  }
  base::DictValue manifest = std::move(*parsed);

  core_.set_profiles(kProfilesAfter);
  std::string added_guid;
  std::string added_key;
  {
    std::unique_ptr<SpaceSource> source = core_.Open(user_data.string());
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure()) << name;
    ExpectSame(manifest, Describe(*source, core_.api()), name + " opened");
    // One more bookmark at the end of the first stored Space's top level.
    const std::vector<SpaceInfo> spaces = source->LoadSpaces();
    ASSERT_FALSE(spaces.empty()) << name;
    const SpaceInfo& space = spaces.back();
    added_key = space.profile_id + "/" + space.id;
    added_guid = source->Bookmarks()->CreateBookmark(
        space.profile_id, space.id, "", "http://127.0.0.1:8123/upgrade/added",
        "Added after the upgrade", nullptr);
    ASSERT_FALSE(added_guid.empty()) << name << ": the bookmark was refused";
  }
  core_.Settle();

  BookmarkNode added;
  added.guid = added_guid;
  added.title = "Added after the upgrade";
  added.url = "http://127.0.0.1:8123/upgrade/added";
  base::DictValue* marks = manifest.FindDict("bookmarks");
  base::ListValue* list = marks ? marks->FindList(added_key) : nullptr;
  ASSERT_NE(nullptr, list) << name << ": no bookmarks of " << added_key;
  list->Append(NodeValue(added));
  base::DictValue* counts = manifest.FindDict("counts");
  ASSERT_NE(nullptr, counts) << name;
  counts->Set("bookmarks", counts->FindInt("bookmarks").value_or(-1) + 1);

  std::unique_ptr<SpaceSource> source = core_.Open(user_data.string());
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure()) << name;
  ExpectSame(manifest, Describe(*source, core_.api()), name + " reopened");
}

TEST_F(DataCoreUpgradeTest, EveryFixtureOpensWithAllItHolds) {
  const std::vector<fs::path> fixtures = Fixtures();
  ASSERT_FALSE(fixtures.empty()) << "no " << kFixturePrefix << "* fixture";
  for (const fs::path& fixture : fixtures) {
    Upgrade(fixture);
    core_.Settle();
  }
}

// A build before the data core held Space themes kept a Space's theme in
// the account defaults, beside a store that has none for it; the
// first open shows those themes from the store. A theme the store has
// stands.
TEST_F(DataCoreUpgradeTest, TheDefaultsThemesOfAnOlderBuildAreShown) {
  const fs::path fixture = fs::path(__FILE__).parent_path() / "data" /
                           (std::string(kFixturePrefix) + "580d488");
  std::ifstream in(fixture / kManifest);
  const std::string text((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  const std::optional<base::DictValue> manifest =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  if (!manifest) {
    FAIL() << "no manifest";
  }
  // The default Space, Alpha (the store has "ocean" for it) and Beta.
  const base::ListValue* listed = manifest->FindList("spaces");
  ASSERT_NE(nullptr, listed);
  ASSERT_EQ(3u, listed->size());
  std::vector<std::string> ids;
  for (const base::Value& space : *listed) {
    ids.push_back(*space.GetDict().FindString("id"));
  }

  const fs::path user_data = root_ / "carry";
  const fs::path account = AccountDir(user_data);
  fs::create_directories(account / "defaults");
  std::error_code error;
  fs::copy(fixture / kStoreDir, account / kStoreDir,
           fs::copy_options::recursive, error);
  ASSERT_FALSE(error) << error.message();
  base::DictValue themes;
  themes.Set(ids[0], "mint");
  themes.Set(ids[1], "coral");
  themes.Set(ids[2], "iris");
  base::DictValue defaults;
  defaults.Set("spaceThemeIds", std::move(themes));
  std::ofstream(account / "defaults" / "account_defaults.json")
      << ToJson(defaults);

  core_.set_profiles(kProfilesAfter);
  std::unique_ptr<SpaceSource> source = core_.Open(user_data.string());
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(3u, spaces.size());
  EXPECT_EQ("mint", spaces[0].theme);
  EXPECT_EQ("ocean", spaces[1].theme);
  EXPECT_EQ("iris", spaces[2].theme);
}

// Writes a fixture with the core linked into the tests (run by hand, see
// the head of the file). Every write goes through the client's source
// except the palette, which the client does not send, and the theme: those
// are the core's SetSpacePresentation and SetSpaceTheme, submitted beside
// the source on the mount it opened.
TEST_F(DataCoreUpgradeTest, DISABLED_WriteFixture) {
  const char* out = ::getenv("PHI_DATACORE_FIXTURE_OUT");
  ASSERT_NE(nullptr, out) << "PHI_DATACORE_FIXTURE_OUT is not set";
  const fs::path target(out);
  ASSERT_TRUE(fs::is_directory(target) && fs::is_empty(target))
      << target << " is not an empty directory";
  const fs::path user_data = root_ / "write";
  // The record of the profiles' incarnations reads the identity of each
  // profile's directory; without one the deletion below is refused.
  for (const char* profile : {"Default", "Work", "Profile 9"}) {
    fs::create_directories(user_data / profile);
  }
  core_.set_profiles(kProfilesBefore);
  base::DictValue manifest;
  {
    std::unique_ptr<SpaceSource> source = core_.Open(user_data.string());
    ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
    ASSERT_TRUE(source->Pins()->SaveProfileNames(
        {{"Default", "Person 1"}, {"Work", "Work"}, {"Profile 9", "Late"}}));

    SpaceInfo alpha;
    alpha.name = "Alpha";
    alpha.color = "#8AE25A";
    alpha.icon = "phi:phi-icon-mail";
    alpha.profile_id = "Default";
    const std::string alpha_id = source->CreateSpace(alpha, "default-space");
    ASSERT_FALSE(alpha_id.empty());
    SpaceInfo beta;
    beta.name = "Beta";
    beta.color = "#F25C54";
    beta.icon = "phi:phi-icon-star";
    beta.profile_id = "Work";
    const std::string beta_id = source->CreateSpace(beta, alpha_id);
    ASSERT_FALSE(beta_id.empty());

    // Alpha: a pinned theme and a linked palette (binary-exact numbers).
    {
      host_v1::Command command;
      host_v1::SetSpaceTheme& theme =
          command.kind.emplace<host_v1::Command::kSetSpaceTheme>();
      theme.space = alpha_id;
      theme.pinned.emplace();
      theme.pinned->theme = "ocean";
      theme.pinned->resolved_color_hex = "#2B7BB9";
      ASSERT_TRUE(IsChanged(core_.api().Execute(std::move(command))));
    }
    {
      host_v1::Command command;
      host_v1::SetSpacePresentation& presentation =
          command.kind.emplace<host_v1::Command::kSetSpacePresentation>();
      presentation.space = alpha_id;
      host_v1::ThemePalette& palette =
          presentation.value
              .emplace<host_v1::SetSpacePresentation::kThemePalette>();
      palette.hue = 0.625;
      palette.saturation = 0.5;
      palette.brightness = 0.75;
      palette.harmony = host_v1::PaletteHarmony::kAnalogous;
      palette.mac_json =
          R"({"version":7,"hue":0.625,"saturation":0.5,"brightness":0.75,)"
          R"("harmony":"analogous","colorCount":3,"opacity":0.5})";
      ASSERT_TRUE(IsChanged(core_.api().Execute(std::move(command))));
    }

    // Bookmarks in folders, a nested one included, in two Spaces.
    BookmarkStore* marks = source->Bookmarks();
    const std::string reading =
        marks->CreateFolder("Default", alpha_id, "", "Reading");
    ASSERT_FALSE(reading.empty());
    const std::string nested =
        marks->CreateFolder("Default", alpha_id, reading, "Nested");
    ASSERT_FALSE(nested.empty());
    ASSERT_FALSE(marks
                     ->CreateBookmark("Default", alpha_id, reading,
                                      "http://127.0.0.1:8123/a/one", "One",
                                      nullptr)
                     .empty());
    ASSERT_FALSE(marks
                     ->CreateBookmark("Default", alpha_id, nested,
                                      "http://127.0.0.1:8123/a/two", "Two",
                                      nullptr)
                     .empty());
    ASSERT_FALSE(marks
                     ->CreateBookmark("Default", alpha_id, "",
                                      "http://127.0.0.1:8123/a/top", "Top",
                                      nullptr)
                     .empty());
    BookmarkNode split;
    split.title = "Four panes";
    split.url = "http://127.0.0.1:8123/a/pane-one";
    split.panes = {{"http://127.0.0.1:8123/a/pane-two", "Pane two"},
                   {"http://127.0.0.1:8123/a/pane-three", "Pane three"},
                   {"http://127.0.0.1:8123/a/pane-four", "Pane four"}};
    split.layout = "horizontal";
    ASSERT_FALSE(marks->CreateSplitBookmark("Default", alpha_id, split, nullptr)
                     .empty());
    const std::string tools = marks->CreateFolder("Work", beta_id, "", "Tools");
    ASSERT_FALSE(tools.empty());
    ASSERT_FALSE(marks
                     ->CreateBookmark("Work", beta_id, tools,
                                      "http://127.0.0.1:8123/b/tool", "Tool",
                                      nullptr)
                     .empty());

    // Pins in two scopes: records of the Profile scope (the store's
    // first), then a change to the Space scope, which copies them, and one
    // record of the Space scope only.
    PinStore* pins = source->Pins();
    ASSERT_EQ(PinnedTabScope::kProfile, pins->Scope());
    ASSERT_FALSE(pins->CreatePin("Default", alpha_id,
                                 "http://127.0.0.1:8123/p/profile-one",
                                 "Profile pin one")
                     .empty());
    ASSERT_FALSE(pins->CreatePin("Work", beta_id,
                                 "http://127.0.0.1:8123/p/profile-work",
                                 "Profile pin work")
                     .empty());
    ASSERT_EQ(PinScopeChange::kChanged,
              pins->ChangeScope(PinnedTabScope::kSpace, "Default", alpha_id));
    ASSERT_FALSE(pins->CreatePin("Default", alpha_id,
                                 "http://127.0.0.1:8123/p/space-only",
                                 "Space pin")
                     .empty());

    // URL rules for both Spaces.
    UrlRuleEdit to_alpha;
    to_alpha.space_id = alpha_id;
    to_alpha.host = "alpha.test";
    UrlRuleEdit to_beta;
    to_beta.space_id = beta_id;
    to_beta.host = "*.beta.test";
    to_beta.path_prefix = "/docs";
    to_beta.ask = true;
    ASSERT_TRUE(source->UrlRules()->ApplyEdits({to_alpha, to_beta}, {}));

    // A profile deletion: the framework takes it (its list drops the
    // profile), the core removes the profile's rows.
    ASSERT_EQ(ProfileDeletion::kDeleted, source->DeleteProfile("Profile 9"));

    manifest = Describe(*source, core_.api());
  }
  core_.Settle();
  std::error_code error;
  fs::copy(AccountDir(user_data) / kStoreDir, target / kStoreDir,
           fs::copy_options::recursive, error);
  ASSERT_FALSE(error) << error.message();
  std::ofstream(target / kManifest) << ToJson(manifest);
}

}  // namespace
}  // namespace phi_client
