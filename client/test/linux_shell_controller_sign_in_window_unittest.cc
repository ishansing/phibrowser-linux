// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The fresh sign-in's window: the
// identity page of a fresh sign-in, asked for while signed in, is shown in a
// Phi window of its own that holds only the sign-in Browser; the user's close
// of that window means cancel; it is never recorded for session restore. Mac
// has no such window (it uses the system's browser,
// AuthManager+Provider.swift:11-29); the window is Linux's.
// The rules it follows are the onboarding sign-in Browser's:
// never on screen before its active tab has committed a web page, and taken
// away from a task at the callback, before the framework loads a new tab
// page into the callback's tab.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/onboarding_window.h"
#include "client/session_restore/restore_record.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr int32_t kVkH = 0x48;
constexpr int32_t kVkN = 0x4E;
constexpr int32_t kVkQ = 0x51;
constexpr int32_t kVkT = 0x54;
constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;

class FakeSignInListener final
    : public LinuxShellController::SignInWindowListener {
 public:
  void OnSignInWindowReady(int64_t window) override { ready.push_back(window); }
  void OnSignInWindowClosedByUser() override {
    ++closed_by_user;
    if (on_closed_by_user) {
      on_closed_by_user();
    }
  }
  void OnSignInWindowBrowserGone() override { ++gone; }
  std::vector<int64_t> ready;
  int closed_by_user = 0;
  // The flow's answer to the close, from inside the notice (a retry).
  std::function<void()> on_closed_by_user;
  int gone = 0;
};

class FakeLoginListener final
    : public LinuxShellController::LoginBrowserListener {
 public:
  void OnLoginBrowserReady(int64_t window) override { ready.push_back(window); }
  void OnLoginBrowserShown(int64_t window) override { shown.push_back(window); }
  void OnLoginBrowserClosed(int64_t window) override {
    closed.push_back(window);
  }
  void OpenLoginLink(const std::string&) override {}
  std::vector<int64_t> ready, shown, closed;
};

