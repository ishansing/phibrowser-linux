// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_SETUP_FLOW_H_
#define DATACORE_SYNC_SETUP_FLOW_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/sync_state.h"

// The setup of sync on this device: the wizard's state machine without pages or
// words. New account keys with their recovery code and its confirmation, or the
// join of an account whose keys another device made (by that account's recovery
// code or by another device's approval); then the registration of this device
// and the pairing: at once when the account holds nothing to choose, otherwise
// through the pairing pages, whose rows the core evaluates at every choice, or,
// with a replace context, first the sync method page that offers "Use your
// account's data" (FLOW:1008-1148; without the context Mac's flow shows no
// method page, FLOW:1109). It follows the reference host of the data core
// (Mac's data-core branch, MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715,
// Sources/DataCore/DataCoreSyncSetup.swift, "FLOW" below; its page
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift, "VIEW";
// the data core's Swift binding bindings/swift/Sources/PhiDataCore/
// AccountSession.swift, "SWIFT"; the data core's include/phi_core.h, "h").
//
// One flow per opened setup; the host destroys it when the setup closes or
// the mount ends, and with it a recovery code that a page held.
//
// One work of the core in flight at a time (the core answers a second step
// of the setup BUSY, phi_host.proto SetupState.busy). Steps that follow one
// another without a page between them run as one chain, as on Mac.
//
// No timer: the read of a request that waits for another device's approval,
// or of a request to start sync over that waits for its date, is the input
// Tick(), which the waiting page drives while it shows (view().polls; Mac's
// one loop, FLOW:640-657). No thread, lock or clock.
//
// Starting sync over (FLOW:694-883) needs a StartOverContext; the deletion
// (FinishStartOver) is sent only from the ready page's input, once per press.
//
// The replace needs a ReplaceContext: the host duties, the operation's bytes
// and the record (MACDC Sources/DataCore/ DataCoreReplace.swift, "REPL").
// ReplaceLocalData is sent only from the confirmation's input after the duties
// and the record's write, or again for the work a record keeps when the setup
// starts (FLOW:466-478). Every read and change of the record is answered later
// (OnReplaceRecordRead, OnReplaceRecordChanged), and the flow waits for it as
// for a work.
//
// The recovery code is a secret: the code of new keys is taken from the core
// right after its answer and lives only while the page kRecoveryCode shows
// (overwritten, then dropped, when the page changes and when the flow
// ends); a code the user types goes to the core through SubmitSecret and is
// not kept. No log line and no view field carries a code.

