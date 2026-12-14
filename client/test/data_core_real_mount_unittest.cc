// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The data core's mount in the client on the real core linked into the tests: a
// fresh account is mounted through the client's opener, initialized and closed,
// then mounted again without a second InitializeAccount; its rows and files are
// read back. The core's refusal of first rows that break InitializeAccount's
// rule ("each key except PIN_SCOPE and DEFAULT_SPACE_ROLE exactly once, with a
// value that the key accepts", phi_host.proto) is checked on the kernel
// directly. The times printed are measurements only.

#include <errno.h>
#include <fcntl.h>
#include <linux/prctl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/poll.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/mount_request.h"
#include "client/store/data_core/profile_answer.h"
#include "client/store/data_core_host.h"
#include "client/test/fake_shell_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/mount.h"
#include "datacore/runtime/phi_core_api.h"
#include "gtest/gtest.h"

namespace phi_client::data_core {
namespace {

namespace fs = std::filesystem;
using runtime::CoreStatus;
using runtime::Mount;

// Bounds of the test's own waits (a broken test ends; not product code).
constexpr auto kTestBound = std::chrono::seconds(60);
constexpr uint32_t kWaitMs = 500;
constexpr int kMaxPumps = 120;

// A canonical temporary directory ("The account lock refuses symbolic-link
// components", DC tests/bindings/runtime_probe.cc), removed at the end.
class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    std::error_code error;
    const fs::path base = fs::canonical(fs::temp_directory_path(error), error);
    std::string path = (base / "phi-d4-real-XXXXXX").string();
    if (!error && mkdtemp(path.data())) {
      path_ = path;
    }
  }
  ~TemporaryDirectory() {
    std::error_code error;
    if (!path_.empty()) {
      fs::remove_all(path_, error);
    }
  }
  TemporaryDirectory(const TemporaryDirectory&) = delete;
  TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
  const std::string& path() const { return path_; }

 private:
  std::string path_;
};

// Remembers the events of a mount pumped by the test itself.
class FlowSink : public runtime::EventSink {
 public:
  void OnMountReady(const host_v1::MountReady& v) override { ready = v; }
  void OnMountUnavailable(const host_v1::MountUnavailable& v) override {
    unavailable = v;
  }
  void OnCompleted(const host_v1::Completed& v) override {
    completed.push_back(v);
  }
  void OnEnded(const runtime::EndReport& end) override { ended = end; }

  std::optional<host_v1::MountReady> ready;
  std::optional<host_v1::MountUnavailable> unavailable;
  std::vector<host_v1::Completed> completed;
  std::optional<runtime::EndReport> ended;
};

template <class Done>
bool PumpUntil(Mount& mount, Done done) {
  for (int i = 0; i < kMaxPumps && !done(); ++i) {
    const Mount::PumpResult result = mount.PumpOnce(kWaitMs);
    if (result == Mount::PumpResult::kEnded ||
        result == Mount::PumpResult::kFailed) {
      break;
    }
  }
  return done();
}

const host_v1::Completed* CompletionOf(const FlowSink& sink, uint64_t ticket) {
  for (const host_v1::Completed& completed : sink.completed) {
    if (completed.ticket == ticket) {
      return &completed;
    }
  }
  return nullptr;
}

// Submits |submission| and pumps until its Completed.
const host_v1::Completed* RunSubmission(Mount& mount,
                                        FlowSink& sink,
                                        const host_v1::Submission& submission) {
  const Mount::SubmitResult submitted = mount.Submit(submission);
  if (submitted.status != CoreStatus::kOk) {
    return nullptr;
  }
  PumpUntil(mount, [&] { return CompletionOf(sink, submitted.ticket); });
  return CompletionOf(sink, submitted.ticket);
}

host_v1::Submission Read(host_v1::Family family) {
  host_v1::Submission submission;
  submission.work.emplace<host_v1::Submission::kRead>().family = family;
  return submission;
}

