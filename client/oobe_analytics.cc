// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/oobe_analytics.h"

#include <chrono>
#include <optional>
#include <string_view>
#include <utility>

#include "base/values.h"
#include "client/access_state.h"

namespace phi_client {

OobeAnalyticsSession::OobeAnalyticsSession(Sink sink)
    : sink_(std::move(sink)) {}

OobeAnalyticsSession::~OobeAnalyticsSession() = default;

const char* OobeAnalyticsSession::StepName(Step step) {
  switch (step) {
    case Step::kLogin:
      return "login";
    case Step::kSetName:
      return "set_name";
    case Step::kSetTheme:
      return "set_theme";
    case Step::kLayoutSelection:
      return "layout_selection";
    case Step::kPasswordManager:
      return "password_manager";
    case Step::kNextStep:
      return "next_step";
    case Step::kGuestPrivacy:
      return "guest_privacy";
  }
  return "login";
}

int OobeAnalyticsSession::StepIndex(Step step) {
  switch (step) {
    case Step::kLogin:
      return 1;
    case Step::kSetName:
    case Step::kGuestPrivacy:
      return 2;
    case Step::kSetTheme:
      return 3;
    case Step::kLayoutSelection:
      return 4;
    case Step::kPasswordManager:
      return 5;
    case Step::kNextStep:
      return 6;
  }
  return 0;
}

bool OobeAnalyticsSession::StepIsGuest(Step step) {
  return step == Step::kGuestPrivacy;
}

void OobeAnalyticsSession::Present(Step step, double uptime_seconds) {
  if (ended_ || current_ == step) {
    return;
  }
  Pause(uptime_seconds);
  current_ = step;
  started_at_ = uptime_seconds;
  last_presented_ = step;
  Event event;
  event.name = "oobe_step_viewed";
  FillStep(&event, step);
  sink_(event);
}

void OobeAnalyticsSession::CompleteCurrentStep(double uptime_seconds) {
  if (ended_ || !current_) {
    return;
  }
  const double duration = Elapsed(uptime_seconds);
  total_ += duration;
  Event event;
  event.name = "oobe_step_completed";
  FillStep(&event, *current_);
  event.duration_seconds = duration;
  current_.reset();
  sink_(event);
}

void OobeAnalyticsSession::Finish(bool is_guest,
                                  std::optional<int> steps_completed,
                                  double uptime_seconds) {
  if (ended_) {
    return;
  }
  CompleteCurrentStep(uptime_seconds);
  Event event;
  event.name = "oobe_finished";
  event.is_guest = is_guest;
  event.steps_completed =
      steps_completed ? *steps_completed
                      : (last_presented_ ? StepIndex(*last_presented_) : 0);
  event.total_duration_seconds = total_;
  End();
  sink_(event);
}

void OobeAnalyticsSession::Interrupt(Interruption reason,
                                     double uptime_seconds) {
  if (ended_ || !last_presented_) {
    return;
  }
  Pause(uptime_seconds);
  Event event;
  event.name = "oobe_interrupted";
  FillStep(&event, *last_presented_);
  event.total_duration_seconds = total_;
  event.reason = reason == Interruption::kWindowClosed ? "window_closed"
                                                       : "app_terminated";
  End();
  sink_(event);
}

void OobeAnalyticsSession::SuppressInterruption() {
  End();
}

double OobeAnalyticsSession::Elapsed(double uptime_seconds) const {
  const double elapsed = uptime_seconds - started_at_;
  return elapsed > 0 ? elapsed : 0;
}

void OobeAnalyticsSession::Pause(double uptime_seconds) {
  if (current_) {
    total_ += Elapsed(uptime_seconds);
  }
  current_.reset();
}

void OobeAnalyticsSession::FillStep(Event* event, Step step) const {
  event->step = StepName(step);
  event->step_index = StepIndex(step);
  event->is_guest = StepIsGuest(step);
}

void OobeAnalyticsSession::End() {
  ended_ = true;
  current_.reset();
}

OobeAnalyticsSession::Step OobeStepForPage(OnboardingPage page) {
  using Step = OobeAnalyticsSession::Step;
  switch (page) {
    case OnboardingPage::kLogin:
    case OnboardingPage::kSigningIn:
      return Step::kLogin;
    case OnboardingPage::kGuestPrivacy:
      return Step::kGuestPrivacy;
    case OnboardingPage::kSetName:
      return Step::kSetName;
    case OnboardingPage::kLayout:
      return Step::kLayoutSelection;
    case OnboardingPage::kNextSteps:
      return Step::kNextStep;
  }
  return Step::kLogin;
}

base::DictValue OobeEventProperties(const OobeAnalyticsSession::Event& event) {
  const std::string_view name = event.name ? event.name : "";
  base::DictValue properties;
  if (name == "oobe_finished") {
    properties.Set("is_guest", event.is_guest);
    properties.Set("steps_completed", event.steps_completed);
    properties.Set("total_duration_seconds", event.total_duration_seconds);
    return properties;
  }
  const char* step = event.step ? event.step : "";
  if (name == "oobe_interrupted") {
    properties.Set("last_step", step);
    properties.Set("step_index", event.step_index);
    properties.Set("is_guest", event.is_guest);
    properties.Set("total_duration_seconds", event.total_duration_seconds);
    properties.Set("reason", event.reason ? event.reason : "");
    return properties;
  }
  properties.Set("step", step);
  properties.Set("step_index", event.step_index);
  properties.Set("is_guest", event.is_guest);
  if (name == "oobe_step_completed") {
    properties.Set("duration_seconds", event.duration_seconds);
  }
  return properties;
}

double OobeUptimeSeconds() {
  return std::chrono::duration<double>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

}  // namespace phi_client
