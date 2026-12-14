// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sync of a data core mount in the client: a scripted core (FakeCoreApi),
// the shell's PostTaskFromAnyThread (FakeShellHost: the UI thread is the
// test's), a sequence the test runs by hand, and fakes of the `http` port and
// the device key vault. The pump runs on the test's thread (start_thread
// false). The contract: datacore/sync/sync_router.h, key_effects.h,
// sync_state.h, setup_flow.h, and the setup handle.

#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "client/store/data_core/account_sync.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core/mount_request.h"
#include "client/store/data_core/sync_host.h"
#include "client/store/data_core/sync_sequence.h"
#include "client/store/data_core_host.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/test/fake_shell_host.h"
#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/fake_core_api.h"
#include "datacore/sync/cleanup_work.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/pane_work.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/secret.h"
#include "datacore/sync/setup_flow.h"
#include "datacore/sync/sync_state.h"
#include "gtest/gtest.h"

namespace phi_client::data_core {
namespace {

namespace fs = std::filesystem;
using runtime::CoreStatus;
using runtime::FakeCoreApi;
using Event = host_v1::Event;
using sync::HttpCall;
using sync::HttpResult;
using sync::KeyRead;
using sync::SyncState;

const std::string kStore(16, '\x07');
// A fake recovery code (no real secret).
constexpr char kCode[] = "fake-code-for-the-test";

template <size_t Index, class Member>
std::string EventBytes(Member member) {
  Event event;
  event.kind.emplace<Index>(std::move(member));
  return host_v1::Encode(event);
}

FakeCoreApi::Answer Poll(std::string bytes) {
  FakeCoreApi::Answer answer;
  answer.bytes = std::move(bytes);
  return answer;
}

std::string Ready() {
  host_v1::MountReady ready;
  ready.store = kStore;
  return EventBytes<Event::kMountReady>(ready);
}

std::string CompletedBytes(host_v1::Completed completed) {
  return EventBytes<Event::kCompleted>(std::move(completed));
}

// The SETTINGS read of an account that has its first rows.
std::string SettingsListed(uint64_t ticket) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  host_v1::Snapshot& snapshot =
      completed.result.emplace<host_v1::Completed::kSnapshot>();
  snapshot.store = kStore;
  host_v1::SettingRow row;
  row.key = host_v1::SettingKey::kTheme;
  row.value.emplace<host_v1::SettingRow::kText>("default");
  snapshot.content.emplace<host_v1::Snapshot::kSettings>().settings.push_back(
      row);
  return CompletedBytes(std::move(completed));
}

std::string Closed() {
  host_v1::Closed closed;
  closed.report = host_v1::CloseReport::kClean;
  return EventBytes<Event::kClosed>(closed);
}

host_v1::Event SyncStatusEvent(host_v1::SyncStatus status) {
  host_v1::SyncStatusChanged changed;
  changed.status = status;
  host_v1::Event event;
  event.kind.emplace<Event::kSync>(changed);
  return event;
}

std::string SyncStatusBytes(host_v1::SyncStatus status) {
  return host_v1::Encode(SyncStatusEvent(status));
}

std::string JoinResultBytes(std::vector<host_v1::Event> undelivered = {}) {
  host_v1::JoinResult result;
  result.report = host_v1::CloseReport::kClean;
  result.undelivered = std::move(undelivered);
  return host_v1::Encode(result);
}

host_v1::EffectToken Token(uint64_t serial) {
  host_v1::EffectToken token;
  token.mount = 1;
  token.serial = serial;
  return token;
}

std::string HttpEffect(uint64_t serial, const std::string& path) {
  host_v1::Effect effect;
  effect.token = Token(serial);
  host_v1::HttpRequest& request = effect.kind.emplace<host_v1::Effect::kHttp>();
  request.method = host_v1::HttpMethod::kGet;
  request.path = path;
  return EventBytes<Event::kEffect>(effect);
}

std::string StreamEffect(uint64_t serial, const std::string& path) {
  host_v1::Effect effect;
  effect.token = Token(serial);
  effect.kind.emplace<host_v1::Effect::kOpenInvalidationStream>().path = path;
  return EventBytes<Event::kEffect>(effect);
}

std::string ReadDeviceKeyEffect(uint64_t serial) {
  host_v1::Effect effect;
  effect.token = Token(serial);
  effect.kind.emplace<host_v1::Effect::kReadDeviceKey>();
  return EventBytes<Event::kEffect>(effect);
}

std::string DevicesListed(uint64_t ticket,
                          host_v1::AccountDevicesOutcome outcome =
                              host_v1::AccountDevicesOutcome::kListed) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  auto& answer =
      completed.result.emplace<host_v1::Completed::kAccountDevices>();
  answer.outcome = outcome;
  if (outcome == host_v1::AccountDevicesOutcome::kListed) {
    host_v1::AccountDevice device;
    device.id = "dev-a";
    device.name = "Laptop";
    device.platform = "linux";
    device.this_device = true;
    answer.devices.push_back(device);
  }
  return CompletedBytes(std::move(completed));
}

std::string RequestsListed(uint64_t ticket,
                           const std::vector<std::string>& ids = {}) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  auto& answer = completed.result.emplace<host_v1::Completed::kJoinRequests>();
  answer.outcome = host_v1::JoinRequestsOutcome::kListed;
  for (const std::string& id : ids) {
    host_v1::PendingJoinRequest request;
    request.request_id = id;
    answer.requests.push_back(request);
  }
  return CompletedBytes(std::move(completed));
}

std::string SetupStateBytes(uint64_t ticket, host_v1::SetupStage stage) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kSetupState>().stage = stage;
  return CompletedBytes(std::move(completed));
}

std::string StartOverNoticeBytes() {
  Event event;
  event.kind.emplace<Event::kStartOverNotice>();
  return host_v1::Encode(event);
}

// The kind index of each submission the core took, in order.
std::vector<size_t> SubmittedKinds(const FakeCoreApi& api) {
  std::vector<size_t> kinds;
  for (const FakeCoreApi::Call& call : api.CallsOf("Submit")) {
    const std::optional<host_v1::Submission> submission =
        host_v1::Decode<host_v1::Submission>(call.bytes);
    kinds.push_back(submission ? submission->work.index() : 0);
  }
  return kinds;
}

size_t CountKind(const FakeCoreApi& api, size_t kind) {
  size_t count = 0;
  for (size_t submitted : SubmittedKinds(api)) {
    count += submitted == kind;
  }
  return count;
}

// A SyncSequence the test runs on its own thread; Post from any thread.
class ManualSequence final : public sync::SyncSequence {
 public:
  bool Post(std::function<void()> task) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (refuse) {
      return false;
    }
    tasks_.push_back(std::move(task));
    return true;
  }
  // Runs what was posted, and what that posts, until nothing is left.
  void RunAll() {
    for (;;) {
      std::function<void()> task;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (tasks_.empty()) {
          return;
        }
        task = std::move(tasks_.front());
        tasks_.pop_front();
      }
      task();
    }
  }
  size_t pending() {
    std::lock_guard<std::mutex> lock(mutex_);
    return tasks_.size();
  }
  bool refuse = false;

 private:
  std::mutex mutex_;
  std::deque<std::function<void()>> tasks_;
};

// What the fake ports saw; shared with the test, so that it outlives them.
struct PortLog {
  std::mutex mutex;
  std::vector<HttpCall> calls;
  std::vector<std::function<void(HttpResult)>> http_done;
  std::vector<bool> reads;  // Each Read's |create|.
  // The reads of each vault, by the order the vaults were made.
  std::vector<int> reads_by_vault;
  std::vector<std::function<void(KeyRead)>> vault_done;
  int ports_made = 0;
  int vaults_made = 0;
  bool http_destroyed = false;
  bool vault_destroyed = false;
  // The stream port: what it saw, in order ("open <path>",
  // "close <id>", "destroyed").
  std::vector<std::string> stream_log;
  int streams_made = 0;
  // Each opened connection's events, in order.
  std::vector<std::shared_ptr<sync::StreamEvents>> stream_events;
  std::thread::id vault_destroyed_on;
};

class FakeHttpPort final : public sync::HttpPort {
 public:
  explicit FakeHttpPort(std::shared_ptr<PortLog> log) : log_(std::move(log)) {}
  ~FakeHttpPort() override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->http_destroyed = true;
  }
  void Send(HttpCall call, std::function<void(HttpResult)> done) override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->calls.push_back(std::move(call));
    log_->http_done.push_back(std::move(done));
  }

 private:
  const std::shared_ptr<PortLog> log_;
};

class FakeVault final : public sync::DeviceKeyVault {
 public:
  explicit FakeVault(std::shared_ptr<PortLog> log)
      : log_(std::move(log)), index_(Register(*log_)) {}
  ~FakeVault() override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->vault_destroyed = true;
    log_->vault_destroyed_on = std::this_thread::get_id();
  }
  void Read(bool create, std::function<void(KeyRead)> done) override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->reads.push_back(create);
    ++log_->reads_by_vault[index_];
    log_->vault_done.push_back(std::move(done));
  }

 private:
  static size_t Register(PortLog& log) {
    std::lock_guard<std::mutex> lock(log.mutex);
    log.reads_by_vault.push_back(0);
    return log.reads_by_vault.size() - 1;
  }

  const std::shared_ptr<PortLog> log_;
  const size_t index_;
};

class FakeStreamPort final : public sync::StreamPort {
 public:
  explicit FakeStreamPort(std::shared_ptr<PortLog> log)
      : log_(std::move(log)) {}
  ~FakeStreamPort() override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->stream_log.push_back("destroyed");
  }
  uint64_t Open(HttpCall call,
                std::shared_ptr<sync::StreamEvents> events) override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->stream_log.push_back("open " + call.path);
    log_->stream_events.push_back(events);
    events_.push_back(std::move(events));
    return events_.size();
  }
  void Close(uint64_t id) override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->stream_log.push_back("close " + std::to_string(id));
  }

 private:
  const std::shared_ptr<PortLog> log_;
  std::vector<std::shared_ptr<sync::StreamEvents>> events_;
};

KeyRead Found() {
  std::array<uint8_t, 32> key{};
  key.fill(0x5a);
  KeyRead read;
  read.status = KeyRead::Status::kFound;
  read.key = sync::SecretBytes(std::span<const uint8_t>(key));
  return read;
}

KeyRead Unreadable() {
  KeyRead read;
  read.status = KeyRead::Status::kUnreadable;
  return read;
}

HttpResult Answered() {
  HttpResult result;
  result.responded = true;
  result.status = 200;
  result.body = "{}";
  return result;
}

class RecordingListener final : public MountListener {
 public:
  void OnCompleted(const host_v1::Completed& completed) override {
    if (on_completed) {
      on_completed(completed);
    }
    tickets.push_back(completed.ticket);
  }
  std::function<void(const host_v1::Completed&)> on_completed;
  std::vector<uint64_t> tickets;
};

class SyncHostTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_sync_host_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override { fs::remove_all(root_); }

  DataCoreAccount Account(bool guest = false) const {
    DataCoreAccount account;
    account.storage_id = guest ? "default-account-id" : "account-1";
    account.guest = guest;
    account.account_dir = root_.string();
    account.root_title = "Bookmarks";
    return account;
  }

  std::shared_ptr<SyncHostConfig> Config() {
    auto config = std::make_shared<SyncHostConfig>();
    std::shared_ptr<PortLog> log = log_;
    config->make_http = [log]() -> std::unique_ptr<sync::HttpPort> {
      {
        std::lock_guard<std::mutex> lock(log->mutex);
        ++log->ports_made;
      }
      return std::make_unique<FakeHttpPort>(log);
    };
    config->make_vault =
        [log](const DataCoreAccount&) -> std::unique_ptr<sync::DeviceKeyVault> {
      {
        std::lock_guard<std::mutex> lock(log->mutex);
        ++log->vaults_made;
      }
      return std::make_unique<FakeVault>(log);
    };
    config->make_stream = [log]() -> std::unique_ptr<sync::StreamPort> {
      {
        std::lock_guard<std::mutex> lock(log->mutex);
        ++log->streams_made;
      }
      return std::make_unique<FakeStreamPort>(log);
    };
    config->sequence = &sequence_;
    config->device_name = [this] { return device_name_; };
    config->note = [this](const std::string& line) {
      std::lock_guard<std::mutex> lock(log_->mutex);
      notes_.push_back(line);
    };
    return config;
  }

  DataCoreHost Host(std::shared_ptr<SyncHostConfig> config) {
    DataCoreHost host;
    host.list_profiles_json = [] {
      return std::string(R"([{"id":"Default","name":"Person 1",)"
                         R"("loaded":true}])");
    };
    host.post_from_any_thread = [this](DataCoreTask task, void* context) {
      return shell_.PostTaskFromAnyThread(task, context);
    };
    host.backend = "staging";
    host.sync = std::move(config);
    return host;
  }

  std::shared_ptr<DataCoreMount> Open(DataCoreAccount account,
                                      DataCoreHost host) {
    DataCoreMount::Options options;
    options.api = &api_;
    options.account = std::move(account);
    options.host = std::move(host);
    options.registry = &registry_;
    options.start_thread = false;
    std::string why;
    return DataCoreMount::Open(std::move(options), &why);
  }

  std::shared_ptr<DataCoreMount> OpenWithSync() {
    return Open(Account(), Host(Config()));
  }

  // Pumps what was queued, then runs the UI thread's tasks.
  void Settle(DataCoreMount& mount) {
    for (int i = 0; i < 3; ++i) {
      for (int j = 0; j < 8; ++j) {
        mount.PumpStep();
      }
      shell_.RunAnyThreadTasks();
    }
  }

  // Ready, the SETTINGS read (ticket 1) answered with rows: initialized.
  void MountAndInitialize(DataCoreMount& mount) {
    api_.QueuePoll(Poll(Ready()));
    Settle(mount);
    api_.QueuePoll(Poll(SettingsListed(1)));
    Settle(mount);
  }

  // The ticket of the last submission the core took (it counts from 1).
  uint64_t LastTicket() const { return api_.CallsOf("Submit").size(); }

  // The kinds submitted since the last call of this.
  std::vector<size_t> NewKinds() {
    std::vector<size_t> kinds = SubmittedKinds(api_);
    kinds.erase(kinds.begin(),
                kinds.begin() + static_cast<std::ptrdiff_t>(seen_));
    seen_ += kinds.size();
    return kinds;
  }

  void Push(DataCoreMount& mount, std::string bytes) {
    api_.QueuePoll(Poll(std::move(bytes)));
    Settle(mount);
  }

  // A mount with its sync ready: approvals are possible.
  std::shared_ptr<DataCoreMount> OpenReady() {
    std::shared_ptr<DataCoreMount> mount = OpenWithSync();
    MountAndInitialize(*mount);
    Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
    NewKinds();
    return mount;
  }

  // A pane whose first reads of the devices and the requests are answered.
  std::unique_ptr<SyncPaneHandle> OpenDrainedPane(DataCoreMount& mount) {
    std::unique_ptr<SyncPaneHandle> pane = mount.sync_host()->OpenPane();
    Push(mount, DevicesListed(LastTicket()));
    Push(mount, RequestsListed(LastTicket()));
    NewKinds();
    return pane;
  }

  // Closes |mount| on this thread: Release, Closed, the join.
  void EndOnThisThread(DataCoreMount& mount,
                       std::vector<host_v1::Event> undelivered = {}) {
    mount.Release();
    api_.QueuePoll(Poll(Closed()));
    while (mount.PumpStep()) {
    }
    FakeCoreApi::Answer joined;
    joined.bytes = JoinResultBytes(std::move(undelivered));
    api_.QueueJoin(joined);
    mount.Join();
    shell_.RunAnyThreadTasks();
  }

  // Runs a marker task on |sequence| and waits for it: every task posted
  // before has run. Returns the sequence's thread.
  static std::thread::id Flush(ThreadSyncSequence& sequence) {
    // Shared with the task: it may run after a wait that gave up.
    struct Ran {
      std::mutex mutex;
      std::condition_variable done;
      std::optional<std::thread::id> id;
    };
    auto ran = std::make_shared<Ran>();
    if (!sequence.Post([ran] {
          std::lock_guard<std::mutex> lock(ran->mutex);
          ran->id = std::this_thread::get_id();
          ran->done.notify_all();
        })) {
      ADD_FAILURE() << "the sequence refused the flush";
      return std::thread::id();
    }
    std::unique_lock<std::mutex> lock(ran->mutex);
    // Test bound only.
    if (!ran->done.wait_for(lock, std::chrono::seconds(20),
                            [&] { return ran->id.has_value(); })) {
      ADD_FAILURE() << "the sequence did not run the flush";
    }
    return ran->id.value_or(std::thread::id());
  }

  fs::path root_;
  FakeCoreApi api_;
  FakeShellHost shell_;
  ManualSequence sequence_;
  std::shared_ptr<PortLog> log_ = std::make_shared<PortLog>();
  std::vector<std::string> notes_;
  std::string device_name_ = "test-host";
  size_t seen_ = 0;
  // Last, so destroyed first: a mount a test left open (an early
  // ASSERT) goes before the sequence, the notes and the shell it uses.
  MountRegistry registry_;
};

