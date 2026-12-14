// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The onboarding's usage session: Mac's
// OOBEAnalyticsSession (phibrowser-mac Sources/UserInterface/Onboarding/
// OOBEAnalyticsSession.swift, dev 3a026ec8) as a pure class, Windows' shape
// (phibrowser-win client/phi_oobe_analytics.h). Times are given by the test.

#include "client/oobe_analytics.h"

#include <optional>
#include <string>
#include <vector>

#include "base/values.h"
#include "client/access_state.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Step = OobeAnalyticsSession::Step;
using Event = OobeAnalyticsSession::Event;
using Interruption = OobeAnalyticsSession::Interruption;

class OobeAnalyticsTest : public testing::Test {
 protected:
  OobeAnalyticsTest()
      : session_([this](const Event& event) { events_.push_back(event); }) {}

  std::vector<std::string> Names() const {
    std::vector<std::string> names;
    names.reserve(events_.size());
    for (const Event& event : events_) {
      names.push_back(event.name);
    }
    return names;
  }

  std::vector<Event> events_;
  OobeAnalyticsSession session_;
};

// Mac OS:11-40: the seven steps' names, indices and guest flags.
TEST(OobeStepsTest, NamesIndicesAndGuestFlagAreMacs) {
  struct Row {
    Step step;
    const char* name;
    int index;
    bool guest;
  };
  const Row rows[] = {
      {Step::kLogin, "login", 1, false},
      {Step::kSetName, "set_name", 2, false},
      {Step::kSetTheme, "set_theme", 3, false},
      {Step::kLayoutSelection, "layout_selection", 4, false},
      {Step::kPasswordManager, "password_manager", 5, false},
      {Step::kNextStep, "next_step", 6, false},
      {Step::kGuestPrivacy, "guest_privacy", 2, true},
  };
  for (const Row& row : rows) {
    EXPECT_EQ(std::string(OobeAnalyticsSession::StepName(row.step)), row.name);
    EXPECT_EQ(OobeAnalyticsSession::StepIndex(row.step), row.index) << row.name;
    EXPECT_EQ(OobeAnalyticsSession::StepIsGuest(row.step), row.guest)
        << row.name;
  }
}

// Linux's six pages map onto Mac's steps; the waiting
// page of the sign-in is Mac's login step (LoginViewController.swift
// :395-397). Mac has no theme or password manager page here.
TEST(OobeStepsTest, LinuxPagesMapOntoMacSteps) {
  EXPECT_EQ(OobeStepForPage(OnboardingPage::kLogin), Step::kLogin);
  EXPECT_EQ(OobeStepForPage(OnboardingPage::kSigningIn), Step::kLogin);
  EXPECT_EQ(OobeStepForPage(OnboardingPage::kGuestPrivacy),
            Step::kGuestPrivacy);
  EXPECT_EQ(OobeStepForPage(OnboardingPage::kSetName), Step::kSetName);
  EXPECT_EQ(OobeStepForPage(OnboardingPage::kLayout), Step::kLayoutSelection);
  EXPECT_EQ(OobeStepForPage(OnboardingPage::kNextSteps), Step::kNextStep);
}

// OS:62-73: presenting the current step again is nothing.
TEST_F(OobeAnalyticsTest, PresentTwiceIsOneViewed) {
  session_.Present(Step::kLogin, 10);
  session_.Present(Step::kLogin, 11);
  ASSERT_EQ(events_.size(), 1u);
  EXPECT_EQ(std::string(events_[0].name), "oobe_step_viewed");
  EXPECT_EQ(std::string(events_[0].step), "login");
  EXPECT_EQ(events_[0].step_index, 1);
  EXPECT_FALSE(events_[0].is_guest);
}

// OS:62-73, :131-137: another step pauses the current one (no completed
// event, its time counts); OS:75-91: a completion carries its own time.
TEST_F(OobeAnalyticsTest, AnotherStepPausesTheCurrentOneAndItsTimeCounts) {
  session_.Present(Step::kLogin, 10);
  session_.Present(Step::kGuestPrivacy, 13);  // login: 3 s, paused.
  session_.CompleteCurrentStep(18);           // guest_privacy: 5 s.
  EXPECT_EQ(Names(),
            std::vector<std::string>({"oobe_step_viewed", "oobe_step_viewed",
                                      "oobe_step_completed"}));
  EXPECT_EQ(std::string(events_[1].step), "guest_privacy");
  EXPECT_TRUE(events_[1].is_guest);
  EXPECT_EQ(std::string(events_[2].step), "guest_privacy");
  EXPECT_EQ(events_[2].step_index, 2);
  EXPECT_DOUBLE_EQ(events_[2].duration_seconds, 5);
  session_.Finish(/*is_guest=*/true, 2, 20);
  EXPECT_DOUBLE_EQ(events_.back().total_duration_seconds, 8);
}