host_v1::Submission Execute(const std::string& store,
                            char operation,
                            host_v1::InitializeAccount init) {
  host_v1::Submission submission;
  host_v1::ExecuteCommand& execute =
      submission.work.emplace<host_v1::Submission::kExecute>();
  execute.operation = std::string(16, operation);
  execute.store = store;
  execute.command.emplace().kind.emplace<host_v1::Command::kInitializeAccount>(
      std::move(init));
  return submission;
}

bool Changed(const host_v1::Completed* completed) {
  const host_v1::Outcome* outcome =
      completed ? std::get_if<host_v1::Completed::kOutcome>(&completed->result)
                : nullptr;
  return outcome && outcome->kind.index() == host_v1::Outcome::kChanged;
}

// The kernel mounted on |directory| (the test pumps it).
struct DirectMount {
  FlowSink sink;
  std::unique_ptr<Mount> mount;

  explicit DirectMount(const std::string& account_dir) {
    DataCoreAccount account;
    account.storage_id = "default-account-id";
    account.guest = true;
    account.account_dir = account_dir;
    const host_v1::OpenRequest request = MountRequest(account, "staging");
    if (!MakeControlDirectory(request.control_directory)) {
      return;
    }
    Mount::OpenResult opened =
        Mount::Open(runtime::RealCoreApi(), request, sink, {});
    mount = std::move(opened.mount);
  }
  ~DirectMount() {
    if (!mount) {
      return;
    }
    mount->BeginClose(0);
    PumpUntil(*mount, [&] { return sink.ended.has_value(); });
    Mount::JoinStatus joined = Mount::JoinStatus::kRunning;
    for (int i = 0; i < kMaxPumps && joined == Mount::JoinStatus::kRunning;
         ++i) {
      joined = mount->JoinClose(kWaitMs);
    }
  }
  DirectMount(const DirectMount&) = delete;
  DirectMount& operator=(const DirectMount&) = delete;
};

// The real core, with the effect answers and closes counted.
class CountingCore final : public runtime::CoreApi {
 public:
  CoreStatus Info(std::string* out) override { return real_.Info(out); }
  CoreStatus PlannedIds(std::string_view submission,
                        std::string* out) override {
    return real_.PlannedIds(submission, out);
  }
  CoreStatus Open(std::string_view request, uint64_t* handle) override {
    return real_.Open(request, handle);
  }
  CoreStatus Submit(uint64_t handle,
                    std::string_view submission,
                    uint64_t* ticket) override {
    return real_.Submit(handle, submission, ticket);
  }
  CoreStatus CompleteEffect(uint64_t handle,
                            std::string_view completion) override {
    ++effect_answers;
    return real_.CompleteEffect(handle, completion);
  }
  CoreStatus Poll(uint64_t handle,
                  uint32_t wait_ms,
                  std::string* out) override {
    return real_.Poll(handle, wait_ms, out);
  }
  CoreStatus Cancel(uint64_t handle,
                    uint64_t ticket,
                    bool* cancelled) override {
    return real_.Cancel(handle, ticket, cancelled);
  }
  CoreStatus CancelMount(uint64_t handle) override {
    return real_.CancelMount(handle);
  }
  CoreStatus BeginClose(uint64_t handle, uint32_t deadline_ms) override {
    ++begin_closes;
    return real_.BeginClose(handle, deadline_ms);
  }
  CoreStatus JoinClose(uint64_t handle,
                       uint32_t wait_ms,
                       std::string* out) override {
    return real_.JoinClose(handle, wait_ms, out);
  }

  std::atomic<int> effect_answers{0};
  std::atomic<int> begin_closes{0};

 private:
  runtime::CoreApi& real_ = runtime::RealCoreApi();
};

// JoinClose until the worker is joined or the test's bound is reached.
Mount::JoinStatus JoinWithinBound(Mount& mount) {
  Mount::JoinStatus joined = Mount::JoinStatus::kRunning;
  for (int i = 0; i < kMaxPumps && joined == Mount::JoinStatus::kRunning; ++i) {
    joined = mount.JoinClose(kWaitMs);
  }
  return joined;
}

