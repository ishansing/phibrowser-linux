// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Sync pane's client side: the source's lifecycle, the 3 s tick on the
// shell host's delayed tasks (FakeShellHost.tasks is the clock: the test runs
// them), the keyring check, the "sync" member and the checks of the intents.
// Sources of the expectations: "Mac: PANE:N" = phibrowser-mac
// origin/integration/phi-data-core 84ad0715
// Sources/UserInterface/Preferences/Devices/DataCoreSyncPaneView.swift line N;
// "Decided" = the user's decision; "A Linux choice" = a choice made where Mac
// says nothing.

#include "client/sync_pane.h"
#include "client/shell_json.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/test/fake_shell_host.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// What every fake source of one test records.
struct SourceLog {
  int opened = 0;
  int destroyed = 0;
  int ticks = 0;
  int sync_now = 0;
  int retries = 0;
  int checks = 0;
  // OpenSetup calls; the fake opens none.
  int setups = 0;
  // The cleanups asked for and the retries.
  std::vector<SyncCleanupAction> cleanups;
  int cleanup_retries = 0;
  // The decisions asked for: (id, code) and ids.
  std::vector<std::pair<std::string, std::string>> approvals;
  std::vector<std::string> denials;
  // The answers to a request to start sync over.
  std::vector<std::pair<std::string, std::string>> start_over_approvals;
  int start_over_declines = 0;
  int start_over_dismissals = 0;
  // Ticks per source, by its open number (from 1).
  std::vector<int> ticks_of;
  std::vector<std::function<void(bool)>> check_answers;
};

class FakeSource final : public SyncPaneSource {
 public:
  FakeSource(std::shared_ptr<SourceLog> log, SyncPaneSnapshot snapshot)
      : log_(std::move(log)),
        index_(static_cast<size_t>(log_->opened)),
        snapshot_(std::move(snapshot)) {
    log_->ticks_of.push_back(0);
  }
  ~FakeSource() override { ++log_->destroyed; }

  SyncPaneSnapshot Snapshot() const override { return snapshot_; }
  void Tick() override {
    ++log_->ticks;
    ++log_->ticks_of[index_ - 1];
    if (end_at_tick_) {
      End();  // May destroy this source.
    }
  }
  void SyncNow() override { ++log_->sync_now; }
  void RetryKeyStore() override { ++log_->retries; }
  void CheckKeyStore(std::function<void(bool)> done) override {
    ++log_->checks;
    log_->check_answers.push_back(std::move(done));
  }
  std::unique_ptr<SyncSetupSource> OpenSetup() override {
    ++log_->setups;
    return nullptr;
  }
  void RunCleanup(SyncCleanupAction action) override {
    log_->cleanups.push_back(action);
  }
  void RetryPendingCleanup() override { ++log_->cleanup_retries; }
  void Approve(std::string_view request_id,
               std::string_view verification_code) override {
    log_->approvals.emplace_back(request_id, verification_code);
  }
  void Deny(std::string_view request_id) override {
    log_->denials.emplace_back(request_id);
  }
  void ApproveStartOver(std::string_view join_request_id,
                        std::string_view verification_code) override {
    log_->start_over_approvals.emplace_back(join_request_id, verification_code);
  }
  void DeclineStartOver() override { ++log_->start_over_declines; }
  void DismissStartOverAnswer() override { ++log_->start_over_dismissals; }
  void SetListener(std::function<void()> changed) override {
    changed_ = std::move(changed);
  }
  void SetEnded(std::function<void()> ended) override {
    ended_ = std::move(ended);
  }

  // The test's side.
  void Change(SyncPaneSnapshot snapshot) {
    snapshot_ = std::move(snapshot);
    const std::function<void()> changed = changed_;
    if (changed) {
      changed();
    }
  }
  void EndAtTick() { end_at_tick_ = true; }
  void End() {
    const std::function<void()> ended = ended_;
    if (ended) {
      ended();
    }
  }

 private:
  const std::shared_ptr<SourceLog> log_;
  const size_t index_;
  SyncPaneSnapshot snapshot_;
  std::function<void()> changed_;
  std::function<void()> ended_;
  bool end_at_tick_ = false;
};

class FakeActions final : public SyncPaneActions {
 public:
  bool SignedIn() const override { return signed_in; }
  bool SyncOffered() const override { return offered; }
  std::unique_ptr<SyncPaneSource> OpenSyncPane() override {
    ++open_calls;
    // The old source of the same pane is gone before a new one opens.
    live_at_open.push_back(log->opened - log->destroyed);
    if (!has_host) {
      return nullptr;
    }
    ++log->opened;
    auto source = std::make_unique<FakeSource>(log, snapshot);
    last = source.get();
    return source;
  }
  void RequestSignIn() override { ++sign_ins; }

  bool signed_in = true;
  bool offered = true;
  bool has_host = true;
  SyncPaneSnapshot snapshot;
  std::shared_ptr<SourceLog> log = std::make_shared<SourceLog>();
  int open_calls = 0;
  std::vector<int> live_at_open;
  int sign_ins = 0;
  FakeSource* last = nullptr;
};