// OS:131-137: after a pause or a completion the step is no longer current,
// so presenting it again is a new viewed.
TEST_F(OobeAnalyticsTest, AStepPresentedAgainAfterAPauseIsViewedAgain) {
  session_.Present(Step::kLogin, 0);
  session_.Present(Step::kGuestPrivacy, 1);
  session_.Present(Step::kLogin, 2);
  EXPECT_EQ(Names(),
            std::vector<std::string>(3, std::string("oobe_step_viewed")));
  EXPECT_EQ(std::string(events_[2].step), "login");
}

// OS:75-91: nothing is completed when no step is current.
TEST_F(OobeAnalyticsTest, CompletingWithNoCurrentStepIsNothing) {
  session_.CompleteCurrentStep(1);
  session_.Present(Step::kLogin, 1);
  session_.CompleteCurrentStep(2);
  session_.CompleteCurrentStep(3);
  EXPECT_EQ(Names(), std::vector<std::string>(
                         {"oobe_step_viewed", "oobe_step_completed"}));
}

// OS:93-107: finish completes the current step, then reports the last
// presented step's index as the steps completed.
TEST_F(OobeAnalyticsTest, FinishWithoutACountTakesTheLastPresentedIndex) {
  session_.Present(Step::kLogin, 0);
  session_.CompleteCurrentStep(2);
  session_.Present(Step::kSetName, 2);
  session_.CompleteCurrentStep(5);
  session_.Present(Step::kLayoutSelection, 5);
  session_.CompleteCurrentStep(6);
  session_.Present(Step::kNextStep, 6);
  session_.Finish(/*is_guest=*/false, std::nullopt, 10);
  ASSERT_GE(events_.size(), 2u);
  const Event& completed = events_[events_.size() - 2];
  EXPECT_EQ(std::string(completed.name), "oobe_step_completed");
  EXPECT_EQ(std::string(completed.step), "next_step");
  EXPECT_DOUBLE_EQ(completed.duration_seconds, 4);
  const Event& finished = events_.back();
  EXPECT_EQ(std::string(finished.name), "oobe_finished");
  EXPECT_FALSE(finished.is_guest);
  EXPECT_EQ(finished.steps_completed, 6);
  EXPECT_DOUBLE_EQ(finished.total_duration_seconds, 10);
  EXPECT_TRUE(session_.ended());
}

// OS:93-107 (the guest's count, OW:237-241) and with nothing presented.
TEST_F(OobeAnalyticsTest, FinishWithACountAndWithNothingPresented) {
  session_.Present(Step::kLogin, 0);
  session_.Finish(/*is_guest=*/true, 2, 1);
  EXPECT_EQ(events_.back().steps_completed, 2);
  EXPECT_TRUE(events_.back().is_guest);

  std::vector<Event> other;
  OobeAnalyticsSession empty(
      [&other](const Event& event) { other.push_back(event); });
  empty.Finish(/*is_guest=*/false, std::nullopt, 1);
  ASSERT_EQ(other.size(), 1u);
  EXPECT_EQ(std::string(other[0].name), "oobe_finished");
  EXPECT_EQ(other[0].steps_completed, 0);
  EXPECT_DOUBLE_EQ(other[0].total_duration_seconds, 0);
}

// OS:109-124: the last presented step, its time paused into the total.
TEST_F(OobeAnalyticsTest, InterruptReportsTheLastPresentedStep) {
  session_.Present(Step::kLogin, 0);
  session_.CompleteCurrentStep(1);
  session_.Present(Step::kSetName, 1);
  session_.Interrupt(Interruption::kWindowClosed, 4);
  const Event& event = events_.back();
  EXPECT_EQ(std::string(event.name), "oobe_interrupted");
  EXPECT_EQ(std::string(event.step), "set_name");
  EXPECT_EQ(event.step_index, 2);
  EXPECT_FALSE(event.is_guest);
  EXPECT_DOUBLE_EQ(event.total_duration_seconds, 4);
  EXPECT_EQ(std::string(event.reason), "window_closed");
  EXPECT_TRUE(session_.ended());
}