class SignInWindowTest : public testing::Test {
 protected:
  SignInWindowTest() : controller_(&host_, &NoResource, 10, 13) {
    source_.spaces = {Space("default-space")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetSignInWindowListener(&listener_);
    controller_.SetLoginBrowserListener(&login_listener_);
  }
  void TearDown() override { host_.RunTasks(); }

  // Signed in: the Phi window is up and shows its Browser 100.
  ShellId PhiWindowUp() {
    controller_.OnProfileLoaded();
    const ShellId phi = host_.shows.back();
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    return phi;
  }
  // The fresh sign-in's Browser 200 (token 77) arrived and was announced.
  ShellId SignInBrowserArrives() {
    controller_.ExpectSignInWindowBrowser(77);
    const ShellId shell = framework_.RequestedBrowser(200, 77);
    host_.RunTasks();
    return shell;
  }
  // A snapshot of `window` whose only, active tab last committed `url`.
  void Committed(int64_t window, const char* url) {
    phi_framework::TabSnapshotView tab;
    tab.url = url;
    tab.active = true;
    phi_framework::WindowSnapshotView view;
    view.window = phi_framework::WindowId{window};
    view.tabs = &tab;
    view.tab_count = 1;
    controller_.OnWindowChanged(view,
                                phi_framework::WindowChangeReason::kNavigation);
  }
  // The sign-in shell's page is up (the frame first, shell rule 36) and
  // reported its area below a 28 px strip.
  void PageUp(ShellId shell) {
    controller_.OnShellFrame(shell, 0, ":minimize,maximize,close");
    controller_.OnShellPageReady(shell);
  }
  void AreaReported(ShellId shell) {
    controller_.OnShellPageMessage(
        shell,
        R"({"v":1,"type":"sign_in_area","x":0,"y":28,"width":640,"height":772})");
  }
  // The state messages posted to `shell`'s page, parsed.
  std::vector<base::DictValue> StatesTo(ShellId shell) const {
    std::vector<base::DictValue> states;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell != shell) {
        continue;
      }
      std::optional<base::DictValue> dict =
          base::JSONReader::ReadDict(post.json, base::JSON_PARSE_RFC);
      if (!dict.has_value()) {
        continue;
      }
      const std::string* type = dict->FindString("type");
      if (type && *type == "state") {
        states.push_back(std::move(*dict));
      }
    }
    return states;
  }
  size_t RectsTo(ShellId shell) const {
    size_t count = 0;
    for (const FakeShellHost::Rect& rect : host_.rects) {
      count += rect.shell == shell ? 1 : 0;
    }
    return count;
  }
  bool Shown(ShellId shell) const {
    for (ShellId shown : host_.shows) {
      if (shown == shell) {
        return true;
      }
    }
    return false;
  }
  bool Closed(ShellId shell) const {
    for (ShellId closed : host_.closes) {
      if (closed == shell) {
        return true;
      }
    }
    return false;
  }
  // The messages that opened a dialog in the overlay of `shell`.
  std::vector<std::string> QuestionsOn(ShellId shell) const {
    const std::string prefix = "post:" + std::to_string(shell) + ":";
    std::vector<std::string> questions;
    for (const std::string& line : host_.overlay_log) {
      if (line.rfind(prefix, 0) == 0 &&
          OverlayHas(line.substr(prefix.size()), R"({"kind":"dialog"})")) {
        questions.push_back(line.substr(prefix.size()));
      }
    }
    return questions;
  }
  size_t PostsTo(ShellId shell) const {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      count += post.shell == shell ? 1 : 0;
    }
    return count;
  }
  bool RecordNames(int64_t window) const {
    for (const session_restore::RestoreEntry& entry : source_.record) {
      if (entry.window_map.count(window) != 0) {
        return true;
      }
    }
    return false;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeTabBackend tabs_;
  FakeSignInListener listener_;
  FakeLoginListener login_listener_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

// Linux-differs: a Phi window of its own that holds only the sign-in
// Browser. A Linux choice: 640 x 800, the onboarding's design size.
TEST_F(SignInWindowTest, ClaimedInAWindowOfItsOwn) {
  const ShellId phi = PhiWindowUp();
  const int creates = host_.create_calls;
  const size_t tab_calls = tabs_.calls.size();
  const ShellId shell = SignInBrowserArrives();
  ASSERT_NE(shell, 0) << "never a bare Chromium window";
  EXPECT_NE(shell, phi) << "not an instance of the Phi window";
  EXPECT_EQ(host_.create_calls, creates + 1);
  EXPECT_EQ(host_.kinds[shell], phi_framework::kShellKindPhi);
  EXPECT_EQ(host_.creates.back().width, 640);
  EXPECT_EQ(host_.creates.back().height, 800);
  EXPECT_EQ(controller_.sign_in_shell(), shell);
  EXPECT_EQ(listener_.ready, (std::vector<int64_t>{200}));
  EXPECT_EQ(controller_.login_browser(), 0) << "not the onboarding's slot";
  EXPECT_TRUE(login_listener_.ready.empty());
  // Its page gets no Phi window's state (only its own, one message),
  // and nothing it asks for is acted on.
  PageUp(shell);
  controller_.OnShellPageMessage(shell, R"({"v":1,"type":"new_tab"})");
  EXPECT_EQ(PostsTo(shell), 1u);
  EXPECT_EQ(tabs_.calls.size(), tab_calls);
}

// Linux-differs. With no Phi window open (only the settings window, say)
// the sign-in Browser still gets its own window, not the fallback bare window.
TEST_F(SignInWindowTest, ClaimedWithNoPhiWindowOpen) {
  const ShellId shell = SignInBrowserArrives();
  EXPECT_NE(shell, 0);
  EXPECT_EQ(controller_.sign_in_shell(), shell);
}

// Shell: rule 12 (0 is a bare Chromium window showing the new tab page).
// A Linux choice: a window that cannot be made ends the sign-in; its Browser is
// held hidden in the Phi window and closed from a task, as a forgotten one.
TEST_F(SignInWindowTest, NeverABareWindow) {
  const ShellId phi = PhiWindowUp();
  controller_.ExpectSignInWindowBrowser(77);
  host_.create_succeeds = false;
  EXPECT_EQ(framework_.RequestedBrowser(200, 77), phi);
  EXPECT_EQ(listener_.gone, 0) << "not inside the framework's callback";
  host_.RunTasks();
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  EXPECT_EQ(listener_.gone, 1);
  EXPECT_TRUE(listener_.ready.empty());
  EXPECT_EQ(controller_.sign_in_shell(), 0);
}

// The onboarding's rule (the new tab page never shows), made for this window:
// the window itself is shown only once the identity page has committed, after
// the Browser is presented in it, and gets the keyboard.
TEST_F(SignInWindowTest, UnseenUntilAWebCommit) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  EXPECT_FALSE(Shown(shell)) << "made hidden, not shown on arrival";
  PageUp(shell);
  AreaReported(shell);
  EXPECT_FALSE(Shown(shell)) << "the area alone does not show it";
  Committed(200, "chrome://newtab/");
  Committed(200, "about:blank");
  EXPECT_FALSE(Shown(shell));
  EXPECT_TRUE(host_.presents.empty() || host_.presents.back().window != 200);
  int64_t presented_at_show = -1;
  host_.on_show = [&](ShellId shown) {
    if (shown == shell) {
      presented_at_show = host_.presented_instance(shell);
    }
  };
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_TRUE(Shown(shell));
  EXPECT_EQ(presented_at_show, 200) << "presented before the window shows";
  EXPECT_TRUE(host_.last_activate);
  EXPECT_EQ(host_.focus_log.back(), "instance");
  const size_t shows = host_.shows.size();
  Committed(200, "https://auth.example.test/u/login");
  EXPECT_EQ(host_.shows.size(), shows) << "shown once";
}