class SyncPaneTest : public testing::Test {
 protected:
  SyncPaneTest() {
    pane_ = std::make_unique<SyncPane>(&host_, [this] { ++changes_; });
    pane_->SetActions(&actions_);
  }
  // A task of a dead pane or chain posts nothing: this ends.
  void TearDown() override {
    pane_.reset();
    for (int i = 0; i < 4 && !host_.tasks.empty(); ++i) {
      host_.RunTasks();
    }
    EXPECT_TRUE(host_.tasks.empty()) << "a tick outlived its pane";
  }

  // The delayed tasks pending, by delay.
  size_t Ticks() const {
    size_t count = 0;
    for (const FakeShellHost::Task& task : host_.tasks) {
      count += task.delay_ms == SyncPane::kTickMs;
    }
    return count;
  }
  // Runs what is pending now (not what it posts): 3 s pass.
  void Pass() { host_.RunTasks(); }
  SettingsSync View() const {
    const std::optional<SettingsSync> view = pane_->View();
    return view.value_or(SettingsSync());
  }
  SyncPaneSnapshot Ready() {
    SyncPaneSnapshot snapshot;
    snapshot.state = "ready";
    snapshot.sync_now = true;
    snapshot.setup_offered = false;
    return snapshot;
  }

  FakeShellHost host_;
  FakeActions actions_;
  std::unique_ptr<SyncPane> pane_;
  int changes_ = 0;
};

// Decided: without the predicate no Sync pane, and nothing runs.
TEST_F(SyncPaneTest, NotOfferedSendsNoSyncAndDoesNothing) {
  actions_.offered = false;
  actions_.snapshot = Ready();
  pane_->Show();
  pane_->SyncNow();
  pane_->SetUp();
  pane_->SignIn();
  pane_->KeyRetry();
  pane_->HostChanged();
  EXPECT_FALSE(pane_->View().has_value());
  EXPECT_TRUE(host_.tasks.empty());
  EXPECT_EQ(0, actions_.open_calls);
  EXPECT_EQ(0, actions_.sign_ins);
  EXPECT_EQ(0, actions_.log->setups);
  actions_.signed_in = false;
  pane_->SignIn();
  EXPECT_EQ(0, actions_.sign_ins);
}

// Mac: AccountDataCore.swift:257-259 (never the guest's store),
// PANE:403-413 (the signed-out card).
TEST_F(SyncPaneTest, TheGuestGetsOnlyThePane) {
  actions_.signed_in = false;
  ASSERT_TRUE(pane_->View().has_value());
  EXPECT_EQ("not_started", View().pane.state);
  EXPECT_EQ("hidden", View().set_up);
  EXPECT_EQ("loading", View().pane.listing);
  pane_->Show();
  EXPECT_EQ(0, actions_.open_calls);
  EXPECT_TRUE(host_.tasks.empty());
  EXPECT_EQ(0, actions_.log->checks);
}

// Mac: PANE:93-96, :158-166 (the read at the open, then one every 3 s);
// Decided.
TEST_F(SyncPaneTest, ShowOpensTheSourceAndTicksEveryThreeSeconds) {
  pane_->Show();
  EXPECT_EQ(1, actions_.log->opened);
  ASSERT_EQ(1U, host_.tasks.size());
  EXPECT_EQ(3000, host_.tasks[0].delay_ms);
  EXPECT_EQ(0, actions_.log->ticks) << "the open read at once, not a tick";
  Pass();
  EXPECT_EQ(1, actions_.log->ticks);
  EXPECT_EQ(1U, Ticks());
  Pass();
  Pass();
  EXPECT_EQ(3, actions_.log->ticks) << "one Tick per fire, never more";
  EXPECT_EQ(1U, host_.tasks.size());
}

// 3.5 Hide (Mac PANE:104-106, :473 stop cancels the poll).
TEST_F(SyncPaneTest, HideStopsTheTickAndDropsTheSource) {
  pane_->Show();
  pane_->Hide();
  EXPECT_EQ(1, actions_.log->destroyed);
  Pass();
  EXPECT_EQ(0, actions_.log->ticks);
  EXPECT_TRUE(host_.tasks.empty());
}

// 3.5 Show, hide, show quickly: one chain only.
TEST_F(SyncPaneTest, ShowHideShowRunsOneChain) {
  pane_->Show();
  pane_->Hide();
  pane_->Show();
  EXPECT_EQ(2U, host_.tasks.size());
  Pass();
  EXPECT_EQ((std::vector<int>{0, 1}), actions_.log->ticks_of);
  EXPECT_EQ(1U, host_.tasks.size());
  Pass();
  EXPECT_EQ((std::vector<int>{0, 2}), actions_.log->ticks_of);
}

// 3.5 A second show while shown (the window's focus): no second chain, the
// keyring asked again (A Linux choice).
TEST_F(SyncPaneTest, ASecondShowWhileShownOnlyAsksTheKeyringAgain) {
  pane_->Show();
  pane_->Show();
  EXPECT_EQ(1, actions_.open_calls);
  EXPECT_EQ(1U, host_.tasks.size());
  EXPECT_EQ(2, actions_.log->checks);
}

