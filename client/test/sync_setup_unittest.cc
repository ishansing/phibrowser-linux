// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The setup of sync in the Sync pane, client side (with the join pages,
// their intents and the waiting page's 3 s read): the setup's source opened
// from the pane's, the state's "setup" member, the checks of the layer's
// intents and the ends of a setup. Sources of the expectations: "Mac: VIEW:N" =
// phibrowser-mac origin/integration/phi-data-core 84ad0715
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift line N,
// "Mac: PANE:N" = DataCoreSyncPaneView.swift, "Mac: FLOW:N" =
// Sources/DataCore/DataCoreSyncSetup.swift; "Decided" = the user's
// decision; "A Linux choice" = a choice made where Mac says nothing.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/shell_json.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/sync_pane.h"
#include "client/test/fake_shell_host.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// What the fakes of one test record, in order.
struct Log {
  std::vector<std::string> calls;
  std::vector<std::string> confirmed;
  std::vector<std::string> joined;
  int setups_live = 0;
  // A setup that opens on a waiting request: Start shows it (Mac
  // FLOW:495-497).
  bool start_waiting = false;

  int Count(const std::string& call) const {
    int count = 0;
    for (const std::string& seen : calls) {
      count += seen == call;
    }
    return count;
  }
};

class FakeSetup final : public SyncSetupSource {
 public:
  explicit FakeSetup(std::shared_ptr<Log> log) : log_(std::move(log)) {
    ++log_->setups_live;
  }
  ~FakeSetup() override {
    --log_->setups_live;
    log_->calls.emplace_back("setup_gone");
  }

  SyncSetupSnapshot Snapshot() const override { return snapshot_; }
  std::string_view RecoveryCode() const override { return code_; }
  void Start() override {
    log_->calls.emplace_back("start");
    if (log_->start_waiting) {
      Wait();
    }
  }
  void Begin() override { log_->calls.emplace_back("begin"); }
  void CodeSaved() override { log_->calls.emplace_back("code_saved"); }
  void ShowCodeAgain() override { log_->calls.emplace_back("show_again"); }
  void Confirm(std::string_view code) override {
    log_->calls.emplace_back("confirm");
    log_->confirmed.emplace_back(code);
  }
  void Retry() override { log_->calls.emplace_back("retry"); }
  void Cancel() override { log_->calls.emplace_back("cancel"); }
  void ChooseRecoveryCode() override {
    log_->calls.emplace_back("choose_code");
  }
  void RequestApproval() override {
    log_->calls.emplace_back("request_approval");
  }
  void UseRecoveryCode() override { log_->calls.emplace_back("use_code"); }
  void Join(std::string_view code) override {
    log_->calls.emplace_back("join");
    log_->joined.emplace_back(code);
  }
  void Tick() override { log_->calls.emplace_back("tick"); }
  void ChooseProfile(const std::string& local,
                     const std::string& account_profile) override {
    log_->calls.push_back("choose_profile:" + local + ":" + account_profile);
  }
  void ChooseAccountProfile(const std::string& account,
                            std::string_view choice,
                            const std::string& adopted_by) override {
    log_->calls.push_back("choose_account_profile:" + account + ":" +
                          std::string(choice) + ":" + adopted_by);
  }
  void ChooseSpace(const std::string& local,
                   const std::string& account_space) override {
    log_->calls.push_back("choose_space:" + local + ":" + account_space);
  }
  void PairingContinue() override {
    log_->calls.emplace_back("pairing_continue");
  }
  void PairingBack() override { log_->calls.emplace_back("pairing_back"); }
  void FinishPairing() override { log_->calls.emplace_back("finish"); }
  void ChooseMerge() override { log_->calls.emplace_back("merge"); }
  void ChooseAccountData() override { log_->calls.emplace_back("use_account"); }
  void BackToMethod() override { log_->calls.emplace_back("back_to_method"); }
  void ConfirmReplace() override { log_->calls.emplace_back("replace"); }
  void RetryReplace() override { log_->calls.emplace_back("replace_retry"); }
  void ShowStartOver() override { log_->calls.emplace_back("show_start_over"); }
  void LeaveStartOver() override {
    log_->calls.emplace_back("leave_start_over");
  }
  void StartOverAgain() override {
    log_->calls.emplace_back("start_over_again");
  }
  void ContinueStartOver() override {
    log_->calls.emplace_back("continue_start_over");
  }
  void CancelStartOverSignIn() override {
    log_->calls.emplace_back("cancel_sign_in");
  }
  void CancelStartOverRequest() override {
    log_->calls.emplace_back("cancel_request");
  }
  void FinishStartOver() override {
    log_->calls.emplace_back("finish_start_over");
  }
  void SetListener(std::function<void()> changed) override {
    changed_ = std::move(changed);
  }
  void SetEnded(std::function<void()> ended) override {
    ended_ = std::move(ended);
  }

  // The test's side. Each may destroy this source.
  void Show(const std::string& page, std::string code = std::string()) {
    snapshot_ = SyncSetupSnapshot();
    snapshot_.page = page;
    if (page == "method" || page == "confirm_replace") {
      // The offer pages hold an offer that can replace.
      snapshot_.offer = SyncReplaceOffer();
      snapshot_.offer->replaceable = true;
    }
    code_ = std::move(code);
    Changed();
  }
  // The waiting page (it polls), or a WAITING answer on it.
  void Wait(const std::string& code = "VERI-CODE", int64_t expires_ms = 0) {
    snapshot_ = SyncSetupSnapshot();
    snapshot_.page = "waiting_for_approval";
    snapshot_.verification_code = code;
    snapshot_.expires_ms = expires_ms;
    snapshot_.polls = true;
    Changed();
  }
  void Set(SyncSetupSnapshot snapshot) {
    snapshot_ = std::move(snapshot);
    Changed();
  }
  void End() {
    const std::function<void()> ended = ended_;
    if (ended) {
      ended();
    }
  }

 private:
  void Changed() {
    const std::function<void()> changed = changed_;
    if (changed) {
      changed();
    }
  }

  const std::shared_ptr<Log> log_;
  SyncSetupSnapshot snapshot_;
  std::string code_;
  std::function<void()> changed_;
  std::function<void()> ended_;
};

class FakePaneSource final : public SyncPaneSource {
 public:
  FakePaneSource(std::shared_ptr<Log> log,
                 SyncPaneSnapshot snapshot,
                 FakeSetup** last_setup)
      : log_(std::move(log)),
        snapshot_(std::move(snapshot)),
        last_setup_(last_setup) {}
  ~FakePaneSource() override { log_->calls.emplace_back("pane_gone"); }

  SyncPaneSnapshot Snapshot() const override { return snapshot_; }
  void Tick() override { log_->calls.emplace_back("pane_tick"); }
  void SyncNow() override {}
  void RetryKeyStore() override {}
  void CheckKeyStore(std::function<void(bool)> done) override {
    // The keyring answers at once: usable.
    done(true);
  }
  std::unique_ptr<SyncSetupSource> OpenSetup() override {
    log_->calls.emplace_back("open_setup");
    auto setup = std::make_unique<FakeSetup>(log_);
    *last_setup_ = setup.get();
    return setup;
  }
  void RunCleanup(SyncCleanupAction) override {
    log_->calls.emplace_back("cleanup");
  }
  void RetryPendingCleanup() override {
    log_->calls.emplace_back("cleanup_retry");
  }
  void Approve(std::string_view request_id,
               std::string_view verification_code) override {
    log_->calls.push_back("approve " + std::string(request_id) + " " +
                          std::string(verification_code));
  }
  void Deny(std::string_view request_id) override {
    log_->calls.push_back("deny " + std::string(request_id));
  }
  void ApproveStartOver(std::string_view join_request_id,
                        std::string_view verification_code) override {
    log_->calls.push_back("approve_start_over " + std::string(join_request_id) +
                          " " + std::string(verification_code));
  }
  void DeclineStartOver() override {
    log_->calls.emplace_back("decline_start_over");
  }
  void DismissStartOverAnswer() override {
    log_->calls.emplace_back("dismiss_start_over_answer");
  }
  void SetListener(std::function<void()>) override {}
  void SetEnded(std::function<void()>) override {}