// On the real core: an account the core refuses
// deterministically (a request without no_legacy_source names a legacy
// source this build has none of: MountUnavailable NOT_ACTIVATED) is
// joined by the host without a close of its own. The worker
// ended by itself (DC worker.rs, unavailable: NotMounted); no effect is
// answered.
TEST(DataCoreRealMountTest, ARefusedMountIsJoinedWithoutAClose) {
  const TemporaryDirectory directory;
  ASSERT_FALSE(directory.path().empty());
  DataCoreAccount account;
  account.storage_id = "default-account-id";
  account.guest = true;
  account.account_dir = directory.path();
  host_v1::OpenRequest request = MountRequest(account, "staging");
  request.no_legacy_source = false;
  ASSERT_TRUE(MakeControlDirectory(request.control_directory));
  CountingCore core;
  FlowSink sink;
  Mount::OpenResult opened = Mount::Open(core, request, sink, {});
  ASSERT_EQ(CoreStatus::kOk, opened.status);
  ASSERT_NE(nullptr, opened.mount);
  Mount& mount = *opened.mount;
  ASSERT_TRUE(PumpUntil(mount, [&] { return sink.unavailable.has_value(); }));
  EXPECT_EQ(host_v1::MountFailure::kNotActivated,
            sink.unavailable.value_or(host_v1::MountUnavailable()).failure);

  EXPECT_EQ(Mount::JoinStatus::kJoined, JoinWithinBound(mount));

  EXPECT_EQ(std::optional<runtime::EndReport>(
                runtime::EndReport{false, host_v1::CloseReport::kNotMounted}),
            sink.ended);
  EXPECT_EQ(Mount::PumpResult::kEnded, mount.PumpOnce(0));
  EXPECT_EQ(0, core.effect_answers.load());
  EXPECT_EQ(0, core.begin_closes.load());
}

TEST(DataCoreRealMountTest,
     FirstRowsOutsideTheRuleAreRefusedAndTheClientsAccepted) {
  const TemporaryDirectory directory;
  ASSERT_FALSE(directory.path().empty());
  DirectMount direct(directory.path());
  ASSERT_NE(nullptr, direct.mount);
  ASSERT_TRUE(PumpUntil(*direct.mount, [&] {
    return direct.sink.ready || direct.sink.unavailable;
  }));
  ASSERT_TRUE(direct.sink.ready.has_value());
  const std::string store =
      direct.sink.ready.value_or(host_v1::MountReady()).store;
  const std::vector<host_v1::NativeProfile> profiles = {
      {"Default", "Person 1", false}};

  // Ten of the eleven: refused, nothing changes.
  host_v1::InitializeAccount ten = FirstRows(profiles, "Bookmarks", {});
  ten.preferences.pop_back();
  EXPECT_FALSE(Changed(
      RunSubmission(*direct.mount, direct.sink, Execute(store, '\x01', ten))));
  // A value of another kind (the layout mode as a boolean): refused.
  host_v1::InitializeAccount wrong = FirstRows(profiles, "Bookmarks", {});
  for (host_v1::EditSetting& setting : wrong.preferences) {
    if (setting.key == host_v1::SettingKey::kLayoutMode) {
      setting.value.emplace<host_v1::EditSetting::kBoolean>(true);
    }
  }
  EXPECT_FALSE(Changed(RunSubmission(*direct.mount, direct.sink,
                                     Execute(store, '\x02', wrong))));
  // The client's first rows: accepted.
  EXPECT_TRUE(Changed(RunSubmission(
      *direct.mount, direct.sink,
      Execute(store, '\x03', FirstRows(profiles, "Bookmarks", {})))));
}

class RealOpenerTest : public testing::Test {
 protected:
  DataCoreHost Host() {
    DataCoreHost host;
    host.list_profiles_json = [] {
      return std::string(R"([{"id":"Default","name":"Person 1","loaded":true},)"
                         R"({"id":"Profile 1","name":"Work","loaded":false}])");
    };
    host.post_from_any_thread = [this](DataCoreTask task, void* context) {
      const bool posted = shell_.PostTaskFromAnyThread(task, context);
      std::lock_guard<std::mutex> lock(mutex_);
      posted_.notify_all();
      return posted;
    };
    host.backend = "staging";
    return host;
  }

