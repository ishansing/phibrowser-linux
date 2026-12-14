// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// "Use your account's data" in the setup flow of datacore/ over a scripted
// core and a scripted record. The contract is the data
// core's phi_host.proto (pin 823f8e2) and Mac's data-core branch (MACDC =
// phibrowser-mac origin/integration/phi-data-core 84ad0715): "FLOW:N" =
// Sources/DataCore/DataCoreSyncSetup.swift, "REPL:N" =
// Sources/DataCore/DataCoreReplace.swift, "VIEW:N" =
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/setup_flow.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {
namespace {

using S = host_v1::Submission;
using C = host_v1::Completed;
using Outcome = host_v1::LocalReplacementOutcome;
using Admission = host_v1::ReplaceAdmission;

constexpr char kStore[] = "store-1";

std::string Operation(char fill) {
  return std::string(16, fill);
}

// Default (fixed) and Home (register new); the account's A0 and A1.
host_v1::PairingView View() {
  host_v1::PairingView view;
  host_v1::PairingLocalProfile def;
  def.id = "Default";
  def.name = "Person 1";
  def.is_default = true;
  def.fixed = true;
  def.proposal.emplace<host_v1::PairingLocalProfile::kAccountProfile>("A0");
  host_v1::PairingLocalProfile home;
  home.id = "Profile 2";
  home.name = "Home";
  home.proposal.emplace<host_v1::PairingLocalProfile::kRegisterNew>();
  view.profiles = {def, home};
  host_v1::PairingAccountProfile a0;
  a0.id = "A0";
  host_v1::PairingAccountProfile a1;
  a1.id = "A1";
  a1.creatable = true;
  view.account_profiles = {a0, a1};
  return view;
}

host_v1::ReplacePlan Plan(Admission admission = Admission::kReplaceable,
                          bool holds_data = true) {
  host_v1::ReplacePlan plan;
  plan.admission = admission;
  plan.removed_profiles = {"Profile 2"};
  host_v1::ReplaceDeviceCounts device;
  device.holds_data = holds_data;
  plan.device = device;
  return plan;
}

// The flow with a replace context; what it submitted, asked of the record
// and told.
struct Harness {
  std::vector<S> sent;
  std::vector<uint64_t> tickets;
  uint64_t next_ticket = 100;
  std::vector<std::string> log;
  int paired = 0;
  // The record's calls, in order: "read", "write", "remove".
  std::vector<std::string> record_calls;
  std::vector<ReplaceRecord> written;
  // The duties: what they were asked, what they answer, and whether they
  // destroy the flow.
  std::vector<std::vector<std::string>> duties;
  std::optional<ReplaceRefusal> refusal;
  bool destroy_in_duties = false;
  // Every input the duties saw: the page and what was asked of the record.
  std::optional<SetupPage> page_in_duties;
  size_t record_calls_in_duties = 0;
  char next_operation = 'a';
  std::unique_ptr<SetupFlow> flow;

  explicit Harness(bool with_context = true) {
    ReplaceContext context;
    context.duties = [this](const std::vector<std::string>& profiles) {
      duties.push_back(profiles);
      page_in_duties = flow->view().page;
      record_calls_in_duties = record_calls.size();
      if (destroy_in_duties) {
        flow.reset();
      }
      return refusal;
    };
    context.new_operation = [this] { return Operation(next_operation++); };
    context.read_record = [this] { record_calls.push_back("read"); };
    context.write_record = [this](ReplaceRecord record) {
      record_calls.push_back("write");
      written.push_back(std::move(record));
    };
    context.remove_record = [this] { record_calls.push_back("remove"); };
    auto submit = [this](const S& submission) {
      sent.push_back(submission);
      tickets.push_back(next_ticket);
      return SetupFlow::Submitted{SetupFlow::SubmitStatus::kAccepted,
                                  next_ticket++};
    };
    auto submit_secret = [submit](const S& submission, std::string_view) {
      return submit(submission);
    };
    flow = std::make_unique<SetupFlow>(
        kStore, "host-1", "linux", submit, submit_secret,
        [](uint64_t) { return std::optional<std::string>(); },
        [this] { ++paired; },
        [this](const std::string& line) { log.push_back(line); },
        SetupFlow::kDefaultNewProfileName, std::nullopt,
        with_context ? std::optional<ReplaceContext>(std::move(context))
                     : std::nullopt);
  }

  uint64_t last() const { return tickets.empty() ? 0 : tickets.back(); }
  const SetupView& view() const { return flow->view(); }
  size_t last_index() const { return sent.size() - 1; }
  // The index of the work type of the last submission.
  size_t last_kind() const { return sent.back().work.index(); }

  template <size_t I, typename T>
  bool Answer(T value) {
    C completed;
    completed.ticket = last();
    completed.result.emplace<I>(std::move(value));
    return flow->OnCompleted(completed);
  }
  bool AnswerStage(host_v1::SetupStage stage) {
    host_v1::SetupState state;
    state.stage = stage;
    return Answer<C::kSetupState>(state);
  }
  void ReadNone() {
    ReplaceRecordRead read;
    read.readable = true;
    flow->OnReplaceRecordRead(read);
  }
  void ReadRecord(bool replaced, std::string operation = Operation('z')) {
    ReplaceRecordRead read;
    read.readable = true;
    read.record = ReplaceRecord{std::move(operation), {"Profile 2"}, replaced};
    flow->OnReplaceRecordRead(read);
  }
  bool AnswerRegister() {
    host_v1::DeviceRegistration registration;
    registration.outcome = host_v1::DeviceRegistrationOutcome::kRegistered;
    return Answer<C::kDeviceRegistration>(registration);
  }
  bool AnswerReview(host_v1::PairingReviewState state =
                        host_v1::PairingReviewState::kChoicesRequired) {
    host_v1::PairingReview review;
    review.state = state;
    review.view = View();
    return Answer<C::kPairingReview>(review);
  }
  bool AnswerPreview(host_v1::ReplacePreviewState state,
                     std::optional<host_v1::ReplacePlan> plan = Plan()) {
    host_v1::ReplacePreview preview;
    preview.state = state;
    preview.plan = std::move(plan);
    return Answer<C::kReplacePreview>(preview);
  }
  bool AnswerReplace(Outcome outcome) {
    host_v1::LocalReplacement replacement;
    replacement.outcome = outcome;
    return Answer<C::kLocalReplacement>(replacement);
  }
  bool AnswerEvaluation(bool complete,
                        bool evaluated = true,
                        bool a1_creatable = true) {
    host_v1::PairingEvaluation evaluation;
    evaluation.state = evaluated ? host_v1::PairingEvaluationState::kEvaluated
                                 : host_v1::PairingEvaluationState::kBusy;
    host_v1::PairingOptions options;
    options.complete = complete;
    host_v1::PairingAccountProfileOptions a1;
    a1.account_profile = "A1";
    a1.creatable = a1_creatable;
    options.account_profiles = {a1};
    evaluation.options = options;
    return Answer<C::kPairingEvaluation>(evaluation);
  }

  // Start, the inspect answered |stage|, no record: up to the review's
  // CHOICES_REQUIRED and the preview's answer.
  void ToMethod() {
    flow->Start();
    AnswerStage(host_v1::SetupStage::kKeysConfirmed);
    ReadNone();
    AnswerRegister();
    AnswerReview();
    AnswerPreview(host_v1::ReplacePreviewState::kPreviewed);
  }
  void ToConfirm() {
    ToMethod();
    flow->ChooseAccountData();
  }
  // Up to the work's submission after the duties and the record's write.
  void ToReplaceSent() {
    ToConfirm();
    flow->ConfirmReplace();
    flow->OnReplaceRecordChanged(true);
  }
};

// Re-read 3, FLOW:463-477: the record is read after the inspect's answer
// (the page stays kChecking); none goes on where the setup stands.
TEST(DatacoreSetupReplaceTest, StartReadsTheRecordAfterTheInspect) {
  Harness h;
  h.flow->Start();
  EXPECT_TRUE(h.record_calls.empty());
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  EXPECT_EQ((std::vector<std::string>{"read"}), h.record_calls);
  EXPECT_EQ(SetupPage::kChecking, h.view().page);
  const size_t before = h.sent.size();
  h.ReadNone();
  ASSERT_EQ(before + 1, h.sent.size());
  EXPECT_TRUE(
      std::holds_alternative<host_v1::RegisterDevice>(h.sent.back().work));
}

// FLOW:465: a busy inspect never reads the record.
TEST(DatacoreSetupReplaceTest, ABusyInspectReadsNoRecord) {
  Harness h;
  h.flow->Start();
  host_v1::SetupState busy;
  busy.busy = true;
  h.Answer<C::kSetupState>(busy);
  EXPECT_TRUE(h.record_calls.empty());
  EXPECT_EQ(SetupPage::kProblem, h.view().page);
  EXPECT_EQ(SetupProblem::kBusy, h.view().problem);
}

// FLOW:469-472: an unreadable record: kFailed, nothing sent, one line
// without content.
TEST(DatacoreSetupReplaceTest, AnUnreadableRecordIsAProblem) {
  Harness h;
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  const size_t before = h.sent.size();
  h.flow->OnReplaceRecordRead(ReplaceRecordRead());
  EXPECT_EQ(before, h.sent.size());
  EXPECT_EQ(SetupPage::kProblem, h.view().page);
  EXPECT_EQ(SetupProblem::kFailed, h.view().problem);
  EXPECT_NE(std::find(h.log.begin(), h.log.end(),
                      "[setup] the replace record cannot be read"),
            h.log.end());
}

// FLOW:474: a record not replaced: the same work again on kReplacing,
// without the duties.
TEST(DatacoreSetupReplaceTest, ARecordNotReplacedIsSentAgain) {
  Harness h;
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kPaired);
  h.ReadRecord(false, Operation('q'));
  EXPECT_EQ(SetupPage::kReplacing, h.view().page);
  EXPECT_TRUE(h.duties.empty());
  const auto* work = std::get_if<S::kReplaceLocalData>(&h.sent.back().work);
  ASSERT_NE(nullptr, work);
  EXPECT_EQ(kStore, work->store);
  EXPECT_EQ(Operation('q'), work->operation);
  EXPECT_EQ((std::vector<std::string>{"Profile 2"}), work->profiles);
}

// FLOW:475, :1227-1228: a record replaced: where the setup stands, and the
// review's CHOICES_REQUIRED pairs after the replace (no preview).
TEST(DatacoreSetupReplaceTest, ARecordReplacedPairsWithTheReplacesChoices) {
  Harness h;
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  h.ReadRecord(true);
  h.AnswerRegister();
  h.AnswerReview();
  ASSERT_TRUE(
      std::holds_alternative<host_v1::EvaluatePairing>(h.sent.back().work));
  // The first evaluation: the proposal only.
  EXPECT_TRUE(std::get<host_v1::EvaluatePairing>(h.sent.back().work)
                  .choices.value_or(host_v1::PairingChoices())
                  .create.empty());
  h.AnswerEvaluation(/*complete=*/false);
  // FLOW:1136-1138: the creatable account Profile no row stands for.
  ASSERT_TRUE(
      std::holds_alternative<host_v1::EvaluatePairing>(h.sent.back().work));
  EXPECT_EQ((std::vector<std::string>{"A1"}),
            std::get<host_v1::EvaluatePairing>(h.sent.back().work)
                .choices.value_or(host_v1::PairingChoices())
                .create);
  h.AnswerEvaluation(/*complete=*/true);
  // FLOW:1144-1145: complete -> the confirmation at once.
  const auto* confirm = std::get_if<S::kConfirmPairing>(&h.sent.back().work);
  ASSERT_NE(nullptr, confirm);
  ASSERT_TRUE(confirm->choices.has_value());
  EXPECT_EQ((std::vector<std::string>{"A1"}),
            confirm->choices.value_or(host_v1::PairingChoices()).create);
  EXPECT_EQ(SetupPage::kWorking, h.view().page);
}

// FLOW:1143: not complete -> the profiles page with the note incomplete.
TEST(DatacoreSetupReplaceTest, AnIncompletePairAfterReplaceShowsTheRows) {
  Harness h;
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  h.ReadRecord(true);
  h.AnswerRegister();
  h.AnswerReview();
  h.AnswerEvaluation(false);
  const size_t before = h.sent.size();
  h.AnswerEvaluation(false);
  EXPECT_EQ(before, h.sent.size());
  EXPECT_EQ(SetupPage::kPairing, h.view().page);
  EXPECT_EQ(PairingStep::kProfiles, h.view().step);
  EXPECT_EQ(PairingNote::kIncomplete, h.view().note);
}

// FLOW:1108-1117, :1230-1238, REPL:132-134: the offer table.
TEST(DatacoreSetupReplaceTest, TheMethodPageShowsOnlyForAnOffer) {
  using PreviewState = host_v1::ReplacePreviewState;
  struct Row {
    PreviewState state;
    std::optional<host_v1::ReplacePlan> plan;
    SetupPage page;
  };
  const Row rows[] = {
      {PreviewState::kPreviewed, Plan(), SetupPage::kMethod},
      {PreviewState::kPreviewed, Plan(Admission::kDefaultUnavailable),
       SetupPage::kMethod},
      {PreviewState::kPreviewed, Plan(Admission::kReplaceable, false),
       SetupPage::kWorking},
      {PreviewState::kPreviewed, Plan(Admission::kAccountEmpty),
       SetupPage::kWorking},
      {PreviewState::kNothingReviewed, std::nullopt, SetupPage::kWorking},
      {PreviewState::kBusy, std::nullopt, SetupPage::kProblem},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.state));
    Harness h;
    h.flow->Start();
    h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
    h.ReadNone();
    h.AnswerRegister();
    h.AnswerReview();
    ASSERT_TRUE(
        std::holds_alternative<host_v1::PreviewReplace>(h.sent.back().work));
    h.AnswerPreview(row.state, row.plan);
    EXPECT_EQ(row.page, h.view().page);
    if (row.page == SetupPage::kMethod) {
      ASSERT_TRUE(h.view().offer.has_value());
      EXPECT_EQ((std::vector<std::string>{"Home"}),
                h.view().offer.value_or(ReplaceOffer()).removed_names);
    } else if (row.page == SetupPage::kWorking) {
      // No offer: the pairing pages, the proposal evaluated.
      EXPECT_TRUE(
          std::holds_alternative<host_v1::EvaluatePairing>(h.sent.back().work));
    } else {
      EXPECT_EQ(SetupProblem::kBusy, h.view().problem);
    }
  }
}