const std::vector<size_t> kNothing;
const std::vector<size_t> kDevicesRead = {
    host_v1::Submission::kListAccountDevices};
const std::vector<size_t> kRequestsRead = {
    host_v1::Submission::kListJoinRequests};

// --- Who gets a sync host ---

// Guard test (today's behaviour, kept): without a configuration the sync
// effects are declined by the kernel (effects.cc).
TEST_F(SyncHostTest, WithoutAConfigurationTheHttpEffectIsDeclined) {
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(nullptr));
  ASSERT_NE(nullptr, mount);
  EXPECT_EQ(nullptr, mount->sync_host());
  api_.QueuePoll(Poll(HttpEffect(1, "/keys/v1/account")));
  Settle(*mount);
  EXPECT_EQ(1U, api_.CallsOf("CompleteEffect").size());
  EXPECT_TRUE(log_->calls.empty());
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, TheGuestGetsNoSyncHostWhateverTheConfiguration) {
  std::shared_ptr<DataCoreMount> mount = Open(Account(true), Host(Config()));
  ASSERT_NE(nullptr, mount);
  EXPECT_EQ(nullptr, mount->sync_host());
  EXPECT_EQ(0, log_->ports_made);
  EXPECT_EQ(0, log_->vaults_made);
  EXPECT_EQ(0, log_->streams_made);
  api_.QueuePoll(Poll(HttpEffect(1, "/keys/v1/account")));
  Settle(*mount);
  sequence_.RunAll();
  EXPECT_TRUE(log_->calls.empty());
  EXPECT_EQ(1U, api_.CallsOf("CompleteEffect").size());
  EndOnThisThread(*mount);
}

// --- The effects reach the ports ---

TEST_F(SyncHostTest, AnHttpEffectReachesThePortAndItsAnswerTheCore) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  ASSERT_NE(nullptr, mount->sync_host());
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(HttpEffect(1, "/keys/v1/account")));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, log_->calls.size());
  EXPECT_EQ("/keys/v1/account", log_->calls[0].path);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  log_->http_done[0](Answered());
  sequence_.RunAll();
  EXPECT_EQ(1U, api_.CallsOf("CompleteEffect").size());
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, AReadDeviceKeyReachesTheVaultAndTheKeyTheSecretCall) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(ReadDeviceKeyEffect(2)));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, log_->reads.size());
  EXPECT_FALSE(log_->reads[0]);
  log_->vault_done[0](Found());
  sequence_.RunAll();
  size_t answered = 0;
  for (const FakeCoreApi::SecretCall& call : api_.secret_calls()) {
    answered += call.name == "CompleteEffectSecret";
  }
  EXPECT_EQ(1U, answered);
  EndOnThisThread(*mount);
}

// --- The sync events reach the model through the drain only ---

TEST_F(SyncHostTest, ASyncStatusReachesTheModelOnlyThroughTheDrain) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  const SyncHost* host = mount->sync_host();
  ASSERT_NE(nullptr, host);
  ASSERT_NE(nullptr, host->view());
  api_.QueuePoll(Poll(SyncStatusBytes(host_v1::SyncStatus::kReady)));
  ASSERT_TRUE(mount->PumpStep());
  EXPECT_EQ(SyncState::kNotStarted, host->view()->state);
  EXPECT_EQ(1U, shell_.AnyThreadTaskCount());
  shell_.RunAnyThreadTasks();
  EXPECT_EQ(SyncState::kReady, host->view()->state);
  EndOnThisThread(*mount);
}

// --- The unlock after the source's first load, once ---

TEST_F(SyncHostTest, TheUnlockIsAskedOnlyAfterTheFirstLoadAndOnce) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kUnlockSync));
  mount->StartSync();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kUnlockSync));
  Settle(*mount);
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kUnlockSync));
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, WithoutASyncHostStartSyncSubmitsNothing) {
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(nullptr));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  mount->StartSync();
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kUnlockSync));
  EndOnThisThread(*mount);
}

// --- The end ---

TEST_F(SyncHostTest, ReleaseEndsTheSyncBeforeTheClose) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  SyncHost* host = mount->sync_host();
  ASSERT_NE(nullptr, host);
  api_.QueuePoll(Poll(SyncStatusBytes(host_v1::SyncStatus::kReady)));
  api_.QueuePoll(Poll(HttpEffect(3, "/keys/v1/account")));
  api_.QueuePoll(Poll(ReadDeviceKeyEffect(4)));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, log_->http_done.size());
  ASSERT_EQ(1U, log_->vault_done.size());
  ASSERT_EQ(SyncState::kReady, host->view()->state);

  std::unique_ptr<SyncSetupHandle> setup = host->MakeSetup();
  ASSERT_NE(nullptr, setup);
  size_t closes_when_ended = 99;
  bool flow_there_when_ended = false;
  setup->SetOnEnded([&] {
    closes_when_ended = api_.CallsOf("BeginClose").size();
    flow_there_when_ended = !setup->ended();
  });
  mount->Release();
  EXPECT_EQ(0U, closes_when_ended);
  EXPECT_TRUE(flow_there_when_ended);
  EXPECT_TRUE(setup->ended());
  EXPECT_EQ(sync::SetupPage::kClosed, setup->view().page);
  EXPECT_EQ(SyncState::kNotStarted, host->view()->state);
  EXPECT_EQ(1U, api_.CallsOf("BeginClose").size());

  // The answers that come later reach no core call.
  log_->http_done[0](Answered());
  log_->vault_done[0](Found());
  sequence_.RunAll();
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_TRUE(api_.secret_calls().empty());

  api_.QueuePoll(Poll(Closed()));
  while (mount->PumpStep()) {
  }
  FakeCoreApi::Answer joined;
  joined.bytes = JoinResultBytes();
  api_.QueueJoin(joined);
  mount->Join();
  sequence_.RunAll();
}

TEST_F(SyncHostTest, AStatusAfterTheEndChangesNoView) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  const SyncHost* host = mount->sync_host();
  ASSERT_NE(nullptr, host);
  // An end the client did not ask for, then a status the join hands over
  // (Closed may be followed by Sync events).
  api_.QueuePoll(Poll(Closed()));
  while (mount->PumpStep()) {
  }
  FakeCoreApi::Answer joined;
  joined.bytes =
      JoinResultBytes({SyncStatusEvent(host_v1::SyncStatus::kReady)});
  api_.QueueJoin(joined);
  mount->Join();
  shell_.RunAnyThreadTasks();
  EXPECT_EQ(SyncState::kNotStarted, host->view()->state);
  EXPECT_EQ(nullptr, mount->sync_host()->MakeSetup());
  mount->Release();
  sequence_.RunAll();
}

TEST_F(SyncHostTest, TheExitClosesTheEffectsBeforeBeginClose) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(HttpEffect(3, "/keys/v1/account")));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, log_->http_done.size());
  // MountRegistry::CloseAll's call (any thread).
  mount->BeginClose();
  log_->http_done[0](Answered());
  sequence_.RunAll();
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// --- The invalidation stream ---

// Guard test (the earlier behaviour, kept): a configuration without a
// stream port declines the stream as the kernel does.
TEST_F(SyncHostTest, WithoutAStreamPortTheStreamIsDeclined) {
  std::shared_ptr<SyncHostConfig> config = Config();
  config->make_stream = nullptr;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(StreamEffect(3, "/sync/invalidations?x=1")));
  Settle(*mount);
  sequence_.RunAll();
  EXPECT_EQ(1U, api_.CallsOf("CompleteEffect").size());
  EXPECT_TRUE(log_->stream_log.empty());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

TEST_F(SyncHostTest, TheStreamEffectReachesTheStreamPort) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  EXPECT_EQ(1, log_->streams_made);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(StreamEffect(3, "/sync/invalidations?x=1")));
  Settle(*mount);
  sequence_.RunAll();
  EXPECT_EQ(std::vector<std::string>({"open /sync/invalidations?x=1"}),
            log_->stream_log);
  // Answered only when the port reports the head.
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// Release closes the open stream (Mac AccountDataCore.swift:
// 986-987: before the session), and the port goes only with the sequence's
// last task of the mount, after the router's close task used it.
TEST_F(SyncHostTest, ReleaseClosesTheStreamAndThePortGoesAfterOnTheSequence) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(StreamEffect(3, "/sync/invalidations")));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, log_->stream_log.size());
  mount->Release();
  ASSERT_EQ(1U, api_.CallsOf("BeginClose").size());
  api_.QueuePoll(Poll(Closed()));
  while (mount->PumpStep()) {
  }
  FakeCoreApi::Answer joined;
  joined.bytes = JoinResultBytes();
  api_.QueueJoin(joined);
  mount->Join();
  shell_.RunAnyThreadTasks();
  mount.reset();
  // Nothing of the port went on this thread: the close and the destruction
  // are the sequence's, in that order.
  EXPECT_EQ(1U, log_->stream_log.size());
  sequence_.RunAll();
  EXPECT_EQ(std::vector<std::string>(
                {"open /sync/invalidations", "close 1", "destroyed"}),
            log_->stream_log);
}

// The mount is attached before its
// first pump, so a stream effect that is the mount's first poll reaches the
// core with its bytes (stream_pump.cc: without the mount it drops them).
// Guard test.
TEST_F(SyncHostTest, AStreamEffectInTheFirstPollReachesTheCoreWithItsBytes) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  api_.QueuePoll(Poll(StreamEffect(3, "/sync/invalidations?x=1")));
  Settle(*mount);
  sequence_.RunAll();
  std::shared_ptr<sync::StreamEvents> events;
  {
    std::lock_guard<std::mutex> lock(log_->mutex);
    ASSERT_EQ(1U, log_->stream_events.size());
    events = log_->stream_events[0];
  }
  sync::StreamResponseHead head;
  head.status = 200;
  head.content_type = {"text/event-stream"};
  events->OnHead(head);
  sequence_.RunAll();
  events->OnBytes(": heartbeat\n\n");
  sequence_.RunAll();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kStreamBytes));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// --- Every Completed reaches the sync before the listener ---

TEST_F(SyncHostTest, ACompletedReachesTheSetupBeforeTheListener) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  RecordingListener listener;
  mount->SetListener(&listener);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  ASSERT_NE(nullptr, setup);
  setup->Start();  // InspectSetup: ticket 2.
  std::optional<sync::SetupPage> page_seen;
  listener.on_completed = [&](const host_v1::Completed& completed) {
    if (completed.ticket == 2) {
      page_seen = setup->view().page;
    }
  };
  host_v1::Completed inspected;
  inspected.ticket = 2;
  inspected.result.emplace<host_v1::Completed::kSetupState>().stage =
      host_v1::SetupStage::kNotBegun;
  api_.QueuePoll(Poll(CompletedBytes(inspected)));
  Settle(*mount);
  EXPECT_EQ(std::optional(sync::SetupPage::kIntroduction), page_seen);
  EXPECT_EQ(std::vector<uint64_t>({2}), listener.tickets);
  mount->SetListener(nullptr);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// --- Secrets, device name, callbacks (and the handle) ---

TEST_F(SyncHostTest, TheFactoryDoesNotStartTheFlow) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  ASSERT_NE(nullptr, setup);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kInspectSetup));
  setup->Start();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kInspectSetup));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

TEST_F(SyncHostTest, NoSetupBeforeTheMountIsReady) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  EXPECT_EQ(nullptr, mount->sync_host()->MakeSetup());
  EXPECT_EQ(nullptr, mount->sync_host()->view());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