  // Runs the posted drains (the UI thread) until |log| says |line|.
  bool RunUiUntilLogged(const std::string& line, std::string* log) {
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < kTestBound) {
      {
        std::unique_lock<std::mutex> lock(mutex_);
        posted_.wait_for(lock, std::chrono::milliseconds(kWaitMs),
                         [&] { return shell_.AnyThreadTaskCount() > 0; });
      }
      testing::internal::CaptureStderr();
      shell_.RunAnyThreadTasks();
      *log += testing::internal::GetCapturedStderr();
      if (log->find(line) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

  std::mutex mutex_;
  std::condition_variable posted_;
  FakeShellHost shell_;
  MountRegistry registry_;
};

int64_t MsSince(std::chrono::steady_clock::time_point start) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - start)
      .count();
}

TEST_F(RealOpenerTest, AFreshAccountIsInitializedOnceAndClosed) {
  const TemporaryDirectory directory;
  ASSERT_FALSE(directory.path().empty());
  DataCoreAccount account;
  account.storage_id = "default-account-id";
  account.guest = true;
  account.account_dir = directory.path();
  account.root_title = "Bookmarks";
  SpaceInfo built_in;
  built_in.id = "built-in";
  const std::string control = directory.path() + "/dataCore";

  // A fresh account: ready, then initialized by the drains.
  auto start = std::chrono::steady_clock::now();
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenDataCoreSpaceSourceOn(
      runtime::RealCoreApi(), registry_, account, Host(), built_in);
  std::string log = testing::internal::GetCapturedStderr();
  const int64_t first_wait = MsSince(start);
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure()) << log;
  ASSERT_TRUE(RunUiUntilLogged("data core: account initialized", &log)) << log;
  start = std::chrono::steady_clock::now();
  source.reset();
  registry_.WaitForClosed(control);
  const int64_t close = MsSince(start);
  shell_.RunAnyThreadTasks();

  // The files the core keeps in the directory the client made.
  for (const char* name : {"account.lock", "control.sqlite", "data.sqlite"}) {
    EXPECT_TRUE(fs::exists(fs::path(control) / name)) << name;
  }

  // A second start: ready again, and no second InitializeAccount.
  start = std::chrono::steady_clock::now();
  testing::internal::CaptureStderr();
  source = OpenDataCoreSpaceSourceOn(runtime::RealCoreApi(), registry_, account,
                                     Host(), built_in);
  log = testing::internal::GetCapturedStderr();
  const int64_t second_wait = MsSince(start);
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure()) << log;
  ASSERT_TRUE(RunUiUntilLogged("data core: the account is initialized", &log))
      << log;
  EXPECT_EQ(std::string::npos, log.find("account initialized")) << log;
  source.reset();
  registry_.WaitForClosed(control);
  shell_.RunAnyThreadTasks();
  std::printf(
      "[ D4 ] start-up wait: fresh %lld ms, second %lld ms; "
      "close %lld ms\n",
      static_cast<long long>(first_wait), static_cast<long long>(second_wait),
      static_cast<long long>(close));

  // The rows, read back on the kernel: eleven settings, the two Profiles.
  DirectMount direct(directory.path());
  ASSERT_NE(nullptr, direct.mount);
  ASSERT_TRUE(PumpUntil(*direct.mount, [&] {
    return direct.sink.ready || direct.sink.unavailable;
  }));
  const host_v1::Completed* settings = RunSubmission(
      *direct.mount, direct.sink, Read(host_v1::Family::kSettings));
  ASSERT_NE(nullptr, settings);
  const host_v1::Snapshot* snapshot =
      std::get_if<host_v1::Completed::kSnapshot>(&settings->result);
  ASSERT_NE(nullptr, snapshot);
  const host_v1::SettingsSnapshot* rows =
      std::get_if<host_v1::Snapshot::kSettings>(&snapshot->content);
  ASSERT_NE(nullptr, rows);
  EXPECT_EQ(11u, rows->settings.size());
  const host_v1::Completed* profiles = RunSubmission(
      *direct.mount, direct.sink, Read(host_v1::Family::kProfiles));
  ASSERT_NE(nullptr, profiles);
  snapshot = std::get_if<host_v1::Completed::kSnapshot>(&profiles->result);
  ASSERT_NE(nullptr, snapshot);
  const host_v1::ProfilesSnapshot* listed =
      std::get_if<host_v1::Snapshot::kProfiles>(&snapshot->content);
  ASSERT_NE(nullptr, listed);
  std::vector<std::string> ids;
  ids.reserve(listed->profiles.size());
  for (const host_v1::ProfileRow& row : listed->profiles) {
    ids.push_back(row.id);
  }
  EXPECT_EQ((std::vector<std::string>{"Default", "Profile 1"}), ids);
}

