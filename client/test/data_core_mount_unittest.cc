// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The platform half of the data core's mount: a scripted core (the kernel's
// CoreApi), the shell's PostTaskFromAnyThread (FakeShellHost, shell interface
// 30) and the mount's registry. Most tests drive the pump on the test's own
// thread (Options::start_thread false, PumpStep), so that what runs on the "UI
// thread" (the posted drain tasks) is in the test's hands; the start-up
// wait and the close run the real pump thread, with waits on condition
// variables and never a sleep. The contract: phi_core.h and phi_host.proto
// of the data core (DC), the kernel's headers (datacore/runtime), rule 63
// of phi_linux_shell_api.h.

#include <stdlib.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "client/profile_list.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/data_core_source.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/data_core/profile_record.h"
#include "client/store/data_core_host.h"
#include "client/test/fake_shell_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "gtest/gtest.h"

namespace phi_client::data_core {
namespace {

namespace fs = std::filesystem;

// The value of an optional a test has asserted, in a form clang-tidy's
// optional check can follow (it does not read gtest's ASSERT_TRUE).
template <typename T>
T ValueOf(const std::optional<T>& value) {
  return value.value_or(T{});
}
using runtime::CoreStatus;
using Event = host_v1::Event;

// Bounds a test's own waits only, so that a broken test ends (never in
// the code under test).
constexpr auto kTestBound = std::chrono::seconds(20);

template <size_t Index, class Member>
std::string EventBytes(Member member) {
  Event event;
  event.kind.emplace<Index>(std::move(member));
  return host_v1::Encode(event);
}

// The store of MountReady unless a test names another.
const std::string kStore(16, '\x07');

std::string Ready(std::string store = kStore) {
  host_v1::MountReady ready;
  ready.store = std::move(store);
  return EventBytes<Event::kMountReady>(ready);
}

std::string Unavailable(host_v1::MountFailure failure) {
  host_v1::MountUnavailable unavailable;
  unavailable.failure = failure;
  return EventBytes<Event::kMountUnavailable>(unavailable);
}

std::string Unavailable(host_v1::StoreErrorCode code,
                        host_v1::Incomplete incomplete) {
  host_v1::MountUnavailable unavailable;
  unavailable.failure = host_v1::MountFailure::kStore;
  unavailable.store.emplace();
  unavailable.store->code = code;
  unavailable.store->incomplete = incomplete;
  return EventBytes<Event::kMountUnavailable>(unavailable);
}

std::string MigrationRequired(bool with_attempt) {
  host_v1::MountUnavailable unavailable;
  unavailable.failure = host_v1::MountFailure::kMigrationRequired;
  unavailable.migration.emplace();
  unavailable.migration->authority = host_v1::MigrationAuthority::kLegacy;
  unavailable.migration->legacy_source = true;
  if (with_attempt) {
    host_v1::MigrationAttempt& attempt =
        unavailable.migration->attempt.emplace();
    attempt.migration = std::string(16, '\x7f');  // Never logged.
    attempt.ordinal = 1;
    attempt.stage = host_v1::MigrationStage::kSealed;
  }
  return EventBytes<Event::kMountUnavailable>(unavailable);
}

std::string Closed(host_v1::CloseReport report) {
  host_v1::Closed closed;
  closed.report = report;
  return EventBytes<Event::kClosed>(closed);
}

std::string ObserveProfiles(uint64_t serial) {
  host_v1::Effect effect;
  host_v1::EffectToken token;
  token.mount = 1;
  token.serial = serial;
  effect.token = token;
  effect.kind.emplace<host_v1::Effect::kObserveProfiles>();
  return EventBytes<Event::kEffect>(effect);
}

std::string CompletedBytes(host_v1::Completed completed) {
  return EventBytes<Event::kCompleted>(std::move(completed));
}

// The answer to a SETTINGS read: |rows| rows (0: no first rows).
host_v1::Completed SettingsRead(uint64_t ticket, size_t rows) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  host_v1::Snapshot& snapshot =
      completed.result.emplace<host_v1::Completed::kSnapshot>();
  snapshot.store = kStore;
  host_v1::SettingsSnapshot& settings =
      snapshot.content.emplace<host_v1::Snapshot::kSettings>();
  for (size_t i = 0; i < rows; ++i) {
    host_v1::SettingRow row;
    row.key = host_v1::SettingKey::kTheme;
    row.value.emplace<host_v1::SettingRow::kText>("default");
    settings.settings.push_back(row);
  }
  return completed;
}

// The answer to a read of |family| that lists nothing, of kStore.
host_v1::Completed EmptyRead(uint64_t ticket, host_v1::Family family) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  host_v1::Snapshot& snapshot =
      completed.result.emplace<host_v1::Completed::kSnapshot>();
  snapshot.store = kStore;
  switch (family) {
    case host_v1::Family::kProfiles:
      snapshot.content.emplace<host_v1::Snapshot::kProfiles>();
      break;
    case host_v1::Family::kSpaces:
      snapshot.content.emplace<host_v1::Snapshot::kSpaces>();
      break;
    case host_v1::Family::kPins:
      snapshot.content.emplace<host_v1::Snapshot::kPins>();
      break;
    case host_v1::Family::kBookmarks:
      snapshot.content.emplace<host_v1::Snapshot::kBookmarks>();
      break;
    case host_v1::Family::kRules:
      snapshot.content.emplace<host_v1::Snapshot::kRules>();
      break;
    default:
      snapshot.content.emplace<host_v1::Snapshot::kSettings>();
      break;
  }
  return completed;
}

host_v1::Completed Changed(uint64_t ticket) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kOutcome>()
      .kind.emplace<host_v1::Outcome::kChanged>();
  return completed;
}

std::string JoinResultBytes() {
  host_v1::JoinResult result;
  result.report = host_v1::CloseReport::kClean;
  return host_v1::Encode(result);
}

// A CoreApi for several threads: polls answer what the test queued (a
// queued answer may wait for a number of effect answers first); an empty
// queue answers "nothing" at once, or, in |blocking| mode, after waiting
// at most wait_ms for something to be queued. It records submissions,
// effect answers and closes, and can answer a submission itself.
class ScriptedCore final : public runtime::CoreApi {
 public:
  struct Scripted {
    std::string bytes;
    size_t after_answers = 0;  // Effect answers needed before it is given.
    size_t after_submits = 0;  // Submissions needed before it is given.
  };

  // What a submission is answered with (pushed as a poll), by its decoded
  // form and ticket; empty: nothing.
  std::function<std::string(const host_v1::Submission&, uint64_t)> answer;
  bool blocking = false;
  // Whether a BeginClose makes the worker end (queues Closed).
  bool close_ends_worker = true;
  // Whether JoinClose finds the worker ended.
  bool join_ready = true;
  // Whether a poll fails (a refusal of the core ends the mount).
  bool fail_polls = false;
  // What Open answers (a request the core refuses).
  CoreStatus open_status = CoreStatus::kOk;

  void Queue(std::string bytes,
             size_t after_answers = 0,
             size_t after_submits = 0) {
    std::lock_guard<std::mutex> lock(mutex_);
    polls_.push_back({std::move(bytes), after_answers, after_submits});
    changed_.notify_all();
  }
  void SetJoinReady(bool ready) {
    std::lock_guard<std::mutex> lock(mutex_);
    join_ready = ready;
    changed_.notify_all();
  }

  std::vector<host_v1::Submission> Submissions() {
    std::lock_guard<std::mutex> lock(mutex_);
    return submissions_;
  }
  std::vector<host_v1::EffectCompletion> Answers() {
    std::lock_guard<std::mutex> lock(mutex_);
    return answers_;
  }
  int opens() {
    std::lock_guard<std::mutex> lock(mutex_);
    return opens_;
  }
  int begin_closes() {
    std::lock_guard<std::mutex> lock(mutex_);
    return begin_closes_;
  }
  // The begin_close calls that named |handle| (the n-th Open's is 40 + n).
  int begin_closes_of(uint64_t handle) {
    std::lock_guard<std::mutex> lock(mutex_);
    return begin_closes_by_handle_[handle];
  }
  int empty_polls() {
    std::lock_guard<std::mutex> lock(mutex_);
    return empty_polls_;
  }
  // Waits (test bound) until every scripted poll was taken.
  bool WaitUntilAllTaken() {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock, kTestBound, [&] { return polls_.empty(); });
  }
  // Waits (test bound) until the pump found nothing |count| times.
  bool WaitForEmptyPolls(int count) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock, kTestBound,
                             [&] { return empty_polls_ >= count; });
  }
  // Waits (test bound) until |done| holds; |done| must not call a method
  // of this core (the lock is held).
  bool WaitFor(const std::function<bool()>& done) {
    std::unique_lock<std::mutex> lock(mutex_);
    return changed_.wait_for(lock, kTestBound, done);
  }

  CoreStatus Info(std::string*) override { return CoreStatus::kInternalError; }
  CoreStatus PlannedIds(std::string_view, std::string*) override {
    return CoreStatus::kInternalError;
  }
  CoreStatus Open(std::string_view request, uint64_t* handle) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (open_status != CoreStatus::kOk) {
      return open_status;
    }
    ++opens_;
    closed_queued_ = false;  // A new worker.
    last_request = host_v1::Decode<host_v1::OpenRequest>(request);
    *handle = 40 + opens_;
    return CoreStatus::kOk;
  }
  CoreStatus Submit(uint64_t,
                    std::string_view submission,
                    uint64_t* ticket) override {
    std::string reply;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      *ticket = next_ticket_++;
      const host_v1::Submission decoded =
          host_v1::Decode<host_v1::Submission>(submission)
              .value_or(host_v1::Submission());
      submissions_.push_back(decoded);
      if (answer) {
        reply = answer(decoded, *ticket);
      }
      if (!reply.empty()) {
        polls_.push_back({reply, 0, 0});
      }
      changed_.notify_all();
    }
    return CoreStatus::kOk;
  }
  CoreStatus CompleteEffect(uint64_t, std::string_view completion) override {
    std::lock_guard<std::mutex> lock(mutex_);
    answers_.push_back(host_v1::Decode<host_v1::EffectCompletion>(completion)
                           .value_or(host_v1::EffectCompletion()));
    changed_.notify_all();
    return CoreStatus::kOk;
  }
  CoreStatus Poll(uint64_t, uint32_t wait_ms, std::string* out) override {
    std::unique_lock<std::mutex> lock(mutex_);
    if (fail_polls) {
      return CoreStatus::kInternalError;
    }
    const auto given = [&] {
      return !polls_.empty() &&
             answers_.size() >= polls_.front().after_answers &&
             submissions_.size() >= polls_.front().after_submits;
    };
    if (!given() && blocking) {
      changed_.wait_for(lock, std::chrono::milliseconds(wait_ms), given);
    }
    if (!given()) {
      ++empty_polls_;
      changed_.notify_all();
      out->clear();
      return CoreStatus::kOk;
    }
    *out = polls_.front().bytes;
    polls_.pop_front();
    // WaitUntilAllTaken waits for this: after a close the pump polls no
    // more, so no later empty poll would wake it.
    changed_.notify_all();
    return CoreStatus::kOk;
  }
  CoreStatus Cancel(uint64_t, uint64_t, bool*) override {
    return CoreStatus::kOk;
  }
  CoreStatus CancelMount(uint64_t) override { return CoreStatus::kOk; }
  CoreStatus BeginClose(uint64_t handle, uint32_t) override {
    std::lock_guard<std::mutex> lock(mutex_);
    ++begin_closes_;
    ++begin_closes_by_handle_[handle];
    if (close_ends_worker && !closed_queued_) {
      closed_queued_ = true;
      polls_.push_back({Closed(host_v1::CloseReport::kClean), 0, 0});
    }
    changed_.notify_all();
    return CoreStatus::kOk;
  }
  CoreStatus JoinClose(uint64_t, uint32_t wait_ms, std::string* out) override {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!join_ready && blocking) {
      changed_.wait_for(lock, std::chrono::milliseconds(wait_ms),
                        [&] { return join_ready; });
    }
    out->clear();
    if (join_ready) {
      *out = JoinResultBytes();
    }
    return CoreStatus::kOk;
  }

  std::optional<host_v1::OpenRequest> last_request;

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<Scripted> polls_;
  std::vector<host_v1::Submission> submissions_;
  std::vector<host_v1::EffectCompletion> answers_;
  int opens_ = 0;
  int begin_closes_ = 0;
  std::map<uint64_t, int> begin_closes_by_handle_;
  int empty_polls_ = 0;
  bool closed_queued_ = false;
  uint64_t next_ticket_ = 1;
};

// The family a submission reads, or kUnspecified.
host_v1::Family ReadFamily(const host_v1::Submission& submission) {
  const host_v1::ReadSnapshot* read =
      std::get_if<host_v1::Submission::kRead>(&submission.work);
  return read ? read->family : host_v1::Family::kUnspecified;
}

const host_v1::InitializeAccount* FirstRowsOf(
    const host_v1::Submission& submission) {
  const host_v1::ExecuteCommand* execute =
      std::get_if<host_v1::Submission::kExecute>(&submission.work);
  if (!execute || !execute->command) {
    return nullptr;
  }
  return std::get_if<host_v1::Command::kInitializeAccount>(
      &execute->command->kind);
}

size_t CountFirstRows(const std::vector<host_v1::Submission>& submissions) {
  size_t count = 0;
  for (const host_v1::Submission& submission : submissions) {
    count += FirstRowsOf(submission) != nullptr;
  }
  return count;
}

class DataCoreMountTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_data_core_mount_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
    // An empty account: the SETTINGS read lists nothing; InitializeAccount
    // changes it. The read model's reads of the other families list
    // nothing.
    core_.answer = [this](const host_v1::Submission& submission,
                          uint64_t ticket) {
      const host_v1::Family family = ReadFamily(submission);
      if (family == host_v1::Family::kSettings) {
        return CompletedBytes(SettingsRead(ticket, settings_rows_));
      }
      if (family != host_v1::Family::kUnspecified) {
        std::lock_guard<std::mutex> lock(answers_mutex_);
        const auto scripted = reads_.find(family);
        if (scripted == reads_.end()) {
          return CompletedBytes(EmptyRead(ticket, family));
        }
        host_v1::Completed completed = scripted->second;
        completed.ticket = ticket;
        return CompletedBytes(completed);
      }
      if (FirstRowsOf(submission)) {
        return CompletedBytes(Changed(ticket));
      }
      return std::string();
    };
  }
  void TearDown() override {
    // Every mount the test left is ended, so that no thread outlives it.
    fs::remove_all(root_);
  }

  DataCoreAccount Account() const {
    DataCoreAccount account;
    account.storage_id = "default-account-id";
    account.guest = true;
    account.account_dir = root_.string();
    account.root_title = "Bookmarks";
    return account;
  }

  DataCoreHost Host() {
    DataCoreHost host;
    host.list_profiles_json = [this] {
      ++list_calls_;
      return profiles_json_;
    };
    host.post_from_any_thread = [this](DataCoreTask task, void* context) {
      const bool posted = shell_.PostTaskFromAnyThread(task, context);
      std::lock_guard<std::mutex> lock(post_mutex_);
      posted_.notify_all();
      return posted;
    };
    host.backend = "staging";
    return host;
  }

  std::shared_ptr<DataCoreMount> OpenOnThisThread() {
    return OpenOnThisThread(Account());
  }
  std::shared_ptr<DataCoreMount> OpenOnThisThread(DataCoreAccount account) {
    DataCoreMount::Options options;
    options.api = &core_;
    options.account = std::move(account);
    options.host = Host();
    options.registry = &registry_;
    options.start_thread = false;
    std::string why;
    return DataCoreMount::Open(std::move(options), &why);
  }

  // Pumps on this thread until the scripted core has nothing more.
  static void PumpWhileEvents(DataCoreMount& mount, ScriptedCore& core) {
    for (int i = 0; i < 100; ++i) {
      const int before = core.empty_polls();
      if (!mount.PumpStep() || core.empty_polls() != before) {
        return;
      }
    }
  }

  // The "UI thread" runs what was posted, then pumps what that caused,
  // until both are quiet.
  void Settle(DataCoreMount& mount) {
    for (int i = 0; i < 20; ++i) {
      PumpWhileEvents(mount, core_);
      if (shell_.AnyThreadTaskCount() == 0) {
        return;
      }
      shell_.RunAnyThreadTasks();
    }
  }

  // Ends |mount| on this thread: close, pump to its end, join, release.
  void EndOnThisThread(DataCoreMount& mount) {
    mount.Release();
    while (mount.PumpStep()) {
    }
    mount.Join();
    shell_.RunAnyThreadTasks();
  }

  // Waits (test bound) until a task was posted from any thread.
  bool WaitForPostedTask() {
    std::unique_lock<std::mutex> lock(post_mutex_);
    return posted_.wait_for(lock, kTestBound,
                            [&] { return shell_.AnyThreadTaskCount() > 0; });
  }

  std::mutex post_mutex_;
  std::condition_variable posted_;
  fs::path root_;
  ScriptedCore core_;
  FakeShellHost shell_;
  MountRegistry registry_;
  std::string profiles_json_ =
      R"([{"id":"Default","name":"Person 1","loaded":true}])";
  size_t settings_rows_ = 0;
  int list_calls_ = 0;
  // The answers to the read model's reads by family; a family
  // not here lists nothing. Under |answers_mutex_|: the pump thread asks.
  std::mutex answers_mutex_;
  std::map<host_v1::Family, host_v1::Completed> reads_;
};

// --- The mount over a scripted core ---

TEST_F(DataCoreMountTest, AnEmptyAccountIsInitializedOnceAfterReady) {
  core_.Queue(Ready("SSSSSSSSSSSSSSSS"));
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  const std::vector<host_v1::Submission> submissions = core_.Submissions();
  ASSERT_EQ(2u, submissions.size());
  // First the SETTINGS read (a store without first rows lists nothing),
  // then InitializeAccount with the store of MountReady.
  EXPECT_EQ(host_v1::Family::kSettings, ReadFamily(submissions[0]));
  const host_v1::InitializeAccount* init = FirstRowsOf(submissions[1]);
  ASSERT_NE(nullptr, init);
  const host_v1::ExecuteCommand& execute =
      std::get<host_v1::Submission::kExecute>(submissions[1].work);
  EXPECT_EQ("SSSSSSSSSSSSSSSS", execute.store);
  EXPECT_EQ(16u, execute.operation.size());
  EXPECT_FALSE(execute.expected_revision.has_value());
  EXPECT_EQ(
      (std::vector<host_v1::NativeProfile>{{"Default", "Person 1", false}}),
      init->profiles);
  EXPECT_EQ("Default", init->owner);
  EXPECT_EQ("Bookmarks", init->root_title);
  EXPECT_EQ(11u, init->preferences.size());
  // Another observe_profiles later: answered, not initialized again.
  core_.Queue(ObserveProfiles(2));
  Settle(*mount);
  EXPECT_EQ(1u, CountFirstRows(core_.Submissions()));
  EXPECT_EQ(2u, core_.Answers().size());
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, AnInitializedAccountIsNotInitializedAgain) {
  settings_rows_ = 11;
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  testing::internal::CaptureStderr();
  Settle(*mount);
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(0u, CountFirstRows(core_.Submissions()));
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: the account is initialized"));
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, WithoutAReadableListTheAccountWaitsForOne) {
  profiles_json_ = "";
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  // "A failed enumeration is not an empty list: the host does not submit
  // then" (phi_host.proto InitializeAccount); the answer is unavailable.
  EXPECT_EQ(0u, CountFirstRows(core_.Submissions()));
  ASSERT_EQ(1u, core_.Answers().size());
  EXPECT_EQ(
      host_v1::NativeProfileList::kUnavailable,
      std::get<host_v1::EffectCompletion::kProfiles>(core_.Answers()[0].result)
          .kind.index());
  // The core asks again (about ten seconds later, AccountSession.swift:
  // 86-89); now the list is there.
  profiles_json_ = R"([{"id":"Default","name":"Person 1"}])";
  core_.Queue(ObserveProfiles(2));
  Settle(*mount);
  EXPECT_EQ(1u, CountFirstRows(core_.Submissions()));
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, EachObserveProfilesIsAnsweredOnceWithItsToken) {
  core_.Queue(ObserveProfiles(5));
  core_.Queue(ObserveProfiles(6));
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  Settle(*mount);
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(2u, answers.size());
  EXPECT_EQ(5u, answers[0].token.value_or(host_v1::EffectToken()).serial);
  EXPECT_EQ(6u, answers[1].token.value_or(host_v1::EffectToken()).serial);
  // The list is read fresh from the framework for each.
  EXPECT_EQ(2, list_calls_);
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, TheRequestIsTheAccountsIdentityAndDirectory) {
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  ASSERT_TRUE(core_.last_request.has_value());
  const host_v1::OpenRequest request =
      core_.last_request.value_or(host_v1::OpenRequest());
  EXPECT_EQ("guest", request.backend_identity);
  EXPECT_EQ((root_ / "dataCore").string(), request.control_directory);
  // The host makes the directory before open (DC locking.rs:45-48).
  EXPECT_TRUE(fs::is_directory(root_ / "dataCore"));
  EndOnThisThread(*mount);
}

// --- The hand-over to the UI thread ---

TEST_F(DataCoreMountTest, PumpedEventsAreHandledOnTheUiThreadInOrder) {
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  PumpWhileEvents(*mount, core_);
  // Nothing of the client ran on the pump: no read, no answer yet.
  EXPECT_TRUE(core_.Submissions().empty());
  EXPECT_TRUE(core_.Answers().empty());
  EXPECT_EQ(0, list_calls_);
  ASSERT_EQ(1u, shell_.AnyThreadTaskCount());
  shell_.RunAnyThreadTasks();
  // Ready first (its SETTINGS read), then the effect's answer.
  EXPECT_EQ(1u, core_.Submissions().size());
  EXPECT_EQ(1u, core_.Answers().size());
  EXPECT_EQ(1, list_calls_);
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, OneDrainIsPendingHoweverManyEventsArrive) {
  for (uint64_t ticket = 100; ticket < 110; ++ticket) {
    core_.Queue(CompletedBytes(Changed(ticket)));
  }
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  PumpWhileEvents(*mount, core_);
  EXPECT_EQ(1, shell_.AnyThreadPostCalls());
  shell_.RunAnyThreadTasks();
  // After a drain ran, the next event posts again.
  core_.Queue(CompletedBytes(Changed(200)));
  PumpWhileEvents(*mount, core_);
  EXPECT_EQ(2, shell_.AnyThreadPostCalls());
  EndOnThisThread(*mount);
}

// Once its source is gone the mount no longer reaches the client (whose
// delegate may be gone too): what it was asked and what it is asked after
// is answered "unavailable" at once (the kernel's EffectReply may be
// answered from any thread), so that the close never waits on a UI thread
// that is itself waiting for that close.
const decltype(host_v1::NativeProfileList::kind)& ProfileAnswerKind(
    const host_v1::EffectCompletion& completion) {
  return std::get<host_v1::EffectCompletion::kProfiles>(completion.result).kind;
}

TEST_F(DataCoreMountTest, AReleasedMountAnswersWithoutTheClient) {
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  PumpWhileEvents(*mount, core_);
  ASSERT_EQ(1u, shell_.AnyThreadTaskCount());
  // The source goes before the drain runs: the queued effect is answered
  // at the release, without the profile list. (The next one is scripted
  // now, so that it comes before the close's Closed.)
  core_.Queue(ObserveProfiles(2));
  mount->Release();
  ASSERT_EQ(1u, core_.Answers().size());
  EXPECT_EQ(host_v1::NativeProfileList::kUnavailable,
            ProfileAnswerKind(core_.Answers()[0]).index());
  // One that arrives while it closes is answered on the pump, and nothing
  // is posted for it.
  while (mount->PumpStep()) {
  }
  mount->Join();
  ASSERT_EQ(2u, core_.Answers().size());
  EXPECT_EQ(2u,
            core_.Answers()[1].token.value_or(host_v1::EffectToken()).serial);
  EXPECT_EQ(host_v1::NativeProfileList::kUnavailable,
            ProfileAnswerKind(core_.Answers()[1]).index());
  EXPECT_EQ(1, shell_.AnyThreadPostCalls());
  EXPECT_EQ(0u, registry_.size());
  mount.reset();
  shell_.RunAnyThreadTasks();
  EXPECT_EQ(2u, core_.Answers().size());
  EXPECT_EQ(0, list_calls_);
}

TEST_F(DataCoreMountTest, ARefusedPostKeepsTheItemsAndLeaksNothing) {
  shell_.SetAnyThreadPostResult(false);
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  PumpWhileEvents(*mount, core_);
  // Each item tried to post (none was pending), none was accepted.
  EXPECT_EQ(2, shell_.AnyThreadPostCalls());
  EXPECT_EQ(0u, shell_.AnyThreadTaskCount());
  EXPECT_TRUE(core_.Answers().empty());
  // The pump goes on to the end; the items go with the mount (--sanitize).
  mount->Release();
  while (mount->PumpStep()) {
  }
  mount->Join();
  EXPECT_EQ(0u, registry_.size());
}

// --- observe_profile and delete_profile ---
//
// The contract: phi_host.proto ObserveProfile / ProfileObserved /
// ProfilePresent and DeleteProfile / ProfileDeleted (no receipt: lookup and
// observe are answered from the framework's list). The incarnation was
// Sha256 of a fixed prefix and the basename; it is now the record's value
// (profile_record.h, Mac's DataCoreProfileRecord.swift), so these tests
// take the expected value from that record instead of ProfileIncarnation,
// and the record's tests below add the defect.

template <size_t Index, class Member>
std::string ProfileEffect(uint64_t serial, Member member) {
  host_v1::Effect effect;
  host_v1::EffectToken token;
  token.mount = 1;
  token.serial = serial;
  effect.token = token;
  effect.kind.emplace<Index>(std::move(member));
  return EventBytes<Event::kEffect>(effect);
}

std::string ObserveProfileEffect(uint64_t serial, const std::string& profile) {
  host_v1::ObserveProfile observe;
  observe.profile = profile;
  return ProfileEffect<host_v1::Effect::kObserveProfile>(serial, observe);
}

std::string DeleteProfileEffect(uint64_t serial,
                                const std::string& profile,
                                const std::string& incarnation,
                                bool lookup) {
  host_v1::DeleteProfile effect;
  effect.operation = std::string(16, '\x05');
  effect.profile = profile;
  effect.incarnation = incarnation;
  effect.lookup = lookup;
  return ProfileEffect<host_v1::Effect::kDeleteProfile>(serial, effect);
}

