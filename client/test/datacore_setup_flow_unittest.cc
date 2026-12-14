// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The setup flow of datacore/ over a scripted core. The
// contract is the data core's phi_host.proto and phi_core.h (the lock's
// source, pin 823f8e2: "proto:N", "h:N") and Mac's data-core branch
// (MACDC = phibrowser-mac origin/integration/phi-data-core 84ad0715):
// "FLOW:N" = Sources/DataCore/DataCoreSyncSetup.swift, "VIEW:N" =
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift,
// "PANE:N" = .../DataCoreSyncPaneView.swift, "SWIFT:N" = the core's
// bindings/swift/Sources/PhiDataCore/AccountSession.swift.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/setup_flow.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {

// Found by the test framework through the view's namespace.
void PrintTo(const SetupView& view, std::ostream* out) {
  *out << "page " << static_cast<int>(view.page) << " wrong " << view.wrong_code
       << " again " << view.can_show_again << " code '"
       << view.verification_code << "' expires " << view.expires_ms << " stays "
       << view.device_stays << " problem " << static_cast<int>(view.problem)
       << " polls " << view.polls << " step " << static_cast<int>(view.step)
       << " note "
       << (view.note ? std::to_string(static_cast<int>(*view.note)) : "-")
       << " evaluating " << view.evaluating << " offers "
       << view.offers_start_over << " so-note "
       << (view.start_over_note
               ? std::to_string(static_cast<int>(*view.start_over_note))
               : "-")
       << " after " << view.execute_after_ms << " end "
       << static_cast<int>(view.start_over_end) << " active "
       << view.last_active_ms << " rows "
       << (view.pairing
               ? std::to_string(view.pairing->profiles.size()) + "/" +
                     std::to_string(view.pairing->account_profiles.size()) +
                     "/" + std::to_string(view.pairing->spaces.size()) +
                     (view.pairing->options ? " evaluated" : "")
               : "none");
}

namespace {

constexpr char kStore[] = "store-1";
constexpr char kName[] = "host-1";
constexpr char kPlatform[] = "linux";

using Status = SetupFlow::SubmitStatus;
using Stage = host_v1::SetupStage;
using Keys = host_v1::AccountKeysState;
using RecoveryOut = host_v1::RecoveryOutcome;
using JoinOut = host_v1::JoinOutcome;
using ApprovalOut = host_v1::JoinApprovalOutcome;
using CancelOut = host_v1::JoinCancellationOutcome;
using RegisterOut = host_v1::DeviceRegistrationOutcome;
using ReviewState = host_v1::PairingReviewState;
using PairingOut = host_v1::PairingOutcome;
using PairingCancelOut = host_v1::PairingCancellationOutcome;
using EvaluationState = host_v1::PairingEvaluationState;
using StartOverOut = host_v1::StartOverOutcome;

// What the flow submitted, in a form a test compares.
struct Sent {
  enum class Kind {
    kInspectSetup,
    kCreateAccountKeys,
    kConfirmRecovery,
    kJoinWithRecovery,
    kJoinByApproval,
    kCheckJoinApproval,
    kCancelJoin,
    kRegisterDevice,
    kReviewPairing,
    kConfirmPairing,
    kCancelPairing,
    kEvaluatePairing,
    kStartOver,
    kReadStartOver,
    kCancelStartOver,
    kFinishStartOver,
    kOther,
  };
  Kind kind = Kind::kOther;
  std::string store;
  std::string name;
  std::string platform;
  // ConfirmPairing: whether |choices| is present.
  bool choices = false;
  // Set when the submission went through SubmitSecret.
  std::optional<std::string> secret;

  bool operator==(const Sent&) const = default;
};

const char* KindName(Sent::Kind kind) {
  switch (kind) {
    case Sent::Kind::kInspectSetup:
      return "inspect_setup";
    case Sent::Kind::kCreateAccountKeys:
      return "create_account_keys";
    case Sent::Kind::kConfirmRecovery:
      return "confirm_recovery";
    case Sent::Kind::kJoinWithRecovery:
      return "join_with_recovery";
    case Sent::Kind::kJoinByApproval:
      return "join_by_approval";
    case Sent::Kind::kCheckJoinApproval:
      return "check_join_approval";
    case Sent::Kind::kCancelJoin:
      return "cancel_join";
    case Sent::Kind::kRegisterDevice:
      return "register_device";
    case Sent::Kind::kReviewPairing:
      return "review_pairing";
    case Sent::Kind::kConfirmPairing:
      return "confirm_pairing";
    case Sent::Kind::kCancelPairing:
      return "cancel_pairing";
    case Sent::Kind::kEvaluatePairing:
      return "evaluate_pairing";
    case Sent::Kind::kStartOver:
      return "start_over";
    case Sent::Kind::kReadStartOver:
      return "read_start_over";
    case Sent::Kind::kCancelStartOver:
      return "cancel_start_over";
    case Sent::Kind::kFinishStartOver:
      return "finish_start_over";
    case Sent::Kind::kOther:
      return "other";
  }
  return "";
}

void PrintTo(const Sent& sent, std::ostream* out) {
  *out << KindName(sent.kind) << "{" << sent.store << ", " << sent.name << ", "
       << sent.platform << (sent.choices ? ", choices" : "")
       << (sent.secret ? ", secret " + *sent.secret : std::string()) << "}";
}

Sent Plain(Sent::Kind kind) {
  return {kind, kStore, "", "", false, std::nullopt};
}

Sent Named(Sent::Kind kind) {
  return {kind, kStore, kName, kPlatform, false, std::nullopt};
}

const Sent kInspect = Plain(Sent::Kind::kInspectSetup);
const Sent kCreateKeys = Plain(Sent::Kind::kCreateAccountKeys);
const Sent kCheck = Plain(Sent::Kind::kCheckJoinApproval);
const Sent kCancelJoin = Plain(Sent::Kind::kCancelJoin);
const Sent kReview = Plain(Sent::Kind::kReviewPairing);
const Sent kConfirmPairing = Plain(Sent::Kind::kConfirmPairing);
const Sent kCancelPairing = Plain(Sent::Kind::kCancelPairing);
const Sent kRegister = Named(Sent::Kind::kRegisterDevice);
const Sent kJoinByApproval = Named(Sent::Kind::kJoinByApproval);
const Sent kStartOver = Named(Sent::Kind::kStartOver);
const Sent kReadStartOver = Plain(Sent::Kind::kReadStartOver);
const Sent kCancelStartOver = Plain(Sent::Kind::kCancelStartOver);
const Sent kFinishStartOver = Plain(Sent::Kind::kFinishStartOver);
// EvaluatePairing and ConfirmPairing with choices present.
const Sent kEvaluate = {
    Sent::Kind::kEvaluatePairing, kStore, "", "", true, std::nullopt};
const Sent kConfirmWithChoices = {
    Sent::Kind::kConfirmPairing, kStore, "", "", true, std::nullopt};

Sent ConfirmWith(std::string secret) {
  Sent sent = Plain(Sent::Kind::kConfirmRecovery);
  sent.secret = std::move(secret);
  return sent;
}

Sent JoinWith(std::string secret) {
  Sent sent = Named(Sent::Kind::kJoinWithRecovery);
  sent.secret = std::move(secret);
  return sent;
}

Sent Describe(const host_v1::Submission& submission) {
  using S = host_v1::Submission;
  const auto& work = submission.work;
  if (const auto* w = std::get_if<S::kInspectSetup>(&work)) {
    return {Sent::Kind::kInspectSetup, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kCreateAccountKeys>(&work)) {
    return {Sent::Kind::kCreateAccountKeys, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kConfirmRecovery>(&work)) {
    return {Sent::Kind::kConfirmRecovery, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kJoinWithRecovery>(&work)) {
    return {Sent::Kind::kJoinWithRecovery,
            w->store,
            w->name,
            w->platform,
            false,
            {}};
  }
  if (const auto* w = std::get_if<S::kJoinByApproval>(&work)) {
    return {
        Sent::Kind::kJoinByApproval, w->store, w->name, w->platform, false, {}};
  }
  if (const auto* w = std::get_if<S::kCheckJoinApproval>(&work)) {
    return {Sent::Kind::kCheckJoinApproval, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kCancelJoin>(&work)) {
    return {Sent::Kind::kCancelJoin, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kRegisterDevice>(&work)) {
    return {
        Sent::Kind::kRegisterDevice, w->store, w->name, w->platform, false, {}};
  }
  if (const auto* w = std::get_if<S::kReviewPairing>(&work)) {
    return {Sent::Kind::kReviewPairing, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kConfirmPairing>(&work)) {
    return {Sent::Kind::kConfirmPairing, w->store, "", "",
            w->choices.has_value(),      {}};
  }
  if (const auto* w = std::get_if<S::kCancelPairing>(&work)) {
    return {Sent::Kind::kCancelPairing, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kEvaluatePairing>(&work)) {
    return {Sent::Kind::kEvaluatePairing, w->store, "", "",
            w->choices.has_value(),       {}};
  }
  if (const auto* w = std::get_if<S::kStartOver>(&work)) {
    return {Sent::Kind::kStartOver, w->store, w->name, w->platform, false, {}};
  }
  if (const auto* w = std::get_if<S::kReadStartOver>(&work)) {
    return {Sent::Kind::kReadStartOver, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kCancelStartOver>(&work)) {
    return {Sent::Kind::kCancelStartOver, w->store, "", "", false, {}};
  }
  if (const auto* w = std::get_if<S::kFinishStartOver>(&work)) {
    return {Sent::Kind::kFinishStartOver, w->store, "", "", false, {}};
  }
  return {};
}

// Records each submission the core accepted (and through which call),
// answers each from a queue of statuses (accepted when it is empty), and
// hands out a scripted secret to TakeSecret.
struct ScriptedCore {
  std::vector<Sent> sent;
  // The accepted submissions as given.
  std::vector<host_v1::Submission> submissions;
  std::vector<uint64_t> tickets;
  int attempts = 0;
  std::deque<Status> answers;
  uint64_t next_ticket = 100;
  std::vector<uint64_t> taken;
  std::optional<std::string> secret;
  std::vector<std::string> log;

  Status Next() {
    ++attempts;
    if (answers.empty()) {
      return Status::kAccepted;
    }
    const Status status = answers.front();
    answers.pop_front();
    return status;
  }

  SetupFlow::Submitted Accept(Sent described) {
    sent.push_back(std::move(described));
    tickets.push_back(next_ticket);
    return {Status::kAccepted, next_ticket++};
  }

  SetupFlow::Submitted Submit(const host_v1::Submission& submission) {
    const Status status = Next();
    if (status != Status::kAccepted) {
      return {status, 0};
    }
    submissions.push_back(submission);
    return Accept(Describe(submission));
  }

  SetupFlow::Submitted SubmitSecret(const host_v1::Submission& submission,
                                    std::string_view secret_text) {
    const Status status = Next();
    if (status != Status::kAccepted) {
      return {status, 0};
    }
    submissions.push_back(submission);
    Sent described = Describe(submission);
    described.secret = std::string(secret_text);
    return Accept(std::move(described));
  }

  std::optional<std::string> TakeSecret(uint64_t ticket) {
    taken.push_back(ticket);
    return secret;
  }
};

template <size_t I, typename T>
host_v1::Completed Answer(uint64_t ticket, T value) {
  host_v1::Completed completed;
  completed.ticket = ticket;
  completed.result.emplace<I>(std::move(value));
  return completed;
}

host_v1::SetupState StageOf(Stage stage) {
  host_v1::SetupState state;
  state.stage = stage;
  return state;
}

// A flow over a scripted core, with what the listener saw.
struct Harness {
  ScriptedCore core;
  std::unique_ptr<SetupFlow> flow;
  std::vector<SetupView> told;
  int paired = 0;
  // The page when Paired was called.
  std::optional<SetupPage> paired_on;

  // The fresh sign-ins the flow began (their attempt numbers), and how often
  // it ended one (the context's fakes).
  std::vector<uint64_t> sign_ins;
  int sign_in_cancels = 0;
  // When set, begin_sign_in answers from inside the call.
  std::optional<FreshSignInResult> answer_at_once;

  Harness() : Harness(std::nullopt) {}
  // With |new_profile_name|, the flow is made with it; without, with the
  // constructor's default. With |start_over|, the flow offers starting over
  // through the fakes above.
  explicit Harness(std::optional<std::string> new_profile_name,
                   bool start_over = false) {
    auto submit = [this](const host_v1::Submission& submission) {
      return core.Submit(submission);
    };
    auto submit_secret = [this](const host_v1::Submission& submission,
                                std::string_view secret) {
      return core.SubmitSecret(submission, secret);
    };
    auto take = [this](uint64_t ticket) { return core.TakeSecret(ticket); };
    auto paired_call = [this] {
      ++paired;
      paired_on = flow->view().page;
    };
    auto log = [this](const std::string& line) { core.log.push_back(line); };
    if (start_over) {
      StartOverContext context;
      context.begin_sign_in = [this](uint64_t attempt) {
        sign_ins.push_back(attempt);
        if (answer_at_once) {
          flow->OnFreshSignIn(attempt, *answer_at_once);
        }
      };
      context.cancel_sign_in = [this] { ++sign_in_cancels; };
      flow = std::make_unique<SetupFlow>(
          kStore, kName, kPlatform, submit, submit_secret, take, paired_call,
          log, SetupFlow::kDefaultNewProfileName, std::move(context));
    } else if (new_profile_name) {
      flow = std::make_unique<SetupFlow>(kStore, kName, kPlatform, submit,
                                         submit_secret, take, paired_call, log,
                                         *new_profile_name);
    } else {
      flow = std::make_unique<SetupFlow>(kStore, kName, kPlatform, submit,
                                         submit_secret, take, paired_call, log);
    }
    flow->SetListener([this] { told.push_back(flow->view()); });
  }

  // The ticket of the last accepted submission (0 before the first).
  uint64_t last() const {
    return core.tickets.empty() ? 0 : core.tickets.back();
  }
  Sent last_sent() const {
    return core.sent.empty() ? Sent() : core.sent.back();
  }
  const SetupView& view() const { return flow->view(); }
  // The submissions after the first |count|.
  std::vector<Sent> sent_since(size_t count) const {
    return {std::next(core.sent.begin(), static_cast<std::ptrdiff_t>(count)),
            core.sent.end()};
  }

  bool AnswerState(host_v1::SetupState state) {
    return flow->OnCompleted(
        Answer<host_v1::Completed::kSetupState>(last(), std::move(state)));
  }
  bool AnswerStage(Stage stage) { return AnswerState(StageOf(stage)); }
  bool AnswerKeys(Keys state) {
    host_v1::AccountKeys keys;
    keys.state = state;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kAccountKeys>(last(), keys));
  }
  bool AnswerRecovery(RecoveryOut outcome) {
    host_v1::RecoveryConfirmation recovery;
    recovery.outcome = outcome;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kRecovery>(last(), recovery));
  }
  bool AnswerJoin(JoinOut outcome) {
    host_v1::Join join;
    join.outcome = outcome;
    return flow->OnCompleted(Answer<host_v1::Completed::kJoin>(last(), join));
  }
  bool AnswerApproval(ApprovalOut outcome,
                      std::string code = "",
                      int64_t expires_ms = 0) {
    host_v1::JoinApproval approval;
    approval.outcome = outcome;
    approval.verification_code = std::move(code);
    approval.expires_ms = expires_ms;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kJoinApproval>(last(), approval));
  }
  bool AnswerCancelJoin(CancelOut outcome, bool device_registered = false) {
    host_v1::JoinCancellation cancellation;
    cancellation.outcome = outcome;
    cancellation.device_registered = device_registered;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kJoinCancellation>(last(), cancellation));
  }
  bool AnswerRegister(RegisterOut outcome) {
    host_v1::DeviceRegistration registration;
    registration.outcome = outcome;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kDeviceRegistration>(last(), registration));
  }
  bool AnswerReview(ReviewState state) {
    host_v1::PairingReview review;
    review.state = state;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kPairingReview>(last(), review));
  }
  bool AnswerReviewWith(ReviewState state, host_v1::PairingView view) {
    host_v1::PairingReview review;
    review.state = state;
    review.view = std::move(view);
    return flow->OnCompleted(
        Answer<host_v1::Completed::kPairingReview>(last(), review));
  }
  bool AnswerEvaluation(EvaluationState state,
                        std::optional<host_v1::PairingOptions> options = {}) {
    host_v1::PairingEvaluation evaluation;
    evaluation.state = state;
    evaluation.options = std::move(options);
    return flow->OnCompleted(
        Answer<host_v1::Completed::kPairingEvaluation>(last(), evaluation));
  }
  // The choices of the last accepted EvaluatePairing or ConfirmPairing;
  // nullopt when it carried none, or was neither.
  std::optional<host_v1::PairingChoices> last_choices() const {
    if (core.submissions.empty()) {
      return std::nullopt;
    }
    const auto& work = core.submissions.back().work;
    if (const auto* w =
            std::get_if<host_v1::Submission::kEvaluatePairing>(&work)) {
      return w->choices;
    }
    if (const auto* w =
            std::get_if<host_v1::Submission::kConfirmPairing>(&work)) {
      return w->choices;
    }
    return std::nullopt;
  }
  bool AnswerPairing(PairingOut outcome) {
    host_v1::Pairing pairing;
    pairing.outcome = outcome;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kPairing>(last(), pairing));
  }
  bool AnswerCancelPairing(PairingCancelOut outcome) {
    host_v1::PairingCancellation cancellation;
    cancellation.outcome = outcome;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kPairingCancellation>(last(), cancellation));
  }
  bool AnswerStartOver(StartOverOut outcome,
                       int64_t execute_after_ms = 0,
                       std::string code = "",
                       int64_t last_active_ms = 0) {
    host_v1::StartOverState state;
    state.outcome = outcome;
    state.execute_after_ms = execute_after_ms;
    state.verification_code = std::move(code);
    state.last_active_ms = last_active_ms;
    return flow->OnCompleted(
        Answer<host_v1::Completed::kStartOver>(last(), state));
  }
  // The result of the last fresh sign-in begun.
  void SignedIn(FreshSignInResult result = FreshSignInResult::kSignedIn) {
    flow->OnFreshSignIn(sign_ins.empty() ? 0 : sign_ins.back(), result);
  }
  // An answer of the failed kind (or another of the four that end a work).
  bool AnswerEnded(size_t kind) {
    host_v1::Completed completed;
    completed.ticket = last();
    switch (kind) {
      case host_v1::Completed::kFailed:
        completed.result.emplace<host_v1::Completed::kFailed>();
        break;
      case host_v1::Completed::kCancelled:
        completed.result.emplace<host_v1::Completed::kCancelled>();
        break;
      case host_v1::Completed::kInterrupted:
        completed.result.emplace<host_v1::Completed::kInterrupted>();
        break;
      case host_v1::Completed::kRetired:
        completed.result.emplace<host_v1::Completed::kRetired>();
        break;
      default:
        completed.result.emplace<host_v1::Completed::kSyncUnlock>();
        break;
    }
    return flow->OnCompleted(completed);
  }

  // Routes to the pages the tests start from.
  void ToIntroduction() {
    flow->Start();
    AnswerStage(Stage::kNotBegun);
  }
  void ToRecoveryCode(std::string code = "SECRET-CODE") {
    core.secret = std::move(code);
    flow->Start();
    AnswerStage(Stage::kRecoveryCode);
    AnswerKeys(Keys::kRecoveryCode);
  }
  // kConfirmCode with can_show_again true.
  void ToConfirmCode() {
    ToRecoveryCode();
    flow->CodeSaved();
  }
  void ToJoinMethod() {
    flow->Start();
    AnswerStage(Stage::kJoinRequired);
    AnswerKeys(Keys::kJoinRequired);
  }
  void ToJoinCode() {
    ToJoinMethod();
    flow->ChooseRecoveryCode();
  }
  void ToWaiting(int64_t expires_ms = 5000) {
    ToJoinMethod();
    flow->RequestApproval();
    AnswerApproval(ApprovalOut::kWaiting, "ABCD-1234", expires_ms);
  }
  void ToProblem() {
    flow->Start();
    host_v1::SetupState state = StageOf(Stage::kNotBegun);
    state.busy = true;
    AnswerState(state);
  }
  // A RegisterDevice in flight, after a confirmed code.
  void ToRegistering() {
    ToConfirmCode();
    flow->Confirm("code-1");
    AnswerRecovery(RecoveryOut::kConfirmed);
  }
  // A ReviewPairing in flight.
  void ToReviewing() {
    ToRegistering();
    AnswerRegister(RegisterOut::kRegistered);
  }
};

SetupView Page(SetupPage page) {
  SetupView view;
  view.page = page;
  view.polls = page == SetupPage::kWaitingForApproval;
  return view;
}

SetupView Problem(SetupProblem problem) {
  SetupView view = Page(SetupPage::kProblem);
  view.problem = problem;
  return view;
}

SetupView ConfirmCode(bool wrong, bool again) {
  SetupView view = Page(SetupPage::kConfirmCode);
  view.wrong_code = wrong;
  view.can_show_again = again;
  return view;
}

SetupView JoinCode(bool wrong) {
  SetupView view = Page(SetupPage::kJoinCode);
  view.wrong_code = wrong;
  return view;
}

SetupView Waiting(std::string code, int64_t expires_ms) {
  SetupView view = Page(SetupPage::kWaitingForApproval);
  view.verification_code = std::move(code);
  view.expires_ms = expires_ms;
  return view;
}

SetupView Cancelled(bool stays) {
  SetupView view = Page(SetupPage::kCancelled);
  view.device_stays = stays;
  return view;
}

// --- Where the setup stands (FLOW:460-506) ---

TEST(DatacoreSetupFlowTest, StartInspectsTheSetup) {
  // Mac: FLOW:461-464.
  Harness h;
  h.flow->Start();
  EXPECT_EQ(Page(SetupPage::kChecking), h.view());
  EXPECT_EQ(std::vector<Sent>{kInspect}, h.core.sent);
}

TEST(DatacoreSetupFlowTest, EachStageGoesOnWhereItStands) {
  // Mac: FLOW:479-502, :771-772 (START_OVER_PENDING without a start-over
  // context; with one: StartOnAPendingRequestReadsIt).
  struct Row {
    Stage stage;
    SetupView view;
    std::vector<Sent> then;
    int paired;
  };
  const Row rows[] = {
      {Stage::kNotBegun, Page(SetupPage::kIntroduction), {}, 0},
      {Stage::kRecoveryCode, Page(SetupPage::kWorking), {kCreateKeys}, 0},
      {Stage::kConfirmRecovery, ConfirmCode(false, false), {}, 0},
      {Stage::kKeysConfirmed, Page(SetupPage::kWorking), {kRegister}, 0},
      {Stage::kJoined, Page(SetupPage::kWorking), {kRegister}, 0},
      {Stage::kPairingStaged, Page(SetupPage::kWorking), {kRegister}, 0},
      {Stage::kJoinRequired, Page(SetupPage::kWorking), {kCreateKeys}, 0},
      {Stage::kRevoked, Page(SetupPage::kWorking), {kCreateKeys}, 0},
      {Stage::kPaired, Page(SetupPage::kDone), {}, 1},
      {Stage::kAwaitingApproval, Waiting("ABCD-1234", 0), {kCheck}, 0},
      {Stage::kStartOverPending, Problem(SetupProblem::kFailed), {}, 0},
      {Stage::kUnspecified, Problem(SetupProblem::kFailed), {}, 0},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.stage));
    Harness h;
    h.flow->Start();
    host_v1::SetupState state = StageOf(row.stage);
    if (row.stage == Stage::kAwaitingApproval) {
      state.verification_code = "ABCD-1234";
    }
    EXPECT_TRUE(h.AnswerState(state));
    EXPECT_EQ(row.view, h.view());
    std::vector<Sent> sent{kInspect};
    sent.insert(sent.end(), row.then.begin(), row.then.end());
    EXPECT_EQ(sent, h.core.sent);
    EXPECT_EQ(row.paired, h.paired);
  }
}