TEST_F(SyncHostTest, TheCodeTravelsOnlyThroughTheSecretCalls) {
  device_name_.clear();  // The default name.
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  ASSERT_NE(nullptr, setup);
  int changes = 0;
  setup->SetOnChange([&] { ++changes; });
  setup->Start();  // Ticket 2.
  host_v1::Completed inspected;
  inspected.ticket = 2;
  inspected.result.emplace<host_v1::Completed::kSetupState>().stage =
      host_v1::SetupStage::kNotBegun;
  api_.QueuePoll(Poll(CompletedBytes(inspected)));
  Settle(*mount);
  ASSERT_EQ(sync::SetupPage::kIntroduction, setup->view().page);
  EXPECT_GT(changes, 0);

  setup->Begin();  // CreateAccountKeys: ticket 3.
  api_.QueueSecret(3, kCode);
  host_v1::Completed keys;
  keys.ticket = 3;
  keys.result.emplace<host_v1::Completed::kAccountKeys>().state =
      host_v1::AccountKeysState::kRecoveryCode;
  api_.QueuePoll(Poll(CompletedBytes(keys)));
  Settle(*mount);
  ASSERT_EQ(sync::SetupPage::kRecoveryCode, setup->view().page);
  EXPECT_EQ(kCode, setup->recovery_code());
  std::vector<std::string> names;
  for (const FakeCoreApi::SecretCall& call : api_.secret_calls()) {
    names.push_back(call.name);
  }
  EXPECT_EQ(std::vector<std::string>({"TakeSecret", "FreeSecret"}), names);

  setup->CodeSaved();
  ASSERT_EQ(sync::SetupPage::kConfirmCode, setup->view().page);
  setup->Confirm(kCode);
  ASSERT_EQ(3U, api_.secret_calls().size());
  const FakeCoreApi::SecretCall& submitted = api_.secret_calls()[2];
  EXPECT_EQ("SubmitSecret", submitted.name);
  EXPECT_EQ(kCode, submitted.secret);
  const std::optional<host_v1::Submission> confirm =
      host_v1::Decode<host_v1::Submission>(submitted.bytes);
  if (!confirm.has_value()) {
    FAIL() << "the confirmation is no submission";
  }
  EXPECT_EQ(host_v1::Submission::kConfirmRecovery, confirm->work.index());

  // The registration carries the default name and the platform.
  host_v1::Completed recovered;
  recovered.ticket = submitted.ticket;
  recovered.result.emplace<host_v1::Completed::kRecovery>().outcome =
      host_v1::RecoveryOutcome::kConfirmed;
  api_.QueuePoll(Poll(CompletedBytes(recovered)));
  Settle(*mount);
  const std::vector<FakeCoreApi::Call> submits = api_.CallsOf("Submit");
  ASSERT_FALSE(submits.empty());
  const std::optional<host_v1::Submission> registration =
      host_v1::Decode<host_v1::Submission>(submits.back().bytes);
  if (!registration.has_value()) {
    FAIL() << "the registration is no submission";
  }
  const host_v1::RegisterDevice* device =
      std::get_if<host_v1::Submission::kRegisterDevice>(&registration->work);
  ASSERT_NE(nullptr, device);
  EXPECT_EQ("Linux device", device->name);
  EXPECT_EQ("linux", device->platform);
  EXPECT_EQ(kStore, device->store);

  // No note line carries the code.
  for (const std::string& line : notes_) {
    EXPECT_EQ(std::string::npos, line.find(kCode)) << line;
  }
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

TEST_F(SyncHostTest, TheDeviceNameIsTheGivenOneOrTheDefault) {
  EXPECT_EQ("Linux device", SyncDeviceName(""));
  EXPECT_EQ("laptop", SyncDeviceName("laptop"));
}

// The flow takes the
// configured name for a Profile of the account with a blank name, and
// sends it with a `create` (Mac FLOW:365-368, :388-391; Core:
// proto:722-740 PairingChoices.new_profile_name). The configured text
// differs from the flow's default, and without one the default goes.
TEST_F(SyncHostTest, ACreateCarriesTheConfiguredNewProfileName) {
  for (const bool configured : {true, false}) {
    SCOPED_TRACE(configured ? "configured" : "default");
    std::shared_ptr<SyncHostConfig> config = Config();
    if (configured) {
      config->new_profile_name = [] { return std::string("Neues Profil"); };
    }
    std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
    ASSERT_NE(nullptr, mount);
    MountAndInitialize(*mount);
    std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
    ASSERT_NE(nullptr, setup);
    setup->Start();
    host_v1::Completed inspected;
    inspected.ticket = LastTicket();
    inspected.result.emplace<host_v1::Completed::kSetupState>().stage =
        host_v1::SetupStage::kPairingStaged;
    Push(*mount, CompletedBytes(inspected));
    host_v1::Completed registered;
    registered.ticket = LastTicket();
    registered.result.emplace<host_v1::Completed::kDeviceRegistration>()
        .outcome = host_v1::DeviceRegistrationOutcome::kRegistered;
    Push(*mount, CompletedBytes(registered));
    // The review: this device's Default stands for the account's default;
    // the account's other Profile has a blank name and can be made here.
    host_v1::PairingView view;
    host_v1::PairingLocalProfile local;
    local.id = "Default";
    local.name = "Person 1";
    local.is_default = true;
    local.fixed = true;
    local.proposal.emplace<host_v1::PairingLocalProfile::kAccountProfile>(
        "acct-1");
    view.profiles = {local};
    host_v1::PairingAccountProfile main_profile;
    main_profile.id = "acct-1";
    main_profile.name = "Main";
    main_profile.is_default = true;
    host_v1::PairingAccountProfile blank;
    blank.id = "acct-2";
    blank.name = "";
    blank.creatable = true;
    view.account_profiles = {main_profile, blank};
    host_v1::Completed reviewed;
    reviewed.ticket = LastTicket();
    host_v1::PairingReview& review =
        reviewed.result.emplace<host_v1::Completed::kPairingReview>();
    review.state = host_v1::PairingReviewState::kChoicesRequired;
    review.view = view;
    Push(*mount, CompletedBytes(reviewed));
    host_v1::Completed evaluated;
    evaluated.ticket = LastTicket();
    host_v1::PairingEvaluation& evaluation =
        evaluated.result.emplace<host_v1::Completed::kPairingEvaluation>();
    evaluation.state = host_v1::PairingEvaluationState::kEvaluated;
    host_v1::PairingOptions& options = evaluation.options.emplace();
    host_v1::PairingProfileOptions row;
    row.profile = "Default";
    row.selection.emplace<host_v1::PairingProfileOptions::kAccountProfile>(
        "acct-1");
    row.fixed = true;
    options.profiles = {row};
    host_v1::PairingAccountProfileOptions account_row;
    account_row.account_profile = "acct-2";
    account_row.creatable = true;
    options.account_profiles = {account_row};
    Push(*mount, CompletedBytes(evaluated));
    ASSERT_EQ(sync::SetupPage::kPairing, setup->view().page);

    setup->ChooseAccountProfile("acct-2", sync::AccountProfileTarget::Create());
    const std::vector<FakeCoreApi::Call> submits = api_.CallsOf("Submit");
    ASSERT_FALSE(submits.empty());
    const std::optional<host_v1::Submission> sent =
        host_v1::Decode<host_v1::Submission>(submits.back().bytes);
    const host_v1::EvaluatePairing* evaluate =
        sent ? std::get_if<host_v1::Submission::kEvaluatePairing>(&sent->work)
             : nullptr;
    ASSERT_NE(nullptr, evaluate);
    EXPECT_EQ(std::vector<std::string>({"acct-2"}),
              evaluate->choices.value_or(host_v1::PairingChoices()).create);
    EXPECT_EQ(
        configured ? "Neues Profil" : "Profile",
        evaluate->choices.value_or(host_v1::PairingChoices()).new_profile_name);
    setup.reset();
    EndOnThisThread(*mount);
    sequence_.RunAll();
  }
}

TEST_F(SyncHostTest, TheChangeCallbackMayDestroyTheHandle) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  ASSERT_NE(nullptr, setup);
  setup->SetOnChange([&] { setup.reset(); });
  setup->Start();
  host_v1::Completed inspected;
  inspected.ticket = 2;
  inspected.result.emplace<host_v1::Completed::kSetupState>().stage =
      host_v1::SetupStage::kNotBegun;
  api_.QueuePoll(Poll(CompletedBytes(inspected)));
  Settle(*mount);  // Under ASan: no use after free.
  EXPECT_EQ(nullptr, setup);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

TEST_F(SyncHostTest, TheEndCallbackMayDestroyTheHandleAndIsToldOnce) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  std::unique_ptr<SyncSetupHandle> kept = mount->sync_host()->MakeSetup();
  ASSERT_NE(nullptr, setup);
  ASSERT_NE(nullptr, kept);
  int ended = 0;
  setup->SetOnEnded([&] {
    ++ended;
    setup.reset();
  });
  int kept_ended = 0;
  kept->SetOnEnded([&] { ++kept_ended; });
  EndOnThisThread(*mount);
  EXPECT_EQ(1, ended);
  EXPECT_EQ(nullptr, setup);
  EXPECT_EQ(1, kept_ended);
  EXPECT_TRUE(kept->ended());
  kept->Begin();  // Nothing acts after the end.
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kCreateAccountKeys));
  sequence_.RunAll();
}

TEST_F(SyncHostTest, APairedSetupAsksForTheUnlock) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  ASSERT_NE(nullptr, setup);
  setup->Start();  // Ticket 2.
  host_v1::Completed inspected;
  inspected.ticket = 2;
  inspected.result.emplace<host_v1::Completed::kSetupState>().stage =
      host_v1::SetupStage::kPaired;
  api_.QueuePoll(Poll(CompletedBytes(inspected)));
  Settle(*mount);
  EXPECT_EQ(sync::SetupPage::kDone, setup->view().page);
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kUnlockSync));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// --- A port's callback on another thread only posts ---

TEST_F(SyncHostTest, AnAnswerFromAnotherThreadCallsNoCoreThere) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(HttpEffect(3, "/keys/v1/account")));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, log_->http_done.size());
  const size_t calls_before = api_.calls().size();
  std::thread([&] { log_->http_done[0](Answered()); }).join();
  EXPECT_EQ(calls_before, api_.calls().size());
  EXPECT_EQ(1U, sequence_.pending());
  sequence_.RunAll();
  EXPECT_EQ(1U, api_.CallsOf("CompleteEffect").size());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// --- Destruction with answers outstanding (ASan in --check) ---

TEST_F(SyncHostTest, TheVaultGoesOnTheSequenceAfterAReleaseWithAnswersOut) {
  ThreadSyncSequence thread_sequence;
  std::shared_ptr<SyncHostConfig> config = Config();
  config->sequence = &thread_sequence;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(HttpEffect(3, "/keys/v1/account")));
  Settle(*mount);
  const std::thread::id sequence_thread = Flush(thread_sequence);
  api_.QueuePoll(Poll(ReadDeviceKeyEffect(4)));
  Settle(*mount);
  Flush(thread_sequence);
  std::function<void(HttpResult)> http_done;
  std::function<void(KeyRead)> vault_done;
  {
    std::lock_guard<std::mutex> lock(log_->mutex);
    ASSERT_EQ(1U, log_->http_done.size());
    ASSERT_EQ(1U, log_->vault_done.size());
    http_done = log_->http_done[0];
    vault_done = log_->vault_done[0];
  }
  EndOnThisThread(*mount);
  mount.reset();
  Flush(thread_sequence);
  {
    std::lock_guard<std::mutex> lock(log_->mutex);
    EXPECT_TRUE(log_->http_destroyed);
    EXPECT_TRUE(log_->vault_destroyed);
    EXPECT_EQ(sequence_thread, log_->vault_destroyed_on);
    EXPECT_NE(std::this_thread::get_id(), log_->vault_destroyed_on);
  }
  // The late answers, after the mount and its ports are gone.
  http_done(Answered());
  vault_done(Found());
  Flush(thread_sequence);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_TRUE(api_.secret_calls().empty());
}

// A test that returns early (an
// ASSERT) leaves its mount in the registry; the fixture destroys it before
// the sequence and the notes its sync uses.
TEST_F(SyncHostTest, AMountLeftOpenByATestGoesBeforeWhatItUses) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(HttpEffect(3, "/keys/v1/account")));
  Settle(*mount);
  // Returns as an early ASSERT would: no EndOnThisThread.
}

// Mac AccountDataCore.swift:591, :606 orders the next open after the previous
// core's close, not after its key objects (:1105-1112). Guard test: the
// next mount of the directory opens while the first one's vault still waits
// for its last sequence task; that vault takes no job after Retire, the new
// one takes the read.
TEST_F(SyncHostTest, AfterRetireTheOldVaultTakesNoJobWhileTheNextOneReads) {
  std::shared_ptr<DataCoreMount> first = OpenWithSync();
  ASSERT_NE(nullptr, first);
  MountAndInitialize(*first);
  EndOnThisThread(*first);
  first.reset();
  // The first mount's last sequence task is held: its vault lives.
  ASSERT_LT(0U, sequence_.pending());
  {
    std::lock_guard<std::mutex> lock(log_->mutex);
    ASSERT_EQ(1U, log_->reads_by_vault.size());
    ASSERT_FALSE(log_->vault_destroyed);
  }
  bool waited = false;
  registry_.on_wait_for_closed = [&waited] { waited = true; };
  registry_.WaitForClosed(MountRequest(Account(), "staging").control_directory);
  EXPECT_FALSE(waited);

  std::shared_ptr<DataCoreMount> second = OpenWithSync();
  ASSERT_NE(nullptr, second);
  const uint64_t settings_read = LastTicket() + 1;
  api_.QueuePoll(Poll(Ready()));
  Settle(*second);
  api_.QueuePoll(Poll(SettingsListed(settings_read)));
  Settle(*second);
  api_.QueuePoll(Poll(ReadDeviceKeyEffect(5)));
  Settle(*second);
  {
    // Two vaults of the account at once (each step of the platform's vault
    // holds the process lock, device_key_vault.cc).
    std::lock_guard<std::mutex> lock(log_->mutex);
    ASSERT_EQ(2U, log_->reads_by_vault.size());
    EXPECT_FALSE(log_->vault_destroyed);
  }
  sequence_.RunAll();
  {
    std::lock_guard<std::mutex> lock(log_->mutex);
    EXPECT_TRUE(log_->vault_destroyed);
    EXPECT_EQ(0, log_->reads_by_vault[0]);
    EXPECT_EQ(1, log_->reads_by_vault[1]);
  }
  EndOnThisThread(*second);
  sequence_.RunAll();
}

// --- The key store's state reaches the view on the UI thread ---

TEST_F(SyncHostTest, AnUnreadableStoreLocksTheViewUntilARetryReadsIt) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  SyncHost* host = mount->sync_host();
  api_.QueuePoll(Poll(ReadDeviceKeyEffect(2)));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, log_->vault_done.size());
  log_->vault_done[0](Unreadable());
  sequence_.RunAll();
  EXPECT_FALSE(host->view()->key_store_locked);  // Not before the drain.
  shell_.RunAnyThreadTasks();
  EXPECT_TRUE(host->view()->key_store_locked);

  host->RetryHeldKeys();
  sequence_.RunAll();
  ASSERT_EQ(2U, log_->vault_done.size());
  log_->vault_done[1](Found());
  sequence_.RunAll();
  shell_.RunAnyThreadTasks();
  EXPECT_FALSE(host->view()->key_store_locked);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// --- start_over_requests ---

bool StartOverRequested(const FakeCoreApi& api) {
  const std::vector<FakeCoreApi::Call> opens = api.CallsOf("Open");
  if (opens.empty()) {
    return false;
  }
  const std::optional<host_v1::OpenRequest> request =
      host_v1::Decode<host_v1::OpenRequest>(opens.back().bytes);
  return request && request->start_over_requests;
}

TEST_F(SyncHostTest, StartOverRequestsFollowTheConfigurationForAnAccount) {
  std::shared_ptr<SyncHostConfig> config = Config();
  config->start_over_requests = true;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  EXPECT_TRUE(StartOverRequested(api_));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

TEST_F(SyncHostTest, StartOverRequestsAreNeverAskedForTheGuest) {
  std::shared_ptr<SyncHostConfig> config = Config();
  config->start_over_requests = true;
  std::shared_ptr<DataCoreMount> mount = Open(Account(true), Host(config));
  ASSERT_NE(nullptr, mount);
  EXPECT_FALSE(StartOverRequested(api_));
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, WithoutTheConfigurationNoStartOverRequests) {
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(nullptr));
  ASSERT_NE(nullptr, mount);
  EXPECT_FALSE(StartOverRequested(api_));
  EndOnThisThread(*mount);
}

// --- The client's inputs reach the mount's model ---

TEST_F(SyncHostTest, TheInputsDoNothingBeforeTheMountIsReady) {
  std::shared_ptr<SyncHostConfig> config = Config();
  auto inputs = std::make_shared<SyncInputs>();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  inputs->OnSignInCompleted();
  inputs->OnForeground();
  EXPECT_TRUE(SubmittedKinds(api_).empty());
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, ASignInIntoTheLiveMountAsksForTheUnlock) {
  std::shared_ptr<SyncHostConfig> config = Config();
  auto inputs = std::make_shared<SyncInputs>();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kUnlockSync));
  inputs->OnSignInCompleted();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kUnlockSync));
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, AForegroundAsksForARound) {
  std::shared_ptr<SyncHostConfig> config = Config();
  auto inputs = std::make_shared<SyncInputs>();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  inputs->OnForeground();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kRequestSync));
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, ARenewedTokenAsksForTheUnlockOnceWhileNotSignedIn) {
  std::shared_ptr<SyncHostConfig> config = Config();
  auto inputs = std::make_shared<SyncInputs>();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  api_.QueuePoll(Poll(SyncStatusBytes(host_v1::SyncStatus::kNotSignedIn)));
  Settle(*mount);
  ASSERT_EQ(SyncState::kNotSignedIn, mount->sync_host()->view()->state);
  inputs->OnTokenRenewed();
  inputs->OnTokenRenewed();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kUnlockSync));
  EndOnThisThread(*mount);
}

