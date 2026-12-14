// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_OOBE_ANALYTICS_H_
#define CLIENT_OOBE_ANALYTICS_H_

#include <functional>
#include <optional>

#include "base/values.h"
#include "client/access_state.h"

namespace phi_client {

// The onboarding's usage events:
// Mac's OOBEAnalyticsSession (phibrowser-mac Sources/UserInterface/
// Onboarding/OOBEAnalyticsSession.swift) as a pure class in Windows' shape
// (phibrowser-win client/phi_oobe_analytics.h: an event struct to a sink).
// Same event names, step names, indices and clock rules: a step's time runs
// from its presentation to its completion or to the next presentation (which
// pauses it: its time counts, no completion event), and the total is the sum
// of those times. One session per opening of the onboarding window; once it
// ended (finished, interrupted or suppressed) it reports nothing more. Times
// are monotonic seconds given by the caller (Mac: ProcessInfo.systemUptime).
class OobeAnalyticsSession {
 public:
  // Mac's Step (OOBEAnalyticsSession.swift:11-40). Linux has no theme and no
  // password manager page: those two are never presented and keep their
  // indices, as on Windows.
  enum class Step {
    kLogin,
    kSetName,
    kSetTheme,
    kLayoutSelection,
    kPasswordManager,
    kNextStep,
    kGuestPrivacy,
  };
  // Mac's InterruptionReason (:42-45).
  enum class Interruption { kWindowClosed, kAppTerminated };

  // One event. `name` is the PostHog event; the other fields are valid for
  // the events that carry them (OobeEventProperties says which).
  struct Event {
    const char* name = nullptr;
    const char* step = nullptr;  // As last_step in oobe_interrupted.
    int step_index = 0;
    bool is_guest = false;
    double duration_seconds = 0;
    int steps_completed = 0;
    double total_duration_seconds = 0;
    const char* reason = nullptr;
  };
  using Sink = std::function<void(const Event&)>;

  explicit OobeAnalyticsSession(Sink sink);
  ~OobeAnalyticsSession();
  OobeAnalyticsSession(const OobeAnalyticsSession&) = delete;
  OobeAnalyticsSession& operator=(const OobeAnalyticsSession&) = delete;

  static const char* StepName(Step step);
  static int StepIndex(Step step);
  static bool StepIsGuest(Step step);

  bool ended() const { return ended_; }
  // The step whose time is running; none after a completion or the end.
  std::optional<Step> current() const { return current_; }

  // Mac present (:62-73): nothing once ended or when `step` is current;
  // else the current step pauses and `step` starts (oobe_step_viewed).
  void Present(Step step, double uptime_seconds);
  // Mac completeCurrentStep (:75-91): oobe_step_completed with its time.
  void CompleteCurrentStep(double uptime_seconds);
  // Mac finish (:93-107): completes the current step, then oobe_finished
  // with `steps_completed`, or the last presented step's index, or 0.
  void Finish(bool is_guest,
              std::optional<int> steps_completed,
              double uptime_seconds);
  // Mac interrupt (:109-124): only after a step was presented.
  void Interrupt(Interruption reason, double uptime_seconds);
  // Mac suppressInterruption (:126-129): ends without an event.
  void SuppressInterruption();

 private:
  double Elapsed(double uptime_seconds) const;
  void Pause(double uptime_seconds);
  void FillStep(Event* event, Step step) const;
  void End();

  Sink sink_;
  std::optional<Step> current_;
  double started_at_ = 0;
  std::optional<Step> last_presented_;
  double total_ = 0;
  bool ended_ = false;
};

// The steps a guest has completed at the finish: login and the privacy page
// (Mac completeGuestOOBE, OnboardingWindowController.swift:240).
inline constexpr int kOobeGuestStepsCompleted = 2;

// The step a page of the onboarding window is: the
// sign-in's waiting page is Mac's login step, whose login page has its
// waiting phase inside it (LoginViewController.swift:395-397).
OobeAnalyticsSession::Step OobeStepForPage(OnboardingPage page);

// An event's properties, Mac's sets (OOBEAnalyticsSession.swift:101-105,
// :116-122, :139-145 with duration_seconds :87) and nothing else.
base::DictValue OobeEventProperties(const OobeAnalyticsSession::Event& event);

// The product's clock: monotonic seconds (std::chrono::steady_clock).
double OobeUptimeSeconds();

}  // namespace phi_client

#endif  // CLIENT_OOBE_ANALYTICS_H_