  void SetSnapshot(SyncPaneSnapshot snapshot) {
    snapshot_ = std::move(snapshot);
  }

 private:
  const std::shared_ptr<Log> log_;
  SyncPaneSnapshot snapshot_;
  FakeSetup** const last_setup_;
};

class FakeActions final : public SyncPaneActions {
 public:
  bool SignedIn() const override { return signed_in; }
  bool SyncOffered() const override { return offered; }
  std::unique_ptr<SyncPaneSource> OpenSyncPane() override {
    auto source = std::make_unique<FakePaneSource>(log, snapshot, &setup);
    pane = source.get();
    return source;
  }
  void RequestSignIn() override {}

  bool signed_in = true;
  bool offered = true;
  // Not started, set up offered: the setup row's button can be enabled.
  SyncPaneSnapshot snapshot;
  std::shared_ptr<Log> log = std::make_shared<Log>();
  FakePaneSource* pane = nullptr;
  FakeSetup* setup = nullptr;
};

// Every page word the flow's view can have (sync_setup_source.h).
const char* const kPages[] = {
    "checking",
    "introduction",
    "recovery_code",
    "confirm_code",
    "working",
    "done",
    "cancelled",
    "problem",
    "join_method",
    "join_code",
    "waiting_for_approval",
    "approval_denied",
    "approval_expired",
    "pairing",
    "method",
    "confirm_replace",
    "replacing",
    "replace_retry",
    "replace_refused",
};

class SyncSetupTest : public testing::Test {
 protected:
  SyncSetupTest() {
    pane_ = std::make_unique<SyncPane>(&host_, [this] { ++changes_; });
    pane_->SetActions(&actions_);
  }
  void TearDown() override {
    pane_.reset();
    // A task of a dead pane posts nothing and frees itself when run.
    for (int i = 0; i < 4 && !host_.tasks.empty(); ++i) {
      host_.RunTasks();
    }
    EXPECT_TRUE(host_.tasks.empty()) << "a task outlived its pane";
    EXPECT_EQ(0, actions_.log->setups_live) << "a setup outlived its pane";
  }

  // The pane shows, the keyring answered usable: "Set up" is enabled.
  void ShowPane() {
    pane_->Show();
    ASSERT_EQ("enabled", View().set_up);
  }
  // The setup opened and shows |page|.
  void Open(const std::string& page = "introduction") {
    ShowPane();
    pane_->SetUp();
    ASSERT_NE(nullptr, actions_.setup);
    actions_.setup->Show(page);
  }
  SettingsSync View() const { return pane_->View().value_or(SettingsSync()); }
  // Runs the posted tasks (the pane's ticks too).
  void RunPosted() { host_.RunTasks(); }

  FakeShellHost host_;
  FakeActions actions_;
  std::unique_ptr<SyncPane> pane_;
  int changes_ = 0;
};

// Mac: PANE:127-139 (one flow from the enabled row, started at once);
// Decided (nothing without the predicate).
TEST_F(SyncSetupTest, OpenOnlyFromTheEnabledRow) {
  ShowPane();
  const int changes = changes_;
  pane_->SetUp();
  EXPECT_EQ(1, actions_.log->Count("open_setup"));
  EXPECT_EQ(1, actions_.log->Count("start"));
  EXPECT_TRUE(pane_->SetupOpen());
  ASSERT_TRUE(View().setup.has_value());
  const std::optional<SettingsSyncSetup> opened = View().setup;
  ASSERT_TRUE(opened.has_value());
  EXPECT_EQ("checking", opened.value_or(SettingsSyncSetup()).snapshot.page);
  EXPECT_LT(changes, changes_) << "the layer is told";

  pane_->SetUp();
  EXPECT_EQ(1, actions_.log->Count("open_setup")) << "a setup already open";
}

// The setup's sheet is window-modal (Mac
// DataCoreSyncPaneView.swift:474-478), so the cleanup's intents do
// nothing while it is open; after it closes they reach the source.
TEST_F(SyncSetupTest, NoCleanupWhileTheSetupIsOpen) {
  Open("introduction");
  ASSERT_TRUE(pane_->SetupOpen());
  pane_->Cleanup(SyncCleanupAction::kRemoveThisDevice);
  pane_->Cleanup(SyncCleanupAction::kResetAccountSyncData);
  pane_->Cleanup(SyncCleanupAction::kSetUpAgain);
  EXPECT_EQ(0, actions_.log->Count("cleanup"));
  actions_.setup->Show("closed");
  RunPosted();
  ASSERT_FALSE(pane_->SetupOpen());
  pane_->Cleanup(SyncCleanupAction::kRemoveThisDevice);
  EXPECT_EQ(1, actions_.log->Count("cleanup"));
}

// Approve and Deny do nothing while
// the setup's sheet is open (Mac DataCoreSyncPaneView.swift:474-478, the
// sheet over the pane; :171-172, no reads with it); after it closes they
// reach the source.
TEST_F(SyncSetupTest, NoDecisionWhileTheSetupIsOpen) {
  SyncPaneRequest request;
  request.request_id = "req-1";
  request.verification_code = "ABCD-1234";
  actions_.snapshot.requests = {request};
  Open("introduction");
  ASSERT_TRUE(pane_->SetupOpen());
  pane_->RequestApprove("req-1", "ABCD-1234");
  pane_->RequestDeny("req-1");
  EXPECT_EQ(0, actions_.log->Count("approve req-1 ABCD-1234"));
  EXPECT_EQ(0, actions_.log->Count("deny req-1"));
  actions_.setup->Show("closed");
  RunPosted();
  ASSERT_FALSE(pane_->SetupOpen());
  pane_->RequestApprove("req-1", "ABCD-1234");
  pane_->RequestDeny("req-1");
  EXPECT_EQ(1, actions_.log->Count("approve req-1 ABCD-1234"));
  EXPECT_EQ(1, actions_.log->Count("deny req-1"));
}

// A Linux choice: Approve and Decline on another device's request
// to start sync over do nothing while the setup's sheet is open (Mac
// DataCoreSyncPaneView.swift:474-478, as for the rows); the answer's
// buttons are not held. After it closes they reach the source.
TEST_F(SyncSetupTest, NoStartOverAnswerWhileTheSetupIsOpen) {
  SyncPaneStartOver& request = actions_.snapshot.start_over.emplace();
  request.join_request_id = "join-1";
  request.verification_code = "ABCD-1234";
  request.approvable = true;
  actions_.snapshot.start_over_answer = "approved";
  Open("introduction");
  ASSERT_TRUE(pane_->SetupOpen());
  pane_->StartOverApprove("join-1", "ABCD-1234");
  pane_->StartOverDecline("join-1");
  EXPECT_EQ(0, actions_.log->Count("approve_start_over join-1 ABCD-1234"));
  EXPECT_EQ(0, actions_.log->Count("decline_start_over"));
  pane_->StartOverAnswerSeen();
  EXPECT_EQ(1, actions_.log->Count("dismiss_start_over_answer"));
  actions_.setup->Show("closed");
  RunPosted();
  ASSERT_FALSE(pane_->SetupOpen());
  pane_->StartOverApprove("join-1", "ABCD-1234");
  pane_->StartOverDecline("join-1");
  EXPECT_EQ(1, actions_.log->Count("approve_start_over join-1 ABCD-1234"));
  EXPECT_EQ(1, actions_.log->Count("decline_start_over"));
}

// Mac: PANE:460 (.disabled(!canSetUp)); Decided.
TEST_F(SyncSetupTest, NoSetupFromADisabledHiddenOrUnofferedRow) {
  // Hidden: the account does not offer a setup.
  actions_.snapshot.setup_offered = false;
  pane_->Show();
  pane_->SetUp();
  // Not offered at all.
  actions_.snapshot.setup_offered = true;
  actions_.offered = false;
  pane_->SetUp();
  // Disabled: no pane source (the pane is not shown).
  actions_.offered = true;
  pane_->Hide();
  pane_->SetUp();
  EXPECT_EQ(0, actions_.log->Count("open_setup"));
  EXPECT_FALSE(pane_->SetupOpen());
}