TEST_F(SyncHostTest, AfterTheEndTheInputsReachNothing) {
  std::shared_ptr<SyncHostConfig> config = Config();
  auto inputs = std::make_shared<SyncInputs>();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  EndOnThisThread(*mount);
  const size_t before = SubmittedKinds(api_).size();
  inputs->OnSignInCompleted();
  inputs->OnForeground();
  inputs->RetryHeldKeys();
  EXPECT_EQ(before, SubmittedKinds(api_).size());
  mount.reset();
  sequence_.RunAll();
  inputs->OnSignInCompleted();
  EXPECT_EQ(before, SubmittedKinds(api_).size());
}

TEST_F(SyncHostTest, TheGuestsInputsReachNothing) {
  std::shared_ptr<SyncHostConfig> config = Config();
  auto inputs = std::make_shared<SyncInputs>();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount =
      Open(Account(/*guest=*/true), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  inputs->OnSignInCompleted();
  inputs->OnForeground();
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kUnlockSync));
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kRequestSync));
  EndOnThisThread(*mount);
}

// --- The key store's availability through the sync host ---

TEST_F(SyncHostTest, TheKeyStoresAvailabilityIsAskedOfTheVaultUntilTheEnd) {
  std::shared_ptr<SyncHostConfig> config = Config();
  int asked = 0;
  config->availability = [&asked](sync::DeviceKeyVault&,
                                  const std::function<void(bool)>& done) {
    ++asked;
    done(true);
  };
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  std::optional<bool> usable;
  mount->sync_host()->KeyStoreAvailability(
      [&usable](bool answer) { usable = answer; });
  EXPECT_EQ(1, asked);
  EXPECT_EQ(std::optional<bool>(true), usable);
  mount->Release();
  usable.reset();
  mount->sync_host()->KeyStoreAvailability(
      [&usable](bool answer) { usable = answer; });
  EXPECT_EQ(1, asked);
  EXPECT_EQ(std::optional<bool>(false), usable);
  api_.QueuePoll(Poll(Closed()));
  while (mount->PumpStep()) {
  }
  FakeCoreApi::Answer joined;
  joined.bytes = JoinResultBytes();
  api_.QueueJoin(joined);
  mount->Join();
  shell_.RunAnyThreadTasks();
  sequence_.RunAll();
}

// --- The cleanup effects and the cleanup work ---

// The cleanup record the test reads; shared with the store, which may go
// on the sequence.
struct RecordLog {
  std::mutex mutex;
  sync::CleanupRecord record;
  int reads = 0;
  int updates = 0;
  int stores_made = 0;
  bool destroyed = false;
  std::thread::id destroyed_on;
};

class MemoryRecord final : public sync::CleanupRecordStore {
 public:
  explicit MemoryRecord(std::shared_ptr<RecordLog> log)
      : log_(std::move(log)) {}
  ~MemoryRecord() override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->destroyed = true;
    log_->destroyed_on = std::this_thread::get_id();
  }
  // Answers inside the call (the port allows it).
  void Read(
      std::function<void(std::optional<sync::CleanupRecord>)> done) override {
    std::optional<sync::CleanupRecord> record;
    {
      std::lock_guard<std::mutex> lock(log_->mutex);
      ++log_->reads;
      record = log_->record;
    }
    done(std::move(record));
  }
  void Update(std::function<void(sync::CleanupRecord&)> change,
              std::function<void(bool)> done) override {
    {
      std::lock_guard<std::mutex> lock(log_->mutex);
      ++log_->updates;
      change(log_->record);
    }
    done(true);
  }

 private:
  const std::shared_ptr<RecordLog> log_;
};

// A rotation store that holds nothing and keeps nothing.
class NoRotation final : public sync::DeviceKeyRotationVault {
 public:
  void Rotation(
      std::string /*reference*/,
      std::function<void(std::optional<sync::RotationView>)> done) override {
    done(std::nullopt);
  }
  void Stage(std::string /*reference*/,
             sync::SecretBytes /*key*/,
             std::function<void(bool)> done) override {
    done(false);
  }
  void Activate(std::string /*reference*/,
                std::function<void(bool)> done) override {
    done(false);
  }
  void Retire(std::string /*reference*/,
              std::function<void(bool)> done) override {
    done(false);
  }
};

std::string QuiesceEffect(uint64_t serial, const std::string& reference) {
  host_v1::Effect effect;
  effect.token = Token(serial);
  host_v1::QuiesceSync& quiesce =
      effect.kind.emplace<host_v1::Effect::kQuiesceSync>();
  quiesce.reference = reference;
  quiesce.enrollment_epoch = 7;
  return EventBytes<Event::kEffect>(effect);
}

// The ticket of the last submission of |kind| (FakeCoreApi numbers every
// accepted Submit from 1); 0 when there is none.
uint64_t TicketOf(const FakeCoreApi& api, size_t kind) {
  const std::vector<size_t> kinds = SubmittedKinds(api);
  for (size_t i = kinds.size(); i > 0; --i) {
    if (kinds[i - 1] == kind) {
      return i;
    }
  }
  return 0;
}

std::string CleanupCompleted(uint64_t ticket,
                             host_v1::SyncCleanupOutcome outcome) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  host_v1::SyncCleanup& cleanup =
      completed.result.emplace<host_v1::Completed::kSyncCleanup>();
  cleanup.mode = host_v1::SyncCleanupMode::kRemoveThisDevice;
  cleanup.outcome = outcome;
  return CompletedBytes(std::move(completed));
}

class SyncCleanupTest : public SyncHostTest {
 protected:
  std::shared_ptr<SyncHostConfig> CleanupConfig() {
    std::shared_ptr<SyncHostConfig> config = Config();
    std::shared_ptr<RecordLog> record = record_;
    config->make_record = [record](const DataCoreAccount&) {
      {
        std::lock_guard<std::mutex> lock(record->mutex);
        ++record->stores_made;
      }
      return std::make_unique<MemoryRecord>(record);
    };
    config->rotation = [this](sync::DeviceKeyVault&) { return &rotation_; };
    return config;
  }

  std::shared_ptr<DataCoreMount> OpenWithCleanup() {
    return Open(Account(), Host(CleanupConfig()));
  }

  // Mounted, the first load ended (the unlock and the record's read asked)
  // and every queued answer handed to the UI thread.
  void MountAndStart(DataCoreMount& mount) {
    MountAndInitialize(mount);
    mount.StartSync();
    Settle(mount);
  }

  sync::CleanupRecord Record() {
    std::lock_guard<std::mutex> lock(record_->mutex);
    return record_->record;
  }

  std::shared_ptr<RecordLog> record_ = std::make_shared<RecordLog>();
  NoRotation rotation_;
};

// Guard test (the earlier behaviour, kept): without the cleanup's
// configuration the three cleanup effects stay declined, and no record is
// read.
TEST_F(SyncCleanupTest, WithoutTheCleanupConfigurationAQuiesceIsDeclined) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  api_.QueuePoll(Poll(QuiesceEffect(5, "ref-1")));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_EQ(1U, api_.CallsOf("CompleteEffect").size());
  const std::optional<host_v1::EffectCompletion> answer =
      host_v1::Decode<host_v1::EffectCompletion>(
          api_.CallsOf("CompleteEffect")[0].bytes);
  ASSERT_TRUE(answer.has_value());
  const host_v1::EffectCompletion declined =
      answer.value_or(host_v1::EffectCompletion());
  ASSERT_EQ(host_v1::EffectCompletion::kSyncQuiesced, declined.result.index());
  EXPECT_FALSE(std::get<host_v1::SyncQuiesced>(declined.result).quiesced);
  EXPECT_EQ(0, record_->reads);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// The barrier is recorded, the hook runs, quiesced is answered; the
// record is read again on the UI thread and the rounds stop
// (Mac AccountDataCore.swift:447).
TEST_F(SyncCleanupTest, AQuiesceRecordsTheBarrierAndStopsTheRounds) {
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  SyncHost* host = mount->sync_host();
  api_.QueuePoll(Poll(SyncStatusBytes(host_v1::SyncStatus::kReady)));
  Settle(*mount);
  host->OnForeground();
  ASSERT_EQ(1U, CountKind(api_, host_v1::Submission::kRequestSync));

  api_.QueuePoll(Poll(QuiesceEffect(5, "ref-1")));
  Settle(*mount);
  sequence_.RunAll();
  ASSERT_TRUE(Record().barrier.has_value());
  const sync::CleanupRecord::Barrier barrier =
      Record().barrier.value_or(sync::CleanupRecord::Barrier());
  EXPECT_EQ("ref-1", barrier.reference);
  EXPECT_EQ(7, barrier.epoch);
  ASSERT_EQ(1U, api_.CallsOf("CompleteEffect").size());
  const std::optional<host_v1::EffectCompletion> answer =
      host_v1::Decode<host_v1::EffectCompletion>(
          api_.CallsOf("CompleteEffect")[0].bytes);
  ASSERT_TRUE(answer.has_value());
  const host_v1::EffectCompletion quiesced =
      answer.value_or(host_v1::EffectCompletion());
  ASSERT_EQ(host_v1::EffectCompletion::kSyncQuiesced, quiesced.result.index());
  EXPECT_TRUE(std::get<host_v1::SyncQuiesced>(quiesced.result).quiesced);

  // The notice, then the read it asks for: two drains of the UI thread.
  Settle(*mount);
  host->OnForeground();
  host->SyncNow();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kRequestSync));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// A barrier in the record holds every round until READY releases it
// (Mac AccountDataCore.swift:225-232, :447).
TEST_F(SyncCleanupTest, ABarrierHoldsTheRoundsUntilReadyReleasesIt) {
  record_->record.barrier = sync::CleanupRecord::Barrier{"ref-0", 3};
  record_->record.receipts = {"receipt"};
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  SyncHost* host = mount->sync_host();
  host->OnForeground();
  host->SyncNow();
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kRequestSync));

  api_.QueuePoll(Poll(SyncStatusBytes(host_v1::SyncStatus::kReady)));
  Settle(*mount);
  EXPECT_FALSE(Record().barrier.has_value());
  EXPECT_TRUE(Record().receipts.empty());
  host->OnForeground();
  host->SyncNow();
  ASSERT_EQ(2U, CountKind(api_, host_v1::Submission::kRequestSync));
  const std::vector<FakeCoreApi::Call> submits = api_.CallsOf("Submit");
  const std::optional<host_v1::Submission> last =
      host_v1::Decode<host_v1::Submission>(submits.back().bytes);
  ASSERT_TRUE(last.has_value());
  const host_v1::Submission submitted = last.value_or(host_v1::Submission());
  ASSERT_EQ(host_v1::Submission::kRequestSync, submitted.work.index());
  EXPECT_EQ(host_v1::SyncDemand::kUser,
            std::get<host_v1::RequestSync>(submitted.work).demand);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// Before the record's first read answered on the UI
// thread the barrier counts as held.
TEST_F(SyncCleanupTest, NoRoundBeforeTheRecordWasRead) {
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  mount->StartSync();
  SyncHost* host = mount->sync_host();
  host->OnForeground();
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kRequestSync));
  shell_.RunAnyThreadTasks();
  host->OnForeground();
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kRequestSync));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// A pending cleanup is sent again after the first load, not before
// (Mac AccountDataCore.swift:435-439, :776-777).
TEST_F(SyncCleanupTest, APendingCleanupIsSentAgainAfterTheFirstLoad) {
  record_->record.pending_mode =
      static_cast<int32_t>(host_v1::SyncCleanupMode::kRemoveThisDevice);
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  EXPECT_EQ(0, record_->reads);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kRemoveThisDevice));
  mount->StartSync();
  Settle(*mount);
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kRemoveThisDevice));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// A work run through the host is submitted, its Completed routed to
// the cleanup work and its outcome told.
TEST_F(SyncCleanupTest, ACleanupRunsAndItsOutcomeIsTold) {
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  SyncHost* host = mount->sync_host();
  std::vector<sync::CleanupOutcome> told;
  host->SetCleanupListener([&told](const sync::CleanupOutcome& outcome) {
    told.push_back(outcome);
  });
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  const uint64_t ticket =
      TicketOf(api_, host_v1::Submission::kRemoveThisDevice);
  ASSERT_NE(0U, ticket);
  api_.QueuePoll(Poll(
      CleanupCompleted(ticket, host_v1::SyncCleanupOutcome::kDeviceRemoved)));
  Settle(*mount);
  ASSERT_EQ(1U, told.size());
  EXPECT_EQ(sync::CleanupOutcome::End::kAnswered, told[0].end);
  EXPECT_EQ(host_v1::SyncCleanupOutcome::kDeviceRemoved,
            told[0].answer.outcome);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// After the end no cleanup work is sent and no record read.
TEST_F(SyncCleanupTest, AfterTheEndNoCleanupRuns) {
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  SyncHost* host = mount->sync_host();
  mount->Release();
  const int reads = record_->reads;
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kRemoveThisDevice));
  EXPECT_EQ(reads, record_->reads);
  api_.QueuePoll(Poll(Closed()));
  while (mount->PumpStep()) {
  }
  FakeCoreApi::Answer joined;
  joined.bytes = JoinResultBytes();
  api_.QueueJoin(joined);
  mount->Join();
  shell_.RunAnyThreadTasks();
  sequence_.RunAll();
}

// A work asked before the first load ended (Mac runs a cleanup only
// with the installed read model's session, AccountDataCore.swift:775-777)
// or after the end is not sent; the listener is told it was unavailable.
TEST_F(SyncCleanupTest, ACleanupBeforeTheFirstLoadOrAfterTheEndIsUnavailable) {
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  SyncHost* host = mount->sync_host();
  std::vector<sync::CleanupOutcome> told;
  host->SetCleanupListener([&told](const sync::CleanupOutcome& outcome) {
    told.push_back(outcome);
  });
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kRemoveThisDevice));
  ASSERT_EQ(1U, told.size());
  EXPECT_EQ(sync::CleanupOutcome::End::kUnavailable, told[0].end);
  EXPECT_EQ(host_v1::SyncCleanupMode::kRemoveThisDevice, told[0].mode);
  mount->Release();
  host->RunCleanup(host_v1::SyncCleanupMode::kReconfigure);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kReconfigureSync));
  ASSERT_EQ(2U, told.size());
  EXPECT_EQ(sync::CleanupOutcome::End::kUnavailable, told[1].end);
  api_.QueuePoll(Poll(Closed()));
  while (mount->PumpStep()) {
  }
  FakeCoreApi::Answer joined;
  joined.bytes = JoinResultBytes();
  api_.QueueJoin(joined);
  mount->Join();
  shell_.RunAnyThreadTasks();
  sequence_.RunAll();
}