namespace phi_datacore::sync {

namespace host_v1 = phi_datacore::host_v1;

// The pages of the setup (FLOW:162-222 without the join notice).
enum class SetupPage {
  kChecking,
  kIntroduction,
  kRecoveryCode,
  kConfirmCode,
  kJoinMethod,
  kJoinCode,
  kWaitingForApproval,
  kApprovalDenied,
  kApprovalExpired,
  kWorking,
  kDone,
  // A join was cancelled; the view says whether the service keeps this
  // device among the account's devices.
  kCancelled,
  kProblem,
  // The pairing with choices (FLOW:201-202): view().step, note and
  // pairing say which page, what it notes and its rows. It shows only with
  // the rows (Mac shows progress without them, VIEW:220-225).
  kPairing,
  // Starting sync over (FLOW:188-200), only with a start-over context. The
  // explanation, with view().start_over_note after a sign-in that did not go
  // through.
  kStartOverExplanation,
  // The user's fresh sign-in runs (StartOverContext::begin_sign_in).
  kStartOverSigningIn,
  // The request waits for its date: view().execute_after_ms and
  // verification_code (empty after TOO_EARLY until the next read).
  kStartOverWaiting,
  // The date has come by this device's clock: FinishStartOver deletes the
  // account's synced data. view().verification_code.
  kStartOverReady,
  // How the request ended, or why it was not made: view().start_over_end,
  // with last_active_ms or execute_after_ms.
  kStartOverEnded,
  // The sync method (FLOW:203-205): Merge, or "Use your account's data", with
  // view().offer.
  kMethod,
  // The confirmation of the replace (FLOW:206-208): view().offer, and
  // view().plan_changed after the core said the page no longer held.
  kConfirmReplace,
  // The duties and the core's work run (FLOW:209-210). Cancel does nothing.
  kReplacing,
  // The data is replaced and a native Profile is not removed yet
  // (PROFILES_REMAIN, FLOW:211-213): RetryReplace sends the same work.
  kReplaceRetry,
  // The replace was not sent, or the core refused it (FLOW:214-215):
  // view().refusal. Nothing changed.
  kReplaceRefused,
  // Cancel closes the setup now (FLOW:968-1006 answering true). Every later
  // input does nothing.
  kClosed,
};

// A step that did not go through, with Retry (FLOW:103-137).
enum class SetupProblem {
  kNotSignedIn,
  kUnavailable,
  kDeviceKeyMissing,
  kDeviceKeyChanged,
  kBusy,
  kTooManyPending,
  kNotJoinable,
  // The request to start sync over was not made, or not as asked
  // (CONFLICT, DEVICE_KNOWN, NOT_OFFERED).
  kStartOverNotSent,
  // STALE_AUTHENTICATION after the second sign-in, or from a read.
  kStaleSignIn,
  // FinishStartOver went unanswered; Retry reads, never deletes.
  kStartOverNotFinished,
  // CancelStartOver went unanswered.
  kStartOverNotCancelled,
  kProfilesUnavailable,
  kProfileUnresolved,
  kFailed,
};

// The pages of the pairing with choices (FLOW:140-146).
enum class PairingStep {
  kProfiles,
  kSpaces,
  // What the chosen Spaces of the account overwrite, and Finish.
  kReview,
};

// What a pairing page says above its rows after the core answered
// (FLOW:148-160).
enum class PairingNote {
  // The choices are not a plan yet.
  kIncomplete,
  // The core refused a choice.
  kRefused,
  // What the user chose from no longer holds: the core reviewed again.
  kReviewedAgain,
  // A Profile that the pairing asked this device to make was not made; the
  // pairing was cancelled and reviewed again.
  kProfileNotCreated,
};

// Why the replace was not sent, or what the core refused (REPL:175-200).
enum class ReplaceRefusal {
  kNotCurrent,
  kImporting,
  kAgentRunning,
  kDefaultSpace,
  kWindowsStayed,
  kUnknown,
  kHistory,
  kPendingWork,
  kImportedData,
  kProfileNotDeletable,
};

// What the setup needs to offer the replace (REPL:248-253). Without it the
// flow offers no replace (FLOW:1109).
struct ReplaceContext {
  // The host duties before the work (REPL:202-245), given the native ids
  // of the Profiles the replace removes; nullopt when every duty is met,
  // the refusal otherwise. Synchronous: it may run the shell's code, and it
  // may destroy the flow.
  std::function<std::optional<ReplaceRefusal>(
      const std::vector<std::string>& removed_profiles)>
      duties;
  // 16 random bytes that name a new replace (FLOW:1042; the kernel has no
  // random source).
  std::function<std::string()> new_operation;
  // The record (ReplaceRecordStore): each call is answered later, never
  // inside it, by OnReplaceRecordRead (read) or OnReplaceRecordChanged
  // (write, remove). None of them may destroy the flow.
  std::function<void()> read_record;
  std::function<void(ReplaceRecord record)> write_record;
  std::function<void()> remove_record;
};

// What the explanation of starting over notes after a sign-in that did not
// go through (FLOW:87-91).
enum class StartOverNote {
  kSignInFailed,
  kWrongAccount,
};

// How a request to start sync over ended, or why it was not made
// (FLOW:71-85).
enum class StartOverEnd {
  // A device of the account was used recently (DEVICES_ACTIVE).
  kDevicesActive,
  // The service refused the deletion: a device was active since the
  // request (BLOCKED).
  kBlocked,
  // Another device's request waits (REQUEST_EXISTS).
  kRequestExists,
  kDenied,
  // It ran out unanswered; it can be asked again.
  kExpired,
};

// The user's fresh sign-in before asking to start over (FLOW:46-55).
enum class FreshSignInResult {
  // New credentials of the same account are stored.
  kSignedIn,
  // The user left the sign-in.
  kCancelled,
  // Another account signed in; nothing was stored.
  kWrongAccount,
  kFailed,
};

// What the setup needs to offer starting over (FLOW:57-67): the user's fresh
// sign-in. Without it nothing is offered (Mac: only builds that talk to the
// staging service, DataCoreSyncBackend.swift:27-47), and a store that holds
// a request shows kProblem(kFailed) (FLOW:772).
struct StartOverContext {
  // Begins the fresh sign-in numbered |attempt|; its result comes back
  // through SetupFlow::OnFreshSignIn(attempt, ...), later or from inside
  // this call. It must not destroy the flow.
  std::function<void(uint64_t attempt)> begin_sign_in;
  // Ends a sign-in that still waits. It must not destroy the flow.
  std::function<void()> cancel_sign_in;
};

// What the setup shows. Each field but |page| is the default outside the
// page it belongs to. The recovery code is not here: see recovery_code().
struct SetupView {
  SetupPage page = SetupPage::kChecking;
  // kConfirmCode, kJoinCode: the code typed last opened nothing.
  bool wrong_code = false;
  // kConfirmCode: the core still holds the code of new keys.
  bool can_show_again = false;
  // kWaitingForApproval, kStartOverWaiting, kStartOverReady: the code the
  // user compares on the approving device (no secret, phi_host.proto
  // JoinApproval, StartOverState).
  std::string verification_code;
  // kWaitingForApproval: when the request stops waiting, in milliseconds
  // since 1970; 0 while it is not known.
  int64_t expires_ms = 0;
  // kCancelled: the service keeps this device among the account's devices.
  bool device_stays = false;
  // kProblem.
  SetupProblem problem = SetupProblem::kFailed;
  // The waiting page reads its request at every Tick() (kWaitingForApproval,
  // kStartOverWaiting; FLOW:266-272).
  bool polls = false;
  // kJoinMethod: the third choice, starting over (FLOW:452-453).
  bool offers_start_over = false;
  // kStartOverExplanation.
  std::optional<StartOverNote> start_over_note;
  // In milliseconds since 1970, the service's: kStartOverWaiting, from when
  // the data may be deleted; kStartOverEnded with kRequestExists, the other
  // request's date (0 when the service named none).
  int64_t execute_after_ms = 0;
  // kStartOverEnded.
  StartOverEnd start_over_end = StartOverEnd::kDenied;
  // kStartOverEnded with kDevicesActive or kBlocked: when a device of the
  // account was last active, 0 when the service did not say.
  int64_t last_active_ms = 0;
  // kPairing: the step, the note (none: nullopt) and the rows. The rows show a
  // choice at once; |evaluating| while the core evaluates it (one evaluation at
  // a time).
  PairingStep step = PairingStep::kProfiles;
  std::optional<PairingNote> note;
  bool evaluating = false;
  std::optional<PairingDraft> pairing;
  // kMethod, kConfirmReplace: what the replace removes and brings.
  std::optional<ReplaceOffer> offer;
  // kConfirmReplace: shown again after PLAN_CHANGED.
  bool plan_changed = false;
  // kReplaceRefused.
  ReplaceRefusal refusal = ReplaceRefusal::kUnknown;