// A mount refused for a busy account lock holds nothing that a second open
// of the same directory needs: once the lock is free, that open mounts while
// the failed source is still held, with no wait ("Try Again"
// replaces the failed source only after the new one is open). The
// core takes the lock with flock LOCK_EX | LOCK_NB and does not retry a busy
// one (DC crates/phi-store/src/locking.rs, crates/phi-runtime/src/
// worker.rs); a second open file description of this process conflicts.
TEST_F(RealOpenerTest,
       ABusyAccountLockFailsAndASecondOpenAfterItsReleaseMounts) {
  const TemporaryDirectory directory;
  ASSERT_FALSE(directory.path().empty());
  DataCoreAccount account;
  account.storage_id = "default-account-id";
  account.guest = true;
  account.account_dir = directory.path();
  account.root_title = "Bookmarks";
  SpaceInfo built_in;
  built_in.id = "built-in";
  const std::string control = directory.path() + "/dataCore";
  // An account the core made: its directory and lock file exist.
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> made = OpenDataCoreSpaceSourceOn(
      runtime::RealCoreApi(), registry_, account, Host(), built_in);
  std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, made);
  ASSERT_EQ(StoreOpenFailure::kNone, made->OpenFailure()) << log;
  ASSERT_TRUE(RunUiUntilLogged("data core: account initialized", &log)) << log;
  made.reset();
  registry_.WaitForClosed(control);
  shell_.RunAnyThreadTasks();

  const std::string lock_path = control + "/account.lock";
  const int lock_fd = open(lock_path.c_str(), O_RDWR | O_CLOEXEC);
  ASSERT_LE(0, lock_fd) << std::strerror(errno);
  ASSERT_EQ(0, flock(lock_fd, LOCK_EX | LOCK_NB)) << std::strerror(errno);

  auto start = std::chrono::steady_clock::now();
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> failed = OpenDataCoreSpaceSourceOn(
      runtime::RealCoreApi(), registry_, account, Host(), built_in);
  log = testing::internal::GetCapturedStderr();
  const int64_t busy_wait = MsSince(start);
  ASSERT_NE(nullptr, failed);
  EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable, failed->OpenFailure())
      << log;
  EXPECT_NE(std::string::npos, log.find("LOCK_BUSY")) << log;

  close(lock_fd);
  start = std::chrono::steady_clock::now();
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> again = OpenDataCoreSpaceSourceOn(
      runtime::RealCoreApi(), registry_, account, Host(), built_in);
  log = testing::internal::GetCapturedStderr();
  const int64_t again_wait = MsSince(start);
  ASSERT_NE(nullptr, again);
  EXPECT_EQ(StoreOpenFailure::kNone, again->OpenFailure()) << log;
  EXPECT_EQ(std::string::npos, log.find("waiting for the account's last mount"))
      << log;
  std::printf("[ D21 ] busy lock: failed after %lld ms; open again %lld ms\n",
              static_cast<long long>(busy_wait),
              static_cast<long long>(again_wait));
  failed.reset();
  again.reset();
  registry_.WaitForClosed(control);
  shell_.RunAnyThreadTasks();
}

// --- The account lock after a kill ---

