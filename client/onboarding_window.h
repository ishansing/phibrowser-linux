// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_ONBOARDING_WINDOW_H_
#define CLIENT_ONBOARDING_WINDOW_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_state.h"
#include "client/client_delegate.h"
#include "client/layout_mode.h"
#include "client/oobe_analytics.h"
#include "client/shell_json.h"

namespace phi_client {

// What the onboarding page can ask of the client: one method per intent
// (ui/src/onboarding/host.ts OnboardingHost). The page is a view; none of
// these is a place the page decides anything. Implemented by the access side
// of ClientDelegate. All on the UI thread.
class OnboardingActions {
 public:
  virtual ~OnboardingActions() = default;
  virtual void SignIn() = 0;
  virtual void CancelSignIn() = 0;
  virtual void ContinueAsGuest(bool share_metrics) = 0;
  virtual void SubmitName(const std::string& name) = 0;
  // The layout page's Next: store the choice as the settings
  // window does, write the next phase, show the last page.
  virtual void ChooseLayout(LayoutMode mode) = 0;
  virtual void Finish(bool share_metrics) = 0;
  virtual void Back() = 0;
  // `url` is one the window already checked against its two links.
  virtual void OpenLink(const std::string& url) = 0;
  // The area of the window the embedded sign-in Browser is placed over.
  virtual void SetLoginArea(const ContentRect& area) = 0;
  // The user closed the window (Windows: closing it behind the gate quits).
  virtual void ClosedByUser() = 0;
  // Whether "share usage metrics" starts ticked.
  virtual bool MetricsDefault() const = 0;
};

// The links the consent text offers: the only ones the page may ask to open.
inline constexpr char kPrivacyUrl[] = "http://phibrowser.com/privacy/";
inline constexpr char kTermsUrl[] = "http://phibrowser.com/terms/";

// The onboarding window: a shell of kind onboarding (phi_linux_shell_api.h
// rule 38) showing chrome://phi-shell/onboarding.html. It is the client's
// OnboardingPresenter and the page's bridge: it keeps what the page
// shows, validates what the page sends and hands it to OnboardingActions.
//
// The window exists from the first profile (CreateShell cannot make a shell
// before) until Close. It holds the Browser Chromium made at start-up, which
// is never presented (LinuxShellController::OnBrowserNeedsShell), and, while
// the user signs in, the Browser the sign-in runs in.
class OnboardingWindow final : public OnboardingPresenter {
 public:
  // Windows PhiOnboardingWindow: 640 x 800 DIPs, fitted to the work area by
  // the framework (phibrowser-win/client/phi_onboarding_window.cc:94-95).
  static constexpr int32_t kWidth = 640;
  static constexpr int32_t kHeight = 800;

  explicit OnboardingWindow(phi_framework::PhiLinuxShellHost* host);

  // The access side; before the first Show.
  void SetActions(OnboardingActions* actions) { actions_ = actions; }

  // OnboardingPresenter. Show: opens the window (when a profile is loaded;
  // else when it is), or moves it to `page`. Close: closes the window; with
  // a hold (HoldClose) when the first Phi window is not ready yet, it waits.
  void Show(OnboardingPage page) override;
  void Close() override;
  // Raise: puts the window in front on its page; a wanted window that is
  // gone opens again.
  void Raise() override;

  // A profile is loaded: a window asked for earlier opens now.
  void OnProfileLoaded();

  // Close waits for ReleaseClose (or `timeout_ms`), so the window the user
  // is let into is there before this one goes (Windows GrantAccess shows
  // the held shell before it closes onboarding).
  void HoldClose() { hold_ = true; }
  void ReleaseClose();

  phi_framework::ShellId shell() const { return shell_; }
  bool Owns(phi_framework::ShellId shell) const {
    return shell != 0 && shell == shell_;
  }
  // The page the window is on.
  OnboardingPage page() const { return page_; }
  // The hints the login page shows with its "Go back and try again"
  // (the usage events read them as Mac's retry button).
  bool sign_in_failed() const { return view_.sign_in_failed; }
  bool sign_in_timed_out() const { return view_.sign_in_timed_out; }
  // True from Show to Close: the user is in the onboarding flow.
  bool wanted() const { return wanted_; }

  // The shell's events, forwarded by LinuxShellController.
  void OnPageReady(phi_framework::ShellId shell);
  void OnPageMessage(phi_framework::ShellId shell, const char* json);
  // The user's close (the frame's button, the page's, a close by the client
  // as if the user closed it). The usage session ends as window_closed, or
  // as app_terminated while a quit of the application is under way.
  void OnCloseRequested(phi_framework::ShellId shell);
  // The quit chord pressed in this window behind the gate, where the user's
  // close quits: the same close, and the session ends as app_terminated (Mac's
  // Cmd+Q ends it in applicationWillTerminate, AppController.swift:392-403).
  void OnQuitRequested(phi_framework::ShellId shell);
  // The window's frame (OnShellFrame): where the page draws its close button.
  void OnFrame(phi_framework::ShellId shell, const WindowFrame& frame);
  void OnShellClosed(phi_framework::ShellId shell);

  // What the page shows besides the page.
  void SetSignInFailed(bool failed);
  void SetSignInTimedOut(bool timed_out);
  void SetPrefilledName(const std::string& name);
  void SetNameStatus(const std::string& status);  // "idle" "saving" "failed"
  void SetBusy(bool busy);
  void SetTokenSaveFailed(bool failed);
  void SetSessionMayReturn(bool may_return);
  // Whether the login page offers the guest mode.
  void SetGuestOffered(bool offered);

  // The onboarding's usage events: every event of the
  // window's session goes to `sink`, also those of a session under way.
  void SetOobeSink(OobeAnalyticsSession::Sink sink);
  // Whether a quit of the application is under way (the shell controller
  // knows it from the quit request on, before the framework closes the
  // windows).
  void SetQuitUnderWay(std::function<bool()> quit_under_way);
  // Access was granted from the onboarding (Mac completeAuthenticatedOOBE,
  // completeGuestOOBE: OnboardingWindowController.swift:233-241).
  void FinishOobe(bool guest);
  // The process exits (Mac recordAppTermination, :247-249).
  void RecordAppTermination();

 private:
  void Open();
  void Send();
  void CloseNow();
  // The user's close; the usage session ends with `reason`.
  void CloseByUser(phi_framework::ShellId shell,
                   OobeAnalyticsSession::Interruption reason);

  phi_framework::PhiLinuxShellHost* const host_;
  OnboardingActions* actions_ = nullptr;
  phi_framework::ShellId shell_ = 0;
  bool wanted_ = false;
  bool ready_ = false;
  bool hold_ = false;
  bool close_pending_ = false;
  bool opening_ = false;
  // The page the client has put the window on: what the page may ask for
  // follows from it.
  OnboardingPage page_ = OnboardingPage::kLogin;
  OnboardingView view_ = {"login", false, false, "",
                          "idle",  true,  false, false};
  // The usage session of this flow of the window (Mac: one per window
  // controller, OnboardingWindowController.swift:15); a new one when the
  // window is shown after the last one ended.
  std::unique_ptr<OobeAnalyticsSession> oobe_;
  OobeAnalyticsSession::Sink oobe_sink_;
  std::function<bool()> quit_under_way_;
};

}  // namespace phi_client

#endif  // CLIENT_ONBOARDING_WINDOW_H_