constexpr char kWithWork[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Profile 1","name":"Work","loaded":false}])";
constexpr char kDefaultOnly[] =
    R"([{"id":"Default","name":"Person 1","loaded":true}])";

class DataCoreProfileEffectTest : public DataCoreMountTest {
 protected:
  void SetUp() override {
    DataCoreMountTest::SetUp();
    profiles_json_ = kWithWork;
    settings_rows_ = 11;
    // The user data directory with the listed profiles' directories (the
    // record reads their identity).
    fs::create_directories(UserDataDir() / "Phi");
    fs::create_directories(UserDataDir() / "Default");
    fs::create_directories(UserDataDir() / "Profile 1");
  }

  fs::path UserDataDir() const { return root_ / "udd"; }
  fs::path RecordFile() const {
    return UserDataDir() / "Phi" / ProfileRecord::kFileName;
  }
  // The incarnation the record holds (or mints and writes) for |basename|:
  // what a mount opened later answers.
  std::string Recorded(const std::string& basename) {
    ProfileRecord::Options options;
    options.path = RecordFile().string();
    options.profiles_dir = UserDataDir().string();
    ProfileRecord record(options);
    return record.Incarnation(basename).value_or(std::string());
  }

  DataCoreHost Host() {
    DataCoreHost host = DataCoreMountTest::Host();
    if (with_user_data_dir_) {
      host.user_data_dir = UserDataDir().string();
    }
    if (with_delete_) {
      host.delete_native_profile = [this](const std::string& id) {
        deleted_.push_back(id);
        if (after_delete_) {
          profiles_json_ = *after_delete_;
        }
      };
    }
    // The native creation (the delegate's queue) and the
    // mount's account against the app's.
    host.create_native_profile =
        [this](const std::string& name,
               std::function<void(const std::string&)> done) {
          creates_.push_back(name);
          if (on_create_) {
            on_create_(name);
          }
          create_done_ = std::move(done);
        };
    host.is_current_account = [this] { return current_; };
    return host;
  }
  std::shared_ptr<DataCoreMount> Open() {
    DataCoreMount::Options options;
    options.api = &core_;
    options.account = Account();
    options.host = Host();
    options.registry = &registry_;
    options.start_thread = false;
    std::string why;
    return DataCoreMount::Open(std::move(options), &why);
  }

  // The one answer after |effect| was queued behind Ready, pumped and
  // handled on the "UI thread".
  // A test may call it more than once (one mount after the other); each
  // call adds one answer.
  host_v1::EffectCompletion AnswerTo(const std::string& effect) {
    const size_t answered = core_.Answers().size();
    const size_t deleted = deleted_.size();
    core_.Queue(Ready());
    core_.Queue(effect);
    std::shared_ptr<DataCoreMount> mount = Open();
    EXPECT_NE(nullptr, mount);
    if (!mount) {
      return {};
    }
    PumpWhileEvents(*mount, core_);
    // Nothing of the client runs on the pump thread (effects.h: a handler
    // must not block).
    EXPECT_EQ(answered, core_.Answers().size());
    EXPECT_EQ(deleted, deleted_.size());
    Settle(*mount);
    const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
    EndOnThisThread(*mount);
    EXPECT_EQ(answered + 1, answers.size());
    if (answers.size() != answered + 1) {
      return {};
    }
    EXPECT_EQ(7u, answers.back().token.value_or(host_v1::EffectToken()).serial);
    return answers.back();
  }

  host_v1::ProfileDeletionOutcome DeletionAnswer(const std::string& effect) {
    const host_v1::EffectCompletion answer = AnswerTo(effect);
    const host_v1::ProfileDeleted* deleted =
        std::get_if<host_v1::EffectCompletion::kProfileDeleted>(&answer.result);
    EXPECT_NE(nullptr, deleted);
    return deleted ? deleted->outcome
                   : host_v1::ProfileDeletionOutcome::kUnspecified;
  }

  bool with_delete_ = true;
  bool with_user_data_dir_ = true;
  // The names the framework was asked to create, the answer of the
  // last one (called by the test), a hook at the call, and the account.
  std::vector<std::string> creates_;
  std::function<void(const std::string&)> create_done_;
  std::function<void(const std::string&)> on_create_;
  bool current_ = true;
  std::optional<std::string> after_delete_;
  std::vector<std::string> deleted_;
};

TEST_F(DataCoreProfileEffectTest, AListedProfileIsPresentWithItsIncarnation) {
  const host_v1::EffectCompletion answer =
      AnswerTo(ObserveProfileEffect(7, "Profile 1"));
  const host_v1::ProfileObserved* observed =
      std::get_if<host_v1::EffectCompletion::kProfileObserved>(&answer.result);
  ASSERT_NE(nullptr, observed);
  const host_v1::ProfilePresent* present =
      std::get_if<host_v1::ProfileObserved::kPresent>(&observed->kind);
  ASSERT_NE(nullptr, present);
  EXPECT_EQ("Profile 1", present->profile);
  // "32 bytes that name this one physical Profile" (ProfilePresent).
  EXPECT_EQ(32u, present->incarnation.size());
  // The value the record kept (was ProfileIncarnation).
  EXPECT_EQ(Recorded("Profile 1"), present->incarnation);
  // Linux imports nothing into an account and has no agent profile (a
  // small choice).
  EXPECT_FALSE(present->importing);
  EXPECT_FALSE(present->agent);
  // The list is read fresh for it.
  EXPECT_GE(list_calls_, 1);
}

// A profile the record never saw cannot be proved absent (ProfileObserved:
// "A Profile that the host cannot find is no such answer"); one it saw is
// absent by its proof (below).
TEST_F(DataCoreProfileEffectTest, AProfileNotListedIsUnavailable) {
  const host_v1::EffectCompletion answer =
      AnswerTo(ObserveProfileEffect(7, "Profile 9"));
  const host_v1::ProfileObserved* observed =
      std::get_if<host_v1::EffectCompletion::kProfileObserved>(&answer.result);
  ASSERT_NE(nullptr, observed);
  EXPECT_EQ(host_v1::ProfileObserved::kUnavailable, observed->kind.index());
}

TEST_F(DataCoreProfileEffectTest, AnUnreadableListIsUnavailable) {
  profiles_json_ = "";
  const host_v1::EffectCompletion answer =
      AnswerTo(ObserveProfileEffect(7, "Profile 1"));
  const host_v1::ProfileObserved* observed =
      std::get_if<host_v1::EffectCompletion::kProfileObserved>(&answer.result);
  ASSERT_NE(nullptr, observed);
  EXPECT_EQ(host_v1::ProfileObserved::kUnavailable, observed->kind.index());
}

// "Delete the native Profile, and only while it is the physical Profile
// that `incarnation` names" (DeleteProfile).
TEST_F(DataCoreProfileEffectTest, AnotherIncarnationDeletesNothing) {
  after_delete_ = kDefaultOnly;
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
            DeletionAnswer(DeleteProfileEffect(
                7, "Profile 1", std::string(32, '\x01'), false)));
  EXPECT_TRUE(deleted_.empty());
}

TEST_F(DataCoreProfileEffectTest, ADeletionThatTookIsDeleted) {
  after_delete_ = kDefaultOnly;
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kDeleted,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               Recorded("Profile 1"), false)));
  EXPECT_EQ(std::vector<std::string>{"Profile 1"}, deleted_);
}

// The framework did not take it (still listed, client_delegate.cc's own
// check): nothing is scheduled, so it will not be deleted later.
TEST_F(DataCoreProfileEffectTest, ADeletionThatDidNotTakeIsNotDeleted) {
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               Recorded("Profile 1"), false)));
  EXPECT_EQ(std::vector<std::string>{"Profile 1"}, deleted_);
}

TEST_F(DataCoreProfileEffectTest, AnUnreadableListAfterTheCallIsUnknown) {
  after_delete_ = "";
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kUnknown,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               Recorded("Profile 1"), false)));
  EXPECT_EQ(std::vector<std::string>{"Profile 1"}, deleted_);
}

TEST_F(DataCoreProfileEffectTest, WithoutTheHostFunctionADeletionIsUnknown) {
  with_delete_ = false;
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kUnknown,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               Recorded("Profile 1"), false)));
}

// "With `lookup` the host deletes nothing and says what this deletion did"
// (DeleteProfile); answered from the list.
TEST_F(DataCoreProfileEffectTest, ALookupOfAListedProfileIsNotDeleted) {
  after_delete_ = kDefaultOnly;
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               Recorded("Profile 1"), true)));
  EXPECT_TRUE(deleted_.empty());
}

TEST_F(DataCoreProfileEffectTest, ALookupOfAProfileGoneIsDeleted) {
  profiles_json_ = kDefaultOnly;
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kDeleted,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               Recorded("Profile 1"), true)));
  EXPECT_TRUE(deleted_.empty());
}

TEST_F(DataCoreProfileEffectTest, ALookupWithAnUnreadableListIsUnknown) {
  profiles_json_ = "";
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kUnknown,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               Recorded("Profile 1"), true)));
  EXPECT_TRUE(deleted_.empty());
}

// A mount whose source is gone answers both with the declined form where
// they arrive and asks the client nothing (effects.cc Declined:
// observe_profile unavailable, delete_profile UNKNOWN).
TEST_F(DataCoreProfileEffectTest, AReleasedMountDeclinesThemWithoutTheClient) {
  core_.Queue(ObserveProfileEffect(1, "Profile 1"));
  core_.Queue(
      DeleteProfileEffect(2, "Profile 1", Recorded("Profile 1"), false));
  std::shared_ptr<DataCoreMount> mount = Open();
  ASSERT_NE(nullptr, mount);
  PumpWhileEvents(*mount, core_);
  core_.Queue(
      DeleteProfileEffect(3, "Profile 1", Recorded("Profile 1"), false));
  mount->Release();
  while (mount->PumpStep()) {
  }
  mount->Join();
  shell_.RunAnyThreadTasks();
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(3u, answers.size());
  EXPECT_EQ(
      host_v1::ProfileObserved::kUnavailable,
      std::get<host_v1::EffectCompletion::kProfileObserved>(answers[0].result)
          .kind.index());
  for (size_t i = 1; i < 3; ++i) {
    EXPECT_EQ(i + 1, answers[i].token.value_or(host_v1::EffectToken()).serial);
    EXPECT_EQ(
        host_v1::ProfileDeletionOutcome::kUnknown,
        std::get<host_v1::EffectCompletion::kProfileDeleted>(answers[i].result)
            .outcome);
  }
  EXPECT_TRUE(deleted_.empty());
  EXPECT_EQ(0, list_calls_);
}

// --- The incarnation from the record ---

std::string Hex(const std::string& bytes) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string hex;
  for (const char c : bytes) {
    hex.push_back(kDigits[static_cast<unsigned char>(c) >> 4]);
    hex.push_back(kDigits[static_cast<unsigned char>(c) & 15]);
  }
  return hex;
}

host_v1::ProfilePresent PresentIn(const host_v1::EffectCompletion& answer) {
  const host_v1::ProfileObserved* observed =
      std::get_if<host_v1::EffectCompletion::kProfileObserved>(&answer.result);
  const host_v1::ProfilePresent* present =
      observed
          ? std::get_if<host_v1::ProfileObserved::kPresent>(&observed->kind)
          : nullptr;
  EXPECT_NE(nullptr, present);
  return present ? *present : host_v1::ProfilePresent();
}

// THE defect: a profile deleted and made again under the same basename is
// another physical profile, so its incarnation differs (the basename hash
// gave both the same), and a deletion bound to the first does not delete
// the second (DeleteProfile: "only while it is the physical Profile that
// `incarnation` names"; Mac DataCoreProfiles.swift:474-477).
TEST_F(DataCoreProfileEffectTest, AProfileMadeAgainIsAnotherIncarnation) {
  const std::string first =
      PresentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation;
  ASSERT_EQ(32u, first.size());
  fs::remove_all(UserDataDir() / "Profile 1");
  fs::create_directories(UserDataDir() / "Profile 1");
  const std::string second =
      PresentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation;
  ASSERT_EQ(32u, second.size());
  EXPECT_NE(first, second);
  after_delete_ = kDefaultOnly;
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1", first, false)));
  EXPECT_TRUE(deleted_.empty());
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kDeleted,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1", second, false)));
  EXPECT_EQ(std::vector<std::string>{"Profile 1"}, deleted_);
}

// Rule 1: the same after a restart (each AnswerTo is a mount of its own).
TEST_F(DataCoreProfileEffectTest, TheIncarnationIsTheSameInTheNextMount) {
  const std::string first =
      PresentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation;
  EXPECT_EQ(
      first,
      PresentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation);
}

// A deletion that took marks the physical profile gone in the record (Mac
// DataCoreProfiles.swift:484-485).
TEST_F(DataCoreProfileEffectTest, ADeletionThatTookMarksTheProfileGone) {
  const std::string incarnation = Recorded("Profile 1");
  after_delete_ = kDefaultOnly;
  EXPECT_EQ(
      host_v1::ProfileDeletionOutcome::kDeleted,
      DeletionAnswer(DeleteProfileEffect(7, "Profile 1", incarnation, false)));
  ProfileRecord::Options options;
  options.path = RecordFile().string();
  options.profiles_dir = UserDataDir().string();
  ProfileRecord record(options);
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      record.Read();
  ASSERT_TRUE(profiles.has_value());
  ASSERT_EQ(1u, ValueOf(profiles).size());
  EXPECT_TRUE(ValueOf(profiles)[0].gone);
  // Its lookup still finds what this deletion did.
  EXPECT_EQ(
      host_v1::ProfileDeletionOutcome::kDeleted,
      DeletionAnswer(DeleteProfileEffect(7, "Profile 1", incarnation, true)));
}

// A deletion that is no lookup of a profile the framework no longer lists
// deletes nothing and did not delete it, even with the value the record
// kept (Mac DataCoreProfiles.swift:473, "guard profiles.contains ... else
// refuse"): DELETED says "This deletion deleted the Profile" (phi_host.proto
// ProfileDeletionOutcome), and a deletion that ran before is asked again
// with `lookup`.
TEST_F(DataCoreProfileEffectTest, ANewDeletionOfAProfileNotListedIsNotDeleted) {
  const std::string incarnation = Recorded("Profile 1");
  profiles_json_ = kDefaultOnly;
  EXPECT_EQ(
      host_v1::ProfileDeletionOutcome::kNotDeleted,
      DeletionAnswer(DeleteProfileEffect(7, "Profile 1", incarnation, false)));
  EXPECT_TRUE(deleted_.empty());
}

// An incarnation the record never gave for a profile that is not listed
// names no physical profile of this host: not deleted, and nothing is
// asked of the framework.
TEST_F(DataCoreProfileEffectTest,
       AnUnknownIncarnationOfAProfileGoneIsNotDeleted) {
  profiles_json_ = kDefaultOnly;
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
            DeletionAnswer(DeleteProfileEffect(
                7, "Profile 1", std::string(32, '\x01'), false)));
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
            DeletionAnswer(DeleteProfileEffect(7, "Profile 1",
                                               std::string(32, '\x01'), true)));
  EXPECT_TRUE(deleted_.empty());
}

// The record cannot tell (no user data directory, or a file that cannot be
// read): observe_profile is unavailable and delete_profile UNKNOWN, the
// forms that settle nothing (Mac DataCoreProfiles.swift:247-269, 487-488).
TEST_F(DataCoreProfileEffectTest, WithoutTheRecordNothingIsSettled) {
  with_user_data_dir_ = false;
  EXPECT_EQ(host_v1::ProfileObserved::kUnavailable,
            std::get<host_v1::EffectCompletion::kProfileObserved>(
                AnswerTo(ObserveProfileEffect(7, "Profile 1")).result)
                .kind.index());
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kUnknown,
            DeletionAnswer(DeleteProfileEffect(
                7, "Profile 1", std::string(32, '\x01'), false)));
  EXPECT_TRUE(deleted_.empty());
}

TEST_F(DataCoreProfileEffectTest,
       AnUnreadableRecordSettlesNothingAndSaysSoOnce) {
  const std::string garbage = "{\"secret-looking\":";
  {
    std::ofstream out(RecordFile(), std::ios::binary);
    out << garbage;
  }
  testing::internal::CaptureStderr();
  core_.Queue(Ready());
  core_.Queue(ObserveProfileEffect(7, "Profile 1"));
  core_.Queue(
      DeleteProfileEffect(8, "Profile 1", std::string(32, '\x01'), false));
  std::shared_ptr<DataCoreMount> mount = Open();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  EndOnThisThread(*mount);
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_EQ(2u, answers.size());
  EXPECT_EQ(
      host_v1::ProfileObserved::kUnavailable,
      std::get<host_v1::EffectCompletion::kProfileObserved>(answers[0].result)
          .kind.index());
  EXPECT_EQ(
      host_v1::ProfileDeletionOutcome::kUnknown,
      std::get<host_v1::EffectCompletion::kProfileDeleted>(answers[1].result)
          .outcome);
  EXPECT_TRUE(deleted_.empty());
  // The file is left as it is.
  std::ifstream in(RecordFile(), std::ios::binary);
  EXPECT_EQ(garbage, std::string(std::istreambuf_iterator<char>(in),
                                 std::istreambuf_iterator<char>()));
  // One line, by the file's basename; no contents and no directory.
  const std::string line = "native profile record cannot be read";
  const size_t at = log.find(line);
  EXPECT_NE(std::string::npos, at) << log;
  EXPECT_EQ(std::string::npos, log.find(line, at + 1)) << log;
  EXPECT_EQ(std::string::npos, log.find("secret-looking")) << log;
  EXPECT_EQ(std::string::npos, log.find(root_.string())) << log;
}

// No log line holds an incarnation or a path with the directory: minting and
// answering write nothing to the log.
TEST_F(DataCoreProfileEffectTest, AnsweringFromTheRecordLogsNoValueOrPath) {
  testing::internal::CaptureStderr();
  const std::string incarnation =
      PresentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation;
  after_delete_ = kDefaultOnly;
  DeletionAnswer(DeleteProfileEffect(7, "Profile 1", incarnation, false));
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find(incarnation)) << log;
  EXPECT_EQ(std::string::npos, log.find(Hex(incarnation))) << log;
  EXPECT_EQ(std::string::npos, log.find(UserDataDir().string())) << log;
}