// The helper process: it runs only when the parent test names the account
// directory and the pipe it reports on.
constexpr char kHolderDirEnv[] = "PHI_DATA_CORE_HOLDER_DIR";
constexpr char kHolderFdEnv[] = "PHI_DATA_CORE_HOLDER_FD";
// The descriptor the helper writes "ready" to.
constexpr int kHolderFd = 3;
// How long the parent waits for the helper's "ready" (a test bound).
constexpr int kHolderReadyBoundMs = 60000;

// The helper: opens the account through the client's opener, waits until
// InitializeAccount changed it (ready, first rows), says so with one byte
// and then holds the mount until it is killed. Skipped in a normal run.
TEST_F(RealOpenerTest, HolderForTheKilledProcessTest) {
  const char* dir = getenv(kHolderDirEnv);
  const char* fd = getenv(kHolderFdEnv);
  if (!dir || !fd) {
    GTEST_SKIP() << "the helper of AnAccountOfAKilledProcessOpensAgain";
  }
  // Never outlive the test that started this process.
  prctl(PR_SET_PDEATHSIG, SIGKILL);
  if (getppid() == 1) {
    _exit(1);
  }
  DataCoreAccount account;
  account.storage_id = "default-account-id";
  account.guest = true;
  account.account_dir = dir;
  account.root_title = "Bookmarks";
  SpaceInfo built_in;
  built_in.id = "built-in";
  // The start-up wait may already initialize the account: its lines count.
  testing::internal::CaptureStderr();
  std::unique_ptr<SpaceSource> source = OpenDataCoreSpaceSourceOn(
      runtime::RealCoreApi(), registry_, account, Host(), built_in);
  std::string log = testing::internal::GetCapturedStderr();
  ASSERT_NE(nullptr, source);
  ASSERT_EQ(StoreOpenFailure::kNone, source->OpenFailure()) << log;
  ASSERT_TRUE(RunUiUntilLogged("data core: account initialized", &log)) << log;
  const char ready = 'r';
  ASSERT_EQ(1, write(atoi(fd), &ready, 1));
  for (;;) {
    pause();
  }
}