  bool operator==(const SetupView&) const = default;
};

class SetupFlow {
 public:
  using Submitted = SyncStateModel::Submitted;
  using SubmitStatus = SyncStateModel::SubmitStatus;
  // The mount's Submit, as SyncStateModel's: it never hands a Completed to
  // the flow before it returns.
  using Submit = SyncStateModel::Submit;
  // The submission of a work that carries a recovery code
  // (phi_core_submit_secret_v1): ConfirmRecovery or JoinWithRecovery. The
  // caller wipes nothing of |secret|; the flow keeps no copy of it.
  using SubmitSecret =
      std::function<Submitted(const host_v1::Submission& submission,
                              std::string_view secret)>;
  // The secret the Completed of |ticket| announced
  // (phi_core_take_secret_v1); nullopt or empty when none waits.
  using TakeSecret = std::function<std::optional<std::string>(uint64_t ticket)>;
  // The setup paired this device: called once per flow, after the view
  // became kDone. It may destroy the flow.
  using Paired = std::function<void()>;
  // Told once per change of view(), never from inside another call of the
  // listener. It may destroy the flow.
  using Listener = std::function<void()>;
  // One line for the host's log: a page's name or a failure, never a code
  // and nothing of the account.
  using Log = SyncStateModel::Log;

  // The English of Mac's catalog key sync.core.pairing.newProfileName
  // (FLOW:388-391); a host passes its own catalog's text.
  static constexpr char kDefaultNewProfileName[] = "Profile";

