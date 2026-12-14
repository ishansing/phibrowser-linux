// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/data_core_sync_setup.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "client/store/data_core/sync_host.h"
#include "client/store/sync_setup_source.h"
#include "datacore/codec/host_v1.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/setup_flow.h"

namespace phi_client::data_core {

namespace {

const char* PageWord(sync::SetupPage page) {
  switch (page) {
    case sync::SetupPage::kChecking:
      return "checking";
    case sync::SetupPage::kIntroduction:
      return "introduction";
    case sync::SetupPage::kRecoveryCode:
      return "recovery_code";
    case sync::SetupPage::kConfirmCode:
      return "confirm_code";
    case sync::SetupPage::kJoinMethod:
      return "join_method";
    case sync::SetupPage::kJoinCode:
      return "join_code";
    case sync::SetupPage::kWaitingForApproval:
      return "waiting_for_approval";
    case sync::SetupPage::kApprovalDenied:
      return "approval_denied";
    case sync::SetupPage::kApprovalExpired:
      return "approval_expired";
    case sync::SetupPage::kWorking:
      return "working";
    case sync::SetupPage::kDone:
      return "done";
    case sync::SetupPage::kCancelled:
      return "cancelled";
    case sync::SetupPage::kProblem:
      return "problem";
    // The pairing with choices.
    case sync::SetupPage::kPairing:
      return "pairing";
    // "Use your account's data".
    case sync::SetupPage::kMethod:
      return "method";
    case sync::SetupPage::kConfirmReplace:
      return "confirm_replace";
    case sync::SetupPage::kReplacing:
      return "replacing";
    case sync::SetupPage::kReplaceRetry:
      return "replace_retry";
    case sync::SetupPage::kReplaceRefused:
      return "replace_refused";
    // Starting sync over.
    case sync::SetupPage::kStartOverExplanation:
      return "start_over_explanation";
    case sync::SetupPage::kStartOverSigningIn:
      return "start_over_signing_in";
    case sync::SetupPage::kStartOverWaiting:
      return "start_over_waiting";
    case sync::SetupPage::kStartOverReady:
      return "start_over_ready";
    case sync::SetupPage::kStartOverEnded:
      return "start_over_ended";
    case sync::SetupPage::kClosed:
      return "closed";
  }
  return "working";
}

const char* ProblemWord(sync::SetupProblem problem) {
  switch (problem) {
    case sync::SetupProblem::kNotSignedIn:
      return "not_signed_in";
    case sync::SetupProblem::kUnavailable:
      return "unavailable";
    case sync::SetupProblem::kDeviceKeyMissing:
      return "device_key_missing";
    case sync::SetupProblem::kDeviceKeyChanged:
      return "device_key_changed";
    case sync::SetupProblem::kBusy:
      return "busy";
    case sync::SetupProblem::kTooManyPending:
      return "too_many_pending";
    case sync::SetupProblem::kNotJoinable:
      return "not_joinable";
    case sync::SetupProblem::kProfilesUnavailable:
      return "profiles_unavailable";
    case sync::SetupProblem::kProfileUnresolved:
      return "profile_unresolved";
    // Starting sync over's problems (Mac VIEW:533-540).
    case sync::SetupProblem::kStartOverNotSent:
      return "start_over_not_sent";
    case sync::SetupProblem::kStaleSignIn:
      return "stale_sign_in";
    case sync::SetupProblem::kStartOverNotFinished:
      return "start_over_not_finished";
    case sync::SetupProblem::kStartOverNotCancelled:
      return "start_over_not_cancelled";
    case sync::SetupProblem::kFailed:
      return "failed";
  }
  return "failed";
}

const char* NoteWord(sync::StartOverNote note) {
  switch (note) {
    case sync::StartOverNote::kSignInFailed:
      return "sign_in_failed";
    case sync::StartOverNote::kWrongAccount:
      return "wrong_account";
  }
  return "";
}

const char* EndWord(sync::StartOverEnd end) {
  switch (end) {
    case sync::StartOverEnd::kDevicesActive:
      return "devices_active";
    case sync::StartOverEnd::kBlocked:
      return "blocked";
    case sync::StartOverEnd::kRequestExists:
      return "request_exists";
    case sync::StartOverEnd::kDenied:
      return "denied";
    case sync::StartOverEnd::kExpired:
      return "expired";
  }
  return "denied";
}

const char* StepWord(sync::PairingStep step) {
  switch (step) {
    case sync::PairingStep::kProfiles:
      return "profiles";
    case sync::PairingStep::kSpaces:
      return "spaces";
    case sync::PairingStep::kReview:
      return "review";
  }
  return "profiles";
}

const char* NoteWord(sync::PairingNote note) {
  switch (note) {
    case sync::PairingNote::kIncomplete:
      return "incomplete";
    case sync::PairingNote::kRefused:
      return "refused";
    case sync::PairingNote::kReviewedAgain:
      return "reviewed_again";
    case sync::PairingNote::kProfileNotCreated:
      return "profile_not_created";
  }
  return "";
}

// Null for a field this client does not know (Mac VIEW:801 shows no name; the
// change is left out).
const char* FieldWord(host_v1::PairingSpaceField field) {
  switch (field) {
    case host_v1::PairingSpaceField::kName:
      return "name";
    case host_v1::PairingSpaceField::kIcon:
      return "icon";
    case host_v1::PairingSpaceField::kColor:
      return "color";
    case host_v1::PairingSpaceField::kTheme:
      return "theme";
    case host_v1::PairingSpaceField::kOpacityLight:
      return "opacity_light";
    case host_v1::PairingSpaceField::kOpacityDark:
      return "opacity_dark";
    case host_v1::PairingSpaceField::kUnspecified:
      return nullptr;
  }
  return nullptr;
}

// Mac VIEW:805-814: a value the core left out shows as the default.
SyncPairingValue ValueOf(
    const std::optional<host_v1::PairingSpaceValue>& value) {
  SyncPairingValue result;
  if (!value) {
    return result;
  }
  switch (value->kind.index()) {
    case host_v1::PairingSpaceValue::kText:
      result.kind = "text";
      result.text = std::get<host_v1::PairingSpaceValue::kText>(value->kind);
      break;
    case host_v1::PairingSpaceValue::kIcon:
      result.kind = "icon";
      result.text = std::get<host_v1::PairingSpaceValue::kIcon>(value->kind);
      break;
    case host_v1::PairingSpaceValue::kPercent:
      result.kind = "percent";
      result.percent =
          std::get<host_v1::PairingSpaceValue::kPercent>(value->kind);
      break;
    default:
      break;
  }
  return result;
}

template <typename Row>
const Row* RowOf(const std::vector<Row>& rows,
                 const std::string Row::* key,
                 const std::string& id) {
  const auto found = std::find_if(
      rows.begin(), rows.end(), [&](const Row& row) { return row.*key == id; });
  return found == rows.end() ? nullptr : &*found;
}

// The refusal's wire word.
const char* RefusalWord(sync::ReplaceRefusal refusal) {
  switch (refusal) {
    case sync::ReplaceRefusal::kNotCurrent:
      return "not_current";
    case sync::ReplaceRefusal::kImporting:
      return "importing";
    case sync::ReplaceRefusal::kAgentRunning:
      return "agent_running";
    case sync::ReplaceRefusal::kDefaultSpace:
      return "default_space";
    case sync::ReplaceRefusal::kWindowsStayed:
      return "windows_stayed";
    case sync::ReplaceRefusal::kUnknown:
      return "unknown";
    case sync::ReplaceRefusal::kHistory:
      return "history";
    case sync::ReplaceRefusal::kPendingWork:
      return "pending_work";
    case sync::ReplaceRefusal::kImportedData:
      return "imported_data";
    case sync::ReplaceRefusal::kProfileNotDeletable:
      return "profile_not_deletable";
  }
  return "unknown";
}

// The offer's counts as the confirmation shows them (Mac VIEW:855-865).
SyncReplaceOffer OfferOf(const sync::ReplaceOffer& offer) {
  SyncReplaceOffer out;
  out.replaceable = offer.replaceable();
  if (offer.plan.device) {
    const host_v1::ReplaceDeviceCounts& device = *offer.plan.device;
    out.device_profiles = device.profiles;
    out.device_spaces = device.spaces;
    out.device_bookmarks = device.bookmarks;
    out.device_pins = device.pins;
    out.device_rules = device.rules;
  }
  if (offer.plan.account) {
    const host_v1::ReplaceAccountCounts& account = *offer.plan.account;
    out.account_profiles = account.profiles;
    out.account_spaces = account.spaces;
    if (account.items) {
      out.account_items = SyncReplaceOffer::Items{
          account.items->bookmarks, account.items->pins, account.items->rules};
    }
  }
  out.removed_profiles = offer.removed_names;
  return out;
}

// The rows the pairing pages show (Mac VIEW:555-786): the view's rows with
// the draft's choices and the last evaluation's options. Without an
// evaluation (CHOICES_REFUSED at the first one) the rows offer nothing but
// "Register as new" and "Add as new", no account row, nothing overwritten,
// and are not complete (VIEW:641-653, :657, :732, :760, :777, :590).
SyncPairingRows RowsOf(const sync::PairingDraft& draft) {
  const host_v1::PairingView& view = draft.view;
  const host_v1::PairingOptions* const options =
      draft.options ? &*draft.options : nullptr;
  SyncPairingRows rows;
  rows.skipped = view.skipped_entities;
  for (const host_v1::PairingLocalProfile& profile : view.profiles) {
    SyncPairingProfile row;
    row.id = profile.id;
    row.name = profile.name;
    const host_v1::PairingProfileOptions* const offered =
        options ? RowOf(options->profiles,
                        &host_v1::PairingProfileOptions::profile, profile.id)
                : nullptr;
    row.fixed = profile.fixed || (offered && offered->fixed);
    if (offered) {
      row.options = offered->options;
    }
    const auto chosen = draft.profiles.find(profile.id);
    if (chosen != draft.profiles.end()) {
      row.selection = chosen->second.account_profile;
      row.register_new = chosen->second.register_new;
    }
    rows.profiles.push_back(std::move(row));
  }
  for (const host_v1::PairingAccountProfile& profile : view.account_profiles) {
    rows.account_profiles.push_back({profile.id, profile.name});
  }
  for (const host_v1::PairingLocalSpace& space : view.spaces) {
    SyncPairingSpace row;
    row.id = space.id;
    row.name = space.name;
    const host_v1::PairingSpaceOptions* const offered =
        options ? RowOf(options->spaces, &host_v1::PairingSpaceOptions::space,
                        space.id)
                : nullptr;
    if (offered) {
      row.options = offered->options;
    }
    const auto chosen = draft.spaces.find(space.id);
    if (chosen != draft.spaces.end()) {
      row.account_space = chosen->second.account_space;
      row.add_as_new = chosen->second.add_as_new;
    }
    rows.spaces.push_back(std::move(row));
  }
  for (const host_v1::PairingAccountSpace& space : view.account_spaces) {
    rows.account_spaces.push_back({space.id, space.name});
  }
  if (!options) {
    return rows;
  }
  for (const host_v1::PairingAccountProfileOptions& offered :
       options->account_profiles) {
    SyncPairingAccountRow row;
    row.account_profile = offered.account_profile;
    row.creatable = offered.creatable;
    row.adopters = offered.adopters;
    const auto chosen = draft.account_profiles.find(offered.account_profile);
    if (chosen != draft.account_profiles.end()) {
      if (chosen->second.create) {
        row.choice = "create";
      } else {
        row.choice = "adopt";
        row.adopted_by = chosen->second.adopted_by;
      }
    }
    rows.account_rows.push_back(std::move(row));
  }
  for (const host_v1::PairingSpaceOverwrite& overwrite : options->overwrites) {
    SyncPairingOverwrite row;
    row.space = overwrite.space;
    row.name = overwrite.name;
    for (const host_v1::PairingSpaceChange& change : overwrite.changes) {
      if (const char* field = FieldWord(change.field)) {
        row.changes.push_back(
            {field, ValueOf(change.local), ValueOf(change.account)});
      }
    }
    rows.overwrites.push_back(std::move(row));
  }
  rows.unassigned_account_spaces = options->unassigned_account_spaces.size();
  rows.complete = options->complete;
  return rows;
}

class DataCoreSyncSetup final : public SyncSetupSource {
 public:
  explicit DataCoreSyncSetup(std::unique_ptr<SyncSetupHandle> handle)
      : handle_(std::move(handle)) {
    // The owner's callbacks may destroy this source, and with it the handle
    // that calls: both are allowed (sync_host.h); nothing is touched after.
    handle_->SetOnChange([this] {
      const std::function<void()> changed = changed_;
      if (changed) {
        changed();
      }
    });
    handle_->SetOnEnded([this] {
      const std::function<void()> ended = ended_;
      if (ended) {
        ended();
      }
    });
  }
  DataCoreSyncSetup(const DataCoreSyncSetup&) = delete;
  DataCoreSyncSetup& operator=(const DataCoreSyncSetup&) = delete;
  ~DataCoreSyncSetup() override = default;