// FLOW:1109, :1229-1231: without a context, or after a page note, no
// preview.
TEST(DatacoreSetupReplaceTest, NoPreviewWithoutContextOrWithANote) {
  Harness h(/*with_context=*/false);
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  h.AnswerRegister();
  h.AnswerReview();
  EXPECT_TRUE(
      std::holds_alternative<host_v1::EvaluatePairing>(h.sent.back().work));
  for (const S& submission : h.sent) {
    EXPECT_FALSE(
        std::holds_alternative<host_v1::PreviewReplace>(submission.work));
  }

  // With the context: the merge's evaluation answered NOTHING_REVIEWED
  // reviews again with a note, which never previews.
  Harness noted;
  noted.ToMethod();
  noted.flow->ChooseMerge();
  host_v1::PairingEvaluation nothing;
  nothing.state = host_v1::PairingEvaluationState::kNothingReviewed;
  noted.Answer<C::kPairingEvaluation>(nothing);
  ASSERT_TRUE(
      std::holds_alternative<host_v1::ReviewPairing>(noted.sent.back().work));
  noted.AnswerReview();
  EXPECT_TRUE(
      std::holds_alternative<host_v1::EvaluatePairing>(noted.sent.back().work));
}

// FLOW:1011-1030: the method page's inputs.
TEST(DatacoreSetupReplaceTest, TheMethodInputs) {
  Harness h;
  h.ToMethod();
  ASSERT_EQ(SetupPage::kMethod, h.view().page);
  // Back and Replace do nothing on the method page.
  const size_t before = h.sent.size();
  h.flow->BackToMethod();
  h.flow->ConfirmReplace();
  EXPECT_EQ(SetupPage::kMethod, h.view().page);
  EXPECT_TRUE(h.duties.empty());
  h.flow->ChooseAccountData();
  EXPECT_EQ(SetupPage::kConfirmReplace, h.view().page);
  EXPECT_FALSE(h.view().plan_changed);
  ASSERT_TRUE(h.view().offer.has_value());
  EXPECT_EQ(before, h.sent.size());
  h.flow->BackToMethod();
  EXPECT_EQ(SetupPage::kMethod, h.view().page);
  ASSERT_TRUE(h.view().offer.has_value());
  // Merge: the method view's proposal evaluated, then the profiles page.
  h.flow->ChooseMerge();
  EXPECT_TRUE(
      std::holds_alternative<host_v1::EvaluatePairing>(h.sent.back().work));
  h.AnswerEvaluation(false);
  EXPECT_EQ(SetupPage::kPairing, h.view().page);
  EXPECT_EQ(PairingStep::kProfiles, h.view().step);
  EXPECT_FALSE(h.view().note.has_value());
}