// A Linux choice: the code travels with the state while its page shows, and
// only then.
TEST_F(SyncSetupTest, TheCodeIsInTheStateOnlyOnItsPage) {
  Open();
  actions_.setup->Show("recovery_code", "SECRET-CODE");
  std::optional<SettingsSyncSetup> setup = View().setup;
  ASSERT_TRUE(setup.has_value());
  EXPECT_EQ("SECRET-CODE", setup.value_or(SettingsSyncSetup()).recovery_code);
  actions_.setup->Show("confirm_code", "SECRET-CODE");
  setup = View().setup;
  ASSERT_TRUE(setup.has_value());
  EXPECT_EQ("", setup.value_or(SettingsSyncSetup()).recovery_code);
  SyncSetupSnapshot problem;
  problem.page = "problem";
  problem.problem = "unavailable";
  actions_.setup->Set(problem);
  setup = View().setup;
  ASSERT_TRUE(setup.has_value());
  EXPECT_EQ(problem, setup.value_or(SettingsSyncSetup()).snapshot);
}

// Mac: VIEW:27-49 (Cancel everywhere but done and cancelled, Done
// there), :123-133 (Continue), :345-385 (I've saved it), :403-440 (Back
// while the core holds the code, Submit), :274-282 (Try again).
TEST_F(SyncSetupTest, IntentsAreChecked) {
  struct Case {
    const char* name;
    std::function<void(SyncPane&)> press;
    const char* call;
    std::set<std::string> pages;
  };
  const std::set<std::string> cancellable = {
      "checking", "introduction", "recovery_code", "confirm_code", "working",
      "problem", "join_method", "join_code", "waiting_for_approval",
      "approval_denied", "approval_expired", "pairing",
      // Not "replacing" (Mac VIEW:35-37).
      "method", "confirm_replace", "replace_retry", "replace_refused"};
  const Case cases[] = {
      {"begin",
       [](SyncPane& pane) { pane.SetupBegin(); },
       "begin",
       {"introduction"}},
      {"code_saved",
       [](SyncPane& pane) { pane.SetupCodeSaved(); },
       "code_saved",
       {"recovery_code"}},
      {"show_again",
       [](SyncPane& pane) { pane.SetupShowAgain(); },
       "show_again",
       {}},
      {"confirm",
       [](SyncPane& pane) {
         std::string code = "TYPED-1";
         pane.SetupConfirm(&code);
       },
       "confirm",
       {"confirm_code"}},
      {"retry",
       [](SyncPane& pane) { pane.SetupRetry(); },
       "retry",
       {"problem"}},
      {"cancel", [](SyncPane& pane) { pane.SetupCancel(); }, "cancel",
       cancellable},
      {"done",
       [](SyncPane& pane) { pane.SetupDone(); },
       "setup_gone",
       {"done", "cancelled"}},
      // Mac FLOW:1011-1056; Replace needs an offer that
      // can replace (FakeSetup::Show gives the two offer pages one).
      {"merge", [](SyncPane& pane) { pane.SetupMerge(); }, "merge", {"method"}},
      {"use_account",
       [](SyncPane& pane) { pane.SetupUseAccount(); },
       "use_account",
       {"method"}},
      {"back_to_method",
       [](SyncPane& pane) { pane.SetupBackToMethod(); },
       "back_to_method",
       {"confirm_replace", "replace_refused"}},
      {"replace",
       [](SyncPane& pane) { pane.SetupReplace(); },
       "replace",
       {"confirm_replace"}},
      {"replace_retry",
       [](SyncPane& pane) { pane.SetupReplaceRetry(); },
       "replace_retry",
       {"replace_retry"}},
  };
  for (const Case& c : cases) {
    for (const char* page : kPages) {
      SCOPED_TRACE(std::string(c.name) + " on " + page);
      FakeActions actions;
      SyncPane pane(&host_, [] {});
      pane.SetActions(&actions);
      pane.Show();
      pane.SetUp();
      ASSERT_NE(nullptr, actions.setup);
      actions.setup->Show(page);
      c.press(pane);
      EXPECT_EQ(c.pages.count(page) ? 1 : 0, actions.log->Count(c.call));
    }
  }
}

// A confirmation that cannot replace
// (DEFAULT_UNAVAILABLE), or one without an offer, sends no Replace.
TEST_F(SyncSetupTest, NoReplaceWithoutAReplaceableOffer) {
  for (const bool offered : {false, true}) {
    FakeActions actions;
    SyncPane pane(&host_, [] {});
    pane.SetActions(&actions);
    pane.Show();
    pane.SetUp();
    ASSERT_NE(nullptr, actions.setup);
    SyncSetupSnapshot snapshot;
    snapshot.page = "confirm_replace";
    if (offered) {
      snapshot.offer = SyncReplaceOffer();
      snapshot.offer->replaceable = false;
    }
    actions.setup->Set(snapshot);
    pane.SetupReplace();
    EXPECT_EQ(0, actions.log->Count("replace")) << offered;
  }
}

// --- The pairing intents ---

// A pairing page: the default Profile fixed, "P1" free; the account rows
// a2 (creatable, adoptable by P1) and a3 (neither); the Space s1.
SyncSetupSnapshot PairingPage(const std::string& step,
                              bool complete = false,
                              bool evaluating = false) {
  SyncSetupSnapshot snapshot;
  snapshot.page = "pairing";
  snapshot.step = step;
  snapshot.evaluating = evaluating;
  SyncPairingRows rows;
  rows.profiles = {{"Default", "Person 1", true, "a1", false, {"a1"}},
                   {"P1", "Work", false, "", true, {"a2"}}};
  rows.account_profiles = {{"a1", "Main"}, {"a2", "Work"}, {"a3", "Home"}};
  rows.account_rows = {{"a2", "none", "", true, {"P1"}},
                       {"a3", "none", "", false, {}}};
  rows.spaces = {{"s1", "Alpha", "", false, {"x1"}}};
  rows.account_spaces = {{"x1", "Alpha"}, {"x2", "Beta"}};
  rows.complete = complete;
  snapshot.pairing = rows;
  return snapshot;
}

// Mac: VIEW:639-753 (each menu offers "Register as new" / "Add as new" and
// the row's options, an account row "Not on this Mac", "Add to this Mac"
// only when creatable, and its adopters; a fixed row's menu is disabled);
// (the ids must be in the current view, a target in the row's
// options or adopters; nothing is called otherwise).
TEST_F(SyncSetupTest, PairingChoicesAreChecked) {
  struct Case {
    std::function<void(SyncPane&)> press;
    const char* call;  // nullptr: refused, nothing called.
  };
  const Case cases[] = {
      {[](SyncPane& p) { p.SetupChooseProfile("P1", "a2"); },
       "choose_profile:P1:a2"},
      {[](SyncPane& p) { p.SetupChooseProfile("P1", ""); },
       "choose_profile:P1:"},
      // Not among P1's options.
      {[](SyncPane& p) { p.SetupChooseProfile("P1", "a1"); }, nullptr},
      // A fixed row (VIEW:653).
      {[](SyncPane& p) { p.SetupChooseProfile("Default", ""); }, nullptr},
      {[](SyncPane& p) { p.SetupChooseProfile("Default", "a1"); }, nullptr},
      {[](SyncPane& p) { p.SetupChooseProfile("P9", ""); }, nullptr},
      {[](SyncPane& p) { p.SetupChooseAccountProfile("a2", "none", ""); },
       "choose_account_profile:a2:none:"},
      {[](SyncPane& p) { p.SetupChooseAccountProfile("a2", "create", ""); },
       "choose_account_profile:a2:create:"},
      {[](SyncPane& p) { p.SetupChooseAccountProfile("a2", "adopt", "P1"); },
       "choose_account_profile:a2:adopt:P1"},
      // Not creatable, not an adopter, no such row, no such choice.
      {[](SyncPane& p) { p.SetupChooseAccountProfile("a3", "create", ""); },
       nullptr},
      {[](SyncPane& p) {
         p.SetupChooseAccountProfile("a2", "adopt", "Default");
       },
       nullptr},
      {[](SyncPane& p) { p.SetupChooseAccountProfile("a1", "none", ""); },
       nullptr},
      {[](SyncPane& p) { p.SetupChooseAccountProfile("a2", "keep", ""); },
       nullptr},
      {[](SyncPane& p) { p.SetupChooseSpace("s1", "x1"); },
       "choose_space:s1:x1"},
      {[](SyncPane& p) { p.SetupChooseSpace("s1", ""); }, "choose_space:s1:"},
      {[](SyncPane& p) { p.SetupChooseSpace("s1", "x2"); }, nullptr},
      {[](SyncPane& p) { p.SetupChooseSpace("s9", ""); }, nullptr},
  };
  for (const char* step : {"profiles", "spaces", "review"}) {
    for (const Case& c : cases) {
      SCOPED_TRACE(std::string(step) + " " + (c.call ? c.call : "refused"));
      FakeActions actions;
      SyncPane pane(&host_, [] {});
      pane.SetActions(&actions);
      pane.Show();
      pane.SetUp();
      ASSERT_NE(nullptr, actions.setup);
      // The menus act on their page whatever the evaluation does (the flow
      // keeps one evaluation in flight, a Linux choice).
      actions.setup->Set(PairingPage(step, false, true));
      const size_t before = actions.log->calls.size();
      c.press(pane);
      const std::vector<std::string> after(
          actions.log->calls.begin() + static_cast<std::ptrdiff_t>(before),
          actions.log->calls.end());
      if (c.call) {
        EXPECT_EQ(std::vector<std::string>({c.call}), after);
      } else {
        EXPECT_TRUE(after.empty());
      }
    }
  }
}