TEST(DatacoreSetupFlowTest, ABusySetupIsAProblem) {
  // Mac: FLOW:465; Core: proto:4255-4257.
  Harness h;
  h.ToProblem();
  EXPECT_EQ(Problem(SetupProblem::kBusy), h.view());
  EXPECT_EQ(std::vector<Sent>{kInspect}, h.core.sent);
}

// The problem page is logged with its
// problem's case name. Mac: DataCoreSyncSetup.swift:251 (logName,
// "problem(\(problem))"; DataCoreSetupProblem has no payloads, :103-138).
TEST(DatacoreSetupFlowTest, TheProblemPageIsLoggedWithItsProblem) {
  Harness h;
  h.ToProblem();
  ASSERT_EQ(Problem(SetupProblem::kBusy), h.view());
  EXPECT_EQ(1, std::count(h.core.log.begin(), h.core.log.end(),
                          "[setup] page problem(busy)"));
}

// --- New keys and their recovery code (FLOW:508-546, :1152-1178) ---

TEST(DatacoreSetupFlowTest, EachKeysStateShowsItsPage) {
  // Mac: FLOW:1159-1174; Linux-differs: JOIN_REQUIRED goes to the join
  // method, no notice; START_OVER_PENDING is kFailed in a flow
  // without a start-over context, as Mac's (FLOW:1172, :771-772; with one:
  // StartOnAPendingRequestReadsIt).
  struct Row {
    Keys state;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {Keys::kConfirmRecovery, ConfirmCode(false, false), {}},
      {Keys::kConfirmed, Page(SetupPage::kWorking), {kRegister}},
      {Keys::kJoinRequired, Page(SetupPage::kJoinMethod), {}},
      {Keys::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}},
      {Keys::kUnavailable, Problem(SetupProblem::kUnavailable), {}},
      {Keys::kDeviceKeyMissing, Problem(SetupProblem::kDeviceKeyMissing), {}},
      {Keys::kBusy, Problem(SetupProblem::kBusy), {}},
      {Keys::kStartOverPending, Problem(SetupProblem::kFailed), {}},
      {Keys::kUnspecified, Problem(SetupProblem::kFailed), {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.state));
    Harness h;
    h.ToIntroduction();
    h.flow->Begin();
    EXPECT_TRUE(h.AnswerKeys(row.state));
    EXPECT_EQ(row.view, h.view());
    std::vector<Sent> sent{kInspect, kCreateKeys};
    sent.insert(sent.end(), row.then.begin(), row.then.end());
    EXPECT_EQ(sent, h.core.sent);
    EXPECT_TRUE(h.core.taken.empty());
    EXPECT_TRUE(h.flow->recovery_code().empty());
  }
  // RECOVERY_CODE: the code is taken once, under that answer's ticket
  // (h:182-197, "right after the answer"), and shown.
  Harness h;
  h.core.secret = "SECRET-CODE";
  h.ToIntroduction();
  h.flow->Begin();
  const uint64_t ticket = h.last();
  EXPECT_TRUE(h.AnswerKeys(Keys::kRecoveryCode));
  EXPECT_EQ(Page(SetupPage::kRecoveryCode), h.view());
  EXPECT_EQ("SECRET-CODE", h.flow->recovery_code());
  EXPECT_EQ(std::vector<uint64_t>{ticket}, h.core.taken);
}

TEST(DatacoreSetupFlowTest, ARecoveryCodeWithoutTheSecretIsAFailure) {
  // Mac: FLOW:1161.
  for (const std::optional<std::string>& secret :
       {std::optional<std::string>(), std::optional<std::string>("")}) {
    SCOPED_TRACE(secret.has_value());
    Harness h;
    h.core.secret = secret;
    h.ToIntroduction();
    h.flow->Begin();
    EXPECT_TRUE(h.AnswerKeys(Keys::kRecoveryCode));
    EXPECT_EQ(Problem(SetupProblem::kFailed), h.view());
    EXPECT_TRUE(h.flow->recovery_code().empty());
  }
}

TEST(DatacoreSetupFlowTest, BeginOnlyFromTheIntroduction) {
  // Mac: FLOW:510, offered on the introduction only (VIEW:123-133);
  // Choice: the guard.
  Harness h;
  h.ToIntroduction();
  h.flow->Begin();
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ((std::vector<Sent>{kInspect, kCreateKeys}), h.core.sent);

  Harness method;
  method.ToJoinMethod();
  const size_t before = method.core.sent.size();
  method.flow->Begin();
  EXPECT_EQ(Page(SetupPage::kJoinMethod), method.view());
  EXPECT_EQ(before, method.core.sent.size());

  Harness problem;
  problem.ToProblem();
  problem.flow->Begin();
  EXPECT_EQ(Problem(SetupProblem::kBusy), problem.view());
  EXPECT_EQ(std::vector<Sent>{kInspect}, problem.core.sent);
}

TEST(DatacoreSetupFlowTest, SavingTheCodeDropsIt) {
  // Mac: FLOW:513-516; the code lives only on its page (FLOW:166-169).
  Harness h;
  h.ToRecoveryCode();
  h.flow->CodeSaved();
  EXPECT_EQ(ConfirmCode(false, true), h.view());
  EXPECT_TRUE(h.flow->recovery_code().empty());

  Harness intro;
  intro.ToIntroduction();
  intro.flow->CodeSaved();
  EXPECT_EQ(Page(SetupPage::kIntroduction), intro.view());
}

TEST(DatacoreSetupFlowTest, TheCodeIsShownAgainOnlyWhileTheCoreHoldsIt) {
  // Mac: FLOW:519-522; a stage CONFIRM_RECOVERY shows the page without it
  // (FLOW:482).
  Harness h;
  h.ToConfirmCode();
  h.flow->ShowCodeAgain();
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ(kCreateKeys, h.last_sent());
  h.AnswerKeys(Keys::kRecoveryCode);
  EXPECT_EQ("SECRET-CODE", h.flow->recovery_code());

  Harness stage;
  stage.flow->Start();
  stage.AnswerStage(Stage::kConfirmRecovery);
  stage.flow->ShowCodeAgain();
  EXPECT_EQ(ConfirmCode(false, false), stage.view());
  EXPECT_EQ(std::vector<Sent>{kInspect}, stage.core.sent);
}

TEST(DatacoreSetupFlowTest, TheConfirmationTravelsAsASecret) {
  // Mac: FLOW:525-529; Core: h:171-180 (only through the secret call).
  Harness h;
  h.ToConfirmCode();
  h.flow->Confirm("code-1");
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ(ConfirmWith("code-1"), h.last_sent());
}

TEST(DatacoreSetupFlowTest, EachRecoveryOutcomeShowsItsPage) {
  // Mac: FLOW:529-542; Linux-differs: JOIN_REQUIRED.
  struct Row {
    RecoveryOut outcome;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {RecoveryOut::kConfirmed, Page(SetupPage::kWorking), {kRegister}},
      {RecoveryOut::kWrongCode, ConfirmCode(true, true), {}},
      {RecoveryOut::kNothingToConfirm, Page(SetupPage::kChecking), {kInspect}},
      {RecoveryOut::kJoinRequired, Page(SetupPage::kJoinMethod), {}},
      {RecoveryOut::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}},
      {RecoveryOut::kUnavailable, Problem(SetupProblem::kUnavailable), {}},
      {RecoveryOut::kDeviceKeyMissing,
       Problem(SetupProblem::kDeviceKeyMissing),
       {}},
      {RecoveryOut::kDeviceKeyChanged,
       Problem(SetupProblem::kDeviceKeyChanged),
       {}},
      {RecoveryOut::kBusy, Problem(SetupProblem::kBusy), {}},
      {RecoveryOut::kUnspecified, Problem(SetupProblem::kFailed), {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    h.ToConfirmCode();
    h.flow->Confirm("code-1");
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerRecovery(row.outcome));
    EXPECT_EQ(row.view, h.view());
    const std::vector<Sent> then = h.sent_since(before);
    EXPECT_EQ(row.then, then);
  }
  // A wrong code keeps can_show_again as it was: false after a stage
  // CONFIRM_RECOVERY.
  Harness stage;
  stage.flow->Start();
  stage.AnswerStage(Stage::kConfirmRecovery);
  stage.flow->Confirm("code-1");
  stage.AnswerRecovery(RecoveryOut::kWrongCode);
  EXPECT_EQ(ConfirmCode(true, false), stage.view());
  // After CONFIRMED the core no longer holds the code: a later stage
  // CONFIRM_RECOVERY (the registration's restart) offers no show again.
  Harness confirmed;
  confirmed.ToRegistering();
  confirmed.AnswerRegister(RegisterOut::kConfirmRecovery);
  confirmed.AnswerStage(Stage::kConfirmRecovery);
  EXPECT_EQ(ConfirmCode(false, false), confirmed.view());
}

TEST(DatacoreSetupFlowTest, JoinRequiredGoesToTheJoinMethod) {
  // Linux-differs: where Mac shows the join notice (FLOW:535,
  // :1166, :1187) this flow shows what Mac shows after its Continue, the
  // join method (FLOW:549-552).
  Harness keys;
  keys.ToIntroduction();
  keys.flow->Begin();
  keys.AnswerKeys(Keys::kJoinRequired);
  EXPECT_EQ(Page(SetupPage::kJoinMethod), keys.view());
  EXPECT_EQ((std::vector<Sent>{kInspect, kCreateKeys}), keys.core.sent);

  Harness recovery;
  recovery.ToConfirmCode();
  recovery.flow->Confirm("code-1");
  const size_t sent = recovery.core.sent.size();
  recovery.AnswerRecovery(RecoveryOut::kJoinRequired);
  EXPECT_EQ(Page(SetupPage::kJoinMethod), recovery.view());
  EXPECT_EQ(sent, recovery.core.sent.size());

  Harness registration;
  registration.ToRegistering();
  const size_t registered = registration.core.sent.size();
  registration.AnswerRegister(RegisterOut::kJoinRequired);
  EXPECT_EQ(Page(SetupPage::kJoinMethod), registration.view());
  EXPECT_EQ(registered, registration.core.sent.size());
}