// A process that held the account is killed without a close; the account
// opens again in this process, and the Space the dead process created is
// there. The helper is this test binary itself, started by exec (never a
// fork into the core without exec: its threads and allocator locks).
TEST(DataCoreRealMountTest, AnAccountOfAKilledProcessOpensAgain) {
  const TemporaryDirectory directory;
  ASSERT_FALSE(directory.path().empty());
  std::error_code error;
  const std::string self = fs::read_symlink("/proc/self/exe", error).string();
  ASSERT_FALSE(error) << error.message();

  int fds[2] = {-1, -1};
  ASSERT_EQ(0, pipe2(fds, O_CLOEXEC));
  if (fds[1] == kHolderFd) {
    // dup2 onto itself would keep FD_CLOEXEC (older glibc): move it away.
    const int moved = fcntl(fds[1], F_DUPFD_CLOEXEC, kHolderFd + 1);
    ASSERT_LE(0, moved);
    close(fds[1]);
    fds[1] = moved;
  }
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  // dup2 onto another number leaves the copy open across the exec.
  posix_spawn_file_actions_adddup2(&actions, fds[1], kHolderFd);
  std::vector<std::string> env_strings = {
      std::string(kHolderDirEnv) + "=" + directory.path(),
      std::string(kHolderFdEnv) + "=" + std::to_string(kHolderFd)};
  std::vector<char*> envp;
  // Not the parent's gtest settings: a shard or an output file of the
  // parent would make the helper skip or overwrite the report.
  for (char** var = environ; *var; ++var) {
    if (std::string_view(*var).substr(0, 6) != "GTEST_") {
      envp.push_back(*var);
    }
  }
  for (std::string& var : env_strings) {
    envp.push_back(var.data());
  }
  envp.push_back(nullptr);
  std::string filter =
      "--gtest_filter=RealOpenerTest.HolderForTheKilledProcessTest";
  std::vector<char*> argv = {const_cast<char*>(self.c_str()), filter.data(),
                             nullptr};
  pid_t pid = 0;
  const int spawned = posix_spawn(&pid, self.c_str(), &actions, nullptr,
                                  argv.data(), envp.data());
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  ASSERT_EQ(0, spawned);

  // "ready", or end-of-file when the helper died first.
  pollfd ready_fd = {fds[0], POLLIN, 0};
  const int polled = poll(&ready_fd, 1, kHolderReadyBoundMs);
  char ready = 0;
  const ssize_t got = polled == 1 ? read(fds[0], &ready, 1) : -1;
  close(fds[0]);
  // While the helper lives, it holds the core's lock (DC
  // crates/phi-store/src/locking.rs: flock LOCK_EX | LOCK_NB on
  // account.lock): a second taker is refused.
  const std::string lock_path = directory.path() + "/dataCore/account.lock";
  const int lock_fd = open(lock_path.c_str(), O_RDWR | O_CLOEXEC);
  const int locked = lock_fd >= 0 ? flock(lock_fd, LOCK_EX | LOCK_NB) : -1;
  const int lock_errno = locked == -1 ? errno : 0;
  if (lock_fd >= 0) {
    close(lock_fd);  // Drops a lock this test took by mistake.
  }
  kill(pid, SIGKILL);
  int status = 0;
  ASSERT_EQ(pid, waitpid(pid, &status, 0));
  ASSERT_EQ(1, got) << "the helper died or did not get ready (poll " << polled
                    << ")";
  EXPECT_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
  EXPECT_EQ(-1, locked) << "the helper did not hold " << lock_path;
  EXPECT_EQ(EWOULDBLOCK, lock_errno) << std::strerror(lock_errno);

  // The lock of the dead process is taken over: the mount becomes ready.
  DirectMount direct(directory.path());
  ASSERT_NE(nullptr, direct.mount);
  ASSERT_TRUE(PumpUntil(*direct.mount, [&] {
    return direct.sink.ready || direct.sink.unavailable;
  }));
  ASSERT_TRUE(direct.sink.ready.has_value())
      << "refused: "
      << MountFailureName(
             direct.sink.unavailable.value_or(host_v1::MountUnavailable())
                 .failure);
  const host_v1::Completed* spaces =
      RunSubmission(*direct.mount, direct.sink, Read(host_v1::Family::kSpaces));
  ASSERT_NE(nullptr, spaces);
  const host_v1::Snapshot* snapshot =
      std::get_if<host_v1::Completed::kSnapshot>(&spaces->result);
  ASSERT_NE(nullptr, snapshot);
  const host_v1::SpacesSnapshot* rows =
      std::get_if<host_v1::Snapshot::kSpaces>(&snapshot->content);
  ASSERT_NE(nullptr, rows);
  // The account was empty before the helper: its one Space came from
  // InitializeAccount there, and it is the default.
  ASSERT_EQ(1u, rows->spaces.size());
  EXPECT_FALSE(rows->spaces[0].id.empty());
  EXPECT_EQ(rows->spaces[0].id, rows->default_space);
  std::printf("[ D4b ] after the kill: Space %s \"%s\"\n",
              rows->spaces[0].id.c_str(), rows->spaces[0].name.c_str());
}

// --- A close with an effect unanswered ---

// How long the test pumps and joins after begin_close while the effect is
// held (a test bound, not product code).
constexpr auto kHeldCloseBound = std::chrono::seconds(5);