// 3.5 The window closed.
TEST_F(SyncPaneTest, TheWindowClosedStopsTheTick) {
  pane_->Show();
  const int changes = changes_;
  pane_->Forget();
  EXPECT_EQ(changes, changes_) << "no state for a window that is gone";
  EXPECT_EQ(1, actions_.log->destroyed);
  Pass();
  EXPECT_EQ(0, actions_.log->ticks);
  EXPECT_TRUE(host_.tasks.empty());
}

// 3.5 The pane destroyed with a task pending: the task touches nothing (ASan
// in --check).
TEST_F(SyncPaneTest, ATickAfterThePaneIsGoneTouchesNothing) {
  pane_->Show();
  pane_.reset();
  EXPECT_EQ(1, actions_.log->destroyed);
  Pass();
  EXPECT_EQ(0, actions_.log->ticks);
  EXPECT_TRUE(host_.tasks.empty());
}

// 3.5 The mount ends: the chain stops; the next show opens anew.
TEST_F(SyncPaneTest, TheMountsEndStopsTheChainAndTheNextShowOpensAnew) {
  pane_->Show();
  actions_.last->End();
  EXPECT_EQ(1, actions_.log->destroyed);
  EXPECT_EQ("unavailable", View().pane.listing);
  Pass();
  EXPECT_EQ(0, actions_.log->ticks);
  EXPECT_TRUE(host_.tasks.empty());
  pane_->Show();
  EXPECT_EQ(2, actions_.log->opened);
  Pass();
  EXPECT_EQ((std::vector<int>{0, 1}), actions_.log->ticks_of);
}

// The account switched while shown (Mac PANE:97-101, bind() again; a new
// mount gets a new model).
TEST_F(SyncPaneTest, AnAccountSwitchReplacesTheSourceWithOneChain) {
  pane_->Show();
  Pass();
  pane_->HostChanged();
  EXPECT_EQ(2, actions_.log->opened);
  EXPECT_EQ((std::vector<int>{0, 0}), actions_.live_at_open)
      << "the old source is destroyed before the new one opens";
  Pass();
  Pass();
  EXPECT_EQ((std::vector<int>{1, 2}), actions_.log->ticks_of);
  EXPECT_EQ(1U, host_.tasks.size());
}

TEST_F(SyncPaneTest, AHostChangeWhileHiddenOpensNothing) {
  pane_->HostChanged();
  EXPECT_EQ(0, actions_.open_calls);
  EXPECT_TRUE(host_.tasks.empty());
}

// Mac: AccountDataCore.swift:263-267, :331-333 (no mount: no device
// list, no setup).
TEST_F(SyncPaneTest, WithoutASyncHostThereIsNoTickUntilOneComes) {
  actions_.has_host = false;
  pane_->Show();
  EXPECT_TRUE(host_.tasks.empty());
  EXPECT_EQ(0, actions_.log->checks);
  EXPECT_EQ("unavailable", View().pane.listing);
  EXPECT_EQ("not_started", View().pane.state);
  EXPECT_EQ("disabled", View().set_up);
  actions_.has_host = true;
  pane_->HostChanged();
  EXPECT_EQ(1, actions_.log->opened);
  EXPECT_EQ(1U, Ticks());
  EXPECT_EQ(1, actions_.log->checks);
}

// Mac: PANE:120-124, :450-460 (canSetUp); Decided (no usable
// keyring: no setup).
TEST_F(SyncPaneTest, TheSetUpRule) {
  struct Case {
    bool signed_in;
    bool offered_setup;
    bool host;
    std::optional<bool> keyring;
    const char* expected;
  };
  const Case cases[] = {
      {false, true, true, true, "hidden"},
      {true, false, true, true, "hidden"},
      {true, true, false, std::nullopt, "disabled"},
      {true, true, true, std::nullopt, "disabled"},
      {true, true, true, false, "disabled"},
      {true, true, true, true, "enabled"},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.expected);
    FakeActions actions;
    actions.signed_in = c.signed_in;
    actions.has_host = c.host;
    actions.snapshot.setup_offered = c.offered_setup;
    SyncPane pane(&host_, [] {});
    pane.SetActions(&actions);
    pane.Show();
    if (c.keyring && !actions.log->check_answers.empty()) {
      actions.log->check_answers.back()(*c.keyring);
    }
    EXPECT_EQ(c.expected, pane.View().value_or(SettingsSync()).set_up);
  }
}

// A Linux choice: asked at each show, never on a timer; an answer after the
// hide changes nothing.
TEST_F(SyncPaneTest, TheKeyringIsCheckedAtShow) {
  pane_->Show();
  EXPECT_EQ(1, actions_.log->checks);
  EXPECT_EQ("checking", View().keyring);
  const int changes = changes_;
  actions_.log->check_answers[0](false);
  EXPECT_EQ("unusable", View().keyring);
  EXPECT_EQ(changes + 1, changes_);
  pane_->Show();
  EXPECT_EQ(2, actions_.log->checks);
  actions_.log->check_answers[1](true);
  EXPECT_EQ("usable", View().keyring);
  Pass();
  EXPECT_EQ(2, actions_.log->checks) << "no check on the tick";
  pane_->Show();
  pane_->Hide();
  EXPECT_EQ("checking", View().keyring);
  const int after_hide = changes_;
  actions_.log->check_answers[2](true);
  EXPECT_EQ("checking", View().keyring);
  EXPECT_EQ(after_hide, changes_);
}

