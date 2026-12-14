// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/sync_pane.h"
#include "client/shell_json.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"

namespace phi_client {

namespace {

// Mac DataCoreSyncStatus.swift:121-131 (DataCoreCleanupOffer
// .removeAndReset): while sync is on and at a missing key; while it is not
// started only when the listed devices hold this device, active.
bool OffersRemoveAndReset(const SyncPaneSnapshot& pane) {
  if (pane.state == "ready" || pane.state == "device_key_missing") {
    return true;
  }
  if (pane.state != "not_started" || pane.listing != "listed") {
    return false;
  }
  return std::any_of(pane.devices.begin(), pane.devices.end(),
                     [](const SyncPaneDevice& device) {
                       return device.this_device && device.status == "active";
                     });
}

}  // namespace

// One link of a tick chain: it belongs to the pane and the chain it was
// posted for.
struct SyncPane::TickTask {
  std::weak_ptr<SyncPane*> pane;
  int generation = 0;
};

// A posted drop of the setup that closed: it belongs to the pane and to
// that setup.
struct SyncPane::SetupDrop {
  std::weak_ptr<SyncPane*> pane;
  int generation = 0;
};

// One link of the waiting page's chain: it belongs to the pane and
// the chain it was posted for.
struct SyncPane::ApprovalTick {
  std::weak_ptr<SyncPane*> pane;
  int generation = 0;
};

SyncPane::SyncPane(phi_framework::PhiLinuxShellHost* host,
                   std::function<void()> changed)
    : host_(host),
      changed_(std::move(changed)),
      self_(std::make_shared<SyncPane*>(this)) {}

SyncPane::~SyncPane() {
  // A task still posted, and a keyring answer still to come, find nothing;
  // the setup goes before the pane's source, and nothing is told.
  quiet_ = true;
  self_.reset();
  DropSetup();
  source_.reset();
}

bool SyncPane::Offered() const {
  return actions_ && actions_->SyncOffered();
}

void SyncPane::Show() {
  if (!Offered()) {
    return;
  }
  if (shown_) {
    // The window came to the front while the pane shows: the
    // keyring again; a pane whose mount ended or had no sync host reads a
    // new one if there is one now.
    if (source_) {
      CheckKeyStore();
      return;
    }
    Open();
    if (source_) {
      Changed();
    }
    return;
  }
  shown_ = true;
  Open();
  Changed();
}

void SyncPane::Hide() {
  if (!Offered() || !shown_) {
    return;
  }
  shown_ = false;
  Close();
  Changed();
}

void SyncPane::Forget() {
  // The window is gone: nothing is told, the setup's end included.
  const bool quiet = std::exchange(quiet_, true);
  shown_ = false;
  Close();
  quiet_ = quiet;
}

void SyncPane::HostChanged() {
  if (!Offered()) {
    return;
  }
  if (shown_) {
    // The old source goes before the new one opens.
    Close();
    Open();
  }
  Changed();
}

void SyncPane::Open() {
  // Never the guest's store (Mac AccountDataCore.swift:257-259).
  if (!actions_->SignedIn()) {
    return;
  }
  source_ = actions_->OpenSyncPane();
  if (!source_) {
    return;
  }
  NoteStartOver();
  source_->SetListener([this] {
    NoteStartOver();
    Changed();
  });
  source_->SetEnded([this] {
    // Inside the source's own call: it may be destroyed here.
    Close();
    Changed();
  });
  // The source read at its open; the first tick is 3 s later (Mac
  // DataCoreSyncPaneView.swift:161-163).
  ++generation_;
  PostTick();
  CheckKeyStore();
}

void SyncPane::Close() {
  // The setup belongs to the pane: it goes first.
  DropSetup();
  ++generation_;
  ++check_generation_;
  keyring_usable_.reset();
  shown_start_over_.clear();
  source_.reset();
}

void SyncPane::CheckKeyStore() {
  if (!source_) {
    return;
  }
  const int generation = ++check_generation_;
  const std::weak_ptr<SyncPane*> pane = self_;
  source_->CheckKeyStore([pane, generation](bool usable) {
    const std::shared_ptr<SyncPane*> self = pane.lock();
    if (!self || (*self)->check_generation_ != generation) {
      return;  // Hidden, closed or asked again since.
    }
    (*self)->keyring_usable_ = usable;
    (*self)->Changed();
  });
}

void SyncPane::PostTick() {
  host_->PostTask(&SyncPane::RunTick, new TickTask{self_, generation_},
                  kTickMs);
}

// static
void SyncPane::RunTick(void* context) {
  const std::unique_ptr<TickTask> task(static_cast<TickTask*>(context));
  const std::shared_ptr<SyncPane*> self = task->pane.lock();
  if (!self) {
    return;
  }
  SyncPane* const pane = *self;
  if (pane->generation_ != task->generation || !pane->source_) {
    return;
  }
  // The kernel decides what a tick reads (pane_work.h Tick).
  pane->source_->Tick();
  // The tick may have ended the source (its end callback).
  if (pane->generation_ == task->generation && pane->source_) {
    pane->PostTick();
  }
}

void SyncPane::SyncNow() {
  // Mac shows Sync Now only while ready (DataCoreSyncPaneView.swift:427).
  if (Offered() && source_ && source_->Snapshot().sync_now) {
    source_->SyncNow();
  }
}

void SyncPane::SetUp() {
  // Mac: .disabled(!model.canSetUp) (DataCoreSyncPaneView.swift:460); one
  // setup at a time (:128, `setup` is one value). A closed setup whose drop
  // has not run yet is dropped now.
  if (SetupPage() == "closed") {
    DropSetup();
  }
  // The open setup is checked first: View() would copy its recovery code.
  if (setup_ || !source_) {
    return;
  }
  const std::optional<SettingsSync> view = View();
  if (!view || view->set_up != "enabled") {
    return;
  }
  // The pane's own mount (Mac boundCore, :128), started at once (:137-138),
  // after its callbacks are set.
  setup_ = source_->OpenSetup();
  if (!setup_) {
    return;
  }
  const int generation = ++setup_generation_;
  setup_->SetListener([this, generation] {
    if (SetupPage() == "closed") {
      // Mac FLOW:980-984, VIEW:45: the sheet closes. Not from inside the
      // flow's own call: posted, and only for this setup.
      host_->PostTask(&SyncPane::RunDropSetup, new SetupDrop{self_, generation},
                      0);
    }
    FollowApprovalPoll();
    Changed();
  });
  setup_->SetEnded([this] {
    // Mac PANE:333 (bind drops the sheet): inside the source's own call,
    // which allows its destruction.
    DropSetup();
    Changed();
  });
  setup_->Start();
  Changed();
}

void SyncPane::SetupBegin() {
  // Mac VIEW:128-132: Continue on the introduction.
  if (SetupPage() == "introduction") {
    setup_->Begin();
  }
}

void SyncPane::SetupCodeSaved() {
  // Mac VIEW:379-383: "I've saved it" on the code page.
  if (SetupPage() == "recovery_code") {
    setup_->CodeSaved();
  }
}

void SyncPane::SetupShowAgain() {
  // Mac VIEW:422-429: Back while the core holds the code.
  if (SetupPage() == "confirm_code" && setup_->Snapshot().can_show_again) {
    setup_->ShowCodeAgain();
  }
}

void SyncPane::SetupConfirm(std::string* code) {
  // Mac VIEW:430-437: Submit on the confirmation page (the
  // client's copy is wiped whether it was taken or not).
  if (SetupPage() == "confirm_code" && !code->empty()) {
    setup_->Confirm(*code);
  }
  WipeSecret(code);
}

void SyncPane::SetupRetry() {
  // Mac VIEW:278-281: Try again on the problem page.
  if (SetupPage() == "problem") {
    setup_->Retry();
  }
}

void SyncPane::SetupCancel() {
  // Mac VIEW:35-47: Cancel on every page but done and cancelled;
  // nor while the replace runs (VIEW:35-37).
  const std::string page = SetupPage();
  if (page.empty() || page == "done" || page == "cancelled" ||
      page == "closed" || page == "replacing") {
    return;
  }
  // A locked keyring holds the work in flight until an unlock,
  // and the flow's Cancel would wait for it: the setup goes now.
  // The same on the waiting page (a read held for the
  // device key); its request stays at the service (Mac FLOW:495-497). And
  // on the start-over waiting and ready pages: the
  // request stays with the core and the service (Mac
  // DOC:723); not on the sign-in page, which waits for no key.
  if ((page == "working" || page == "waiting_for_approval" ||
       page == "start_over_waiting" || page == "start_over_ready") &&
      source_ && source_->Snapshot().key_store_locked) {
    DropSetup();
    Changed();
    return;
  }
  setup_->Cancel();
}

void SyncPane::SetupDone() {
  // Mac VIEW:29-34, PANE:149-156: Done drops the flow.
  const std::string page = SetupPage();
  if (page == "done" || page == "cancelled") {
    DropSetup();
    Changed();
  }
}

namespace {

bool Has(const std::vector<std::string>& ids, const std::string& id) {
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}

}  // namespace

std::optional<SyncSetupSnapshot> SyncPane::PairingPage() const {
  if (!setup_) {
    return std::nullopt;
  }
  SyncSetupSnapshot snapshot = setup_->Snapshot();
  if (snapshot.page != "pairing" || !snapshot.pairing) {
    return std::nullopt;
  }
  return snapshot;
}

void SyncPane::SetupChooseProfile(const std::string& profile,
                                  const std::string& account_profile) {
  // Mac VIEW:639-655: "Register as new" and the row's options; a fixed
  // row's menu is disabled.
  const std::optional<SyncSetupSnapshot> page = PairingPage();
  if (!page || !page->pairing) {
    return;
  }
  const std::vector<SyncPairingProfile>& rows = page->pairing->profiles;
  const auto row = std::find_if(
      rows.begin(), rows.end(),
      [&](const SyncPairingProfile& r) { return r.id == profile; });
  if (row == rows.end() || row->fixed ||
      (!account_profile.empty() && !Has(row->options, account_profile))) {
    return;
  }
  setup_->ChooseProfile(profile, account_profile);
}

void SyncPane::SetupChooseAccountProfile(const std::string& account_profile,
                                         const std::string& choice,
                                         const std::string& adopted_by) {
  // Mac VIEW:657-683: "Not on this Mac", "Add to this Mac" when creatable,
  // and the row's adopters.
  const std::optional<SyncSetupSnapshot> page = PairingPage();
  if (!page || !page->pairing) {
    return;
  }
  const std::vector<SyncPairingAccountRow>& rows = page->pairing->account_rows;
  const auto row = std::find_if(rows.begin(), rows.end(),
                                [&](const SyncPairingAccountRow& r) {
                                  return r.account_profile == account_profile;
                                });
  if (row == rows.end()) {
    return;
  }
  const bool offered = choice == "none" ||
                       (choice == "create" && row->creatable) ||
                       (choice == "adopt" && Has(row->adopters, adopted_by));
  if (offered) {
    setup_->ChooseAccountProfile(account_profile, choice,
                                 choice == "adopt" ? adopted_by : "");
  }
}

void SyncPane::SetupChooseSpace(const std::string& space,
                                const std::string& account_space) {
  // Mac VIEW:730-753: "Add as new" and the row's options.
  const std::optional<SyncSetupSnapshot> page = PairingPage();
  if (!page || !page->pairing) {
    return;
  }
  const std::vector<SyncPairingSpace>& rows = page->pairing->spaces;
  const auto row =
      std::find_if(rows.begin(), rows.end(),
                   [&](const SyncPairingSpace& r) { return r.id == space; });
  if (row == rows.end() ||
      (!account_space.empty() && !Has(row->options, account_space))) {
    return;
  }
  setup_->ChooseSpace(space, account_space);
}

void SyncPane::SetupPairingContinue() {
  // Mac VIEW:591-597: Continue on the Profiles and Spaces steps.
  const std::optional<SyncSetupSnapshot> page = PairingPage();
  if (page && (page->step == "profiles" || page->step == "spaces")) {
    setup_->PairingContinue();
  }
}

void SyncPane::SetupPairingBack() {
  // Mac VIEW:577-582: Back on the Spaces and review steps.
  const std::optional<SyncSetupSnapshot> page = PairingPage();
  if (page && (page->step == "spaces" || page->step == "review")) {
    setup_->PairingBack();
  }
}

void SyncPane::SetupFinish() {
  // Mac VIEW:584-590: Finish on the review, disabled unless the choices
  // are a plan; not while the core evaluates.
  const std::optional<SyncSetupSnapshot> page = PairingPage();
  if (page && page->pairing && page->step == "review" &&
      page->pairing->complete && !page->evaluating) {
    setup_->FinishPairing();
  }
}

void SyncPane::SetupMerge() {
  // Mac FLOW:1011-1014: Merge on the method page.
  if (SetupPage() == "method") {
    setup_->ChooseMerge();
  }
}

void SyncPane::SetupUseAccount() {
  // Mac FLOW:1016-1020: "Use your account's data" on the method page.
  if (SetupPage() == "method") {
    setup_->ChooseAccountData();
  }
}

void SyncPane::SetupBackToMethod() {
  // Mac FLOW:1022-1030: Back on the confirmation and on the refusal.
  const std::string page = SetupPage();
  if (page == "confirm_replace" || page == "replace_refused") {
    setup_->BackToMethod();
  }
}

void SyncPane::SetupReplace() {
  // Mac FLOW:1032-1036, REPL:124-126: Replace on a confirmation whose
  // offer can replace.
  if (!setup_) {
    return;
  }
  const SyncSetupSnapshot snapshot = setup_->Snapshot();
  if (snapshot.page == "confirm_replace" && snapshot.offer &&
      snapshot.offer->replaceable) {
    setup_->ConfirmReplace();
  }
}

void SyncPane::SetupReplaceRetry() {
  // Mac FLOW:1052-1056: Try again on the replace's retry page.
  if (SetupPage() == "replace_retry") {
    setup_->RetryReplace();
  }
}

bool SyncPane::SetupAsksHowToJoin() const {
  // Mac FLOW:556, :563: the pages that offer both ways to join.
  const std::string page = SetupPage();
  return page == "join_method" || page == "approval_denied" ||
         page == "approval_expired";
}

void SyncPane::SetupRequestApproval() {
  // Mac FLOW:560-563 (VIEW:156-160 on the method page, :324-327 "Try
  // again" after a denied or expired request: a new request).
  if (SetupAsksHowToJoin()) {
    setup_->RequestApproval();
  }
}

void SyncPane::SetupChooseCode() {
  // Mac FLOW:554-558 (VIEW:161-165, :328-332).
  if (SetupAsksHowToJoin()) {
    setup_->ChooseRecoveryCode();
  }
}

void SyncPane::SetupUseCode() {
  // Mac FLOW:583-588 (VIEW:314-317): the waiting page's button.
  if (SetupPage() == "waiting_for_approval") {
    setup_->UseRecoveryCode();
  }
}

void SyncPane::SetupJoin(std::string* code) {
  // Mac VIEW:454-461, FLOW:664-667: Submit on the join page (the
  // client's copy is wiped whether it was taken or not).
  if (SetupPage() == "join_code" && !code->empty()) {
    setup_->Join(*code);
  }
  WipeSecret(code);
}

void SyncPane::SetupStartOver() {
  // Mac VIEW:166-169: the third choice only with the start-over context
  // (FLOW:453 offersStartOver), FLOW:699-702.
  if (setup_ && SetupPage() == "join_method" &&
      setup_->Snapshot().offers_start_over) {
    setup_->ShowStartOver();
  }
}

void SyncPane::SetupStartOverBack() {
  // Mac VIEW:88-90 (the explanation's Back), :198-205 (Back on every end
  // but expired, which offers "Start over again"); FLOW:707-712.
  const std::string page = SetupPage();
  if (page == "start_over_explanation" ||
      (page == "start_over_ended" &&
       setup_->Snapshot().start_over_end != "expired")) {
    setup_->LeaveStartOver();
  }
}

void SyncPane::SetupStartOverAgain() {
  // Mac VIEW:198-201, FLOW:715-718.
  if (SetupPage() == "start_over_ended" &&
      setup_->Snapshot().start_over_end == "expired") {
    setup_->StartOverAgain();
  }
}

void SyncPane::SetupStartOverContinue() {
  // Mac VIEW:91-95, FLOW:722-725: the fresh sign-in, then the request.
  if (SetupPage() == "start_over_explanation") {
    setup_->ContinueStartOver();
  }
}

void SyncPane::SetupStartOverSignInCancel() {
  // Mac VIEW:173-178, FLOW:729-734.
  if (SetupPage() == "start_over_signing_in") {
    setup_->CancelStartOverSignIn();
  }
}

void SyncPane::SetupStartOverCancelRequest() {
  // Mac VIEW:179-197 ("Cancel request" on waiting and ready), FLOW:797-815.
  const std::string page = SetupPage();
  if (page == "start_over_waiting" || page == "start_over_ready") {
    setup_->CancelStartOverRequest();
  }
}

void SyncPane::SetupStartOverFinish() {
  // Mac VIEW:186-197 (the ready page's Continue, never the default),
  // FLOW:821-833: the deletion, only from the ready page.
  if (SetupPage() == "start_over_ready") {
    setup_->FinishStartOver();
  }
}

bool SyncPane::SetupOpen() const {
  const std::string page = SetupPage();
  return !page.empty() && page != "closed";
}

std::string SyncPane::SetupPage() const {
  return setup_ ? setup_->Snapshot().page : std::string();
}

void SyncPane::DropSetup() {
  ++setup_generation_;
  StopApprovalPoll();
  // Moved out first: its destruction may tell the pane's source of a change
  // (the devices are read again, Mac PANE:149-156), which reads View().
  std::unique_ptr<SyncSetupSource> setup = std::move(setup_);
  setup.reset();
}

// static
void SyncPane::RunDropSetup(void* context) {
  const std::unique_ptr<SetupDrop> drop(static_cast<SetupDrop*>(context));
  const std::shared_ptr<SyncPane*> self = drop->pane.lock();
  if (!self) {
    return;
  }
  SyncPane* const pane = *self;
  if (pane->setup_generation_ != drop->generation || !pane->setup_) {
    return;  // Another setup by now, or none.
  }
  pane->DropSetup();
  pane->Changed();
}

void SyncPane::FollowApprovalPoll() {
  // Mac FLOW:615-619 (WAITING starts the poll, :641 not a second one),
  // :620-634 (every other answer stops it); the page's `polls`
  // (FLOW:266-272) says which.
  const bool polls = setup_ && setup_->Snapshot().polls;
  if (polls && !approval_polling_) {
    approval_polling_ = true;
    ++approval_generation_;
    PostApprovalTick();
  } else if (!polls && approval_polling_) {
    StopApprovalPoll();
  }
}

void SyncPane::StopApprovalPoll() {
  // Mac FLOW:659-662 (stopApprovalPoll).
  approval_polling_ = false;
  ++approval_generation_;
}

void SyncPane::PostApprovalTick() {
  // Mac FLOW:647-648: sleep first, then read.
  host_->PostTask(&SyncPane::RunApprovalTick,
                  new ApprovalTick{self_, approval_generation_},
                  kApprovalTickMs);
}

// static
void SyncPane::RunApprovalTick(void* context) {
  const std::unique_ptr<ApprovalTick> task(static_cast<ApprovalTick*>(context));
  const std::shared_ptr<SyncPane*> self = task->pane.lock();
  if (!self) {
    return;
  }
  SyncPane* const pane = *self;
  if (pane->approval_generation_ != task->generation || !pane->setup_) {
    return;
  }
  // The kernel decides what a tick reads (setup_flow.h Tick: nothing while
  // a work is in flight).
  pane->setup_->Tick();
  // The answer may have stopped the chain, or the setup may have ended.
  if (pane->approval_generation_ == task->generation && pane->setup_) {
    pane->PostApprovalTick();
  }
}

void SyncPane::SignIn() {
  // The signed-out card's button (DataCoreSyncPaneView.swift:403-413).
  if (Offered() && !actions_->SignedIn()) {
    actions_->RequestSignIn();
  }
}

void SyncPane::KeyRetry() {
  if (Offered() && source_ && source_->Snapshot().key_store_locked) {
    source_->RetryKeyStore();
    CheckKeyStore();
  }
}

bool SyncPane::CleanupAllowed() const {
  // Mac DataCoreSyncPaneView.swift:276 (one at a time); the offer is not
  // checked (:275-277, the core decides); the setup's sheet is
  // window-modal (:474-478): nothing while it shows.
  return Offered() && actions_->SignedIn() && source_ && !SetupOpen() &&
         !source_->Snapshot().cleanup_running;
}

void SyncPane::Cleanup(SyncCleanupAction action) {
  if (CleanupAllowed()) {
    source_->RunCleanup(action);
  }
}

void SyncPane::CleanupRetry() {
  // Mac :288-293: only with a pending work.
  if (CleanupAllowed() && source_->Snapshot().cleanup_pending) {
    source_->RetryPendingCleanup();
  }
}

bool SyncPane::DecisionAllowed(std::string_view request_id) const {
  // Mac DataCoreSyncPaneView.swift:672-674: a row's buttons exist only
  // while it is listed, and are disabled while its decision runs; the
  // setup's sheet is over the pane (:474-478). A running
  // cleanup does not hold them (:601 disables the cleanup row only).
  if (!Offered() || !actions_->SignedIn() || !source_ || SetupOpen()) {
    return false;
  }
  for (const SyncPaneRequest& row : source_->Snapshot().requests) {
    if (row.request_id == request_id) {
      return !row.busy;
    }
  }
  return false;
}

void SyncPane::RequestApprove(std::string_view request_id,
                              std::string_view verification_code) {
  // Mac :193-198: the code the row showed, as the page sent it.
  if (DecisionAllowed(request_id)) {
    source_->Approve(request_id, verification_code);
  }
}

void SyncPane::RequestDeny(std::string_view request_id) {
  // Mac :200-202.
  if (DecisionAllowed(request_id)) {
    source_->Deny(request_id);
  }
}

void SyncPane::NoteStartOver() {
  if (!source_) {
    return;
  }
  const std::optional<SyncPaneStartOver> request =
      source_->Snapshot().start_over;
  if (request) {
    shown_start_over_ = request->join_request_id;
  }
}

bool SyncPane::StartOverAnswerAllowed() const {
  // Mac DataCoreSyncPaneView.swift:232, :239 (not while an answer runs),
  // :699 (the banner's buttons disabled meanwhile); the setup's sheet is
  // over the pane (:474-478).
  return Offered() && actions_->SignedIn() && source_ && !SetupOpen() &&
         !source_->Snapshot().start_over_answering;
}

void SyncPane::StartOverApprove(std::string_view join_request_id,
                                std::string_view verification_code) {
  // Mac :226-235: the request and the code the step showed (`presenting:`),
  // never looked up again; only the request shown last.
  if (StartOverAnswerAllowed() && !join_request_id.empty() &&
      !verification_code.empty() && join_request_id == shown_start_over_) {
    source_->ApproveStartOver(join_request_id, verification_code);
  }
}

void SyncPane::StartOverDecline(std::string_view join_request_id) {
  // Mac :237-241: the request the pane shows now.
  if (!StartOverAnswerAllowed()) {
    return;
  }
  const std::optional<SyncPaneStartOver> request =
      source_->Snapshot().start_over;
  if (request && request->join_request_id == join_request_id) {
    source_->DeclineStartOver();
  }
}

void SyncPane::StartOverAnswerSeen() {
  // Mac :789-805: the alert's buttons exist only with an answer.
  if (Offered() && actions_->SignedIn() && source_ &&
      !source_->Snapshot().start_over_answer.empty()) {
    source_->DismissStartOverAnswer();
  }
}

bool SyncPane::StartOverOpenAccountPage() {
  // Mac :794-798: only the declined answer offers it; the answer goes
  // first.
  if (!Offered() || !actions_->SignedIn() || !source_ ||
      source_->Snapshot().start_over_answer != "declined") {
    return false;
  }
  source_->DismissStartOverAnswer();
  return true;
}

std::optional<SettingsSync> SyncPane::View() const {
  if (!Offered()) {
    return std::nullopt;
  }
  const bool signed_in = actions_->SignedIn();
  SettingsSync view;
  if (source_) {
    view.pane = source_->Snapshot();
  } else {
    // No mount to read (Mac AccountDataCore.swift:331-333: no list without
    // a mount, shown as unavailable); the guest's pane shows no list.
    view.pane.listing = signed_in ? "unavailable" : "loading";
  }
  if (keyring_usable_) {
    view.keyring = *keyring_usable_ ? "usable" : "unusable";
  }
  // The open setup; a closed one is not sent. The code
  // only with its page.
  if (setup_) {
    SyncSetupSnapshot snapshot = setup_->Snapshot();
    if (snapshot.page != "closed") {
      SettingsSyncSetup& setup = view.setup.emplace();
      if (snapshot.page == "recovery_code") {
        setup.recovery_code = std::string(setup_->RecoveryCode());
      }
      setup.snapshot = std::move(snapshot);
    }
  }
  // The cleanup: with a source only.
  if (source_) {
    SettingsSyncCleanup& cleanup = view.cleanup.emplace();
    cleanup.pending = view.pane.cleanup_pending;
    cleanup.running = view.pane.cleanup_running;
    cleanup.message = view.pane.cleanup_message;
    // Mac DataCoreSyncPaneView.swift:578-598: a pending work offers only
    // "Try again".
    if (!cleanup.pending) {
      cleanup.remove_and_reset = OffersRemoveAndReset(view.pane);
      // Mac DataCoreSyncStatus.swift:134.
      cleanup.set_up_again = view.pane.state == "ready";
    }
  }
  // Mac canSetUp (DataCoreSyncPaneView.swift:120-124, :450-460), with a
  // usable keyring only;
  // no setup row while a cleanup is pending (DataCoreSyncPaneView.swift:450).
  if (!signed_in || !view.pane.setup_offered || view.pane.cleanup_pending) {
    view.set_up = "hidden";
  } else if (source_ && keyring_usable_.value_or(false)) {
    view.set_up = "enabled";
  } else {
    view.set_up = "disabled";
  }
  return view;
}

void SyncPane::Changed() {
  if (!quiet_ && changed_) {
    changed_();
  }
}

}  // namespace phi_client