// --- Answers as Mac gives them ---

std::string FileText(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

// Mac: "The default Profile is never deleted, whatever is asked"
// (phibrowser-mac integration/phi-data-core 84ad0715, Sources/DataCore/
// DataCoreProfiles.swift:468-469): refused before the list, the record or
// the framework is consulted, with the right incarnation, as a lookup, and
// with another incarnation alike.
TEST_F(DataCoreProfileEffectTest, TheDefaultProfileIsNeverDeleted) {
  const std::string incarnation = Recorded(kDefaultProfileId);
  ASSERT_EQ(32u, incarnation.size());
  const std::string record = FileText(RecordFile());
  after_delete_ = R"([{"id":"Profile 1","name":"Work","loaded":false}])";
  for (const auto& [value, lookup] : std::vector<std::pair<std::string, bool>>{
           {incarnation, false},
           {incarnation, true},
           {std::string(32, '\x01'), false}}) {
    list_calls_ = 0;
    EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
              DeletionAnswer(
                  DeleteProfileEffect(7, kDefaultProfileId, value, lookup)))
        << lookup;
    EXPECT_EQ(0, list_calls_) << lookup;
  }
  EXPECT_TRUE(deleted_.empty());
  EXPECT_EQ(record, FileText(RecordFile()));
}

// Whatever the list says: an unreadable list is UNKNOWN for any other
// profile, but Default is refused before the list is read.
TEST_F(DataCoreProfileEffectTest, TheDefaultProfileIsRefusedWithoutTheList) {
  profiles_json_ = "";
  EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
            DeletionAnswer(DeleteProfileEffect(
                7, kDefaultProfileId, std::string(32, '\x01'), false)));
  EXPECT_TRUE(deleted_.empty());
  EXPECT_FALSE(fs::exists(RecordFile()));
}

// --- Absent by the record's proof ---
//
// Mac (84ad0715) DataCoreProfiles.swift:257-266: a profile the native list
// does not hold is absent only by the record's proof: the record kept an
// incarnation for that basename (DataCoreProfileRecord.swift:91-93 latest,
// gone or not), its live entry is marked gone (:141-149), and that
// incarnation is the proof; with no entry it is "not observed".

host_v1::ProfileObserved ObservedIn(const host_v1::EffectCompletion& answer) {
  const host_v1::ProfileObserved* observed =
      std::get_if<host_v1::EffectCompletion::kProfileObserved>(&answer.result);
  EXPECT_NE(nullptr, observed);
  return observed ? *observed : host_v1::ProfileObserved();
}

host_v1::ProfileAbsent AbsentIn(const host_v1::EffectCompletion& answer) {
  const host_v1::ProfileObserved observed = ObservedIn(answer);
  const host_v1::ProfileAbsent* absent =
      std::get_if<host_v1::ProfileObserved::kAbsent>(&observed.kind);
  EXPECT_NE(nullptr, absent);
  return absent ? *absent : host_v1::ProfileAbsent();
}

// Mac DataCoreProfiles.swift:257-266.
TEST_F(DataCoreProfileEffectTest, AProfileGoneFromTheListIsAbsentByTheRecord) {
  const std::string incarnation = Recorded("Profile 1");
  ASSERT_EQ(32u, incarnation.size());
  profiles_json_ = kDefaultOnly;
  const host_v1::ProfileAbsent absent =
      AbsentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1")));
  EXPECT_EQ("Profile 1", absent.profile);
  EXPECT_EQ(incarnation, absent.incarnation);
  // The entry is marked gone (Mac :262, DataCoreProfileRecord.swift:141-149).
  ProfileRecord::Options options;
  options.path = RecordFile().string();
  options.profiles_dir = UserDataDir().string();
  ProfileRecord record(options);
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      record.Read();
  ASSERT_TRUE(profiles.has_value());
  ASSERT_EQ(1u, ValueOf(profiles).size());
  EXPECT_EQ("Profile 1", ValueOf(profiles)[0].basename);
  EXPECT_TRUE(ValueOf(profiles)[0].gone);
  // Nothing was asked of the framework.
  EXPECT_TRUE(deleted_.empty());
}

// Mac :263-264 ("guard let proof else { return effect.profileNotObserved() }"):
// no entry, no proof. The record file is not made for it either.
TEST_F(DataCoreProfileEffectTest, AProfileNeverRecordedIsUnavailable) {
  profiles_json_ = kDefaultOnly;
  EXPECT_EQ(
      host_v1::ProfileObserved::kUnavailable,
      ObservedIn(AnswerTo(ObserveProfileEffect(7, "Profile 9"))).kind.index());
  EXPECT_FALSE(fs::exists(RecordFile()));
}

// Mac :267-268 (a record that cannot be read answers "not observed"), and
// the file is left as it is.
TEST_F(DataCoreProfileEffectTest, AnUnreadableRecordProvesNoAbsence) {
  const std::string garbage = "{\"profiles\":";
  {
    std::ofstream out(RecordFile(), std::ios::binary);
    out << garbage;
  }
  profiles_json_ = kDefaultOnly;
  EXPECT_EQ(
      host_v1::ProfileObserved::kUnavailable,
      ObservedIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).kind.index());
  EXPECT_EQ(garbage, FileText(RecordFile()));
}

// Mac :267-268 with :201-210 (a change that cannot be written throws): the
// mark of gone cannot be written, so there is no proof.
TEST_F(DataCoreProfileEffectTest, AGoneMarkThatCannotBeWrittenProvesNothing) {
  const std::string incarnation = Recorded("Profile 1");
  ASSERT_EQ(32u, incarnation.size());
  const std::string before = FileText(RecordFile());
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root writes into a read-only directory";
  }
  profiles_json_ = kDefaultOnly;
  fs::permissions(UserDataDir() / "Phi",
                  fs::perms::owner_read | fs::perms::owner_exec);
  const host_v1::EffectCompletion answer =
      AnswerTo(ObserveProfileEffect(7, "Profile 1"));
  fs::permissions(UserDataDir() / "Phi", fs::perms::owner_all);
  EXPECT_EQ(host_v1::ProfileObserved::kUnavailable,
            ObservedIn(answer).kind.index());
  EXPECT_EQ(before, FileText(RecordFile()));
}

// After a deletion this client made the entry is gone already; the record
// still proves it (Mac latest(), DataCoreProfileRecord.swift:91-93).
TEST_F(DataCoreProfileEffectTest, AProfileThisClientDeletedStaysAbsent) {
  const std::string incarnation = Recorded("Profile 1");
  after_delete_ = kDefaultOnly;
  ASSERT_EQ(
      host_v1::ProfileDeletionOutcome::kDeleted,
      DeletionAnswer(DeleteProfileEffect(7, "Profile 1", incarnation, false)));
  for (int i = 0; i < 2; ++i) {
    const host_v1::ProfileAbsent absent =
        AbsentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1")));
    EXPECT_EQ(incarnation, absent.incarnation) << i;
  }
}

// A basename listed again names a new physical profile: present with a NEW
// incarnation, never the old proof (Mac resolve,
// DataCoreProfileRecord.swift:124-139, looks at entries not gone only).
TEST_F(DataCoreProfileEffectTest, AProfileMadeAgainIsPresentWithANewValue) {
  const std::string old_value = Recorded("Profile 1");
  profiles_json_ = kDefaultOnly;
  ASSERT_EQ(
      old_value,
      AbsentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation);
  // The framework lists it again (the same directory or a new one).
  profiles_json_ = kWithWork;
  const std::string new_value =
      PresentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation;
  EXPECT_EQ(32u, new_value.size());
  EXPECT_NE(old_value, new_value);
  // Gone once more: the proof is the new value.
  profiles_json_ = kDefaultOnly;
  EXPECT_EQ(
      new_value,
      AbsentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation);
}

// Mac's observeProfile has no case for Default (:247-269): Default not
// listed (it cannot happen in a running browser) is answered like any
// basename, absent by the record's proof. The deletion guard (Mac :468-469)
// still refuses its deletion whatever observe said.
TEST_F(DataCoreProfileEffectTest, DefaultNotListedIsAbsentButNeverDeleted) {
  const std::string incarnation = Recorded(kDefaultProfileId);
  profiles_json_ = R"([{"id":"Profile 1","name":"Work","loaded":false}])";
  EXPECT_EQ(incarnation,
            AbsentIn(AnswerTo(ObserveProfileEffect(7, kDefaultProfileId)))
                .incarnation);
  for (const bool lookup : {false, true}) {
    list_calls_ = 0;
    EXPECT_EQ(host_v1::ProfileDeletionOutcome::kNotDeleted,
              DeletionAnswer(DeleteProfileEffect(7, kDefaultProfileId,
                                                 incarnation, lookup)))
        << lookup;
    EXPECT_EQ(0, list_calls_) << lookup;
  }
  EXPECT_TRUE(deleted_.empty());
}

// --- check_profile_names, compare_profile_names and create_profile (Mac
// 84ad0715 DataCoreProfiles.swift; names by Linux's one rule; the creation
// works in the record) ---

std::string CheckNamesEffect(uint64_t serial,
                             std::vector<std::string> candidates,
                             std::vector<std::string> reserved,
                             const std::string& excluding) {
  host_v1::CheckProfileNames check;
  check.candidates = std::move(candidates);
  check.reserved = std::move(reserved);
  check.excluding = excluding;
  return ProfileEffect<host_v1::Effect::kCheckProfileNames>(serial, check);
}

std::string CompareNamesEffect(uint64_t serial,
                               const std::string& name,
                               std::vector<std::string> names) {
  host_v1::CompareProfileNames compare;
  compare.name = name;
  compare.names = std::move(names);
  return ProfileEffect<host_v1::Effect::kCompareProfileNames>(serial, compare);
}

// The creation every create test asks about unless it names another.
const std::string kCreation(16, '\x2a');

std::string CreateEffect(uint64_t serial,
                         const std::string& name,
                         bool lookup,
                         const std::string& creation = kCreation) {
  host_v1::CreateProfile create;
  create.creation = creation;
  create.name = name;
  create.lookup = lookup;
  return ProfileEffect<host_v1::Effect::kCreateProfile>(serial, create);
}

host_v1::ProfileNamesChecked CheckedIn(const host_v1::EffectCompletion& a) {
  const host_v1::ProfileNamesChecked* checked =
      std::get_if<host_v1::EffectCompletion::kProfileNames>(&a.result);
  EXPECT_NE(nullptr, checked);
  return checked ? *checked : host_v1::ProfileNamesChecked();
}

host_v1::ProfileNamesCompared ComparedIn(const host_v1::EffectCompletion& a) {
  const host_v1::ProfileNamesCompared* compared =
      std::get_if<host_v1::EffectCompletion::kProfileNamesCompared>(&a.result);
  EXPECT_NE(nullptr, compared);
  return compared ? *compared : host_v1::ProfileNamesCompared();
}

host_v1::ProfileCreation CreationIn(const host_v1::EffectCompletion& a) {
  const host_v1::ProfileCreation* creation =
      std::get_if<host_v1::EffectCompletion::kProfileCreation>(&a.result);
  EXPECT_NE(nullptr, creation);
  return creation ? *creation : host_v1::ProfileCreation();
}

std::vector<std::string> IdsOf(const std::vector<host_v1::NativeProfile>& l) {
  std::vector<std::string> ids;
  ids.reserve(l.size());
  for (const host_v1::NativeProfile& profile : l) {
    ids.push_back(profile.id);
  }
  return ids;
}