// The record is made once per mount and goes on the sequence with the
// vault, after the mount's release.
TEST_F(SyncCleanupTest, TheRecordGoesOnTheSequenceWithTheVault) {
  ThreadSyncSequence thread_sequence;
  std::shared_ptr<SyncHostConfig> config = CleanupConfig();
  config->sequence = &thread_sequence;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  const std::thread::id sequence_thread = Flush(thread_sequence);
  EndOnThisThread(*mount);
  mount.reset();
  Flush(thread_sequence);
  std::lock_guard<std::mutex> lock(record_->mutex);
  EXPECT_EQ(1, record_->stores_made);
  EXPECT_TRUE(record_->destroyed);
  EXPECT_EQ(sequence_thread, record_->destroyed_on);
}

// The guest's store never gets the record (Mac AccountDataCore.swift:644).
TEST_F(SyncCleanupTest, TheGuestGetsNoCleanupRecord) {
  std::shared_ptr<DataCoreMount> mount =
      Open(Account(/*guest=*/true), Host(CleanupConfig()));
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  EXPECT_EQ(0, record_->stores_made);
  EndOnThisThread(*mount);
}

// --- The pane's cleanup ("PANE:N" is MACDC
// Sources/UserInterface/Preferences/Devices/DataCoreSyncPaneView.swift,
// "WORK:N" Sources/DataCore/DataCoreSyncCleanup.swift) ---

class SyncPaneCleanupTest : public SyncCleanupTest {
 protected:
  // A mount with its cleanup work, the first load ended, sync ready.
  std::shared_ptr<DataCoreMount> OpenCleanupReady() {
    std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
    MountAndStart(*mount);
    Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
    NewKinds();
    return mount;
  }

  void Finish(DataCoreMount& mount) {
    EndOnThisThread(mount);
    sequence_.RunAll();
  }
};

const std::vector<size_t> kRemoval = {host_v1::Submission::kRemoveThisDevice};

// Mac: PANE:280 (`work.run`), WORK:425-434: the cleanup goes after the
// pane's work given before it; PANE:278: running from the press.
TEST_F(SyncPaneCleanupTest, ACleanupWaitsForThePanesReads) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = host->OpenPane();
  ASSERT_NE(nullptr, pane);
  EXPECT_EQ(kDevicesRead, NewKinds());
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(kNothing, NewKinds());
  EXPECT_TRUE(pane->cleanup_view().running);
  EXPECT_TRUE(host->CleanupRunning());
  pane->Tick();
  EXPECT_EQ(kNothing, NewKinds());
  // The open's requests read was asked before the cleanup: it goes first.
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_EQ(kRequestsRead, NewKinds());
  Push(*mount, RequestsListed(LastTicket()));
  EXPECT_EQ(kRemoval, NewKinds());
  // While it runs the pane reads nothing (WORK:388-399).
  pane->Tick();
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kNothing, NewKinds());
  Finish(*mount);
}

// Mac: PANE:281-285, :279: the message, one devices read, and running ends
// when that read answered.
TEST_F(SyncPaneCleanupTest, TheOutcomeReadsTheDevicesOnceAndThenRunningEnds) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  int changes = 0;
  pane->SetOnChange([&] { ++changes; });
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(kRemoval, NewKinds());
  EXPECT_LE(1, changes) << "running is told";
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kDeviceRemoved));
  EXPECT_EQ(kDevicesRead, NewKinds());
  const SyncCleanupView after = pane->cleanup_view();
  EXPECT_TRUE(after.running);
  ASSERT_TRUE(after.last.has_value());
  const sync::CleanupOutcome last = after.last.value_or(sync::CleanupOutcome());
  EXPECT_EQ(sync::CleanupOutcome::End::kAnswered, last.end);
  EXPECT_EQ(host_v1::SyncCleanupOutcome::kDeviceRemoved, last.answer.outcome);
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_FALSE(pane->cleanup_view().running);
  EXPECT_FALSE(host->CleanupRunning());
  EXPECT_EQ(kNothing, NewKinds());
  Finish(*mount);
}

// Without an open pane the work goes at once and running ends with the
// outcome (Mac: PANE:279, nothing to read).
TEST_F(SyncPaneCleanupTest, WithoutAPaneTheWorkGoesAtOnce) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  host->RunCleanup(host_v1::SyncCleanupMode::kReconfigure);
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kReconfigureSync}),
            NewKinds());
  EXPECT_TRUE(host->CleanupRunning());
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kReconfigureSync),
                        host_v1::SyncCleanupOutcome::kReconfigured));
  EXPECT_FALSE(host->CleanupRunning());
  EXPECT_EQ(kNothing, NewKinds());
  Finish(*mount);
}

// Mac: the task outlives the pane (PANE:104-116 does not cancel it): a
// pane closed while the work waits for its read still lets it go, once.
TEST_F(SyncPaneCleanupTest, APaneClosedBeforeTheSendStillSendsTheWork) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = host->OpenPane();
  NewKinds();
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(kNothing, NewKinds());
  pane.reset();
  EXPECT_EQ(kRemoval, NewKinds());
  // The closed pane's read answers late: nothing more.
  Push(*mount,
       DevicesListed(TicketOf(api_, host_v1::Submission::kListAccountDevices)));
  EXPECT_EQ(kNothing, NewKinds());
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kDeviceRemoved));
  EXPECT_EQ(kNothing, NewKinds()) << "no pane: no devices read";
  EXPECT_FALSE(host->CleanupRunning());
  // The message waits for the next pane (a choice).
  std::unique_ptr<SyncPaneHandle> again = host->OpenPane();
  ASSERT_TRUE(again->cleanup_view().last.has_value());
  EXPECT_EQ(host_v1::SyncCleanupOutcome::kDeviceRemoved,
            again->cleanup_view()
                .last.value_or(sync::CleanupOutcome())
                .answer.outcome);
  Finish(*mount);
}

// With two panes the work waits for both (the core runs one work at a
// time, WORK:388-399).
TEST_F(SyncPaneCleanupTest, TheWorkWaitsForEveryPane) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> first = OpenDrainedPane(*mount);
  std::unique_ptr<SyncPaneHandle> second = host->OpenPane();
  EXPECT_EQ(kDevicesRead, NewKinds());
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(kNothing, NewKinds());
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_EQ(kRequestsRead, NewKinds());
  Push(*mount, RequestsListed(LastTicket()));
  EXPECT_EQ(kRemoval, NewKinds());
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kDeviceRemoved));
  // Each pane reads its devices once (PANE:285).
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kListAccountDevices,
                                 host_v1::Submission::kListAccountDevices}),
            NewKinds());
  Finish(*mount);
}

// A pane opened after the outcome but before another pane's
// devices read answered shows the cleanup running, as the host refuses a
// new one until then (PANE:276, :279).
TEST_F(SyncPaneCleanupTest, APaneOpenedBeforeTheLastReadShowsRunning) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> first = OpenDrainedPane(*mount);
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(kRemoval, NewKinds());
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kDeviceRemoved));
  EXPECT_EQ(kDevicesRead, NewKinds());
  const uint64_t first_read = LastTicket();
  int told = 0;
  std::unique_ptr<SyncPaneHandle> second = host->OpenPane();
  ASSERT_NE(nullptr, second);
  second->SetOnChange([&told] { ++told; });
  EXPECT_TRUE(host->CleanupRunning());
  EXPECT_TRUE(second->cleanup_view().running);
  Push(*mount, DevicesListed(first_read));
  EXPECT_FALSE(host->CleanupRunning());
  EXPECT_FALSE(second->cleanup_view().running);
  EXPECT_LE(1, told) << "the second pane is told";
  second.reset();
  first.reset();
  Finish(*mount);
}

// Mac: PANE:276 (`guard !cleanupRunning`), until the read after it (:279).
TEST_F(SyncPaneCleanupTest, OneCleanupAtATime) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  host->RunCleanup(host_v1::SyncCleanupMode::kResetAccountSyncData);
  host->RetryPendingCleanup();
  EXPECT_EQ(kRemoval, NewKinds());
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kLastActiveDevice));
  EXPECT_EQ(kDevicesRead, NewKinds());
  host->RunCleanup(host_v1::SyncCleanupMode::kResetAccountSyncData);
  EXPECT_EQ(kNothing, NewKinds()) << "the devices read still runs";
  Push(*mount, DevicesListed(LastTicket()));
  host->RunCleanup(host_v1::SyncCleanupMode::kResetAccountSyncData);
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kResetAccountSyncData}),
            NewKinds());
  Finish(*mount);
}

// Choice (Mac's model outlives the pane, PANE:104-116; HOSTVC:12): the
// message stays across closing and opening the pane, and a paired setup
// clears it (PANE:141-147).
TEST_F(SyncPaneCleanupTest, TheMessageStaysUntilASetupPaired) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kOperationConflict));
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_TRUE(pane->cleanup_view().last.has_value());
  pane.reset();
  pane = OpenDrainedPane(*mount);
  ASSERT_TRUE(pane->cleanup_view().last.has_value());
  int changes = 0;
  pane->SetOnChange([&] { ++changes; });
  std::unique_ptr<SyncSetupHandle> setup = host->MakeSetup();
  setup->Start();
  Push(*mount, SetupStateBytes(LastTicket(), host_v1::SetupStage::kPaired));
  EXPECT_FALSE(pane->cleanup_view().last.has_value());
  EXPECT_LE(1, changes);
  Finish(*mount);
}

// Mac: ADC:435-439 (the resend's result is dropped), PANE:349, :578-581
// (only Try again, no message).
TEST_F(SyncPaneCleanupTest, AResumedWorkShowsPendingAndSetsNoMessage) {
  record_->record.pending_mode =
      static_cast<int32_t>(host_v1::SyncCleanupMode::kResetAccountSyncData);
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  MountAndStart(*mount);
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = host->OpenPane();
  EXPECT_EQ(host_v1::SyncCleanupMode::kResetAccountSyncData,
            pane->cleanup_view().pending);
  EXPECT_FALSE(pane->cleanup_view().last.has_value());
  EXPECT_FALSE(pane->cleanup_view().running);
  int changes = 0;
  pane->SetOnChange([&] { ++changes; });
  host_v1::Completed completed;
  completed.ticket = TicketOf(api_, host_v1::Submission::kResetAccountSyncData);
  host_v1::SyncCleanup& answer =
      completed.result.emplace<host_v1::Completed::kSyncCleanup>();
  answer.mode = host_v1::SyncCleanupMode::kResetAccountSyncData;
  answer.outcome = host_v1::SyncCleanupOutcome::kAccountSyncDataDeleted;
  Push(*mount, CompletedBytes(completed));
  // The record was written and read again (a choice: live).
  EXPECT_EQ(std::nullopt, pane->cleanup_view().pending);
  EXPECT_LE(1, changes);
  EXPECT_FALSE(pane->cleanup_view().last.has_value());
  Finish(*mount);
}

// Mac: PANE:288-293: Try again sends the record's pending work; nothing
// without one.
TEST_F(SyncPaneCleanupTest, TryAgainSendsThePendingWork) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  host->RetryPendingCleanup();
  EXPECT_EQ(kNothing, NewKinds());
  EXPECT_FALSE(host->CleanupRunning());
  host->RunCleanup(host_v1::SyncCleanupMode::kResetAccountSyncData);
  NewKinds();
  host_v1::Completed completed;
  completed.ticket = TicketOf(api_, host_v1::Submission::kResetAccountSyncData);
  host_v1::SyncCleanup& answer =
      completed.result.emplace<host_v1::Completed::kSyncCleanup>();
  answer.mode = host_v1::SyncCleanupMode::kResetAccountSyncData;
  answer.outcome = host_v1::SyncCleanupOutcome::kPending;
  Push(*mount, CompletedBytes(completed));
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  EXPECT_EQ(host_v1::SyncCleanupMode::kResetAccountSyncData,
            pane->cleanup_view().pending);
  host->RetryPendingCleanup();
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kResetAccountSyncData}),
            NewKinds());
  Finish(*mount);
}

// Mac: the pane's model and queue outlive the pane (HOSTVC:12, PANE:104-116):
// a pane shown while a cleanup runs shows running and reads after it.
TEST_F(SyncPaneCleanupTest, APaneOpenedWhileACleanupRunsReadsAfterIt) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_EQ(kRemoval, NewKinds());
  std::unique_ptr<SyncPaneHandle> pane = host->OpenPane();
  EXPECT_EQ(kNothing, NewKinds());
  EXPECT_TRUE(pane->cleanup_view().running);
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kDeviceRemoved));
  EXPECT_EQ(kDevicesRead, NewKinds());
  Finish(*mount);
}

// After the end nothing runs and nothing is told.
TEST_F(SyncPaneCleanupTest, TheEndEndsRunning) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  EXPECT_TRUE(host->CleanupRunning());
  host->End();
  EXPECT_FALSE(host->CleanupRunning());
  EXPECT_FALSE(pane->cleanup_view().running);
  pane.reset();
  Finish(*mount);
}

// Under ASan: the pane's owner may destroy its handle when told of the
// outcome, and the cleanup's listener may end the mount.
TEST_F(SyncPaneCleanupTest, CallbacksMayDestroyThePaneOrEndTheMount) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  pane->SetOnChange([&] {
    if (pane->cleanup_view().last) {
      pane.reset();
    }
  });
  host->SetCleanupListener(
      [host](const sync::CleanupOutcome&) { host->End(); });
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kDeviceRemoved));
  EXPECT_EQ(nullptr, pane);
  EXPECT_FALSE(host->CleanupRunning());
  Finish(*mount);
}

// The log has the work and its outcome only.
TEST_F(SyncPaneCleanupTest, NothingOfTheAccountIsLogged) {
  std::shared_ptr<DataCoreMount> mount = OpenCleanupReady();
  SyncHost* host = mount->sync_host();
  std::unique_ptr<SyncPaneHandle> pane = host->OpenPane();
  host_v1::Completed devices;
  devices.ticket = LastTicket();
  auto& listed = devices.result.emplace<host_v1::Completed::kAccountDevices>();
  listed.outcome = host_v1::AccountDevicesOutcome::kListed;
  host_v1::AccountDevice device;
  device.id = "DEV-ID-1";
  device.name = "DEV-NAME-1";
  device.this_device = true;
  listed.devices.push_back(device);
  host->RunCleanup(host_v1::SyncCleanupMode::kRemoveThisDevice);
  Push(*mount, CompletedBytes(devices));
  Push(*mount, RequestsListed(LastTicket()));
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kDeviceRemoved));
  Finish(*mount);
  ASSERT_FALSE(notes_.empty());
  for (const std::string& line : notes_) {
    EXPECT_EQ(std::string::npos, line.find("DEV-NAME-1")) << line;
    EXPECT_EQ(std::string::npos, line.find("DEV-ID-1")) << line;
    EXPECT_EQ(std::string::npos, line.find(kStore)) << line;
    EXPECT_EQ(std::string::npos, line.find("account-1")) << line;
  }
}