// Keeps every profile effect's reply unanswered.
class HoldingProfiles final : public runtime::ProfileEffects {
 public:
  void ObserveProfiles(const host_v1::EffectToken&,
                       const host_v1::Empty&,
                       runtime::EffectReply reply) override {
    Hold("observe_profiles", reply);
  }
  void CheckProfileNames(const host_v1::EffectToken&,
                         const host_v1::CheckProfileNames&,
                         runtime::EffectReply reply) override {
    Hold("check_profile_names", reply);
  }
  void CreateProfile(const host_v1::EffectToken&,
                     const host_v1::CreateProfile&,
                     runtime::EffectReply reply) override {
    Hold("create_profile", reply);
  }
  void CompareProfileNames(const host_v1::EffectToken&,
                           const host_v1::CompareProfileNames&,
                           runtime::EffectReply reply) override {
    Hold("compare_profile_names", reply);
  }
  void RenameProfile(const host_v1::EffectToken&,
                     const host_v1::RenameProfile&,
                     runtime::EffectReply reply) override {
    Hold("rename_profile", reply);
  }
  void ObserveProfile(const host_v1::EffectToken&,
                      const host_v1::ObserveProfile&,
                      runtime::EffectReply reply) override {
    Hold("observe_profile", reply);
  }
  void DeleteProfile(const host_v1::EffectToken&,
                     const host_v1::DeleteProfile&,
                     runtime::EffectReply reply) override {
    Hold("delete_profile", reply);
  }

  std::vector<std::string> kinds;
  std::vector<runtime::EffectReply> replies;

 private:
  void Hold(const char* kind, const runtime::EffectReply& reply) {
    kinds.emplace_back(kind);
    replies.push_back(reply);
  }
};

// Pumps for at most |bound| until the mount ended, then joins (within the
// test's bound).
Mount::JoinStatus CloseWithin(Mount& mount,
                              FlowSink& sink,
                              std::chrono::steady_clock::duration bound) {
  const auto start = std::chrono::steady_clock::now();
  while (!sink.ended && std::chrono::steady_clock::now() - start < bound) {
    const Mount::PumpResult result = mount.PumpOnce(kWaitMs);
    if (result == Mount::PumpResult::kEnded ||
        result == Mount::PumpResult::kFailed) {
      break;
    }
  }
  return JoinWithinBound(mount);
}

TEST(DataCoreRealMountTest, ACloseWithAProfileEffectUnanswered) {
  const TemporaryDirectory directory;
  ASSERT_FALSE(directory.path().empty());
  DataCoreAccount account;
  account.storage_id = "default-account-id";
  account.guest = true;
  account.account_dir = directory.path();
  const host_v1::OpenRequest request = MountRequest(account, "staging");
  ASSERT_TRUE(MakeControlDirectory(request.control_directory));
  CountingCore core;
  FlowSink sink;
  HoldingProfiles profiles;
  runtime::Handlers handlers;
  handlers.profiles = &profiles;
  Mount::OpenResult opened = Mount::Open(core, request, sink, handlers);
  ASSERT_NE(nullptr, opened.mount);
  Mount& mount = *opened.mount;
  // A fresh account asks for the profile list after Ready.
  ASSERT_TRUE(PumpUntil(mount, [&] { return !profiles.kinds.empty(); }));
  ASSERT_TRUE(sink.ready.has_value());
  ASSERT_EQ((std::vector<std::string>{"observe_profiles"}), profiles.kinds);

  // What the core does (measured 2026-12-11: joined in 4 ms): it does not
  // wait for the effect. The close checkpoint is taken, the end is CLEAN
  // and closed by the host, and the effect, never answered, is dead: a
  // late answer is refused (phi_host.proto, Effect: "An effect with no
  // answer when the mount closes is never answered").
  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(CoreStatus::kOk, mount.BeginClose(0));
  EXPECT_EQ(Mount::JoinStatus::kJoined,
            CloseWithin(mount, sink, kHeldCloseBound));
  std::printf("[ D4b ] close with observe_profiles unanswered: %lld ms\n",
              static_cast<long long>(MsSince(start)));
  EXPECT_EQ(std::optional<runtime::EndReport>(
                runtime::EndReport{true, host_v1::CloseReport::kClean}),
            sink.ended);
  EXPECT_EQ(0, core.effect_answers.load());
  runtime::EffectResult late;
  late.emplace<host_v1::EffectCompletion::kProfiles>(
      ProfileAnswer(std::string()));
  EXPECT_EQ(CoreStatus::kInvalidHandle,
            profiles.replies[0].Answer(std::move(late)));
}

}  // namespace
}  // namespace phi_client::data_core