constexpr char kWithWorkAndNew[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Profile 1","name":"Work","loaded":false},)"
    R"({"id":"Profile 3","name":"Work 2","loaded":false}])";

class DataCoreProfileCreationTest : public DataCoreProfileEffectTest {
 protected:
  ProfileRecord::Options RecordOptions() const {
    ProfileRecord::Options options;
    options.path = RecordFile().string();
    options.profiles_dir = UserDataDir().string();
    return options;
  }
  // The creation's work as a fresh record reads it from the file.
  std::optional<ProfileRecord::Work> WorkOf(
      const std::string& creation = kCreation) {
    ProfileRecord record(RecordOptions());
    return record.FindWork(kStore, creation);
  }
  void PutWork(const ProfileRecord::Work& work) {
    ProfileRecord record(RecordOptions());
    ASSERT_TRUE(record.PutWork(work));
  }
  ProfileRecord::Work Work(std::optional<ProfileRecord::Work::Outcome> outcome,
                           std::optional<std::string> basename,
                           std::optional<std::string> incarnation) {
    ProfileRecord::Work work;
    work.store = kStore;
    work.operation = kCreation;
    work.name = "Work 2";
    work.run = "an earlier run";
    work.outcome = outcome;
    work.basename = std::move(basename);
    work.incarnation = std::move(incarnation);
    return work;
  }
  // The framework made "Profile 3": its directory and its row.
  void MakeProfile3() {
    fs::create_directories(UserDataDir() / "Profile 3");
    profiles_json_ = kWithWorkAndNew;
  }

  // A mount that took Ready and |effect|, handled on the "UI thread" and
  // still open (a held create's answer comes later).
  std::shared_ptr<DataCoreMount> OpenWith(const std::string& effect) {
    core_.Queue(Ready());
    core_.Queue(effect);
    std::shared_ptr<DataCoreMount> mount = Open();
    EXPECT_NE(nullptr, mount);
    if (mount) {
      Settle(*mount);
    }
    return mount;
  }
};

// Mac DataCoreProfiles.swift:219-235 (Linux: trimmed ASCII whitespace,
// ASCII case ignored): refused = empty after trimming, another
// listed Profile's name (not |excluding|'s), or a reserved name.
TEST_F(DataCoreProfileCreationTest, CheckNamesRefusesExactlyTheTakenOnes) {
  struct Row {
    std::string excluding;
    std::vector<std::string> refused;
  };
  const std::vector<std::string> candidates = {
      "", " \t", "work", "WORK ", "Person 1", " home ", "Fresh", "Work 2"};
  for (const Row& row :
       {Row{"", {"", " \t", "work", "WORK ", "Person 1", " home "}},
        Row{"Default", {"", " \t", "work", "WORK ", " home "}},
        Row{"Profile 1", {"", " \t", "Person 1", " home "}}}) {
    const host_v1::ProfileNamesChecked checked = CheckedIn(
        AnswerTo(CheckNamesEffect(7, candidates, {"Home"}, row.excluding)));
    const host_v1::ProfileNameAnswers* answers =
        std::get_if<host_v1::ProfileNamesChecked::kChecked>(&checked.kind);
    ASSERT_NE(nullptr, answers) << row.excluding;
    EXPECT_EQ(row.refused, answers->refused) << row.excluding;
    // "The complete native Profile list, as observe_profiles answers it".
    EXPECT_EQ((std::vector<std::string>{"Default", "Profile 1"}),
              IdsOf(answers->profiles))
        << row.excluding;
  }
  EXPECT_TRUE(creates_.empty());
}

TEST_F(DataCoreProfileCreationTest, CheckNamesWithoutAListIsUnavailable) {
  profiles_json_ = "";
  EXPECT_EQ(
      host_v1::ProfileNamesChecked::kUnavailable,
      CheckedIn(AnswerTo(CheckNamesEffect(7, {"Fresh"}, {}, ""))).kind.index());
}

// Mac :171-177: same = the names that are the request's name after
// trimming, ASCII case ignored; the host chooses nothing.
TEST_F(DataCoreProfileCreationTest, CompareNamesFindsTheSameOnes) {
  const host_v1::ProfileNamesCompared compared = ComparedIn(AnswerTo(
      CompareNamesEffect(7, "  Work ", {"work", "Work2", "WORK", " wOrK\n"})));
  const host_v1::ProfileNameComparison* comparison =
      std::get_if<host_v1::ProfileNamesCompared::kCompared>(&compared.kind);
  ASSERT_NE(nullptr, comparison);
  EXPECT_EQ((std::vector<std::string>{"work", "WORK", " wOrK\n"}),
            comparison->same);
  EXPECT_EQ((std::vector<std::string>{"Default", "Profile 1"}),
            IdsOf(comparison->profiles));
}

TEST_F(DataCoreProfileCreationTest, CompareNamesWithoutAListIsUnavailable) {
  profiles_json_ = "not json";
  EXPECT_EQ(host_v1::ProfileNamesCompared::kUnavailable,
            ComparedIn(AnswerTo(CompareNamesEffect(7, "Work", {"work"})))
                .kind.index());
}

// Mac :316-335: the intent is in the record BEFORE the framework
// is asked; the answer waits for the framework's; the basename and the
// outcome are written; one framework call.
TEST_F(DataCoreProfileCreationTest, ACreationMakesOneProfile) {
  std::optional<ProfileRecord::Work> at_call;
  on_create_ = [&](const std::string&) { at_call = WorkOf(); };
  std::shared_ptr<DataCoreMount> mount =
      OpenWith(CreateEffect(7, " Work 2 ", false));
  ASSERT_NE(nullptr, mount);
  EXPECT_EQ(std::vector<std::string>{"Work 2"}, creates_);
  ASSERT_TRUE(at_call.has_value());
  EXPECT_EQ(std::optional<std::string>("Work 2"), ValueOf(at_call).name);
  EXPECT_EQ(std::nullopt, ValueOf(at_call).basename);
  EXPECT_EQ(std::nullopt, ValueOf(at_call).outcome);
  EXPECT_FALSE(ValueOf(at_call).run.empty());
  // Held until the framework answers.
  EXPECT_TRUE(core_.Answers().empty());
  ASSERT_TRUE(create_done_);
  MakeProfile3();
  create_done_("Profile 3");
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(1u, answers.size());
  EXPECT_EQ(7u, answers[0].token.value_or(host_v1::EffectToken()).serial);
  const host_v1::ProfileCreation creation = CreationIn(answers[0]);
  const host_v1::ProfileCreated* created =
      std::get_if<host_v1::ProfileCreation::kCreated>(&creation.kind);
  ASSERT_NE(nullptr, created);
  EXPECT_EQ("Profile 3", created->profile);
  EXPECT_EQ(Recorded("Profile 3"), created->incarnation);
  const std::optional<ProfileRecord::Work> work = WorkOf();
  ASSERT_TRUE(work.has_value());
  EXPECT_EQ(std::optional<std::string>("Profile 3"), ValueOf(work).basename);
  EXPECT_EQ(std::optional<std::string>(created->incarnation),
            ValueOf(work).incarnation);
  EXPECT_EQ(ProfileRecord::Work::Outcome::kCreated, ValueOf(work).outcome);
  EXPECT_EQ(1u, creates_.size());
  EndOnThisThread(*mount);
}

// Mac :317-323: a name the creation refuses makes no Profile; the
// host chooses no other name; settled not created.
TEST_F(DataCoreProfileCreationTest, ARefusedNameIsNotCreated) {
  for (const std::string& name : {std::string(" \n"), std::string("wORK")}) {
    fs::remove(RecordFile());
    const host_v1::ProfileCreation creation =
        CreationIn(AnswerTo(CreateEffect(7, name, false)));
    EXPECT_EQ(host_v1::ProfileCreation::kNotCreated, creation.kind.index())
        << name;
    const std::optional<ProfileRecord::Work> work = WorkOf();
    ASSERT_TRUE(work.has_value()) << name;
    EXPECT_EQ(ProfileRecord::Work::Outcome::kNotCreated, ValueOf(work).outcome);
  }
  EXPECT_TRUE(creates_.empty());
}

// Mac :311-315: a lookup without a work never ran and will not:
// settled not created, so the creation itself later makes nothing.
TEST_F(DataCoreProfileCreationTest, ALookupWithoutAWorkSettlesNotCreated) {
  EXPECT_EQ(host_v1::ProfileCreation::kNotCreated,
            CreationIn(AnswerTo(CreateEffect(7, "Work 2", true))).kind.index());
  ASSERT_TRUE(WorkOf().has_value());
  EXPECT_EQ(ProfileRecord::Work::Outcome::kNotCreated,
            ValueOf(WorkOf()).outcome);
  EXPECT_EQ(
      host_v1::ProfileCreation::kNotCreated,
      CreationIn(AnswerTo(CreateEffect(7, "Work 2", false))).kind.index());
  EXPECT_TRUE(creates_.empty());
}

// Mac :342-376: what became of a creation the record holds.
TEST_F(DataCoreProfileCreationTest, ALookupAnswersFromTheRecord) {
  using Outcome = ProfileRecord::Work::Outcome;
  MakeProfile3();
  const std::string made = Recorded("Profile 3");
  const std::string other(32, '\x09');
  struct Row {
    const char* what;
    ProfileRecord::Work work;
    const char* list;
    size_t answer;
  };
  for (const Row& row : {
           Row{"settled not created", Work(Outcome::kNotCreated, {}, {}),
               kWithWorkAndNew, host_v1::ProfileCreation::kNotCreated},
           Row{"created, listed, same",
               Work(Outcome::kCreated, "Profile 3", made), kWithWorkAndNew,
               host_v1::ProfileCreation::kCreated},
           Row{"created, listed, another incarnation",
               Work(Outcome::kCreated, "Profile 3", other), kWithWorkAndNew,
               host_v1::ProfileCreation::kGone},
           Row{"intent without a basename", Work({}, {}, {}), kWithWorkAndNew,
               host_v1::ProfileCreation::kUnresolved},
           Row{"intent with a listed basename", Work({}, "Profile 3", {}),
               kWithWorkAndNew, host_v1::ProfileCreation::kCreated},
           Row{"intent with a basename not listed", Work({}, "Profile 3", {}),
               kWithWork, host_v1::ProfileCreation::kUnresolved},
       }) {
    PutWork(row.work);
    profiles_json_ = row.list;
    const host_v1::ProfileCreation creation =
        CreationIn(AnswerTo(CreateEffect(7, "Work 2", true)));
    EXPECT_EQ(row.answer, creation.kind.index()) << row.what;
    if (row.answer == host_v1::ProfileCreation::kCreated) {
      const host_v1::ProfileCreated& created =
          std::get<host_v1::ProfileCreation::kCreated>(creation.kind);
      EXPECT_EQ("Profile 3", created.profile) << row.what;
      EXPECT_EQ(made, created.incarnation) << row.what;
      // An intent is settled by the list (Mac :371-374).
      EXPECT_EQ(Outcome::kCreated, ValueOf(WorkOf()).outcome) << row.what;
      EXPECT_EQ(std::optional<std::string>(made), ValueOf(WorkOf()).incarnation)
          << row.what;
    }
    if (row.answer == host_v1::ProfileCreation::kGone) {
      EXPECT_EQ(
          other,
          std::get<host_v1::ProfileCreation::kGone>(creation.kind).incarnation)
          << row.what;
    }
  }
  EXPECT_TRUE(creates_.empty());
}

// The last row of Mac :356-360: created and no longer listed is
// gone, by the record's proof, and its physical profile is marked gone.
TEST_F(DataCoreProfileCreationTest, ACreatedProfileNoLongerListedIsGone) {
  MakeProfile3();
  const std::string made = Recorded("Profile 3");
  PutWork(Work(ProfileRecord::Work::Outcome::kCreated, "Profile 3", made));
  profiles_json_ = kWithWork;
  const host_v1::ProfileCreation creation =
      CreationIn(AnswerTo(CreateEffect(7, "Work 2", true)));
  const host_v1::ProfileCreated* gone =
      std::get_if<host_v1::ProfileCreation::kGone>(&creation.kind);
  ASSERT_NE(nullptr, gone);
  EXPECT_EQ("Profile 3", gone->profile);
  EXPECT_EQ(made, gone->incarnation);
  ProfileRecord record(RecordOptions());
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      record.Read();
  ASSERT_TRUE(profiles.has_value());
  bool marked = false;
  for (const ProfileRecord::Profile& profile : ValueOf(profiles)) {
    if (profile.basename == "Profile 3") {
      marked = profile.gone;
    }
  }
  EXPECT_TRUE(marked);
}

// Mac :325-327: not for a mount that is no longer the app's
// account: nothing is made and no intent is kept.
TEST_F(DataCoreProfileCreationTest, ACreationForAnotherAccountIsUnresolved) {
  current_ = false;
  EXPECT_EQ(
      host_v1::ProfileCreation::kUnresolved,
      CreationIn(AnswerTo(CreateEffect(7, "Work 2", false))).kind.index());
  EXPECT_EQ(std::nullopt, WorkOf());
  EXPECT_TRUE(creates_.empty());
}

// Mac :329-331: the framework made nothing.
TEST_F(DataCoreProfileCreationTest, AFailedFrameworkCreationIsNotCreated) {
  std::shared_ptr<DataCoreMount> mount =
      OpenWith(CreateEffect(7, "Work 2", false));
  ASSERT_NE(nullptr, mount);
  ASSERT_TRUE(create_done_);
  create_done_("");
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(1u, answers.size());
  EXPECT_EQ(host_v1::ProfileCreation::kNotCreated,
            CreationIn(answers[0]).kind.index());
  ASSERT_TRUE(WorkOf().has_value());
  EXPECT_EQ(ProfileRecord::Work::Outcome::kNotCreated,
            ValueOf(WorkOf()).outcome);
  EXPECT_EQ(std::nullopt, ValueOf(WorkOf()).basename);
  EndOnThisThread(*mount);
}

// A record that cannot be read answers
// unresolved, asks the framework nothing and is left as it is.
TEST_F(DataCoreProfileCreationTest, AnUnreadableRecordIsUnresolved) {
  const std::string garbage = R"({"version":2,"profiles":[]})";
  {
    std::ofstream out(RecordFile(), std::ios::binary);
    out << garbage;
  }
  for (const bool lookup : {false, true}) {
    EXPECT_EQ(
        host_v1::ProfileCreation::kUnresolved,
        CreationIn(AnswerTo(CreateEffect(7, "Work 2", lookup))).kind.index())
        << lookup;
  }
  EXPECT_TRUE(creates_.empty());
  EXPECT_EQ(garbage, FileText(RecordFile()));
}

// A failed write of the intent means no framework call and the answer
// `unresolved`.
TEST_F(DataCoreProfileCreationTest, AnIntentThatCannotBeWrittenAsksNothing) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root writes into a read-only directory";
  }
  fs::permissions(UserDataDir() / "Phi",
                  fs::perms::owner_read | fs::perms::owner_exec);
  const host_v1::EffectCompletion answer =
      AnswerTo(CreateEffect(7, "Work 2", false));
  fs::permissions(UserDataDir() / "Phi", fs::perms::owner_all);
  EXPECT_EQ(host_v1::ProfileCreation::kUnresolved,
            CreationIn(answer).kind.index());
  EXPECT_TRUE(creates_.empty());
}

// Without the user data directory there is no record: nothing is made.
TEST_F(DataCoreProfileCreationTest, WithoutTheRecordNothingIsMade) {
  with_user_data_dir_ = false;
  EXPECT_EQ(
      host_v1::ProfileCreation::kUnresolved,
      CreationIn(AnswerTo(CreateEffect(7, "Work 2", false))).kind.index());
  EXPECT_TRUE(creates_.empty());
}

// A released mount answers the three with the refusing forms
// where they arrive (effects.cc Declined) and asks the client nothing.
TEST_F(DataCoreProfileCreationTest, AReleasedMountDeclinesTheThree) {
  core_.Queue(CheckNamesEffect(1, {"Fresh"}, {}, ""));
  core_.Queue(CreateEffect(2, "Work 2", false));
  std::shared_ptr<DataCoreMount> mount = Open();
  ASSERT_NE(nullptr, mount);
  PumpWhileEvents(*mount, core_);
  core_.Queue(CompareNamesEffect(3, "Work", {"work"}));
  mount->Release();
  while (mount->PumpStep()) {
  }
  mount->Join();
  shell_.RunAnyThreadTasks();
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(3u, answers.size());
  EXPECT_EQ(host_v1::ProfileNamesChecked::kUnavailable,
            CheckedIn(answers[0]).kind.index());
  EXPECT_EQ(host_v1::ProfileCreation::kUnresolved,
            CreationIn(answers[1]).kind.index());
  EXPECT_EQ(host_v1::ProfileNamesCompared::kUnavailable,
            ComparedIn(answers[2]).kind.index());
  EXPECT_TRUE(creates_.empty());
  EXPECT_EQ(0, list_calls_);
}

// The framework's answer after the mount ended answers nothing
// (the token is dead, phi_host.proto Effect) but the record keeps what the
// creation made, so a later lookup finds it (Mac :362-374: its work in the
// record answers the core's later lookup).
TEST_F(DataCoreProfileCreationTest, AnAnswerAfterTheEndIsKeptNotSent) {
  std::shared_ptr<DataCoreMount> mount =
      OpenWith(CreateEffect(7, "Work 2", false));
  ASSERT_NE(nullptr, mount);
  ASSERT_TRUE(create_done_);
  EndOnThisThread(*mount);
  mount.reset();
  MakeProfile3();
  create_done_("Profile 3");
  EXPECT_TRUE(core_.Answers().empty());
  ASSERT_TRUE(WorkOf().has_value());
  EXPECT_EQ(std::optional<std::string>("Profile 3"),
            ValueOf(WorkOf()).basename);
  // The next mount's lookup settles it from the list.
  const host_v1::ProfileCreation creation =
      CreationIn(AnswerTo(CreateEffect(7, "Work 2", true)));
  ASSERT_EQ(host_v1::ProfileCreation::kCreated, creation.kind.index());
  EXPECT_EQ(
      Recorded("Profile 3"),
      std::get<host_v1::ProfileCreation::kCreated>(creation.kind).incarnation);
  EXPECT_EQ(1u, creates_.size());
}

