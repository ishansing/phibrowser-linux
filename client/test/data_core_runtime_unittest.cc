// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The runtime adapter kernel (datacore/runtime/) on the data core
// linked into the tests (datacore.lock): its real CoreApi, and one account
// mounted for real in a temporary directory, pumped on the test's own
// thread. The values are
// those of the data core's own bindings tests (DC = the lock's source):
// tests/bindings/runtime_probe.cc and
// bindings/swift/Tests/PhiDataCoreTests/AccountSessionTests.swift.
// PHI_DATACORE_ABI_MAJOR and PHI_DATACORE_ABI_MINOR (the lock's "abi") come
// from the build (build-client.py).

#include <stdlib.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/mount.h"
#include "datacore/runtime/phi_core_api.h"
#include "gtest/gtest.h"

namespace phi_datacore::runtime {
namespace {

using host_v1::Completed;
using host_v1::EditSetting;
using host_v1::Family;
using host_v1::SettingKey;
using host_v1::Submission;

TEST(DataCoreRuntimeTest, InfoThroughTheRealCoreApiDecodes) {
  std::string bytes;
  ASSERT_EQ(CoreStatus::kOk, RealCoreApi().Info(&bytes));
  const std::optional<host_v1::CoreInfo> info =
      host_v1::Decode<host_v1::CoreInfo>(bytes);
  ASSERT_TRUE(info.has_value());
  const host_v1::CoreInfo core = info.value_or(host_v1::CoreInfo());
  EXPECT_EQ(static_cast<uint32_t>(PHI_DATACORE_ABI_MAJOR), core.abi_major);
  EXPECT_EQ(static_cast<uint32_t>(PHI_DATACORE_ABI_MINOR), core.abi_minor);
  EXPECT_EQ(1u, core.host_schema);
}

TEST(DataCoreRuntimeTest, PlannedIdsOfAReceiptQueryIsRefused) {
  // phi_core.h: "A receipt query or a read is INVALID_ARGUMENT" (DC
  // tests/bindings/runtime_probe.cc, ArgumentProbe).
  Submission query;
  query.work.emplace<Submission::kReceipt>().operation = std::string(16, '\1');
  std::string out = "kept";
  EXPECT_EQ(CoreStatus::kInvalidArgument,
            RealCoreApi().PlannedIds(host_v1::Encode(query), &out));
  // On an error the answer is left as it was (phi_core.h).
  EXPECT_EQ("kept", out);
}

// Remembers what the integration test asks about, in order.
class FlowSink : public EventSink {
 public:
  void OnMountReady(const host_v1::MountReady& v) override { ready = v; }
  void OnMountUnavailable(const host_v1::MountUnavailable& v) override {
    unavailable = v;
  }
  void OnCompleted(const Completed& v) override {
    order.push_back("completed");
    completed.push_back(v);
  }
  void OnChanged(const host_v1::Changed& v) override {
    order.push_back("changed");
    changed.push_back(v);
  }
  void OnEnded(const EndReport& end) override { ends.push_back(end); }
  void OnEffectAnswerFailed(const host_v1::EffectToken& token,
                            CoreStatus status) override {
    answer_failures.push_back(status);
  }

  std::optional<host_v1::MountReady> ready;
  std::optional<host_v1::MountUnavailable> unavailable;
  std::vector<std::string> order;
  std::vector<Completed> completed;
  std::vector<host_v1::Changed> changed;
  std::vector<EndReport> ends;
  std::vector<CoreStatus> answer_failures;
};

// A CoreApi that passes every call to the real one and counts the effect
// answers and their statuses (the kernel answers observe_profiles itself).
class CountingCoreApi final : public CoreApi {
 public:
  CoreStatus Info(std::string* out) override { return real_.Info(out); }
  CoreStatus PlannedIds(std::string_view s, std::string* out) override {
    return real_.PlannedIds(s, out);
  }
  CoreStatus Open(std::string_view request, uint64_t* handle) override {
    const CoreStatus status = real_.Open(request, handle);
    opened = *handle;
    return status;
  }
  CoreStatus Submit(uint64_t handle,
                    std::string_view s,
                    uint64_t* ticket) override {
    return real_.Submit(handle, s, ticket);
  }
  CoreStatus CompleteEffect(uint64_t handle,
                            std::string_view completion) override {
    const CoreStatus status = real_.CompleteEffect(handle, completion);
    effect_answers.emplace_back(std::string(completion), status);
    return status;
  }
  CoreStatus Poll(uint64_t handle,
                  uint32_t wait_ms,
                  std::string* out) override {
    return real_.Poll(handle, wait_ms, out);
  }
  CoreStatus Cancel(uint64_t handle, uint64_t ticket, bool* c) override {
    return real_.Cancel(handle, ticket, c);
  }
  CoreStatus CancelMount(uint64_t handle) override {
    return real_.CancelMount(handle);
  }
  CoreStatus BeginClose(uint64_t handle, uint32_t deadline_ms) override {
    return real_.BeginClose(handle, deadline_ms);
  }
  CoreStatus JoinClose(uint64_t handle,
                       uint32_t wait_ms,
                       std::string* out) override {
    return real_.JoinClose(handle, wait_ms, out);
  }

