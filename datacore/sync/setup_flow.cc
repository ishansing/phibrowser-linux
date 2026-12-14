// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/setup_flow.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/replace_work.h"

namespace phi_datacore::sync {

namespace {

using Completed = host_v1::Completed;
using Submission = host_v1::Submission;

// FLOW:1279: at most three evaluations follow the first.
constexpr int kMaxEvaluationsAgain = 3;

// FLOW:242 prints the step and the note by their Swift case names.
const char* PairingStepName(PairingStep step) {
  switch (step) {
    case PairingStep::kProfiles:
      return "profiles";
    case PairingStep::kSpaces:
      return "spaces";
    case PairingStep::kReview:
      return "review";
  }
  return "";
}

const char* StartOverNoteName(StartOverNote note) {
  switch (note) {
    case StartOverNote::kSignInFailed:
      return "signInFailed";
    case StartOverNote::kWrongAccount:
      return "wrongAccount";
  }
  return "";
}

// FLOW:251 prints the problem by its Swift case name (DataCoreSetupProblem,
// FLOW:103-138, has no payloads).
const char* ProblemName(SetupProblem problem) {
  switch (problem) {
    case SetupProblem::kNotSignedIn:
      return "notSignedIn";
    case SetupProblem::kUnavailable:
      return "unavailable";
    case SetupProblem::kDeviceKeyMissing:
      return "deviceKeyMissing";
    case SetupProblem::kDeviceKeyChanged:
      return "deviceKeyChanged";
    case SetupProblem::kBusy:
      return "busy";
    case SetupProblem::kTooManyPending:
      return "tooManyPending";
    case SetupProblem::kNotJoinable:
      return "notJoinable";
    case SetupProblem::kStartOverNotSent:
      return "startOverNotSent";
    case SetupProblem::kStaleSignIn:
      return "staleSignIn";
    case SetupProblem::kStartOverNotFinished:
      return "startOverNotFinished";
    case SetupProblem::kStartOverNotCancelled:
      return "startOverNotCancelled";
    case SetupProblem::kProfilesUnavailable:
      return "profilesUnavailable";
    case SetupProblem::kProfileUnresolved:
      return "profileUnresolved";
    case SetupProblem::kFailed:
      return "failed";
  }
  return "";
}

// FLOW:247-256: the end's name only, no date.
const char* StartOverEndName(StartOverEnd end) {
  switch (end) {
    case StartOverEnd::kDevicesActive:
      return "devicesActive";
    case StartOverEnd::kBlocked:
      return "blocked";
    case StartOverEnd::kRequestExists:
      return "requestExists";
    case StartOverEnd::kDenied:
      return "denied";
    case StartOverEnd::kExpired:
      return "expired";
  }
  return "";
}

const char* NoteName(PairingNote note) {
  switch (note) {
    case PairingNote::kIncomplete:
      return "incomplete";
    case PairingNote::kRefused:
      return "refused";
    case PairingNote::kReviewedAgain:
      return "reviewedAgain";
    case PairingNote::kProfileNotCreated:
      return "profileNotCreated";
  }
  return "";
}

// FLOW:247 prints the refusal by its Swift case name (REPL:176-200).
const char* RefusalName(ReplaceRefusal refusal) {
  switch (refusal) {
    case ReplaceRefusal::kNotCurrent:
      return "notCurrent";
    case ReplaceRefusal::kImporting:
      return "importing";
    case ReplaceRefusal::kAgentRunning:
      return "agentRunning";
    case ReplaceRefusal::kDefaultSpace:
      return "defaultSpace";
    case ReplaceRefusal::kWindowsStayed:
      return "windowsStayed";
    case ReplaceRefusal::kUnknown:
      return "unknown";
    case ReplaceRefusal::kHistory:
      return "history";
    case ReplaceRefusal::kPendingWork:
      return "pendingWork";
    case ReplaceRefusal::kImportedData:
      return "importedData";
    case ReplaceRefusal::kProfileNotDeletable:
      return "profileNotDeletable";
  }
  return "";
}

// The page's name for the log, as Mac's logName (FLOW:224-253) without the
// payloads that carry a code.
std::string PageName(const SetupView& view) {
  switch (view.page) {
    case SetupPage::kChecking:
      return "checking";
    case SetupPage::kIntroduction:
      return "introduction";
    case SetupPage::kRecoveryCode:
      return "recoveryCode";
    case SetupPage::kConfirmCode:
      return view.wrong_code ? "confirmCode(wrong)" : "confirmCode";
    case SetupPage::kJoinMethod:
      return "joinMethod";
    case SetupPage::kJoinCode:
      return view.wrong_code ? "joinCode(wrong)" : "joinCode";
    case SetupPage::kWaitingForApproval:
      return "waitingForApproval";
    case SetupPage::kApprovalDenied:
      return "approvalDenied";
    case SetupPage::kApprovalExpired:
      return "approvalExpired";
    case SetupPage::kWorking:
      return "working";
    case SetupPage::kDone:
      return "done";
    case SetupPage::kCancelled:
      return view.device_stays ? "cancelled(deviceStays: true)"
                               : "cancelled(deviceStays: false)";
    case SetupPage::kProblem:
      return std::string("problem(") + ProblemName(view.problem) + ")";
    case SetupPage::kPairing:
      return std::string("pairing(") + PairingStepName(view.step) + ", " +
             (view.note ? NoteName(*view.note) : "-") + ")";
    case SetupPage::kStartOverExplanation:
      return view.start_over_note
                 ? std::string("startOverExplanation(") +
                       StartOverNoteName(*view.start_over_note) + ")"
                 : "startOverExplanation";
    case SetupPage::kStartOverSigningIn:
      return "startOverSigningIn";
    case SetupPage::kStartOverWaiting:
      return "startOverWaiting";
    case SetupPage::kStartOverReady:
      return "startOverReady";
    case SetupPage::kStartOverEnded:
      return std::string("startOverEnded(") +
             StartOverEndName(view.start_over_end) + ")";
    case SetupPage::kMethod:
      return "method";
    case SetupPage::kConfirmReplace:
      return view.plan_changed ? "confirmReplace(planChanged)"
                               : "confirmReplace";
    case SetupPage::kReplacing:
      return "replacing";
    case SetupPage::kReplaceRetry:
      return "replaceRetry";
    case SetupPage::kReplaceRefused:
      return std::string("replaceRefused(") + RefusalName(view.refusal) + ")";
    case SetupPage::kClosed:
      return "closed";
  }
  return "";
}

// Overwrites |text|, then empties it. The volatile writes are not left out
// as dead stores.
void Wipe(std::string& text) {
  volatile char* bytes = text.data();
  for (size_t i = 0; i < text.size(); ++i) {
    bytes[i] = '\0';
  }
  text.clear();
}

}  // namespace

SetupFlow::SetupFlow(std::string store,
                     std::string device_name,
                     std::string platform,
                     Submit submit,
                     SubmitSecret submit_secret,
                     TakeSecret take_secret,
                     Paired paired,
                     Log log,
                     std::string new_profile_name,
                     std::optional<StartOverContext> start_over,
                     std::optional<ReplaceContext> replace)
    : store_(std::move(store)),
      device_name_(std::move(device_name)),
      platform_(std::move(platform)),
      submit_(std::move(submit)),
      submit_secret_(std::move(submit_secret)),
      take_secret_(std::move(take_secret)),
      paired_(std::move(paired)),
      log_(std::move(log)),
      new_profile_name_(std::move(new_profile_name)),
      start_over_(std::move(start_over)),
      replace_(std::move(replace)) {}

SetupFlow::~SetupFlow() {
  WipeCode();
  if (destroyed_) {
    *destroyed_ = true;
  }
}

void SetupFlow::SetListener(Listener listener) {
  listener_ = std::move(listener);
}

// --- Inputs ---

void SetupFlow::Start() {
  if (started_) {
    return;
  }
  started_ = true;
  DoStart();
  Deliver();
}

void SetupFlow::Begin() {
  // FLOW:510; offered on the introduction only (VIEW:123-133).
  if (Waiting() || view_.page != SetupPage::kIntroduction) {
    return;
  }
  CreateKeys();
  Deliver();
}

void SetupFlow::CodeSaved() {
  // FLOW:513-516.
  if (Waiting() || view_.page != SetupPage::kRecoveryCode) {
    return;
  }
  SetupView next;
  next.page = SetupPage::kConfirmCode;
  next.can_show_again = code_waits_in_core_;
  Show(std::move(next));
  Deliver();
}

void SetupFlow::ShowCodeAgain() {
  // FLOW:519-522.
  if (Waiting() || view_.page != SetupPage::kConfirmCode ||
      !view_.can_show_again) {
    return;
  }
  CreateKeys();
  Deliver();
}

void SetupFlow::Confirm(std::string_view code) {
  // FLOW:525-529: the code travels through the secret call only.
  if (Waiting() || view_.page != SetupPage::kConfirmCode) {
    return;
  }
  confirm_can_show_again_ = view_.can_show_again;
  ShowPage(SetupPage::kWorking);
  Submission submission;
  submission.work.emplace<Submission::kConfirmRecovery>().store = store_;
  SendSecret(Step::kConfirmRecovery, submission, code);
  Deliver();
}

namespace {

// The pages from which the user chooses how this device joins
// (FLOW:556, :563).
bool ChoosesJoin(SetupPage page) {
  return page == SetupPage::kJoinMethod || page == SetupPage::kApprovalDenied ||
         page == SetupPage::kApprovalExpired;
}

}  // namespace

void SetupFlow::ChooseRecoveryCode() {
  // FLOW:555-558: nothing is sent.
  if (Waiting() || !ChoosesJoin(view_.page)) {
    return;
  }
  ShowPage(SetupPage::kJoinCode);
  Deliver();
}

void SetupFlow::RequestApproval() {
  // FLOW:562-570.
  if (Waiting() || !ChoosesJoin(view_.page)) {
    return;
  }
  ShowPage(SetupPage::kWorking);
  Submission submission;
  host_v1::JoinByApproval& work =
      submission.work.emplace<Submission::kJoinByApproval>();
  work.store = store_;
  work.name = device_name_;
  work.platform = platform_;
  Send(Step::kJoinByApproval, submission);
  Deliver();
}

void SetupFlow::Tick() {
  // FLOW:573-581, :640-657: one read while the waiting page shows, never
  // beside another work; the page does not change before the answer.
  if (Waiting() || !view_.polls) {
    return;
  }
  if (view_.page == SetupPage::kStartOverWaiting) {
    ReadStartOver();  // FLOW:650-651.
  } else {
    CheckApproval();
  }
  Deliver();
}

void SetupFlow::UseRecoveryCode() {
  // FLOW:585-588.
  if (view_.page != SetupPage::kWaitingForApproval) {
    return;
  }
  if (in_flight_) {
    // A read runs: the press waits for its answer (this port's choice; Mac
    // withdraws beside the read).
    use_code_pending_ = in_flight_->step == Step::kCheckApproval;
    return;
  }
  Withdraw();
  Deliver();
}

void SetupFlow::Join(std::string_view code) {
  // FLOW:666-670: the code travels through the secret call only.
  if (Waiting() || view_.page != SetupPage::kJoinCode) {
    return;
  }
  ShowPage(SetupPage::kWorking);
  Submission submission;
  host_v1::JoinWithRecovery& work =
      submission.work.emplace<Submission::kJoinWithRecovery>();
  work.store = store_;
  work.name = device_name_;
  work.platform = platform_;
  SendSecret(Step::kJoinWithRecovery, submission, code);
  Deliver();
}

void SetupFlow::Retry() {
  // FLOW:692, offered on the problem page only (VIEW:274-282).
  if (Waiting() || view_.page != SetupPage::kProblem) {
    return;
  }
  DoStart();
  Deliver();
}

void SetupFlow::Cancel() {
  // Offered on every page but done and cancelled (VIEW:29-48), and not
  // while the replace runs (VIEW:35).
  if (view_.page == SetupPage::kDone || view_.page == SetupPage::kCancelled ||
      view_.page == SetupPage::kClosed || view_.page == SetupPage::kReplacing) {
    return;
  }
  if (Waiting()) {
    // A work runs: the cancel waits for its answer (this port's choice; Mac
    // runs it beside the awaited step). A cancel that runs already is not asked
    // again.
    if (!in_flight_ || !IsCancelStep(in_flight_->step)) {
      cancel_pending_ = true;
    }
    return;
  }
  if (start_over_ && view_.page == SetupPage::kStartOverSigningIn) {
    // FLOW:976-979: a sign-in that still waits ends with the setup.
    ++sign_in_attempt_;
    CallOut(start_over_->cancel_sign_in);
  }
  BeginCancel();
  Deliver();
}

void SetupFlow::ChooseProfile(const std::string& local, ProfileTarget target) {
  // FLOW:894-898.
  if (!draft_ || !CanChoose()) {
    return;
  }
  draft_->profiles[local] = std::move(target);
  Chose(*draft_);
  Deliver();
}

void SetupFlow::ChooseAccountProfile(
    const std::string& account,
    std::optional<AccountProfileTarget> target) {
  // FLOW:900-904: nil removes the row.
  if (!draft_ || !CanChoose()) {
    return;
  }
  if (target) {
    draft_->account_profiles[account] = std::move(*target);
  } else {
    draft_->account_profiles.erase(account);
  }
  Chose(*draft_);
  Deliver();
}

void SetupFlow::ChooseSpace(const std::string& local, SpaceTarget target) {
  // FLOW:906-910.
  if (!draft_ || !CanChoose()) {
    return;
  }
  draft_->spaces[local] = std::move(target);
  Chose(*draft_);
  Deliver();
}

void SetupFlow::PairingContinue() {
  // FLOW:914-921; while an evaluation runs nothing but a choice acts.
  if (!draft_ || !CanTurnPage()) {
    return;
  }
  switch (view_.step) {
    case PairingStep::kProfiles:
      ShowPairing(draft_->view.spaces.empty() ? PairingStep::kReview
                                              : PairingStep::kSpaces,
                  std::nullopt);
      break;
    case PairingStep::kSpaces:
      ShowPairing(PairingStep::kReview, std::nullopt);
      break;
    case PairingStep::kReview:
      return;
  }
  Deliver();
}

void SetupFlow::PairingBack() {
  // FLOW:923-930.
  if (!draft_ || !CanTurnPage()) {
    return;
  }
  switch (view_.step) {
    case PairingStep::kProfiles:
      return;
    case PairingStep::kSpaces:
      ShowPairing(PairingStep::kProfiles, std::nullopt);
      break;
    case PairingStep::kReview:
      ShowPairing(draft_->view.spaces.empty() ? PairingStep::kProfiles
                                              : PairingStep::kSpaces,
                  std::nullopt);
      break;
  }
  Deliver();
}

void SetupFlow::FinishPairing() {
  // FLOW:933-937. Mac's page offers Finish on the review only (VIEW:585-592);
  // not while an evaluation runs.
  if (!draft_ || !CanTurnPage() || view_.step != PairingStep::kReview) {
    return;
  }
  ConfirmChoices();
  Deliver();
}

void SetupFlow::ConfirmChoices() {
  // FLOW:933-937.
  if (!draft_) {
    return;  // The callers checked; nothing to confirm.
  }
  ShowPage(SetupPage::kWorking);
  Submission submission;
  host_v1::ConfirmPairing& work =
      submission.work.emplace<Submission::kConfirmPairing>();
  work.store = store_;
  work.choices = draft_->Choices(new_profile_name_);
  Send(Step::kConfirmPairingWithChoices, submission);
}

void SetupFlow::ChooseMerge() {
  // FLOW:1011-1014: the pairing pages of the review.
  if (Waiting() || view_.page != SetupPage::kMethod || !method_view_) {
    return;
  }
  Evaluate(PairingDraft(*method_view_), PairingStep::kProfiles, std::nullopt);
  Deliver();
}

void SetupFlow::ChooseAccountData() {
  // FLOW:1017-1020.
  if (Waiting() || view_.page != SetupPage::kMethod || !view_.offer) {
    return;
  }
  SetupView next;
  next.page = SetupPage::kConfirmReplace;
  next.offer = view_.offer;
  Show(std::move(next));
  Deliver();
}

void SetupFlow::BackToMethod() {
  // FLOW:1023-1030.
  if (Waiting()) {
    return;
  }
  if (view_.page == SetupPage::kConfirmReplace) {
    SetupView next;
    next.page = SetupPage::kMethod;
    next.offer = view_.offer;
    Show(std::move(next));
  } else if (view_.page == SetupPage::kReplaceRefused) {
    if (offer_ && method_view_) {
      SetupView next;
      next.page = SetupPage::kMethod;
      next.offer = offer_;
      Show(std::move(next));
    } else {
      // Mac's start(): the body, not Start(), which acts once per flow.
      DoStart();
    }
  } else {
    return;
  }
  Deliver();
}

void SetupFlow::ConfirmReplace() {
  // FLOW:1035-1050: the duties, then the record, then the work.
  if (!replace_ || Waiting() || view_.page != SetupPage::kConfirmReplace ||
      !view_.offer || !view_.offer->replaceable()) {
    return;
  }
  const std::vector<std::string> profiles = view_.offer->plan.removed_profiles;
  // FLOW:1037: the page shows "replacing" before the duties run; the
  // listener may end the setup.
  ShowPage(SetupPage::kReplacing);
  bool destroyed = false;
  bool* const outer = destroyed_;
  destroyed_ = &destroyed;
  Deliver();
  if (destroyed) {
    if (outer) {
      *outer = true;
    }
    return;
  }
  destroyed_ = outer;
  std::optional<ReplaceRefusal> refusal;
  if (!CallDuties(profiles, refusal)) {
    return;  // The flow is gone.
  }
  if (refusal) {
    SetupView next;
    next.page = SetupPage::kReplaceRefused;
    next.refusal = *refusal;
    Show(std::move(next));
    Deliver();
    return;
  }
  ReplaceRecord record;
  record.operation =
      replace_->new_operation ? replace_->new_operation() : std::string();
  record.profiles = profiles;
  if (record.operation.size() != 16) {
    log_("[setup] the replace has no operation");
    ShowProblem(SetupProblem::kFailed);
    Deliver();
    return;
  }
  replace_record_ = record;
  AskRecord(RecordWait::kWriteBeforeSend, [this, &record] {
    if (replace_->write_record) {
      replace_->write_record(record);
    }
  });
  Deliver();
}

void SetupFlow::RetryReplace() {
  // FLOW:1053-1056: Mac's start() (its body: Start() acts once per flow);
  // the record's work goes again.
  if (Waiting() || view_.page != SetupPage::kReplaceRetry) {
    return;
  }
  DoStart();
  Deliver();
}

void SetupFlow::OnReplaceRecordRead(const ReplaceRecordRead& read) {
  if (record_wait_ != RecordWait::kStartRead) {
    return;
  }
  record_wait_ = RecordWait::kNone;
  if (cancel_pending_) {
    // The cancel that waited acts now.
    cancel_pending_ = false;
    BeginCancel();
  } else if (!read.readable) {
    // FLOW:469-472: the kind only.
    log_("[setup] the replace record cannot be read");
    ShowProblem(SetupProblem::kFailed);
  } else if (read.record && !read.record->replaced) {
    // FLOW:474: the work again, without the duties.
    SendReplace(*read.record);
  } else {
    // FLOW:475.
    if (read.record) {
      replaced_ = true;
    }
    TakeStage(start_state_);
  }
  Deliver();
}

void SetupFlow::OnReplaceRecordChanged(bool done) {
  const RecordWait wait = record_wait_;
  if (wait == RecordWait::kNone || wait == RecordWait::kStartRead) {
    return;
  }
  record_wait_ = RecordWait::kNone;
  switch (wait) {
    case RecordWait::kWriteBeforeSend:
      if (!done) {
        // FLOW:1044-1047: nothing is sent.
        log_("[setup] the replace record cannot be written");
        ShowProblem(SetupProblem::kFailed);
      } else {
        SendReplace(replace_record_);
      }
      break;
    case RecordWait::kAfterReplacement:
      if (!done) {
        // REPL:81, :86 throw inside send: FLOW:1082-1084, fail(error).
        log_("[setup] the replace record cannot be changed");
        ShowProblem(SetupProblem::kFailed);
      } else {
        ActOnReplacement(replacement_);
      }
      break;
    case RecordWait::kRemoveAtPaired:
      // FLOW:1306-1310: a failed removal is logged only.
      if (!done) {
        log_("[setup] the replace record cannot be removed");
      }
      cancel_pending_ = false;
      Done();
      break;
    case RecordWait::kNone:
    case RecordWait::kStartRead:
      break;
  }
  Deliver();
}

void SetupFlow::ShowStartOver() {
  // FLOW:699-702: nothing is sent.
  if (!start_over_ || Waiting() || view_.page != SetupPage::kJoinMethod) {
    return;
  }
  ShowPage(SetupPage::kStartOverExplanation);
  Deliver();
}

void SetupFlow::LeaveStartOver() {
  // FLOW:707-712: a request whose answer is not known stays with the core.
  if (Waiting() || (view_.page != SetupPage::kStartOverExplanation &&
                    view_.page != SetupPage::kStartOverEnded)) {
    return;
  }
  ShowPage(SetupPage::kJoinMethod);
  Deliver();
}

void SetupFlow::StartOverAgain() {
  // FLOW:715-718.
  if (Waiting() || view_.page != SetupPage::kStartOverEnded ||
      view_.start_over_end != StartOverEnd::kExpired) {
    return;
  }
  ShowPage(SetupPage::kStartOverExplanation);
  Deliver();
}

void SetupFlow::ContinueStartOver() {
  // FLOW:722-725.
  if (!start_over_ || Waiting() ||
      view_.page != SetupPage::kStartOverExplanation) {
    return;
  }
  SignInThenAsk(/*stale_retry_left=*/true);
  Deliver();
}

void SetupFlow::CancelStartOverSignIn() {
  // FLOW:729-734: the sign-in's answer, when it comes, is not taken. Not
  // while the setup's cancel inspects (it ended the sign-in already).
  if (!start_over_ || Waiting() ||
      view_.page != SetupPage::kStartOverSigningIn) {
    return;
  }
  ++sign_in_attempt_;
  ShowPage(SetupPage::kStartOverExplanation);
  CallOut(start_over_->cancel_sign_in);
  Deliver();
}

void SetupFlow::OnFreshSignIn(uint64_t attempt, FreshSignInResult result) {
  // FLOW:745-751.
  if (attempt != sign_in_attempt_ || Waiting() ||
      view_.page != SetupPage::kStartOverSigningIn) {
    return;
  }
  switch (result) {
    case FreshSignInResult::kSignedIn:
      Ask();
      break;
    case FreshSignInResult::kCancelled:
      ShowPage(SetupPage::kStartOverExplanation);
      break;
    case FreshSignInResult::kWrongAccount:
    case FreshSignInResult::kFailed: {
      SetupView next;
      next.page = SetupPage::kStartOverExplanation;
      next.start_over_note = result == FreshSignInResult::kWrongAccount
                                 ? StartOverNote::kWrongAccount
                                 : StartOverNote::kSignInFailed;
      Show(std::move(next));
      break;
    }
  }
  Deliver();
}

void SetupFlow::CancelStartOverRequest() {
  // FLOW:797-815.
  if (!start_over_ || Waiting() ||
      (view_.page != SetupPage::kStartOverWaiting &&
       view_.page != SetupPage::kStartOverReady)) {
    return;
  }
  ShowPage(SetupPage::kWorking);
  Submission submission;
  submission.work.emplace<Submission::kCancelStartOver>().store = store_;
  Send(Step::kCancelStartOver, submission);
  Deliver();
}

void SetupFlow::FinishStartOver() {
  // FLOW:821-833: the only sender of FinishStartOver. The page changes
  // before the work is sent, so a second press finds no ready page.
  if (!start_over_ || Waiting() || view_.page != SetupPage::kStartOverReady) {
    return;
  }
  ShowPage(SetupPage::kWorking);
  Submission submission;
  submission.work.emplace<Submission::kFinishStartOver>().store = store_;
  Send(Step::kFinishStartOver, submission);
  Deliver();
}

void SetupFlow::OnStartOverNotice() {
  // FLOW:788-793: never while a work of the page runs.
  if (!start_over_ || Waiting() ||
      (view_.page != SetupPage::kStartOverWaiting &&
       view_.page != SetupPage::kStartOverReady)) {
    return;
  }
  ReadStartOver();
  Deliver();
}

bool SetupFlow::OnCompleted(const Completed& completed) {
  if (!in_flight_ || in_flight_->ticket != completed.ticket) {
    return false;
  }
  const Step step = in_flight_->step;
  in_flight_.reset();
  if (cancel_pending_) {
    cancel_pending_ = false;
    use_code_pending_ = false;
    choice_pending_ = false;
    evaluation_.reset();
    // A late PAIRED is honoured: the unlock is not lost.
    if (!AnswerPairs(step, completed)) {
      // A failure is logged as any other (rule 4); the cancel follows.
      if (const char* failure = FailureOf(step, completed)) {
        log_(std::string("[setup] ") + StepName(step) + " " + failure);
      }
      // A code of new keys that arrived is taken, so that it does not
      // wait in the core, and wiped at once.
      const auto* keys =
          std::get_if<Completed::kAccountKeys>(&completed.result);
      if (keys && keys->state == host_v1::AccountKeysState::kRecoveryCode) {
        std::optional<std::string> code = take_secret_(completed.ticket);
        if (code) {
          Wipe(*code);
        }
      }
      BeginCancel();
      Deliver();
      return true;
    }
  }
  Take(step, completed);
  if (use_code_pending_) {
    use_code_pending_ = false;
    if (view_.page == SetupPage::kWaitingForApproval && !in_flight_) {
      Withdraw();
    }
  }
  Deliver();
  return true;
}

std::string_view SetupFlow::recovery_code() const {
  if (view_.page != SetupPage::kRecoveryCode) {
    return {};
  }
  return recovery_code_;
}

// --- Steps ---

void SetupFlow::DoStart() {
  // FLOW:460-464.
  ShowPage(SetupPage::kChecking);
  Submission submission;
  submission.work.emplace<Submission::kInspectSetup>().store = store_;
  Send(Step::kInspect, submission);
}

void SetupFlow::CreateKeys() {
  // FLOW:1152-1157.
  ShowPage(SetupPage::kWorking);
  Submission submission;
  submission.work.emplace<Submission::kCreateAccountKeys>().store = store_;
  Send(Step::kCreateKeys, submission);
}

void SetupFlow::Register() {
  // FLOW:1181-1184.
  ShowPage(SetupPage::kWorking);
  Submission submission;
  host_v1::RegisterDevice& work =
      submission.work.emplace<Submission::kRegisterDevice>();
  work.store = store_;
  work.name = device_name_;
  work.platform = platform_;
  Send(Step::kRegister, submission);
}

void SetupFlow::BeginCancel() {
  // FLOW:971-984: where the setup stands; the page stays until the answer.
  Submission submission;
  submission.work.emplace<Submission::kInspectSetup>().store = store_;
  Send(Step::kCancelInspect, submission);
}

void SetupFlow::SignInThenAsk(bool stale_retry_left) {
  // FLOW:739-743: a new attempt; a result of another one is dropped.
  stale_retry_left_ = stale_retry_left;
  const uint64_t attempt = ++sign_in_attempt_;
  ShowPage(SetupPage::kStartOverSigningIn);
  CallOut([this, attempt] {
    if (start_over_ && start_over_->begin_sign_in) {
      start_over_->begin_sign_in(attempt);
    } else {
      // A host error (Mac's context always signs in): the sign-in failed.
      OnFreshSignIn(attempt, FreshSignInResult::kFailed);
    }
  });
}

void SetupFlow::Ask() {
  // FLOW:754-757.
  ShowPage(SetupPage::kWorking);
  Submission submission;
  host_v1::StartOver& work = submission.work.emplace<Submission::kStartOver>();
  work.store = store_;
  work.name = device_name_;
  work.platform = platform_;
  Send(Step::kStartOver, submission);
}

void SetupFlow::ReadStartOver() {
  // FLOW:771-776: without a context Mac's problem (a store that an earlier
  // mount left with a request); the waiting page stays while it reads.
  if (!start_over_) {
    return ShowProblem(SetupProblem::kFailed);
  }
  if (!view_.polls) {
    ShowPage(SetupPage::kWorking);
  }
  Submission submission;
  submission.work.emplace<Submission::kReadStartOver>().store = store_;
  Send(Step::kReadStartOver, submission);
}

void SetupFlow::CallOut(const std::function<void()>& call) {
  if (!call) {
    return;
  }
  const bool was_delivering = delivering_;
  delivering_ = true;
  call();
  delivering_ = was_delivering;
}

void SetupFlow::Review(std::optional<PairingNote> note) {
  // FLOW:1207-1211: the rows of the last review go.
  ShowPage(SetupPage::kWorking);
  draft_.reset();
  review_note_ = note;
  Submission submission;
  submission.work.emplace<Submission::kReviewPairing>().store = store_;
  Send(Step::kReview, submission);
}

void SetupFlow::Evaluate(PairingDraft draft,
                         std::optional<PairingStep> step,
                         std::optional<PairingNote> note) {
  // FLOW:1261-1267: the step given, else the one shown. The page does not
  // change while the core evaluates.
  Evaluation evaluation{std::move(draft), {}, 0, PairingStep::kProfiles, note};
  if (step) {
    evaluation.step = *step;
  } else if (view_.page == SetupPage::kPairing) {
    evaluation.step = view_.step;
  }
  evaluation.sent = evaluation.next.Choices(new_profile_name_);
  host_v1::PairingChoices choices = evaluation.sent;
  evaluation_ = std::move(evaluation);
  SendEvaluation(std::move(choices));
}

void SetupFlow::SendEvaluation(host_v1::PairingChoices choices) {
  Submission submission;
  host_v1::EvaluatePairing& work =
      submission.work.emplace<Submission::kEvaluatePairing>();
  work.store = store_;
  work.choices = std::move(choices);
  Send(Step::kEvaluate, submission);
}

void SetupFlow::CancelThenReview(PairingNote note) {
  // FLOW:945-952: the cancellation's answer is not read (`_ =`).
  review_note_ = note;
  Submission submission;
  submission.work.emplace<Submission::kCancelPairing>().store = store_;
  Send(Step::kCancelPairingThenReview, submission);
}

bool SetupFlow::CanChoose() const {
  return view_.page == SetupPage::kPairing && draft_ && !cancel_pending_ &&
         record_wait_ == RecordWait::kNone &&
         (!in_flight_ || in_flight_->step == Step::kEvaluate);
}

bool SetupFlow::CanTurnPage() const {
  return view_.page == SetupPage::kPairing && draft_ && !Waiting();
}

bool SetupFlow::Waiting() const {
  return in_flight_.has_value() || record_wait_ != RecordWait::kNone;
}

void SetupFlow::AskRecord(RecordWait wait, const std::function<void()>& call) {
  // Answered later, never inside the call (ReplaceContext).
  record_wait_ = wait;
  if (call) {
    call();
  }
}

bool SetupFlow::CallDuties(const std::vector<std::string>& profiles,
                           std::optional<ReplaceRefusal>& refusal) {
  // The duties run the shell's code, which may end the mount and the flow with
  // it: the listener waits, and the destruction is noticed. A copy: the context
  // dies with the flow.
  const auto duties = replace_ ? replace_->duties : nullptr;
  if (!duties) {
    refusal = ReplaceRefusal::kUnknown;
    return true;
  }
  bool destroyed = false;
  bool* const outer = destroyed_;
  destroyed_ = &destroyed;
  const bool was_delivering = delivering_;
  delivering_ = true;
  refusal = duties(profiles);
  if (destroyed) {
    if (outer) {
      *outer = true;
    }
    return false;
  }
  delivering_ = was_delivering;
  destroyed_ = outer;
  return true;
}

void SetupFlow::SendReplace(const ReplaceRecord& record) {
  // FLOW:1059-1061.
  replace_record_ = record;
  if (view_.page != SetupPage::kReplacing) {
    ShowPage(SetupPage::kReplacing);
  }
  Submission submission;
  host_v1::ReplaceLocalData& work =
      submission.work.emplace<Submission::kReplaceLocalData>();
  work.store = store_;
  work.operation = record.operation;
  work.profiles = record.profiles;
  Send(Step::kReplace, submission);
}

void SetupFlow::PairAfterReplace(const host_v1::PairingView& view) {
  // FLOW:1125-1131: the proposal, evaluated.
  after_replace_.emplace(view);
  Submission submission;
  host_v1::EvaluatePairing& work =
      submission.work.emplace<Submission::kEvaluatePairing>();
  work.store = store_;
  work.choices = after_replace_->Choices(new_profile_name_);
  Send(Step::kPairAfterReplace, submission);
}

void SetupFlow::Chose(const PairingDraft& draft) {
  // The row shows at once; no page line, as Mac's choose shows no page
  // (FLOW:894-910).
  view_.pairing = draft;
  view_.evaluating = true;
  if (in_flight_) {
    // One evaluation of the latest rows follows the answer of this one.
    choice_pending_ = true;
    return;
  }
  Evaluate(draft, std::nullopt, std::nullopt);
}

void SetupFlow::CheckApproval() {
  Submission submission;
  submission.work.emplace<Submission::kCheckJoinApproval>().store = store_;
  Send(Step::kCheckApproval, submission);
}

void SetupFlow::Withdraw() {
  // FLOW:591-594.
  ShowPage(SetupPage::kWorking);
  Submission submission;
  submission.work.emplace<Submission::kCancelJoin>().store = store_;
  Send(Step::kWithdraw, submission);
}

// --- Answers ---

void SetupFlow::Take(Step step, const Completed& completed) {
  // The problem page, FLOW:1315-1320.
  if (const char* failure = FailureOf(step, completed)) {
    return Fail(step, failure);
  }
  switch (step) {
    case Step::kInspect:
      return TakeSetupState(std::get<Completed::kSetupState>(completed.result));
    case Step::kCreateKeys:
      return TakeAccountKeys(
          std::get<Completed::kAccountKeys>(completed.result),
          completed.ticket);
    case Step::kConfirmRecovery:
      return TakeRecovery(std::get<Completed::kRecovery>(completed.result));
    case Step::kJoinWithRecovery:
      return TakeJoin(std::get<Completed::kJoin>(completed.result));
    case Step::kJoinByApproval:
    case Step::kCheckApproval:
      return TakeApproval(std::get<Completed::kJoinApproval>(completed.result));
    case Step::kWithdraw:
      return TakeWithdrawal(
          std::get<Completed::kJoinCancellation>(completed.result));
    case Step::kRegister:
      return TakeRegistration(
          std::get<Completed::kDeviceRegistration>(completed.result));
    case Step::kReview:
      return TakeReview(std::get<Completed::kPairingReview>(completed.result));
    case Step::kConfirmPairing:
      return TakePairing(std::get<Completed::kPairing>(completed.result));
    case Step::kCancelPairingAfterReview:
      // FLOW:1242-1244: the answer is not read.
      return ShowProblem(SetupProblem::kFailed);
    case Step::kEvaluate:
      return TakeEvaluation(
          std::get<Completed::kPairingEvaluation>(completed.result));
    case Step::kConfirmPairingWithChoices:
      return TakePairingWithChoices(
          std::get<Completed::kPairing>(completed.result));
    case Step::kCancelPairingThenReview:
      return Review(review_note_);
    case Step::kCancelInspect:
      return TakeCancelInspect(
          std::get<Completed::kSetupState>(completed.result));
    case Step::kCancelPairing: {
      // FLOW:988-989: the answer is not read; the join's cancellation
      // follows.
      Submission submission;
      submission.work.emplace<Submission::kCancelJoin>().store = store_;
      return Send(Step::kCancelJoin, submission);
    }
    case Step::kCancelJoin:
      return TakeCancelJoin(
          std::get<Completed::kJoinCancellation>(completed.result));
    case Step::kStartOver:
    case Step::kReadStartOver:
    case Step::kCancelStartOver:
    case Step::kFinishStartOver:
      return TakeStartOver(step,
                           std::get<Completed::kStartOver>(completed.result));
    case Step::kPreview:
      return TakePreview(
          std::get<Completed::kReplacePreview>(completed.result));
    case Step::kReplace:
      return TakeReplacement(
          std::get<Completed::kLocalReplacement>(completed.result));
    case Step::kReoffer:
      return TakeReoffer(
          std::get<Completed::kReplacePreview>(completed.result));
    case Step::kPairAfterReplace:
    case Step::kPairAfterReplaceAgain:
      return TakePairAfterReplace(
          step, std::get<Completed::kPairingEvaluation>(completed.result));
  }
}

void SetupFlow::TakeSetupState(const host_v1::SetupState& state) {
  // FLOW:465.
  if (state.busy) {
    return ShowProblem(SetupProblem::kBusy);
  }
  // FLOW:466-477: a replace that the record keeps goes first; the page
  // stays while the record is read.
  if (replace_) {
    start_state_ = state;
    return AskRecord(RecordWait::kStartRead, replace_->read_record);
  }
  TakeStage(state);
}

void SetupFlow::TakeStage(const host_v1::SetupState& state) {
  // FLOW:479-502.
  switch (state.stage) {
    case host_v1::SetupStage::kNotBegun:
      return ShowPage(SetupPage::kIntroduction);
    case host_v1::SetupStage::kRecoveryCode:
      return CreateKeys();
    case host_v1::SetupStage::kConfirmRecovery:
      return ShowPage(SetupPage::kConfirmCode);
    case host_v1::SetupStage::kKeysConfirmed:
    case host_v1::SetupStage::kJoined:
    case host_v1::SetupStage::kPairingStaged:
      return Register();
    case host_v1::SetupStage::kJoinRequired:
    case host_v1::SetupStage::kRevoked:
      // FLOW:484-491: the core reads the account first.
      return CreateKeys();
    case host_v1::SetupStage::kPaired:
      return ShowPaired();
    case host_v1::SetupStage::kAwaitingApproval: {
      // FLOW:495-497: the waiting page again, and one read at once.
      SetupView next;
      next.page = SetupPage::kWaitingForApproval;
      next.verification_code = state.verification_code;
      Show(std::move(next));
      return CheckApproval();
    }
    case host_v1::SetupStage::kStartOverPending:
      // FLOW:499-500: where the request stands, and its page (kFailed
      // without a start-over context, FLOW:772).
      return ReadStartOver();
    default:
      // UNSPECIFIED (FLOW:501).
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeAccountKeys(const host_v1::AccountKeys& keys,
                                uint64_t ticket) {
  // FLOW:1159-1174.
  switch (keys.state) {
    case host_v1::AccountKeysState::kRecoveryCode: {
      // h: phi_core_take_secret_v1, right after the answer.
      std::optional<std::string> code = take_secret_(ticket);
      if (!code || code->empty()) {
        return Fail(Step::kCreateKeys, "no recovery code waited");
      }
      code_waits_in_core_ = true;
      ShowPage(SetupPage::kRecoveryCode);
      recovery_code_.assign(*code);
      Wipe(*code);
      return;
    }
    case host_v1::AccountKeysState::kConfirmRecovery:
      return ShowPage(SetupPage::kConfirmCode);
    case host_v1::AccountKeysState::kConfirmed:
      return Register();
    case host_v1::AccountKeysState::kJoinRequired:
      // Mac shows the join notice (FLOW:1166); no notice here.
      return ShowPage(SetupPage::kJoinMethod);
    case host_v1::AccountKeysState::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::AccountKeysState::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    case host_v1::AccountKeysState::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::AccountKeysState::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    case host_v1::AccountKeysState::kStartOverPending:
      // FLOW:1171-1172 (kFailed without a start-over context, FLOW:772).
      return ReadStartOver();
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeRecovery(const host_v1::RecoveryConfirmation& recovery) {
  // FLOW:529-542.
  switch (recovery.outcome) {
    case host_v1::RecoveryOutcome::kConfirmed:
      code_waits_in_core_ = false;
      return Register();
    case host_v1::RecoveryOutcome::kWrongCode: {
      SetupView next;
      next.page = SetupPage::kConfirmCode;
      next.wrong_code = true;
      next.can_show_again = confirm_can_show_again_;
      return Show(std::move(next));
    }
    case host_v1::RecoveryOutcome::kNothingToConfirm:
      return DoStart();
    case host_v1::RecoveryOutcome::kJoinRequired:
      // Mac shows the join notice (FLOW:535); no notice here.
      return ShowPage(SetupPage::kJoinMethod);
    case host_v1::RecoveryOutcome::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::RecoveryOutcome::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    case host_v1::RecoveryOutcome::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::RecoveryOutcome::kDeviceKeyChanged:
      return ShowProblem(SetupProblem::kDeviceKeyChanged);
    case host_v1::RecoveryOutcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeJoin(const host_v1::Join& join) {
  // FLOW:670-685.
  switch (join.outcome) {
    case host_v1::JoinOutcome::kJoined:
      return Register();
    case host_v1::JoinOutcome::kWrongCode: {
      SetupView next;
      next.page = SetupPage::kJoinCode;
      next.wrong_code = true;
      return Show(std::move(next));
    }
    case host_v1::JoinOutcome::kNoAccountKeys:
      return DoStart();
    case host_v1::JoinOutcome::kNotJoinable:
      return ShowProblem(SetupProblem::kNotJoinable);
    case host_v1::JoinOutcome::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::JoinOutcome::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    case host_v1::JoinOutcome::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::JoinOutcome::kDeviceKeyChanged:
      return ShowProblem(SetupProblem::kDeviceKeyChanged);
    case host_v1::JoinOutcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeApproval(const host_v1::JoinApproval& approval) {
  // FLOW:611-637.
  const bool waiting = view_.page == SetupPage::kWaitingForApproval;
  switch (approval.outcome) {
    case host_v1::JoinApprovalOutcome::kWaiting: {
      SetupView next;
      next.page = SetupPage::kWaitingForApproval;
      next.verification_code = approval.verification_code;
      // FLOW:616-617: 0 keeps the expiry known so far.
      next.expires_ms = approval.expires_ms == 0 && waiting
                            ? view_.expires_ms
                            : approval.expires_ms;
      return Show(std::move(next));
    }
    case host_v1::JoinApprovalOutcome::kApproved:
      return Register();
    case host_v1::JoinApprovalOutcome::kDenied:
      return ShowPage(SetupPage::kApprovalDenied);
    case host_v1::JoinApprovalOutcome::kExpired:
      return ShowPage(SetupPage::kApprovalExpired);
    case host_v1::JoinApprovalOutcome::kCancelled:
    case host_v1::JoinApprovalOutcome::kNothingStaged:
    case host_v1::JoinApprovalOutcome::kRefused:
      return ShowPage(SetupPage::kJoinMethod);
    case host_v1::JoinApprovalOutcome::kUnavailable:
    case host_v1::JoinApprovalOutcome::kBusy:
      if (waiting) {
        return;  // FLOW:626-628: the next Tick reads again.
      }
      return ShowProblem(approval.outcome == host_v1::JoinApprovalOutcome::kBusy
                             ? SetupProblem::kBusy
                             : SetupProblem::kUnavailable);
    case host_v1::JoinApprovalOutcome::kTooManyPending:
      return ShowProblem(SetupProblem::kTooManyPending);
    case host_v1::JoinApprovalOutcome::kNotJoinable:
      return ShowProblem(SetupProblem::kNotJoinable);
    case host_v1::JoinApprovalOutcome::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::JoinApprovalOutcome::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::JoinApprovalOutcome::kDeviceKeyChanged:
      return ShowProblem(SetupProblem::kDeviceKeyChanged);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeWithdrawal(const host_v1::JoinCancellation& cancellation) {
  // FLOW:595-605, then useRecoveryCode's join code page (FLOW:587).
  switch (cancellation.outcome) {
    case host_v1::JoinCancellationOutcome::kCancelled:
    case host_v1::JoinCancellationOutcome::kNothingStaged:
      return ShowPage(SetupPage::kJoinCode);
    case host_v1::JoinCancellationOutcome::kPaired:
      return ShowPaired();
    case host_v1::JoinCancellationOutcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    case host_v1::JoinCancellationOutcome::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeRegistration(
    const host_v1::DeviceRegistration& registration) {
  // FLOW:1181-1202.
  switch (registration.outcome) {
    case host_v1::DeviceRegistrationOutcome::kRegistered: {
      // FLOW:1198: the review.
      return Review(std::nullopt);
    }
    case host_v1::DeviceRegistrationOutcome::kNothingToRegister:
    case host_v1::DeviceRegistrationOutcome::kConfirmRecovery:
      return DoStart();
    case host_v1::DeviceRegistrationOutcome::kJoinRequired:
      // Mac shows the join notice (FLOW:1187); no notice here.
      return ShowPage(SetupPage::kJoinMethod);
    case host_v1::DeviceRegistrationOutcome::kRevoked:
      // FLOW:1188-1190: not the join again, which would loop silently.
      return ShowProblem(SetupProblem::kNotJoinable);
    case host_v1::DeviceRegistrationOutcome::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::DeviceRegistrationOutcome::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    case host_v1::DeviceRegistrationOutcome::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::DeviceRegistrationOutcome::kDeviceKeyChanged:
      return ShowProblem(SetupProblem::kDeviceKeyChanged);
    case host_v1::DeviceRegistrationOutcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeReview(const host_v1::PairingReview& review) {
  // FLOW:1212-1254.
  switch (review.state) {
    case host_v1::PairingReviewState::kNothingToChoose: {
      // FLOW:1213-1215: the proposal is confirmed without a page; choices
      // absent (proto ConfirmPairing).
      Submission submission;
      submission.work.emplace<Submission::kConfirmPairing>().store = store_;
      return Send(Step::kConfirmPairing, submission);
    }
    case host_v1::PairingReviewState::kChoicesRequired: {
      // FLOW:1226-1240.
      host_v1::PairingView view = review.view.value_or(host_v1::PairingView());
      if (replaced_) {
        return PairAfterReplace(view);
      }
      // The sync method page where the core offers the replace; not after
      // the user chose to merge (a page note). Without a replace context
      // no offer (FLOW:1109).
      if (!review_note_ && replace_) {
        preview_view_ = std::move(view);
        Submission submission;
        submission.work.emplace<Submission::kPreviewReplace>().store = store_;
        return Send(Step::kPreview, submission);
      }
      // The proposal is evaluated, the page shows with the review's note.
      return Evaluate(PairingDraft(std::move(view)), PairingStep::kProfiles,
                      review_note_);
    }
    case host_v1::PairingReviewState::kPaired:
      return ShowPaired();
    case host_v1::PairingReviewState::kProfileNotCreated: {
      Submission submission;
      submission.work.emplace<Submission::kCancelPairing>().store = store_;
      return Send(Step::kCancelPairingAfterReview, submission);
    }
    case host_v1::PairingReviewState::kProfileUnresolved:
      return ShowProblem(SetupProblem::kProfileUnresolved);
    case host_v1::PairingReviewState::kProfilesUnavailable:
      return ShowProblem(SetupProblem::kProfilesUnavailable);
    case host_v1::PairingReviewState::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::PairingReviewState::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    case host_v1::PairingReviewState::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::PairingReviewState::kDeviceKeyChanged:
      return ShowProblem(SetupProblem::kDeviceKeyChanged);
    case host_v1::PairingReviewState::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      // REGISTER_DEVICE (FLOW:1245), UNSPECIFIED.
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakePairing(const host_v1::Pairing& pairing) {
  // FLOW:1214-1225.
  switch (pairing.outcome) {
    case host_v1::PairingOutcome::kPaired:
      return ShowPaired();
    case host_v1::PairingOutcome::kProfilesUnavailable:
      return ShowProblem(SetupProblem::kProfilesUnavailable);
    case host_v1::PairingOutcome::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::PairingOutcome::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    case host_v1::PairingOutcome::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::PairingOutcome::kDeviceKeyChanged:
      return ShowProblem(SetupProblem::kDeviceKeyChanged);
    case host_v1::PairingOutcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeEvaluation(const host_v1::PairingEvaluation& evaluation) {
  if (!evaluation_) {
    // Not reached: kEvaluate is sent only with an evaluation kept.
    return ShowProblem(SetupProblem::kFailed);
  }
  Evaluation current = std::move(*evaluation_);
  evaluation_.reset();
  const bool evaluated =
      evaluation.state == host_v1::PairingEvaluationState::kEvaluated;
  if (choice_pending_) {
    choice_pending_ = false;
    // A choice came while the core evaluated: what it answered is about rows
    // the user no longer shows. One evaluation of the latest rows follows; a
    // review or a problem goes on as answered.
    if (draft_ && (current.again > 0 || evaluated ||
                   evaluation.state ==
                       host_v1::PairingEvaluationState::kChoicesRefused)) {
      return Evaluate(*draft_, std::nullopt, std::nullopt);
    }
  }
  if (current.again > 0 && !evaluated) {
    // FLOW:1282: a later evaluation that is not EVALUATED ends the chain;
    // the rows taken so far show.
    draft_ = std::move(current.next);
    return ShowPairing(current.step, current.note);
  }
  switch (evaluation.state) {
    case host_v1::PairingEvaluationState::kEvaluated:
      break;
    case host_v1::PairingEvaluationState::kChoicesRefused:
      // FLOW:1287-1289: the rows as chosen.
      draft_ = std::move(current.next);
      return ShowPairing(current.step, PairingNote::kRefused);
    case host_v1::PairingEvaluationState::kNothingReviewed:
      return Review(PairingNote::kReviewedAgain);
    case host_v1::PairingEvaluationState::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
  current.next.Take(evaluation.options.value_or(host_v1::PairingOptions()));
  // FLOW:1272-1284: what the rows took where the user chose nothing (a
  // suggested Space) is evaluated as a choice; at most three more times.
  host_v1::PairingChoices choices = current.next.Choices(new_profile_name_);
  if (current.again < kMaxEvaluationsAgain && choices != current.sent) {
    current.sent = choices;
    ++current.again;
    evaluation_ = std::move(current);
    return SendEvaluation(std::move(choices));
  }
  draft_ = std::move(current.next);
  ShowPairing(current.step, current.note);
}

void SetupFlow::TakePairingWithChoices(const host_v1::Pairing& pairing) {
  // FLOW:937-962.
  switch (pairing.outcome) {
    case host_v1::PairingOutcome::kPaired:
      return ShowPaired();
    case host_v1::PairingOutcome::kChoicesIncomplete:
      return EvaluateConfirmed(PairingNote::kIncomplete);
    case host_v1::PairingOutcome::kChoicesRefused:
      return EvaluateConfirmed(PairingNote::kRefused);
    case host_v1::PairingOutcome::kNothingReviewed:
    case host_v1::PairingOutcome::kChoicesRequired:
      return Review(PairingNote::kReviewedAgain);
    case host_v1::PairingOutcome::kChoicesDiffer:
      // A staged pairing goes on only with its own choices.
      return CancelThenReview(PairingNote::kReviewedAgain);
    case host_v1::PairingOutcome::kProfileNotCreated:
      return CancelThenReview(PairingNote::kProfileNotCreated);
    case host_v1::PairingOutcome::kProfileUnresolved:
      return ShowProblem(SetupProblem::kProfileUnresolved);
    case host_v1::PairingOutcome::kRegisterDevice:
      // FLOW:954: finish() registers, then reviews.
      return Register();
    case host_v1::PairingOutcome::kProfilesUnavailable:
      return ShowProblem(SetupProblem::kProfilesUnavailable);
    case host_v1::PairingOutcome::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case host_v1::PairingOutcome::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    case host_v1::PairingOutcome::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case host_v1::PairingOutcome::kDeviceKeyChanged:
      return ShowProblem(SetupProblem::kDeviceKeyChanged);
    case host_v1::PairingOutcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakePreview(const host_v1::ReplacePreview& preview) {
  // FLOW:1108-1117, :1230-1238.
  host_v1::PairingView view =
      std::move(preview_view_).value_or(host_v1::PairingView());
  preview_view_.reset();
  switch (preview.state) {
    case host_v1::ReplacePreviewState::kPreviewed:
      if (preview.plan) {
        if (std::optional<ReplaceOffer> offer =
                ReplaceOffer::Offered(*preview.plan, view)) {
          method_view_ = std::move(view);
          offer_ = offer;
          SetupView next;
          next.page = SetupPage::kMethod;
          next.offer = std::move(offer);
          return Show(std::move(next));
        }
      }
      break;
    case host_v1::ReplacePreviewState::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      break;
  }
  Evaluate(PairingDraft(std::move(view)), PairingStep::kProfiles, std::nullopt);
}

void SetupFlow::TakeReplacement(const host_v1::LocalReplacement& replacement) {
  // REPL:77-87: the record follows the answer before the flow acts on it.
  replacement_ = replacement.outcome;
  switch (RecordChangeAfter(replacement.outcome)) {
    case ReplaceRecordChange::kKeep:
      return ActOnReplacement(replacement.outcome);
    case ReplaceRecordChange::kMarkReplaced: {
      ReplaceRecord replaced = replace_record_;
      replaced.replaced = true;
      return AskRecord(RecordWait::kAfterReplacement, [this, &replaced] {
        if (replace_->write_record) {
          replace_->write_record(replaced);
        }
      });
    }
    case ReplaceRecordChange::kRemove:
      return AskRecord(RecordWait::kAfterReplacement,
                       replace_ ? replace_->remove_record : nullptr);
  }
}

void SetupFlow::ActOnReplacement(host_v1::LocalReplacementOutcome outcome) {
  // FLOW:1063-1081.
  using Outcome = host_v1::LocalReplacementOutcome;
  SetupView refused;
  refused.page = SetupPage::kReplaceRefused;
  switch (outcome) {
    case Outcome::kReplaced:
      replaced_ = true;
      return Register();
    case Outcome::kProfilesRemain:
      return ShowPage(SetupPage::kReplaceRetry);
    case Outcome::kNothingReviewed:
    case Outcome::kAccountEmpty:
    case Outcome::kDefaultUnavailable:
      // Nothing changed: where the setup stands now.
      return Register();
    case Outcome::kPlanChanged: {
      // FLOW:1088-1098.
      Submission submission;
      submission.work.emplace<Submission::kPreviewReplace>().store = store_;
      return Send(Step::kReoffer, submission);
    }
    case Outcome::kHistory:
      refused.refusal = ReplaceRefusal::kHistory;
      return Show(std::move(refused));
    case Outcome::kPendingWork:
      refused.refusal = ReplaceRefusal::kPendingWork;
      return Show(std::move(refused));
    case Outcome::kImportedData:
      refused.refusal = ReplaceRefusal::kImportedData;
      return Show(std::move(refused));
    case Outcome::kProfileNotDeletable:
      refused.refusal = ReplaceRefusal::kProfileNotDeletable;
      return Show(std::move(refused));
    case Outcome::kPaired:
      return ShowPaired();
    case Outcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    default:
      // OPERATION_REUSED, UNSPECIFIED, an answer this build does not know.
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeReoffer(const host_v1::ReplacePreview& preview) {
  // FLOW:1088-1098: without an offer now, the pairing as the review stands.
  if (preview.state == host_v1::ReplacePreviewState::kPreviewed &&
      preview.plan && method_view_) {
    if (std::optional<ReplaceOffer> offer =
            ReplaceOffer::Offered(*preview.plan, *method_view_)) {
      offer_ = offer;
      SetupView next;
      next.page = SetupPage::kConfirmReplace;
      next.offer = std::move(offer);
      next.plan_changed = true;
      return Show(std::move(next));
    }
  }
  Register();
}

void SetupFlow::TakePairAfterReplace(
    Step step,
    const host_v1::PairingEvaluation& evaluation) {
  // FLOW:1125-1148.
  PairingDraft draft =
      std::move(after_replace_).value_or(PairingDraft(host_v1::PairingView()));
  after_replace_.reset();
  if (evaluation.state != host_v1::PairingEvaluationState::kEvaluated) {
    return Evaluate(std::move(draft), PairingStep::kProfiles, std::nullopt);
  }
  const host_v1::PairingOptions options =
      evaluation.options.value_or(host_v1::PairingOptions());
  draft.Take(options);
  if (step == Step::kPairAfterReplace) {
    // FLOW:1136-1138: every account Profile no Profile of this device
    // stands for and that can be made here is made.
    for (const host_v1::PairingAccountProfileOptions& row :
         options.account_profiles) {
      if (row.creatable &&
          !draft.account_profiles.contains(row.account_profile)) {
        draft.account_profiles[row.account_profile] =
            AccountProfileTarget::Create();
      }
    }
    after_replace_ = std::move(draft);
    Submission submission;
    host_v1::EvaluatePairing& work =
        submission.work.emplace<Submission::kEvaluatePairing>();
    work.store = store_;
    work.choices = after_replace_->Choices(new_profile_name_);
    return Send(Step::kPairAfterReplaceAgain, submission);
  }
  draft_ = std::move(draft);
  if (!options.complete) {
    return ShowPairing(PairingStep::kProfiles, PairingNote::kIncomplete);
  }
  // FLOW:1144-1145: the review, confirmed at once.
  ShowPairing(PairingStep::kReview, std::nullopt);
  ConfirmChoices();
}

void SetupFlow::EvaluateConfirmed(PairingNote note) {
  // FLOW:939-942: the rows as confirmed, on the profiles page.
  if (!draft_) {
    // Not reached: Finish confirms only with rows, and only a review or the
    // pairing drops them.
    return ShowProblem(SetupProblem::kFailed);
  }
  Evaluate(*draft_, PairingStep::kProfiles, note);
}

void SetupFlow::TakeCancelInspect(const host_v1::SetupState& state) {
  // FLOW:979-986: only a join (or its request) is cancelled at the core.
  if (state.stage != host_v1::SetupStage::kJoined &&
      state.stage != host_v1::SetupStage::kPairingStaged &&
      state.stage != host_v1::SetupStage::kAwaitingApproval) {
    return ShowPage(SetupPage::kClosed);
  }
  ShowPage(SetupPage::kWorking);
  Submission submission;
  submission.work.emplace<Submission::kCancelPairing>().store = store_;
  Send(Step::kCancelPairing, submission);
}

void SetupFlow::TakeCancelJoin(const host_v1::JoinCancellation& cancellation) {
  // FLOW:990-1001.
  switch (cancellation.outcome) {
    case host_v1::JoinCancellationOutcome::kCancelled: {
      SetupView next;
      next.page = SetupPage::kCancelled;
      next.device_stays = cancellation.device_registered;
      return Show(std::move(next));
    }
    case host_v1::JoinCancellationOutcome::kNothingStaged:
      return ShowPage(SetupPage::kClosed);
    case host_v1::JoinCancellationOutcome::kPaired:
      return ShowPaired();
    case host_v1::JoinCancellationOutcome::kBusy:
      return ShowProblem(SetupProblem::kBusy);
    case host_v1::JoinCancellationOutcome::kUnavailable:
      return ShowProblem(SetupProblem::kUnavailable);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

void SetupFlow::TakeStartOver(Step step, const host_v1::StartOverState& state) {
  using Outcome = host_v1::StartOverOutcome;
  // What only one work answers so (FLOW:758-763, :806-811, :827-830).
  switch (step) {
    case Step::kStartOver:
      if (state.outcome == Outcome::kStaleAuthentication) {
        if (stale_retry_left_) {
          return SignInThenAsk(/*stale_retry_left=*/false);
        }
        return ShowProblem(SetupProblem::kStaleSignIn);
      }
      break;
    case Step::kCancelStartOver:
      if (state.outcome == Outcome::kNone) {
        return ShowPage(SetupPage::kJoinMethod);
      }
      if (state.outcome == Outcome::kUnavailable ||
          state.outcome == Outcome::kBusy) {
        return ShowProblem(SetupProblem::kStartOverNotCancelled);
      }
      break;
    case Step::kFinishStartOver:
      if (state.outcome == Outcome::kUnavailable ||
          state.outcome == Outcome::kBusy) {
        return ShowProblem(SetupProblem::kStartOverNotFinished);
      }
      break;
    default:
      break;
  }
  // FLOW:837-883. Nothing here sends StartOver or FinishStartOver.
  const bool waiting = view_.page == SetupPage::kStartOverWaiting;
  SetupView next;
  switch (state.outcome) {
    case Outcome::kPending:
      next.page = SetupPage::kStartOverWaiting;
      next.execute_after_ms = state.execute_after_ms;
      next.verification_code = state.verification_code;
      return Show(std::move(next));
    case Outcome::kReady:
      next.page = SetupPage::kStartOverReady;
      next.verification_code = state.verification_code;
      return Show(std::move(next));
    case Outcome::kApproved:
      // FLOW:850-857: another device let this one join instead; the join
      // by approval's check opens it.
      ShowPage(SetupPage::kWorking);
      return CheckApproval();
    case Outcome::kDenied:
      next.page = SetupPage::kStartOverEnded;
      next.start_over_end = StartOverEnd::kDenied;
      return Show(std::move(next));
    case Outcome::kExpired:
      next.page = SetupPage::kStartOverEnded;
      next.start_over_end = StartOverEnd::kExpired;
      return Show(std::move(next));
    case Outcome::kBlocked:
    case Outcome::kDevicesActive:
      next.page = SetupPage::kStartOverEnded;
      next.start_over_end = state.outcome == Outcome::kBlocked
                                ? StartOverEnd::kBlocked
                                : StartOverEnd::kDevicesActive;
      next.last_active_ms = state.last_active_ms;
      return Show(std::move(next));
    case Outcome::kRequestExists:
      next.page = SetupPage::kStartOverEnded;
      next.start_over_end = StartOverEnd::kRequestExists;
      next.execute_after_ms = state.execute_after_ms;
      return Show(std::move(next));
    case Outcome::kExecuted:
    case Outcome::kAccountEmpty:
      // FLOW:867-871: the first device's setup.
      return CreateKeys();
    case Outcome::kNone:
      return ShowPage(SetupPage::kJoinMethod);
    case Outcome::kTooEarly:
      // FLOW:875-879: the service's date; the next read brings the code.
      next.page = SetupPage::kStartOverWaiting;
      next.execute_after_ms = state.execute_after_ms;
      return Show(std::move(next));
    case Outcome::kStaleAuthentication:
      return ShowProblem(SetupProblem::kStaleSignIn);
    case Outcome::kDeviceKnown:
    case Outcome::kConflict:
    case Outcome::kNotOffered:
      return ShowProblem(SetupProblem::kStartOverNotSent);
    case Outcome::kNotJoinable:
      return ShowProblem(SetupProblem::kNotJoinable);
    case Outcome::kNotSignedIn:
      return ShowProblem(SetupProblem::kNotSignedIn);
    case Outcome::kDeviceKeyMissing:
      return ShowProblem(SetupProblem::kDeviceKeyMissing);
    case Outcome::kUnavailable:
    case Outcome::kBusy:
      if (waiting) {
        return;  // FLOW:877-879: the next Tick reads again.
      }
      return ShowProblem(state.outcome == Outcome::kBusy
                             ? SetupProblem::kBusy
                             : SetupProblem::kUnavailable);
    default:
      return ShowProblem(SetupProblem::kFailed);
  }
}

// --- Submissions ---

void SetupFlow::Send(Step step, const Submission& submission) {
  Sent(step, submit_(submission));
}

void SetupFlow::SendSecret(Step step,
                           const Submission& submission,
                           std::string_view secret) {
  Sent(step, submit_secret_(submission, secret));
}

void SetupFlow::Sent(Step step, const Submitted& submitted) {
  if (submitted.status == SubmitStatus::kAccepted) {
    in_flight_ = InFlight{submitted.ticket, step};
    return;
  }
  Fail(step, submitted.status == SubmitStatus::kBusy
                 ? "was not accepted: the core is busy"
                 : "was not accepted");
}

void SetupFlow::Fail(Step step, const char* what) {
  // FLOW:1315-1320: the kind only, and the problem page.
  log_(std::string("[setup] ") + StepName(step) + " " + what);
  if (step == Step::kCancelInspect) {
    // FLOW:980: the cancel's inspection is a try?: the setup closes.
    return ShowPage(SetupPage::kClosed);
  }
  ShowProblem(SetupProblem::kFailed);
}

// static
const char* SetupFlow::FailureOf(Step step, const Completed& completed) {
  // SWIFT:2004-2013 (a work that failed, was cancelled, interrupted or
  // retired throws) and :487-489 (an answer of another kind throws).
  switch (completed.result.index()) {
    case Completed::kFailed:
      return "answered failed";
    case Completed::kCancelled:
      return "answered cancelled";
    case Completed::kInterrupted:
      return "answered interrupted";
    case Completed::kRetired:
      return "answered retired";
    default:
      return completed.result.index() == ExpectedAnswer(step)
                 ? nullptr
                 : "answered another kind";
  }
}

// static
size_t SetupFlow::ExpectedAnswer(Step step) {
  switch (step) {
    case Step::kInspect:
    case Step::kCancelInspect:
      return Completed::kSetupState;
    case Step::kCreateKeys:
      return Completed::kAccountKeys;
    case Step::kConfirmRecovery:
      return Completed::kRecovery;
    case Step::kJoinWithRecovery:
      return Completed::kJoin;
    case Step::kJoinByApproval:
    case Step::kCheckApproval:
      return Completed::kJoinApproval;
    case Step::kWithdraw:
    case Step::kCancelJoin:
      return Completed::kJoinCancellation;
    case Step::kRegister:
      return Completed::kDeviceRegistration;
    case Step::kReview:
      return Completed::kPairingReview;
    case Step::kConfirmPairing:
    case Step::kConfirmPairingWithChoices:
      return Completed::kPairing;
    case Step::kEvaluate:
      return Completed::kPairingEvaluation;
    case Step::kCancelPairingThenReview:
    case Step::kCancelPairingAfterReview:
    case Step::kCancelPairing:
      return Completed::kPairingCancellation;
    case Step::kStartOver:
    case Step::kReadStartOver:
    case Step::kCancelStartOver:
    case Step::kFinishStartOver:
      return Completed::kStartOver;
    case Step::kPreview:
    case Step::kReoffer:
      return Completed::kReplacePreview;
    case Step::kReplace:
      return Completed::kLocalReplacement;
    case Step::kPairAfterReplace:
    case Step::kPairAfterReplaceAgain:
      return Completed::kPairingEvaluation;
  }
  return 0;
}

// static
bool SetupFlow::IsCancelStep(Step step) {
  return step == Step::kCancelInspect || step == Step::kCancelPairing ||
         step == Step::kCancelJoin;
}

// static
bool SetupFlow::AnswerPairs(Step step, const Completed& completed) {
  const auto& result = completed.result;
  switch (step) {
    case Step::kInspect: {
      const auto* state = std::get_if<Completed::kSetupState>(&result);
      return state && !state->busy &&
             state->stage == host_v1::SetupStage::kPaired;
    }
    case Step::kReview: {
      const auto* review = std::get_if<Completed::kPairingReview>(&result);
      return review && review->state == host_v1::PairingReviewState::kPaired;
    }
    case Step::kConfirmPairing:
    case Step::kConfirmPairingWithChoices: {
      const auto* pairing = std::get_if<Completed::kPairing>(&result);
      return pairing && pairing->outcome == host_v1::PairingOutcome::kPaired;
    }
    case Step::kWithdraw: {
      const auto* cancellation =
          std::get_if<Completed::kJoinCancellation>(&result);
      return cancellation &&
             cancellation->outcome == host_v1::JoinCancellationOutcome::kPaired;
    }
    default:
      return false;
  }
}

// static
const char* SetupFlow::StepName(Step step) {
  switch (step) {
    case Step::kInspect:
      return "inspect setup";
    case Step::kCreateKeys:
      return "create account keys";
    case Step::kConfirmRecovery:
      return "confirm recovery";
    case Step::kJoinWithRecovery:
      return "join with recovery";
    case Step::kJoinByApproval:
      return "join by approval";
    case Step::kCheckApproval:
      return "check join approval";
    case Step::kWithdraw:
      return "cancel join (withdraw)";
    case Step::kRegister:
      return "register device";
    case Step::kReview:
      return "review pairing";
    case Step::kConfirmPairing:
      return "confirm pairing";
    case Step::kCancelPairingAfterReview:
      return "cancel pairing (profile not created)";
    case Step::kEvaluate:
      return "evaluate pairing";
    case Step::kConfirmPairingWithChoices:
      return "confirm pairing (choices)";
    case Step::kCancelPairingThenReview:
      return "cancel pairing (review again)";
    case Step::kCancelInspect:
      return "inspect setup (cancel)";
    case Step::kCancelPairing:
      return "cancel pairing (cancel)";
    case Step::kCancelJoin:
      return "cancel join (cancel)";
    case Step::kStartOver:
      return "start over";
    case Step::kReadStartOver:
      return "read start over";
    case Step::kCancelStartOver:
      return "cancel start over";
    case Step::kFinishStartOver:
      return "finish start over";
    case Step::kPreview:
      return "preview replace";
    case Step::kReplace:
      return "replace local data";
    case Step::kReoffer:
      return "preview replace (plan changed)";
    case Step::kPairAfterReplace:
      return "evaluate pairing (after replace)";
    case Step::kPairAfterReplaceAgain:
      return "evaluate pairing (after replace, again)";
  }
  return "";
}

// --- The view ---

void SetupFlow::Show(SetupView next) {
  // FLOW:1322-1325: every page change is one line with the page's name.
  next.polls = next.page == SetupPage::kWaitingForApproval ||
               next.page == SetupPage::kStartOverWaiting;
  next.offers_start_over =
      next.page == SetupPage::kJoinMethod && start_over_.has_value();
  if (next.page != SetupPage::kRecoveryCode) {
    WipeCode();
  }
  if (next.page == SetupPage::kCancelled || next.page == SetupPage::kClosed) {
    // FLOW:982, :991, :995.
    draft_.reset();
  }
  view_ = std::move(next);
  log_("[setup] page " + PageName(view_));
}

void SetupFlow::ShowPage(SetupPage page) {
  SetupView next;
  next.page = page;
  Show(std::move(next));
}

void SetupFlow::ShowProblem(SetupProblem problem) {
  SetupView next;
  next.page = SetupPage::kProblem;
  next.problem = problem;
  Show(std::move(next));
}

void SetupFlow::ShowPaired() {
  // FLOW:1299-1313: the replace's choices were sent, its record ends here
  // (the page shows done once it is removed).
  code_waits_in_core_ = false;
  draft_.reset();
  method_view_.reset();
  offer_.reset();
  replaced_ = false;
  if (replace_) {
    return AskRecord(RecordWait::kRemoveAtPaired, replace_->remove_record);
  }
  Done();
}

void SetupFlow::Done() {
  ShowPage(SetupPage::kDone);
  if (!paired_told_) {
    paired_told_ = true;
    paired_due_ = true;
  }
}

void SetupFlow::ShowPairing(PairingStep step, std::optional<PairingNote> note) {
  SetupView next;
  next.page = SetupPage::kPairing;
  next.step = step;
  next.note = note;
  next.pairing = draft_;
  Show(std::move(next));
}

void SetupFlow::WipeCode() {
  Wipe(recovery_code_);
}

void SetupFlow::Deliver() {
  if (delivering_) {
    return;  // Told after the call in progress returns.
  }
  delivering_ = true;
  bool destroyed = false;
  // An outer guard (an input's) hears of the destruction too.
  bool* const outer = destroyed_;
  destroyed_ = &destroyed;
  while (true) {
    if (paired_due_) {
      // Before the listener: a listener that closes the setup at kDone
      // does not lose the unlock.
      paired_due_ = false;
      if (paired_) {
        const Paired paired = paired_;
        paired();
        if (destroyed) {
          if (outer) {
            *outer = true;
          }
          return;
        }
      }
      continue;
    }
    if (view_ == told_) {
      break;
    }
    told_ = view_;
    if (listener_) {
      // A copy: the call may destroy the flow, and |listener_| with it.
      const Listener listener = listener_;
      listener();
      if (destroyed) {
        if (outer) {
          *outer = true;
        }
        return;
      }
    }
  }
  destroyed_ = outer;
  delivering_ = false;
}

}  // namespace phi_datacore::sync