// Mac: VIEW:577-598, FLOW:914-930 (Continue on profiles and spaces, Back on
// spaces and review, Finish on review only, disabled unless `complete`);
// A Linux choice (Finish waits while an evaluation runs).
TEST_F(SyncSetupTest, ContinueBackAndFinishOnTheirSteps) {
  struct Case {
    std::function<void(SyncPane&)> press;
    const char* call;
    std::set<std::string> steps;
  };
  const Case cases[] = {
      {[](SyncPane& p) { p.SetupPairingContinue(); },
       "pairing_continue",
       {"profiles", "spaces"}},
      {[](SyncPane& p) { p.SetupPairingBack(); },
       "pairing_back",
       {"spaces", "review"}},
      {[](SyncPane& p) { p.SetupFinish(); }, "finish", {"review"}},
  };
  for (const Case& c : cases) {
    for (const char* step : {"profiles", "spaces", "review"}) {
      SCOPED_TRACE(std::string(c.call) + " on " + step);
      FakeActions actions;
      SyncPane pane(&host_, [] {});
      pane.SetActions(&actions);
      pane.Show();
      pane.SetUp();
      ASSERT_NE(nullptr, actions.setup);
      actions.setup->Set(PairingPage(step, /*complete=*/true));
      c.press(pane);
      EXPECT_EQ(c.steps.count(step) ? 1 : 0, actions.log->Count(c.call));
    }
  }
  // Finish without `complete`, or while the core evaluates: nothing.
  for (const bool complete : {false, true}) {
    FakeActions actions;
    SyncPane pane(&host_, [] {});
    pane.SetActions(&actions);
    pane.Show();
    pane.SetUp();
    ASSERT_NE(nullptr, actions.setup);
    actions.setup->Set(PairingPage("review", complete, complete));
    pane.SetupFinish();
    EXPECT_EQ(0, actions.log->Count("finish")) << complete;
  }
}

// Off the pairing page, and without a setup, the pairing
// intents do nothing.
TEST_F(SyncSetupTest, PairingIntentsOffTheirPageDoNothing) {
  for (const char* page : kPages) {
    if (std::string(page) == "pairing") {
      continue;
    }
    SCOPED_TRACE(page);
    FakeActions actions;
    SyncPane pane(&host_, [] {});
    pane.SetActions(&actions);
    pane.Show();
    pane.SetUp();
    ASSERT_NE(nullptr, actions.setup);
    // The rows are there, the page is not the pairing's.
    SyncSetupSnapshot other = PairingPage("review", true);
    other.page = page;
    actions.setup->Set(other);
    const size_t before = actions.log->calls.size();
    pane.SetupChooseProfile("P1", "a2");
    pane.SetupChooseAccountProfile("a2", "create", "");
    pane.SetupChooseSpace("s1", "x1");
    pane.SetupPairingContinue();
    pane.SetupPairingBack();
    pane.SetupFinish();
    EXPECT_EQ(before, actions.log->calls.size());
  }
  ShowPane();
  pane_->SetupChooseProfile("P1", "a2");
  pane_->SetupChooseAccountProfile("a2", "create", "");
  pane_->SetupChooseSpace("s1", "x1");
  pane_->SetupPairingContinue();
  pane_->SetupPairingBack();
  pane_->SetupFinish();
  EXPECT_TRUE(actions_.log->calls.empty());
}

// 3 (Back). Mac: VIEW:422-429: Back only while the core holds the code.
TEST_F(SyncSetupTest, BackOnlyWhileTheCoreHoldsTheCode) {
  Open("confirm_code");
  pane_->SetupShowAgain();
  EXPECT_EQ(0, actions_.log->Count("show_again"));
  SyncSetupSnapshot confirm;
  confirm.page = "confirm_code";
  confirm.can_show_again = true;
  actions_.setup->Set(confirm);
  pane_->SetupShowAgain();
  EXPECT_EQ(1, actions_.log->Count("show_again"));
}

// 3 (no setup). Every intent without a setup does nothing.
// Mac: VIEW:27-283 (the buttons exist only on the sheet); A Linux choice.
TEST_F(SyncSetupTest, IntentsWithoutASetupDoNothing) {
  ShowPane();
  std::string code = "TYPED-1";
  pane_->SetupBegin();
  pane_->SetupCodeSaved();
  pane_->SetupShowAgain();
  pane_->SetupConfirm(&code);
  pane_->SetupRetry();
  pane_->SetupCancel();
  pane_->SetupDone();
  EXPECT_TRUE(actions_.log->calls.empty());
  EXPECT_TRUE(code.empty()) << "wiped even when not taken";
}

// A Linux choice: the code reaches the source once; the client's copy is
// wiped after the call, and also when the page did not take it.
TEST_F(SyncSetupTest, ConfirmCarriesTheCodeOnce) {
  Open("confirm_code");
  std::string code = "TYPED-1";
  pane_->SetupConfirm(&code);
  ASSERT_EQ(1U, actions_.log->confirmed.size());
  EXPECT_EQ("TYPED-1", actions_.log->confirmed[0]);
  EXPECT_TRUE(code.empty());
  actions_.setup->Show("working");
  code = "TYPED-2";
  pane_->SetupConfirm(&code);
  EXPECT_EQ(1U, actions_.log->confirmed.size());
  EXPECT_TRUE(code.empty());
}

TEST(WipeSecretTest, OverwritesAndEmpties) {
  std::string text(64, 'S');
  const char* const data = text.data();
  WipeSecret(&text);
  EXPECT_TRUE(text.empty());
  // The buffer is the same (clear keeps the capacity): its bytes are gone.
  ASSERT_EQ(data, text.data());
  for (size_t i = 0; i < 64; ++i) {
    EXPECT_NE('S', data[i]) << i;
  }
}

// Mac: FLOW:980-984, VIEW:45 (cancel answers true: the sheet closes);
// kClosed. The drop is posted: the flow's listener is inside the
// flow's own call.
TEST_F(SyncSetupTest, ClosedDropsTheSetup) {
  Open("introduction");
  pane_->SetupCancel();
  EXPECT_EQ(1, actions_.log->Count("cancel"));
  const int changes = changes_;
  actions_.setup->Show("closed");
  EXPECT_FALSE(View().setup.has_value()) << "closed is never sent";
  EXPECT_LT(changes, changes_);
  EXPECT_EQ(1, actions_.log->setups_live) << "not from inside its listener";
  EXPECT_FALSE(pane_->SetupOpen()) << "the window's close is no longer held";
  RunPosted();
  EXPECT_EQ(0, actions_.log->setups_live);
  EXPECT_FALSE(pane_->SetupOpen());
  EXPECT_FALSE(View().setup.has_value());
  EXPECT_EQ("enabled", View().set_up) << "the pane shows again";
}