  SyncSetupSnapshot Snapshot() const override {
    return MakeSyncSetupSnapshot(handle_->view());
  }
  std::string_view RecoveryCode() const override {
    return handle_->recovery_code();
  }
  void Start() override { handle_->Start(); }
  void Begin() override { handle_->Begin(); }
  void CodeSaved() override { handle_->CodeSaved(); }
  void ShowCodeAgain() override { handle_->ShowCodeAgain(); }
  void Confirm(std::string_view code) override { handle_->Confirm(code); }
  void Retry() override { handle_->Retry(); }
  void Cancel() override { handle_->Cancel(); }
  void ChooseRecoveryCode() override { handle_->ChooseRecoveryCode(); }
  void RequestApproval() override { handle_->RequestApproval(); }
  void UseRecoveryCode() override { handle_->UseRecoveryCode(); }
  void Join(std::string_view code) override { handle_->Join(code); }
  void Tick() override { handle_->Tick(); }
  void ChooseProfile(const std::string& local,
                     const std::string& account_profile) override {
    handle_->ChooseProfile(
        local, account_profile.empty()
                   ? sync::ProfileTarget::RegisterNew()
                   : sync::ProfileTarget::AccountProfile(account_profile));
  }
  void ChooseAccountProfile(const std::string& account,
                            std::string_view choice,
                            const std::string& adopted_by) override {
    if (choice == "none") {
      handle_->ChooseAccountProfile(account, std::nullopt);
    } else if (choice == "create") {
      handle_->ChooseAccountProfile(account,
                                    sync::AccountProfileTarget::Create());
    } else if (choice == "adopt") {
      handle_->ChooseAccountProfile(
          account, sync::AccountProfileTarget::AdoptedBy(adopted_by));
    }
  }
  void ChooseSpace(const std::string& local,
                   const std::string& account_space) override {
    handle_->ChooseSpace(local,
                         account_space.empty()
                             ? sync::SpaceTarget::AddAsNew()
                             : sync::SpaceTarget::AccountSpace(account_space));
  }
  void PairingContinue() override { handle_->PairingContinue(); }
  void PairingBack() override { handle_->PairingBack(); }
  void FinishPairing() override { handle_->FinishPairing(); }
  void ChooseMerge() override { handle_->ChooseMerge(); }
  void ChooseAccountData() override { handle_->ChooseAccountData(); }
  void BackToMethod() override { handle_->BackToMethod(); }
  void ConfirmReplace() override { handle_->ConfirmReplace(); }
  void RetryReplace() override { handle_->RetryReplace(); }
  void ShowStartOver() override { handle_->ShowStartOver(); }
  void LeaveStartOver() override { handle_->LeaveStartOver(); }
  void StartOverAgain() override { handle_->StartOverAgain(); }
  void ContinueStartOver() override { handle_->ContinueStartOver(); }
  void CancelStartOverSignIn() override { handle_->CancelStartOverSignIn(); }
  void CancelStartOverRequest() override { handle_->CancelStartOverRequest(); }
  void FinishStartOver() override { handle_->FinishStartOver(); }
  void SetListener(std::function<void()> changed) override {
    changed_ = std::move(changed);
  }
  void SetEnded(std::function<void()> ended) override {
    ended_ = std::move(ended);
  }