// The framework's late answer must not write over
// what a later mount wrote into the record meanwhile. Mac keeps ONE record
// per device for every account's core (DataCoreProfileRecord.swift:31-34,
// 169-174, an actor): so does Linux (ProfileRecord::Shared).
TEST_F(DataCoreProfileCreationTest, ALateAnswerKeepsWhatALaterMountWrote) {
  std::shared_ptr<DataCoreMount> mount =
      OpenWith(CreateEffect(7, "Work 2", false));
  ASSERT_NE(nullptr, mount);
  ASSERT_TRUE(create_done_);
  EndOnThisThread(*mount);
  mount.reset();
  // The next mount observes Profile 1: its incarnation is written.
  const std::string incarnation =
      PresentIn(AnswerTo(ObserveProfileEffect(7, "Profile 1"))).incarnation;
  ASSERT_EQ(32u, incarnation.size());
  MakeProfile3();
  create_done_("Profile 3");
  ProfileRecord record(RecordOptions());
  EXPECT_EQ(std::optional<std::string>(incarnation),
            record.Latest("Profile 1"));
  const std::optional<ProfileRecord::Work> work =
      record.FindWork(kStore, kCreation);
  ASSERT_TRUE(work.has_value());
  EXPECT_EQ(std::optional<std::string>("Profile 3"), ValueOf(work).basename);
}

// --- The UI-thread listener of the read model ---

std::string ChangedBytes(int64_t revision,
                         const std::vector<host_v1::Family>& families) {
  host_v1::Changed changed;
  changed.revision = revision;
  for (host_v1::Family family : families) {
    host_v1::ChangedFamily named;
    named.family = family;
    changed.families.push_back(named);
  }
  return EventBytes<Event::kChanged>(changed);
}

// What the mount told its listener, in order.
class RecordingListener final : public MountListener {
 public:
  void OnInitialized() override { calls.push_back("initialized"); }
  void OnChanged(const host_v1::Changed& changed) override {
    calls.push_back("changed " + std::to_string(changed.revision));
  }
  void OnCompleted(const host_v1::Completed& completed) override {
    calls.push_back("completed " + std::to_string(completed.ticket));
  }
  void OnEnded() override { calls.push_back("ended"); }
  std::vector<std::string> calls;
};

TEST_F(DataCoreMountTest, ChangedAndEveryCompletedReachTheListener) {
  settings_rows_ = 11;
  core_.Queue(Ready());
  core_.Queue(ChangedBytes(7, {host_v1::Family::kSpaces}));
  core_.Queue(CompletedBytes(Changed(300)));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  RecordingListener listener;
  mount->SetListener(&listener);
  Settle(*mount);
  // The SETTINGS read (ticket 1) is the mount's own: it is handled first
  // and then handed on too, since any Completed may free the core's
  // mailbox for a read that was BUSY.
  EXPECT_EQ((std::vector<std::string>{"changed 7", "completed 300",
                                      "initialized", "completed 1"}),
            listener.calls);
  mount->SetListener(nullptr);
  EndOnThisThread(*mount);
  EXPECT_EQ(4u, listener.calls.size());
}

TEST_F(DataCoreMountTest, AListenerSetAfterTheFirstRowsIsToldAtOnce) {
  settings_rows_ = 11;
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  EXPECT_TRUE(mount->initialized());
  RecordingListener listener;
  mount->SetListener(&listener);
  EXPECT_EQ((std::vector<std::string>{"initialized"}), listener.calls);
  mount->SetListener(nullptr);
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, InitializeAccountsChangeTellsTheListener) {
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  RecordingListener listener;
  mount->SetListener(&listener);
  Settle(*mount);
  EXPECT_TRUE(mount->initialized());
  EXPECT_FALSE(mount->initialization_failed());
  // InitializeAccount is ticket 2; the account is initialized when its
  // Completed is handled, before it is handed on.
  const std::vector<std::string> tail = {"initialized", "completed 2"};
  ASSERT_GE(listener.calls.size(), 2u);
  EXPECT_EQ(tail, std::vector<std::string>(listener.calls.end() - 2,
                                           listener.calls.end()));
  mount->SetListener(nullptr);
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, TheEndReachesTheListener) {
  settings_rows_ = 11;
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  RecordingListener listener;
  mount->SetListener(&listener);
  Settle(*mount);
  core_.Queue(Closed(host_v1::CloseReport::kClean));
  Settle(*mount);
  ASSERT_FALSE(listener.calls.empty());
  EXPECT_EQ("ended", listener.calls.back());
  mount->SetListener(nullptr);
  EndOnThisThread(*mount);
}

size_t CountOf(const std::string& text, const std::string& part) {
  size_t count = 0;
  for (size_t at = text.find(part); at != std::string::npos;
       at = text.find(part, at + part.size())) {
    ++count;
  }
  return count;
}

// A message of the core that the client refuses ends the mount; the log
// says so once, with sizes only (a BOOKMARKS snapshot of about 20 MiB once
// ended a mount, and the log did not say why).
TEST_F(DataCoreMountTest, AMessageOverTheLimitIsLoggedOnceWithItsSize) {
  settings_rows_ = 11;
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  core_.Queue(std::string(host_v1::kMaxMessageBytes + 1, '\0'));
  testing::internal::CaptureStderr();
  Settle(*mount);
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(1u, CountOf(log,
                        "[PhiClient] data core: a message of the core was "
                        "refused: 16777217 bytes, over the limit of "
                        "16777216 bytes\n"))
      << log;
  EXPECT_EQ(1u, CountOf(log, "message of the core")) << log;
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, AMessageThatDoesNotDecodeIsLoggedOnceWithItsSize) {
  settings_rows_ = 11;
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  // Field 2047, which no message of the schema has.
  core_.Queue("\xF8\x7F\x01");
  testing::internal::CaptureStderr();
  Settle(*mount);
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(1u, CountOf(log,
                        "[PhiClient] data core: a message of the core was "
                        "refused: it could not be decoded (3 bytes)\n"))
      << log;
  EXPECT_EQ(1u, CountOf(log, "message of the core")) << log;
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, AClosedEndLogsNoRefusedMessage) {
  settings_rows_ = 11;
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  core_.Queue(Closed(host_v1::CloseReport::kUnclean));
  testing::internal::CaptureStderr();
  Settle(*mount);
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(std::string::npos, log.find("mount ended (unclean)")) << log;
  EXPECT_EQ(0u, CountOf(log, "message of the core")) << log;
  EndOnThisThread(*mount);
}

// When the first rows cannot come, the start-up wait must not go on (it
// has no limit): the mount says so.
TEST_F(DataCoreMountTest, UnreadableSettingsFailTheInitialization) {
  core_.answer = [](const host_v1::Submission& submission, uint64_t ticket) {
    if (ReadFamily(submission) == host_v1::Family::kSettings) {
      host_v1::Completed failed;
      failed.ticket = ticket;
      failed.result.emplace<host_v1::Completed::kFailed>();
      return CompletedBytes(failed);
    }
    return std::string();
  };
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  EXPECT_FALSE(mount->initialized());
  EXPECT_TRUE(mount->initialization_failed());
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, ARefusedInitializeAccountFailsTheInitialization) {
  core_.answer = [](const host_v1::Submission& submission, uint64_t ticket) {
    if (ReadFamily(submission) == host_v1::Family::kSettings) {
      return CompletedBytes(SettingsRead(ticket, 0));
    }
    if (FirstRowsOf(submission)) {
      host_v1::Completed unchanged;
      unchanged.ticket = ticket;
      unchanged.result.emplace<host_v1::Completed::kOutcome>()
          .kind.emplace<host_v1::Outcome::kUnchanged>();
      return CompletedBytes(unchanged);
    }
    return std::string();
  };
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  EXPECT_EQ(1u, CountFirstRows(core_.Submissions()));
  EXPECT_FALSE(mount->initialized());
  EXPECT_TRUE(mount->initialization_failed());
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, AnUnavailableListFailsAnEmptyAccountsInitialization) {
  profiles_json_ = "";
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1), 0, /*after_submits=*/1);
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  EXPECT_TRUE(mount->initialization_failed());
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, AnUnavailableListBeforeTheSettingsFailsToo) {
  profiles_json_ = "";
  core_.Queue(ObserveProfiles(1));
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  EXPECT_TRUE(mount->initialization_failed());
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, AnUnavailableListDoesNotFailAnInitializedAccount) {
  settings_rows_ = 11;
  profiles_json_ = "";
  core_.Queue(ObserveProfiles(1));
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  EXPECT_TRUE(mount->initialized());
  EXPECT_FALSE(mount->initialization_failed());
  EndOnThisThread(*mount);
}

// --- The start-up wait (no limit) ---

class DataCoreWaitTest : public DataCoreMountTest {
 protected:
  void SetUp() override {
    DataCoreMountTest::SetUp();
    core_.blocking = true;
    // An account with its first rows: the wait ends after the six reads
    // without an observe_profiles.
    settings_rows_ = 1;
  }

  std::unique_ptr<SpaceSource> OpenSource() {
    SpaceInfo built_in;
    built_in.id = "built-in";
    built_in.name = "Default";
    return OpenDataCoreSpaceSourceOn(core_, registry_, Account(), Host(),
                                     built_in);
  }

  // Ends what the test opened: the source goes, the pump thread joins and
  // the mount leaves the registry.
  void Close(std::unique_ptr<SpaceSource> source) {
    source.reset();
    WaitUntilGone();
  }
  void WaitUntilGone() {
    registry_.WaitForClosed((root_ / "dataCore").string());
    EXPECT_EQ(0u, registry_.size());
  }

  // Opens over the unavailable mount the test queued and returns the one
  // line of the failed open, empty unless there is exactly one; the
  // failure is the data core's own.
  std::string OpenFailureLine() {
    core_.Queue(Closed(host_v1::CloseReport::kNotMounted));
    testing::internal::CaptureStderr();
    std::unique_ptr<SpaceSource> source = OpenSource();
    const std::string log = testing::internal::GetCapturedStderr();
    EXPECT_NE(nullptr, source);
    if (source) {
      EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable,
                source->OpenFailure());
      Close(std::move(source));
    }
    std::vector<std::string> found;
    std::istringstream lines(log);
    for (std::string line; std::getline(lines, line);) {
      if (line.find("could not be opened") != std::string::npos) {
        found.push_back(line);
      }
    }
    EXPECT_EQ(1u, found.size()) << log;
    return found.size() == 1 ? found[0] : std::string();
  }
};

TEST_F(DataCoreWaitTest, ReadyEndsTheWait) {
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  // An account whose SPACES read lists nothing shows the built-in Space;
  // its stores are there, read from the model, and refuse writes.
  ASSERT_EQ(1u, source->LoadSpaces().size());
  EXPECT_EQ("built-in", source->LoadSpaces()[0].id);
  EXPECT_EQ("", source->CreateSpace(SpaceInfo(), ""));
  ASSERT_NE(nullptr, source->Pins());
  EXPECT_TRUE(source->Pins()->Usable());
  // The SETTINGS read of the mount, then the model's six.
  EXPECT_EQ(7u, core_.Submissions().size());
  Close(std::move(source));
}

TEST_F(DataCoreWaitTest, UnavailableFallsBackToTodaysFailure) {
  core_.Queue(Unavailable(host_v1::MountFailure::kLockBusy));
  core_.Queue(Closed(host_v1::CloseReport::kNotMounted));
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenSource();
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable, source->OpenFailure());
  ASSERT_EQ(1u, source->LoadSpaces().size());
  EXPECT_EQ("built-in", source->LoadSpaces()[0].id);
  // The old failure path's line (core_space_source.cc), with the reason.
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] the local store could not be opened (data "
                     "core: LOCK_BUSY); using the built-in default Space"))
      << log;
  // "A mount that fails still needs phi_core_join_close_v1": its thread
  // joins, and the mount leaves the registry with its source.
  Close(std::move(source));
}

// A store the core cannot take names
// the core's StoreError code in the same one line, by its proto name
// (phi_host.proto StoreErrorCode); the failure is
// kAccountDataUnavailable.
TEST_F(DataCoreWaitTest, AStoreFailureNamesTheStoreErrorCode) {
  core_.Queue(Unavailable(host_v1::StoreErrorCode::kRecoveryRequired,
                          host_v1::Incomplete::kUnspecified));
  EXPECT_EQ(
      "[PhiClient] the local store could not be opened (data core: STORE, "
      "STORE_ERROR_CODE_RECOVERY_REQUIRED); using the built-in default "
      "Space",
      OpenFailureLine());
}

TEST_F(DataCoreWaitTest, AnIncompleteStoreFailureNamesItsCause) {
  core_.Queue(Unavailable(host_v1::StoreErrorCode::kVerificationIncomplete,
                          host_v1::Incomplete::kDeadline));
  EXPECT_EQ(
      "[PhiClient] the local store could not be opened (data core: STORE, "
      "STORE_ERROR_CODE_VERIFICATION_INCOMPLETE, INCOMPLETE_DEADLINE); "
      "using the built-in default Space",
      OpenFailureLine());
}

TEST_F(DataCoreWaitTest, AMigrationFailureNamesItsStatusButNoIds) {
  core_.Queue(MigrationRequired(/*with_attempt=*/true));
  EXPECT_EQ(
      "[PhiClient] the local store could not be opened (data core: "
      "MIGRATION_REQUIRED, MIGRATION_AUTHORITY_LEGACY, legacy source, "
      "attempt MIGRATION_STAGE_SEALED); using the built-in default Space",
      OpenFailureLine());
}

TEST_F(DataCoreWaitTest, AMigrationStatusWithoutAnAttempt) {
  core_.Queue(MigrationRequired(/*with_attempt=*/false));
  EXPECT_EQ(
      "[PhiClient] the local store could not be opened (data core: "
      "MIGRATION_REQUIRED, MIGRATION_AUTHORITY_LEGACY, legacy source); "
      "using the built-in default Space",
      OpenFailureLine());
}

// A mount request that cannot be made or that the
// core refuses is Mac's `refused` (AccountDataCore.swift:574-584: the
// admission refuses the account's directory), not `mountFailed`.
TEST_F(DataCoreWaitTest, StoreEndedARequestTheCoreRefusesIsRefused) {
  core_.open_status = CoreStatus::kInvalidArgument;
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenSource();
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kAccountDataRefused, source->OpenFailure());
  EXPECT_NE(std::string::npos, log.find("the request was refused")) << log;
  ASSERT_EQ(1u, source->LoadSpaces().size());
  EXPECT_EQ("built-in", source->LoadSpaces()[0].id);
}

TEST_F(DataCoreWaitTest, StoreEndedAControlDirectoryThatCannotBeMadeIsRefused) {
  // A file where the control directory would go.
  {
    std::ofstream file(root_ / "dataCore");
  }
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenSource();
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kAccountDataRefused, source->OpenFailure());
  EXPECT_NE(std::string::npos, log.find("its directory could not be made"))
      << log;
}

TEST_F(DataCoreWaitTest, AFailedPumpEndsTheWait) {
  // A refusal of the core before Ready ends the mount; the wait, which
  // has no limit, must end with it.
  core_.fail_polls = true;
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable, source->OpenFailure());
  Close(std::move(source));
}