// 5 (again). A setup opened again before the drop ran is not dropped by it.
// Mac: PANE:128 (`setup` is one value: a new flow replaces it).
TEST_F(SyncSetupTest, ALaterSetupIsNotDroppedByAnEarlierDrop) {
  Open("introduction");
  actions_.setup->Show("closed");
  pane_->SetUp();
  EXPECT_EQ(2, actions_.log->Count("open_setup"));
  EXPECT_EQ(1, actions_.log->setups_live);
  RunPosted();
  EXPECT_TRUE(pane_->SetupOpen());
  EXPECT_EQ(1, actions_.log->setups_live);
}

// Mac: VIEW:29-34, PANE:149-156: Done drops the setup.
TEST_F(SyncSetupTest, DoneDropsTheSetup) {
  for (const char* page : {"done", "cancelled"}) {
    SCOPED_TRACE(page);
    Open(page);
    const int changes = changes_;
    pane_->SetupDone();
    EXPECT_EQ(0, actions_.log->setups_live);
    EXPECT_FALSE(View().setup.has_value());
    EXPECT_LT(changes, changes_);
    pane_->Hide();
  }
}

// The window's forced close: the setup goes before the pane's source,
// and nothing is told after (the window is gone).
// Linux-differs: the quit closes the window (SHELL:513-521); Mac ends the
// process. A Linux choice (forced closes drop the setup).
TEST_F(SyncSetupTest, ForgetDropsTheSetupBeforeThePaneSource) {
  Open("recovery_code");
  actions_.log->calls.clear();
  const int changes = changes_;
  pane_->Forget();
  EXPECT_EQ((std::vector<std::string>{"setup_gone", "pane_gone"}),
            actions_.log->calls);
  EXPECT_EQ(changes, changes_);
}

// Linux-differs: as above (the window and its pane go).
TEST_F(SyncSetupTest, DestroyingThePaneDropsTheSetupFirst) {
  Open("confirm_code");
  actions_.log->calls.clear();
  pane_.reset();
  EXPECT_EQ((std::vector<std::string>{"setup_gone", "pane_gone"}),
            actions_.log->calls);
}

// Mac: PANE:333 (bind drops the sheet): the mount's end drops the
// setup; the layer is told once; later intents do nothing.
TEST_F(SyncSetupTest, MountEndDropsTheSetup) {
  Open("confirm_code");
  const int changes = changes_;
  actions_.setup->End();
  EXPECT_EQ(0, actions_.log->setups_live);
  EXPECT_FALSE(View().setup.has_value());
  EXPECT_EQ(changes + 1, changes_);
  actions_.log->calls.clear();
  std::string code = "TYPED-1";
  pane_->SetupConfirm(&code);
  pane_->SetupCancel();
  pane_->SetupDone();
  EXPECT_TRUE(actions_.log->calls.empty());
}

// Mac: PANE:97-101, :333: a new mount drops the setup first.
TEST_F(SyncSetupTest, SyncHostChangedDropsTheSetupFirst) {
  Open("recovery_code");
  actions_.log->calls.clear();
  pane_->HostChanged();
  ASSERT_GE(actions_.log->calls.size(), 2U);
  EXPECT_EQ("setup_gone", actions_.log->calls[0]);
  EXPECT_EQ("pane_gone", actions_.log->calls[1]);
  EXPECT_FALSE(pane_->SetupOpen());
}

// The setup belongs to the pane.
// Linux-differs: unreachable on Mac (the sheet is modal); the setup belongs
// to the pane.
TEST_F(SyncSetupTest, PaneHideDropsTheSetup) {
  Open("introduction");
  pane_->Hide();
  EXPECT_EQ(0, actions_.log->setups_live);
  EXPECT_FALSE(pane_->SetupOpen());
}

// A Linux choice: with the keyring locked a working setup is dropped at
// once; otherwise Cancel goes to the flow (which holds it).
TEST_F(SyncSetupTest, KeyringLockedCancel) {
  Open("working");
  pane_->SetupCancel();
  EXPECT_EQ(1, actions_.log->Count("cancel"));
  EXPECT_TRUE(pane_->SetupOpen());

  SyncPaneSnapshot locked = actions_.snapshot;
  locked.key_store_locked = true;
  actions_.pane->SetSnapshot(locked);
  const int changes = changes_;
  pane_->SetupCancel();
  EXPECT_EQ(1, actions_.log->Count("cancel")) << "not the flow's cancel";
  EXPECT_FALSE(pane_->SetupOpen());
  EXPECT_LT(changes, changes_);
}

// A Linux choice (only on working).
TEST_F(SyncSetupTest, KeyringLockedCancelOnAnotherPageGoesToTheFlow) {
  Open("introduction");
  SyncPaneSnapshot locked = actions_.snapshot;
  locked.key_store_locked = true;
  actions_.pane->SetSnapshot(locked);
  pane_->SetupCancel();
  EXPECT_EQ(1, actions_.log->Count("cancel"));
  EXPECT_TRUE(pane_->SetupOpen());
}

// No log line holds a code.
// Mac: FLOW:1315-1325 (page names and error types only); A Linux choice.
TEST_F(SyncSetupTest, NothingOfTheSetupIsLogged) {
  testing::internal::CaptureStderr();
  Open("introduction");
  pane_->SetupBegin();
  actions_.setup->Show("recovery_code", "SECRET-CODE");
  (void)pane_->View();
  pane_->SetupCodeSaved();
  actions_.setup->Show("confirm_code");
  std::string code = "TYPED-CODE";
  pane_->SetupConfirm(&code);
  pane_->SetupShowAgain();
  pane_->SetupRetry();
  pane_->SetupCancel();
  actions_.setup->Show("done");
  pane_->SetupDone();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find("SECRET-CODE")) << log;
  EXPECT_EQ(std::string::npos, log.find("TYPED-CODE")) << log;
}

// --- The join of this device  ---

// Core: proto:4309-4315; Mac: VIEW:286-319: the
// code and the expiry travel with the waiting page only (the source fills
// them there; the pane passes what it has).
TEST_F(SyncSetupTest, TheWaitingPagesCodeAndExpiryReachTheState) {
  Open("join_method");
  actions_.setup->Wait("ABCD-EFGH", 1700000000123);
  std::optional<SettingsSyncSetup> setup = View().setup;
  ASSERT_TRUE(setup.has_value());
  const SyncSetupSnapshot waiting =
      setup.value_or(SettingsSyncSetup()).snapshot;
  EXPECT_EQ("waiting_for_approval", waiting.page);
  EXPECT_EQ("ABCD-EFGH", waiting.verification_code);
  EXPECT_EQ(1700000000123, waiting.expires_ms);
}