// The pane's source reaches the host's cleanup through
// the mount's inputs and shows it in its snapshot.
TEST_F(SyncPaneCleanupTest, ThePaneSourceRunsTheCleanupAndShowsIt) {
  auto inputs = std::make_shared<SyncInputs>();
  std::shared_ptr<SyncHostConfig> config = CleanupConfig();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  MountAndStart(*mount);
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
  std::unique_ptr<SyncPaneSource> source = inputs->OpenPane(nullptr);
  ASSERT_NE(nullptr, source);
  Push(*mount, DevicesListed(LastTicket()));
  Push(*mount, RequestsListed(LastTicket()));
  NewKinds();
  int changes = 0;
  source->SetListener([&] { ++changes; });
  source->RetryPendingCleanup();
  EXPECT_EQ(kNothing, NewKinds()) << "nothing pending";
  source->RunCleanup(SyncCleanupAction::kSetUpAgain);
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kReconfigureSync}),
            NewKinds());
  EXPECT_TRUE(source->Snapshot().cleanup_running);
  EXPECT_LE(1, changes);
  source->RunCleanup(SyncCleanupAction::kRemoveThisDevice);
  EXPECT_EQ(kNothing, NewKinds()) << "one at a time";
  host_v1::Completed completed;
  completed.ticket = TicketOf(api_, host_v1::Submission::kReconfigureSync);
  host_v1::SyncCleanup& answer =
      completed.result.emplace<host_v1::Completed::kSyncCleanup>();
  answer.mode = host_v1::SyncCleanupMode::kReconfigure;
  answer.outcome = host_v1::SyncCleanupOutcome::kPending;
  Push(*mount, CompletedBytes(completed));
  EXPECT_EQ("pending", source->Snapshot().cleanup_message);
  EXPECT_TRUE(source->Snapshot().cleanup_pending);
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_FALSE(source->Snapshot().cleanup_running);
  NewKinds();
  source->RetryPendingCleanup();
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kReconfigureSync}),
            NewKinds());
  source.reset();
  Finish(*mount);
}

// The other two actions reach their works.
TEST_F(SyncPaneCleanupTest, EachActionHasItsWork) {
  auto inputs = std::make_shared<SyncInputs>();
  std::shared_ptr<SyncHostConfig> config = CleanupConfig();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  MountAndStart(*mount);
  NewKinds();
  inputs->RunCleanup(SyncCleanupAction::kRemoveThisDevice);
  EXPECT_EQ(kRemoval, NewKinds());
  Push(*mount,
       CleanupCompleted(TicketOf(api_, host_v1::Submission::kRemoveThisDevice),
                        host_v1::SyncCleanupOutcome::kLastActiveDevice));
  inputs->RunCleanup(SyncCleanupAction::kResetAccountSyncData);
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kResetAccountSyncData}),
            NewKinds());
  Finish(*mount);
  inputs->RunCleanup(SyncCleanupAction::kSetUpAgain);
  inputs->RetryPendingCleanup();
  EXPECT_EQ(kNothing, NewKinds()) << "after the end";
}

// --- The pane's work ---

// Choice: as MakeSetup.
TEST_F(SyncHostTest, NoPaneBeforeTheMountIsReadyOrAfterTheEnd) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  ASSERT_NE(nullptr, mount);
  EXPECT_EQ(nullptr, mount->sync_host()->OpenPane());
  MountAndInitialize(*mount);
  EXPECT_NE(nullptr, mount->sync_host()->OpenPane());
  mount->sync_host()->End();
  EXPECT_EQ(nullptr, mount->sync_host()->OpenPane());
  EndOnThisThread(*mount);
}

// Mac DataCoreSyncPaneView.swift:93-96.
// (a): the sync view first, then Open: with the sync ready the requests are
// read after the devices, which only a pane told of the view does.
TEST_F(SyncHostTest, APaneReadsAtOnceWithTheSyncViewItWasOpenedWith) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = mount->sync_host()->OpenPane();
  ASSERT_NE(nullptr, pane);
  EXPECT_EQ(kDevicesRead, NewKinds());
  EXPECT_EQ(SyncState::kReady, pane->sync_view().state);
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_EQ(kRequestsRead, NewKinds());
  EndOnThisThread(*mount);
}

// Choice: every Completed is routed to the pane.
TEST_F(SyncHostTest, ACompletedReachesThePaneAndTellsItsOwnerOnce) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  MountAndInitialize(*mount);
  std::unique_ptr<SyncPaneHandle> pane = mount->sync_host()->OpenPane();
  ASSERT_NE(nullptr, pane);
  int changes = 0;
  pane->SetOnChange([&] { ++changes; });
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_EQ(1, changes);
  EXPECT_EQ(sync::DeviceListing::kListed, pane->view().listing);
  ASSERT_EQ(1U, pane->view().devices.size());
  EXPECT_EQ("Laptop", pane->view().devices[0].name);
  EndOnThisThread(*mount);
}

// Choice: one change callback (the addition (c)).
// (c): the sync view alone, and a change of both, is one call each.
TEST_F(SyncHostTest, OneInputThatChangesTheSyncViewTellsTheOwnerOnce) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  MountAndInitialize(*mount);
  std::unique_ptr<SyncPaneHandle> pane = mount->sync_host()->OpenPane();
  ASSERT_NE(nullptr, pane);
  Push(*mount, DevicesListed(LastTicket(),
                             host_v1::AccountDevicesOutcome::kUnavailable));
  NewKinds();
  int changes = 0;
  pane->SetOnChange([&] { ++changes; });
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kWaiting));
  EXPECT_EQ(1, changes);
  EXPECT_EQ(SyncState::kWaiting, pane->sync_view().state);
  // Ready: the view changes and the failed list is read again (Loading).
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
  EXPECT_EQ(2, changes);
  EXPECT_EQ(SyncState::kReady, pane->sync_view().state);
  EXPECT_EQ(sync::DeviceListing::kLoading, pane->view().listing);
  EXPECT_EQ(kDevicesRead, NewKinds());
  EndOnThisThread(*mount);
}

// Mac DataCoreSyncPaneView.swift:171-185.
TEST_F(SyncHostTest, ATickAndAStartOverNoticeReadTheRequests) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  pane->Tick();
  EXPECT_EQ(kRequestsRead, NewKinds());
  Push(*mount, RequestsListed(LastTicket()));
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kRequestsRead, NewKinds());
  EndOnThisThread(*mount);
}

// The handle forwards the user's decision
// to the pane's work (PaneWork::Approve, Deny; Mac
// DataCoreSyncPaneView.swift:193-211): one submission with the row's code,
// the id busy until its reads end; nothing after the end.
TEST_F(SyncHostTest, ThePaneHandleForwardsApproveAndDeny) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  pane->Approve("req-1", "ABCD-1234");
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kApproveJoinRequest}),
            NewKinds());
  EXPECT_EQ((std::vector<std::string>{"req-1"}), pane->view().busy_requests);
  std::vector<FakeCoreApi::Call> submits = api_.CallsOf("Submit");
  ASSERT_FALSE(submits.empty());
  const std::optional<host_v1::Submission> approve =
      host_v1::Decode<host_v1::Submission>(submits.back().bytes);
  if (!approve.has_value()) {
    FAIL() << "no submission";
  }
  const host_v1::ApproveJoinRequest* approved =
      std::get_if<host_v1::Submission::kApproveJoinRequest>(&approve->work);
  ASSERT_NE(nullptr, approved);
  EXPECT_EQ("req-1", approved->request_id);
  EXPECT_EQ("ABCD-1234", approved->verification_code);
  EXPECT_EQ(kStore, approved->store);
  // The decision's answer, then its two reads: the id is free again.
  host_v1::Completed decision;
  decision.ticket = LastTicket();
  decision.result.emplace<host_v1::Completed::kJoinRequestDecision>().outcome =
      host_v1::JoinRequestDecisionOutcome::kApproved;
  Push(*mount, CompletedBytes(decision));
  Push(*mount, RequestsListed(LastTicket()));
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_TRUE(pane->view().busy_requests.empty());
  NewKinds();
  pane->Deny("req-2");
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kDenyJoinRequest}),
            NewKinds());
  submits = api_.CallsOf("Submit");
  const std::optional<host_v1::Submission> deny =
      host_v1::Decode<host_v1::Submission>(submits.back().bytes);
  if (!deny.has_value()) {
    FAIL() << "no submission";
  }
  const host_v1::DenyJoinRequest* denied =
      std::get_if<host_v1::Submission::kDenyJoinRequest>(&deny->work);
  ASSERT_NE(nullptr, denied);
  EXPECT_EQ("req-2", denied->request_id);
  EndOnThisThread(*mount);
  pane->Approve("req-3", "ABCD-1234");
  pane->Deny("req-3");
  EXPECT_EQ(kNothing, NewKinds());
}

// The handle forwards the answer to
// another device's request to start sync over (PaneWork::ApproveStartOver,
// DeclineStartOver, DismissStartOverAnswer; Mac DataCoreSyncPaneView.swift:
// 226-252, :794-800): the approval with the step's id and code, the decline
// with the listed request's id, the answer kept until dismissed; nothing
// after the end.
TEST_F(SyncHostTest, ThePaneHandleForwardsTheStartOverAnswer) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  pane->ApproveStartOver("join-1", "ABCD-1234");
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kApproveJoinRequest}),
            NewKinds());
  EXPECT_TRUE(pane->view().answering_start_over);
  std::vector<FakeCoreApi::Call> submits = api_.CallsOf("Submit");
  ASSERT_FALSE(submits.empty());
  const std::optional<host_v1::Submission> approve =
      host_v1::Decode<host_v1::Submission>(submits.back().bytes);
  if (!approve.has_value()) {
    FAIL() << "no submission";
  }
  const host_v1::ApproveJoinRequest* approved =
      std::get_if<host_v1::Submission::kApproveJoinRequest>(&approve->work);
  ASSERT_NE(nullptr, approved);
  EXPECT_EQ("join-1", approved->request_id);
  EXPECT_EQ("ABCD-1234", approved->verification_code);
  host_v1::Completed decision;
  decision.ticket = LastTicket();
  decision.result.emplace<host_v1::Completed::kJoinRequestDecision>().outcome =
      host_v1::JoinRequestDecisionOutcome::kApproved;
  Push(*mount, CompletedBytes(decision));
  // The requests read after it lists a new request to start over.
  host_v1::Completed listed;
  listed.ticket = LastTicket();
  auto& requests = listed.result.emplace<host_v1::Completed::kJoinRequests>();
  requests.outcome = host_v1::JoinRequestsOutcome::kListed;
  requests.start_over.emplace().join_request_id = "join-2";
  Push(*mount, CompletedBytes(std::move(listed)));
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_FALSE(pane->view().answering_start_over);
  EXPECT_EQ(sync::StartOverAnswer::kApproved, pane->view().start_over_answer);
  NewKinds();
  pane->DismissStartOverAnswer();
  EXPECT_EQ(sync::StartOverAnswer::kNone, pane->view().start_over_answer);
  pane->DeclineStartOver();
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kDenyJoinRequest}),
            NewKinds());
  submits = api_.CallsOf("Submit");
  const std::optional<host_v1::Submission> deny =
      host_v1::Decode<host_v1::Submission>(submits.back().bytes);
  if (!deny.has_value()) {
    FAIL() << "no submission";
  }
  const host_v1::DenyJoinRequest* denied =
      std::get_if<host_v1::Submission::kDenyJoinRequest>(&deny->work);
  ASSERT_NE(nullptr, denied);
  EXPECT_EQ("join-2", denied->request_id);
  EndOnThisThread(*mount);
  pane->ApproveStartOver("join-3", "ABCD-1234");
  pane->DeclineStartOver();
  pane->DismissStartOverAnswer();
  EXPECT_EQ(kNothing, NewKinds());
}

// Mac DataCoreSyncPaneView.swift:171-174, :179-185, :149-156.
TEST_F(SyncHostTest, WhileASetupIsOpenThePaneWaitsAndItsCloseReads) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  std::unique_ptr<SyncSetupHandle> first = mount->sync_host()->MakeSetup();
  std::unique_ptr<SyncSetupHandle> second = mount->sync_host()->MakeSetup();
  pane->Tick();
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kNothing, NewKinds());
  first.reset();
  pane->Tick();
  EXPECT_EQ(kNothing, NewKinds());
  second.reset();
  EXPECT_EQ(kDevicesRead, NewKinds());
  Push(*mount, DevicesListed(LastTicket()));
  pane->Tick();
  EXPECT_EQ(kRequestsRead, NewKinds());
  EndOnThisThread(*mount);
}

// Mac DataCoreSyncPaneView.swift:172. Choice: the reads that Open() asks
// for still go (PaneWork takes no setup before Open()).
TEST_F(SyncHostTest, APaneOpenedWhileASetupIsOpenWaitsToo) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  pane->Tick();
  EXPECT_EQ(kNothing, NewKinds());
  EndOnThisThread(*mount);
}

// Mac DataCoreSyncPaneView.swift:133-135.
TEST_F(SyncHostTest, APairedSetupReadsTheDevicesOfThePaneAgain) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  ASSERT_NE(nullptr, setup);
  setup->Start();
  NewKinds();
  Push(*mount, SetupStateBytes(LastTicket(), host_v1::SetupStage::kPaired));
  const std::vector<size_t> expected = {
      host_v1::Submission::kUnlockSync,
      host_v1::Submission::kListAccountDevices};
  EXPECT_EQ(expected, NewKinds());
  EndOnThisThread(*mount);
}

// Choice: the addition (d).
// (d): told once; no change is told for it, nothing acts after, and a setup
// that an owner destroys at the end starts no read.
TEST_F(SyncHostTest, TheEndTellsThePaneOnceAndNothingActsAfterIt) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  setup->SetOnEnded([&] { setup.reset(); });
  int changes = 0;
  int ended = 0;
  pane->SetOnChange([&] { ++changes; });
  pane->SetOnEnded([&] { ++ended; });
  EndOnThisThread(*mount);
  EXPECT_EQ(1, ended);
  EXPECT_EQ(0, changes);
  EXPECT_EQ(nullptr, setup);
  EXPECT_TRUE(pane->ended());
  EXPECT_EQ(sync::PaneView(), pane->view());
  EXPECT_EQ(sync::SyncView(), pane->sync_view());
  pane->Tick();
  EXPECT_EQ(kNothing, NewKinds());
}

// Under ASan: a handle may outlive its mount, and be destroyed inside its
// own callbacks.
// Choice: as the setup handle.
TEST_F(SyncHostTest, HandlesOutliveTheirMountAndThePaneCallbacksMayDestroy) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> kept = OpenDrainedPane(*mount);
  std::unique_ptr<SyncPaneHandle> gone = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, kept);
  ASSERT_NE(nullptr, gone);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  gone->SetOnEnded([&] { gone.reset(); });
  EndOnThisThread(*mount);
  EXPECT_EQ(nullptr, gone);
  mount.reset();
  sequence_.RunAll();
  EXPECT_TRUE(kept->ended());
  kept->Tick();
  kept.reset();
  setup.reset();
}

// Choice: as the setup handle.
TEST_F(SyncHostTest, TheChangeCallbackMayDestroyThePaneHandle) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> by_answer = mount->sync_host()->OpenPane();
  ASSERT_NE(nullptr, by_answer);
  const uint64_t read = LastTicket();
  std::unique_ptr<SyncPaneHandle> by_view = mount->sync_host()->OpenPane();
  std::unique_ptr<SyncPaneHandle> other = mount->sync_host()->OpenPane();
  by_answer->SetOnChange([&] { by_answer.reset(); });
  Push(*mount, DevicesListed(read));
  EXPECT_EQ(nullptr, by_answer);
  by_view->SetOnChange([&] { by_view.reset(); });
  int changes = 0;
  other->SetOnChange([&] { ++changes; });
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kWaiting));
  EXPECT_EQ(nullptr, by_view);
  EXPECT_EQ(1, changes);
  EndOnThisThread(*mount);
}

// Mac DataCoreSyncPaneView.swift:104-116 (stop at onDisappear).
TEST_F(SyncHostTest, AClosedPaneReadsNothingMore) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kRequestsRead, NewKinds());
  Push(*mount, RequestsListed(LastTicket()));
  pane.reset();
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kNothing, NewKinds());
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  setup.reset();
  EXPECT_EQ(kNothing, NewKinds());
  EndOnThisThread(*mount);
}