TEST_F(SyncPaneTest, AnEarlierCheckAnsweredLateIsNotTaken) {
  pane_->Show();
  pane_->Show();
  actions_.log->check_answers[1](true);
  actions_.log->check_answers[0](false);
  EXPECT_EQ("usable", View().keyring);
}

// Mac: the buttons exist only in these states (PANE:403-413, :427,
// :460); A Linux choice.
TEST_F(SyncPaneTest, TheIntentsAreChecked) {
  pane_->Show();
  pane_->SyncNow();
  pane_->SetUp();
  pane_->SignIn();
  pane_->KeyRetry();
  EXPECT_EQ(0, actions_.log->sync_now);
  EXPECT_EQ(0, actions_.log->setups) << "keyring not answered yet";
  EXPECT_EQ(0, actions_.sign_ins) << "signed in";
  EXPECT_EQ(0, actions_.log->retries);
  const int checks = actions_.log->checks;

  SyncPaneSnapshot snapshot = Ready();
  snapshot.key_store_locked = true;
  actions_.last->Change(snapshot);
  pane_->SyncNow();
  EXPECT_EQ(1, actions_.log->sync_now);
  pane_->KeyRetry();
  EXPECT_EQ(1, actions_.log->retries);
  EXPECT_EQ(checks + 1, actions_.log->checks) << "the keyring again";

  SyncPaneSnapshot offered;
  actions_.last->Change(offered);
  actions_.log->check_answers.back()(true);
  pane_->SetUp();
  EXPECT_EQ(1, actions_.log->setups);

  actions_.signed_in = false;
  pane_->SignIn();
  EXPECT_EQ(1, actions_.sign_ins);
}

// The page is told of each change of the source, not of a tick.
TEST_F(SyncPaneTest, ChangesAreToldTicksAreNot) {
  pane_->Show();
  const int changes = changes_;
  Pass();
  EXPECT_EQ(changes, changes_);
  actions_.last->Change(Ready());
  EXPECT_EQ(changes + 1, changes_);
  EXPECT_EQ("ready", View().pane.state);
  EXPECT_TRUE(View().pane.sync_now);
}

// The source's listener may destroy the source (sync_pane_source.h): a
// change that ends the pane inside a tick posts nothing more.
TEST_F(SyncPaneTest, AnEndDuringTheTickStopsTheChain) {
  pane_->Show();
  actions_.last->End();
  pane_->Show();
  FakeSource* second = actions_.last;
  Pass();
  second->End();
  Pass();
  EXPECT_TRUE(host_.tasks.empty());
}

// The source ends inside its own Tick (the mount's end while a read goes
// out): the chain posts nothing more.
TEST_F(SyncPaneTest, AnEndInsideTheTickStopsTheChain) {
  pane_->Show();
  actions_.last->EndAtTick();
  Pass();
  EXPECT_EQ(1, actions_.log->ticks);
  EXPECT_EQ(1, actions_.log->destroyed);
  EXPECT_TRUE(host_.tasks.empty());
}

// The guest's focus sends nothing and opens nothing (the pane has no work).
TEST_F(SyncPaneTest, TheGuestsFocusChangesNothing) {
  actions_.signed_in = false;
  pane_->Show();
  const int changes = changes_;
  pane_->Show();
  EXPECT_EQ(changes, changes_);
  EXPECT_EQ(0, actions_.open_calls);
}

// Nothing of the account in a log line.
TEST_F(SyncPaneTest, NothingOfTheAccountIsLogged) {
  SyncPaneSnapshot snapshot;
  snapshot.listing = "listed";
  SyncPaneDevice device;
  device.name = "DEV-NAME-1";
  device.platform = "PLAT-1";
  snapshot.devices.push_back(device);
  actions_.snapshot = snapshot;
  testing::internal::CaptureStderr();
  pane_->Show();
  Pass();
  actions_.last->Change(snapshot);
  (void)pane_->View();
  actions_.log->check_answers[0](true);
  pane_->SetUp();
  pane_->Hide();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find("DEV-NAME-1")) << log;
  EXPECT_EQ(std::string::npos, log.find("PLAT-1")) << log;
}

// --- The cleanup ---

SyncPaneDevice ThisDevice(const char* status) {
  SyncPaneDevice device;
  device.name = "This one";
  device.status = status;
  device.this_device = true;
  return device;
}