// --- The join (FLOW:554-692) ---

TEST(DatacoreSetupFlowTest, TheJoinMethodsChoices) {
  // Mac: FLOW:554-570 (both guarded to the three pages).
  const auto to_method = [](Harness& h) { h.ToJoinMethod(); };
  const auto to_denied = [](Harness& h) {
    h.ToJoinMethod();
    h.flow->RequestApproval();
    h.AnswerApproval(ApprovalOut::kDenied);
  };
  const auto to_expired = [](Harness& h) {
    h.ToJoinMethod();
    h.flow->RequestApproval();
    h.AnswerApproval(ApprovalOut::kExpired);
  };
  for (const auto& [name, to] :
       {std::pair<const char*, void (*)(Harness&)>{"method", to_method},
        {"denied", to_denied},
        {"expired", to_expired}}) {
    SCOPED_TRACE(name);
    Harness code;
    to(code);
    const size_t before = code.core.sent.size();
    code.flow->ChooseRecoveryCode();
    EXPECT_EQ(JoinCode(false), code.view());
    EXPECT_EQ(before, code.core.sent.size());

    Harness approval;
    to(approval);
    approval.flow->RequestApproval();
    EXPECT_EQ(Page(SetupPage::kWorking), approval.view());
    EXPECT_EQ(kJoinByApproval, approval.last_sent());
  }
  // Neither acts on the code page or while the request waits.
  Harness code;
  code.ToJoinCode();
  const size_t sent = code.core.sent.size();
  code.flow->RequestApproval();
  code.flow->ChooseRecoveryCode();
  EXPECT_EQ(JoinCode(false), code.view());
  EXPECT_EQ(sent, code.core.sent.size());

  Harness waiting;
  waiting.ToWaiting();
  const size_t waited = waiting.core.sent.size();
  waiting.flow->RequestApproval();
  waiting.flow->ChooseRecoveryCode();
  EXPECT_EQ(Waiting("ABCD-1234", 5000), waiting.view());
  EXPECT_EQ(waited, waiting.core.sent.size());
}

TEST(DatacoreSetupFlowTest, TheJoinTravelsAsASecretWithNameAndPlatform) {
  // Mac: FLOW:666-670; Core: proto:224-240, h:171-180.
  Harness h;
  h.ToJoinCode();
  h.flow->Join("code-2");
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ(JoinWith("code-2"), h.last_sent());
}

TEST(DatacoreSetupFlowTest, EachJoinOutcomeShowsItsPage) {
  // Mac: FLOW:670-685.
  struct Row {
    JoinOut outcome;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {JoinOut::kJoined, Page(SetupPage::kWorking), {kRegister}},
      {JoinOut::kWrongCode, JoinCode(true), {}},
      {JoinOut::kNoAccountKeys, Page(SetupPage::kChecking), {kInspect}},
      {JoinOut::kNotJoinable, Problem(SetupProblem::kNotJoinable), {}},
      {JoinOut::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}},
      {JoinOut::kUnavailable, Problem(SetupProblem::kUnavailable), {}},
      {JoinOut::kDeviceKeyMissing,
       Problem(SetupProblem::kDeviceKeyMissing),
       {}},
      {JoinOut::kDeviceKeyChanged,
       Problem(SetupProblem::kDeviceKeyChanged),
       {}},
      {JoinOut::kBusy, Problem(SetupProblem::kBusy), {}},
      {JoinOut::kUnspecified, Problem(SetupProblem::kFailed), {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    h.ToJoinCode();
    h.flow->Join("code-2");
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerJoin(row.outcome));
    EXPECT_EQ(row.view, h.view());
    const std::vector<Sent> then = h.sent_since(before);
    EXPECT_EQ(row.then, then);
  }
}

TEST(DatacoreSetupFlowTest, EachApprovalAnswerShowsItsPage) {
  // Mac: FLOW:611-637 (the request's answer: the page is not the waiting
  // page, so UNAVAILABLE and BUSY are problems).
  struct Row {
    ApprovalOut outcome;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {ApprovalOut::kWaiting, Waiting("ABCD-1234", 5000), {}},
      {ApprovalOut::kApproved, Page(SetupPage::kWorking), {kRegister}},
      {ApprovalOut::kDenied, Page(SetupPage::kApprovalDenied), {}},
      {ApprovalOut::kExpired, Page(SetupPage::kApprovalExpired), {}},
      {ApprovalOut::kCancelled, Page(SetupPage::kJoinMethod), {}},
      {ApprovalOut::kNothingStaged, Page(SetupPage::kJoinMethod), {}},
      {ApprovalOut::kRefused, Page(SetupPage::kJoinMethod), {}},
      {ApprovalOut::kUnavailable, Problem(SetupProblem::kUnavailable), {}},
      {ApprovalOut::kBusy, Problem(SetupProblem::kBusy), {}},
      {ApprovalOut::kTooManyPending,
       Problem(SetupProblem::kTooManyPending),
       {}},
      {ApprovalOut::kNotJoinable, Problem(SetupProblem::kNotJoinable), {}},
      {ApprovalOut::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}},
      {ApprovalOut::kDeviceKeyMissing,
       Problem(SetupProblem::kDeviceKeyMissing),
       {}},
      {ApprovalOut::kDeviceKeyChanged,
       Problem(SetupProblem::kDeviceKeyChanged),
       {}},
      {ApprovalOut::kUnspecified, Problem(SetupProblem::kFailed), {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    h.ToJoinMethod();
    h.flow->RequestApproval();
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerApproval(row.outcome, "ABCD-1234", 5000));
    EXPECT_EQ(row.view, h.view());
    EXPECT_EQ(row.outcome == ApprovalOut::kWaiting, h.view().polls);
    const std::vector<Sent> then = h.sent_since(before);
    EXPECT_EQ(row.then, then);
  }
}

TEST(DatacoreSetupFlowTest, WaitingKeepsTheLastKnownExpiry) {
  // Mac: FLOW:615-619; Core: proto:4313-4315 (0 = not known yet).
  Harness h;
  h.ToWaiting(5000);
  h.flow->Tick();
  EXPECT_EQ(kCheck, h.last_sent());
  h.AnswerApproval(ApprovalOut::kWaiting, "EFGH-5678", 0);
  EXPECT_EQ(Waiting("EFGH-5678", 5000), h.view());
  h.flow->Tick();
  h.AnswerApproval(ApprovalOut::kWaiting, "IJKL-9012", 6000);
  EXPECT_EQ(Waiting("IJKL-9012", 6000), h.view());
}

TEST(DatacoreSetupFlowTest, AnUnansweredReadWaitsForTheNextTick) {
  // Mac: FLOW:626-628 ("tried again by the next poll").
  for (const ApprovalOut outcome :
       {ApprovalOut::kUnavailable, ApprovalOut::kBusy}) {
    SCOPED_TRACE(static_cast<int>(outcome));
    Harness h;
    h.ToWaiting();
    h.flow->Tick();
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerApproval(outcome));
    EXPECT_EQ(Waiting("ABCD-1234", 5000), h.view());
    EXPECT_EQ(before, h.core.sent.size());
    h.flow->Tick();
    EXPECT_EQ(before + 1, h.core.sent.size());
    EXPECT_EQ(kCheck, h.last_sent());
  }
}

TEST(DatacoreSetupFlowTest, TickReadsOnlyWhileThePagePollsAndNothingRuns) {
  // Mac: FLOW:267-273, :640-657 (a read is awaited before the next); the
  // page drives the interval.
  Harness method;
  method.ToJoinMethod();
  const size_t sent = method.core.sent.size();
  method.flow->Tick();
  EXPECT_EQ(sent, method.core.sent.size());

  Harness working;
  working.ToJoinMethod();
  working.flow->RequestApproval();
  const size_t requested = working.core.sent.size();
  working.flow->Tick();
  EXPECT_EQ(requested, working.core.sent.size());

  Harness denied;
  denied.ToJoinMethod();
  denied.flow->RequestApproval();
  denied.AnswerApproval(ApprovalOut::kDenied);
  const size_t answered = denied.core.sent.size();
  denied.flow->Tick();
  EXPECT_EQ(answered, denied.core.sent.size());

  Harness h;
  h.ToWaiting();
  const size_t waiting = h.core.sent.size();
  h.flow->Tick();
  h.flow->Tick();
  EXPECT_EQ(waiting + 1, h.core.sent.size());
  h.AnswerApproval(ApprovalOut::kWaiting, "ABCD-1234", 5000);
  h.flow->Tick();
  EXPECT_EQ(waiting + 2, h.core.sent.size());
  EXPECT_EQ(kCheck, h.last_sent());
}

TEST(DatacoreSetupFlowTest, UsingTheRecoveryCodeWithdrawsTheRequest) {
  // Mac: FLOW:585-608.
  struct Row {
    CancelOut outcome;
    SetupView view;
    int paired;
  };
  const Row rows[] = {
      {CancelOut::kCancelled, JoinCode(false), 0},
      {CancelOut::kNothingStaged, JoinCode(false), 0},
      {CancelOut::kPaired, Page(SetupPage::kDone), 1},
      {CancelOut::kBusy, Problem(SetupProblem::kBusy), 0},
      {CancelOut::kUnavailable, Problem(SetupProblem::kUnavailable), 0},
      {CancelOut::kPairingStaged, Problem(SetupProblem::kFailed), 0},
      {CancelOut::kUnspecified, Problem(SetupProblem::kFailed), 0},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    h.ToWaiting();
    h.flow->UseRecoveryCode();
    EXPECT_EQ(Page(SetupPage::kWorking), h.view());
    EXPECT_EQ(kCancelJoin, h.last_sent());
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerCancelJoin(row.outcome));
    EXPECT_EQ(row.view, h.view());
    EXPECT_EQ(before, h.core.sent.size());
    EXPECT_EQ(row.paired, h.paired);
  }
  // Only on the waiting page.
  Harness method;
  method.ToJoinMethod();
  const size_t sent = method.core.sent.size();
  method.flow->UseRecoveryCode();
  EXPECT_EQ(Page(SetupPage::kJoinMethod), method.view());
  EXPECT_EQ(sent, method.core.sent.size());
}

// --- Registration and pairing (FLOW:1181-1258, :1299-1313) ---

TEST(DatacoreSetupFlowTest, EachRegistrationOutcomeShowsItsPage) {
  // Mac: FLOW:1181-1202; Linux-differs: JOIN_REQUIRED.
  struct Row {
    RegisterOut outcome;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {RegisterOut::kRegistered, Page(SetupPage::kWorking), {kReview}},
      {RegisterOut::kNothingToRegister, Page(SetupPage::kChecking), {kInspect}},
      {RegisterOut::kConfirmRecovery, Page(SetupPage::kChecking), {kInspect}},
      {RegisterOut::kJoinRequired, Page(SetupPage::kJoinMethod), {}},
      {RegisterOut::kRevoked, Problem(SetupProblem::kNotJoinable), {}},
      {RegisterOut::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}},
      {RegisterOut::kUnavailable, Problem(SetupProblem::kUnavailable), {}},
      {RegisterOut::kDeviceKeyMissing,
       Problem(SetupProblem::kDeviceKeyMissing),
       {}},
      {RegisterOut::kDeviceKeyChanged,
       Problem(SetupProblem::kDeviceKeyChanged),
       {}},
      {RegisterOut::kBusy, Problem(SetupProblem::kBusy), {}},
      {RegisterOut::kUnspecified, Problem(SetupProblem::kFailed), {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    h.ToRegistering();
    EXPECT_EQ(kRegister, h.last_sent());
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerRegister(row.outcome));
    EXPECT_EQ(row.view, h.view());
    const std::vector<Sent> then = h.sent_since(before);
    EXPECT_EQ(row.then, then);
  }
}

TEST(DatacoreSetupFlowTest, NothingToChooseIsConfirmedSilently) {
  // Mac: FLOW:1213-1215; Core: proto:711-716 (choices absent confirms the
  // review's proposal).
  Harness h;
  h.ToReviewing();
  EXPECT_EQ(kReview, h.last_sent());
  const size_t views = h.told.size();
  h.AnswerReview(ReviewState::kNothingToChoose);
  EXPECT_EQ(kConfirmPairing, h.last_sent());
  EXPECT_FALSE(h.last_sent().choices);
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  // No page between the review and the confirmation.
  EXPECT_EQ(views, h.told.size());
  h.AnswerPairing(PairingOut::kPaired);
  EXPECT_EQ(Page(SetupPage::kDone), h.view());
  EXPECT_EQ(1, h.paired);
}

TEST(DatacoreSetupFlowTest, EachSilentConfirmationOutcome) {
  // Mac: FLOW:1214-1225.
  struct Row {
    PairingOut outcome;
    SetupView view;
  };
  const Row rows[] = {
      {PairingOut::kProfilesUnavailable,
       Problem(SetupProblem::kProfilesUnavailable)},
      {PairingOut::kNotSignedIn, Problem(SetupProblem::kNotSignedIn)},
      {PairingOut::kUnavailable, Problem(SetupProblem::kUnavailable)},
      {PairingOut::kDeviceKeyMissing, Problem(SetupProblem::kDeviceKeyMissing)},
      {PairingOut::kDeviceKeyChanged, Problem(SetupProblem::kDeviceKeyChanged)},
      {PairingOut::kBusy, Problem(SetupProblem::kBusy)},
      {PairingOut::kChoicesRequired, Problem(SetupProblem::kFailed)},
      {PairingOut::kNothingReviewed, Problem(SetupProblem::kFailed)},
      {PairingOut::kChoicesDiffer, Problem(SetupProblem::kFailed)},
      {PairingOut::kRegisterDevice, Problem(SetupProblem::kFailed)},
      {PairingOut::kChoicesIncomplete, Problem(SetupProblem::kFailed)},
      {PairingOut::kChoicesRefused, Problem(SetupProblem::kFailed)},
      {PairingOut::kProfileUnresolved, Problem(SetupProblem::kFailed)},
      {PairingOut::kProfileNotCreated, Problem(SetupProblem::kFailed)},
      {PairingOut::kUnspecified, Problem(SetupProblem::kFailed)},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    h.ToReviewing();
    h.AnswerReview(ReviewState::kNothingToChoose);
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerPairing(row.outcome));
    EXPECT_EQ(row.view, h.view());
    EXPECT_EQ(before, h.core.sent.size());
    EXPECT_EQ(0, h.paired);
  }
}

TEST(DatacoreSetupFlowTest, EachReviewStateShowsItsPage) {
  // Mac: FLOW:1212-1254; CHOICES_REQUIRED evaluates the proposal.
  struct Row {
    ReviewState state;
    SetupView view;
    std::vector<Sent> then;
    int paired;
  };
  const Row rows[] = {
      // The proposal is evaluated; the page waits for the answer (FLOW:1240,
      // :1261-1286).
      {ReviewState::kChoicesRequired,
       Page(SetupPage::kWorking),
       {kEvaluate},
       0},
      {ReviewState::kPaired, Page(SetupPage::kDone), {}, 1},
      {ReviewState::kProfileNotCreated,
       Page(SetupPage::kWorking),
       {kCancelPairing},
       0},
      {ReviewState::kProfileUnresolved,
       Problem(SetupProblem::kProfileUnresolved),
       {},
       0},
      {ReviewState::kRegisterDevice, Problem(SetupProblem::kFailed), {}, 0},
      {ReviewState::kProfilesUnavailable,
       Problem(SetupProblem::kProfilesUnavailable),
       {},
       0},
      {ReviewState::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}, 0},
      {ReviewState::kUnavailable, Problem(SetupProblem::kUnavailable), {}, 0},
      {ReviewState::kDeviceKeyMissing,
       Problem(SetupProblem::kDeviceKeyMissing),
       {},
       0},
      {ReviewState::kDeviceKeyChanged,
       Problem(SetupProblem::kDeviceKeyChanged),
       {},
       0},
      {ReviewState::kBusy, Problem(SetupProblem::kBusy), {}, 0},
      {ReviewState::kUnspecified, Problem(SetupProblem::kFailed), {}, 0},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.state));
    Harness h;
    h.ToReviewing();
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerReview(row.state));
    EXPECT_EQ(row.view, h.view());
    const std::vector<Sent> then = h.sent_since(before);
    EXPECT_EQ(row.then, then);
    EXPECT_EQ(row.paired, h.paired);
  }
  // PROFILE_NOT_CREATED: whatever the cancellation answers, kFailed
  // (FLOW:1242-1244).
  for (const PairingCancelOut outcome :
       {PairingCancelOut::kCancelled, PairingCancelOut::kNothingStaged,
        PairingCancelOut::kPaired, PairingCancelOut::kBusy,
        PairingCancelOut::kUnspecified}) {
    SCOPED_TRACE(static_cast<int>(outcome));
    Harness h;
    h.ToReviewing();
    h.AnswerReview(ReviewState::kProfileNotCreated);
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerCancelPairing(outcome));
    EXPECT_EQ(Problem(SetupProblem::kFailed), h.view());
    EXPECT_EQ(before, h.core.sent.size());
    EXPECT_EQ(0, h.paired);
  }
}