// FLOW:1035-1038, REPL:126: Replace needs a replaceable offer.
TEST(DatacoreSetupReplaceTest, DefaultUnavailableOffersNoReplace) {
  Harness h;
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  h.ReadNone();
  h.AnswerRegister();
  h.AnswerReview();
  h.AnswerPreview(host_v1::ReplacePreviewState::kPreviewed,
                  Plan(Admission::kDefaultUnavailable));
  h.flow->ChooseAccountData();
  ASSERT_EQ(SetupPage::kConfirmReplace, h.view().page);
  h.flow->ConfirmReplace();
  EXPECT_EQ(SetupPage::kConfirmReplace, h.view().page);
  EXPECT_TRUE(h.duties.empty());
  EXPECT_EQ((std::vector<std::string>{"read"}), h.record_calls);
}

// FLOW:1035-1050: the duties on kReplacing, then the record's write, then
// the work; nothing before the write's answer.
// FLOW:1037: the page shows "replacing" while the duties run: the listener
// is told before them.
TEST(DatacoreSetupReplaceTest, TheListenerHearsReplacingBeforeTheDuties) {
  Harness h;
  h.ToConfirm();
  std::vector<SetupPage> told;
  size_t duties_when_told = 99;
  h.flow->SetListener([&] {
    told.push_back(h.flow->view().page);
    if (h.flow->view().page == SetupPage::kReplacing &&
        duties_when_told == 99) {
      duties_when_told = h.duties.size();
    }
  });
  h.flow->ConfirmReplace();
  ASSERT_FALSE(told.empty());
  EXPECT_EQ(SetupPage::kReplacing, told.front());
  EXPECT_EQ(0u, duties_when_told);
}