// Mac: FLOW:554-558 and :560-563 (choose and request on the
// method, denied and expired pages), :583-588 (use a code on the waiting
// page), :664-667 (join on the join page).
TEST_F(SyncSetupTest, JoinIntentsAreChecked) {
  struct Case {
    const char* name;
    std::function<void(SyncPane&)> press;
    const char* call;
    std::set<std::string> pages;
  };
  const std::set<std::string> asking = {"join_method", "approval_denied",
                                        "approval_expired"};
  const Case cases[] = {
      {"request_approval", [](SyncPane& pane) { pane.SetupRequestApproval(); },
       "request_approval", asking},
      {"choose_code", [](SyncPane& pane) { pane.SetupChooseCode(); },
       "choose_code", asking},
      {"use_code",
       [](SyncPane& pane) { pane.SetupUseCode(); },
       "use_code",
       {"waiting_for_approval"}},
      {"join",
       [](SyncPane& pane) {
         std::string code = "TYPED-JOIN";
         pane.SetupJoin(&code);
       },
       "join",
       {"join_code"}},
  };
  for (const Case& c : cases) {
    for (const char* page : kPages) {
      SCOPED_TRACE(std::string(c.name) + " on " + page);
      FakeActions actions;
      SyncPane pane(&host_, [] {});
      pane.SetActions(&actions);
      pane.Show();
      pane.SetUp();
      ASSERT_NE(nullptr, actions.setup);
      actions.setup->Show(page);
      c.press(pane);
      EXPECT_EQ(c.pages.count(page) ? 1 : 0, actions.log->Count(c.call));
    }
    // Without a setup, and while sync is not offered (no pane source, so
    // no setup): nothing.
    SCOPED_TRACE(std::string(c.name) + " without a setup");
    FakeActions actions;
    SyncPane pane(&host_, [] {});
    pane.SetActions(&actions);
    pane.Show();
    c.press(pane);
    actions.offered = false;
    c.press(pane);
    EXPECT_EQ(0, actions.log->Count(c.call));
  }
}

// Mac: VIEW:454-461 (Submit takes the typed code once, the
// field is cleared); every client copy is wiped after the call, also when
// not taken.
TEST_F(SyncSetupTest, JoinCarriesTheCodeOnce) {
  Open("join_code");
  std::string code = "TYPED-JOIN";
  pane_->SetupJoin(&code);
  ASSERT_EQ(1U, actions_.log->joined.size());
  EXPECT_EQ("TYPED-JOIN", actions_.log->joined[0]);
  EXPECT_TRUE(code.empty());
  actions_.setup->Show("working");
  code = "TYPED-JOIN";
  pane_->SetupJoin(&code);
  EXPECT_EQ(1U, actions_.log->joined.size());
  EXPECT_TRUE(code.empty()) << "wiped when not taken";
  pane_->Hide();
  code = "TYPED-JOIN";
  pane_->SetupJoin(&code);
  EXPECT_TRUE(code.empty()) << "wiped without a setup";
}

// --- The waiting page's 3 s read ---

// The tasks of the waiting page's chain are told apart from the pane's own by
// count: the pane's chain keeps exactly one task.
class ApprovalTickTest : public SyncSetupTest {
 protected:
  // The setup open on |page| with the pane's chain running.
  void OpenOn(const std::string& page) {
    Open(page);
    pane_tasks_ = host_.tasks.size();
    ASSERT_EQ(1U, pane_tasks_) << "the pane's own tick";
  }
  int Ticks() const { return actions_.log->Count("tick"); }
  size_t ApprovalTasks() const { return host_.tasks.size() - pane_tasks_; }

  size_t pane_tasks_ = 0;
};

// Row 1 (entering the waiting page) and row 3 (a read slower than 3 s: one
// Tick per fire, the kernel coalesces). Mac: FLOW:640-657 (sleep first,
// then read); Decided.
TEST_F(ApprovalTickTest, EnteringTheWaitingPageStartsOneChain) {
  OpenOn("join_method");
  actions_.setup->Wait();
  ASSERT_EQ(1U, ApprovalTasks());
  EXPECT_EQ(SyncPane::kApprovalTickMs, host_.tasks.back().delay_ms);
  EXPECT_EQ(3000, SyncPane::kApprovalTickMs);
  EXPECT_EQ(0, Ticks()) << "the first read comes 3 s later";
  for (int run = 1; run <= 3; ++run) {
    RunPosted();
    EXPECT_EQ(run, Ticks());
    EXPECT_EQ(1U, ApprovalTasks()) << "one chain";
  }
}

// Mac: FLOW:615-619, :641 (guard !approvalPolling).
TEST_F(ApprovalTickTest, AWaitingAnswerStartsNoSecondChain) {
  OpenOn("join_method");
  actions_.setup->Wait("CODE-0001", 0);
  actions_.setup->Wait("CODE-0002", 1700000000000);
  EXPECT_EQ(1U, ApprovalTasks());
  RunPosted();
  EXPECT_EQ(1, Ticks());
  actions_.setup->Wait("CODE-0002", 1700000000000);
  RunPosted();
  EXPECT_EQ(2, Ticks());
  EXPECT_EQ(1U, ApprovalTasks());
}

// Mac: FLOW:620-634 (every answer but WAITING stops the poll).
TEST_F(ApprovalTickTest, AResultStopsTheChain) {
  for (const char* page : {"working", "approval_denied", "approval_expired",
                           "join_method", "problem"}) {
    SCOPED_TRACE(page);
    OpenOn("join_method");
    actions_.setup->Wait();
    actions_.setup->Show(page);
    RunPosted();
    RunPosted();
    EXPECT_EQ(0, Ticks());
    EXPECT_EQ(0U, ApprovalTasks()) << "nothing posted again";
    pane_->Hide();
    RunPosted();
    actions_.log->calls.clear();
  }
}

// Mac: FLOW:626-628 (UNAVAILABLE or BUSY while waiting: the page
// stays, the next poll reads).
TEST_F(ApprovalTickTest, AnUnansweredReadKeepsTheChain) {
  OpenOn("join_method");
  actions_.setup->Wait("CODE-0001", 1700000000000);
  RunPosted();
  // The read answered nothing: the flow tells of no change, or of the same
  // page again.
  actions_.setup->Wait("CODE-0001", 1700000000000);
  RunPosted();
  RunPosted();
  EXPECT_EQ(3, Ticks());
}

// Mac: FLOW:583-608 (use a code: the poll stops, the request is
// withdrawn), :968-970 (cancel stops the poll). On Linux
// while a read is in flight the kernel holds the press and the page stays
// waiting (setup_flow.cc UseRecoveryCode, Cancel): the chain goes on until
// the page changes.
TEST_F(ApprovalTickTest, CancelOrUseCodeStopsTheChainWithThePage) {
  for (const bool cancel : {true, false}) {
    SCOPED_TRACE(cancel ? "Cancel" : "Use a recovery code");
    OpenOn("join_method");
    actions_.setup->Wait();
    // Held: a read is in flight, the page does not change yet.
    if (cancel) {
      pane_->SetupCancel();
    } else {
      pane_->SetupUseCode();
    }
    RunPosted();
    EXPECT_EQ(1, Ticks()) << "the chain goes on while the page waits";
    // The answer came: the page is the progress page.
    actions_.setup->Show("working");
    RunPosted();
    RunPosted();
    EXPECT_EQ(1, Ticks());
    EXPECT_EQ(0U, ApprovalTasks());
    pane_->Hide();
    RunPosted();
    actions_.log->calls.clear();
  }
}

// Mac: FLOW:560-570, :619 (a new request: a new poll); the earlier
// chain's task does nothing.
TEST_F(ApprovalTickTest, ExpiredThenTryAgainStartsANewChain) {
  OpenOn("join_method");
  actions_.setup->Wait();
  actions_.setup->Show("approval_expired");
  pane_->SetupRequestApproval();
  EXPECT_EQ(1, actions_.log->Count("request_approval"));
  actions_.setup->Show("working");
  actions_.setup->Wait();
  // The first chain's task is still posted beside the new one.
  RunPosted();
  EXPECT_EQ(1, Ticks()) << "one Tick per 3000 ms in all";
  RunPosted();
  EXPECT_EQ(2, Ticks());
  EXPECT_EQ(1U, ApprovalTasks());
}

// The setup's ends; Mac: PANE:149-156, :333. ASan
// in --check: no Tick on a destroyed source.
TEST_F(ApprovalTickTest, ADroppedSetupStopsTheChain) {
  const struct {
    const char* name;
    std::function<void()> drop;
  } cases[] = {
      {"closed", [this] { actions_.setup->Show("closed"); }},
      {"cancelled, Done",
       [this] {
         actions_.setup->Show("cancelled");
         pane_->SetupDone();
       }},
      {"the mount's end", [this] { actions_.setup->End(); }},
      {"SyncHostChanged", [this] { pane_->HostChanged(); }},
      {"pane hide", [this] { pane_->Hide(); }},
      {"window Forget", [this] { pane_->Forget(); }},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    OpenOn("join_method");
    actions_.setup->Wait();
    c.drop();
    for (int i = 0; i < 3; ++i) {
      RunPosted();
    }
    EXPECT_EQ(0, Ticks());
    EXPECT_EQ(0, actions_.log->setups_live);
    pane_->Hide();
    RunPosted();
    actions_.log->calls.clear();
  }
}