// The onboarding's callback rule for this window. A Linux choice: the window
// closes at the callback (the shell page under the Browser has nothing to
// show).
TEST_F(SignInWindowTest, TheCallbackTakesItAway) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  controller_.HideLoginBrowser();
  EXPECT_FALSE(Closed(shell)) << "not inside the framework's callback";
  host_.RunTasks();
  EXPECT_TRUE(Closed(shell));
  EXPECT_EQ(controller_.sign_in_shell(), 0);
  const size_t presents = host_.presents.size();
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_EQ(host_.presents.size(), presents) << "never presented again";
}

// The same for this window: an identity server that redirects at once.
TEST_F(SignInWindowTest, ACallbackBeforeAnyCommitKeepsItUnseen) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  controller_.HideLoginBrowser();
  host_.RunTasks();
  EXPECT_TRUE(Closed(shell));
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_FALSE(Shown(shell));
}

// Linux-differs: the user closing it means cancel. Shell: rule 10.
TEST_F(SignInWindowTest, TheUsersCloseIsReported) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  const size_t writes = source_.record_writes.size();
  controller_.OnShellCloseRequested(shell);
  EXPECT_EQ(listener_.closed_by_user, 1);
  EXPECT_TRUE(host_.close_requests.empty()) << "no Phi window's close path";
  host_.RunTasks();
  EXPECT_TRUE(Closed(shell));
  EXPECT_EQ(source_.record_writes.size(), writes);
  // Its Browser goes with the window (rule 16): no second notice.
  controller_.OnBrowserWindowClosing(200);
  EXPECT_EQ(listener_.gone, 0);
  EXPECT_TRUE(login_listener_.closed.empty());
}