TEST_F(DataCoreWaitTest, ASourceStillOpenOnTheDirectoryIsNotWaitedFor) {
  // Only a mount whose source is gone is closing. A mount that ended while
  // its source is still held (here: unavailable) is not, nor is one still
  // mounted (the core refuses that second mount itself, LOCK_BUSY): a wait
  // for either would never end, since the source is released only after
  // the new one is open.
  core_.Queue(Unavailable(host_v1::MountFailure::kLockBusy));
  core_.Queue(Closed(host_v1::CloseReport::kNotMounted));
  std::unique_ptr<SpaceSource> first = OpenSource();
  ASSERT_NE(nullptr, first);
  // The first pump took its last event and polls no more.
  ASSERT_TRUE(core_.WaitUntilAllTaken());
  bool waited = false;
  registry_.on_wait_for_closed = [&] { waited = true; };
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> second = OpenSource();
  ASSERT_NE(nullptr, second);
  EXPECT_FALSE(waited);
  EXPECT_EQ(2, core_.opens());
  EXPECT_EQ(StoreOpenFailure::kNone, second->OpenFailure());
  registry_.on_wait_for_closed = nullptr;
  first.reset();
  Close(std::move(second));
}

TEST_F(DataCoreWaitTest, APumpThatAnswersLateIsWaitedFor) {
  std::thread late([this] {
    // Ready only after the pump found nothing twice.
    core_.WaitForEmptyPolls(2);
    core_.Queue(Ready());
  });
  core_.blocking = false;  // Empty polls answer at once, and are counted.
  std::unique_ptr<SpaceSource> source = OpenSource();
  late.join();
  core_.blocking = true;
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  EXPECT_GE(core_.empty_polls(), 2);
  Close(std::move(source));
}

TEST_F(DataCoreWaitTest, AnEffectBeforeReadyIsAnsweredDuringTheWait) {
  // The core sends observe_profiles first and Ready only once it was
  // answered: the wait must answer it itself (a posted drain cannot run
  // while the UI thread waits), or this never ends.
  core_.Queue(ObserveProfiles(1));
  core_.Queue(Ready(), /*after_answers=*/1);
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  EXPECT_EQ(1u, core_.Answers().size());
  Close(std::move(source));
}

TEST_F(DataCoreWaitTest, WhatArrivesAfterTheWaitGoesToTheNextDrainOnce) {
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  // After the wait.
  core_.Queue(ObserveProfiles(1));
  // The effect reaches the queue; the drain posted for it answers it.
  for (int i = 0; i < 100 && core_.Answers().empty(); ++i) {
    WaitForPostedTask();
    shell_.RunAnyThreadTasks();
  }
  EXPECT_EQ(1u, core_.Answers().size());
  shell_.RunAnyThreadTasks();
  EXPECT_EQ(1u, core_.Answers().size());
  Close(std::move(source));
}

// --- The start-up wait ends after the first reads ---

// A read the core answers "failed".
host_v1::Completed FailedRead() {
  host_v1::Completed completed;
  completed.result.emplace<host_v1::Completed::kFailed>();
  return completed;
}

host_v1::Completed SpacesRead(const std::vector<host_v1::SpaceRow>& spaces,
                              const std::string& default_space,
                              int64_t revision) {
  host_v1::Completed completed;
  host_v1::Snapshot& snapshot =
      completed.result.emplace<host_v1::Completed::kSnapshot>();
  snapshot.store = kStore;
  snapshot.revision = revision;
  host_v1::SpacesSnapshot& listed =
      snapshot.content.emplace<host_v1::Snapshot::kSpaces>();
  listed.spaces = spaces;
  listed.default_space = default_space;
  return completed;
}

host_v1::SpaceRow SpaceRowOf(const std::string& id, const std::string& name) {
  host_v1::SpaceRow row;
  row.id = id;
  row.profile = "Default";
  row.name = name;
  row.color_hex = "#3A6FF8";
  row.icon_name = "phi:phi-icon-view-grid-add";
  row.profile_available = true;
  return row;
}

// A failed first read takes today's "store did not
// open" path.
TEST_F(DataCoreWaitTest, AFailedFirstReadFallsBackToTodaysFailure) {
  reads_[host_v1::Family::kSpaces] = FailedRead();
  core_.Queue(Ready());
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenSource();
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable, source->OpenFailure());
  ASSERT_EQ(1u, source->LoadSpaces().size());
  EXPECT_EQ("built-in", source->LoadSpaces()[0].id);
  // The stores of a store that did not open (contract,
  // space_source_contract_unittest.cc).
  ASSERT_NE(nullptr, source->Pins());
  EXPECT_FALSE(source->Pins()->Usable());
  EXPECT_FALSE(source->Bookmarks()->Usable());
  EXPECT_FALSE(source->UrlRules()->Usable());
  EXPECT_EQ("", source->DefaultSpace());
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] the local store could not be opened (data "
                     "core: the first read failed); using the built-in "
                     "default Space"))
      << log;
  Close(std::move(source));
}

// First rows that cannot come end the wait at once (no
// timer), on the same path.
TEST_F(DataCoreWaitTest, FirstRowsThatCannotComeEndTheWait) {
  settings_rows_ = 0;
  profiles_json_ = "";
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1), 0, /*after_submits=*/1);
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenSource();
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable, source->OpenFailure());
  ASSERT_NE(nullptr, source->Pins());
  EXPECT_FALSE(source->Pins()->Usable());
  EXPECT_NE(std::string::npos,
            log.find("(data core: the account's first rows could not be "
                     "made); using the built-in default Space"))
      << log;
  // Nothing was read but the mount's SETTINGS.
  EXPECT_EQ(1u, core_.Submissions().size());
  Close(std::move(source));
}

// The reads start only once the account has its first rows: after Ready,
// the SETTINGS read and InitializeAccount, all inside the wait.
TEST_F(DataCoreWaitTest, AnEmptyAccountIsReadAfterItsFirstRows) {
  settings_rows_ = 0;
  core_.Queue(Ready());
  core_.Queue(ObserveProfiles(1), 0, /*after_submits=*/1);
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenSource();
  const std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure()) << log;
  const std::vector<host_v1::Submission> submissions = core_.Submissions();
  ASSERT_EQ(8u, submissions.size());
  EXPECT_EQ(host_v1::Family::kSettings, ReadFamily(submissions[0]));
  EXPECT_NE(nullptr, FirstRowsOf(submissions[1]));
  for (size_t i = 2; i < submissions.size(); ++i) {
    EXPECT_NE(host_v1::Family::kUnspecified, ReadFamily(submissions[i]));
  }
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: first load done (spaces=0 "
                     "pins=0 bookmarks=0 rules=0)"))
      << log;
  Close(std::move(source));
}

// What the pump delivered before the wait began is handled by it: Ready
// is queued before the opener runs, no drain task runs meanwhile.
TEST_F(DataCoreWaitTest, WhatArrivedBeforeTheWaitIsHandledByIt) {
  core_.blocking = false;
  core_.Queue(Ready());
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  PumpWhileEvents(*mount, core_);
  ASSERT_EQ(1u, shell_.AnyThreadTaskCount());
  core_.blocking = true;
  std::thread pump([mount] { mount->RunPump(); });
  SpaceInfo built_in;
  built_in.id = "built-in";
  std::unique_ptr<SpaceSource> source =
      DataCoreSourceOver(mount, Account(), built_in);
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  EXPECT_EQ(7u, core_.Submissions().size());
  source.reset();
  pump.join();
  mount.reset();
  shell_.RunAnyThreadTasks();
  WaitUntilGone();
}

// An observer that records each notice and what the source shows then.
class RecordingObserver final : public SpaceSourceObserver {
 public:
  explicit RecordingObserver(SpaceSource* source) : source_(source) {}
  void OnStoreChanged(const StoreChange& change) override {
    changes.push_back(change);
    spaces_seen = source_->LoadSpaces().size();
  }
  // The ends the source tells, and what it shows then.
  void OnStoreEnded() override {
    ++ended;
    spaces_at_end = source_->LoadSpaces().size();
  }
  std::vector<StoreChange> changes;
  size_t spaces_seen = 0;
  int ended = 0;
  size_t spaces_at_end = 0;

 private:
  SpaceSource* source_;
};

TEST_F(DataCoreWaitTest, AChangedFamilyIsReadAgainAndTheShellIsTold) {
  reads_[host_v1::Family::kSpaces] =
      SpacesRead({SpaceRowOf("default-space", "Default")}, "default-space", 1);
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  ASSERT_EQ(1u, source->LoadSpaces().size());
  RecordingObserver observer(source.get());
  source->SetObserver(&observer);
  {
    std::lock_guard<std::mutex> lock(answers_mutex_);
    reads_[host_v1::Family::kSpaces] = SpacesRead(
        {SpaceRowOf("default-space", "Default"), SpaceRowOf("s-2", "Work")},
        "default-space", 2);
  }
  // The core names SPACES and PINS; only SPACES differs.
  core_.Queue(
      ChangedBytes(2, {host_v1::Family::kSpaces, host_v1::Family::kPins}));
  for (int i = 0; i < 100 && observer.changes.empty(); ++i) {
    WaitForPostedTask();
    shell_.RunAnyThreadTasks();
  }
  ASSERT_EQ(1u, observer.changes.size());
  EXPECT_TRUE(observer.changes[0].spaces);
  EXPECT_FALSE(observer.changes[0].pins);
  EXPECT_FALSE(observer.changes[0].bookmarks);
  EXPECT_FALSE(observer.changes[0].rules);
  // The new view is installed before the notice.
  EXPECT_EQ(2u, observer.spaces_seen);
  source->SetObserver(nullptr);
  Close(std::move(source));
}

// An end of the worker we did not ask for keeps the
// last views, read-only.
TEST_F(DataCoreWaitTest, AnUnexpectedEndKeepsTheLastViews) {
  reads_[host_v1::Family::kSpaces] = SpacesRead(
      {SpaceRowOf("default-space", "Default"), SpaceRowOf("s-2", "Work")},
      "default-space", 1);
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  core_.Queue(Closed(host_v1::CloseReport::kUnclean));
  ASSERT_TRUE(core_.WaitUntilAllTaken());
  std::string log;
  for (int i = 0; i < 100 && log.find("mount ended") == std::string::npos;
       ++i) {
    WaitForPostedTask();
    testing::internal::CaptureStderr();
    shell_.RunAnyThreadTasks();
    log += testing::internal::GetCapturedStderr();
  }
  EXPECT_NE(std::string::npos,
            log.find("[PhiClient] data core: the mount ended; the last data "
                     "read stays, read-only"))
      << log;
  EXPECT_EQ(2u, source->LoadSpaces().size());
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
  ASSERT_NE(nullptr, source->Pins());
  EXPECT_TRUE(source->Pins()->Usable());
  Close(std::move(source));
}

// An end the client asked for tells the shell
// nothing. Here the exit's close (CloseAll, phi_client_main.cc
// CloseDataCoreMountsAtExit) while the source is still observed, its end
// drained to the UI thread: the core reports CLEAN after begin_close, which
// is "closed by the host" (mount.cc Mount::End; Swift AccountSession.ending).
TEST_F(DataCoreWaitTest, StoreEndedAskedForTellsTheObserverNothing) {
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  RecordingObserver observer(source.get());
  source->SetObserver(&observer);
  EXPECT_TRUE(registry_.CloseAll(&WaitForExit));
  std::string log;
  for (int i = 0; i < 100 && log.find("mount ended") == std::string::npos;
       ++i) {
    WaitForPostedTask();
    testing::internal::CaptureStderr();
    shell_.RunAnyThreadTasks();
    log += testing::internal::GetCapturedStderr();
  }
  EXPECT_NE(std::string::npos, log.find("closed by the client")) << log;
  EXPECT_EQ(0, observer.ended);
  source->SetObserver(nullptr);
  Close(std::move(source));
}

// The source's owner releases it (sign-out, account switch, Try Again,
// ~DataCoreSource clears the observer and the listener first): the
// observer hears of no end (Mac AccountDataCore.swift:682-690: only an end
// `withoutClose` is told).
TEST_F(DataCoreWaitTest, StoreEndedReleasingTheSourceTellsNothing) {
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  RecordingObserver observer(source.get());
  source->SetObserver(&observer);
  source.reset();
  WaitUntilGone();
  shell_.RunAnyThreadTasks();
  EXPECT_EQ(0, observer.ended);
}

// Mac AccountDataCore.swift:682-690 tells only an end `withoutClose`: an
// end the client did not ask for is told to the observer once, after the
// views it keeps.
class StoreEndedTest : public DataCoreWaitTest {
 protected:
  // Opens two Spaces, observed, then queues |end| and drains until the
  // mount's end line was written. The source stays open.
  void OpenThenEnd(std::string end) {
    reads_[host_v1::Family::kSpaces] = SpacesRead(
        {SpaceRowOf("default-space", "Default"), SpaceRowOf("s-2", "Work")},
        "default-space", 1);
    core_.Queue(Ready());
    source_ = OpenSource();
    ASSERT_NE(nullptr, source_);
    observer_ = std::make_unique<RecordingObserver>(source_.get());
    source_->SetObserver(observer_.get());
    core_.Queue(std::move(end));
    for (int i = 0; i < 100 && log_.find("mount ended (") == std::string::npos;
         ++i) {
      WaitForPostedTask();
      testing::internal::CaptureStderr();
      shell_.RunAnyThreadTasks();
      log_ += testing::internal::GetCapturedStderr();
    }
    // Later drains bring nothing more.
    shell_.RunAnyThreadTasks();
  }
  void TearDown() override {
    if (source_) {
      source_->SetObserver(nullptr);
      Close(std::move(source_));
    }
    DataCoreWaitTest::TearDown();
  }
  std::unique_ptr<SpaceSource> source_;
  std::unique_ptr<RecordingObserver> observer_;
  std::string log_;
};

TEST_F(StoreEndedTest, StoreEndedNotAskedForTellsTheObserverOnce) {
  OpenThenEnd(Closed(host_v1::CloseReport::kUnclean));
  EXPECT_NE(std::string::npos, log_.find("mount ended (unclean)")) << log_;
  EXPECT_EQ(1, observer_->ended);
  EXPECT_EQ(2u, observer_->spaces_at_end);
  EXPECT_EQ(StoreOpenFailure::kNone, source_->OpenFailure());
}

// A panic in the worker (core worker.rs:47-72: Closed{POISONED}).
TEST_F(StoreEndedTest, StoreEndedPoisonedTellsTheObserver) {
  OpenThenEnd(Closed(host_v1::CloseReport::kPoisoned));
  EXPECT_NE(std::string::npos, log_.find("mount ended (other)")) << log_;
  EXPECT_EQ(1, observer_->ended);
}