// Mac: STATUS:121-134 (DataCoreCleanupOffer) and its tests
// (SyncStatusTests.swift:87-113): Remove and Reset in ready and at a
// missing key whatever the list; in not_started only with this device
// listed and active; Set Up Again only in ready.
TEST_F(SyncPaneTest, TheCleanupOffer) {
  struct Case {
    const char* state;
    const char* listing;
    std::vector<SyncPaneDevice> devices;
    bool remove_and_reset;
    bool set_up_again;
  };
  SyncPaneDevice other = ThisDevice("active");
  other.this_device = false;
  const std::vector<Case> cases = {
      {"ready", "loading", {}, true, true},
      {"ready", "unavailable", {}, true, true},
      {"device_key_missing", "not_signed_in", {}, true, false},
      {"device_key_missing", "listed", {}, true, false},
      {"not_started", "listed", {ThisDevice("active")}, true, false},
      {"not_started", "listed", {ThisDevice("revoked")}, false, false},
      {"not_started", "listed", {other}, false, false},
      {"not_started", "loading", {}, false, false},
      {"not_started", "not_signed_in", {}, false, false},
      {"not_started", "unavailable", {}, false, false},
      {"unlocking", "listed", {ThisDevice("active")}, false, false},
      {"resolving", "listed", {ThisDevice("active")}, false, false},
      {"waiting", "listed", {ThisDevice("active")}, false, false},
      {"needs_join", "listed", {ThisDevice("active")}, false, false},
      {"not_signed_in", "listed", {ThisDevice("active")}, false, false},
      {"stopped", "listed", {ThisDevice("active")}, false, false},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(std::string(c.state) + " " + c.listing);
    FakeActions actions;
    actions.snapshot.state = c.state;
    actions.snapshot.listing = c.listing;
    actions.snapshot.devices = c.devices;
    SyncPane pane(&host_, [] {});
    pane.SetActions(&actions);
    pane.Show();
    const SettingsSync view = pane.View().value_or(SettingsSync());
    ASSERT_TRUE(view.cleanup.has_value());
    EXPECT_EQ(c.remove_and_reset,
              view.cleanup.value_or(SettingsSyncCleanup()).remove_and_reset);
    EXPECT_EQ(c.set_up_again,
              view.cleanup.value_or(SettingsSyncCleanup()).set_up_again);
    EXPECT_FALSE(view.cleanup.value_or(SettingsSyncCleanup()).pending);
  }
}

// Mac: PANE:578-581 (only Try again), :450 (no setup row).
TEST_F(SyncPaneTest, APendingCleanupOffersOnlyTryAgainAndHidesSetUp) {
  actions_.snapshot.state = "not_started";
  actions_.snapshot.listing = "listed";
  actions_.snapshot.devices = {ThisDevice("active")};
  actions_.snapshot.cleanup_pending = true;
  pane_->Show();
  actions_.log->check_answers.back()(true);
  const SettingsSync view = View();
  ASSERT_TRUE(view.cleanup.has_value());
  EXPECT_TRUE(view.cleanup.value_or(SettingsSyncCleanup()).pending);
  EXPECT_FALSE(view.cleanup.value_or(SettingsSyncCleanup()).remove_and_reset);
  EXPECT_FALSE(view.cleanup.value_or(SettingsSyncCleanup()).set_up_again);
  EXPECT_EQ("hidden", view.set_up);
}

// Mac: PANE:576 (the message), :599-601 (running): the member
// is there whenever a source is, and not for the guest or without one.
TEST_F(SyncPaneTest, TheCleanupMemberFollowsTheSource) {
  actions_.snapshot = Ready();
  actions_.snapshot.cleanup_running = true;
  actions_.snapshot.cleanup_message = "last_active_device";
  pane_->Show();
  ASSERT_TRUE(View().cleanup.has_value());
  EXPECT_TRUE(View().cleanup.value_or(SettingsSyncCleanup()).running);
  EXPECT_EQ("last_active_device",
            View().cleanup.value_or(SettingsSyncCleanup()).message);
  actions_.has_host = false;
  pane_->HostChanged();
  EXPECT_FALSE(View().cleanup.has_value());
  actions_.signed_in = false;
  actions_.has_host = true;
  pane_->HostChanged();
  EXPECT_FALSE(View().cleanup.has_value());
}

// Mac: PANE:275-277 (no offer check; nothing while one runs), :288-293
// (Try again only with a pending work); the setup's sheet is window-modal
// (PANE:474-478; the setup-open case is in sync_setup_unittest.cc).
TEST_F(SyncPaneTest, TheCleanupIntentsAreChecked) {
  using A = SyncCleanupAction;
  // Not shown: no source.
  pane_->Cleanup(SyncCleanupAction::kRemoveThisDevice);
  EXPECT_TRUE(actions_.log->cleanups.empty());
  actions_.snapshot.state = "waiting";  // Nothing offered.
  pane_->Show();
  pane_->Cleanup(SyncCleanupAction::kRemoveThisDevice);
  pane_->Cleanup(SyncCleanupAction::kResetAccountSyncData);
  pane_->Cleanup(SyncCleanupAction::kSetUpAgain);
  pane_->CleanupRetry();
  EXPECT_EQ((std::vector<A>{A::kRemoveThisDevice, A::kResetAccountSyncData,
                            A::kSetUpAgain}),
            actions_.log->cleanups);
  EXPECT_EQ(0, actions_.log->cleanup_retries) << "nothing pending";
  SyncPaneSnapshot pending = actions_.snapshot;
  pending.cleanup_pending = true;
  actions_.last->Change(pending);
  pane_->CleanupRetry();
  EXPECT_EQ(1, actions_.log->cleanup_retries);
  SyncPaneSnapshot running = pending;
  running.cleanup_running = true;
  actions_.last->Change(running);
  pane_->Cleanup(SyncCleanupAction::kRemoveThisDevice);
  pane_->CleanupRetry();
  EXPECT_EQ(3U, actions_.log->cleanups.size());
  EXPECT_EQ(1, actions_.log->cleanup_retries);
  // The guest, and without the predicate: nothing.
  actions_.last->Change(SyncPaneSnapshot());
  actions_.signed_in = false;
  pane_->Cleanup(SyncCleanupAction::kRemoveThisDevice);
  actions_.signed_in = true;
  actions_.offered = false;
  pane_->Cleanup(SyncCleanupAction::kRemoveThisDevice);
  EXPECT_EQ(3U, actions_.log->cleanups.size());
}

