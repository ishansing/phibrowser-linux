// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The quit chord asks before quitting, as Mac's Cmd+Q
// (phi_app_controller_mac.mm:1233-1271 -tryToTerminateApplication,
// :1385-1428 -confirmQuitIfNeeded; the client's alert PhiAlert.swift:
// 1189-1245). Only the chord asks; the app menu's Quit row and the client's
// own quit do not (Mac: the event is not the Quit shortcut). While the
// dialog is up the chord confirms it and any other quit request is
// answered by it. Driven through the controller's public interface with
// the fake framework.

#include <cstddef>
#include <cstdint>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/about_window.h"
#include "client/linux_shell_controller.h"
#include "client/space_model.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::kShellKeyCtrl;
using phi_framework::ShellId;

constexpr uint32_t kC = kShellKeyCtrl;
constexpr int32_t kVkQ = 'Q';

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = true;
};

class FakeAbout final : public AboutActions {
 public:
  void OpenLink(const std::string&) override {}
};

class QuitConfirmTest : public testing::Test {
 protected:
  QuitConfirmTest() : controller_(&host_, &NoResource, 10, 4), about_(&host_) {
    SpaceInfo space;
    space.id = "default-space";
    space.name = "Default";
    space.color = "#112233";
    space.profile_id = "Default";
    source_.spaces = {space};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetAccessGate(&gate_);
    controller_.SetAbout(&about_);
    about_.SetActions(&actions_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first Phi window with Browser 100 presented, its overlay ready.
  ShellId Start() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    controller_.OnOverlayReady(shell);
    host_.RunTasks();
    return shell;
  }
  // Ctrl+Q from `shell`'s shell page (the overlay page's keys take the same
  // way, shell interface rule 32), then the posted tasks.
  bool CtrlQ(ShellId shell, int64_t window) {
    bool handled = false;
    controller_.OnShellKey(shell, window, kVkQ, kC, &handled);
    host_.RunTasks();
    return handled;
  }
  // The overlay posts to `shell` that open a dialog.
  int DialogsIn(ShellId shell) {
    int count = 0;
    for (const std::string& line : host_.overlay_log) {
      count += line.rfind(Prefix(shell), 0) == 0 &&
               line.find("\"type\":\"open\"") != std::string::npos &&
               line.find("\"kind\":\"dialog\"") != std::string::npos;
    }
    return count;
  }
  // The last dialog opened in `shell`'s overlay, "" for none.
  std::string LastDialog(ShellId shell) {
    for (size_t i = host_.overlay_log.size(); i-- > 0;) {
      const std::string& line = host_.overlay_log[i];
      if (line.rfind(Prefix(shell), 0) == 0 &&
          line.find("\"type\":\"open\"") != std::string::npos &&
          line.find("\"kind\":\"dialog\"") != std::string::npos) {
        return line.substr(Prefix(shell).size());
      }
    }
    return "";
  }
  // Whether the overlay of `shell` was told to close the last dialog.
  bool LastDialogClosed(ShellId shell) {
    const uint32_t id = OverlayId(LastDialog(shell));
    for (const std::string& line : host_.overlay_log) {
      if (line.rfind(Prefix(shell), 0) == 0 &&
          IsOverlayClose(line.substr(Prefix(shell).size()), id)) {
        return true;
      }
    }
    return false;
  }
  static std::string Prefix(ShellId shell) {
    return "post:" + std::to_string(shell) + ":";
  }
  static std::string IdOf(const std::string& open) {
    return std::to_string(OverlayId(open));
  }
  // The page answers the last dialog of `shell` with `button`.
  void Press(ShellId shell, const char* button) {
    const std::string open = LastDialog(shell);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"button\",\"id\":" + IdOf(open) +
                ",\"button\":\"" + button + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  void Escape(ShellId shell) {
    const std::string open = LastDialog(shell);
    ASSERT_FALSE(open.empty());
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"dismiss\",\"id\":" + IdOf(open) +
                ",\"reason\":\"escape\"}")
                   .c_str());
    host_.RunTasks();
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeGate gate_;
  FakeAbout actions_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  AboutWindow about_;
};

TEST_F(QuitConfirmTest, TheQuitChordAsksInsteadOfQuitting) {
  const ShellId phi = Start();
  EXPECT_TRUE(CtrlQ(phi, 100));
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(DialogsIn(phi), 1);
}

// PhiAlert.swift:1190-1206: Mac's title, message and buttons; Quit is the
// primary one (Enter presses it), Cancel the other.
TEST_F(QuitConfirmTest, TheDialogSaysWhatMacsAlertSays) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  const std::string dialog = LastDialog(phi);
  EXPECT_NE(dialog.find("\"title\":\"Are you sure you want to quit Phi?\""),
            std::string::npos)
      << dialog;
  EXPECT_NE(dialog.find("\"body\":\"Any unsaved changes may be lost.\""),
            std::string::npos)
      << dialog;
  EXPECT_TRUE(JsonEq(R"([{"id":"cancel","label":"Cancel"},)"
                     R"({"id":"quit","label":"Quit","default":true}])",
                     OverlayMember(dialog, "buttons")));
}