TEST(DatacoreSetupFlowTest, PairedIsToldOncePerFlow) {
  // Mac: FLOW:1299-1313 (onPaired after the page shows done), PANE:133-134;
  // done offers only Done (VIEW:29).
  const auto by_stage = [](Harness& h) {
    h.flow->Start();
    h.AnswerStage(Stage::kPaired);
  };
  const auto by_pairing = [](Harness& h) {
    h.ToReviewing();
    h.AnswerReview(ReviewState::kNothingToChoose);
    h.AnswerPairing(PairingOut::kPaired);
  };
  const auto by_review = [](Harness& h) {
    h.ToReviewing();
    h.AnswerReview(ReviewState::kPaired);
  };
  const auto by_withdrawal = [](Harness& h) {
    h.ToWaiting();
    h.flow->UseRecoveryCode();
    h.AnswerCancelJoin(CancelOut::kPaired);
  };
  for (const auto& [name, route] :
       {std::pair<const char*, void (*)(Harness&)>{"stage", by_stage},
        {"pairing", by_pairing},
        {"review", by_review},
        {"withdrawal", by_withdrawal}}) {
    SCOPED_TRACE(name);
    Harness h;
    route(h);
    EXPECT_EQ(1, h.paired);
    EXPECT_EQ(SetupPage::kDone, h.paired_on);
    EXPECT_EQ(Page(SetupPage::kDone), h.view());
    const size_t sent = h.core.sent.size();
    h.flow->Cancel();
    h.flow->Tick();
    h.flow->Retry();
    h.flow->Start();
    EXPECT_EQ(Page(SetupPage::kDone), h.view());
    EXPECT_EQ(sent, h.core.sent.size());
    EXPECT_EQ(1, h.paired);
  }
}

// --- Cancel (FLOW:968-1006) ---

TEST(DatacoreSetupFlowTest, CancellingOutsideAJoinClosesAtOnce) {
  // Mac: FLOW:980-984 (cancel() answers true: the sheet closes); Choice:
  // kClosed stands for that answer.
  const auto to_intro = [](Harness& h) { h.ToIntroduction(); };
  const auto to_code = [](Harness& h) { h.ToRecoveryCode(); };
  const auto to_problem = [](Harness& h) { h.ToProblem(); };
  for (const auto& [name, to] :
       {std::pair<const char*, void (*)(Harness&)>{"introduction", to_intro},
        {"recovery code", to_code},
        {"problem", to_problem}}) {
    for (const Stage stage :
         {Stage::kNotBegun, Stage::kKeysConfirmed, Stage::kPaired}) {
      SCOPED_TRACE(std::string(name) + " " +
                   std::to_string(static_cast<int>(stage)));
      Harness h;
      to(h);
      const SetupPage page = h.view().page;
      h.flow->Cancel();
      EXPECT_EQ(kInspect, h.last_sent());
      // The page stays until the answer (FLOW:980).
      EXPECT_EQ(page, h.view().page);
      const size_t sent = h.core.sent.size();
      EXPECT_TRUE(h.AnswerStage(stage));
      EXPECT_EQ(Page(SetupPage::kClosed), h.view());
      EXPECT_EQ(sent, h.core.sent.size());
      EXPECT_TRUE(h.flow->recovery_code().empty());
      EXPECT_EQ(0, h.paired);
    }
  }
  // An inspection that fails closes too (Mac's try?, FLOW:980).
  Harness failed;
  failed.ToIntroduction();
  failed.flow->Cancel();
  EXPECT_TRUE(failed.AnswerEnded(host_v1::Completed::kFailed));
  EXPECT_EQ(Page(SetupPage::kClosed), failed.view());
  // After kClosed every input does nothing (a choice).
  const size_t sent = failed.core.sent.size();
  failed.flow->Retry();
  failed.flow->Begin();
  failed.flow->Cancel();
  failed.flow->Start();
  EXPECT_EQ(Page(SetupPage::kClosed), failed.view());
  EXPECT_EQ(sent, failed.core.sent.size());
}

TEST(DatacoreSetupFlowTest, CancellingAJoin) {
  // Mac: FLOW:985-1006 (the pairing first, then the join, as the core
  // requires).
  struct Row {
    CancelOut outcome;
    bool registered;
    SetupView view;
    int paired;
  };
  const Row rows[] = {
      {CancelOut::kCancelled, true, Cancelled(true), 0},
      {CancelOut::kCancelled, false, Cancelled(false), 0},
      {CancelOut::kNothingStaged, false, Page(SetupPage::kClosed), 0},
      {CancelOut::kPaired, false, Page(SetupPage::kDone), 1},
      {CancelOut::kBusy, false, Problem(SetupProblem::kBusy), 0},
      {CancelOut::kUnavailable, false, Problem(SetupProblem::kUnavailable), 0},
      {CancelOut::kPairingStaged, false, Problem(SetupProblem::kFailed), 0},
      {CancelOut::kUnspecified, false, Problem(SetupProblem::kFailed), 0},
  };
  for (const Stage stage :
       {Stage::kJoined, Stage::kPairingStaged, Stage::kAwaitingApproval}) {
    for (const Row& row : rows) {
      SCOPED_TRACE(std::to_string(static_cast<int>(stage)) + " " +
                   std::to_string(static_cast<int>(row.outcome)));
      Harness h;
      h.ToJoinMethod();
      h.flow->Cancel();
      h.AnswerStage(stage);
      EXPECT_EQ(Page(SetupPage::kWorking), h.view());
      EXPECT_EQ(kCancelPairing, h.last_sent());
      // Whatever the pairing's cancellation answers, the join's follows.
      h.AnswerCancelPairing(row.paired ? PairingCancelOut::kNothingStaged
                                       : PairingCancelOut::kCancelled);
      EXPECT_EQ(kCancelJoin, h.last_sent());
      const size_t sent = h.core.sent.size();
      EXPECT_TRUE(h.AnswerCancelJoin(row.outcome, row.registered));
      EXPECT_EQ(row.view, h.view());
      EXPECT_EQ(sent, h.core.sent.size());
      EXPECT_EQ(row.paired, h.paired);
    }
  }
  // A failed answer to the pairing's cancellation is a problem
  // (FLOW:1002-1004: its try throws).
  Harness failed;
  failed.ToJoinMethod();
  failed.flow->Cancel();
  failed.AnswerStage(Stage::kJoined);
  const size_t sent = failed.core.sent.size();
  EXPECT_TRUE(failed.AnswerEnded(host_v1::Completed::kFailed));
  EXPECT_EQ(Problem(SetupProblem::kFailed), failed.view());
  EXPECT_EQ(sent, failed.core.sent.size());
  // Cancel is not offered on done or cancelled (VIEW:29-34).
  Harness cancelled;
  cancelled.ToJoinMethod();
  cancelled.flow->Cancel();
  cancelled.AnswerStage(Stage::kJoined);
  cancelled.AnswerCancelPairing(PairingCancelOut::kCancelled);
  cancelled.AnswerCancelJoin(CancelOut::kCancelled, true);
  const size_t ended = cancelled.core.sent.size();
  cancelled.flow->Cancel();
  EXPECT_EQ(Cancelled(true), cancelled.view());
  EXPECT_EQ(ended, cancelled.core.sent.size());
}

TEST(DatacoreSetupFlowTest, ACancelDuringAWorkActsAtTheNextStep) {
  // Choice: one work in flight; Mac runs
  // the cancel beside the awaited step (VIEW:29-48 offers it on working,
  // FLOW:971-1006 does not wait).
  Harness confirm;
  confirm.ToConfirmCode();
  confirm.flow->Confirm("code-1");
  const size_t sent = confirm.core.sent.size();
  confirm.flow->Cancel();
  EXPECT_EQ(sent, confirm.core.sent.size());
  confirm.AnswerRecovery(RecoveryOut::kWrongCode);
  EXPECT_EQ(sent + 1, confirm.core.sent.size());
  EXPECT_EQ(kInspect, confirm.last_sent());
  EXPECT_EQ(Page(SetupPage::kWorking), confirm.view());
  confirm.AnswerStage(Stage::kConfirmRecovery);
  EXPECT_EQ(Page(SetupPage::kClosed), confirm.view());

  Harness registering;
  registering.ToRegistering();
  registering.flow->Cancel();
  registering.AnswerRegister(RegisterOut::kRegistered);
  EXPECT_EQ(kInspect, registering.last_sent());
  registering.AnswerStage(Stage::kJoined);
  EXPECT_EQ(kCancelPairing, registering.last_sent());

  // A failed answer under a held cancel is logged as any failure (rule 4),
  // then the cancel runs.
  Harness failed;
  failed.ToConfirmCode();
  failed.flow->Confirm("code-1");
  failed.flow->Cancel();
  const size_t lines = failed.core.log.size();
  failed.AnswerEnded(host_v1::Completed::kFailed);
  EXPECT_EQ(kInspect, failed.last_sent());
  ASSERT_EQ(lines + 1, failed.core.log.size());
  EXPECT_NE(std::string::npos,
            failed.core.log.back().find("confirm recovery answered failed"));

  // A late PAIRED is still honoured: the unlock is not lost.
  Harness paired;
  paired.ToReviewing();
  paired.flow->Cancel();
  const size_t reviewing = paired.core.sent.size();
  paired.AnswerReview(ReviewState::kPaired);
  EXPECT_EQ(Page(SetupPage::kDone), paired.view());
  EXPECT_EQ(1, paired.paired);
  EXPECT_EQ(reviewing, paired.core.sent.size());

  // A recovery code that arrives is taken (so the core holds no copy
  // waiting) and wiped; then the cancel runs.
  Harness keys;
  keys.core.secret = "SECRET-CODE";
  keys.ToIntroduction();
  keys.flow->Begin();
  const uint64_t ticket = keys.last();
  keys.flow->Cancel();
  keys.AnswerKeys(Keys::kRecoveryCode);
  EXPECT_EQ(std::vector<uint64_t>{ticket}, keys.core.taken);
  EXPECT_EQ(kInspect, keys.last_sent());
  EXPECT_TRUE(keys.flow->recovery_code().empty());
  EXPECT_NE(SetupPage::kRecoveryCode, keys.view().page);
}

TEST(DatacoreSetupFlowTest, UseRecoveryCodeDuringARead) {
  // Choice: the press waits for the read in flight; Mac withdraws
  // beside it (FLOW:573-588).
  Harness waiting;
  waiting.ToWaiting();
  waiting.flow->Tick();
  const size_t sent = waiting.core.sent.size();
  waiting.flow->UseRecoveryCode();
  EXPECT_EQ(sent, waiting.core.sent.size());
  waiting.AnswerApproval(ApprovalOut::kWaiting, "ABCD-1234", 5000);
  EXPECT_EQ(kCancelJoin, waiting.last_sent());
  EXPECT_EQ(Page(SetupPage::kWorking), waiting.view());

  // The read approved: the page no longer waits, the press is dropped.
  Harness approved;
  approved.ToWaiting();
  approved.flow->Tick();
  approved.flow->UseRecoveryCode();
  approved.AnswerApproval(ApprovalOut::kApproved);
  EXPECT_EQ(kRegister, approved.last_sent());
  approved.AnswerRegister(RegisterOut::kRegistered);
  EXPECT_EQ(kReview, approved.last_sent());
}

// --- Failures, the secret, the listener ---

TEST(DatacoreSetupFlowTest, ARefusedSubmissionIsAProblem) {
  // Mac: SWIFT:1983-1985 (submit throws) -> FLOW:1315-1320; Choice:
  // nothing is owed or sent again, so no typed code is kept.
  for (const Status status : {Status::kBusy, Status::kRefused}) {
    SCOPED_TRACE(static_cast<int>(status));
    Harness h;
    h.core.answers = {status};
    h.flow->Start();
    EXPECT_EQ(Problem(SetupProblem::kFailed), h.view());
    EXPECT_TRUE(h.core.sent.empty());
    EXPECT_EQ(1u, h.core.log.size() - 2);  // checking, the failure, problem
    // Nothing is owed: another ticket's answer sends nothing.
    EXPECT_FALSE(h.AnswerStage(Stage::kNotBegun));
    EXPECT_EQ(1, h.core.attempts);
  }
  Harness secret;
  secret.ToConfirmCode();
  secret.core.answers = {Status::kBusy};
  const size_t lines = secret.core.log.size();
  secret.flow->Confirm("code-1");
  EXPECT_EQ(Problem(SetupProblem::kFailed), secret.view());
  // working, the failure, problem.
  EXPECT_EQ(lines + 3, secret.core.log.size());
  EXPECT_EQ(kInspect, secret.core.sent.front());
  EXPECT_EQ(kCreateKeys, secret.last_sent());
}

TEST(DatacoreSetupFlowTest, AFailedOrStrangeAnswerIsAProblem) {
  // Mac: SWIFT:2004-2013 (failed, cancelled, interrupted, retired throw),
  // SWIFT:487-489 (an answer of another kind throws).
  for (const size_t kind :
       {host_v1::Completed::kFailed, host_v1::Completed::kCancelled,
        host_v1::Completed::kInterrupted, host_v1::Completed::kRetired,
        host_v1::Completed::kSyncUnlock}) {
    SCOPED_TRACE(kind);
    Harness h;
    h.ToIntroduction();
    h.flow->Begin();
    const size_t sent = h.core.sent.size();
    EXPECT_TRUE(h.AnswerEnded(kind));
    EXPECT_EQ(Problem(SetupProblem::kFailed), h.view());
    EXPECT_EQ(sent, h.core.sent.size());
    EXPECT_TRUE(h.core.taken.empty());
  }
}

TEST(DatacoreSetupFlowTest, OtherTicketsAreNotTheFlows) {
  // The rule of SyncStateModel::OnCompleted.
  Harness h;
  h.flow->Start();
  const SetupView before = h.view();
  host_v1::SetupState state = StageOf(Stage::kNotBegun);
  EXPECT_FALSE(h.flow->OnCompleted(
      Answer<host_v1::Completed::kSetupState>(h.last() + 7, state)));
  EXPECT_EQ(before, h.view());
  EXPECT_EQ(std::vector<Sent>{kInspect}, h.core.sent);
}

TEST(DatacoreSetupFlowTest, RetryStartsAgain) {
  // Mac: FLOW:692 (offered on the problem page, VIEW:274-282); Choice: the
  // guard.
  Harness h;
  h.ToProblem();
  h.flow->Retry();
  EXPECT_EQ(Page(SetupPage::kChecking), h.view());
  EXPECT_EQ((std::vector<Sent>{kInspect, kInspect}), h.core.sent);
  h.AnswerStage(Stage::kNotBegun);
  EXPECT_EQ(Page(SetupPage::kIntroduction), h.view());

  Harness method;
  method.ToJoinMethod();
  const size_t sent = method.core.sent.size();
  method.flow->Retry();
  EXPECT_EQ(Page(SetupPage::kJoinMethod), method.view());
  EXPECT_EQ(sent, method.core.sent.size());
}

TEST(DatacoreSetupFlowTest, NoCodeLeavesItsPage) {
  // Mac: FLOW:166-169 (the code lives on its page), :224-235 (no code in a
  // log line); Core: h:171-197.
  Harness h;
  std::vector<SetupPage> pages;
  std::vector<bool> code_shown;
  h.flow->SetListener([&] {
    h.told.push_back(h.flow->view());
    pages.push_back(h.flow->view().page);
    code_shown.push_back(!h.flow->recovery_code().empty());
  });
  h.ToConfirmCode();  // Through RECOVERY_CODE with "SECRET-CODE".
  h.flow->Confirm("TYPED-CODE");
  h.AnswerRecovery(RecoveryOut::kJoinRequired);
  h.flow->ChooseRecoveryCode();
  h.flow->Join("JOIN-CODE");
  h.AnswerJoin(JoinOut::kWrongCode);
  h.flow->Cancel();
  h.AnswerStage(Stage::kAwaitingApproval);  // The cancel's inspection.
  // A second flow waits for approval with a verification code.
  Harness waiting;
  waiting.ToWaiting();
  for (const std::vector<std::string>* log : {&h.core.log, &waiting.core.log}) {
    for (const std::string& line : *log) {
      SCOPED_TRACE(line);
      for (const char* code :
           {"SECRET-CODE", "TYPED-CODE", "JOIN-CODE", "ABCD-1234"}) {
        EXPECT_EQ(std::string::npos, line.find(code));
      }
    }
  }
  ASSERT_EQ(pages.size(), code_shown.size());
  bool saw_code_page = false;
  for (size_t i = 0; i < pages.size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_EQ(pages[i] == SetupPage::kRecoveryCode, code_shown[i]);
    saw_code_page = saw_code_page || pages[i] == SetupPage::kRecoveryCode;
  }
  EXPECT_TRUE(saw_code_page);
  for (const SetupView& view : h.told) {
    EXPECT_EQ(std::string::npos, view.verification_code.find("SECRET-CODE"));
  }
  // The codes reached the core through the secret call only.
  EXPECT_EQ(ConfirmWith("TYPED-CODE"), h.core.sent.at(2));
  EXPECT_EQ(JoinWith("JOIN-CODE"), h.core.sent.at(3));
}