// A listener that ends the setup on "replacing" runs no duties.
TEST(DatacoreSetupReplaceTest, AListenerThatEndsTheSetupStopsTheReplace) {
  Harness h;
  h.ToConfirm();
  h.flow->SetListener([&] {
    if (h.flow->view().page == SetupPage::kReplacing) {
      h.flow.reset();
    }
  });
  h.flow->ConfirmReplace();
  EXPECT_EQ(nullptr, h.flow);
  EXPECT_TRUE(h.duties.empty());
  EXPECT_EQ((std::vector<std::string>{"read"}), h.record_calls);
}

TEST(DatacoreSetupReplaceTest, ConfirmReplaceRunsDutiesThenWritesThenSends) {
  Harness h;
  h.ToConfirm();
  const size_t before = h.sent.size();
  h.flow->ConfirmReplace();
  ASSERT_EQ(1u, h.duties.size());
  EXPECT_EQ((std::vector<std::string>{"Profile 2"}), h.duties[0]);
  EXPECT_EQ(SetupPage::kReplacing, h.page_in_duties);
  // Nothing was written before the duties.
  EXPECT_EQ(1u, h.record_calls_in_duties);
  EXPECT_EQ((std::vector<std::string>{"read", "write"}), h.record_calls);
  ASSERT_EQ(1u, h.written.size());
  EXPECT_EQ((ReplaceRecord{Operation('a'), {"Profile 2"}, false}),
            h.written[0]);
  EXPECT_EQ(before, h.sent.size());
  EXPECT_EQ(SetupPage::kReplacing, h.view().page);
  h.flow->OnReplaceRecordChanged(true);
  ASSERT_EQ(before + 1, h.sent.size());
  const auto* work = std::get_if<S::kReplaceLocalData>(&h.sent.back().work);
  ASSERT_NE(nullptr, work);
  EXPECT_EQ(Operation('a'), work->operation);
  EXPECT_EQ((std::vector<std::string>{"Profile 2"}), work->profiles);
}