// A Linux choice: the page itself closed its Browser (window.close()): the
// empty window goes, and the sign-in hears its Browser is gone.
TEST_F(SignInWindowTest, ABrowserThatClosesTakesItsWindow) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  controller_.OnBrowserWindowClosing(200);
  EXPECT_EQ(listener_.gone, 1);
  host_.RunTasks();
  EXPECT_TRUE(Closed(shell));
}

// Linux-differs: not recorded for session restore.
TEST_F(SignInWindowTest, NotInTheRestoreRecord) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  // Another Browser of Chromium's own: a Phi window of its own, and a
  // write of the record.
  framework_.ChromiumBrowser(101);
  host_.RunTasks();
  ASSERT_FALSE(source_.record_writes.empty());
  EXPECT_FALSE(RecordNames(200));
  EXPECT_TRUE(RecordNames(100));
  EXPECT_TRUE(RecordNames(101));
  EXPECT_EQ(source_.record.size(), 2u) << "the two Phi windows only";
  const size_t writes = source_.record_writes.size();
  controller_.OnShellClosed(shell);
  EXPECT_EQ(source_.record_writes.size(), writes);
}

// Shell: rule 38 (every kind keeps the process alive); the last Phi window
// closing takes the settings and About windows along, and this one too,
// as the user's close.
TEST_F(SignInWindowTest, TheLastPhiWindowTakesItAlong) {
  const ShellId phi = PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  controller_.OnShellClosed(phi);
  EXPECT_EQ(listener_.closed_by_user, 1);
  host_.RunTasks();
  EXPECT_TRUE(Closed(shell));
}

// Shell: rule 38. A Browser still on its way when the last Phi window goes is
// not given a window later.
TEST_F(SignInWindowTest, TheLastPhiWindowForgetsABrowserOnItsWay) {
  std::vector<int64_t> strays;
  controller_.SetStrayCloser(
      [&strays](int64_t window) { strays.push_back(window); });
  const ShellId phi = PhiWindowUp();
  controller_.ExpectSignInWindowBrowser(77);
  controller_.OnShellClosed(phi);
  EXPECT_EQ(listener_.closed_by_user, 1);
  const int creates = host_.create_calls;
  framework_.RequestedBrowser(200, 77);
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates);
  EXPECT_EQ(strays, (std::vector<int64_t>{200}));
}

// Every reserved chord but the quit one is consumed and does nothing (no
// Chromium accelerator, no tab, no window), and so is every key the page
// leaves.
TEST_F(SignInWindowTest, ReservedAndPageKeysOpenNothing) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  Committed(200, "https://auth.example.test/authorize");
  const int creates = host_.create_calls;
  const size_t tab_calls = tabs_.calls.size();
  for (int32_t vk : {kVkN, kVkT}) {
    bool handled = false;
    controller_.OnShellKey(shell, 200, vk, kCtrl, &handled);
    EXPECT_TRUE(handled) << vk;
  }
  for (int32_t vk : {kVkH, kVkT, 0x1B}) {
    bool handled = false;
    controller_.OnPageKey(200, vk, /*ctrl=*/vk != 0x1B, false, false, &handled);
    EXPECT_TRUE(handled) << vk;
  }
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates);
  EXPECT_EQ(tabs_.calls.size(), tab_calls);
  EXPECT_EQ(listener_.closed_by_user, 0);
  EXPECT_FALSE(Closed(shell));
}