// OS:42-45.
TEST_F(OobeAnalyticsTest, TheAppTerminatedReason) {
  session_.Present(Step::kGuestPrivacy, 0);
  session_.Interrupt(Interruption::kAppTerminated, 1);
  EXPECT_EQ(std::string(events_.back().reason), "app_terminated");
  EXPECT_TRUE(events_.back().is_guest);
}

// OS:113: no step ever presented, no interruption.
TEST_F(OobeAnalyticsTest, InterruptBeforeAnyStepIsNothing) {
  session_.Interrupt(Interruption::kWindowClosed, 1);
  EXPECT_TRUE(events_.empty());
  EXPECT_FALSE(session_.ended());
}

// OS:66, :78, :98, :113, :126-129: once ended, nothing more.
TEST_F(OobeAnalyticsTest, NothingAfterTheEnd) {
  session_.Present(Step::kLogin, 0);
  session_.SuppressInterruption();
  EXPECT_TRUE(session_.ended());
  session_.Present(Step::kSetName, 1);
  session_.CompleteCurrentStep(2);
  session_.Finish(false, std::nullopt, 3);
  session_.Interrupt(Interruption::kWindowClosed, 4);
  session_.Interrupt(Interruption::kAppTerminated, 5);
  EXPECT_EQ(Names(), std::vector<std::string>({"oobe_step_viewed"}));
}

// OS:84, :133: a clock that goes back gives 0, never a negative time.
TEST_F(OobeAnalyticsTest, AClockThatGoesBackGivesZero) {
  session_.Present(Step::kLogin, 10);
  session_.CompleteCurrentStep(7);
  EXPECT_DOUBLE_EQ(events_.back().duration_seconds, 0);
  session_.Present(Step::kSetName, 7);
  session_.Interrupt(Interruption::kWindowClosed, 5);
  EXPECT_DOUBLE_EQ(events_.back().total_duration_seconds, 0);
}

// The properties of each event are Mac's sets (OS:101-105, :116-122,
// :139-145) and nothing else.
TEST_F(OobeAnalyticsTest, PropertiesAreMacsSetsAndNothingElse) {
  session_.Present(Step::kLogin, 0);
  session_.CompleteCurrentStep(1.5);
  session_.Present(Step::kSetName, 1.5);
  session_.Interrupt(Interruption::kWindowClosed, 2);
  ASSERT_EQ(events_.size(), 4u);

  const base::DictValue viewed = OobeEventProperties(events_[0]);
  EXPECT_EQ(viewed.size(), 3u);
  EXPECT_EQ(*viewed.FindString("step"), "login");
  EXPECT_EQ(viewed.FindInt("step_index"), 1);
  EXPECT_EQ(viewed.FindBool("is_guest"), false);

  const base::DictValue completed = OobeEventProperties(events_[1]);
  EXPECT_EQ(completed.size(), 4u);
  EXPECT_EQ(*completed.FindString("step"), "login");
  EXPECT_EQ(completed.FindDouble("duration_seconds"), 1.5);

  const base::DictValue interrupted = OobeEventProperties(events_[3]);
  EXPECT_EQ(interrupted.size(), 5u);
  EXPECT_EQ(*interrupted.FindString("last_step"), "set_name");
  EXPECT_EQ(interrupted.FindInt("step_index"), 2);
  EXPECT_EQ(interrupted.FindBool("is_guest"), false);
  EXPECT_EQ(interrupted.FindDouble("total_duration_seconds"), 2);
  EXPECT_EQ(*interrupted.FindString("reason"), "window_closed");

  std::vector<Event> other;
  OobeAnalyticsSession guest(
      [&other](const Event& event) { other.push_back(event); });
  guest.Present(Step::kGuestPrivacy, 0);
  guest.Finish(/*is_guest=*/true, 2, 3);
  const base::DictValue finished = OobeEventProperties(other.back());
  EXPECT_EQ(finished.size(), 3u);
  EXPECT_EQ(finished.FindBool("is_guest"), true);
  EXPECT_EQ(finished.FindInt("steps_completed"), 2);
  EXPECT_EQ(finished.FindDouble("total_duration_seconds"), 3);
}

}  // namespace
}  // namespace phi_client