TEST(DatacoreSetupFlowTest, TheListenerIsToldOncePerChange) {
  // The rule of SyncStateModel's listener.
  Harness h;
  h.ToWaiting();
  const size_t told = h.told.size();
  h.flow->Tick();
  h.AnswerApproval(ApprovalOut::kWaiting, "ABCD-1234", 0);
  h.flow->Tick();
  h.AnswerApproval(ApprovalOut::kUnavailable);
  EXPECT_EQ(told, h.told.size());
  h.flow->Tick();
  h.AnswerApproval(ApprovalOut::kWaiting, "ABCD-1234", 6000);
  EXPECT_EQ(told + 1, h.told.size());

  // A listener that destroys the flow on kWorking (ASan in --check).
  Harness destroyed;
  destroyed.ToIntroduction();
  destroyed.flow->SetListener([&] {
    if (destroyed.flow->view().page == SetupPage::kWorking) {
      destroyed.flow.reset();
    }
  });
  destroyed.flow->Begin();
  EXPECT_EQ(nullptr, destroyed.flow);
  EXPECT_EQ(kCreateKeys, destroyed.last_sent());

  // A Paired that destroys the flow.
  ScriptedCore core;
  std::unique_ptr<SetupFlow> flow;
  int listened = 0;
  flow = std::make_unique<SetupFlow>(
      kStore, kName, kPlatform,
      [&core](const host_v1::Submission& submission) {
        return core.Submit(submission);
      },
      [&core](const host_v1::Submission& submission, std::string_view s) {
        return core.SubmitSecret(submission, s);
      },
      [&core](uint64_t ticket) { return core.TakeSecret(ticket); },
      [&flow] { flow.reset(); },
      [&core](const std::string& line) { core.log.push_back(line); });
  flow->SetListener([&listened] { ++listened; });
  flow->Start();
  EXPECT_TRUE(flow->OnCompleted(Answer<host_v1::Completed::kSetupState>(
      core.tickets.back(), StageOf(Stage::kPaired))));
  EXPECT_EQ(nullptr, flow);
  // Paired comes first: the destroyed flow told the listener nothing more.
  EXPECT_EQ(0, listened);

  // A listener that gives an input while it is told: told again after.
  Harness reentrant;
  reentrant.ToJoinMethod();
  std::vector<SetupPage> seen;
  reentrant.flow->SetListener([&] {
    seen.push_back(reentrant.flow->view().page);
    if (reentrant.flow->view().page == SetupPage::kJoinCode) {
      reentrant.flow->Cancel();
    }
  });
  reentrant.flow->ChooseRecoveryCode();
  EXPECT_EQ(std::vector<SetupPage>{SetupPage::kJoinCode}, seen);
  EXPECT_EQ(kInspect, reentrant.last_sent());
}

// --- The pairing with choices (FLOW:892-966, :1204-1313) ---

host_v1::PairingLocalProfile LocalProfileRow(
    std::string id,
    std::string name,
    std::optional<std::string> proposal,
    bool fixed = false) {
  host_v1::PairingLocalProfile profile;
  profile.id = std::move(id);
  profile.name = std::move(name);
  profile.is_default = fixed;
  profile.fixed = fixed;
  if (proposal) {
    profile.proposal.emplace<host_v1::PairingLocalProfile::kAccountProfile>(
        *proposal);
  } else {
    profile.proposal.emplace<host_v1::PairingLocalProfile::kRegisterNew>();
  }
  return profile;
}

// The device: Default (fixed to the account's A0), "Work Profile"
// (proposed for A1), Home (registered new); the account's A0, A1, A2 (A2
// creatable); |spaces| Spaces of the device, s1 named "Secret Space".
host_v1::PairingView PairingViewWith(int spaces = 2) {
  host_v1::PairingView view;
  view.profiles = {LocalProfileRow("default", "Default", "A0", true),
                   LocalProfileRow("work", "Work Profile", "A1"),
                   LocalProfileRow("home", "Home", std::nullopt)};
  for (const char* id : {"A0", "A1", "A2"}) {
    host_v1::PairingAccountProfile account;
    account.id = id;
    account.name = std::string("Account ") + id;
    account.creatable = std::string(id) == "A2";
    view.account_profiles.push_back(std::move(account));
  }
  for (int i = 1; i <= spaces; ++i) {
    host_v1::PairingLocalSpace space;
    space.id = "s" + std::to_string(i);
    space.profile = "default";
    space.name = i == 1 ? "Secret Space" : "Space " + std::to_string(i);
    view.spaces.push_back(std::move(space));
  }
  host_v1::PairingAccountSpace account_space;
  account_space.id = "X1";
  account_space.name = "Secret Space";
  view.account_spaces.push_back(std::move(account_space));
  return view;
}

// The options the core answers for the proposal: nothing suggested, so the
// rows take nothing that would change the choices.
host_v1::PairingOptions PlainOptions(bool complete = false) {
  host_v1::PairingOptions options;
  options.profiles.resize(3);
  options.profiles[0].profile = "default";
  options.profiles[0].fixed = true;
  options.profiles[0]
      .selection.emplace<host_v1::PairingProfileOptions::kAccountProfile>("A0");
  options.profiles[1].profile = "work";
  options.profiles[1]
      .selection.emplace<host_v1::PairingProfileOptions::kAccountProfile>("A1");
  options.profiles[2].profile = "home";
  options.profiles[2]
      .selection.emplace<host_v1::PairingProfileOptions::kRegisterNew>();
  options.account_profiles.resize(1);
  options.account_profiles[0].account_profile = "A2";
  options.account_profiles[0].creatable = true;
  options.spaces.resize(2);
  options.spaces[0].space = "s1";
  options.spaces[0].options = {"X1"};
  options.spaces[1].space = "s2";
  options.complete = complete;
  return options;
}

// PlainOptions with a suggestion for each of the first |count| Spaces (s_i
// to X_i).
host_v1::PairingOptions SuggestingOptions(int count) {
  host_v1::PairingOptions options = PlainOptions();
  options.spaces.clear();
  for (int i = 1; i <= count; ++i) {
    host_v1::PairingSpaceOptions& row = options.spaces.emplace_back();
    row.space = "s" + std::to_string(i);
    row.suggestion = "X" + std::to_string(i);
  }
  return options;
}

// The rows |view| shows; empty rows when it shows none (the test's
// ASSERT before it fails then).
PairingDraft RowsOf(const SetupView& view) {
  return view.pairing ? *view.pairing : PairingDraft(host_v1::PairingView());
}

SetupView PairingPage(PairingStep step,
                      std::optional<PairingNote> note,
                      PairingDraft draft) {
  SetupView view = Page(SetupPage::kPairing);
  view.step = step;
  view.note = note;
  view.pairing = std::move(draft);
  return view;
}

// The rows after the proposal was evaluated with |options|.
PairingDraft TakenDraft(const host_v1::PairingOptions& options,
                        int spaces = 2) {
  PairingDraft draft(PairingViewWith(spaces));
  draft.Take(options);
  return draft;
}

// To the profiles page: the review asked for choices and the core
// evaluated the proposal with |options|.
void ToPairing(Harness& h,
               const host_v1::PairingOptions& options = PlainOptions(),
               int spaces = 2) {
  h.ToReviewing();
  h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith(spaces));
  h.AnswerEvaluation(EvaluationState::kEvaluated, options);
}

// To the review page with a complete plan.
void ToPairingReview(Harness& h) {
  ToPairing(h, PlainOptions(/*complete=*/true));
  h.flow->PairingContinue();
  h.flow->PairingContinue();
}

TEST(DatacoreSetupFlowTest, ChoicesRequiredEvaluatesTheProposal) {
  // Mac: FLOW:1226-1240 (no replace context: no offer, FLOW:1109),
  // :1261-1286; Core: proto:252-260.
  Harness h;
  h.ToReviewing();
  const size_t before = h.core.sent.size();
  EXPECT_TRUE(
      h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith()));
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ(std::vector<Sent>{kEvaluate}, h.sent_since(before));
  EXPECT_EQ(PairingDraft(PairingViewWith()).Choices("Profile"),
            h.last_choices());

  EXPECT_TRUE(h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions()));
  EXPECT_EQ(PairingPage(PairingStep::kProfiles, std::nullopt,
                        TakenDraft(PlainOptions())),
            h.view());
  EXPECT_EQ(before + 1, h.core.sent.size());
}

TEST(DatacoreSetupFlowTest, ASuggestionIsEvaluatedAgainAtMostThreeTimes) {
  // Mac: FLOW:1272-1284.
  {
    SCOPED_TRACE("a suggestion taken is evaluated as a choice once more");
    Harness h;
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
    const size_t before = h.core.sent.size();
    h.AnswerEvaluation(EvaluationState::kEvaluated, SuggestingOptions(1));
    EXPECT_EQ(Page(SetupPage::kWorking), h.view());
    EXPECT_EQ(std::vector<Sent>{kEvaluate}, h.sent_since(before));
    PairingDraft taken = TakenDraft(SuggestingOptions(1));
    EXPECT_EQ(taken.Choices("Profile"), h.last_choices());
    // The same suggestion again: the choices stand, the page shows.
    h.AnswerEvaluation(EvaluationState::kEvaluated, SuggestingOptions(1));
    EXPECT_EQ(before + 1, h.core.sent.size());
    EXPECT_EQ(PairingPage(PairingStep::kProfiles, std::nullopt, taken),
              h.view());
  }
  {
    SCOPED_TRACE("a chain that keeps changing stops after three more");
    Harness h;
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith(5));
    const size_t before = h.core.sent.size();
    for (int i = 1; i <= 4; ++i) {
      h.AnswerEvaluation(EvaluationState::kEvaluated, SuggestingOptions(i));
    }
    EXPECT_EQ(before + 3, h.core.sent.size());
    ASSERT_EQ(SetupPage::kPairing, h.view().page);
    ASSERT_TRUE(h.view().pairing.has_value());
    EXPECT_EQ(4u, RowsOf(h.view()).spaces.size());
    EXPECT_EQ(SuggestingOptions(4), RowsOf(h.view()).options);
  }
  {
    SCOPED_TRACE("a later evaluation that is not EVALUATED ends the chain");
    Harness h;
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
    h.AnswerEvaluation(EvaluationState::kEvaluated, SuggestingOptions(1));
    const size_t before = h.core.sent.size();
    h.AnswerEvaluation(EvaluationState::kBusy);
    EXPECT_EQ(before, h.core.sent.size());
    EXPECT_EQ(PairingPage(PairingStep::kProfiles, std::nullopt,
                          TakenDraft(SuggestingOptions(1))),
              h.view());
  }
}

TEST(DatacoreSetupFlowTest, EachEvaluationStateShowsItsPage) {
  // Mac: FLOW:1287-1296.
  struct Row {
    EvaluationState state;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {EvaluationState::kChoicesRefused,
       PairingPage(PairingStep::kProfiles, PairingNote::kRefused,
                   PairingDraft(PairingViewWith())),
       {}},
      {EvaluationState::kNothingReviewed, Page(SetupPage::kWorking), {kReview}},
      {EvaluationState::kBusy, Problem(SetupProblem::kBusy), {}},
      {EvaluationState::kUnspecified, Problem(SetupProblem::kFailed), {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.state));
    Harness h;
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerEvaluation(row.state));
    EXPECT_EQ(row.view, h.view());
    EXPECT_EQ(row.then, h.sent_since(before));
  }
  {
    SCOPED_TRACE("reviewed again: the next pages carry the note");
    Harness h;
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
    h.AnswerEvaluation(EvaluationState::kNothingReviewed);
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
    EXPECT_EQ(kEvaluate, h.last_sent());
    h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions());
    EXPECT_EQ(PairingPage(PairingStep::kProfiles, PairingNote::kReviewedAgain,
                          TakenDraft(PlainOptions())),
              h.view());
  }
  for (const size_t kind :
       {host_v1::Completed::kFailed, host_v1::Completed::kInterrupted,
        host_v1::Completed::kSyncUnlock}) {
    SCOPED_TRACE(kind);
    Harness h;
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
    EXPECT_TRUE(h.AnswerEnded(kind));
    EXPECT_EQ(Problem(SetupProblem::kFailed), h.view());
  }
}

TEST(DatacoreSetupFlowTest, EachChoiceEvaluatesTheNewDraft) {
  // Mac: FLOW:894-910; the page shows the row at once and while the core
  // evaluates (a choice).
  struct Row {
    const char* what;
    void (*choose)(SetupFlow&);
    void (*expect)(PairingDraft&);
    // The row was made "Add to this device" first, and evaluated.
    bool create_first = false;
  };
  const Row rows[] = {
      {"a Profile of this device",
       [](SetupFlow& f) {
         f.ChooseProfile("work", ProfileTarget::RegisterNew());
       },
       [](PairingDraft& d) {
         d.profiles["work"] = ProfileTarget::RegisterNew();
       }},
      {"an account Profile made here",
       [](SetupFlow& f) {
         f.ChooseAccountProfile("A2", AccountProfileTarget::Create());
       },
       [](PairingDraft& d) {
         d.account_profiles["A2"] = AccountProfileTarget::Create();
       }},
      {"an account Profile adopted",
       [](SetupFlow& f) {
         f.ChooseAccountProfile("A2", AccountProfileTarget::AdoptedBy("home"));
       },
       [](PairingDraft& d) {
         d.account_profiles["A2"] = AccountProfileTarget::AdoptedBy("home");
       }},
      {"an account Profile not on this device",
       [](SetupFlow& f) { f.ChooseAccountProfile("A2", std::nullopt); },
       [](PairingDraft& d) { d.account_profiles.erase("A2"); }, true},
      {"a Space",
       [](SetupFlow& f) { f.ChooseSpace("s2", SpaceTarget::AddAsNew()); },
       [](PairingDraft& d) { d.spaces["s2"] = SpaceTarget::AddAsNew(); }},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(row.what);
    Harness h;
    ToPairing(h);
    if (row.create_first) {
      h.flow->ChooseAccountProfile("A2", AccountProfileTarget::Create());
      h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions());
      ASSERT_TRUE(h.view().pairing.has_value());
      ASSERT_EQ(1u, RowsOf(h.view()).account_profiles.count("A2"));
    }
    const size_t before = h.core.sent.size();
    row.choose(*h.flow);
    PairingDraft expected = TakenDraft(PlainOptions());
    row.expect(expected);
    EXPECT_EQ(std::vector<Sent>{kEvaluate}, h.sent_since(before));
    EXPECT_EQ(expected.Choices("Profile"), h.last_choices());
    SetupView shown =
        PairingPage(PairingStep::kProfiles, std::nullopt, expected);
    shown.evaluating = true;
    EXPECT_EQ(shown, h.view());

    h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions());
    expected.Take(PlainOptions());
    EXPECT_EQ(PairingPage(PairingStep::kProfiles, std::nullopt, expected),
              h.view());
    EXPECT_EQ(before + 1, h.core.sent.size());
  }
}

TEST(DatacoreSetupFlowTest, OneEvaluationInFlight) {
  // Choice: one work at a time.
  Harness h;
  ToPairing(h, PlainOptions(/*complete=*/true));
  h.flow->PairingContinue();
  h.flow->PairingContinue();
  ASSERT_EQ(PairingStep::kReview, h.view().step);
  const size_t before = h.core.sent.size();
  h.flow->ChooseProfile("work", ProfileTarget::RegisterNew());
  h.flow->ChooseSpace("s2", SpaceTarget::AddAsNew());
  h.flow->ChooseSpace("s1", SpaceTarget::AccountSpace("X1"));
  EXPECT_EQ(before + 1, h.core.sent.size());
  ASSERT_TRUE(h.view().pairing.has_value());
  EXPECT_EQ(1u, RowsOf(h.view()).spaces.count("s2"));
  EXPECT_TRUE(h.view().evaluating);
  // Finish, Continue and Back wait for nothing: they do nothing now.
  h.flow->FinishPairing();
  h.flow->PairingBack();
  EXPECT_EQ(before + 1, h.core.sent.size());
  EXPECT_EQ(PairingStep::kReview, h.view().step);

  // The first answer is not shown: one evaluation of the latest rows.
  h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions(true));
  EXPECT_EQ(before + 2, h.core.sent.size());
  EXPECT_EQ(kEvaluate, h.last_sent());
  PairingDraft latest = TakenDraft(PlainOptions(true));
  latest.profiles["work"] = ProfileTarget::RegisterNew();
  latest.spaces["s2"] = SpaceTarget::AddAsNew();
  latest.spaces["s1"] = SpaceTarget::AccountSpace("X1");
  EXPECT_EQ(latest.Choices("Profile"), h.last_choices());
  EXPECT_TRUE(h.view().evaluating);

  h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions(true));
  latest.Take(PlainOptions(true));
  EXPECT_EQ(PairingPage(PairingStep::kReview, std::nullopt, latest), h.view());
  EXPECT_EQ(before + 2, h.core.sent.size());
}