// --- The requests of other devices ---

SyncPaneRequest Request(const char* id, const char* code, bool busy = false) {
  SyncPaneRequest request;
  request.request_id = id;
  request.name = "Laptop";
  request.platform = "linux";
  request.verification_code = code;
  request.expires_ms = 1000;
  request.busy = busy;
  return request;
}

// Mac: PANE:637-679 (the rows), :508-539 (the note): the source's rows and
// note reach the "sync" member unchanged.
TEST_F(SyncPaneTest, TheRowsAndTheNoteFollowTheSource) {
  actions_.snapshot = Ready();
  actions_.snapshot.requests = {Request("req-1", "ABCD-1234"),
                                Request("req-2", "EFGH-5678", true)};
  actions_.snapshot.request_note = "changed";
  pane_->Show();
  EXPECT_EQ(actions_.snapshot.requests, View().pane.requests);
  EXPECT_EQ("changed", View().pane.request_note);
}

// The guest gets the "sync" member but no source,
// so no rows and no note.
TEST_F(SyncPaneTest, TheGuestHasNoRows) {
  actions_.signed_in = false;
  actions_.snapshot.requests = {Request("req-1", "ABCD-1234")};
  actions_.snapshot.request_note = "failed";
  pane_->Show();
  ASSERT_TRUE(pane_->View().has_value());
  EXPECT_TRUE(View().pane.requests.empty());
  EXPECT_EQ("", View().pane.request_note);
}

// Mac: PANE:193-198 (Approve with the code the row showed), :206-207
// and :672-674 (nothing while the id's decision runs: its buttons are
// disabled); A Linux choice (the page's code, not looked up).
TEST_F(SyncPaneTest, ApproveCarriesThePagesCode) {
  using Calls = std::vector<std::pair<std::string, std::string>>;
  // Not shown: no source.
  pane_->RequestApprove("req-1", "ABCD-1234");
  actions_.snapshot = Ready();
  actions_.snapshot.requests = {Request("req-1", "WXYZ-0000"),
                                Request("req-2", "EFGH-5678", true)};
  pane_->Show();
  pane_->RequestApprove("req-1", "ABCD-1234");
  EXPECT_EQ((Calls{{"req-1", "ABCD-1234"}}), actions_.log->approvals)
      << "the page's code, although the row now shows another";
  // Not listed, busy: nothing.
  pane_->RequestApprove("req-3", "ABCD-1234");
  pane_->RequestApprove("req-2", "EFGH-5678");
  EXPECT_EQ(1U, actions_.log->approvals.size());
  // A running cleanup does not hold it (Mac :601 disables the cleanup row
  // only).
  SyncPaneSnapshot running = actions_.snapshot;
  running.cleanup_running = true;
  actions_.last->Change(running);
  pane_->RequestApprove("req-1", "ABCD-1234");
  EXPECT_EQ(2U, actions_.log->approvals.size());
  // The guest, and without the predicate: nothing.
  actions_.signed_in = false;
  pane_->RequestApprove("req-1", "ABCD-1234");
  actions_.signed_in = true;
  actions_.offered = false;
  pane_->RequestApprove("req-1", "ABCD-1234");
  EXPECT_EQ(2U, actions_.log->approvals.size());
  EXPECT_TRUE(actions_.log->denials.empty());
}

// Mac: PANE:200-202, :206-207, :672-674: Deny under the same rule.
TEST_F(SyncPaneTest, DenyIsChecked) {
  pane_->RequestDeny("req-1");
  actions_.snapshot = Ready();
  actions_.snapshot.requests = {Request("req-1", "WXYZ-0000"),
                                Request("req-2", "EFGH-5678", true)};
  pane_->Show();
  pane_->RequestDeny("req-1");
  pane_->RequestDeny("req-2");
  pane_->RequestDeny("req-3");
  EXPECT_EQ((std::vector<std::string>{"req-1"}), actions_.log->denials);
  SyncPaneSnapshot running = actions_.snapshot;
  running.cleanup_running = true;
  actions_.last->Change(running);
  pane_->RequestDeny("req-1");
  EXPECT_EQ(2U, actions_.log->denials.size());
  actions_.signed_in = false;
  pane_->RequestDeny("req-1");
  actions_.signed_in = true;
  actions_.offered = false;
  pane_->RequestDeny("req-1");
  EXPECT_EQ(2U, actions_.log->denials.size());
  EXPECT_TRUE(actions_.log->approvals.empty());
}