// Mac's Cmd+Q quits the application from any of its windows
// (phi_app_controller_mac.mm:1233-1271) and asks first while a Browser window
// is open (:1385-1429). The question is on the Phi window, raised, as for the
// settings window; nothing of the sign-in ends while it is up.
TEST_F(SignInWindowTest, TheQuitChordAsksAndEndsNoSignIn) {
  const ShellId phi = PhiWindowUp();
  controller_.OnOverlayReady(phi);
  const ShellId shell = SignInBrowserArrives();
  PageUp(shell);
  AreaReported(shell);
  Committed(200, "https://auth.example.test/authorize");
  ASSERT_EQ(host_.shows.back(), shell) << "in front of the Phi window";
  bool handled = false;
  controller_.OnShellKey(shell, 200, kVkQ, kCtrl, &handled);
  EXPECT_TRUE(handled);
  EXPECT_TRUE(QuestionsOn(phi).empty()) << "from a later task (header rule 23)";
  host_.RunTasks();
  const std::vector<std::string> questions = QuestionsOn(phi);
  ASSERT_EQ(questions.size(), 1u);
  EXPECT_EQ(host_.shows.back(), phi) << "raised for the question";
  EXPECT_TRUE(host_.last_activate);
  // Cancel: the sign-in goes on, and the next chord asks again.
  base::DictValue cancel;
  cancel.Set("v", 1);
  cancel.Set("type", "button");
  cancel.Set("id", static_cast<int>(OverlayId(questions[0])));
  cancel.Set("button", "cancel");
  const std::string json = WrittenJson(base::Value(std::move(cancel)));
  controller_.OnOverlayMessage(phi, json.c_str());
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(listener_.closed_by_user, 0);
  EXPECT_FALSE(Closed(shell));
  controller_.OnShellKey(shell, 200, kVkQ, kCtrl, &handled);
  host_.RunTasks();
  EXPECT_EQ(QuestionsOn(phi).size(), 2u);
  EXPECT_EQ(host_.quit_requests, 0);
  // The chord once more, from this window too, confirms the question.
  controller_.OnShellKey(shell, 200, kVkQ, kCtrl, &handled);
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 1);
  EXPECT_EQ(QuestionsOn(phi).size(), 2u);
}

// Linux-differs: no Phi window's state in this window. Guard: an
// unknown shell already gets nothing; this keeps it so.
TEST_F(SignInWindowTest, ItsFrameAndOverlayAreNotAPhiWindows) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  const size_t overlay_calls = host_.overlay_log.size();
  controller_.OnShellFrame(shell, 0, "close:minimize");
  controller_.OnOverlayReady(shell);
  EXPECT_EQ(PostsTo(shell), 0u) << "its page is not ready: nothing posted";
  EXPECT_EQ(host_.overlay_log.size(), overlay_calls);
}

// Guard: the onboarding's slot and this window's do not take each other's
// Browser.
TEST_F(SignInWindowTest, TheOnboardingSlotIsSeparate) {
  OnboardingWindow onboarding(&host_);
  controller_.SetOnboarding(&onboarding);
  PhiWindowUp();
  controller_.ExpectSignInWindowBrowser(77);
  controller_.ExpectLoginBrowser(78);
  const ShellId shell = framework_.RequestedBrowser(200, 77);
  host_.RunTasks();
  EXPECT_EQ(controller_.sign_in_shell(), shell);
  EXPECT_EQ(controller_.login_browser(), 0);
  EXPECT_TRUE(host_.forced_closes.empty()) << "78 does not forget 77";
  controller_.SetOnboarding(nullptr);
}

// A Linux choice: a fresh sign-in ended before its Browser came: the Browser is
// closed when it comes, never shown, no window is made for it (as the
// onboarding's forgotten sign-in Browser).
TEST_F(SignInWindowTest, ABrowserOfAnEndedSignInGetsNoWindow) {
  PhiWindowUp();
  controller_.ExpectSignInWindowBrowser(77);
  controller_.CloseSignInWindow();
  const int creates = host_.create_calls;
  framework_.RequestedBrowser(200, 77);
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates);
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{200}));
  EXPECT_TRUE(listener_.ready.empty());
}