TEST_F(QuitConfirmTest, QuitInTheDialogQuitsOnce) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  Press(phi, "quit");
  EXPECT_EQ(host_.quit_requests, 1);
  EXPECT_TRUE(host_.close_requests.empty());  // The framework closes them.
}

TEST_F(QuitConfirmTest, CancelQuitsNothingAndTheNextChordAsksAgain) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  Press(phi, "cancel");
  EXPECT_EQ(host_.quit_requests, 0);
  CtrlQ(phi, 100);
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(DialogsIn(phi), 2);
}

TEST_F(QuitConfirmTest, EscapeQuitsNothingAndTheNextChordAsksAgain) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  Escape(phi);
  EXPECT_EQ(host_.quit_requests, 0);
  CtrlQ(phi, 100);
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(DialogsIn(phi), 2);
}

// PhiAlert.swift:1229-1236: the Quit shortcut pressed again while the alert
// is up confirms it.
TEST_F(QuitConfirmTest, TheChordAgainConfirmsAndClosesTheDialog) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  EXPECT_TRUE(CtrlQ(phi, 100));
  EXPECT_EQ(host_.quit_requests, 1);
  EXPECT_EQ(DialogsIn(phi), 1);
  EXPECT_TRUE(LastDialogClosed(phi));
}

TEST_F(QuitConfirmTest, TheChordFromTheWebPageAsksToo) {
  const ShellId phi = Start();
  bool handled = false;
  controller_.OnPageKey(100, kVkQ, /*ctrl=*/true, false, false, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(DialogsIn(phi), 1);
}

// Mac's alert is modal for the application and its Cmd-Q monitor hears the
// chord from anywhere; a Phi window here is modal only for itself, so the
// chord from another Phi window confirms the one dialog (no second one).
TEST_F(QuitConfirmTest, TheChordFromAnotherPhiWindowConfirmsTheOneDialog) {
  const ShellId phi = Start();
  const ShellId other = framework_.ChromiumBrowser(200);
  host_.RunTasks();
  controller_.OnOverlayReady(other);
  ASSERT_NE(other, phi);
  CtrlQ(phi, 100);
  CtrlQ(other, 200);
  EXPECT_EQ(host_.quit_requests, 1);
  EXPECT_EQ(DialogsIn(other), 0);
}

// phi_app_controller_mac.mm:1234-1240: a quit request arriving while the
// alert is up -- the Quit menu row, the client's own quit -- is answered by
// that alert: no second alert, no quit underneath it.
TEST_F(QuitConfirmTest, AnotherQuitRequestWhileTheDialogIsUpDoesNothing) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  controller_.RequestQuit();
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(DialogsIn(phi), 1);
  EXPECT_FALSE(LastDialogClosed(phi));
  Press(phi, "quit");
  EXPECT_EQ(host_.quit_requests, 1);
}