// A message the client refuses ends the mount (mount.cc Fail), with no Closed
// event of the core: `withoutClose` as in Swift AccountSession.ending (a nil
// report), so Mac tells it too.
TEST_F(StoreEndedTest, StoreEndedRefusedMessageTellsTheObserver) {
  OpenThenEnd(std::string(host_v1::kMaxMessageBytes + 1, '\0'));
  EXPECT_NE(std::string::npos, log_.find("refused: 16777217 bytes")) << log_;
  EXPECT_EQ(1, observer_->ended);
}

// Try Again right after an end: ReopenDataAccount
// opens the new store before it releases the ended one, so the new open
// does not wait for the old mount (MountRegistry::WaitForClosed waits only
// for released ones). After a refused message the client asked the old
// worker to close at once (PumpStep); if the core still holds the
// account's lock, the new mount is LOCK_BUSY (scripted here; the real
// timing was not measured): the "couldn't be opened" dialog then, through
// Try Again's own re-ask.
TEST_F(StoreEndedTest, StoreEndedATryAgainRightAfterAnEndDoesNotWaitForIt) {
  OpenThenEnd(std::string(host_v1::kMaxMessageBytes + 1, '\0'));
  ASSERT_EQ(1, observer_->ended);
  bool waited = false;
  registry_.on_wait_for_closed = [&] { waited = true; };
  core_.Queue(Unavailable(host_v1::MountFailure::kLockBusy));
  core_.Queue(Closed(host_v1::CloseReport::kNotMounted));
  std::unique_ptr<SpaceSource> again = OpenSource();
  ASSERT_NE(nullptr, again);
  EXPECT_FALSE(waited);
  EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable, again->OpenFailure());
  registry_.on_wait_for_closed = nullptr;
  source_->SetObserver(nullptr);
  source_.reset();
  Close(std::move(again));
}

// --- The close ---

TEST_F(DataCoreWaitTest, DestroyingTheSourceDoesNotWaitForTheClose) {
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  core_.SetJoinReady(false);
  source.reset();  // Returns although the worker has not ended.
  EXPECT_EQ(1, core_.begin_closes());
  EXPECT_EQ(1u, registry_.size());
  core_.SetJoinReady(true);
  WaitUntilGone();
}

TEST_F(DataCoreWaitTest, AReopenWaitsForTheAccountsLastClose) {
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> first = OpenSource();
  ASSERT_NE(nullptr, first);
  core_.SetJoinReady(false);
  first.reset();
  std::mutex mutex;
  std::condition_variable waiting;
  bool is_waiting = false;
  registry_.on_wait_for_closed = [&] {
    std::lock_guard<std::mutex> lock(mutex);
    is_waiting = true;
    waiting.notify_all();
  };
  std::unique_ptr<SpaceSource> second;
  std::thread reopen([&] {
    core_.Queue(Ready());
    second = OpenSource();
  });
  {
    std::unique_lock<std::mutex> lock(mutex);
    ASSERT_TRUE(waiting.wait_for(lock, kTestBound, [&] { return is_waiting; }));
  }
  // It waits before it opens: the old mount still holds the core's lock.
  EXPECT_EQ(1, core_.opens());
  core_.SetJoinReady(true);
  reopen.join();
  EXPECT_EQ(2, core_.opens());
  ASSERT_NE(nullptr, second);
  registry_.on_wait_for_closed = nullptr;
  Close(std::move(second));
}

// --- The exit ---

// An exit wait that counts its calls and the time it was given, and
// answers |result| at once (never a real two seconds).
struct CountedWait {
  int calls = 0;
  uint32_t wait_ms = 0;
  bool result = false;
  MountRegistry::ExitWait Wait() {
    return [this](std::unique_lock<std::mutex>&, std::condition_variable&,
                  const std::function<bool()>& all_ended, uint32_t ms) {
      ++calls;
      wait_ms = ms;
      return result && all_ended();
    };
  }
};

TEST_F(DataCoreMountTest, ExitWithAMountThatNeverEndsLeavesAfterTheLimit) {
  core_.close_ends_worker = false;
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  CountedWait wait;
  EXPECT_FALSE(registry_.CloseAll(wait.Wait()));
  EXPECT_EQ(1, core_.begin_closes());
  EXPECT_EQ(1, wait.calls);
  EXPECT_EQ(2000u, wait.wait_ms);
  EXPECT_EQ(kDataCoreExitWaitMs, wait.wait_ms);
  // (The test's own clean-up.)
  core_.close_ends_worker = true;
  core_.Queue(Closed(host_v1::CloseReport::kClean));
  EndOnThisThread(*mount);
}

TEST_F(DataCoreMountTest, ExitWithNothingOpenDoesNotWait) {
  CountedWait wait;
  EXPECT_TRUE(registry_.CloseAll(wait.Wait()));
  EXPECT_EQ(0, wait.calls);
  EXPECT_EQ(0, core_.begin_closes());
}

TEST_F(DataCoreWaitTest, ExitWaitsForAMountThatEndsInTime) {
  core_.Queue(Ready());
  std::unique_ptr<SpaceSource> source = OpenSource();
  ASSERT_NE(nullptr, source);
  // The real wait: the worker ends at the close, so it returns early.
  EXPECT_TRUE(registry_.CloseAll(&WaitForExit));
  EXPECT_EQ(1, core_.begin_closes());
  Close(std::move(source));
}

TEST_F(DataCoreMountTest, AMountThatEndedIsNotAskedToCloseAtExit) {
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  core_.Queue(Unavailable(host_v1::MountFailure::kLockBusy));
  core_.Queue(Closed(host_v1::CloseReport::kNotMounted));
  while (mount->PumpStep()) {
  }
  mount->Join();
  CountedWait wait;
  EXPECT_TRUE(registry_.CloseAll(wait.Wait()));
  EXPECT_EQ(0, core_.begin_closes());
  EXPECT_EQ(0, wait.calls);
  shell_.RunAnyThreadTasks();
  mount->Release();
  EXPECT_EQ(0u, registry_.size());
}

// --- One begin_close per mount ---

// The handles ScriptedCore gives the first and the second Open.
constexpr uint64_t kFirstHandle = 41;
constexpr uint64_t kSecondHandle = 42;

// The pump failed (begin_close at once, PumpStep) and the source goes before
// the UI thread took the end (Release, which closes a mount not yet ended):
// the core is asked once.
TEST_F(DataCoreMountTest, AFailedPumpThenReleaseAsksTheCoreToCloseOnce) {
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  core_.fail_polls = true;
  EXPECT_FALSE(mount->PumpStep());
  mount->Release();
  EXPECT_EQ(1, core_.begin_closes_of(kFirstHandle));
  EXPECT_EQ(1, core_.begin_closes());
  mount->Join();
  shell_.RunAnyThreadTasks();
  EXPECT_EQ(0u, registry_.size());
}

// An account switch leaves the old mount closing (Release); the exit then
// asks every mount that has not finished (CloseAll): the old one is not
// asked again, the new one once.
TEST_F(DataCoreMountTest, AnAccountSwitchThenExitAsksEachMountToCloseOnce) {
  core_.close_ends_worker = false;
  std::shared_ptr<DataCoreMount> old_mount = OpenOnThisThread();
  ASSERT_NE(nullptr, old_mount);
  old_mount->Release();
  DataCoreAccount other = Account();
  other.storage_id = "other-account-id";
  other.account_dir = (root_ / "other").string();
  fs::create_directories(other.account_dir);  // EnsureAccountDir's part.
  std::shared_ptr<DataCoreMount> new_mount = OpenOnThisThread(other);
  ASSERT_NE(nullptr, new_mount);
  CountedWait wait;
  EXPECT_FALSE(registry_.CloseAll(wait.Wait()));
  EXPECT_EQ(1, core_.begin_closes_of(kFirstHandle));
  EXPECT_EQ(1, core_.begin_closes_of(kSecondHandle));
  EXPECT_EQ(2, core_.begin_closes());
  // (The test's own clean-up: each worker ends, one after the other.)
  core_.Queue(Closed(host_v1::CloseReport::kClean));
  while (old_mount->PumpStep()) {
  }
  old_mount->Join();
  core_.Queue(Closed(host_v1::CloseReport::kClean));
  EndOnThisThread(*new_mount);
  EXPECT_EQ(0u, registry_.size());
}

// --- The Space effects reach the UI thread ---
//
// The contract: phi_host.proto ObserveSpace / HideSpace and their answers
// SpaceObserved / SpaceHidden ("unavailable": "The deletion fails and
// writes nothing"; UNKNOWN: "The deletion stays open"), effects.h (a
// handler on the pump thread must not block; each effect is answered once
// with its token); the effects are answered on the UI thread by the
// listener, and a closing source answers the Declined forms.

std::string ObserveSpaceBytes(uint64_t serial, const std::string& space) {
  host_v1::Effect effect;
  host_v1::EffectToken token;
  token.mount = 1;
  token.serial = serial;
  effect.token = token;
  effect.kind.emplace<host_v1::Effect::kObserveSpace>().space = space;
  return EventBytes<Event::kEffect>(effect);
}

std::string HideSpaceBytes(uint64_t serial,
                           const std::string& space,
                           bool lookup) {
  host_v1::Effect effect;
  host_v1::EffectToken token;
  token.mount = 1;
  token.serial = serial;
  effect.token = token;
  host_v1::HideSpace& hide = effect.kind.emplace<host_v1::Effect::kHideSpace>();
  hide.operation = std::string(16, '\x2a');
  hide.space = space;
  hide.profile = "Default";
  hide.lookup = lookup;
  return EventBytes<Event::kEffect>(effect);
}

// Answers the Space effects as a test says, and records what it was asked
// (on the UI thread: the test's own).
class SpaceAnswering final : public MountListener {
 public:
  host_v1::SpaceObserved OnObserveSpace(
      const host_v1::ObserveSpace& effect) override {
    calls.push_back("observe " + effect.space);
    host_v1::SpaceObserved answer;
    host_v1::SpacePresent& present =
        answer.kind.emplace<host_v1::SpaceObserved::kPresent>();
    present.space = effect.space;
    return answer;
  }
  host_v1::SpaceHideOutcome OnHideSpace(
      const host_v1::HideSpace& effect) override {
    calls.push_back("hide " + effect.space + (effect.lookup ? " lookup" : "") +
                    " " + effect.profile);
    return hide;
  }
  host_v1::SpaceHideOutcome hide = host_v1::SpaceHideOutcome::kHidden;
  std::vector<std::string> calls;
};

TEST_F(DataCoreMountTest, EachSpaceEffectIsAnsweredOnceByTheListener) {
  core_.Queue(Ready());
  core_.Queue(ObserveSpaceBytes(3, "s2"));
  core_.Queue(HideSpaceBytes(4, "s2", false));
  core_.Queue(HideSpaceBytes(5, "s3", true));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  SpaceAnswering listener;
  listener.hide = host_v1::SpaceHideOutcome::kNotHidden;
  mount->SetListener(&listener);
  PumpWhileEvents(*mount, core_);
  // Nothing is answered on the pump: the shell's windows are the UI
  // thread's.
  EXPECT_TRUE(core_.Answers().empty());
  EXPECT_TRUE(listener.calls.empty());
  Settle(*mount);
  EXPECT_EQ((std::vector<std::string>{"observe s2", "hide s2 Default",
                                      "hide s3 lookup Default"}),
            listener.calls);
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(3u, answers.size());
  EXPECT_EQ(3u, answers[0].token.value_or(host_v1::EffectToken()).serial);
  const auto* observed = std::get_if<host_v1::EffectCompletion::kSpaceObserved>(
      &answers[0].result);
  ASSERT_NE(nullptr, observed);
  const auto* present =
      std::get_if<host_v1::SpaceObserved::kPresent>(&observed->kind);
  ASSERT_NE(nullptr, present);
  EXPECT_EQ("s2", present->space);
  EXPECT_FALSE(present->importing);
  for (size_t i = 1; i < 3; ++i) {
    EXPECT_EQ(3u + i, answers[i].token.value_or(host_v1::EffectToken()).serial);
    const auto* hidden = std::get_if<host_v1::EffectCompletion::kSpaceHidden>(
        &answers[i].result);
    ASSERT_NE(nullptr, hidden);
    EXPECT_EQ(host_v1::SpaceHideOutcome::kNotHidden, hidden->outcome);
  }
  mount->SetListener(nullptr);
  EndOnThisThread(*mount);
  EXPECT_EQ(3u, core_.Answers().size());
}

// A mount with no listener (no source reads it) cannot tell: the forms
// that promise nothing (effects.h Declined).
TEST_F(DataCoreMountTest, WithoutAListenerTheSpaceEffectsAreDeclined) {
  core_.Queue(Ready());
  core_.Queue(ObserveSpaceBytes(3, "s2"));
  core_.Queue(HideSpaceBytes(4, "s2", false));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  Settle(*mount);
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(2u, answers.size());
  const auto* observed = std::get_if<host_v1::EffectCompletion::kSpaceObserved>(
      &answers[0].result);
  ASSERT_NE(nullptr, observed);
  EXPECT_EQ(host_v1::SpaceObserved::kUnavailable, observed->kind.index());
  const auto* hidden =
      std::get_if<host_v1::EffectCompletion::kSpaceHidden>(&answers[1].result);
  ASSERT_NE(nullptr, hidden);
  EXPECT_EQ(host_v1::SpaceHideOutcome::kUnknown, hidden->outcome);
  EndOnThisThread(*mount);
}

// The source went (Release) with Space effects queued, and more arrive
// while it closes: each is answered once with the Declined form, without
// the client, the late ones on the pump.
TEST_F(DataCoreMountTest, AReleasedMountDeclinesTheSpaceEffects) {
  core_.Queue(ObserveSpaceBytes(1, "s2"));
  std::shared_ptr<DataCoreMount> mount = OpenOnThisThread();
  ASSERT_NE(nullptr, mount);
  SpaceAnswering listener;
  mount->SetListener(&listener);
  PumpWhileEvents(*mount, core_);
  core_.Queue(HideSpaceBytes(2, "s2", false));
  mount->Release();
  const std::vector<host_v1::EffectCompletion> first = core_.Answers();
  ASSERT_EQ(1u, first.size());
  const auto* observed =
      std::get_if<host_v1::EffectCompletion::kSpaceObserved>(&first[0].result);
  ASSERT_NE(nullptr, observed);
  EXPECT_EQ(host_v1::SpaceObserved::kUnavailable, observed->kind.index());
  while (mount->PumpStep()) {
  }
  mount->Join();
  const std::vector<host_v1::EffectCompletion> answers = core_.Answers();
  ASSERT_EQ(2u, answers.size());
  EXPECT_EQ(2u, answers[1].token.value_or(host_v1::EffectToken()).serial);
  const auto* hidden =
      std::get_if<host_v1::EffectCompletion::kSpaceHidden>(&answers[1].result);
  ASSERT_NE(nullptr, hidden);
  EXPECT_EQ(host_v1::SpaceHideOutcome::kUnknown, hidden->outcome);
  mount.reset();
  shell_.RunAnyThreadTasks();
  EXPECT_EQ(2u, core_.Answers().size());
  EXPECT_TRUE(listener.calls.empty());
}

}  // namespace
}  // namespace phi_client::data_core