  // |store| is the mount's; |device_name| and |platform| are sent with the
  // registration and the joins; |new_profile_name| names a native Profile
  // made for a Profile of the account with a blank name, in the user's
  // language (phi_host.proto PairingChoices.new_profile_name); |start_over|
  // offers starting sync over (nullopt: Mac's nil, nothing offered);
  // |replace| offers "Use your account's data" (nullopt: no method page).
  SetupFlow(std::string store,
            std::string device_name,
            std::string platform,
            Submit submit,
            SubmitSecret submit_secret,
            TakeSecret take_secret,
            Paired paired,
            Log log,
            std::string new_profile_name = kDefaultNewProfileName,
            std::optional<StartOverContext> start_over = std::nullopt,
            std::optional<ReplaceContext> replace = std::nullopt);
  SetupFlow(const SetupFlow&) = delete;
  SetupFlow& operator=(const SetupFlow&) = delete;
  ~SetupFlow();

  void SetListener(Listener listener);

  // Each input acts only on the pages named; elsewhere, and while a work is
  // in flight, it does nothing (Cancel and UseRecoveryCode excepted: they
  // wait for the work's answer; and a pairing choice beside an evaluation).

  // Once, when the setup opens: where the setup stands.
  void Start();
  // kIntroduction: new account keys.
  void Begin();
  // kRecoveryCode: the user saved the code; it is dropped.
  void CodeSaved();
  // kConfirmCode while the core holds the code: the code page again.
  void ShowCodeAgain();
  // kConfirmCode: the code of new keys typed again.
  void Confirm(std::string_view code);
  // kJoinMethod, kApprovalDenied, kApprovalExpired: join by the account's
  // recovery code.
  void ChooseRecoveryCode();
  // The same pages: ask another device to approve this one.
  void RequestApproval();
  // kWaitingForApproval, kStartOverWaiting: one read of the request.
  void Tick();
  // kWaitingForApproval: the request is withdrawn, then the code is asked.
  void UseRecoveryCode();
  // kJoinCode: join with the account's recovery code.
  void Join(std::string_view code);
  // kProblem: where the setup stands now.
  void Retry();
  // Every page but kDone, kCancelled, kClosed and kReplacing.
  void Cancel();

  // The pairing pages (FLOW:892-966). A choice sets its row at once and has the
  // core evaluate the rows; while an evaluation runs, later choices wait and
  // one evaluation of the latest rows follows its answer. Nothing checks the
  // ids: the core refuses what its view does not name (CHOICES_REFUSED).
  //
  // kPairing: what a Profile of this device becomes.
  void ChooseProfile(const std::string& local, ProfileTarget target);
  // kPairing: what a Profile of the account becomes; nullopt removes the
  // row ("Not on this device").
  void ChooseAccountProfile(const std::string& account,
                            std::optional<AccountProfileTarget> target);
  // kPairing: what a Space of this device becomes.
  void ChooseSpace(const std::string& local, SpaceTarget target);
  // kPairing, steps profiles and spaces: the next step; nothing is sent.
  void PairingContinue();
  // kPairing, steps spaces and review: the step before; nothing is sent.
  void PairingBack();
  // kPairing, step review, no evaluation running: the confirmation with
  // exactly the rows.
  void FinishPairing();