// Choice: what the panes are told of the setups is what holds when each one
// is told, whatever an owner did meanwhile.
TEST_F(SyncHostTest, ASetupOpenedWhileThePanesAreToldOfACloseHoldsForAll) {
  std::shared_ptr<DataCoreMount> mount = OpenWithSync();
  MountAndInitialize(*mount);
  std::unique_ptr<SyncPaneHandle> first = mount->sync_host()->OpenPane();
  const uint64_t first_read = LastTicket();
  std::unique_ptr<SyncPaneHandle> second = mount->sync_host()->OpenPane();
  const uint64_t second_read = LastTicket();
  for (uint64_t ticket : {first_read, second_read}) {
    Push(*mount,
         DevicesListed(ticket, host_v1::AccountDevicesOutcome::kUnavailable));
  }
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  std::unique_ptr<SyncSetupHandle> next;
  // The close reads the failed list again, which changes the first pane.
  first->SetOnChange([&] {
    if (!next) {
      next = mount->sync_host()->MakeSetup();
    }
  });
  NewKinds();
  setup.reset();
  ASSERT_NE(nullptr, next);
  EXPECT_EQ(kDevicesRead, NewKinds());  // The first pane's, not the second's.
  EndOnThisThread(*mount);
}

// Choice: as PaneWork's and SetupFlow's listeners, the pane's callback is not
// called from inside itself.
TEST_F(SyncHostTest, TheChangeCallbackIsNotEnteredAgainFromInsideItself) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> pane = mount->sync_host()->OpenPane();
  Push(*mount, DevicesListed(LastTicket()));
  Push(*mount, RequestsListed(LastTicket(), {"r1"}));
  ASSERT_EQ(1U, pane->view().requests.size());
  int depth = 0;
  int deepest = 0;
  int calls = 0;
  pane->SetOnChange([&] {
    deepest = std::max(deepest, ++depth);
    ++calls;
    pane->Tick();  // Approvals are not possible any more: the rows go.
    --depth;
  });
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kWaiting));
  EXPECT_TRUE(pane->view().requests.empty());
  EXPECT_EQ(1, deepest);
  EXPECT_EQ(2, calls);
  EndOnThisThread(*mount);
}

// (d): a setup that a pane's owner destroys at the end starts no read in a
// pane that is told of the end after it.
TEST_F(SyncHostTest, ASetupDestroyedByAPaneAtTheEndReachesNoOtherPane) {
  std::shared_ptr<DataCoreMount> mount = OpenReady();
  std::unique_ptr<SyncPaneHandle> first = OpenDrainedPane(*mount);
  std::unique_ptr<SyncPaneHandle> second = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, second);
  std::unique_ptr<SyncSetupHandle> setup = mount->sync_host()->MakeSetup();
  first->SetOnEnded([&] { setup.reset(); });
  mount->sync_host()->End();
  EXPECT_EQ(nullptr, setup);
  EXPECT_EQ(kNothing, NewKinds());
  EndOnThisThread(*mount);
}

// --- The Sync pane's source over the handle ---

// The pane opened through the mount's inputs: the snapshot follows the
// handle's views, the listener is told of a change, the end once.
TEST_F(SyncHostTest, ThePaneSourceFollowsTheHandleAndItsEnd) {
  auto inputs = std::make_shared<SyncInputs>();
  std::shared_ptr<SyncHostConfig> config = Config();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  EXPECT_EQ(nullptr, inputs->OpenPane(nullptr)) << "before MountReady";
  MountAndInitialize(*mount);
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
  NewKinds();
  std::unique_ptr<SyncPaneSource> source = inputs->OpenPane(nullptr);
  ASSERT_NE(nullptr, source);
  EXPECT_EQ(kDevicesRead, NewKinds()) << "the first read at once";
  EXPECT_EQ("ready", source->Snapshot().state);
  EXPECT_EQ("loading", source->Snapshot().listing);
  int changes = 0;
  int ends = 0;
  source->SetListener([&] { ++changes; });
  source->SetEnded([&] { ++ends; });
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_EQ(1, changes);
  const SyncPaneSnapshot listed = source->Snapshot();
  EXPECT_EQ("listed", listed.listing);
  ASSERT_EQ(1U, listed.devices.size());
  EXPECT_EQ("Laptop", listed.devices[0].name);
  EXPECT_TRUE(listed.devices[0].this_device);
  mount->sync_host()->End();
  EXPECT_EQ(1, ends);
  EXPECT_EQ("not_started", source->Snapshot().state);
  NewKinds();  // What the end itself submits.
  source->Tick();
  EXPECT_EQ(kNothing, NewKinds());
  EndOnThisThread(*mount);
  EXPECT_EQ(1, ends);
}

// The source owns the handle: destroying it closes the pane's work (no read
// at a start-over notice); its listener may destroy it.
TEST_F(SyncHostTest, DestroyingThePaneSourceClosesItsWork) {
  auto inputs = std::make_shared<SyncInputs>();
  std::shared_ptr<SyncHostConfig> config = Config();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  MountAndInitialize(*mount);
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
  std::unique_ptr<SyncPaneSource> source = inputs->OpenPane(nullptr);
  ASSERT_NE(nullptr, source);
  source->SetListener([&] { source.reset(); });
  Push(*mount, DevicesListed(LastTicket()));
  EXPECT_EQ(nullptr, source);
  NewKinds();
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kNothing, NewKinds());
  EndOnThisThread(*mount);
}

// The pane's source opens a setup on its own mount (Mac
// DataCoreSyncPaneView.swift:127-139, boundCore), not started (the owner
// starts it, :137-138); the panes wait while it is open (:171-172); none
// after the mount's end.
TEST_F(SyncHostTest, ThePaneSourceOpensASetupOnItsMount) {
  auto inputs = std::make_shared<SyncInputs>();
  std::shared_ptr<SyncHostConfig> config = Config();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  MountAndInitialize(*mount);
  std::unique_ptr<SyncPaneSource> source = inputs->OpenPane(nullptr);
  ASSERT_NE(nullptr, source);
  Push(*mount, DevicesListed(LastTicket()));
  NewKinds();
  std::unique_ptr<SyncSetupSource> setup = source->OpenSetup();
  ASSERT_NE(nullptr, setup);
  EXPECT_EQ(kNothing, NewKinds()) << "not started by the factory";
  EXPECT_EQ("checking", setup->Snapshot().page);
  setup->Start();
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kInspectSetup}),
            NewKinds());
  setup.reset();
  mount->sync_host()->End();
  EXPECT_EQ(nullptr, source->OpenSetup()) << "after the end";
  EndOnThisThread(*mount);
}

// Sync Now reaches the model (Mac DataCoreSyncPaneView.swift:255-256,
// AccountDataCore.swift:446-457): a round while ready, none before.
TEST_F(SyncHostTest, ThePanesSyncNowAsksForARoundWhileReady) {
  auto inputs = std::make_shared<SyncInputs>();
  std::shared_ptr<SyncHostConfig> config = Config();
  config->inputs = inputs;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  MountAndInitialize(*mount);
  std::unique_ptr<SyncPaneSource> source = inputs->OpenPane(nullptr);
  ASSERT_NE(nullptr, source);
  Push(*mount, DevicesListed(LastTicket()));
  NewKinds();
  source->SyncNow();
  EXPECT_EQ(kNothing, NewKinds()) << "not ready";
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
  NewKinds();
  source->SyncNow();
  EXPECT_EQ((std::vector<size_t>{host_v1::Submission::kRequestSync}),
            NewKinds());
  EndOnThisThread(*mount);
}

// The key store's answer comes back on the UI thread, to a source that is
// still there only.
TEST_F(SyncHostTest, ThePanesKeyStoreCheckAnswersOnTheUiThread) {
  auto inputs = std::make_shared<SyncInputs>();
  std::shared_ptr<SyncHostConfig> config = Config();
  config->inputs = inputs;
  bool store_usable = false;
  config->availability = [&](sync::DeviceKeyVault&,
                             const std::function<void(bool)>& done) {
    done(store_usable);
  };
  DataCoreHost host = Host(config);
  std::shared_ptr<DataCoreMount> mount = Open(Account(), host);
  MountAndInitialize(*mount);
  std::unique_ptr<SyncPaneSource> source =
      inputs->OpenPane(ClosurePoster(host.post_from_any_thread));
  ASSERT_NE(nullptr, source);
  std::vector<bool> answers;
  source->CheckKeyStore([&](bool usable) { answers.push_back(usable); });
  EXPECT_TRUE(answers.empty()) << "from a later task";
  shell_.RunAnyThreadTasks();
  EXPECT_EQ((std::vector<bool>{false}), answers);
  store_usable = true;
  source->CheckKeyStore([&](bool usable) { answers.push_back(usable); });
  source->CheckKeyStore([&](bool usable) { answers.push_back(usable); });
  source.reset();
  shell_.RunAnyThreadTasks();
  EXPECT_EQ((std::vector<bool>{false}), answers) << "the source is gone";
  EndOnThisThread(*mount);
}

// --- The replace's record and its resume at the mount (Mac
// AccountDataCore.swift:776-781, DataCoreReplace.swift:
// 60-113) ---

struct ReplaceLog {
  std::mutex mutex;
  std::optional<sync::ReplaceRecord> record;
  std::vector<std::string> calls;
  int stores_made = 0;
  bool destroyed = false;
  std::thread::id destroyed_on;
};

// Answers inside the call; the host hands every answer to the UI thread.
class MemoryReplaceRecord final : public sync::ReplaceRecordStore {
 public:
  explicit MemoryReplaceRecord(std::shared_ptr<ReplaceLog> log)
      : log_(std::move(log)) {}
  ~MemoryReplaceRecord() override {
    std::lock_guard<std::mutex> lock(log_->mutex);
    log_->destroyed = true;
    log_->destroyed_on = std::this_thread::get_id();
  }
  void Read(std::function<void(sync::ReplaceRecordRead)> done) override {
    sync::ReplaceRecordRead read;
    {
      std::lock_guard<std::mutex> lock(log_->mutex);
      log_->calls.push_back("read");
      read.readable = true;
      read.record = log_->record;
    }
    done(std::move(read));
  }
  void Write(sync::ReplaceRecord record,
             std::function<void(bool)> done) override {
    {
      std::lock_guard<std::mutex> lock(log_->mutex);
      log_->calls.push_back("write");
      log_->record = std::move(record);
    }
    done(true);
  }
  void Remove(std::function<void(bool)> done) override {
    {
      std::lock_guard<std::mutex> lock(log_->mutex);
      log_->calls.push_back("remove");
      log_->record.reset();
    }
    done(true);
  }

 private:
  const std::shared_ptr<ReplaceLog> log_;
};

std::string ReplacementCompleted(uint64_t ticket,
                                 host_v1::LocalReplacementOutcome outcome) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<host_v1::Completed::kLocalReplacement>().outcome =
      outcome;
  return CompletedBytes(std::move(completed));
}

class SyncReplaceTest : public SyncCleanupTest {
 protected:
  std::shared_ptr<SyncHostConfig> ReplaceConfig() {
    std::shared_ptr<SyncHostConfig> config = CleanupConfig();
    std::shared_ptr<ReplaceLog> log = replace_;
    config->make_replace_record = [log](const DataCoreAccount&) {
      {
        std::lock_guard<std::mutex> lock(log->mutex);
        ++log->stores_made;
      }
      return std::make_unique<MemoryReplaceRecord>(log);
    };
    return config;
  }
  void Keep(bool replaced) {
    std::lock_guard<std::mutex> lock(replace_->mutex);
    replace_->record =
        sync::ReplaceRecord{std::string(16, '\x5a'), {"Profile 2"}, replaced};
  }
  std::vector<std::string> Calls() {
    std::lock_guard<std::mutex> lock(replace_->mutex);
    return replace_->calls;
  }
  std::optional<sync::ReplaceRecord> Kept() {
    std::lock_guard<std::mutex> lock(replace_->mutex);
    return replace_->record;
  }

  std::shared_ptr<ReplaceLog> replace_ = std::make_shared<ReplaceLog>();
};

// A kept record's work is sent again once, after the first load and
// the cleanup's resume, with the record's operation and Profiles; the
// answer REPLACED marks the record replaced (Mac REPL:77-87).
TEST_F(SyncReplaceTest, AKeptReplaceIsSentAgainAfterTheFirstLoad) {
  Keep(/*replaced=*/false);
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(ReplaceConfig()));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  EXPECT_TRUE(Calls().empty());
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kReplaceLocalData));
  mount->StartSync();
  Settle(*mount);
  EXPECT_EQ(1, record_->reads) << "the cleanup's record first";
  ASSERT_EQ(1U, CountKind(api_, host_v1::Submission::kReplaceLocalData));
  const uint64_t ticket =
      TicketOf(api_, host_v1::Submission::kReplaceLocalData);
  api_.QueuePoll(Poll(ReplacementCompleted(
      ticket, host_v1::LocalReplacementOutcome::kReplaced)));
  Settle(*mount);
  EXPECT_EQ((std::vector<std::string>{"read", "write"}), Calls());
  ASSERT_TRUE(Kept().has_value());
  EXPECT_TRUE(Kept().value_or(sync::ReplaceRecord()).replaced);
  // Once per mount.
  mount->StartSync();
  Settle(*mount);
  EXPECT_EQ(1U, CountKind(api_, host_v1::Submission::kReplaceLocalData));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// Mac REPL:77-87: NOTHING_REVIEWED removes the record; no record, nothing
// sent.
TEST_F(SyncReplaceTest, AnAnswerThatEndsTheWorkRemovesTheRecord) {
  Keep(/*replaced=*/false);
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(ReplaceConfig()));
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  const uint64_t ticket =
      TicketOf(api_, host_v1::Submission::kReplaceLocalData);
  ASSERT_NE(0U, ticket);
  api_.QueuePoll(Poll(ReplacementCompleted(
      ticket, host_v1::LocalReplacementOutcome::kNothingReviewed)));
  Settle(*mount);
  EXPECT_EQ((std::vector<std::string>{"read", "remove"}), Calls());
  EXPECT_FALSE(Kept().has_value());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

TEST_F(SyncReplaceTest, NoRecordSendsNothing) {
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(ReplaceConfig()));
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  EXPECT_EQ((std::vector<std::string>{"read"}), Calls());
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kReplaceLocalData));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// Without make_replace_record no record is made and nothing is resumed.
TEST_F(SyncReplaceTest, WithoutTheConfigurationNothingIsResumed) {
  Keep(/*replaced=*/false);
  std::shared_ptr<DataCoreMount> mount = OpenWithCleanup();
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  EXPECT_EQ(0, replace_->stores_made);
  EXPECT_TRUE(Calls().empty());
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kReplaceLocalData));
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// The record goes on the sequence with the vault, as the cleanup's.
TEST_F(SyncReplaceTest, TheRecordGoesOnTheSequenceWithTheVault) {
  ThreadSyncSequence thread_sequence;
  std::shared_ptr<SyncHostConfig> config = ReplaceConfig();
  config->sequence = &thread_sequence;
  std::shared_ptr<DataCoreMount> mount = Open(Account(), Host(config));
  ASSERT_NE(nullptr, mount);
  MountAndInitialize(*mount);
  const std::thread::id sequence_thread = Flush(thread_sequence);
  EndOnThisThread(*mount);
  mount.reset();
  Flush(thread_sequence);
  std::lock_guard<std::mutex> lock(replace_->mutex);
  EXPECT_EQ(1, replace_->stores_made);
  EXPECT_TRUE(replace_->destroyed);
  EXPECT_EQ(sequence_thread, replace_->destroyed_on);
}