// REPL:222-243: a refusal sends nothing and writes nothing; Back from it
// shows the method page that was shown.
TEST(DatacoreSetupReplaceTest, ARefusalSendsAndWritesNothing) {
  Harness h;
  h.ToConfirm();
  h.refusal = ReplaceRefusal::kWindowsStayed;
  const size_t before = h.sent.size();
  h.flow->ConfirmReplace();
  EXPECT_EQ(SetupPage::kReplaceRefused, h.view().page);
  EXPECT_EQ(ReplaceRefusal::kWindowsStayed, h.view().refusal);
  EXPECT_EQ(before, h.sent.size());
  EXPECT_EQ((std::vector<std::string>{"read"}), h.record_calls);
  EXPECT_NE(std::find(h.log.begin(), h.log.end(),
                      "[setup] page replaceRefused(windowsStayed)"),
            h.log.end());
  h.flow->BackToMethod();
  EXPECT_EQ(SetupPage::kMethod, h.view().page);
}

// FLOW:1044-1047: a failed write sends nothing.
TEST(DatacoreSetupReplaceTest, AFailedWriteSendsNothing) {
  Harness h;
  h.ToConfirm();
  const size_t before = h.sent.size();
  h.flow->ConfirmReplace();
  h.flow->OnReplaceRecordChanged(false);
  EXPECT_EQ(before, h.sent.size());
  EXPECT_EQ(SetupPage::kProblem, h.view().page);
  EXPECT_EQ(SetupProblem::kFailed, h.view().problem);
}