// Nothing of a row reaches a log
// line the pane writes.
TEST_F(SyncPaneTest, NothingOfTheRowsIsLogged) {
  SyncPaneRequest request = Request("REQ-ID-1", "CODE-1234");
  request.name = "DEV-NAME-1";
  request.platform = "PLAT-1";
  actions_.snapshot = Ready();
  actions_.snapshot.requests = {request};
  actions_.snapshot.request_note = "expired";
  testing::internal::CaptureStderr();
  pane_->Show();
  Pass();
  (void)pane_->View();
  pane_->RequestApprove("REQ-ID-1", "CODE-1234");
  pane_->RequestDeny("REQ-ID-1");
  pane_->RequestApprove("REQ-ID-2", "CODE-1234");
  actions_.last->Change(actions_.snapshot);
  pane_->Hide();
  const std::string log = testing::internal::GetCapturedStderr();
  for (const char* part :
       {"REQ-ID-1", "REQ-ID-2", "CODE-1234", "DEV-NAME-1", "PLAT-1"}) {
    EXPECT_EQ(std::string::npos, log.find(part)) << part << "\n" << log;
  }
}

// --- Another device's request to start sync over ---

SyncPaneStartOver StartOver(const char* id, const char* code) {
  SyncPaneStartOver request;
  request.join_request_id = id;
  request.name = "Laptop";
  request.platform = "linux";
  request.verification_code = code;
  request.created_ms = 1000;
  request.execute_after_ms = 2000;
  request.approvable = true;
  return request;
}

// The source's request and answer reach the "sync" member
// unchanged; the guest has no source, so none.
TEST_F(SyncPaneTest, TheStartOverMembersFollowTheSource) {
  actions_.snapshot = Ready();
  actions_.snapshot.start_over = StartOver("join-1", "ABCD-1234");
  actions_.snapshot.start_over_answering = true;
  actions_.snapshot.start_over_answer = "failed";
  actions_.snapshot.start_over_answer_note = "changed";
  pane_->Show();
  EXPECT_EQ(actions_.snapshot.start_over, View().pane.start_over);
  EXPECT_TRUE(View().pane.start_over_answering);
  EXPECT_EQ("failed", View().pane.start_over_answer);
  EXPECT_EQ("changed", View().pane.start_over_answer_note);
  pane_->Hide();
  actions_.signed_in = false;
  pane_->Show();
  EXPECT_FALSE(View().pane.start_over.has_value());
  EXPECT_EQ("", View().pane.start_over_answer);
}

// "Same code" carries the step's id and code (Mac
// DataCoreSyncPaneView.swift:226-235, `presenting:`), for the request the
// source showed last, also after a read dropped it; another id, an
// answer that runs (:232), the guest and no predicate: nothing.
TEST_F(SyncPaneTest, StartOverApproveIsChecked) {
  using Calls = std::vector<std::pair<std::string, std::string>>;
  pane_->StartOverApprove("join-1", "ABCD-1234");
  actions_.snapshot = Ready();
  actions_.snapshot.start_over = StartOver("join-1", "WXYZ-0000");
  pane_->Show();
  pane_->StartOverApprove("join-1", "ABCD-1234");
  EXPECT_EQ((Calls{{"join-1", "ABCD-1234"}}),
            actions_.log->start_over_approvals)
      << "the step's code, not the source's";
  pane_->StartOverApprove("join-2", "ABCD-1234");
  pane_->StartOverApprove("join-1", "");
  EXPECT_EQ(1U, actions_.log->start_over_approvals.size());
  // A read no longer lists it: the press the step made still goes.
  SyncPaneSnapshot dropped = Ready();
  actions_.last->Change(dropped);
  pane_->StartOverApprove("join-1", "ABCD-1234");
  EXPECT_EQ(2U, actions_.log->start_over_approvals.size());
  // A later request replaces it.
  SyncPaneSnapshot later = Ready();
  later.start_over = StartOver("join-2", "EFGH-5678");
  actions_.last->Change(later);
  pane_->StartOverApprove("join-1", "ABCD-1234");
  EXPECT_EQ(2U, actions_.log->start_over_approvals.size());
  later.start_over_answering = true;
  actions_.last->Change(later);
  pane_->StartOverApprove("join-2", "EFGH-5678");
  EXPECT_EQ(2U, actions_.log->start_over_approvals.size());
  later.start_over_answering = false;
  actions_.last->Change(later);
  actions_.signed_in = false;
  pane_->StartOverApprove("join-2", "EFGH-5678");
  actions_.signed_in = true;
  actions_.offered = false;
  pane_->StartOverApprove("join-2", "EFGH-5678");
  actions_.offered = true;
  EXPECT_EQ(2U, actions_.log->start_over_approvals.size());
  pane_->StartOverApprove("join-2", "EFGH-5678");
  EXPECT_EQ(3U, actions_.log->start_over_approvals.size());
  // A new source forgets what the old one showed.
  pane_->Hide();
  actions_.snapshot = Ready();
  pane_->Show();
  pane_->StartOverApprove("join-2", "EFGH-5678");
  EXPECT_EQ(3U, actions_.log->start_over_approvals.size());
  EXPECT_EQ(0, actions_.log->start_over_declines);
}