// A Linux choice (the chain's tasks hold the pane weakly, as the pane's
// tick): the pane destroyed with the task pending, the task runs after and
// touches nothing (TearDown runs it; ASan in --check).
TEST_F(ApprovalTickTest, ThePaneDestroyedWithATaskPending) {
  OpenOn("join_method");
  actions_.setup->Wait();
  pane_.reset();
  RunPosted();
  EXPECT_EQ(0, Ticks());
}

// Mac: FLOW:645-657 (one loop: sleep, then one awaited read);
// A Linux choice (one task re-posted by each fire). A suspended machine: many
// delays elapsed at once still give one
// Tick per run of the one pending task (the chain is re-posted by each
// fire, never a burst).
TEST_F(ApprovalTickTest, ASuspendedMachineGivesOneTickPerRun) {
  OpenOn("join_method");
  actions_.setup->Wait();
  ASSERT_EQ(1U, ApprovalTasks());
  RunPosted();
  EXPECT_EQ(1, Ticks());
  EXPECT_EQ(1U, ApprovalTasks());
}

// Mac: FLOW:495-497 (the read at once of a request that already
// waits is the kernel's): the timer's first Tick only 3000 ms after.
TEST_F(ApprovalTickTest, ASetupOpenedOnAWaitingRequest) {
  actions_.log->start_waiting = true;
  ShowPane();
  ASSERT_EQ(1U, host_.tasks.size());
  pane_tasks_ = 1;
  pane_->SetUp();
  ASSERT_NE(nullptr, actions_.setup);
  EXPECT_EQ("waiting_for_approval",
            View().setup.value_or(SettingsSyncSetup()).snapshot.page);
  EXPECT_EQ(0, Ticks());
  ASSERT_EQ(1U, ApprovalTasks());
  EXPECT_EQ(SyncPane::kApprovalTickMs, host_.tasks.back().delay_ms);
  RunPosted();
  EXPECT_EQ(1, Ticks());
}

// Mac: PANE:171-172 (the pane's read does nothing while the sheet
// shows: the kernel's); the two chains have their own generations.
TEST_F(ApprovalTickTest, ThePanesChainRunsBeside) {
  OpenOn("join_method");
  actions_.setup->Wait();
  RunPosted();
  EXPECT_EQ(1, Ticks());
  EXPECT_EQ(1, actions_.log->Count("pane_tick"));
  actions_.setup->Show("approval_denied");
  RunPosted();
  EXPECT_EQ(1, Ticks());
  EXPECT_EQ(2, actions_.log->Count("pane_tick"));
  EXPECT_EQ(1U, host_.tasks.size()) << "only the pane's chain";
}

// A Linux choice: with the keyring locked, Cancel on the
// waiting page drops the setup at once; the request stays at the service.
TEST_F(SyncSetupTest, KeyringLockedCancelWhileWaiting) {
  Open("join_method");
  actions_.setup->Wait();
  SyncPaneSnapshot locked = actions_.snapshot;
  locked.key_store_locked = true;
  actions_.pane->SetSnapshot(locked);
  pane_->SetupCancel();
  EXPECT_EQ(0, actions_.log->Count("cancel")) << "not the flow's cancel";
  EXPECT_FALSE(pane_->SetupOpen());
  RunPosted();
  EXPECT_EQ(0, actions_.log->Count("tick"));
}

// Mac: FLOW:224-253 (logName: no code).
TEST_F(SyncSetupTest, NothingOfTheJoinIsLogged) {
  testing::internal::CaptureStderr();
  Open("join_method");
  pane_->SetupRequestApproval();
  actions_.setup->Wait("VERI-CODE", 1700000000000);
  (void)pane_->View();
  RunPosted();
  pane_->SetupUseCode();
  actions_.setup->Show("join_code");
  std::string code = "TYPED-JOIN";
  pane_->SetupJoin(&code);
  actions_.setup->Show("approval_denied");
  pane_->SetupChooseCode();
  pane_->SetupCancel();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find("VERI-CODE")) << log;
  EXPECT_EQ(std::string::npos, log.find("TYPED-JOIN")) << log;
}

// --- Starting sync over ---

// A start-over page as the source words it.
SyncSetupSnapshot StartOverPage(const std::string& page,
                                const std::string& end = std::string()) {
  SyncSetupSnapshot snapshot;
  snapshot.page = page;
  snapshot.offers_start_over = page == "join_method";
  snapshot.start_over_end = end;
  snapshot.polls = page == "start_over_waiting";
  if (page == "start_over_waiting" || page == "start_over_ready") {
    snapshot.verification_code = "VERI-0001";
  }
  return snapshot;
}

// Each of the seven intents reaches the source exactly once on
// the page that offers it and nowhere else. Mac: VIEW:166-169 (the third
// choice with the context), :88-95 (Back, Continue), :173-178 (the
// sign-in's Cancel), :179-197 (Cancel request, the ready page's Continue),
// :198-205 (Start over again on expired, Back on the other ends).
TEST_F(SyncSetupTest, TheStartOverIntentsActOnTheirPagesOnly) {
  struct Intent {
    const char* call;
    std::function<void(SyncPane&)> send;
    // The pages ("page" or "page:end") it acts on.
    std::set<std::string> pages;
  };
  const Intent intents[] = {
      {"show_start_over",
       [](SyncPane& p) { p.SetupStartOver(); },
       {"join_method"}},
      {"leave_start_over",
       [](SyncPane& p) { p.SetupStartOverBack(); },
       {"start_over_explanation", "start_over_ended:devices_active",
        "start_over_ended:blocked", "start_over_ended:request_exists",
        "start_over_ended:denied"}},
      {"start_over_again",
       [](SyncPane& p) { p.SetupStartOverAgain(); },
       {"start_over_ended:expired"}},
      {"continue_start_over",
       [](SyncPane& p) { p.SetupStartOverContinue(); },
       {"start_over_explanation"}},
      {"cancel_sign_in",
       [](SyncPane& p) { p.SetupStartOverSignInCancel(); },
       {"start_over_signing_in"}},
      {"cancel_request",
       [](SyncPane& p) { p.SetupStartOverCancelRequest(); },
       {"start_over_waiting", "start_over_ready"}},
      {"finish_start_over",
       [](SyncPane& p) { p.SetupStartOverFinish(); },
       {"start_over_ready"}},
  };
  std::vector<std::string> pages(std::begin(kPages), std::end(kPages));
  for (const char* page : {"start_over_explanation", "start_over_signing_in",
                           "start_over_waiting", "start_over_ready"}) {
    pages.emplace_back(page);
  }
  for (const char* end :
       {"devices_active", "blocked", "request_exists", "denied", "expired"}) {
    pages.push_back(std::string("start_over_ended:") + end);
  }
  Open("introduction");
  for (const Intent& intent : intents) {
    for (const std::string& key : pages) {
      SCOPED_TRACE(std::string(intent.call) + " on " + key);
      const size_t colon = key.find(':');
      actions_.setup->Set(StartOverPage(
          key.substr(0, colon),
          colon == std::string::npos ? "" : key.substr(colon + 1)));
      actions_.log->calls.clear();
      intent.send(*pane_);
      const bool offered = intent.pages.count(key) > 0;
      EXPECT_EQ(offered ? 1 : 0, actions_.log->Count(intent.call));
      EXPECT_EQ(offered ? 1U : 0U, actions_.log->calls.size())
          << "nothing else reaches the source";
    }
  }
  // The method page without the third choice (no start-over context).
  SyncSetupSnapshot method = StartOverPage("join_method");
  method.offers_start_over = false;
  actions_.setup->Set(method);
  actions_.log->calls.clear();
  pane_->SetupStartOver();
  EXPECT_TRUE(actions_.log->calls.empty());

  // Without a setup: nothing.
  pane_->Hide();
  actions_.log->calls.clear();
  for (const Intent& intent : intents) {
    intent.send(*pane_);
  }
  EXPECT_EQ(0, actions_.log->Count("show_start_over") +
                   actions_.log->Count("finish_start_over") +
                   actions_.log->Count("cancel_request"));
}