  // Starting sync over (FLOW:694-883), with a start-over context only.
  //
  // kJoinMethod: the explanation; nothing is sent.
  void ShowStartOver();
  // kStartOverExplanation, kStartOverEnded: back to kJoinMethod.
  void LeaveStartOver();
  // kStartOverEnded with kExpired: the explanation.
  void StartOverAgain();
  // kStartOverExplanation: the fresh sign-in, then the request.
  void ContinueStartOver();
  // kStartOverSigningIn: the sign-in ends; its result is not taken.
  void CancelStartOverSignIn();
  // The result of the fresh sign-in |attempt|; dropped unless it is the
  // current attempt and kStartOverSigningIn shows.
  void OnFreshSignIn(uint64_t attempt, FreshSignInResult result);
  // kStartOverWaiting, kStartOverReady: the request is withdrawn.
  void CancelStartOverRequest();
  // kStartOverReady: the deletion, once per press. Nothing else ever sends
  // FinishStartOver (phi_host.proto FinishStartOver).
  void FinishStartOver();
  // "Use your account's data" (FLOW:1008-1148), with a replace context
  // only.
  //
  // kMethod: the pairing pages of the review (Merge).
  void ChooseMerge();
  // kMethod: the confirmation.
  void ChooseAccountData();
  // kConfirmReplace: kMethod. kReplaceRefused: kMethod when the method page
  // was shown, else where the setup stands.
  void BackToMethod();
  // kConfirmReplace with a replaceable offer: the duties, the record, then
  // ReplaceLocalData.
  void ConfirmReplace();
  // kReplaceRetry: where the setup stands, which sends the record's work
  // again.
  void RetryReplace();
  // The answers of the context's record calls; dropped unless the flow
  // waits for one.
  void OnReplaceRecordRead(const ReplaceRecordRead& read);
  void OnReplaceRecordChanged(bool done);

  // The core's notice (Event.start_over_notice): kStartOverWaiting,
  // kStartOverReady with nothing in flight: one read.
  void OnStartOverNotice();

  // False when |completed| is not the answer of the flow's work.
  bool OnCompleted(const host_v1::Completed& completed);

  const SetupView& view() const { return view_; }
  // The code of new keys, while the page is kRecoveryCode; empty otherwise.
  // Valid until the next input or OnCompleted.
  std::string_view recovery_code() const;

 private:
  // The works of the flow, each with the answer it expects.
  enum class Step {
    kInspect,
    kCreateKeys,
    kConfirmRecovery,
    kJoinWithRecovery,
    kJoinByApproval,
    kCheckApproval,
    kWithdraw,
    kRegister,
    kReview,
    kConfirmPairing,
    kCancelPairingAfterReview,
    kEvaluate,
    kConfirmPairingWithChoices,
    kCancelPairingThenReview,
    kCancelInspect,
    kCancelPairing,
    kCancelJoin,
    kStartOver,
    kReadStartOver,
    kCancelStartOver,
    kFinishStartOver,
    // The replace.
    kPreview,
    kReplace,
    kReoffer,
    kPairAfterReplace,
    kPairAfterReplaceAgain,
  };
  // What the flow waits for of the replace's record.
  enum class RecordWait {
    kNone,
    // The read at the start, after the inspect (FLOW:466-477).
    kStartRead,
    // The write of a new replace, before its send (FLOW:1042-1049).
    kWriteBeforeSend,
    // The change after an answer of ReplaceLocalData (REPL:77-87).
    kAfterReplacement,
    // The removal when the setup paired (FLOW:1306-1310).
    kRemoveAtPaired,
  };
  struct InFlight {
    uint64_t ticket = 0;
    Step step = Step::kInspect;
  };
  // An evaluation of the rows (FLOW:1261-1297): the rows as sent, what was
  // sent, how many evaluations followed the first, and the page to show.
  struct Evaluation {
    PairingDraft next;
    host_v1::PairingChoices sent;
    int again = 0;
    PairingStep step = PairingStep::kProfiles;
    std::optional<PairingNote> note;
  };