// Linux-differs: close = cancel, with the flow's retry:
// a sign-in started again from the close's notice gets a window of its own;
// the old Browser's closing reaches nobody.
TEST_F(SignInWindowTest, ASignInStartedAgainFromTheCloseGetsAWindow) {
  PhiWindowUp();
  const ShellId first = SignInBrowserArrives();
  listener_.on_closed_by_user = [this] {
    controller_.ExpectSignInWindowBrowser(78);  // The retry, at once.
  };
  controller_.OnShellCloseRequested(first);
  host_.RunTasks();
  EXPECT_TRUE(Closed(first));
  controller_.OnBrowserWindowClosing(200);
  EXPECT_EQ(listener_.gone, 0);
  const ShellId second = framework_.RequestedBrowser(210, 78);
  host_.RunTasks();
  EXPECT_NE(second, 0);
  EXPECT_NE(second, first);
  EXPECT_EQ(controller_.sign_in_shell(), second);
  EXPECT_EQ(listener_.ready, (std::vector<int64_t>{200, 210}));
}

// The same after the callback took the window away.
TEST_F(SignInWindowTest, ASignInStartedAgainAfterTheCallbackGetsAWindow) {
  PhiWindowUp();
  const ShellId first = SignInBrowserArrives();
  controller_.HideLoginBrowser();
  host_.RunTasks();
  controller_.ExpectSignInWindowBrowser(78);
  controller_.OnBrowserWindowClosing(200);
  EXPECT_EQ(listener_.gone, 0);
  const ShellId second = framework_.RequestedBrowser(210, 78);
  EXPECT_NE(second, first);
  EXPECT_EQ(controller_.sign_in_shell(), second);
}

// Mac closeNonBrowserWindows (sign-out closes every window that is not a
// Browser); here through CloseAllWindows and CloseAuxiliaryWindows,
// as the user's close.
TEST_F(SignInWindowTest, SignOutTakesItAlong) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  controller_.CloseAllWindows();
  EXPECT_EQ(listener_.closed_by_user, 1);
  host_.RunTasks();
  EXPECT_TRUE(Closed(shell));
}

// Linux-differs: the sign-in window's page is told it is
// one, with the frame it is drawn in, and nothing of a Phi window.
TEST_F(SignInWindowTest, SignInStripPageGetsTheSignInState) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  PageUp(shell);
  const std::vector<base::DictValue> states = StatesTo(shell);
  ASSERT_EQ(states.size(), 1u);
  EXPECT_EQ(PostsTo(shell), 1u);
  const std::string* mode =
      states[0].FindStringByDottedPath("state.window.mode");
  ASSERT_TRUE(mode);
  EXPECT_EQ(*mode, "sign_in");
  EXPECT_EQ(states[0].FindBoolByDottedPath("state.frame.system"), false);
  const base::ListValue* trailing =
      states[0].FindListByDottedPath("state.frame.trailing");
  ASSERT_TRUE(trailing);
  EXPECT_EQ(trailing->size(), 3u);
  EXPECT_FALSE(states[0].FindDictByDottedPath("state.sidebar"));
  // A reload: the page is told again.
  controller_.OnShellFrame(shell, 0, ":minimize,maximize,close");
  controller_.OnShellPageReady(shell);
  EXPECT_EQ(StatesTo(shell).size(), 2u);
}

// A Linux choice (only sign_in_area places the login Browser: the shell page's
// App, which renders before the sign-in state, sends content_rect with a
// sidebar's offset).
TEST_F(SignInWindowTest, SignInStripAreaIsForwardedOnlyAsSignInArea) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  PageUp(shell);
  const int closes = listener_.closed_by_user;
  const size_t tab_calls = tabs_.calls.size();
  controller_.OnShellPageMessage(
      shell,
      R"({"v":1,"type":"content_rect","x":240,"y":0,"width":400,"height":800})");
  controller_.OnShellPageMessage(shell, R"({"v":1,"type":"window_close"})");
  controller_.OnShellPageMessage(
      shell, R"({"v":1,"type":"set_sidebar_width","width":300})");
  host_.RunTasks();
  EXPECT_EQ(RectsTo(shell), 0u);
  EXPECT_EQ(listener_.closed_by_user, closes);
  EXPECT_EQ(tabs_.calls.size(), tab_calls);
  AreaReported(shell);
  ASSERT_EQ(RectsTo(shell), 1u);
  const FakeShellHost::Rect& rect = host_.rects.back();
  EXPECT_EQ(rect.shell, shell);
  EXPECT_EQ(rect.x, 0);
  EXPECT_EQ(rect.y, 28);
  EXPECT_EQ(rect.width, 640);
  EXPECT_EQ(rect.height, 772);
}