// Mac AccountDataCore.swift:817: the guest's store has no replace record.
TEST_F(SyncReplaceTest, TheGuestGetsNoReplaceRecord) {
  Keep(/*replaced=*/false);
  std::shared_ptr<DataCoreMount> mount =
      Open(Account(/*guest=*/true), Host(ReplaceConfig()));
  ASSERT_NE(nullptr, mount);
  MountAndStart(*mount);
  EXPECT_EQ(0, replace_->stores_made);
  EXPECT_EQ(0U, CountKind(api_, host_v1::Submission::kReplaceLocalData));
  EndOnThisThread(*mount);
}

// --- The start-over context, the fresh sign-in and the notice ---

// What the fresh sign-in binding of the configuration saw. It behaves as
// the client's one opener (client/fresh_sign_in_opener.h): one sign-in at a
// time (a second Begin hears kFailed at once), and Cancel hands the running
// one kCancelled from inside the call.
struct SignIns {
  int begun = 0;
  int cancelled = 0;
  std::function<void(sync::FreshSignInResult)> running;
  // Answered from inside begin, when set.
  std::optional<sync::FreshSignInResult> at_once;
  // Cancel answers the running sign-in (the opener's way); false: its
  // answer comes later, or never.
  bool cancel_answers = true;
};

const std::vector<size_t> kStartOverSent = {host_v1::Submission::kStartOver};
const std::vector<size_t> kStartOverRead = {
    host_v1::Submission::kReadStartOver};

class StartOverHostTest : public SyncHostTest {
 protected:
  std::shared_ptr<SyncHostConfig> StartOverConfig(bool flag, bool bound) {
    std::shared_ptr<SyncHostConfig> config = Config();
    config->start_over_requests = flag;
    if (!bound) {
      return config;
    }
    std::shared_ptr<SignIns> sign_ins = sign_ins_;
    config->begin_fresh_sign_in =
        [sign_ins](std::function<void(sync::FreshSignInResult)> done) {
          ++sign_ins->begun;
          if (sign_ins->at_once) {
            done(*sign_ins->at_once);
            return;
          }
          if (sign_ins->running) {
            done(sync::FreshSignInResult::kFailed);
            return;
          }
          sign_ins->running = std::move(done);
        };
    config->cancel_fresh_sign_in = [sign_ins] {
      ++sign_ins->cancelled;
      if (!sign_ins->cancel_answers) {
        return;
      }
      const std::function<void(sync::FreshSignInResult)> running =
          std::exchange(sign_ins->running, nullptr);
      if (running) {
        running(sync::FreshSignInResult::kCancelled);
      }
    };
    return config;
  }
  std::shared_ptr<DataCoreMount> OpenStartOver(bool flag = true,
                                               bool bound = true) {
    std::shared_ptr<DataCoreMount> mount =
        Open(Account(), Host(StartOverConfig(flag, bound)));
    if (mount) {
      MountAndInitialize(*mount);
    }
    return mount;
  }
  // A setup started on the method page: InspectSetup JOIN_REQUIRED reads
  // the account (FLOW:484-491), CreateAccountKeys JOIN_REQUIRED.
  std::unique_ptr<SyncSetupHandle> OnTheMethodPage(DataCoreMount& mount) {
    std::unique_ptr<SyncSetupHandle> setup = mount.sync_host()->MakeSetup();
    if (!setup) {
      return nullptr;
    }
    setup->Start();
    host_v1::Completed inspected;
    inspected.ticket = LastTicket();
    inspected.result.emplace<host_v1::Completed::kSetupState>().stage =
        host_v1::SetupStage::kJoinRequired;
    Push(mount, CompletedBytes(inspected));
    host_v1::Completed keys;
    keys.ticket = LastTicket();
    keys.result.emplace<host_v1::Completed::kAccountKeys>().state =
        host_v1::AccountKeysState::kJoinRequired;
    Push(mount, CompletedBytes(keys));
    NewKinds();
    return setup;
  }
  // The method page, the explanation, Continue: the sign-in runs.
  std::unique_ptr<SyncSetupHandle> SigningIn(DataCoreMount& mount) {
    std::unique_ptr<SyncSetupHandle> setup = OnTheMethodPage(mount);
    if (setup) {
      setup->ShowStartOver();
      setup->ContinueStartOver();
    }
    return setup;
  }
  // The core's answer to the last StartOver / ReadStartOver.
  void Answer(DataCoreMount& mount, host_v1::StartOverOutcome outcome) {
    host_v1::Completed answer;
    answer.ticket = LastTicket();
    host_v1::StartOverState& state =
        answer.result.emplace<host_v1::Completed::kStartOver>();
    state.outcome = outcome;
    state.verification_code = kStartOverCode;
    state.execute_after_ms = 1700000000000;
    Push(mount, CompletedBytes(answer));
  }

  static constexpr char kStartOverCode[] = "VERI-5678";
  std::shared_ptr<SignIns> sign_ins_ = std::make_shared<SignIns>();
};

// Mac: FLOW:452-453 (offersStartOver = a context), ADC:281-286
// (the context only where the build offers it). Without the
// flag, or without the sign-in binding, no setup offers the third choice.
TEST_F(StartOverHostTest, TheContextOnlyWithTheFlagAndTheSignIn) {
  for (const auto& [flag, bound] :
       {std::pair{false, true}, std::pair{true, false},
        std::pair{true, true}}) {
    SCOPED_TRACE(std::to_string(flag) + std::to_string(bound));
    std::shared_ptr<DataCoreMount> mount = OpenStartOver(flag, bound);
    ASSERT_NE(nullptr, mount);
    std::unique_ptr<SyncSetupHandle> setup = OnTheMethodPage(*mount);
    ASSERT_NE(nullptr, setup);
    ASSERT_EQ(sync::SetupPage::kJoinMethod, setup->view().page);
    EXPECT_EQ(flag && bound, setup->view().offers_start_over);
    setup->ShowStartOver();
    EXPECT_EQ(flag && bound ? sync::SetupPage::kStartOverExplanation
                            : sync::SetupPage::kJoinMethod,
              setup->view().page);
    setup.reset();
    EndOnThisThread(*mount);
    sequence_.RunAll();
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
}

// Mac: FLOW:739-752: Continue asks for the sign-in once; its
// kSignedIn sends StartOver (FLOW:754-757).
TEST_F(StartOverHostTest, ContinueBeginsTheSignInAndItsResultAsks) {
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
  ASSERT_NE(nullptr, setup);
  EXPECT_EQ(1, sign_ins_->begun);
  EXPECT_EQ(sync::SetupPage::kStartOverSigningIn, setup->view().page);
  EXPECT_EQ(kNothing, NewKinds()) << "nothing is sent before the sign-in";
  ASSERT_TRUE(sign_ins_->running);
  std::exchange(sign_ins_->running,
                nullptr)(sync::FreshSignInResult::kSignedIn);
  EXPECT_EQ(kStartOverSent, NewKinds());
  EXPECT_EQ(sync::SetupPage::kWorking, setup->view().page);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// Each outcome as the flow takes it (FLOW:747-751), also when
// it comes from inside the begin (the opener's kFailed while another
// sign-in runs or when the session refuses).
TEST_F(StartOverHostTest, AnOutcomeFromInsideTheBeginIsTaken) {
  const std::pair<sync::FreshSignInResult, std::optional<sync::StartOverNote>>
      cases[] = {
          {sync::FreshSignInResult::kFailed,
           sync::StartOverNote::kSignInFailed},
          {sync::FreshSignInResult::kWrongAccount,
           sync::StartOverNote::kWrongAccount},
          {sync::FreshSignInResult::kCancelled, std::nullopt},
      };
  for (const auto& [result, note] : cases) {
    SCOPED_TRACE(static_cast<int>(result));
    sign_ins_->at_once = result;
    std::shared_ptr<DataCoreMount> mount = OpenStartOver();
    ASSERT_NE(nullptr, mount);
    std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
    ASSERT_NE(nullptr, setup);
    EXPECT_EQ(sync::SetupPage::kStartOverExplanation, setup->view().page);
    EXPECT_EQ(note, setup->view().start_over_note);
    EXPECT_EQ(kNothing, NewKinds());
    setup.reset();
    EXPECT_EQ(0, sign_ins_->cancelled) << "nothing of it runs";
    EndOnThisThread(*mount);
    sequence_.RunAll();
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  // kSignedIn from inside the begin asks at once.
  sign_ins_->at_once = sync::FreshSignInResult::kSignedIn;
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
  ASSERT_NE(nullptr, setup);
  EXPECT_EQ(kStartOverSent, NewKinds());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// The flow's destructor ends no sign-in, so
// the handle's does: a dropped setup (the layer gone, the
// window's Forget, a new host) cancels the sign-in it began, once; a late
// result is dropped (ASan sees no use of the gone flow).
TEST_F(StartOverHostTest, ADroppedSetupEndsItsSignInAndDropsALateResult) {
  sign_ins_->cancel_answers = false;
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
  ASSERT_NE(nullptr, setup);
  setup.reset();
  EXPECT_EQ(1, sign_ins_->cancelled);
  ASSERT_TRUE(sign_ins_->running);
  std::exchange(sign_ins_->running,
                nullptr)(sync::FreshSignInResult::kSignedIn);
  EXPECT_EQ(kNothing, NewKinds()) << "the dropped setup asks nothing";
  EndOnThisThread(*mount);
  sequence_.RunAll();
  EXPECT_EQ(1, sign_ins_->cancelled);
}

// The same for the mount's end (Release, or an end the client did not
// ask for): the sign-in ends once, its result reaches nothing.
TEST_F(StartOverHostTest, TheMountsEndEndsTheSignIn) {
  sign_ins_->cancel_answers = false;
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
  ASSERT_NE(nullptr, setup);
  int ended = 0;
  setup->SetOnEnded([&] { ++ended; });
  EndOnThisThread(*mount);
  EXPECT_EQ(1, ended);
  EXPECT_EQ(1, sign_ins_->cancelled);
  ASSERT_TRUE(sign_ins_->running);
  std::exchange(sign_ins_->running,
                nullptr)(sync::FreshSignInResult::kSignedIn);
  EXPECT_EQ(sync::SetupPage::kClosed, setup->view().page);
  setup.reset();
  EXPECT_EQ(1, sign_ins_->cancelled) << "not again at the handle's end";
  sequence_.RunAll();
}

// Mac: FLOW:729-734 (the sign-in's Cancel), :976-979 (the setup's Cancel on
// the sign-in page): each ends the sign-in once; Continue then begins a new
// one.
TEST_F(StartOverHostTest, CancelEndsTheSignInAndContinueBeginsAgain) {
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
  ASSERT_NE(nullptr, setup);
  setup->CancelStartOverSignIn();
  EXPECT_EQ(1, sign_ins_->cancelled);
  EXPECT_EQ(sync::SetupPage::kStartOverExplanation, setup->view().page);
  EXPECT_FALSE(setup->view().start_over_note.has_value());
  setup->ContinueStartOver();
  EXPECT_EQ(2, sign_ins_->begun);
  EXPECT_EQ(sync::SetupPage::kStartOverSigningIn, setup->view().page);
  setup->Cancel();
  EXPECT_EQ(2, sign_ins_->cancelled);
  setup.reset();
  EXPECT_EQ(2, sign_ins_->cancelled) << "nothing runs any more";
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// One opener for the process: a second setup's
// sign-in while one runs hears kFailed at once; dropping that second setup
// does not end the first one's sign-in.
TEST_F(StartOverHostTest, ASetupEndsOnlyTheSignInItBegan) {
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  std::unique_ptr<SyncSetupHandle> first = SigningIn(*mount);
  std::unique_ptr<SyncSetupHandle> second = SigningIn(*mount);
  ASSERT_NE(nullptr, first);
  ASSERT_NE(nullptr, second);
  EXPECT_EQ(2, sign_ins_->begun);
  EXPECT_EQ(sync::SetupPage::kStartOverExplanation, second->view().page);
  EXPECT_EQ(std::optional(sync::StartOverNote::kSignInFailed),
            second->view().start_over_note);
  second->Cancel();
  second.reset();
  EXPECT_EQ(0, sign_ins_->cancelled);
  EXPECT_EQ(sync::SetupPage::kStartOverSigningIn, first->view().page);
  first.reset();
  EXPECT_EQ(1, sign_ins_->cancelled);
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// Mac: PANE:176-185 (the notice: the open setup's page reads,
// else the requests), FLOW:788-793 (only on waiting and ready, nothing
// while a work runs). Never both: the pane's work waits while a setup is
// open.
TEST_F(StartOverHostTest, TheNoticeReachesTheOpenSetupAndNotThePane) {
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  Push(*mount, SyncStatusBytes(host_v1::SyncStatus::kReady));
  std::unique_ptr<SyncPaneHandle> pane = OpenDrainedPane(*mount);
  ASSERT_NE(nullptr, pane);
  std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
  ASSERT_NE(nullptr, setup);
  // On the sign-in page: nothing.
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kNothing, NewKinds());
  std::exchange(sign_ins_->running,
                nullptr)(sync::FreshSignInResult::kSignedIn);
  EXPECT_EQ(kStartOverSent, NewKinds());
  // While StartOver runs (working): nothing.
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kNothing, NewKinds());
  Answer(*mount, host_v1::StartOverOutcome::kPending);
  ASSERT_EQ(sync::SetupPage::kStartOverWaiting, setup->view().page);
  EXPECT_EQ(kStartOverCode, setup->view().verification_code);
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kStartOverRead, NewKinds()) << "one read, the pane reads nothing";
  Answer(*mount, host_v1::StartOverOutcome::kReady);
  ASSERT_EQ(sync::SetupPage::kStartOverReady, setup->view().page);
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kStartOverRead, NewKinds());
  Answer(*mount, host_v1::StartOverOutcome::kReady);
  // The setup gone: the notice is the pane's again.
  setup.reset();
  NewKinds();
  Push(*mount, DevicesListed(LastTicket()));
  Push(*mount, StartOverNoticeBytes());
  EXPECT_EQ(kRequestsRead, NewKinds());
  EndOnThisThread(*mount);
  sequence_.RunAll();
}

// No code of the start-over
// pages in the host's log lines.
TEST_F(StartOverHostTest, NothingOfTheStartOverIsLogged) {
  std::shared_ptr<DataCoreMount> mount = OpenStartOver();
  ASSERT_NE(nullptr, mount);
  std::unique_ptr<SyncSetupHandle> setup = SigningIn(*mount);
  ASSERT_NE(nullptr, setup);
  std::exchange(sign_ins_->running,
                nullptr)(sync::FreshSignInResult::kSignedIn);
  Answer(*mount, host_v1::StartOverOutcome::kPending);
  setup->Tick();
  Answer(*mount, host_v1::StartOverOutcome::kReady);
  setup->FinishStartOver();
  EndOnThisThread(*mount);
  sequence_.RunAll();
  EXPECT_FALSE(notes_.empty());
  for (const std::string& line : notes_) {
    EXPECT_EQ(std::string::npos, line.find(kStartOverCode)) << line;
    EXPECT_EQ(std::string::npos, line.find("1700000000000")) << line;
  }
}

}  // namespace
}  // namespace phi_client::data_core