  static const char* StepName(Step step);
  // Why |completed| is no usable answer of |step|, for the log; nullptr
  // when it is one.
  static const char* FailureOf(Step step, const host_v1::Completed& completed);
  static size_t ExpectedAnswer(Step step);
  static bool IsCancelStep(Step step);
  static bool AnswerPairs(Step step, const host_v1::Completed& completed);

  // The steps.
  void DoStart();
  void CreateKeys();
  void Register();
  void BeginCancel();
  void CheckApproval();
  void Withdraw();
  // FLOW:739-752: the sign-in, then (on kSignedIn) the request.
  void SignInThenAsk(bool stale_retry_left);
  // FLOW:754-767.
  void Ask();
  // FLOW:771-782: one read; it never deletes.
  void ReadStartOver();
  // Calls |call| (a start-over callback) with the listener held back, so
  // that a result handed back from inside it is delivered afterwards.
  void CallOut(const std::function<void()>& call);
  void Review(std::optional<PairingNote> note);
  void Evaluate(PairingDraft draft,
                std::optional<PairingStep> step,
                std::optional<PairingNote> note);
  void SendEvaluation(host_v1::PairingChoices choices);
  // Sends the confirmation with the rows' choices (FLOW:933-937).
  void ConfirmChoices();
  // Finish was answered INCOMPLETE or REFUSED: the rows again, with |note|.
  void EvaluateConfirmed(PairingNote note);
  void CancelThenReview(PairingNote note);
  // Whether a choice acts now: on kPairing, beside nothing but an
  // evaluation, and no cancel waits.
  bool CanChoose() const;
  // Whether Continue, Back or Finish act now: on kPairing with nothing in
  // flight.
  bool CanTurnPage() const;
  // Shows |draft|, the rows with the new choice, and has them evaluated.
  void Chose(const PairingDraft& draft);
  // A work or a record call is in flight: inputs wait.
  bool Waiting() const;

  // The replace (FLOW:1008-1148).
  // The stage switch of an inspect's answer (FLOW:479-502).
  void TakeStage(const host_v1::SetupState& state);
  // Sends the work |record| names (FLOW:1059-1061).
  void SendReplace(const ReplaceRecord& record);
  // What the answer means once the record follows it (FLOW:1063-1081).
  void ActOnReplacement(host_v1::LocalReplacementOutcome outcome);
  // FLOW:1125-1148.
  void PairAfterReplace(const host_v1::PairingView& view);
  // The calls of the context: |wait| is what the answer continues.
  void AskRecord(RecordWait wait, const std::function<void()>& call);
  // The duties, with the flow's destruction inside them noticed; false
  // when the flow is gone.
  bool CallDuties(const std::vector<std::string>& profiles,
                  std::optional<ReplaceRefusal>& refusal);
  // ShowPaired's part after the record (FLOW:1299-1313).
  void Done();
  // The answers.
  void Take(Step step, const host_v1::Completed& completed);
  void TakeSetupState(const host_v1::SetupState& state);
  void TakeAccountKeys(const host_v1::AccountKeys& keys, uint64_t ticket);
  void TakeRecovery(const host_v1::RecoveryConfirmation& recovery);
  void TakeJoin(const host_v1::Join& join);
  void TakeApproval(const host_v1::JoinApproval& approval);
  void TakeWithdrawal(const host_v1::JoinCancellation& cancellation);
  void TakeRegistration(const host_v1::DeviceRegistration& registration);
  void TakeReview(const host_v1::PairingReview& review);
  void TakePairing(const host_v1::Pairing& pairing);
  void TakeEvaluation(const host_v1::PairingEvaluation& evaluation);
  void TakePairingWithChoices(const host_v1::Pairing& pairing);
  void TakeCancelInspect(const host_v1::SetupState& state);
  void TakeCancelJoin(const host_v1::JoinCancellation& cancellation);
  void TakeStartOver(Step step, const host_v1::StartOverState& state);
  void TakePreview(const host_v1::ReplacePreview& preview);
  void TakeReplacement(const host_v1::LocalReplacement& replacement);
  void TakeReoffer(const host_v1::ReplacePreview& preview);
  void TakePairAfterReplace(Step step,
                            const host_v1::PairingEvaluation& evaluation);