// Re-read 6: the duties may destroy the flow; nothing touches it after.
TEST(DatacoreSetupReplaceTest, DutiesThatDestroyTheFlowAreSafe) {
  Harness h;
  h.ToConfirm();
  h.destroy_in_duties = true;
  h.flow->ConfirmReplace();
  EXPECT_EQ(nullptr, h.flow);
  EXPECT_EQ(1u, h.duties.size());
  EXPECT_EQ((std::vector<std::string>{"read"}), h.record_calls);
}

// FLOW:1063-1081 with REPL:77-87: each outcome's record change, page and
// next submission.
TEST(DatacoreSetupReplaceTest, EachReplacementOutcome) {
  enum class Next { kNone, kRegister, kPreview };
  struct Row {
    Outcome outcome;
    // The record call after the answer: "", "write" or "remove".
    std::string change;
    SetupPage page;
    Next next;
    std::optional<ReplaceRefusal> refusal;
  };
  const Row rows[] = {
      {Outcome::kReplaced, "write", SetupPage::kWorking, Next::kRegister, {}},
      {Outcome::kProfilesRemain, "", SetupPage::kReplaceRetry, Next::kNone, {}},
      {Outcome::kNothingReviewed,
       "remove",
       SetupPage::kWorking,
       Next::kRegister,
       {}},
      {Outcome::kAccountEmpty,
       "remove",
       SetupPage::kWorking,
       Next::kRegister,
       {}},
      {Outcome::kDefaultUnavailable,
       "remove",
       SetupPage::kWorking,
       Next::kRegister,
       {}},
      {Outcome::kPlanChanged,
       "remove",
       SetupPage::kReplacing,
       Next::kPreview,
       {}},
      {Outcome::kHistory, "remove", SetupPage::kReplaceRefused, Next::kNone,
       ReplaceRefusal::kHistory},
      {Outcome::kPendingWork, "remove", SetupPage::kReplaceRefused, Next::kNone,
       ReplaceRefusal::kPendingWork},
      {Outcome::kImportedData, "remove", SetupPage::kReplaceRefused,
       Next::kNone, ReplaceRefusal::kImportedData},
      {Outcome::kProfileNotDeletable, "remove", SetupPage::kReplaceRefused,
       Next::kNone, ReplaceRefusal::kProfileNotDeletable},
      {Outcome::kBusy, "", SetupPage::kProblem, Next::kNone, {}},
      {Outcome::kOperationReused,
       "remove",
       SetupPage::kProblem,
       Next::kNone,
       {}},
      {Outcome::kUnspecified, "", SetupPage::kProblem, Next::kNone, {}},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.outcome));
    Harness h;
    h.ToReplaceSent();
    const size_t calls = h.record_calls.size();
    const size_t sent = h.sent.size();
    h.AnswerReplace(row.outcome);
    if (row.change.empty()) {
      EXPECT_EQ(calls, h.record_calls.size());
    } else {
      ASSERT_EQ(calls + 1, h.record_calls.size());
      EXPECT_EQ(row.change, h.record_calls.back());
      // Nothing acts before the record changed.
      EXPECT_EQ(sent, h.sent.size());
      EXPECT_EQ(SetupPage::kReplacing, h.view().page);
      if (row.change == "write") {
        EXPECT_TRUE(h.written.back().replaced);
        EXPECT_EQ(Operation('a'), h.written.back().operation);
      }
      h.flow->OnReplaceRecordChanged(true);
    }
    EXPECT_EQ(row.page, h.view().page);
    switch (row.next) {
      case Next::kNone:
        EXPECT_EQ(sent, h.sent.size());
        break;
      case Next::kRegister:
        ASSERT_EQ(sent + 1, h.sent.size());
        EXPECT_TRUE(std::holds_alternative<host_v1::RegisterDevice>(
            h.sent.back().work));
        break;
      case Next::kPreview:
        ASSERT_EQ(sent + 1, h.sent.size());
        EXPECT_TRUE(std::holds_alternative<host_v1::PreviewReplace>(
            h.sent.back().work));
        break;
    }
    if (row.refusal) {
      EXPECT_EQ(*row.refusal, h.view().refusal);
    }
  }
}