TEST(DatacoreSetupFlowTest, ContinueAndBack) {
  // Mac: FLOW:914-930; nothing is sent, the note goes.
  struct Row {
    int spaces;
    // 'c' Continue, 'b' Back; the step after each.
    std::vector<std::pair<char, PairingStep>> walk;
  };
  using S = PairingStep;
  const Row rows[] = {
      {2,
       {{'b', S::kProfiles},
        {'c', S::kSpaces},
        {'c', S::kReview},
        {'c', S::kReview},
        {'b', S::kSpaces},
        {'b', S::kProfiles}}},
      {0, {{'c', S::kReview}, {'b', S::kProfiles}}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(row.spaces);
    Harness h;
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired,
                       PairingViewWith(row.spaces));
    // A refused evaluation leaves a note on the first page.
    h.AnswerEvaluation(EvaluationState::kChoicesRefused);
    ASSERT_EQ(PairingNote::kRefused, h.view().note);
    const size_t before = h.core.sent.size();
    for (const auto& [input, step] : row.walk) {
      SCOPED_TRACE(input);
      if (input == 'c') {
        h.flow->PairingContinue();
      } else {
        h.flow->PairingBack();
      }
      EXPECT_EQ(SetupPage::kPairing, h.view().page);
      EXPECT_EQ(step, h.view().step);
      if (step != S::kProfiles || input == 'c') {
        EXPECT_EQ(std::nullopt, h.view().note);
      }
    }
    EXPECT_EQ(before, h.core.sent.size());
  }
}

TEST(DatacoreSetupFlowTest, FinishSendsExactlyTheRows) {
  // Mac: FLOW:933-937; Finish only on the review (VIEW:585-592, and the
  // guard of one work at a time).
  Harness h(std::string("Profil"));
  ToPairing(h, PlainOptions(true));
  h.flow->ChooseAccountProfile("A2", AccountProfileTarget::Create());
  h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions(true));
  const size_t before = h.core.sent.size();
  h.flow->FinishPairing();  // On profiles.
  h.flow->PairingContinue();
  h.flow->FinishPairing();  // On spaces.
  EXPECT_EQ(before, h.core.sent.size());
  h.flow->PairingContinue();
  ASSERT_TRUE(h.view().pairing.has_value());
  const PairingDraft rows = RowsOf(h.view());
  h.flow->FinishPairing();
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ(std::vector<Sent>{kConfirmWithChoices}, h.sent_since(before));
  ASSERT_TRUE(h.last_choices().has_value());
  const host_v1::PairingChoices sent =
      h.last_choices().value_or(host_v1::PairingChoices());
  EXPECT_EQ(rows.Choices("Profil"), sent);
  EXPECT_EQ(std::vector<std::string>{"A2"}, sent.create);
  // The host's name for a new Profile (a choice).
  EXPECT_EQ("Profil", sent.new_profile_name);
}

TEST(DatacoreSetupFlowTest, EachPairingOutcomeWithChoices) {
  // Mac: FLOW:937-962.
  struct Row {
    PairingOut outcome;
    SetupView view;
    std::vector<Sent> then;
    int paired;
  };
  const Row rows[] = {
      {PairingOut::kPaired, Page(SetupPage::kDone), {}, 1},
      {PairingOut::kChoicesIncomplete,
       Page(SetupPage::kWorking),
       {kEvaluate},
       0},
      {PairingOut::kChoicesRefused, Page(SetupPage::kWorking), {kEvaluate}, 0},
      {PairingOut::kNothingReviewed, Page(SetupPage::kWorking), {kReview}, 0},
      {PairingOut::kChoicesRequired, Page(SetupPage::kWorking), {kReview}, 0},
      {PairingOut::kChoicesDiffer,
       Page(SetupPage::kWorking),
       {kCancelPairing},
       0},
      {PairingOut::kProfileNotCreated,
       Page(SetupPage::kWorking),
       {kCancelPairing},
       0},
      {PairingOut::kProfileUnresolved,
       Problem(SetupProblem::kProfileUnresolved),
       {},
       0},
      {PairingOut::kRegisterDevice, Page(SetupPage::kWorking), {kRegister}, 0},
      {PairingOut::kProfilesUnavailable,
       Problem(SetupProblem::kProfilesUnavailable),
       {},
       0},
      {PairingOut::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}, 0},
      {PairingOut::kUnavailable, Problem(SetupProblem::kUnavailable), {}, 0},
      {PairingOut::kDeviceKeyMissing,
       Problem(SetupProblem::kDeviceKeyMissing),
       {},
       0},
      {PairingOut::kDeviceKeyChanged,
       Problem(SetupProblem::kDeviceKeyChanged),
       {},
       0},
      {PairingOut::kBusy, Problem(SetupProblem::kBusy), {}, 0},
      {PairingOut::kUnspecified, Problem(SetupProblem::kFailed), {}, 0},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    ToPairingReview(h);
    h.flow->FinishPairing();
    ASSERT_TRUE(h.last_choices().has_value());
    const host_v1::PairingChoices confirmed =
        h.last_choices().value_or(host_v1::PairingChoices());
    const size_t before = h.core.sent.size();
    EXPECT_TRUE(h.AnswerPairing(row.outcome));
    EXPECT_EQ(row.view, h.view());
    EXPECT_EQ(row.then, h.sent_since(before));
    EXPECT_EQ(row.paired, h.paired);
    if (row.then == std::vector<Sent>{kEvaluate}) {
      // The rows as confirmed are evaluated again.
      EXPECT_EQ(confirmed, h.last_choices());
    }
  }

  // INCOMPLETE / REFUSED: the profiles page with the note (FLOW:939-942).
  for (const auto& [outcome, note] :
       {std::pair{PairingOut::kChoicesIncomplete, PairingNote::kIncomplete},
        std::pair{PairingOut::kChoicesRefused, PairingNote::kRefused}}) {
    SCOPED_TRACE(static_cast<int>(outcome));
    Harness h;
    ToPairingReview(h);
    ASSERT_TRUE(h.view().pairing.has_value());
    const PairingDraft rows = RowsOf(h.view());
    h.flow->FinishPairing();
    h.AnswerPairing(outcome);
    h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions(true));
    EXPECT_EQ(PairingPage(PairingStep::kProfiles, note, rows), h.view());
  }

  // Reviewed again: the next pages carry the note (FLOW:943-952); the
  // cancellation's answer is not read, unless the work failed.
  struct Again {
    PairingOut outcome;
    std::optional<PairingCancelOut> cancelled;
    PairingNote note;
  };
  for (const Again& again :
       {Again{PairingOut::kNothingReviewed, std::nullopt,
              PairingNote::kReviewedAgain},
        Again{PairingOut::kChoicesRequired, std::nullopt,
              PairingNote::kReviewedAgain},
        Again{PairingOut::kChoicesDiffer, PairingCancelOut::kCancelled,
              PairingNote::kReviewedAgain},
        Again{PairingOut::kChoicesDiffer, PairingCancelOut::kBusy,
              PairingNote::kReviewedAgain},
        Again{PairingOut::kProfileNotCreated, PairingCancelOut::kNothingStaged,
              PairingNote::kProfileNotCreated}}) {
    SCOPED_TRACE(static_cast<int>(again.outcome));
    Harness h;
    ToPairingReview(h);
    h.flow->FinishPairing();
    h.AnswerPairing(again.outcome);
    if (again.cancelled) {
      h.AnswerCancelPairing(*again.cancelled);
    }
    EXPECT_EQ(kReview, h.last_sent());
    EXPECT_EQ(Page(SetupPage::kWorking), h.view());
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
    h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions());
    EXPECT_EQ(PairingPage(PairingStep::kProfiles, again.note,
                          TakenDraft(PlainOptions())),
              h.view());
  }
  {
    SCOPED_TRACE("a cancellation that failed is a problem");
    Harness h;
    ToPairingReview(h);
    h.flow->FinishPairing();
    h.AnswerPairing(PairingOut::kChoicesDiffer);
    const size_t before = h.core.sent.size();
    h.AnswerEnded(host_v1::Completed::kFailed);
    EXPECT_EQ(Problem(SetupProblem::kFailed), h.view());
    EXPECT_EQ(before, h.core.sent.size());
  }
}

TEST(DatacoreSetupFlowTest, ReviewAgainDropsTheDraft) {
  // Mac: FLOW:1208-1209.
  Harness h;
  ToPairing(h);
  h.flow->ChooseSpace("s2", SpaceTarget::AddAsNew());
  h.AnswerEvaluation(EvaluationState::kNothingReviewed);
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ(kReview, h.last_sent());
  // The rows come from the new review only: the earlier choice is gone.
  h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
  h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions());
  ASSERT_TRUE(h.view().pairing.has_value());
  EXPECT_EQ(0u, RowsOf(h.view()).spaces.count("s2"));

  // A choice queued behind an evaluation that answers NOTHING_REVIEWED goes
  // with the rows: the review follows, not an evaluation (a choice).
  Harness queued;
  ToPairing(queued);
  queued.flow->ChooseSpace("s2", SpaceTarget::AddAsNew());
  queued.flow->ChooseSpace("s1", SpaceTarget::AddAsNew());
  const size_t before = queued.core.sent.size();
  queued.AnswerEvaluation(EvaluationState::kNothingReviewed);
  EXPECT_EQ(std::vector<Sent>{kReview}, queued.sent_since(before));
  EXPECT_EQ(Page(SetupPage::kWorking), queued.view());
}

TEST(DatacoreSetupFlowTest, CancelOnAPairingPage) {
  // Mac: FLOW:971-1006 (the flow's sequence); the rows go (:982, :991, :995).
  {
    SCOPED_TRACE("a staged join is cancelled");
    Harness h;
    ToPairing(h);
    h.flow->PairingContinue();
    h.flow->Cancel();
    EXPECT_EQ(kInspect, h.last_sent());
    h.AnswerStage(Stage::kPairingStaged);
    EXPECT_EQ(kCancelPairing, h.last_sent());
    h.AnswerCancelPairing(PairingCancelOut::kCancelled);
    EXPECT_EQ(kCancelJoin, h.last_sent());
    h.AnswerCancelJoin(CancelOut::kCancelled, /*device_registered=*/true);
    EXPECT_EQ(Cancelled(true), h.view());
    const size_t before = h.core.sent.size();
    h.flow->ChooseSpace("s2", SpaceTarget::AddAsNew());
    h.flow->FinishPairing();
    EXPECT_EQ(before, h.core.sent.size());
    EXPECT_EQ(Cancelled(true), h.view());
  }
  {
    SCOPED_TRACE("nothing staged: the setup closes");
    Harness h;
    ToPairing(h);
    h.flow->Cancel();
    h.AnswerStage(Stage::kNotBegun);
    EXPECT_EQ(Page(SetupPage::kClosed), h.view());
  }
  {
    SCOPED_TRACE("a cancel during an evaluation acts at its answer");
    Harness h;
    ToPairing(h);
    h.flow->ChooseSpace("s2", SpaceTarget::AddAsNew());
    h.flow->Cancel();
    h.flow->ChooseSpace("s1", SpaceTarget::AddAsNew());
    const size_t before = h.core.sent.size();
    h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions());
    EXPECT_EQ(std::vector<Sent>{kInspect}, h.sent_since(before));
    h.AnswerStage(Stage::kNotBegun);
    EXPECT_EQ(Page(SetupPage::kClosed), h.view());
  }
}

TEST(DatacoreSetupFlowTest, PairingInputsOffTheirPageDoNothing) {
  // Each input acts only on its page (FLOW:894-934's guards).
  const auto to_introduction = [](Harness& h) { h.ToIntroduction(); };
  const auto to_working = [](Harness& h) { h.ToReviewing(); };
  const auto to_evaluating = [](Harness& h) {
    h.ToReviewing();
    h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
  };
  const auto to_problem = [](Harness& h) { h.ToProblem(); };
  const auto to_done = [](Harness& h) {
    h.ToReviewing();
    h.AnswerReview(ReviewState::kPaired);
  };
  for (const auto& to : std::vector<void (*)(Harness&)>{
           to_introduction, to_working, to_evaluating, to_problem, to_done}) {
    Harness h;
    to(h);
    const SetupView view = h.view();
    const size_t before = h.core.sent.size();
    h.flow->ChooseProfile("work", ProfileTarget::RegisterNew());
    h.flow->ChooseAccountProfile("A2", AccountProfileTarget::Create());
    h.flow->ChooseSpace("s1", SpaceTarget::AddAsNew());
    h.flow->PairingContinue();
    h.flow->PairingBack();
    h.flow->FinishPairing();
    SCOPED_TRACE(static_cast<int>(view.page));
    EXPECT_EQ(view, h.view());
    EXPECT_EQ(before, h.core.sent.size());
  }
}

TEST(DatacoreSetupFlowTest, NothingOfTheRowsIsLogged) {
  // Mac: FLOW:242 (the page's step and note only), :1322-1325.
  Harness h;
  h.ToReviewing();
  h.AnswerReviewWith(ReviewState::kChoicesRequired, PairingViewWith());
  h.AnswerEvaluation(EvaluationState::kChoicesRefused);
  h.flow->ChooseSpace("s1", SpaceTarget::AccountSpace("X1"));
  h.AnswerEvaluation(EvaluationState::kEvaluated, PlainOptions(true));
  h.flow->PairingContinue();
  h.flow->PairingContinue();
  h.flow->FinishPairing();
  h.AnswerPairing(PairingOut::kPaired);
  ASSERT_EQ(SetupPage::kDone, h.view().page);
  bool refused = false;
  bool spaces = false;
  for (const std::string& line : h.core.log) {
    SCOPED_TRACE(line);
    for (const char* name : {"Secret Space", "Work Profile", "Account A",
                             "Home", "Default", "X1", "A2"}) {
      EXPECT_EQ(std::string::npos, line.find(name));
    }
    refused = refused || line == "[setup] page pairing(profiles, refused)";
    spaces = spaces || line == "[setup] page pairing(spaces, -)";
  }
  EXPECT_TRUE(refused);
  EXPECT_TRUE(spaces);
}

TEST(DatacoreSetupFlowTest, ThePairingListenerIsToldOncePerChange) {
  // The listener rule of the state model and the flow on the pairing pages.
  Harness h;
  ToPairing(h);
  h.told.clear();
  h.flow->ChooseSpace("s1", SpaceTarget::AccountSpace("X1"));
  ASSERT_EQ(1u, h.told.size());
  EXPECT_TRUE(h.told.back().evaluating);
  // An answer whose taken suggestion is evaluated once more: told once, at
  // the end.
  h.AnswerEvaluation(EvaluationState::kEvaluated, SuggestingOptions(2));
  EXPECT_EQ(1u, h.told.size());
  h.AnswerEvaluation(EvaluationState::kEvaluated, SuggestingOptions(2));
  ASSERT_EQ(2u, h.told.size());
  EXPECT_FALSE(h.told.back().evaluating);
  // A choice that sets a row to what it holds already still asks the core,
  // and the page changes only by |evaluating|.
  h.flow->ChooseSpace("s1", SpaceTarget::AccountSpace("X1"));
  h.AnswerEvaluation(EvaluationState::kEvaluated, SuggestingOptions(2));
  EXPECT_EQ(4u, h.told.size());
  EXPECT_EQ(h.told[1], h.told[3]);
  // An input that changes nothing tells nothing.
  h.flow->PairingBack();
  EXPECT_EQ(4u, h.told.size());

  // A listener that destroys the flow while a choice is evaluated (ASan).
  Harness destroyed;
  ToPairing(destroyed);
  destroyed.flow->SetListener([&] {
    if (destroyed.flow->view().evaluating) {
      destroyed.flow.reset();
    }
  });
  destroyed.flow->ChooseSpace("s2", SpaceTarget::AddAsNew());
  EXPECT_EQ(nullptr, destroyed.flow);
  EXPECT_EQ(kEvaluate, destroyed.last_sent());

  // A listener that chooses while it is told of a choice: the second waits
  // for the first evaluation's answer.
  Harness reentrant;
  ToPairing(reentrant);
  bool chose = false;
  reentrant.flow->SetListener([&] {
    if (!chose && reentrant.flow->view().evaluating) {
      chose = true;
      reentrant.flow->ChooseSpace("s1", SpaceTarget::AddAsNew());
    }
  });
  const size_t before = reentrant.core.sent.size();
  reentrant.flow->ChooseSpace("s2", SpaceTarget::AddAsNew());
  EXPECT_EQ(before + 1, reentrant.core.sent.size());
  ASSERT_TRUE(reentrant.view().pairing.has_value());
  EXPECT_EQ(2u, RowsOf(reentrant.view()).spaces.size());
}