 private:
  // Declared before the handle, so destroyed after it.
  std::function<void()> changed_;
  std::function<void()> ended_;
  std::unique_ptr<SyncSetupHandle> handle_;
};

}  // namespace

SyncSetupSnapshot MakeSyncSetupSnapshot(const sync::SetupView& view) {
  SyncSetupSnapshot snapshot;
  snapshot.page = PageWord(view.page);
  snapshot.wrong_code = view.wrong_code;
  snapshot.can_show_again = view.can_show_again;
  // The flow's problem and device_stays hold their defaults off their pages;
  // only their pages carry them.
  if (view.page == sync::SetupPage::kProblem) {
    snapshot.problem = ProblemWord(view.problem);
  }
  snapshot.device_stays =
      view.page == sync::SetupPage::kCancelled && view.device_stays;
  // The code and the expiry with the waiting page only; the code also with the
  // start-over waiting and ready pages.
  if (view.page == sync::SetupPage::kWaitingForApproval) {
    snapshot.verification_code = view.verification_code;
    snapshot.expires_ms = view.expires_ms;
  }
  if (view.page == sync::SetupPage::kStartOverWaiting ||
      view.page == sync::SetupPage::kStartOverReady) {
    snapshot.verification_code = view.verification_code;
  }
  // Each start-over member with its page only.
  snapshot.offers_start_over =
      view.page == sync::SetupPage::kJoinMethod && view.offers_start_over;
  if (view.page == sync::SetupPage::kStartOverExplanation &&
      view.start_over_note) {
    snapshot.start_over_note = NoteWord(*view.start_over_note);
  }
  if (view.page == sync::SetupPage::kStartOverWaiting) {
    snapshot.execute_after_ms = view.execute_after_ms;
  }
  if (view.page == sync::SetupPage::kStartOverEnded) {
    snapshot.start_over_end = EndWord(view.start_over_end);
    switch (view.start_over_end) {
      case sync::StartOverEnd::kDevicesActive:
      case sync::StartOverEnd::kBlocked:
        snapshot.last_active_ms = view.last_active_ms;
        break;
      case sync::StartOverEnd::kRequestExists:
        snapshot.execute_after_ms = view.execute_after_ms;
        break;
      case sync::StartOverEnd::kDenied:
      case sync::StartOverEnd::kExpired:
        break;
    }
  }
  // Mac FLOW:266-272: whether the page reads its request at every Tick.
  snapshot.polls = view.polls;
  // The step, the note, the evaluation and the rows with the pairing page only.
  if (view.page == sync::SetupPage::kPairing) {
    snapshot.step = StepWord(view.step);
    if (view.note) {
      snapshot.note = NoteWord(*view.note);
    }
    snapshot.evaluating = view.evaluating;
    if (view.pairing) {
      snapshot.pairing = RowsOf(*view.pairing);
    }
  }
  // The offer with the method and the confirmation, the plan's change with the
  // confirmation, the refusal with its page.
  if ((view.page == sync::SetupPage::kMethod ||
       view.page == sync::SetupPage::kConfirmReplace) &&
      view.offer) {
    snapshot.offer = OfferOf(*view.offer);
  }
  snapshot.plan_changed =
      view.page == sync::SetupPage::kConfirmReplace && view.plan_changed;
  if (view.page == sync::SetupPage::kReplaceRefused) {
    snapshot.refusal = RefusalWord(view.refusal);
  }
  return snapshot;
}

std::unique_ptr<SyncSetupSource> MakeDataCoreSyncSetup(
    std::unique_ptr<SyncSetupHandle> handle) {
  if (!handle) {
    return nullptr;
  }
  return std::make_unique<DataCoreSyncSetup>(std::move(handle));
}

}  // namespace phi_client::data_core