// A Linux choice (the corner island lies over the strip, in its
// colours; shell header rule 51: the island's colours come from the page).
// Linux-differs: Mac has no island.
TEST_F(SignInWindowTest, SignInStripIslandColoursAreForwarded) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  PageUp(shell);
  const size_t before = host_.island_colors.size();
  controller_.OnShellPageMessage(
      shell,
      R"({"v":1,"type":"island_colors","ground":"#F3F4F6FF","glyph":"#000000D9","hover":"#00000014"})");
  ASSERT_EQ(host_.island_colors.size(), before + 1);
  EXPECT_EQ(host_.island_colors.back().first, shell);
  EXPECT_EQ(host_.island_colors.back().second[0], 0xFFF3F4F6u);
}

// Linux-differs: never the new tab page, and
// shown only once the identity page has committed AND the page has
// placed it below the strip); in that order: placed, presented, shown.
TEST_F(SignInWindowTest, SignInStripShownOnlyAfterCommitAndArea) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  host_.on_show = [&](ShellId shown) {
    if (shown == shell) {
      host_.calls.push_back("show");
    }
  };
  PageUp(shell);
  host_.calls.clear();
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_FALSE(Shown(shell)) << "committed, no area yet";
  EXPECT_TRUE(host_.calls.empty());
  AreaReported(shell);
  EXPECT_EQ(host_.calls, (std::vector<std::string>{"rect", "present", "show"}));
  EXPECT_EQ(host_.focus_log.back(), "instance");
  const size_t shows = host_.shows.size();
  AreaReported(shell);
  Committed(200, "https://auth.example.test/u/login");
  EXPECT_EQ(host_.shows.size(), shows) << "shown once";
}

// Linux-differs: the same, the other order.
TEST_F(SignInWindowTest, SignInStripShownOnlyAfterAreaAndCommit) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  host_.on_show = [&](ShellId shown) {
    if (shown == shell) {
      host_.calls.push_back("show");
    }
  };
  PageUp(shell);
  host_.calls.clear();
  AreaReported(shell);
  EXPECT_FALSE(Shown(shell)) << "an area, no commit yet";
  Committed(200, "chrome://newtab/");
  EXPECT_FALSE(Shown(shell)) << "the new tab page never shows";
  Committed(200, "https://auth.example.test/authorize");
  EXPECT_TRUE(Shown(shell));
  EXPECT_EQ(host_.calls, (std::vector<std::string>{"rect", "present", "show"}));
}

// A Linux choice (a frame change, maximized or the system frame, tells the
// page again once it is ready; before that the page-ready state carries it).
// Shell: rule 36 (OnShellFrame comes before every OnShellPageReady).
TEST_F(SignInWindowTest, SignInStripFrameChangeResendsTheState) {
  PhiWindowUp();
  const ShellId shell = SignInBrowserArrives();
  PageUp(shell);
  ASSERT_EQ(StatesTo(shell).size(), 1u);
  controller_.OnShellFrame(shell, phi_framework::kShellFrameMaximized,
                           ":minimize,maximize,close");
  const std::vector<base::DictValue> states = StatesTo(shell);
  ASSERT_EQ(states.size(), 2u);
  EXPECT_EQ(states[1].FindBoolByDottedPath("state.frame.maximized"), true);
  const std::string* mode =
      states[1].FindStringByDottedPath("state.window.mode");
  ASSERT_TRUE(mode);
  EXPECT_EQ(*mode, "sign_in");
}

}  // namespace
}  // namespace phi_client