// FLOW:1082-1084: a failed record change after an answer ends on kFailed
// and sends nothing.
TEST(DatacoreSetupReplaceTest, AFailedRecordChangeAfterTheAnswerFails) {
  for (const Outcome outcome :
       {Outcome::kReplaced, Outcome::kNothingReviewed}) {
    SCOPED_TRACE(static_cast<int>(outcome));
    Harness h;
    h.ToReplaceSent();
    const size_t sent = h.sent.size();
    h.AnswerReplace(outcome);
    h.flow->OnReplaceRecordChanged(false);
    EXPECT_EQ(sent, h.sent.size());
    EXPECT_EQ(SetupPage::kProblem, h.view().page);
    EXPECT_EQ(SetupProblem::kFailed, h.view().problem);
  }
}

// REPL:82-83: a work that did not complete keeps the record.
TEST(DatacoreSetupReplaceTest, AnInterruptedReplaceKeepsTheRecord) {
  Harness h;
  h.ToReplaceSent();
  const size_t calls = h.record_calls.size();
  C interrupted;
  interrupted.ticket = h.last();
  interrupted.result.emplace<C::kInterrupted>();
  h.flow->OnCompleted(interrupted);
  EXPECT_EQ(calls, h.record_calls.size());
  EXPECT_EQ(SetupPage::kProblem, h.view().page);
}

// FLOW:1088-1098: PLAN_CHANGED -> the confirmation again with the note;
// without an offer now, the registration.
TEST(DatacoreSetupReplaceTest, PlanChangedOffersAgain) {
  Harness h;
  h.ToReplaceSent();
  h.AnswerReplace(Outcome::kPlanChanged);
  h.flow->OnReplaceRecordChanged(true);
  host_v1::ReplacePlan changed = Plan();
  changed.removed_profiles = {};
  h.AnswerPreview(host_v1::ReplacePreviewState::kPreviewed, changed);
  EXPECT_EQ(SetupPage::kConfirmReplace, h.view().page);
  EXPECT_TRUE(h.view().plan_changed);
  ASSERT_TRUE(h.view().offer.has_value());
  EXPECT_TRUE(h.view().offer.value_or(ReplaceOffer()).removed_names.empty());
  EXPECT_NE(std::find(h.log.begin(), h.log.end(),
                      "[setup] page confirmReplace(planChanged)"),
            h.log.end());

  Harness gone;
  gone.ToReplaceSent();
  gone.AnswerReplace(Outcome::kPlanChanged);
  gone.flow->OnReplaceRecordChanged(true);
  gone.AnswerPreview(host_v1::ReplacePreviewState::kPreviewed,
                     Plan(Admission::kAccountEmpty));
  EXPECT_TRUE(
      std::holds_alternative<host_v1::RegisterDevice>(gone.sent.back().work));
}

// FLOW:1053-1056: Try again runs the start's body although
// Start() ran: the inspect, the record, the same work.
TEST(DatacoreSetupReplaceTest, RetryReplaceStartsAgain) {
  Harness h;
  h.ToReplaceSent();
  h.AnswerReplace(Outcome::kProfilesRemain);
  ASSERT_EQ(SetupPage::kReplaceRetry, h.view().page);
  h.flow->RetryReplace();
  EXPECT_EQ(SetupPage::kChecking, h.view().page);
  EXPECT_TRUE(
      std::holds_alternative<host_v1::InspectSetup>(h.sent.back().work));
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  EXPECT_EQ("read", h.record_calls.back());
  h.ReadRecord(false, Operation('a'));
  const auto* work = std::get_if<S::kReplaceLocalData>(&h.sent.back().work);
  ASSERT_NE(nullptr, work);
  EXPECT_EQ(Operation('a'), work->operation);
  // RetryReplace does nothing off its page.
  const size_t sent = h.sent.size();
  h.flow->RetryReplace();
  EXPECT_EQ(sent, h.sent.size());
}