// The layer's Cancel / Close on every start-over page goes to the flow's
// Cancel (Mac VIEW:36-46: Close on waiting and ready keeps the request,
// FLOW:971-984; on the sign-in page it also ends the sign-in, :976-979).
TEST_F(SyncSetupTest, CancelOnTheStartOverPagesGoesToTheFlow) {
  Open("introduction");
  for (const char* page :
       {"start_over_explanation", "start_over_signing_in", "start_over_waiting",
        "start_over_ready", "start_over_ended"}) {
    SCOPED_TRACE(page);
    actions_.setup->Set(StartOverPage(page, "denied"));
    actions_.log->calls.clear();
    pane_->SetupCancel();
    EXPECT_EQ(1, actions_.log->Count("cancel"));
    EXPECT_TRUE(pane_->SetupOpen());
  }
}

// A Linux choice: with the keyring locked, Close on the start-over
// waiting and ready pages drops the setup at once, as on the other pages
// (the request stays with the core and the service, Mac DOC:723); not on
// the sign-in page, which waits for no key.
TEST_F(SyncSetupTest, KeyringLockedCloseOnTheStartOverPagesDropsTheSetup) {
  for (const char* page : {"start_over_waiting", "start_over_ready"}) {
    SCOPED_TRACE(page);
    Open("introduction");
    actions_.setup->Set(StartOverPage(page));
    SyncPaneSnapshot locked = actions_.snapshot;
    locked.key_store_locked = true;
    actions_.pane->SetSnapshot(locked);
    actions_.log->calls.clear();
    pane_->SetupCancel();
    EXPECT_EQ(0, actions_.log->Count("cancel")) << "not the flow's cancel";
    EXPECT_FALSE(pane_->SetupOpen());
    RunPosted();
    EXPECT_EQ(0, actions_.log->Count("tick"));
    pane_->Hide();
    RunPosted();
  }
  Open("introduction");
  actions_.setup->Set(StartOverPage("start_over_signing_in"));
  SyncPaneSnapshot locked = actions_.snapshot;
  locked.key_store_locked = true;
  actions_.pane->SetSnapshot(locked);
  actions_.log->calls.clear();
  pane_->SetupCancel();
  EXPECT_EQ(1, actions_.log->Count("cancel"));
  EXPECT_TRUE(pane_->SetupOpen());
}

// --- The 3 s read on the start-over pages ---

// Entering the waiting page from working (PENDING): one 3000 ms
// task; running it, one Tick and one new task. Mac: FLOW:640-657;
// Decided.
TEST_F(ApprovalTickTest, TheStartOverWaitingPageStartsOneChain) {
  OpenOn("working");
  actions_.setup->Set(StartOverPage("start_over_waiting"));
  ASSERT_EQ(1U, ApprovalTasks());
  EXPECT_EQ(SyncPane::kApprovalTickMs, host_.tasks.back().delay_ms);
  EXPECT_EQ(0, Ticks());
  RunPosted();
  EXPECT_EQ(1, Ticks());
  EXPECT_EQ(1U, ApprovalTasks());
}

// Waiting -> ready (READY from a read): polls false, the pending
// task reads nothing and posts nothing. Mac: FLOW:266-272.
TEST_F(ApprovalTickTest, TheReadyPageStopsTheChain) {
  OpenOn("working");
  actions_.setup->Set(StartOverPage("start_over_waiting"));
  actions_.setup->Set(StartOverPage("start_over_ready"));
  RunPosted();
  RunPosted();
  EXPECT_EQ(0, Ticks());
  EXPECT_EQ(0U, ApprovalTasks());
}

// Row 3 (TOO_EARLY: a waiting page again, code "") and row 4
// (UNAVAILABLE / BUSY: the page stays): still one chain, one Tick per
// 3000 ms. Mac: FLOW:641 (guard !approvalPolling), :877-879.
TEST_F(ApprovalTickTest, AWaitingPageAgainKeepsOneChain) {
  OpenOn("working");
  actions_.setup->Set(StartOverPage("start_over_waiting"));
  RunPosted();
  SyncSetupSnapshot too_early = StartOverPage("start_over_waiting");
  too_early.verification_code.clear();
  actions_.setup->Set(too_early);
  actions_.setup->Set(too_early);
  EXPECT_EQ(1U, ApprovalTasks());
  RunPosted();
  EXPECT_EQ(2, Ticks());
  actions_.setup->Set(StartOverPage("start_over_waiting"));
  RunPosted();
  EXPECT_EQ(3, Ticks());
  EXPECT_EQ(1U, ApprovalTasks());
}

// Cancel request, Close, the mount's end, a new host, the pane
// hidden, the window forgotten, the pane destroyed: the pending task does
// nothing (ASan sees no read on a dead source).
TEST_F(ApprovalTickTest, EveryEndStopsTheStartOverChain) {
  const std::pair<const char*, std::function<void()>> ends[] = {
      {"cancel request (working)",
       [this] {
         pane_->SetupStartOverCancelRequest();
         actions_.setup->Show("working");
       }},
      {"close (closed)",
       [this] {
         pane_->SetupCancel();
         actions_.setup->Show("closed");
       }},
      {"the mount's end", [this] { actions_.setup->End(); }},
      {"a new host", [this] { pane_->HostChanged(); }},
      {"hide", [this] { pane_->Hide(); }},
      {"forget", [this] { pane_->Forget(); }},
      {"destroyed", [this] { pane_.reset(); }},
  };
  for (const auto& [name, end] : ends) {
    SCOPED_TRACE(name);
    if (!pane_) {
      pane_ = std::make_unique<SyncPane>(&host_, [this] { ++changes_; });
      pane_->SetActions(&actions_);
    }
    OpenOn("working");
    actions_.setup->Set(StartOverPage("start_over_waiting"));
    actions_.log->calls.clear();
    end();
    for (int i = 0; i < 3; ++i) {
      RunPosted();
    }
    EXPECT_EQ(0, Ticks());
    if (pane_) {
      pane_->Hide();
      RunPosted();
    }
  }
}

// Approval wait -> start over -> waiting: the join wait's chain
// stopped on the explanation (polls false); the new waiting page starts
// one new chain. Mac: FLOW:659-662, :640-641.
TEST_F(ApprovalTickTest, FromTheApprovalWaitToTheStartOverWaitOneChain) {
  OpenOn("join_method");
  actions_.setup->Wait();
  actions_.setup->Set(StartOverPage("start_over_explanation"));
  actions_.setup->Set(StartOverPage("start_over_signing_in"));
  actions_.setup->Set(StartOverPage("working"));
  actions_.setup->Set(StartOverPage("start_over_waiting"));
  // The join chain's task is still posted beside the new one.
  RunPosted();
  EXPECT_EQ(1, Ticks()) << "one Tick per 3000 ms in all";
  EXPECT_EQ(1U, ApprovalTasks());
}

// Through the pane: no code of the start-over pages reaches a
// log line. Mac: FLOW:237-241, :256-263 (page and outcome names only).
TEST_F(SyncSetupTest, NothingOfTheStartOverIsLogged) {
  testing::internal::CaptureStderr();
  Open("introduction");
  actions_.setup->Set(StartOverPage("join_method"));
  pane_->SetupStartOver();
  actions_.setup->Set(StartOverPage("start_over_waiting"));
  (void)pane_->View();
  RunPosted();
  actions_.setup->Set(StartOverPage("start_over_ready"));
  (void)pane_->View();
  pane_->SetupStartOverFinish();
  const std::string log = testing::internal::GetCapturedStderr();
  EXPECT_EQ(std::string::npos, log.find("VERI-0001")) << log;
}

}  // namespace
}  // namespace phi_client