  // Sends |submission| for |step|; a submission the core did not accept
  // ends on kProblem(kFailed) (kClosed for the cancel's inspect).
  void Send(Step step, const host_v1::Submission& submission);
  void SendSecret(Step step,
                  const host_v1::Submission& submission,
                  std::string_view secret);
  void Sent(Step step, const Submitted& submitted);
  void Fail(Step step, const char* what);

  void Show(SetupView next);
  void ShowPage(SetupPage page);
  void ShowProblem(SetupProblem problem);
  void ShowPaired();
  void ShowPairing(PairingStep step, std::optional<PairingNote> note);
  void WipeCode();
  // Tells Paired and the listener what changed; the last thing each public
  // entry does, since either may destroy the flow.
  void Deliver();

  const std::string store_;
  const std::string device_name_;
  const std::string platform_;
  const Submit submit_;
  const SubmitSecret submit_secret_;
  const TakeSecret take_secret_;
  const Paired paired_;
  const Log log_;
  const std::string new_profile_name_;
  const std::optional<StartOverContext> start_over_;
  const std::optional<ReplaceContext> replace_;
  Listener listener_;

  SetupView view_;
  // The last view the listener was told of.
  SetupView told_;
  std::optional<InFlight> in_flight_;
  bool started_ = false;
  // The core still holds the code of new keys it handed out (FLOW:415).
  bool code_waits_in_core_ = false;
  // can_show_again of the confirmation page the typed code was sent from.
  bool confirm_can_show_again_ = false;
  // The code of new keys, while kRecoveryCode shows.
  std::string recovery_code_;
  // Cancel, or UseRecoveryCode during a read, pressed while a work was in
  // flight: they act when its answer arrives (this port's choice).
  bool cancel_pending_ = false;
  bool use_code_pending_ = false;
  // The rows of the pairing with choices (FLOW:"pairing"): from the review
  // that asked for choices until the next review, the pairing or the end of
  // a cancel.
  std::optional<PairingDraft> draft_;
  std::optional<Evaluation> evaluation_;
  // The note of the review in flight (FLOW:1207).
  std::optional<PairingNote> review_note_;
  // A choice made while an evaluation ran.
  bool choice_pending_ = false;
  // The replace (FLOW:413-424): the review the method page stands for, the
  // offer it showed last, and whether the core answered REPLACED.
  std::optional<host_v1::PairingView> method_view_;
  std::optional<ReplaceOffer> offer_;
  bool replaced_ = false;
  // The review whose offer the preview in flight asks for.
  std::optional<host_v1::PairingView> preview_view_;
  // The record's call the flow waits for, and what it continues with.
  RecordWait record_wait_ = RecordWait::kNone;
  // The inspect's answer that the start's read continues (kStartRead).
  host_v1::SetupState start_state_;
  // The work of the replace: its record, and the answer that waits for the
  // record's change (kAfterReplacement).
  ReplaceRecord replace_record_;
  host_v1::LocalReplacementOutcome replacement_ =
      host_v1::LocalReplacementOutcome::kUnspecified;
  // The rows of the pairing after a replace, between its two evaluations.
  std::optional<PairingDraft> after_replace_;
  // Mac's signInGeneration (FLOW:436-437): the current fresh sign-in.
  uint64_t sign_in_attempt_ = 0;
  // The request after the current sign-in may sign in once more after
  // STALE_AUTHENTICATION (FLOW:754-763).
  bool stale_retry_left_ = false;
  bool paired_told_ = false;
  bool paired_due_ = false;
  // Deliver's re-entrance guard, and the destructor's notice: points to
  // Deliver's local flag while it calls out.
  bool delivering_ = false;
  bool* destroyed_ = nullptr;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_SETUP_FLOW_H_