// Decline names the request the source lists now (Mac
// DataCoreSyncPaneView.swift:237-241), not while an answer runs.
TEST_F(SyncPaneTest, StartOverDeclineIsChecked) {
  pane_->StartOverDecline("join-1");
  actions_.snapshot = Ready();
  actions_.snapshot.start_over = StartOver("join-1", "WXYZ-0000");
  pane_->Show();
  pane_->StartOverDecline("join-2");
  EXPECT_EQ(0, actions_.log->start_over_declines);
  pane_->StartOverDecline("join-1");
  EXPECT_EQ(1, actions_.log->start_over_declines);
  SyncPaneSnapshot answering = actions_.snapshot;
  answering.start_over_answering = true;
  actions_.last->Change(answering);
  pane_->StartOverDecline("join-1");
  actions_.last->Change(Ready());
  pane_->StartOverDecline("join-1");
  EXPECT_EQ(1, actions_.log->start_over_declines);
  actions_.last->Change(actions_.snapshot);
  actions_.signed_in = false;
  pane_->StartOverDecline("join-1");
  actions_.signed_in = true;
  actions_.offered = false;
  pane_->StartOverDecline("join-1");
  EXPECT_EQ(1, actions_.log->start_over_declines);
  EXPECT_TRUE(actions_.log->start_over_approvals.empty());
}

// "OK" / "Close" only with an answer (Mac DataCoreSyncPaneView.
// swift:789-805, the alert shows only then).
TEST_F(SyncPaneTest, TheAnswerIsSeenOnlyWithOne) {
  pane_->StartOverAnswerSeen();
  actions_.snapshot = Ready();
  pane_->Show();
  pane_->StartOverAnswerSeen();
  EXPECT_EQ(0, actions_.log->start_over_dismissals);
  for (const char* answer : {"approved", "declined", "failed"}) {
    SyncPaneSnapshot answered = Ready();
    answered.start_over_answer = answer;
    actions_.last->Change(answered);
    pane_->StartOverAnswerSeen();
  }
  EXPECT_EQ(3, actions_.log->start_over_dismissals);
  actions_.offered = false;
  pane_->StartOverAnswerSeen();
  EXPECT_EQ(3, actions_.log->start_over_dismissals);
}

// "Open Account Page" only while the answer is
// "declined": the answer is dismissed first, then the caller opens the
// page (Mac DataCoreSyncPaneView.swift:794-798).
TEST_F(SyncPaneTest, TheAccountPageOnlyAfterADecline) {
  EXPECT_FALSE(pane_->StartOverOpenAccountPage());
  actions_.snapshot = Ready();
  pane_->Show();
  EXPECT_FALSE(pane_->StartOverOpenAccountPage());
  for (const char* answer : {"approved", "failed"}) {
    SyncPaneSnapshot answered = Ready();
    answered.start_over_answer = answer;
    actions_.last->Change(answered);
    EXPECT_FALSE(pane_->StartOverOpenAccountPage()) << answer;
  }
  EXPECT_EQ(0, actions_.log->start_over_dismissals);
  SyncPaneSnapshot declined = Ready();
  declined.start_over_answer = "declined";
  actions_.last->Change(declined);
  EXPECT_TRUE(pane_->StartOverOpenAccountPage());
  EXPECT_EQ(1, actions_.log->start_over_dismissals);
  actions_.offered = false;
  EXPECT_FALSE(pane_->StartOverOpenAccountPage());
  EXPECT_EQ(1, actions_.log->start_over_dismissals);
}

// Nothing of the request reaches a log line the pane writes.
TEST_F(SyncPaneTest, NothingOfTheStartOverIsLogged) {
  SyncPaneStartOver request = StartOver("JOIN-ID-1", "CODE-1234");
  request.name = "DEV-NAME-1";
  request.platform = "PLAT-1";
  actions_.snapshot = Ready();
  actions_.snapshot.start_over = request;
  actions_.snapshot.start_over_answer = "declined";
  testing::internal::CaptureStderr();
  pane_->Show();
  Pass();
  (void)pane_->View();
  pane_->StartOverApprove("JOIN-ID-1", "CODE-1234");
  pane_->StartOverApprove("JOIN-ID-2", "CODE-1234");
  pane_->StartOverDecline("JOIN-ID-1");
  (void)pane_->StartOverOpenAccountPage();
  pane_->StartOverAnswerSeen();
  pane_->Hide();
  const std::string log = testing::internal::GetCapturedStderr();
  for (const char* part :
       {"JOIN-ID-1", "JOIN-ID-2", "CODE-1234", "DEV-NAME-1", "PLAT-1"}) {
    EXPECT_EQ(std::string::npos, log.find(part)) << part << "\n" << log;
  }
}

}  // namespace
}  // namespace phi_client