// FLOW:1026-1027: Back from a refusal without a kept method page
// runs the start's body.
TEST(DatacoreSetupReplaceTest, BackFromARefusalWithoutMethodStartsAgain) {
  Harness h;
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  h.ReadRecord(false);
  h.AnswerReplace(Outcome::kHistory);
  h.flow->OnReplaceRecordChanged(true);
  ASSERT_EQ(SetupPage::kReplaceRefused, h.view().page);
  h.flow->BackToMethod();
  EXPECT_EQ(SetupPage::kChecking, h.view().page);
  EXPECT_TRUE(
      std::holds_alternative<host_v1::InspectSetup>(h.sent.back().work));
}

// Re-read 7, VIEW:35: Cancel does nothing on kReplacing, also after the
// work's answer; it is not kept for later.
TEST(DatacoreSetupReplaceTest, CancelDoesNothingWhileReplacing) {
  Harness h;
  h.ToReplaceSent();
  const size_t sent = h.sent.size();
  h.flow->Cancel();
  EXPECT_EQ(SetupPage::kReplacing, h.view().page);
  EXPECT_EQ(sent, h.sent.size());
  h.AnswerReplace(Outcome::kReplaced);
  h.flow->OnReplaceRecordChanged(true);
  // The registration goes on; no cancel's inspect.
  ASSERT_EQ(sent + 1, h.sent.size());
  EXPECT_TRUE(
      std::holds_alternative<host_v1::RegisterDevice>(h.sent.back().work));
  EXPECT_FALSE(h.view().polls);
}

// A Cancel while the start's record read waits acts at its answer.
TEST(DatacoreSetupReplaceTest, CancelDuringTheStartReadWaits) {
  Harness h;
  h.flow->Start();
  h.AnswerStage(host_v1::SetupStage::kKeysConfirmed);
  const size_t sent = h.sent.size();
  h.flow->Cancel();
  EXPECT_EQ(sent, h.sent.size());
  h.ReadNone();
  ASSERT_EQ(sent + 1, h.sent.size());
  EXPECT_TRUE(
      std::holds_alternative<host_v1::InspectSetup>(h.sent.back().work));
}

// FLOW:1299-1313: paired removes the record; done shows after its answer;
// a failed removal is logged only.
TEST(DatacoreSetupReplaceTest, PairedRemovesTheRecord) {
  for (const bool removed : {true, false}) {
    SCOPED_TRACE(removed);
    Harness h;
    h.flow->Start();
    h.AnswerStage(host_v1::SetupStage::kPaired);
    h.ReadNone();
    EXPECT_EQ("remove", h.record_calls.back());
    EXPECT_EQ(0, h.paired);
    EXPECT_NE(SetupPage::kDone, h.view().page);
    h.flow->OnReplaceRecordChanged(removed);
    EXPECT_EQ(SetupPage::kDone, h.view().page);
    EXPECT_EQ(1, h.paired);
    EXPECT_EQ(!removed,
              std::find(h.log.begin(), h.log.end(),
                        "[setup] the replace record cannot be removed") !=
                  h.log.end());
  }
}

// The page lines name the page only: no Profile name, no operation.
TEST(DatacoreSetupReplaceTest, NoNameReachesALogLine) {
  Harness h;
  h.ToReplaceSent();
  h.AnswerReplace(Outcome::kReplaced);
  h.flow->OnReplaceRecordChanged(true);
  for (const std::string& line : h.log) {
    EXPECT_EQ(std::string::npos, line.find("Home")) << line;
    EXPECT_EQ(std::string::npos, line.find("Profile 2")) << line;
    EXPECT_EQ(std::string::npos, line.find(Operation('a'))) << line;
  }
  EXPECT_NE(std::find(h.log.begin(), h.log.end(), "[setup] page method"),
            h.log.end());
  EXPECT_NE(std::find(h.log.begin(), h.log.end(), "[setup] page replacing"),
            h.log.end());
}

// Record answers that nobody waits for are dropped.
TEST(DatacoreSetupReplaceTest, UnaskedRecordAnswersAreDropped) {
  Harness h;
  h.flow->Start();
  const size_t sent = h.sent.size();
  h.flow->OnReplaceRecordChanged(true);
  h.ReadRecord(false);
  EXPECT_EQ(sent, h.sent.size());
  EXPECT_EQ(SetupPage::kChecking, h.view().page);
}

}  // namespace
}  // namespace phi_datacore::sync