  std::vector<std::pair<std::string, CoreStatus>> effect_answers;
  uint64_t opened = 0;  // The handle Open wrote.

 private:
  CoreApi& real_ = RealCoreApi();
};

// A temporary account directory under the canonical temp path ("The
// account lock refuses symbolic-link components", runtime_probe.cc),
// removed at the end.
class TemporaryAccount {
 public:
  TemporaryAccount() {
    std::error_code error;
    const std::filesystem::path base = std::filesystem::canonical(
        std::filesystem::temp_directory_path(error), error);
    std::string path = (base / "phi-d3-runtime-XXXXXX").string();
    if (!error && mkdtemp(path.data())) {
      path_ = path;
    }
  }
  ~TemporaryAccount() {
    if (!path_.empty()) {
      std::error_code error;
      std::filesystem::remove_all(path_, error);
    }
  }
  TemporaryAccount(const TemporaryAccount&) = delete;
  TemporaryAccount& operator=(const TemporaryAccount&) = delete;

  const std::string& path() const { return path_; }

 private:
  std::string path_;
};

// The 500 ms wait and the bound only let a broken test end (test only:
// the kernel names no time).
constexpr uint32_t kWaitMs = 500;
constexpr int kMaxPumps = 120;

// Pumps until |done| holds or the pump ends; false when the bound is hit.
template <class Done>
bool PumpUntil(Mount& mount, Done done) {
  for (int i = 0; i < kMaxPumps; ++i) {
    if (done()) {
      return true;
    }
    const Mount::PumpResult result = mount.PumpOnce(kWaitMs);
    if (result == Mount::PumpResult::kEnded ||
        result == Mount::PumpResult::kFailed) {
      return done();
    }
  }
  return done();
}

EditSetting Boolean(SettingKey key, bool value) {
  EditSetting setting;
  setting.key = key;
  setting.value.emplace<EditSetting::kBoolean>(value);
  return setting;
}

EditSetting Text(SettingKey key, std::string value) {
  EditSetting setting;
  setting.key = key;
  setting.value.emplace<EditSetting::kText>(std::move(value));
  return setting;
}

EditSetting Integer(SettingKey key, int64_t value) {
  EditSetting setting;
  setting.key = key;
  setting.value.emplace<EditSetting::kInteger>(value);
  return setting;
}

// InitializeAccount of the Swift test (AccountSessionTests.swift,
// firstRows and capturedPreferences): values the core accepts.
Submission FirstRows(const std::string& store) {
  Submission submission;
  host_v1::ExecuteCommand& execute =
      submission.work.emplace<Submission::kExecute>();
  execute.operation = std::string(16, '\x5a');  // Test only.
  execute.store = store;
  host_v1::Command& command = execute.command.emplace();
  host_v1::InitializeAccount& init =
      command.kind.emplace<host_v1::Command::kInitializeAccount>();
  host_v1::NativeProfile profile;
  profile.id = "Default";
  profile.name = "Person 1";
  init.profiles = {profile};
  init.owner = "Default";
  init.root_title = "Bookmarks";
  init.preferences = {
      Boolean(SettingKey::kOpenNewTabPageOnCmdT, true),
      Boolean(SettingKey::kAlwaysShowUrlPath, false),
      Boolean(SettingKey::kAlwaysShowBookmarkBar, false),
      Boolean(SettingKey::kShowBookmarkBarOnNewTabPage, true),
      Boolean(SettingKey::kSuppressCloseIncognitoSpaceWarning, false),
      Text(SettingKey::kLayoutMode, "comfortable"),
      Text(SettingKey::kAutoPictureInPictureMode, "normal"),
      Integer(SettingKey::kAppearance, 0),
      Text(SettingKey::kTheme, "default"),
      Boolean(SettingKey::kSelectionTint, true),
      Boolean(SettingKey::kNewTabsAtTop, false),
  };
  return submission;
}

Submission ReadSpaces() {
  Submission submission;
  submission.work.emplace<Submission::kRead>().family = Family::kSpaces;
  return submission;
}

// The Completed of |ticket| that |sink| has seen, if any.
const Completed* CompletionOf(const FlowSink& sink, uint64_t ticket) {
  for (const Completed& completed : sink.completed) {
    if (completed.ticket == ticket) {
      return &completed;
    }
  }
  return nullptr;
}

// The Spaces snapshot that the completion of a ReadSnapshot carries.
const host_v1::SpacesSnapshot* SpacesOf(const Completed* completed) {
  if (!completed) {
    return nullptr;
  }
  const host_v1::Snapshot* snapshot =
      std::get_if<Completed::kSnapshot>(&completed->result);
  if (!snapshot) {
    return nullptr;
  }
  return std::get_if<host_v1::Snapshot::kSpaces>(&snapshot->content);
}

host_v1::OpenRequest EmptyAccount(const std::string& directory) {
  host_v1::OpenRequest request;
  // Non-empty (DC crates/phi-store/src/control.rs, Identity::new); the
  // strings of runtime_probe.cc and the Swift test.
  request.backend_identity = "backend";
  request.account_storage_id = "account";
  // Absolute (DC crates/phi-runtime/src/host/convert.rs, open_request).
  request.control_directory = directory;
  // One plain name (convert.rs, open_request).
  request.data_file = "data.sqlite";
  // "permits the empty-account activation and nothing else"
  // (phi_host.proto, OpenRequest).
  request.no_legacy_source = true;
  return request;
}

TEST(DataCoreRuntimeTest, AnEmptyAccountIsMountedInitializedReadAndClosed) {
  const TemporaryAccount account;
  ASSERT_FALSE(account.path().empty());
  CountingCoreApi api;
  FlowSink sink;
  Mount::OpenResult opened =
      Mount::Open(api, EmptyAccount(account.path()), sink, {});
  ASSERT_EQ(CoreStatus::kOk, opened.status);
  ASSERT_NE(nullptr, opened.mount);
  Mount& mount = *opened.mount;

  // MountReady: a 16-byte store at revision 0 (runtime_probe.cc,
  // MountProbe).
  ASSERT_TRUE(PumpUntil(mount, [&] {
    return sink.ready.has_value() || sink.unavailable.has_value();
  }));
  // Refused, it says why (NOT_ACTIVATED = 4 without no_legacy_source).
  ASSERT_EQ(host_v1::MountFailure::kUnspecified,
            sink.unavailable.value_or(host_v1::MountUnavailable()).failure);
  const host_v1::MountReady ready = sink.ready.value_or(host_v1::MountReady());
  EXPECT_EQ(16u, ready.store.size());
  EXPECT_EQ(0, ready.revision);

  // The first effect, observe_profiles, follows at once; with no handler
  // the kernel answers profiles.unavailable and the core takes it.
  ASSERT_TRUE(PumpUntil(mount, [&] { return !api.effect_answers.empty(); }));
  ASSERT_EQ(1u, api.effect_answers.size());
  EXPECT_EQ(CoreStatus::kOk, api.effect_answers[0].second);
  const std::optional<host_v1::EffectCompletion> answer =
      host_v1::Decode<host_v1::EffectCompletion>(api.effect_answers[0].first);
  ASSERT_TRUE(answer.has_value());
  EXPECT_EQ(host_v1::EffectCompletion::kProfiles,
            answer.value_or(host_v1::EffectCompletion()).result.index());
  EXPECT_TRUE(sink.answer_failures.empty());

  // Before the first rows SPACES is empty at revision 0 (Swift test).
  const Mount::SubmitResult before = mount.Submit(ReadSpaces());
  ASSERT_EQ(CoreStatus::kOk, before.status);
  ASSERT_TRUE(PumpUntil(
      mount, [&] { return CompletionOf(sink, before.ticket) != nullptr; }));
  const host_v1::SpacesSnapshot* empty =
      SpacesOf(CompletionOf(sink, before.ticket));
  ASSERT_NE(nullptr, empty);
  EXPECT_TRUE(empty->spaces.empty());

  // InitializeAccount: one Changed naming four families at revision 1,
  // THEN its Completed with outcome.changed (phi_host.proto, Event; Swift
  // test).
  sink.order.clear();
  sink.changed.clear();
  const Mount::SubmitResult first = mount.Submit(FirstRows(ready.store));
  ASSERT_EQ(CoreStatus::kOk, first.status);
  ASSERT_TRUE(PumpUntil(
      mount, [&] { return CompletionOf(sink, first.ticket) != nullptr; }));
  EXPECT_EQ((std::vector<std::string>{"changed", "completed"}), sink.order);
  ASSERT_EQ(1u, sink.changed.size());
  EXPECT_EQ(1, sink.changed[0].revision);
  std::vector<Family> families;
  for (const host_v1::ChangedFamily& family : sink.changed[0].families) {
    families.push_back(family.family);
  }
  EXPECT_EQ((std::vector<Family>{Family::kProfiles, Family::kSpaces,
                                 Family::kBookmarks, Family::kSettings}),
            families);
  const Completed* initialized = CompletionOf(sink, first.ticket);
  ASSERT_NE(nullptr, initialized);
  const host_v1::Outcome* outcome =
      std::get_if<Completed::kOutcome>(&initialized->result);
  ASSERT_NE(nullptr, outcome);
  EXPECT_EQ(host_v1::Outcome::kChanged, outcome->kind.index());
  EXPECT_EQ(1, outcome->revision);

  // SPACES now holds the default Space (Swift test).
  const Mount::SubmitResult after = mount.Submit(ReadSpaces());
  ASSERT_EQ(CoreStatus::kOk, after.status);
  ASSERT_TRUE(PumpUntil(
      mount, [&] { return CompletionOf(sink, after.ticket) != nullptr; }));
  const host_v1::SpacesSnapshot* spaces =
      SpacesOf(CompletionOf(sink, after.ticket));
  ASSERT_NE(nullptr, spaces);
  ASSERT_EQ(1u, spaces->spaces.size());
  EXPECT_EQ("default-space", spaces->spaces[0].id);
  EXPECT_EQ("Default", spaces->spaces[0].name);
  EXPECT_EQ("default-space", spaces->default_space);

  // Close: new work is RETIRED (runtime_probe.cc); the pump ends with the
  // host's close, clean.
  ASSERT_EQ(CoreStatus::kOk, mount.BeginClose(0));
  EXPECT_EQ(CoreStatus::kRetired, mount.Submit(ReadSpaces()).status);
  ASSERT_TRUE(PumpUntil(mount, [&] { return !sink.ends.empty(); }));
  EXPECT_EQ(Mount::PumpResult::kEnded, mount.PumpOnce(kWaitMs));
  EXPECT_EQ((std::vector<EndReport>{{true, host_v1::CloseReport::kClean}}),
            sink.ends);
  Mount::JoinStatus joined = Mount::JoinStatus::kRunning;
  for (int i = 0; i < kMaxPumps && joined == Mount::JoinStatus::kRunning; ++i) {
    joined = mount.JoinClose(kWaitMs);
  }
  EXPECT_EQ(Mount::JoinStatus::kJoined, joined);
  // The joined handle is dead for every call (runtime_probe.cc).
  EXPECT_EQ(CoreStatus::kInvalidHandle, mount.Submit(ReadSpaces()).status);
  EXPECT_EQ(1u, sink.ends.size());
}

// The secret calls on the real core, on a ready mount
// with no device-key effect waiting: a key under a token that names no
// waiting effect is UNKNOWN_EFFECT (phi_core.h, complete_effect_secret);
// the secret of a ticket that announced none is OK with nothing handed
// over (phi_core.h, take_secret: "OK with `out` still {NULL, 0} means that
// the ticket names no secret that waits"). The key bytes are a fake value.
TEST(DataCoreRuntimeTest, SecretCallsWithNothingWaitingOnTheRealCore) {
  const TemporaryAccount account;
  ASSERT_FALSE(account.path().empty());
  CountingCoreApi api;
  FlowSink sink;
  Mount::OpenResult opened =
      Mount::Open(api, EmptyAccount(account.path()), sink, {});
  ASSERT_EQ(CoreStatus::kOk, opened.status);
  ASSERT_NE(nullptr, opened.mount);
  Mount& mount = *opened.mount;
  ASSERT_TRUE(PumpUntil(mount, [&] {
    return sink.ready.has_value() || sink.unavailable.has_value();
  }));
  ASSERT_TRUE(sink.ready.has_value());

  const std::vector<uint8_t> key(32, 0x5a);
  EXPECT_EQ(CoreStatus::kUnknownEffect,
            RealCoreApi().CompleteEffectSecret(api.opened, 1, 999, key));
  bool used = false;
  EXPECT_EQ(
      CoreStatus::kOk,
      RealCoreApi().TakeSecret(
          api.opened, 999, [&used](std::span<const uint8_t>) { used = true; }));
  EXPECT_FALSE(used);

  ASSERT_EQ(CoreStatus::kOk, mount.BeginClose(0));
  ASSERT_TRUE(PumpUntil(mount, [&] { return !sink.ends.empty(); }));
  Mount::JoinStatus joined = Mount::JoinStatus::kRunning;
  for (int i = 0; i < kMaxPumps && joined == Mount::JoinStatus::kRunning; ++i) {
    joined = mount.JoinClose(kWaitMs);
  }
  EXPECT_EQ(Mount::JoinStatus::kJoined, joined);
}

}  // namespace
}  // namespace phi_datacore::runtime
