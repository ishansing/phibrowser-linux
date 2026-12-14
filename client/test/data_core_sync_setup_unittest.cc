// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The setup of sync on the first device as the settings side sees it: the
// flow's view (datacore/sync/setup_flow.h) in the protocol's words. Sources:
// "Mac: FLOW:N" and "VIEW:N" are lines of the Mac client's data-core branch,
// Sources/DataCore/DataCoreSyncSetup.swift and
// Sources/UserInterface/Preferences/Devices/DataCoreSetupView.swift; "Core:
// proto:N" is a line of phi-data-core's include/phi_host.proto.

#include <stdlib.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/store/data_core/data_core_sync_setup.h"
// Completes SyncSetupHandle, which a unique_ptr here destroys.
#include "client/store/data_core/sync_host.h"  // IWYU pragma: keep
#include "client/store/sync_setup_source.h"
#include "datacore/codec/host_v1.h"
#include "datacore/sync/pairing_draft.h"
#include "datacore/sync/setup_flow.h"
#include "gtest/gtest.h"

namespace phi_client::data_core {
namespace {

using sync::SetupPage;
using sync::SetupProblem;

// --- The flow's view in the protocol's words ---

// Every page but kClosed has its word (kClosed: "closed", which the pane
// never sends); the problem only with page "problem", device_stays only with
// "cancelled". kPairing is "pairing" (the earlier placeholder
// "choices_required" is gone); the start-over pages have their words.
TEST(SyncSetupSnapshotTest, EachPageHasItsWord) {
  const std::pair<SetupPage, const char*> cases[] = {
      {SetupPage::kChecking, "checking"},
      {SetupPage::kIntroduction, "introduction"},
      {SetupPage::kRecoveryCode, "recovery_code"},
      {SetupPage::kConfirmCode, "confirm_code"},
      {SetupPage::kJoinMethod, "join_method"},
      {SetupPage::kJoinCode, "join_code"},
      {SetupPage::kWaitingForApproval, "waiting_for_approval"},
      {SetupPage::kApprovalDenied, "approval_denied"},
      {SetupPage::kApprovalExpired, "approval_expired"},
      {SetupPage::kWorking, "working"},
      {SetupPage::kDone, "done"},
      {SetupPage::kCancelled, "cancelled"},
      {SetupPage::kProblem, "problem"},
      {SetupPage::kPairing, "pairing"},
      {SetupPage::kMethod, "method"},
      {SetupPage::kConfirmReplace, "confirm_replace"},
      {SetupPage::kReplacing, "replacing"},
      {SetupPage::kReplaceRetry, "replace_retry"},
      {SetupPage::kReplaceRefused, "replace_refused"},
      {SetupPage::kStartOverExplanation, "start_over_explanation"},
      {SetupPage::kStartOverSigningIn, "start_over_signing_in"},
      {SetupPage::kStartOverWaiting, "start_over_waiting"},
      {SetupPage::kStartOverReady, "start_over_ready"},
      {SetupPage::kStartOverEnded, "start_over_ended"},
      {SetupPage::kClosed, "closed"},
  };
  for (const auto& [page, word] : cases) {
    sync::SetupView view;
    view.page = page;
    // The flow's default problem is kFailed on every page.
    const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(view);
    EXPECT_EQ(word, snapshot.page) << word;
    EXPECT_EQ(page == SetupPage::kProblem ? "failed" : "", snapshot.problem)
        << word;
  }
}

// --- The pairing pages in the protocol's words ---

namespace host_v1 = phi_datacore::host_v1;

host_v1::PairingSpaceValue TextValue(const std::string& text) {
  host_v1::PairingSpaceValue value;
  value.kind.emplace<host_v1::PairingSpaceValue::kText>(text);
  return value;
}
host_v1::PairingSpaceValue IconValue(const std::string& icon) {
  host_v1::PairingSpaceValue value;
  value.kind.emplace<host_v1::PairingSpaceValue::kIcon>(icon);
  return value;
}
host_v1::PairingSpaceValue PercentValue(int64_t percent) {
  host_v1::PairingSpaceValue value;
  value.kind.emplace<host_v1::PairingSpaceValue::kPercent>(percent);
  return value;
}
host_v1::PairingSpaceValue DefaultValue() {
  host_v1::PairingSpaceValue value;
  value.kind.emplace<host_v1::PairingSpaceValue::kDefaultValue>();
  return value;
}
host_v1::PairingSpaceChange Change(
    host_v1::PairingSpaceField field,
    std::optional<host_v1::PairingSpaceValue> a,
    std::optional<host_v1::PairingSpaceValue> b) {
  host_v1::PairingSpaceChange change;
  change.field = field;
  change.local = std::move(a);
  change.account = std::move(b);
  return change;
}

// A review's view: this device's Default (fixed, proposed to the account's
// "acct-default"), "Work" (proposed as new) and "Home"; the account's
// default Profile and one whose name this device cannot read; this
// device's Spaces "Alpha" and "Gamma"; the account's "Alpha" and "Beta".
host_v1::PairingView AView() {
  host_v1::PairingView view;
  host_v1::PairingLocalProfile local_default;
  local_default.id = "Default";
  local_default.name = "Person 1";
  local_default.is_default = true;
  local_default.fixed = true;
  local_default.proposal.emplace<host_v1::PairingLocalProfile::kAccountProfile>(
      "acct-default");
  host_v1::PairingLocalProfile work;
  work.id = "Profile 1";
  work.name = "Work";
  work.proposal.emplace<host_v1::PairingLocalProfile::kRegisterNew>();
  host_v1::PairingLocalProfile home;
  home.id = "Profile 2";
  home.name = "Home";
  view.profiles = {local_default, work, home};
  host_v1::PairingAccountProfile account_default;
  account_default.id = "acct-default";
  account_default.name = "Main";
  account_default.is_default = true;
  host_v1::PairingAccountProfile unreadable;
  unreadable.id = "acct-unread";
  unreadable.creatable = false;
  view.account_profiles = {account_default, unreadable};
  host_v1::PairingLocalSpace alpha;
  alpha.id = "space-alpha";
  alpha.profile = "Default";
  alpha.name = "Alpha";
  host_v1::PairingLocalSpace gamma;
  gamma.id = "space-gamma";
  gamma.profile = "Default";
  gamma.name = "Gamma";
  view.spaces = {alpha, gamma};
  host_v1::PairingAccountSpace account_alpha;
  account_alpha.id = "acct-alpha";
  account_alpha.name = "Alpha";
  host_v1::PairingAccountSpace account_beta;
  account_beta.id = "acct-beta";
  account_beta.name = "Beta";
  view.account_spaces = {account_alpha, account_beta};
  view.skipped_entities = 2;
  return view;
}

// An evaluation of AView's rows with every kind of option, choice and
// change value.
host_v1::PairingOptions AnEvaluation() {
  host_v1::PairingOptions options;
  host_v1::PairingProfileOptions local_default;
  local_default.profile = "Default";
  local_default.selection
      .emplace<host_v1::PairingProfileOptions::kAccountProfile>("acct-default");
  local_default.fixed = true;
  local_default.options = {"acct-default"};
  host_v1::PairingProfileOptions work;
  work.profile = "Profile 1";
  work.selection.emplace<host_v1::PairingProfileOptions::kRegisterNew>();
  work.options = {"acct-unread"};
  host_v1::PairingProfileOptions home;
  home.profile = "Profile 2";
  home.options = {"acct-unread"};
  // The evaluation fixes Home (VIEW:653: the options row's own `fixed`).
  home.fixed = true;
  options.profiles = {local_default, work, home};
  host_v1::PairingAccountProfileOptions row;
  row.account_profile = "acct-unread";
  row.adopters = {"Profile 1", "Profile 2"};
  row.creatable = true;
  options.account_profiles = {row};
  host_v1::PairingSpaceOptions alpha;
  alpha.space = "space-alpha";
  alpha.options = {"acct-alpha", "acct-beta"};
  alpha.suggestion = "acct-alpha";
  host_v1::PairingSpaceOptions gamma;
  gamma.space = "space-gamma";
  gamma.options = {"acct-beta"};
  options.spaces = {alpha, gamma};
  options.unassigned_account_spaces = {"acct-beta", "acct-other"};
  host_v1::PairingSpaceOverwrite overwrite;
  overwrite.space = "space-alpha";
  overwrite.name = "Alpha";
  overwrite.icon_name = "star";
  overwrite.changes = {
      Change(host_v1::PairingSpaceField::kName, TextValue("Alpha"),
             TextValue("Alpha 2")),
      Change(host_v1::PairingSpaceField::kIcon, IconValue("star"),
             IconValue("moon")),
      Change(host_v1::PairingSpaceField::kColor, DefaultValue(),
             TextValue("#ff0000")),
      // A value the core left out shows as the default (VIEW:811).
      Change(host_v1::PairingSpaceField::kTheme, std::nullopt,
             TextValue("ocean")),
      Change(host_v1::PairingSpaceField::kOpacityLight, PercentValue(40),
             PercentValue(55)),
      Change(host_v1::PairingSpaceField::kOpacityDark, PercentValue(0),
             DefaultValue()),
      // A field this client does not know: Mac shows no name (VIEW:801);
      // left out here.
      Change(host_v1::PairingSpaceField::kUnspecified, TextValue("x"),
             TextValue("y")),
  };
  options.overwrites = {overwrite};
  options.complete = true;
  return options;
}

SyncPairingValue Value(std::string kind,
                       std::string text = std::string(),
                       int64_t percent = 0) {
  SyncPairingValue value;
  value.kind = std::move(kind);
  value.text = std::move(text);
  value.percent = percent;
  return value;
}

// Mac: VIEW:555-786 (what the three pages show of the draft: each device
// Profile's name, selection and the options' targets, disabled when the
// view row or the options row is fixed; the options' account rows with
// the draft's choice; each Space's choice and options; the overwrites,
// the account Spaces that come, `complete`); FLOW:279-292 (the draft's
// three maps).
TEST(SyncSetupSnapshotTest, ThePairingRowsAreTheDraftsExactly) {
  sync::PairingDraft draft(AView());
  draft.options = AnEvaluation();
  draft.profiles["Default"] =
      sync::ProfileTarget::AccountProfile("acct-default");
  draft.profiles["Profile 1"] = sync::ProfileTarget::RegisterNew();
  // Home: none chosen.
  draft.profiles.erase("Profile 2");
  draft.account_profiles["acct-unread"] =
      sync::AccountProfileTarget::AdoptedBy("Profile 2");
  draft.spaces["space-alpha"] = sync::SpaceTarget::AccountSpace("acct-alpha");
  draft.spaces["space-gamma"] = sync::SpaceTarget::AddAsNew();
  sync::SetupView view;
  view.page = SetupPage::kPairing;
  view.step = sync::PairingStep::kReview;
  view.note = sync::PairingNote::kReviewedAgain;
  view.evaluating = true;
  view.pairing = draft;

  SyncSetupSnapshot expected;
  expected.page = "pairing";
  expected.step = "review";
  expected.note = "reviewed_again";
  expected.evaluating = true;
  SyncPairingRows rows;
  rows.skipped = 2;
  rows.profiles = {
      {"Default", "Person 1", true, "acct-default", false, {"acct-default"}},
      {"Profile 1", "Work", false, "", true, {"acct-unread"}},
      {"Profile 2", "Home", true, "", false, {"acct-unread"}},
  };
  rows.account_profiles = {{"acct-default", "Main"},
                           {"acct-unread", std::nullopt}};
  rows.account_rows = {
      {"acct-unread", "adopt", "Profile 2", true, {"Profile 1", "Profile 2"}}};
  rows.spaces = {
      {"space-alpha",
       "Alpha",
       "acct-alpha",
       false,
       {"acct-alpha", "acct-beta"}},
      {"space-gamma", "Gamma", "", true, {"acct-beta"}},
  };
  rows.account_spaces = {{"acct-alpha", "Alpha"}, {"acct-beta", "Beta"}};
  rows.overwrites = {
      {"space-alpha",
       "Alpha",
       {
           {"name", Value("text", "Alpha"), Value("text", "Alpha 2")},
           {"icon", Value("icon", "star"), Value("icon", "moon")},
           {"color", Value("default"), Value("text", "#ff0000")},
           {"theme", Value("default"), Value("text", "ocean")},
           {"opacity_light", Value("percent", "", 40),
            Value("percent", "", 55)},
           {"opacity_dark", Value("percent", "", 0), Value("default")},
       }}};
  rows.unassigned_account_spaces = 2;
  rows.complete = true;
  expected.pairing = rows;
  EXPECT_EQ(expected, MakeSyncSetupSnapshot(view));

  // The account row's other choices (FLOW:284-287; VIEW:687-697).
  draft.account_profiles["acct-unread"] = sync::AccountProfileTarget::Create();
  view.pairing = draft;
  const std::vector<SyncPairingAccountRow> created =
      MakeSyncSetupSnapshot(view)
          .pairing.value_or(SyncPairingRows())
          .account_rows;
  ASSERT_EQ(1U, created.size());
  EXPECT_EQ("create", created[0].choice);
  draft.account_profiles.erase("acct-unread");
  view.pairing = draft;
  const std::vector<SyncPairingAccountRow> unchosen =
      MakeSyncSetupSnapshot(view)
          .pairing.value_or(SyncPairingRows())
          .account_rows;
  ASSERT_EQ(1U, unchosen.size());
  const SyncPairingAccountRow& none = unchosen[0];
  EXPECT_EQ("none", none.choice);
  EXPECT_EQ("", none.adopted_by);
}

// Mac: FLOW:140-160 (the steps and the notes).
TEST(SyncSetupSnapshotTest, EachStepAndNoteHasItsWord) {
  const std::pair<sync::PairingStep, const char*> steps[] = {
      {sync::PairingStep::kProfiles, "profiles"},
      {sync::PairingStep::kSpaces, "spaces"},
      {sync::PairingStep::kReview, "review"},
  };
  const std::pair<std::optional<sync::PairingNote>, const char*> notes[] = {
      {std::nullopt, ""},
      {sync::PairingNote::kIncomplete, "incomplete"},
      {sync::PairingNote::kRefused, "refused"},
      {sync::PairingNote::kReviewedAgain, "reviewed_again"},
      {sync::PairingNote::kProfileNotCreated, "profile_not_created"},
  };
  for (const auto& [step, step_word] : steps) {
    for (const auto& [note, note_word] : notes) {
      sync::SetupView view;
      view.page = SetupPage::kPairing;
      view.step = step;
      view.note = note;
      view.pairing = sync::PairingDraft(AView());
      const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(view);
      EXPECT_EQ(step_word, snapshot.step);
      EXPECT_EQ(note_word, snapshot.note);
      EXPECT_FALSE(snapshot.evaluating);
    }
  }
}

// CHOICES_REFUSED on the first evaluation shows
// the rows as chosen with no options (setup_flow.cc, FLOW:1287-1289). Mac
// VIEW:639-683, :730-786 shows them so: each Profile's menu offers only
// "Register as new" and is disabled only by the view row's `fixed`, no
// account row, each Space's menu offers only "Add as new", nothing
// overwritten, no account Spaces line, Finish disabled.
TEST(SyncSetupSnapshotTest, WithoutAnEvaluationTheRowsOfferNothing) {
  sync::PairingDraft draft(AView());
  ASSERT_FALSE(draft.options.has_value());
  sync::SetupView view;
  view.page = SetupPage::kPairing;
  view.note = sync::PairingNote::kRefused;
  view.pairing = draft;
  const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(view);
  ASSERT_TRUE(snapshot.pairing.has_value());
  const SyncPairingRows rows = snapshot.pairing.value_or(SyncPairingRows());
  const std::vector<SyncPairingProfile> profiles = {
      {"Default", "Person 1", true, "acct-default", false, {}},
      {"Profile 1", "Work", false, "", true, {}},
      // Home has no proposal: no selection.
      {"Profile 2", "Home", false, "", false, {}},
  };
  EXPECT_EQ(profiles, rows.profiles);
  EXPECT_TRUE(rows.account_rows.empty());
  ASSERT_EQ(2U, rows.spaces.size());
  EXPECT_TRUE(rows.spaces[0].options.empty());
  EXPECT_EQ("", rows.spaces[0].account_space);
  EXPECT_FALSE(rows.spaces[0].add_as_new);
  EXPECT_TRUE(rows.overwrites.empty());
  EXPECT_EQ(0U, rows.unassigned_account_spaces);
  EXPECT_FALSE(rows.complete);
  EXPECT_EQ(2U, rows.account_profiles.size());
}

// Each member is left out off its page.
TEST(SyncSetupSnapshotTest, ThePairingMembersStayOffOtherPages) {
  for (const SetupPage page : {SetupPage::kWorking, SetupPage::kDone,
                               SetupPage::kProblem, SetupPage::kCancelled}) {
    sync::SetupView view;
    view.page = page;
    view.step = sync::PairingStep::kReview;
    view.note = sync::PairingNote::kRefused;
    view.evaluating = true;
    view.pairing = sync::PairingDraft(AView());
    const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(view);
    EXPECT_EQ("", snapshot.step);
    EXPECT_EQ("", snapshot.note);
    EXPECT_FALSE(snapshot.evaluating);
    EXPECT_FALSE(snapshot.pairing.has_value());
  }
}

// The offer's counts as Mac's confirmation shows them
// (folders and holds_data not sent), with the method and the confirmation
// only; the plan's change with the confirmation; the refusal's word with
// its page.
sync::ReplaceOffer AnOffer(bool items) {
  sync::ReplaceOffer offer;
  offer.plan.admission = host_v1::ReplaceAdmission::kReplaceable;
  offer.plan.removed_profiles = {"Profile 2"};
  offer.plan.device = host_v1::ReplaceDeviceCounts{2, 3, 4, 99, 5, 6, true};
  host_v1::ReplaceAccountCounts account;
  account.profiles = 7;
  account.spaces = 8;
  if (items) {
    account.items = host_v1::ReplaceItemCounts{9, 10, 11};
  }
  offer.plan.account = account;
  offer.removed_names = {"Home"};
  return offer;
}

TEST(SyncSetupSnapshotTest, TheOfferIsThePlansCounts) {
  sync::SetupView view;
  view.page = SetupPage::kConfirmReplace;
  view.offer = AnOffer(true);
  view.plan_changed = true;
  SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(view);
  ASSERT_TRUE(snapshot.offer.has_value());
  SyncReplaceOffer expected;
  expected.replaceable = true;
  expected.device_profiles = 2;
  expected.device_spaces = 3;
  expected.device_bookmarks = 4;
  expected.device_pins = 5;
  expected.device_rules = 6;
  expected.account_profiles = 7;
  expected.account_spaces = 8;
  expected.account_items = SyncReplaceOffer::Items{9, 10, 11};
  expected.removed_profiles = {"Home"};
  EXPECT_EQ(expected, snapshot.offer.value_or(SyncReplaceOffer()));
  EXPECT_TRUE(snapshot.plan_changed);

  view.offer = AnOffer(false);
  view.offer->plan.admission = host_v1::ReplaceAdmission::kDefaultUnavailable;
  view.page = SetupPage::kMethod;
  snapshot = MakeSyncSetupSnapshot(view);
  ASSERT_TRUE(snapshot.offer.has_value());
  const SyncReplaceOffer unavailable =
      snapshot.offer.value_or(SyncReplaceOffer());
  EXPECT_FALSE(unavailable.replaceable);
  EXPECT_FALSE(unavailable.account_items.has_value());
  EXPECT_FALSE(snapshot.plan_changed) << "with the confirmation only";
}

TEST(SyncSetupSnapshotTest, TheReplaceMembersStayOffOtherPages) {
  for (const SetupPage page :
       {SetupPage::kReplacing, SetupPage::kReplaceRetry, SetupPage::kWorking,
        SetupPage::kPairing, SetupPage::kProblem}) {
    sync::SetupView view;
    view.page = page;
    view.offer = AnOffer(true);
    view.plan_changed = true;
    view.refusal = sync::ReplaceRefusal::kHistory;
    const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(view);
    EXPECT_FALSE(snapshot.offer.has_value());
    EXPECT_FALSE(snapshot.plan_changed);
    EXPECT_EQ("", snapshot.refusal);
  }
}

TEST(SyncSetupSnapshotTest, EachRefusalHasItsWord) {
  using sync::ReplaceRefusal;
  const std::pair<ReplaceRefusal, const char*> cases[] = {
      {ReplaceRefusal::kNotCurrent, "not_current"},
      {ReplaceRefusal::kImporting, "importing"},
      {ReplaceRefusal::kAgentRunning, "agent_running"},
      {ReplaceRefusal::kDefaultSpace, "default_space"},
      {ReplaceRefusal::kWindowsStayed, "windows_stayed"},
      {ReplaceRefusal::kUnknown, "unknown"},
      {ReplaceRefusal::kHistory, "history"},
      {ReplaceRefusal::kPendingWork, "pending_work"},
      {ReplaceRefusal::kImportedData, "imported_data"},
      {ReplaceRefusal::kProfileNotDeletable, "profile_not_deletable"},
  };
  for (const auto& [refusal, word] : cases) {
    sync::SetupView view;
    view.page = SetupPage::kReplaceRefused;
    view.refusal = refusal;
    EXPECT_EQ(word, MakeSyncSetupSnapshot(view).refusal) << word;
  }
}

// Mac: VIEW:510-552 (a text per problem), :533-540 (the four of starting
// over share the problem page).
TEST(SyncSetupSnapshotTest, EachProblemHasItsWord) {
  const std::pair<SetupProblem, const char*> cases[] = {
      {SetupProblem::kNotSignedIn, "not_signed_in"},
      {SetupProblem::kUnavailable, "unavailable"},
      {SetupProblem::kDeviceKeyMissing, "device_key_missing"},
      {SetupProblem::kDeviceKeyChanged, "device_key_changed"},
      {SetupProblem::kBusy, "busy"},
      {SetupProblem::kTooManyPending, "too_many_pending"},
      {SetupProblem::kNotJoinable, "not_joinable"},
      {SetupProblem::kProfilesUnavailable, "profiles_unavailable"},
      {SetupProblem::kProfileUnresolved, "profile_unresolved"},
      {SetupProblem::kFailed, "failed"},
      {SetupProblem::kStartOverNotSent, "start_over_not_sent"},
      {SetupProblem::kStaleSignIn, "stale_sign_in"},
      {SetupProblem::kStartOverNotFinished, "start_over_not_finished"},
      {SetupProblem::kStartOverNotCancelled, "start_over_not_cancelled"},
  };
  for (const auto& [problem, word] : cases) {
    sync::SetupView view;
    view.page = SetupPage::kProblem;
    view.problem = problem;
    EXPECT_EQ(word, MakeSyncSetupSnapshot(view).problem) << word;
  }
}

// Mac: VIEW:396-420 (wrong code, Back), :264-273 (device stays).
TEST(SyncSetupSnapshotTest, TheFlagsPassOnTheirPages) {
  sync::SetupView confirm;
  confirm.page = SetupPage::kConfirmCode;
  confirm.wrong_code = true;
  confirm.can_show_again = true;
  SyncSetupSnapshot expected;
  expected.page = "confirm_code";
  expected.wrong_code = true;
  expected.can_show_again = true;
  EXPECT_EQ(expected, MakeSyncSetupSnapshot(confirm));

  sync::SetupView cancelled;
  cancelled.page = SetupPage::kCancelled;
  cancelled.device_stays = true;
  EXPECT_TRUE(MakeSyncSetupSnapshot(cancelled).device_stays);
  cancelled.page = SetupPage::kDone;
  EXPECT_FALSE(MakeSyncSetupSnapshot(cancelled).device_stays);
}

// The verification code, the expiry and the poll pass with the waiting page
// only; the code also with the start-over waiting and ready pages. Core:
// proto:4309-4315; Mac: FLOW:266-272 (polls), VIEW:286-319, :99-118.
TEST(SyncSetupSnapshotTest, TheWaitingPagesFieldsPassThereOnly) {
  sync::SetupView waiting;
  waiting.page = SetupPage::kWaitingForApproval;
  waiting.verification_code = "AB12-CD34";
  waiting.expires_ms = 1700000000123;
  waiting.polls = true;
  SyncSetupSnapshot expected;
  expected.page = "waiting_for_approval";
  expected.verification_code = "AB12-CD34";
  expected.expires_ms = 1700000000123;
  expected.polls = true;
  EXPECT_EQ(expected, MakeSyncSetupSnapshot(waiting));

  sync::SetupView join;
  join.page = SetupPage::kJoinCode;
  join.wrong_code = true;
  EXPECT_TRUE(MakeSyncSetupSnapshot(join).wrong_code);

  for (const SetupPage page : {SetupPage::kJoinMethod, SetupPage::kWorking,
                               SetupPage::kStartOverEnded}) {
    SCOPED_TRACE(static_cast<int>(page));
    sync::SetupView other = waiting;
    other.page = page;
    const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(other);
    EXPECT_EQ("", snapshot.verification_code);
    EXPECT_EQ(0, snapshot.expires_ms);
  }
  for (const SetupPage page :
       {SetupPage::kStartOverWaiting, SetupPage::kStartOverReady}) {
    SCOPED_TRACE(static_cast<int>(page));
    sync::SetupView other = waiting;
    other.page = page;
    const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(other);
    EXPECT_EQ("AB12-CD34", snapshot.verification_code);
    EXPECT_EQ(0, snapshot.expires_ms) << "the join's expiry only";
  }
  // The start-over page that reads its request polls too: the owner's
  // timer keeps driving the flow's Tick there (FLOW:266-272).
  sync::SetupView start_over = waiting;
  start_over.page = SetupPage::kStartOverWaiting;
  EXPECT_TRUE(MakeSyncSetupSnapshot(start_over).polls);
}

// Each start-over member passes
// with its page only. Mac: VIEW:166-169 (the third choice), :69-86 (the
// note), :179-185 (waiting: date and code), :186-191 (ready), :1230-1283
// (the ends, with their dates).
TEST(SyncSetupSnapshotTest, TheStartOverMembersPassWithTheirPages) {
  // Every start-over field set, on each page in turn.
  sync::SetupView all;
  all.offers_start_over = true;
  all.start_over_note = sync::StartOverNote::kWrongAccount;
  all.execute_after_ms = 1700000000456;
  all.verification_code = "EF56-GH78";
  all.start_over_end = sync::StartOverEnd::kBlocked;
  all.last_active_ms = 1690000000789;

  sync::SetupView method = all;
  method.page = SetupPage::kJoinMethod;
  SyncSetupSnapshot expected;
  expected.page = "join_method";
  expected.offers_start_over = true;
  EXPECT_EQ(expected, MakeSyncSetupSnapshot(method));
  method.offers_start_over = false;
  EXPECT_FALSE(MakeSyncSetupSnapshot(method).offers_start_over);

  for (const auto& [note, word] :
       {std::pair{sync::StartOverNote::kSignInFailed, "sign_in_failed"},
        std::pair{sync::StartOverNote::kWrongAccount, "wrong_account"}}) {
    sync::SetupView explanation = all;
    explanation.page = SetupPage::kStartOverExplanation;
    explanation.start_over_note = note;
    expected = SyncSetupSnapshot();
    expected.page = "start_over_explanation";
    expected.start_over_note = word;
    EXPECT_EQ(expected, MakeSyncSetupSnapshot(explanation)) << word;
  }
  sync::SetupView plain = all;
  plain.page = SetupPage::kStartOverExplanation;
  plain.start_over_note.reset();
  EXPECT_EQ("", MakeSyncSetupSnapshot(plain).start_over_note);

  sync::SetupView signing_in = all;
  signing_in.page = SetupPage::kStartOverSigningIn;
  expected = SyncSetupSnapshot();
  expected.page = "start_over_signing_in";
  EXPECT_EQ(expected, MakeSyncSetupSnapshot(signing_in));

  sync::SetupView waiting = all;
  waiting.page = SetupPage::kStartOverWaiting;
  waiting.polls = true;
  expected = SyncSetupSnapshot();
  expected.page = "start_over_waiting";
  expected.verification_code = "EF56-GH78";
  expected.execute_after_ms = 1700000000456;
  expected.polls = true;
  EXPECT_EQ(expected, MakeSyncSetupSnapshot(waiting));

  sync::SetupView ready = all;
  ready.page = SetupPage::kStartOverReady;
  expected = SyncSetupSnapshot();
  expected.page = "start_over_ready";
  expected.verification_code = "EF56-GH78";
  EXPECT_EQ(expected, MakeSyncSetupSnapshot(ready));

  const std::pair<sync::StartOverEnd, const char*> ends[] = {
      {sync::StartOverEnd::kDevicesActive, "devices_active"},
      {sync::StartOverEnd::kBlocked, "blocked"},
      {sync::StartOverEnd::kRequestExists, "request_exists"},
      {sync::StartOverEnd::kDenied, "denied"},
      {sync::StartOverEnd::kExpired, "expired"},
  };
  for (const auto& [end, word] : ends) {
    sync::SetupView ended = all;
    ended.page = SetupPage::kStartOverEnded;
    ended.start_over_end = end;
    expected = SyncSetupSnapshot();
    expected.page = "start_over_ended";
    expected.start_over_end = word;
    if (end == sync::StartOverEnd::kDevicesActive ||
        end == sync::StartOverEnd::kBlocked) {
      expected.last_active_ms = 1690000000789;
    }
    if (end == sync::StartOverEnd::kRequestExists) {
      expected.execute_after_ms = 1700000000456;
    }
    EXPECT_EQ(expected, MakeSyncSetupSnapshot(ended)) << word;
  }

  // None of them anywhere else.
  for (const SetupPage page :
       {SetupPage::kWorking, SetupPage::kProblem, SetupPage::kIntroduction,
        SetupPage::kWaitingForApproval}) {
    sync::SetupView other = all;
    other.page = page;
    const SyncSetupSnapshot snapshot = MakeSyncSetupSnapshot(other);
    EXPECT_FALSE(snapshot.offers_start_over);
    EXPECT_EQ("", snapshot.start_over_note);
    EXPECT_EQ(0, snapshot.execute_after_ms);
    EXPECT_EQ("", snapshot.start_over_end);
    EXPECT_EQ(0, snapshot.last_active_ms);
  }
}

TEST(SyncSetupSnapshotTest, NoHandleNoSource) {
  EXPECT_EQ(nullptr, MakeDataCoreSyncSetup(nullptr));
}

}  // namespace
}  // namespace phi_client::data_core