// Quit pressed; before its posted quit runs, the chord again (or any quit
// request): no second question opens under the quit that is on its way.
TEST_F(QuitConfirmTest, AChordBetweenQuitAndItsTaskAsksNothingMore) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  const std::string open = LastDialog(phi);
  controller_.OnOverlayMessage(phi, ("{\"v\":1,\"type\":\"button\",\"id\":" +
                                     IdOf(open) + ",\"button\":\"quit\"}")
                                        .c_str());
  bool handled = false;
  controller_.OnShellKey(phi, 100, kVkQ, kC, &handled);
  controller_.RequestQuit();
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 1);
  EXPECT_EQ(DialogsIn(phi), 1);
}

// The chord pressed while the question is up, and Quit pressed before the
// chord's task runs: one quit, no second question.
TEST_F(QuitConfirmTest, QuitPressedWhileTheChordsTaskWaitsQuitsOnce) {
  const ShellId phi = Start();
  CtrlQ(phi, 100);
  const std::string open = LastDialog(phi);
  bool handled = false;
  controller_.OnShellKey(phi, 100, kVkQ, kC, &handled);
  controller_.OnOverlayMessage(phi, ("{\"v\":1,\"type\":\"button\",\"id\":" +
                                     IdOf(open) + ",\"button\":\"quit\"}")
                                        .c_str());
  host_.RunTasks();
  EXPECT_EQ(host_.quit_requests, 1);
  EXPECT_EQ(DialogsIn(phi), 1);
}

// The client's own quit (QuitApplication, the onboarding window's) asks
// nothing (Mac: not the Quit shortcut, :1408-1415).
TEST_F(QuitConfirmTest, TheClientsOwnQuitAsksNothing) {
  const ShellId phi = Start();
  controller_.RequestQuit();
  EXPECT_EQ(host_.quit_requests, 1);
  EXPECT_EQ(DialogsIn(phi), 0);
}

// The window the dialog is in closes under it: the question is gone, the
// next chord asks again.
TEST_F(QuitConfirmTest, TheDialogsWindowClosingCallsTheQuestionOff) {
  const ShellId phi = Start();
  const ShellId other = framework_.ChromiumBrowser(200);
  host_.RunTasks();
  controller_.OnOverlayReady(other);
  CtrlQ(phi, 100);
  controller_.OnOverlayDismissed(phi, 1);  // Rule 33: the shell is closing.
  CtrlQ(other, 200);  // A new question, not the confirmation of the gone one.
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(DialogsIn(other), 1);
  controller_.RequestQuit();  // Answered by the new question.
  EXPECT_EQ(host_.quit_requests, 0);
}

// Mac (PhiChromiumCoordinator.swift:3738-3747): with a key window that is
// not a Phi window the alert stands alone. The overlay has no window of its
// own: the dialog goes on the Phi window used last, which is raised.
TEST_F(QuitConfirmTest, TheChordInTheAboutWindowAsksOnTheLastPhiWindow) {
  const ShellId phi = Start();
  controller_.OpenAbout();
  const ShellId about = about_.shell();
  ASSERT_NE(about, 0);
  EXPECT_TRUE(CtrlQ(about, 0));
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_EQ(DialogsIn(phi), 1);
  EXPECT_EQ(host_.shows.back(), phi);
  EXPECT_TRUE(host_.last_activate);
  CtrlQ(about, 0);
  EXPECT_EQ(host_.quit_requests, 1);
}

// :1387-1398: no window the user can see, no alert. The About window opens
// with no Phi window (the access gate does not keep it shut).
TEST_F(QuitConfirmTest, WithNoPhiWindowTheChordQuitsAtOnce) {
  gate_.open = false;
  controller_.OpenAbout();
  const ShellId about = about_.shell();
  ASSERT_NE(about, 0);
  EXPECT_TRUE(CtrlQ(about, 0));
  EXPECT_EQ(host_.quit_requests, 1);
}

}  // namespace
}  // namespace phi_client
