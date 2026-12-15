// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/onboarding_window.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_state.h"
#include "client/layout_mode.h"
#include "client/oobe_analytics.h"
#include "client/shell_json.h"

namespace phi_client {

namespace {

// The page the client's OnboardingPage is shown on (ui/src/onboarding/host.ts
// OnboardingPageId).
const char* PageName(OnboardingPage page) {
  switch (page) {
    case OnboardingPage::kLogin:
      return "login";
    case OnboardingPage::kGuestPrivacy:
      return "guestPrivacy";
    case OnboardingPage::kSigningIn:
      return "signingIn";
    case OnboardingPage::kSetName:
      return "setName";
    case OnboardingPage::kLayout:
      return "layout";
    case OnboardingPage::kNextSteps:
      return "nextSteps";
  }
  return "login";
}

}  // namespace

OnboardingWindow::OnboardingWindow(phi_framework::PhiLinuxShellHost* host)
    : host_(host) {}

void OnboardingWindow::Show(OnboardingPage page) {
  wanted_ = true;
  close_pending_ = false;
  // A new flow after the last one ended (finished, closed): a new session
  // (Mac: a new window controller per showLoginWindow, LoginController.swift
  // :180-199).
  if (!oobe_ || oobe_->ended()) {
    oobe_ = std::make_unique<OobeAnalyticsSession>(
        [this](const OobeAnalyticsSession::Event& event) {
          if (oobe_sink_) {
            oobe_sink_(event);
          }
        });
  }
  // A move forward completes the current step (Mac setContent,
  // OnboardingWindowController.swift:213-222); a move back (:337-343, the
  // guest page's "Sign in instead" :33-37) and the sign-in's own pages do
  // not (by the steps' indices).
  if (oobe_) {
    const std::optional<OobeAnalyticsSession::Step> current = oobe_->current();
    if (current && OobeAnalyticsSession::StepIndex(OobeStepForPage(page)) >
                       OobeAnalyticsSession::StepIndex(*current)) {
      oobe_->CompleteCurrentStep(OobeUptimeSeconds());
    }
  }
  page_ = page;
  view_.page = PageName(page);
  if (shell_ == 0) {
    Open();
    return;
  }
  Send();
}

void OnboardingWindow::Open() {
  if (shell_ != 0 || opening_) {
    return;
  }
  opening_ = true;
  // 0 before the first profile is loaded: OnProfileLoaded asks again.
  const phi_framework::ShellId shell = host_->CreateShellOfKind(
      phi_framework::kShellKindOnboarding, kWidth, kHeight);
  opening_ = false;
  if (shell == 0) {
    return;
  }
  shell_ = shell;
  ready_ = false;
  host_->ShowShell(shell, /*activate=*/true);
}

void OnboardingWindow::OnProfileLoaded() {
  if (wanted_ && shell_ == 0) {
    Open();
  }
}

void OnboardingWindow::Close() {
  wanted_ = false;
  if (hold_) {
    close_pending_ = true;
    return;
  }
  CloseNow();
}

void OnboardingWindow::ReleaseClose() {
  hold_ = false;
  if (close_pending_) {
    close_pending_ = false;
    CloseNow();
  }
}

void OnboardingWindow::CloseNow() {
  const phi_framework::ShellId shell = shell_;
  shell_ = 0;
  ready_ = false;
  view_ = OnboardingView();
  page_ = OnboardingPage::kLogin;
  // Mac closeLoginWindow (LoginController.swift:641-653): the client's close
  // is no interruption.
  if (oobe_) {
    oobe_->SuppressInterruption();
  }
  if (shell != 0) {
    host_->CloseShell(shell);
  }
}

void OnboardingWindow::OnPageReady(phi_framework::ShellId shell) {
  if (!Owns(shell)) {
    return;
  }
  ready_ = true;
  Send();
}

void OnboardingWindow::Send() {
  if (shell_ == 0 || !ready_) {
    return;
  }
  OnboardingView view = view_;
  view.metrics_default = actions_ ? actions_->MetricsDefault() : false;
  const std::string json = MakeOnboardingState(view);
  host_->PostToShellPage(shell_, json.c_str());
  // Mac recordCurrentStepViewed (OnboardingWindowController.swift:224-231):
  // once the page shows; the same step again is nothing.
  if (oobe_) {
    oobe_->Present(OobeStepForPage(page_), OobeUptimeSeconds());
  }
}

void OnboardingWindow::OnPageMessage(phi_framework::ShellId shell,
                                     const char* json) {
  OnboardingMessage message;
  if (!Owns(shell) || !json || !ParseOnboardingMessage(json, &message)) {
    return;
  }
  // The page's close button is the user's close of rule 10: the
  // path of the frame's close button, whatever the window's state.
  if (message.type == OnboardingMessage::Type::kClose) {
    OnCloseRequested(shell);
    return;
  }
  // Only while the window is wanted: after the grant (Close, maybe held
  // until the Phi window shows) the page's intents change nothing, and in
  // particular cannot Show the window again and cancel its close.
  if (!actions_ || !wanted_) {
    return;
  }
  switch (message.type) {
    case OnboardingMessage::Type::kSignIn:
      actions_->SignIn();
      break;
    case OnboardingMessage::Type::kCancelSignIn:
      actions_->CancelSignIn();
      break;
    case OnboardingMessage::Type::kGuestView:
      // The client puts the page on the confirmation view itself, and only
      // when it offers it (not to a guest signing in).
      if (page_ == OnboardingPage::kLogin && view_.guest_offered) {
        Show(OnboardingPage::kGuestPrivacy);
      }
      break;
    case OnboardingMessage::Type::kGuest:
      // Only from the view the client showed, with the legal box ticked
      // (Windows: Begin on the guest page needs legal_checked_).
      if (page_ == OnboardingPage::kGuestPrivacy && message.consent) {
        actions_->ContinueAsGuest(message.share_metrics);
      }
      break;
    case OnboardingMessage::Type::kName:
      if (page_ == OnboardingPage::kSetName) {
        actions_->SubmitName(message.text);
      }
      break;
    case OnboardingMessage::Type::kLayout:
      // Only the two layouts this client builds ("comfortable" and anything
      // else is dropped), and only from the page the client showed.
      if (page_ == OnboardingPage::kLayout) {
        if (const std::optional<LayoutMode> mode =
                LayoutModeFromName(message.text)) {
          actions_->ChooseLayout(*mode);
        }
      }
      break;
    case OnboardingMessage::Type::kFinish:
      if (page_ == OnboardingPage::kNextSteps) {
        actions_->Finish(message.share_metrics);
      }
      break;
    case OnboardingMessage::Type::kBack:
      if (page_ == OnboardingPage::kGuestPrivacy) {
        Show(OnboardingPage::kLogin);
      } else if (page_ == OnboardingPage::kLayout ||
                 page_ == OnboardingPage::kNextSteps) {
        actions_->Back();
      }
      break;
    case OnboardingMessage::Type::kLink:
      // What the page may ask the client to open is these two pages only:
      // the page is an ordinary web page of ours, but what it asks reaches
      // the system.
      if (message.text == kPrivacyUrl || message.text == kTermsUrl) {
        actions_->OpenLink(message.text);
      }
      break;
    case OnboardingMessage::Type::kLoginArea:
      actions_->SetLoginArea(message.rect);
      break;
    case OnboardingMessage::Type::kClose:
      break;  // Handled above.
  }
}

void OnboardingWindow::OnCloseRequested(phi_framework::ShellId shell) {
  // The framework closes the windows only after the quit was asked for, so a
  // close then is the quit's (on Mac the quit's applicationWillTerminate
  // comes before any close observer, AppController.swift:392-403).
  CloseByUser(shell, quit_under_way_ && quit_under_way_()
                         ? OobeAnalyticsSession::Interruption::kAppTerminated
                         : OobeAnalyticsSession::Interruption::kWindowClosed);
}

void OnboardingWindow::OnQuitRequested(phi_framework::ShellId shell) {
  CloseByUser(shell, OobeAnalyticsSession::Interruption::kAppTerminated);
}

void OnboardingWindow::CloseByUser(phi_framework::ShellId shell,
                                   OobeAnalyticsSession::Interruption reason) {
  if (!Owns(shell)) {
    return;
  }
  // Mac's close observer (LoginController.swift:200-209), before the access
  // side acts: a guest's sign-in is then closed by the client.
  if (oobe_) {
    oobe_->Interrupt(reason, OobeUptimeSeconds());
  }
  if (actions_) {
    actions_->ClosedByUser();
  }
}

void OnboardingWindow::OnFrame(phi_framework::ShellId shell,
                               const WindowFrame& frame) {
  if (!Owns(shell)) {
    return;
  }
  // The side of the desktop's layout that has close (Mac's window keeps its
  // buttons over the page's top corner, OnboardingWindowController.swift
  // :133-140); the right side when the layout names none. The system's frame
  // has its own button.
  const auto has_close = [](const std::vector<std::string>& side) {
    return std::find(side.begin(), side.end(), "close") != side.end();
  };
  const char* close_button = frame.system               ? "none"
                             : has_close(frame.leading) ? "leading"
                                                        : "trailing";
  if (view_.close_button == close_button) {
    return;
  }
  view_.close_button = close_button;
  Send();
}

void OnboardingWindow::OnShellClosed(phi_framework::ShellId shell) {
  if (Owns(shell)) {
    shell_ = 0;
    ready_ = false;
  }
}

void OnboardingWindow::SetSignInFailed(bool failed) {
  view_.sign_in_failed = failed;
  Send();
}

void OnboardingWindow::SetSignInTimedOut(bool timed_out) {
  view_.sign_in_timed_out = timed_out;
  Send();
}

void OnboardingWindow::SetPrefilledName(const std::string& name) {
  view_.prefilled_name = name;
  Send();
}

void OnboardingWindow::SetNameStatus(const std::string& status) {
  view_.name_status = status;
  Send();
}

void OnboardingWindow::SetTokenSaveFailed(bool failed) {
  view_.token_save_failed = failed;
  Send();
}

void OnboardingWindow::SetSessionMayReturn(bool may_return) {
  view_.session_may_return = may_return;
  Send();
}

void OnboardingWindow::SetGuestOffered(bool offered) {
  view_.guest_offered = offered;
  Send();
}

void OnboardingWindow::SetOobeSink(OobeAnalyticsSession::Sink sink) {
  oobe_sink_ = std::move(sink);
}

void OnboardingWindow::SetQuitUnderWay(std::function<bool()> quit_under_way) {
  quit_under_way_ = std::move(quit_under_way);
}

void OnboardingWindow::FinishOobe(bool guest) {
  if (oobe_) {
    oobe_->Finish(
        guest,
        guest ? std::optional<int>(kOobeGuestStepsCompleted) : std::nullopt,
        OobeUptimeSeconds());
  }
}

void OnboardingWindow::RecordAppTermination() {
  if (oobe_) {
    oobe_->Interrupt(OobeAnalyticsSession::Interruption::kAppTerminated,
                     OobeUptimeSeconds());
  }
}

void OnboardingWindow::Raise() {
  if (shell_ != 0) {
    host_->ShowShell(shell_, /*activate=*/true);
    return;
  }
  // Wanted but gone without the user's close (or never made): again, on
  // its page.
  if (wanted_) {
    Open();
  }
}

void OnboardingWindow::SetBusy(bool busy) {
  view_.busy = busy;
  Send();
}

}  // namespace phi_client