// --- Starting sync over (FLOW:694-883) ---
//
// "Core: proto:N" = the pin's phi_host.proto; the codes, dates and names
// below are made up.

constexpr char kSoCode[] = "ABCD-EFGH";
constexpr int64_t kSoDate = 1700000000000;
constexpr int64_t kSoActive = 1690000000000;

Harness WithStartOver() {
  return Harness(std::nullopt, /*start_over=*/true);
}

SetupView JoinMethodOffering() {
  SetupView view = Page(SetupPage::kJoinMethod);
  view.offers_start_over = true;
  return view;
}

SetupView Explanation(std::optional<StartOverNote> note = std::nullopt) {
  SetupView view = Page(SetupPage::kStartOverExplanation);
  view.start_over_note = note;
  return view;
}

SetupView SoWaiting(int64_t date, std::string code) {
  SetupView view = Page(SetupPage::kStartOverWaiting);
  view.polls = true;
  view.execute_after_ms = date;
  view.verification_code = std::move(code);
  return view;
}

SetupView SoReady(std::string code) {
  SetupView view = Page(SetupPage::kStartOverReady);
  view.verification_code = std::move(code);
  return view;
}

SetupView Ended(StartOverEnd end,
                int64_t last_active_ms = 0,
                int64_t execute_after_ms = 0) {
  SetupView view = Page(SetupPage::kStartOverEnded);
  view.start_over_end = end;
  view.last_active_ms = last_active_ms;
  view.execute_after_ms = execute_after_ms;
  return view;
}

// The explanation, from the join method page.
void ToExplanation(Harness& h) {
  h.ToJoinMethod();
  h.flow->ShowStartOver();
}

// A StartOver in flight, after a sign-in.
void ToAsking(Harness& h) {
  ToExplanation(h);
  h.flow->ContinueStartOver();
  h.SignedIn();
}

void ToSoWaiting(Harness& h) {
  ToAsking(h);
  h.AnswerStartOver(StartOverOut::kPending, kSoDate, kSoCode);
}

void ToSoReady(Harness& h) {
  ToAsking(h);
  h.AnswerStartOver(StartOverOut::kReady, kSoDate, kSoCode);
}

void ToEnded(Harness& h, StartOverOut outcome) {
  ToAsking(h);
  h.AnswerStartOver(outcome, kSoDate, "", kSoActive);
}

// A problem of a name with more words, by its Swift
// case name (Mac DataCoreSyncSetup.swift:121, :251).
TEST(DatacoreSetupFlowTest, AStartOverNotSentIsLoggedByItsCaseName) {
  Harness h = WithStartOver();
  ToAsking(h);
  EXPECT_TRUE(
      h.AnswerStartOver(StartOverOut::kConflict, kSoDate, kSoCode, kSoActive));
  ASSERT_EQ(Problem(SetupProblem::kStartOverNotSent), h.view());
  EXPECT_EQ(1, std::count(h.core.log.begin(), h.core.log.end(),
                          "[setup] page problem(startOverNotSent)"));
}

TEST(DatacoreSetupFlowTest, NoContextNoStartOver) {
  // Mac: FLOW:452-453 (nil offers nothing), :699-700, :771-772.
  Harness h;
  h.ToJoinMethod();
  EXPECT_EQ(Page(SetupPage::kJoinMethod), h.view());
  const size_t sent = h.core.sent.size();
  h.flow->ShowStartOver();
  h.flow->ContinueStartOver();
  h.flow->OnStartOverNotice();
  EXPECT_EQ(Page(SetupPage::kJoinMethod), h.view());
  EXPECT_EQ(sent, h.core.sent.size());
  // START_OVER_PENDING at start and from CreateAccountKeys: kFailed, nothing
  // read (EachStageGoesOnWhereItStands, EachKeysStateShowsItsPage).
}

TEST(DatacoreSetupFlowTest, WithContextTheJoinMethodOffersStartingOver) {
  // Mac: FLOW:452-453, :699-712; VIEW:166-169.
  Harness h = WithStartOver();
  h.ToJoinMethod();
  EXPECT_EQ(JoinMethodOffering(), h.view());
  const size_t sent = h.core.sent.size();
  h.flow->LeaveStartOver();  // Not on the join method page.
  EXPECT_EQ(JoinMethodOffering(), h.view());
  h.flow->ShowStartOver();
  EXPECT_EQ(Explanation(), h.view());
  h.flow->ShowStartOver();  // Not on the explanation.
  EXPECT_EQ(Explanation(), h.view());
  h.flow->LeaveStartOver();
  EXPECT_EQ(JoinMethodOffering(), h.view());
  EXPECT_EQ(sent, h.core.sent.size());
  // The offer is the join method page's only.
  h.flow->ChooseRecoveryCode();
  EXPECT_EQ(JoinCode(false), h.view());
  h.flow->ShowStartOver();
  EXPECT_EQ(JoinCode(false), h.view());
  // Nor on the pages of a denied or expired join (VIEW:321-334).
  for (ApprovalOut outcome : {ApprovalOut::kDenied, ApprovalOut::kExpired}) {
    Harness d = WithStartOver();
    d.ToJoinMethod();
    d.flow->RequestApproval();
    d.AnswerApproval(outcome);
    const SetupView before = d.view();
    EXPECT_FALSE(before.offers_start_over);
    d.flow->ShowStartOver();
    EXPECT_EQ(before, d.view());
  }
}

TEST(DatacoreSetupFlowTest, StartOverAgainOnlyAfterExpired) {
  // Mac: FLOW:707-718; VIEW:198-205.
  Harness h = WithStartOver();
  ToEnded(h, StartOverOut::kExpired);
  ASSERT_EQ(Ended(StartOverEnd::kExpired), h.view());
  h.flow->StartOverAgain();
  EXPECT_EQ(Explanation(), h.view());

  Harness denied = WithStartOver();
  ToEnded(denied, StartOverOut::kDenied);
  ASSERT_EQ(Ended(StartOverEnd::kDenied), denied.view());
  denied.flow->StartOverAgain();
  EXPECT_EQ(Ended(StartOverEnd::kDenied), denied.view());
  denied.flow->LeaveStartOver();
  EXPECT_EQ(JoinMethodOffering(), denied.view());
}

TEST(DatacoreSetupFlowTest, ContinueBeginsOneSignIn) {
  // Mac: FLOW:722-725, :739-743.
  Harness h = WithStartOver();
  ToExplanation(h);
  const size_t sent = h.core.sent.size();
  h.flow->ContinueStartOver();
  EXPECT_EQ(Page(SetupPage::kStartOverSigningIn), h.view());
  ASSERT_EQ(1u, h.sign_ins.size());
  h.flow->ContinueStartOver();  // The page changed.
  EXPECT_EQ(1u, h.sign_ins.size());
  EXPECT_EQ(sent, h.core.sent.size());
  // Elsewhere it does nothing.
  Harness other = WithStartOver();
  other.ToJoinMethod();
  other.flow->ContinueStartOver();
  EXPECT_TRUE(other.sign_ins.empty());
  EXPECT_EQ(JoinMethodOffering(), other.view());
}

TEST(DatacoreSetupFlowTest, EachSignInResult) {
  // Mac: FLOW:745-751.
  struct Row {
    FreshSignInResult result;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {FreshSignInResult::kSignedIn, Page(SetupPage::kWorking), {kStartOver}},
      {FreshSignInResult::kCancelled, Explanation(), {}},
      {FreshSignInResult::kWrongAccount,
       Explanation(StartOverNote::kWrongAccount),
       {}},
      {FreshSignInResult::kFailed,
       Explanation(StartOverNote::kSignInFailed),
       {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.result));
    Harness h = WithStartOver();
    ToExplanation(h);
    const size_t sent = h.core.sent.size();
    h.flow->ContinueStartOver();
    h.SignedIn(row.result);
    EXPECT_EQ(row.view, h.view());
    EXPECT_EQ(row.then, h.sent_since(sent));
  }
  // A note goes with the next Continue's sign-in page.
  Harness h = WithStartOver();
  ToExplanation(h);
  h.flow->ContinueStartOver();
  h.SignedIn(FreshSignInResult::kFailed);
  h.flow->ContinueStartOver();
  EXPECT_EQ(Page(SetupPage::kStartOverSigningIn), h.view());
  EXPECT_EQ(2u, h.sign_ins.size());
  // A result handed back from inside begin_sign_in is taken, and the
  // listener is told of each page once, in order.
  Harness at_once = WithStartOver();
  ToExplanation(at_once);
  at_once.answer_at_once = FreshSignInResult::kSignedIn;
  at_once.told.clear();
  const size_t sent = at_once.core.sent.size();
  at_once.flow->ContinueStartOver();
  EXPECT_EQ(std::vector<Sent>{kStartOver}, at_once.sent_since(sent));
  EXPECT_EQ(std::vector<SetupView>{Page(SetupPage::kWorking)}, at_once.told);
}

TEST(DatacoreSetupFlowTest, ALateSignInIsDropped) {
  // Mac: FLOW:729-734, :745, :976-979.
  Harness h = WithStartOver();
  ToExplanation(h);
  h.flow->ContinueStartOver();
  const uint64_t first = h.sign_ins.back();
  h.flow->CancelStartOverSignIn();
  EXPECT_EQ(1, h.sign_in_cancels);
  EXPECT_EQ(Explanation(), h.view());
  const size_t sent = h.core.sent.size();
  h.flow->OnFreshSignIn(first, FreshSignInResult::kSignedIn);
  EXPECT_EQ(Explanation(), h.view());
  EXPECT_EQ(sent, h.core.sent.size());
  // An older attempt's result while a newer one waits.
  h.flow->ContinueStartOver();
  ASSERT_EQ(2u, h.sign_ins.size());
  EXPECT_NE(first, h.sign_ins.back());
  h.flow->OnFreshSignIn(first, FreshSignInResult::kSignedIn);
  EXPECT_EQ(Page(SetupPage::kStartOverSigningIn), h.view());
  EXPECT_EQ(sent, h.core.sent.size());
  // CancelStartOverSignIn off its page does nothing.
  Harness off = WithStartOver();
  ToExplanation(off);
  off.flow->CancelStartOverSignIn();
  EXPECT_EQ(0, off.sign_in_cancels);
  EXPECT_EQ(Explanation(), off.view());

  // The setup's Cancel while the sign-in waits ends it too, and closes (the
  // store holds no join).
  Harness c = WithStartOver();
  ToExplanation(c);
  c.flow->ContinueStartOver();
  const uint64_t attempt = c.sign_ins.back();
  c.flow->Cancel();
  EXPECT_EQ(1, c.sign_in_cancels);
  EXPECT_EQ(kInspect, c.last_sent());
  c.flow->OnFreshSignIn(attempt, FreshSignInResult::kSignedIn);
  EXPECT_EQ(kInspect, c.last_sent());
  // The sign-in page's own Cancel while the setup's cancel inspects: nothing
  // (one work at a time; the sign-in ended already).
  c.flow->CancelStartOverSignIn();
  EXPECT_EQ(1, c.sign_in_cancels);
  EXPECT_EQ(Page(SetupPage::kStartOverSigningIn), c.view());
  EXPECT_TRUE(c.AnswerStage(Stage::kJoinRequired));
  EXPECT_EQ(Page(SetupPage::kClosed), c.view());

  // A context without a sign-in to begin: the sign-in failed (Choice: a
  // host error, not left waiting; Mac's context always has one).
  Harness e(std::nullopt, true);
  ScriptedCore& core = e.core;
  StartOverContext empty;
  e.flow = std::make_unique<SetupFlow>(
      kStore, kName, kPlatform,
      [&core](const host_v1::Submission& sub) { return core.Submit(sub); },
      [&core](const host_v1::Submission& sub, std::string_view secret) {
        return core.SubmitSecret(sub, secret);
      },
      [&core](uint64_t ticket) { return core.TakeSecret(ticket); }, [] {},
      [](const std::string&) {}, SetupFlow::kDefaultNewProfileName, empty);
  ToExplanation(e);
  e.flow->ContinueStartOver();
  EXPECT_EQ(Explanation(StartOverNote::kSignInFailed), e.view());
  e.flow->ContinueStartOver();
  EXPECT_EQ(Explanation(StartOverNote::kSignInFailed), e.view());
}

TEST(DatacoreSetupFlowTest, StaleAuthenticationSignsInOnceMore) {
  // Mac: FLOW:754-763; Core: proto:4425-4427.
  Harness h = WithStartOver();
  ToAsking(h);
  ASSERT_EQ(1u, h.sign_ins.size());
  size_t sent = h.core.sent.size();
  EXPECT_TRUE(h.AnswerStartOver(StartOverOut::kStaleAuthentication));
  EXPECT_EQ(Page(SetupPage::kStartOverSigningIn), h.view());
  EXPECT_EQ(2u, h.sign_ins.size());
  EXPECT_EQ(sent, h.core.sent.size());
  h.SignedIn();
  EXPECT_EQ(kStartOver, h.last_sent());
  sent = h.core.sent.size();
  EXPECT_TRUE(h.AnswerStartOver(StartOverOut::kStaleAuthentication));
  EXPECT_EQ(Problem(SetupProblem::kStaleSignIn), h.view());
  EXPECT_EQ(2u, h.sign_ins.size());
  EXPECT_EQ(sent, h.core.sent.size());
  // A new Continue from the explanation has its one retry again.
  Harness again = WithStartOver();
  ToAsking(again);
  again.AnswerStartOver(StartOverOut::kStaleAuthentication);
  again.SignedIn(FreshSignInResult::kCancelled);
  ASSERT_EQ(Explanation(), again.view());
  again.flow->ContinueStartOver();
  again.SignedIn();
  again.AnswerStartOver(StartOverOut::kStaleAuthentication);
  EXPECT_EQ(Page(SetupPage::kStartOverSigningIn), again.view());
  // The first, its retry, the new Continue's, and its retry.
  EXPECT_EQ(4u, again.sign_ins.size());
}

TEST(DatacoreSetupFlowTest, EachStartOverStateShowsItsPage) {
  // Mac: FLOW:837-883; Core: proto:4374-4446. Each answer of StartOver
  // (sent from kWorking), and of a read on the waiting page.
  struct Row {
    StartOverOut outcome;
    SetupView view;
    std::vector<Sent> then;
  };
  const Row rows[] = {
      {StartOverOut::kPending, SoWaiting(kSoDate, kSoCode), {}},
      {StartOverOut::kReady, SoReady(kSoCode), {}},
      {StartOverOut::kApproved, Page(SetupPage::kWorking), {kCheck}},
      {StartOverOut::kDenied, Ended(StartOverEnd::kDenied), {}},
      {StartOverOut::kExpired, Ended(StartOverEnd::kExpired), {}},
      {StartOverOut::kBlocked, Ended(StartOverEnd::kBlocked, kSoActive), {}},
      {StartOverOut::kDevicesActive,
       Ended(StartOverEnd::kDevicesActive, kSoActive),
       {}},
      {StartOverOut::kRequestExists,
       Ended(StartOverEnd::kRequestExists, 0, kSoDate),
       {}},
      {StartOverOut::kExecuted, Page(SetupPage::kWorking), {kCreateKeys}},
      {StartOverOut::kAccountEmpty, Page(SetupPage::kWorking), {kCreateKeys}},
      {StartOverOut::kNone, JoinMethodOffering(), {}},
      {StartOverOut::kTooEarly, SoWaiting(kSoDate, ""), {}},
      {StartOverOut::kDeviceKnown,
       Problem(SetupProblem::kStartOverNotSent),
       {}},
      {StartOverOut::kConflict, Problem(SetupProblem::kStartOverNotSent), {}},
      {StartOverOut::kNotOffered, Problem(SetupProblem::kStartOverNotSent), {}},
      {StartOverOut::kNotJoinable, Problem(SetupProblem::kNotJoinable), {}},
      {StartOverOut::kNotSignedIn, Problem(SetupProblem::kNotSignedIn), {}},
      {StartOverOut::kDeviceKeyMissing,
       Problem(SetupProblem::kDeviceKeyMissing),
       {}},
      {StartOverOut::kUnavailable, Problem(SetupProblem::kUnavailable), {}},
      {StartOverOut::kBusy, Problem(SetupProblem::kBusy), {}},
      {StartOverOut::kUnspecified, Problem(SetupProblem::kFailed), {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h = WithStartOver();
    ToAsking(h);
    const size_t sent = h.core.sent.size();
    // Each answer carries every field: a page takes only those of its
    // outcome (TOO_EARLY shows no code until the next read, FLOW:875-879).
    EXPECT_TRUE(h.AnswerStartOver(row.outcome, kSoDate, kSoCode, kSoActive));
    EXPECT_EQ(row.view, h.view());
    EXPECT_EQ(row.then, h.sent_since(sent));
  }
  // TOO_EARLY after Continue: the waiting page, still one read per Tick,
  // which brings the code back.
  Harness early = WithStartOver();
  ToSoReady(early);
  early.flow->FinishStartOver();
  early.AnswerStartOver(StartOverOut::kTooEarly, kSoDate);
  EXPECT_EQ(SoWaiting(kSoDate, ""), early.view());
  const size_t before = early.core.sent.size();
  early.flow->Tick();
  early.flow->Tick();
  EXPECT_EQ(std::vector<Sent>{kReadStartOver}, early.sent_since(before));
  early.AnswerStartOver(StartOverOut::kPending, kSoDate, kSoCode);
  EXPECT_EQ(SoWaiting(kSoDate, kSoCode), early.view());
  // STALE_AUTHENTICATION from a read: the problem, no sign-in.
  Harness stale = WithStartOver();
  ToSoWaiting(stale);
  stale.flow->Tick();
  stale.AnswerStartOver(StartOverOut::kStaleAuthentication);
  EXPECT_EQ(Problem(SetupProblem::kStaleSignIn), stale.view());
  EXPECT_EQ(1u, stale.sign_ins.size());
  // UNAVAILABLE and BUSY of a read on the waiting page: the page stays, and
  // it still polls (FLOW:877-879).
  for (StartOverOut outcome :
       {StartOverOut::kUnavailable, StartOverOut::kBusy}) {
    Harness w = WithStartOver();
    ToSoWaiting(w);
    w.flow->Tick();
    EXPECT_TRUE(w.AnswerStartOver(outcome));
    EXPECT_EQ(SoWaiting(kSoDate, kSoCode), w.view());
  }
  // APPROVED goes on as a join by approval (FLOW:850-857).
  Harness approved = WithStartOver();
  ToAsking(approved);
  approved.AnswerStartOver(StartOverOut::kApproved);
  approved.AnswerApproval(ApprovalOut::kApproved);
  EXPECT_EQ(kRegister, approved.last_sent());
  // EXECUTED goes on to the first device's recovery code (FLOW:869-871).
  Harness executed = WithStartOver();
  executed.core.secret = "NEW-SECRET";
  ToSoReady(executed);
  executed.flow->FinishStartOver();
  executed.AnswerStartOver(StartOverOut::kExecuted);
  executed.AnswerKeys(Keys::kRecoveryCode);
  EXPECT_EQ(Page(SetupPage::kRecoveryCode), executed.view());
  EXPECT_EQ("NEW-SECRET", executed.flow->recovery_code());
}

TEST(DatacoreSetupFlowTest, TickReadsTheStartOverRequestOnlyWhileWaiting) {
  // Mac: FLOW:640-657 (the one loop reads ReadStartOver on startOverWaiting),
  // :773-774 (no working page for a polled read).
  Harness h = WithStartOver();
  ToSoWaiting(h);
  size_t sent = h.core.sent.size();
  h.flow->Tick();
  EXPECT_EQ(std::vector<Sent>{kReadStartOver}, h.sent_since(sent));
  EXPECT_EQ(SoWaiting(kSoDate, kSoCode), h.view());
  h.flow->Tick();  // A read runs.
  EXPECT_EQ(sent + 1, h.core.sent.size());
  h.AnswerStartOver(StartOverOut::kPending, kSoDate, kSoCode);
  EXPECT_EQ(SoWaiting(kSoDate, kSoCode), h.view());
  h.flow->Tick();
  EXPECT_EQ(sent + 2, h.core.sent.size());
  h.AnswerStartOver(StartOverOut::kReady, kSoDate, kSoCode);
  EXPECT_EQ(SoReady(kSoCode), h.view());
  sent = h.core.sent.size();
  h.flow->Tick();  // Ready does not poll.
  EXPECT_EQ(sent, h.core.sent.size());
  // Nor the explanation and an end.
  Harness e = WithStartOver();
  ToExplanation(e);
  sent = e.core.sent.size();
  e.flow->Tick();
  EXPECT_EQ(sent, e.core.sent.size());
  Harness d = WithStartOver();
  ToEnded(d, StartOverOut::kDenied);
  sent = d.core.sent.size();
  d.flow->Tick();
  EXPECT_EQ(sent, d.core.sent.size());
}

TEST(DatacoreSetupFlowTest, TheNoticeReadsOnWaitingAndReady) {
  // Mac: FLOW:788-793, :771-775 (a read off a polling page shows working).
  Harness w = WithStartOver();
  ToSoWaiting(w);
  size_t sent = w.core.sent.size();
  w.flow->OnStartOverNotice();
  EXPECT_EQ(std::vector<Sent>{kReadStartOver}, w.sent_since(sent));
  EXPECT_EQ(SoWaiting(kSoDate, kSoCode), w.view());
  w.flow->OnStartOverNotice();  // A read runs: nothing more.
  w.flow->Tick();
  EXPECT_EQ(sent + 1, w.core.sent.size());

  Harness r = WithStartOver();
  ToSoReady(r);
  sent = r.core.sent.size();
  r.flow->OnStartOverNotice();
  EXPECT_EQ(std::vector<Sent>{kReadStartOver}, r.sent_since(sent));
  EXPECT_EQ(Page(SetupPage::kWorking), r.view());
  r.AnswerStartOver(StartOverOut::kDenied);
  EXPECT_EQ(Ended(StartOverEnd::kDenied), r.view());

  // Nowhere else, and not while a work runs.
  Harness o = WithStartOver();
  ToExplanation(o);
  sent = o.core.sent.size();
  o.flow->OnStartOverNotice();
  EXPECT_EQ(Explanation(), o.view());
  o.flow->ContinueStartOver();
  o.flow->OnStartOverNotice();
  EXPECT_EQ(Page(SetupPage::kStartOverSigningIn), o.view());
  EXPECT_EQ(sent, o.core.sent.size());
  o.SignedIn();
  sent = o.core.sent.size();
  o.flow->OnStartOverNotice();  // StartOver runs.
  EXPECT_EQ(sent, o.core.sent.size());
  Harness n = WithStartOver();
  ToEnded(n, StartOverOut::kDenied);
  sent = n.core.sent.size();
  n.flow->OnStartOverNotice();
  EXPECT_EQ(sent, n.core.sent.size());
  Harness j = WithStartOver();
  j.ToWaiting();
  sent = j.core.sent.size();
  j.flow->OnStartOverNotice();
  EXPECT_EQ(sent, j.core.sent.size());
}

TEST(DatacoreSetupFlowTest, FinishIsSentAtMostOncePerPress) {
  // Mac: FLOW:821-833; Core: proto:420-425 ("never by itself, and never
  // again by itself after any answer"); DOC:724.
  Harness h = WithStartOver();
  ToSoReady(h);
  size_t sent = h.core.sent.size();
  h.flow->FinishStartOver();
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  EXPECT_EQ(std::vector<Sent>{kFinishStartOver}, h.sent_since(sent));
  h.flow->FinishStartOver();  // No ready page any more.
  EXPECT_EQ(sent + 1, h.core.sent.size());
  EXPECT_TRUE(h.AnswerStartOver(StartOverOut::kUnavailable));
  EXPECT_EQ(Problem(SetupProblem::kStartOverNotFinished), h.view());
  // Try again reads where the request stands; it never deletes.
  sent = h.core.sent.size();
  h.flow->Retry();
  h.AnswerStage(Stage::kStartOverPending);
  EXPECT_EQ((std::vector<Sent>{kInspect, kReadStartOver}), h.sent_since(sent));
  h.AnswerStartOver(StartOverOut::kReady, kSoDate, kSoCode);
  EXPECT_EQ(SoReady(kSoCode), h.view());
  h.flow->Tick();
  h.flow->OnStartOverNotice();
  h.AnswerStartOver(StartOverOut::kReady, kSoDate, kSoCode);
  size_t finishes = 0;
  for (const Sent& one : h.core.sent) {
    finishes += one == kFinishStartOver ? 1 : 0;
  }
  EXPECT_EQ(1u, finishes);
  // BUSY is the same problem.
  Harness b = WithStartOver();
  ToSoReady(b);
  b.flow->FinishStartOver();
  b.AnswerStartOver(StartOverOut::kBusy);
  EXPECT_EQ(Problem(SetupProblem::kStartOverNotFinished), b.view());
  // No other answer, start or input sends it: every outcome of every work.
  for (int outcome = 0; outcome <= 21; ++outcome) {
    SCOPED_TRACE(outcome);
    Harness a = WithStartOver();
    ToSoWaiting(a);
    a.flow->Tick();
    a.AnswerStartOver(static_cast<StartOverOut>(outcome), kSoDate, kSoCode);
    a.flow->Tick();
    a.flow->OnStartOverNotice();
    for (const Sent& one : a.core.sent) {
      EXPECT_NE(kFinishStartOver, one);
    }
  }
}

TEST(DatacoreSetupFlowTest, CancelRequestWithdrawsIt) {
  // Mac: FLOW:797-815.
  for (bool ready : {false, true}) {
    SCOPED_TRACE(ready);
    Harness h = WithStartOver();
    if (ready) {
      ToSoReady(h);
    } else {
      ToSoWaiting(h);
    }
    const size_t sent = h.core.sent.size();
    h.flow->CancelStartOverRequest();
    EXPECT_EQ(Page(SetupPage::kWorking), h.view());
    EXPECT_EQ(std::vector<Sent>{kCancelStartOver}, h.sent_since(sent));
    EXPECT_FALSE(h.view().polls);
    h.flow->Tick();
    EXPECT_EQ(sent + 1, h.core.sent.size());
    EXPECT_TRUE(h.AnswerStartOver(StartOverOut::kNone));
    EXPECT_EQ(JoinMethodOffering(), h.view());
  }
  struct Row {
    StartOverOut outcome;
    SetupView view;
  };
  const Row rows[] = {
      {StartOverOut::kUnavailable,
       Problem(SetupProblem::kStartOverNotCancelled)},
      {StartOverOut::kBusy, Problem(SetupProblem::kStartOverNotCancelled)},
      {StartOverOut::kDenied, Ended(StartOverEnd::kDenied)},
      {StartOverOut::kPending, SoWaiting(kSoDate, kSoCode)},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h = WithStartOver();
    ToSoWaiting(h);
    h.flow->CancelStartOverRequest();
    h.AnswerStartOver(row.outcome, kSoDate, kSoCode);
    EXPECT_EQ(row.view, h.view());
  }
  // Elsewhere nothing.
  Harness e = WithStartOver();
  ToExplanation(e);
  const size_t sent = e.core.sent.size();
  e.flow->CancelStartOverRequest();
  EXPECT_EQ(Explanation(), e.view());
  EXPECT_EQ(sent, e.core.sent.size());
}

TEST(DatacoreSetupFlowTest, CloseKeepsTheRequest) {
  // Mac: FLOW:971-984; VIEW:36-46 (Close); DOC:723.
  using Route = void (*)(Harness&);
  const Route routes[] = {
      ToSoWaiting,
      ToSoReady,
      ToExplanation,
      [](Harness& h) { ToEnded(h, StartOverOut::kDenied); },
  };
  for (Route route : routes) {
    Harness h = WithStartOver();
    route(h);
    const size_t sent = h.core.sent.size();
    h.flow->Cancel();
    EXPECT_EQ(std::vector<Sent>{kInspect}, h.sent_since(sent));
    EXPECT_TRUE(h.AnswerStage(Stage::kStartOverPending));
    EXPECT_EQ(Page(SetupPage::kClosed), h.view());
    EXPECT_EQ(sent + 1, h.core.sent.size());
  }
  // A Cancel while a read runs on the waiting page waits for its answer,
  // then closes; the request stays.
  Harness r = WithStartOver();
  ToSoWaiting(r);
  r.flow->Tick();
  r.flow->Cancel();
  const size_t sent = r.core.sent.size();
  r.AnswerStartOver(StartOverOut::kPending, kSoDate, kSoCode);
  EXPECT_EQ(std::vector<Sent>{kInspect}, r.sent_since(sent));
  r.AnswerStage(Stage::kStartOverPending);
  EXPECT_EQ(Page(SetupPage::kClosed), r.view());
}

TEST(DatacoreSetupFlowTest, StartOnAPendingRequestReadsIt) {
  // Mac: FLOW:497-500, :1171-1172; DOC:736.
  Harness h = WithStartOver();
  h.flow->Start();
  EXPECT_TRUE(h.AnswerStage(Stage::kStartOverPending));
  EXPECT_EQ((std::vector<Sent>{kInspect, kReadStartOver}), h.core.sent);
  EXPECT_EQ(Page(SetupPage::kWorking), h.view());
  h.AnswerStartOver(StartOverOut::kPending, kSoDate, kSoCode);
  EXPECT_EQ(SoWaiting(kSoDate, kSoCode), h.view());

  Harness k = WithStartOver();
  k.flow->Start();
  k.AnswerStage(Stage::kJoinRequired);
  EXPECT_TRUE(k.AnswerKeys(Keys::kStartOverPending));
  EXPECT_EQ((std::vector<Sent>{kInspect, kCreateKeys, kReadStartOver}),
            k.core.sent);
  k.AnswerStartOver(StartOverOut::kReady, kSoDate, kSoCode);
  EXPECT_EQ(SoReady(kSoCode), k.view());
}

TEST(DatacoreSetupFlowTest, FromAnApprovalWaitToStartingOver) {
  // Mac: FLOW:611-637 (a withdrawn join shows the join method), :699-702;
  // Core: proto:381-382 (StartOver withdraws a join by approval first).
  Harness h = WithStartOver();
  h.ToJoinMethod();
  h.flow->RequestApproval();
  h.AnswerApproval(ApprovalOut::kWaiting, "ABCD-1234", 5000);
  ASSERT_TRUE(h.view().polls);
  h.flow->Tick();
  h.AnswerApproval(ApprovalOut::kCancelled);
  EXPECT_EQ(JoinMethodOffering(), h.view());
  h.flow->ShowStartOver();
  EXPECT_EQ(Explanation(), h.view());
  EXPECT_FALSE(h.view().polls);
  h.flow->ContinueStartOver();
  h.SignedIn();
  EXPECT_EQ(kStartOver, h.last_sent());
  h.AnswerStartOver(StartOverOut::kPending, kSoDate, kSoCode);
  EXPECT_TRUE(h.view().polls);
}

TEST(DatacoreSetupFlowTest, NothingOfTheRequestIsLogged) {
  // Mac: FLOW:224-263 (page names; the end's name only, "no date reaches a
  // log"); DOC "Logs".
  constexpr char kDevice[] = "DEV-NAME-1";
  Harness h(std::nullopt, true);
  // A flow whose device name is the one to look for.
  ScriptedCore& core = h.core;
  StartOverContext context;
  context.begin_sign_in = [&h](uint64_t attempt) {
    h.sign_ins.push_back(attempt);
  };
  context.cancel_sign_in = [] {};
  h.flow = std::make_unique<SetupFlow>(
      kStore, kDevice, kPlatform,
      [&core](const host_v1::Submission& s) { return core.Submit(s); },
      [&core](const host_v1::Submission& s, std::string_view secret) {
        return core.SubmitSecret(s, secret);
      },
      [&core](uint64_t ticket) { return core.TakeSecret(ticket); }, [] {},
      [&core](const std::string& line) { core.log.push_back(line); },
      SetupFlow::kDefaultNewProfileName, std::move(context));
  h.ToJoinMethod();
  h.flow->ShowStartOver();
  h.flow->ContinueStartOver();
  h.SignedIn(FreshSignInResult::kWrongAccount);
  h.flow->ContinueStartOver();
  h.SignedIn();
  h.AnswerStartOver(StartOverOut::kPending, kSoDate, kSoCode);
  h.flow->Tick();
  h.AnswerStartOver(StartOverOut::kReady, kSoDate, kSoCode);
  h.flow->FinishStartOver();
  h.AnswerStartOver(StartOverOut::kBlocked, 0, "", kSoActive);
  ASSERT_EQ(Ended(StartOverEnd::kBlocked, kSoActive), h.view());
  bool waiting = false;
  bool ended = false;
  bool note = false;
  for (const std::string& line : h.core.log) {
    SCOPED_TRACE(line);
    for (const std::string& value :
         {std::string(kSoCode), std::string("ABCD"), std::string(kDevice),
          std::to_string(kSoDate), std::to_string(kSoActive),
          std::string("1700000000"), std::string("1690000000")}) {
      EXPECT_EQ(std::string::npos, line.find(value));
    }
    waiting = waiting || line == "[setup] page startOverWaiting";
    ended = ended || line == "[setup] page startOverEnded(blocked)";
    note = note || line == "[setup] page startOverExplanation(wrongAccount)";
  }
  EXPECT_TRUE(waiting);
  EXPECT_TRUE(ended);
  EXPECT_TRUE(note);
}

}  // namespace
}  // namespace phi_datacore::sync
