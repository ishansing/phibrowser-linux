// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the controller does with the overlay manager: the
// framework's overlay and activation callbacks reach it, a dialog holds the
// shortcuts of its Phi window, a menu closes on a shortcut and a Space
// switch, and a store that did not open is told once.

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_port.h"
#include "client/space_host.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr int32_t kVkT = 'T';

MenuSpec OneItemMenu() {
  MenuItem item;
  item.id = "a";
  item.label = "A";
  MenuSpec menu;
  menu.items = {item};
  return menu;
}

DialogSpec OkDialog() {
  DialogButton ok;
  ok.id = "ok";
  ok.label = "OK";
  ok.is_default = true;
  DialogSpec dialog;
  dialog.title = "T";
  dialog.buttons = {ok};
  return dialog;
}

struct Got {
  std::vector<OverlayResult> results;
  OverlayCallback Callback() {
    return [this](const OverlayResult& r) { results.push_back(r); };
  }
};

class OverlayWiringTest : public testing::Test {
 protected:
  OverlayWiringTest() : controller_(&host_, &NoResource, 10, 8) {
    controller_.SetOverlayPort(&port_);
    controller_.SetCommandHost(&commands_);
  }
  void Start() {
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(shell_);
  }
  // One Space instance (window 100) in the shell: the shortcuts act on it.
  void AddInstance() { ASSERT_NE(0, framework_.ChromiumBrowser(100)); }
  void TearDown() override { host_.RunTasks(); }
  bool ShellKey(int32_t vk, uint32_t mods) {
    bool handled = false;
    controller_.OnShellKey(shell_, 0, vk, mods, &handled);
    host_.RunTasks();
    return handled;
  }
  std::string Msg(const char* type,
                  uint32_t id,
                  const char* member,
                  const char* value) {
    return std::string("{\"v\":1,\"type\":\"") + type +
           "\",\"id\":" + std::to_string(id) + ",\"" + member + "\":\"" +
           value + "\"}";
  }

  FakeShellHost host_;
  FakeOverlayPort port_;
  FakeCommandHost commands_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

TEST_F(OverlayWiringTest, ThePagesReadinessAndAnswersReachTheManager) {
  controller_.OnProfileLoaded();
  shell_ = host_.shows[0];
  Got got;
  const uint32_t id =
      controller_.overlay().OpenDialog(shell_, OkDialog(), got.Callback());
  ASSERT_NE(id, 0u);
  EXPECT_TRUE(port_.shows.empty());  // The page is not ready.
  controller_.OnOverlayReady(shell_);
  ASSERT_EQ(port_.shows.size(), 1u);
  controller_.OnOverlayMessage(shell_,
                               Msg("button", id, "button", "ok").c_str());
  ASSERT_EQ(got.results.size(), 1u);
  EXPECT_EQ(got.results[0].id, "ok");
}

TEST_F(OverlayWiringTest, TheContentAreaPlacesTheNotice) {
  Start();
  controller_.OnShellPageMessage(
      shell_,
      R"({"v":1,"type":"content_rect","x":260,"y":40,"width":740,"height":560})");
  controller_.overlay().ShowNotice(shell_, {"hi", 0});
  ASSERT_EQ(port_.shows.size(), 1u);
  EXPECT_EQ(port_.shows[0].rect.x, 1000 - OverlayManager::kNoticeWidth -
                                       OverlayManager::kNoticeMargin);
}

TEST_F(OverlayWiringTest, LosingTheActivationClosesAMenuNotADialog) {
  Start();
  Got menu;
  controller_.overlay().OpenMenu(shell_, OneItemMenu(), menu.Callback());
  controller_.OnShellDeactivated(shell_);
  ASSERT_EQ(menu.results.size(), 1u);
  EXPECT_EQ(menu.results[0].reason, DismissReason::kDeactivated);
  Got dialog;
  controller_.overlay().OpenDialog(shell_, OkDialog(), dialog.Callback());
  controller_.OnShellDeactivated(shell_);
  EXPECT_TRUE(dialog.results.empty());
}

TEST_F(OverlayWiringTest, ActivatingTheShellGivesADialogTheKeyboard) {
  Start();
  controller_.overlay().OpenDialog(shell_, OkDialog(), {});
  const size_t shows = port_.shows.size();
  controller_.OnShellActivated(shell_);
  EXPECT_EQ(port_.shows.size(), shows);  // Not inside the callback.
  host_.RunTasks();
  ASSERT_EQ(port_.shows.size(), shows + 1);
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlayWiringTest, TheFrameworkHidingTheOverlayReachesTheManager) {
  Start();
  Got dialog;
  controller_.overlay().OpenDialog(shell_, OkDialog(), dialog.Callback());
  controller_.OnOverlayDismissed(shell_,
                                 phi_framework::kOverlayDismissedShellClosing);
  ASSERT_EQ(dialog.results.size(), 1u);
  EXPECT_EQ(dialog.results[0].reason, DismissReason::kWindowClosing);
}

TEST_F(OverlayWiringTest, AClosedShellDismissesWhatWasOpen) {
  Start();
  Got dialog;
  controller_.overlay().OpenDialog(shell_, OkDialog(), dialog.Callback());
  host_.Destroy(shell_);
  controller_.OnShellClosed(shell_);
  ASSERT_EQ(dialog.results.size(), 1u);
  EXPECT_EQ(dialog.results[0].reason, DismissReason::kWindowClosing);
}

// While a confirmation dialog is open the shortcuts of its Phi window
// do nothing, and they come back when it closes.
TEST_F(OverlayWiringTest, ADialogHoldsTheShortcutsOfItsWindow) {
  Start();
  AddInstance();
  const uint32_t id = controller_.overlay().OpenDialog(shell_, OkDialog(), {});
  EXPECT_TRUE(ShellKey(kVkT, kCtrl));    // Consumed ...
  EXPECT_TRUE(commands_.calls.empty());  // ... and nothing ran.
  EXPECT_TRUE(ShellKey('N', kCtrl));
  EXPECT_TRUE(ShellKey('Q', kCtrl));
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_EQ(host_.close_requests.size(), 0u);
  controller_.OnOverlayMessage(shell_,
                               Msg("button", id, "button", "ok").c_str());
  EXPECT_TRUE(ShellKey(kVkT, kCtrl));
  EXPECT_EQ(commands_.calls.size(), 1u);
}

TEST_F(OverlayWiringTest, ADialogDoesNotHoldTheKeysOfAnotherWindow) {
  Start();
  controller_.overlay().OpenDialog(shell_, OkDialog(), {});
  // A second shell of the same controller is not affected.
  controller_.OnProfileLoaded();
  EXPECT_EQ(controller_.overlay().DialogOpen(shell_ + 1), false);
}

TEST_F(OverlayWiringTest, AShortcutClosesAMenuAndRuns) {
  Start();
  AddInstance();
  Got menu;
  controller_.overlay().OpenMenu(shell_, OneItemMenu(), menu.Callback());
  EXPECT_TRUE(ShellKey(kVkT, kCtrl));
  ASSERT_EQ(menu.results.size(), 1u);
  EXPECT_EQ(menu.results[0].reason, DismissReason::kKey);
  EXPECT_EQ(commands_.calls.size(), 1u);
}

TEST_F(OverlayWiringTest, AKeyThatIsNoShortcutLeavesAMenuOpen) {
  Start();
  Got menu;
  controller_.overlay().OpenMenu(shell_, OneItemMenu(), menu.Callback());
  EXPECT_FALSE(ShellKey('Z', 0));
  EXPECT_TRUE(menu.results.empty());
  EXPECT_TRUE(controller_.overlay().MenuOpen(shell_));
}

// --- Space switch and the store-open notices -----------------------------

class OverlaySpacesTest : public OverlayWiringTest {
 protected:
  OverlaySpacesTest() {
    source_.spaces = {Space("default-space"), Space("s2")};
    controller_.SetSpaces(&source_, &instances_);
  }
  void StartWithBrowser() {
    Start();
    framework_.ChromiumBrowser(100);
  }
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
};

TEST_F(OverlaySpacesTest, ASpaceSwitchClosesAMenuNotADialog) {
  StartWithBrowser();
  Got menu;
  controller_.overlay().OpenMenu(shell_, OneItemMenu(), menu.Callback());
  controller_.OnShellPageMessage(
      shell_, R"({"v":1,"type":"space_select","space_id":"s2"})");
  ASSERT_EQ(menu.results.size(), 1u);
  EXPECT_EQ(menu.results[0].reason, DismissReason::kSpaceSwitch);
  Got dialog;
  controller_.overlay().OpenDialog(shell_, OkDialog(), dialog.Callback());
  controller_.OnShellPageMessage(
      shell_, R"({"v":1,"type":"space_select","space_id":"default-space"})");
  EXPECT_TRUE(dialog.results.empty());
}

DialogSpec Expected(const char* title, const char* body) {
  DialogButton ok;
  ok.id = "ok";
  ok.label = "OK";
  ok.is_default = true;
  DialogSpec dialog;
  dialog.title = title;
  dialog.body = body;
  dialog.buttons = {ok};
  return dialog;
}

// The confirmed texts; Mac LocalStore.swift:136-152 for
// the first. The apostrophe of the second is U+2019.
const char kNewerTitle[] = "Update Phi to Open Local Data";
const char kNewerBody[] =
    "This version of Phi cannot open local browser data that was updated by a "
    "newer version. Install the latest Phi version and try again.";
// Mac: LocalStore.swift:262-272, "this Mac" read "this device".
const char kOtherTitle[] = "Phi Couldn\xE2\x80\x99t Open Local Browser Data";
const char kOtherBody[] =
    "Your Spaces, pinned tabs and bookmarks on this device "
    "can\xE2\x80\x99t be shown or saved right now. Your data has not been "
    "changed. Quit and reopen Phi to try again.";

bool PostedDialog(const FakeOverlayPort& port, const DialogSpec& dialog) {
  for (const auto& post : port.posts) {
    for (uint32_t id = 1; id < 20; ++id) {
      if (post.json == MakeOverlayOpenDialog(id, dialog)) {
        return true;
      }
    }
  }
  return false;
}

TEST_F(OverlaySpacesTest, ANewerStoreIsToldInTheFirstWindowOnce) {
  source_.open_failure = StoreOpenFailure::kNewerApp;
  StartWithBrowser();
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
  EXPECT_TRUE(PostedDialog(port_, Expected(kNewerTitle, kNewerBody)));
  // OK closes it; it is not shown again, in this window or a later one.
  controller_.OnOverlayMessage(shell_,
                               Msg("button", 1, "button", "ok").c_str());
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  EXPECT_TRUE(ShellKey(kVkT, kCtrl));  // The Phi window works again.
  EXPECT_EQ(commands_.calls.size(), 1u);
}

TEST_F(OverlaySpacesTest, AnotherFailureHasItsOwnText) {
  source_.open_failure = StoreOpenFailure::kOther;
  Start();
  EXPECT_TRUE(PostedDialog(port_, Expected(kOtherTitle, kOtherBody)));
  EXPECT_FALSE(PostedDialog(port_, Expected(kNewerTitle, kNewerBody)));
}

TEST_F(OverlaySpacesTest, AStoreThatOpenedSaysNothing) {
  Start();
  EXPECT_FALSE(controller_.overlay().ModalOpen(shell_));
  EXPECT_TRUE(port_.posts.empty());
}

TEST_F(OverlaySpacesTest, ASecondWindowDoesNotRepeatTheNotice) {
  source_.open_failure = StoreOpenFailure::kOther;
  StartWithBrowser();
  const ShellId second = framework_.ChromiumBrowser(200);
  ASSERT_NE(second, 0);
  controller_.OnOverlayReady(second);
  EXPECT_FALSE(controller_.overlay().ModalOpen(second));
}

// --- The data core's "couldn't be opened" dialog ---------------------------

// Mac AccountDataCore.swift:934-943: the title is Mac's
// sync.core.store.mountFailed with "Mac" -> "device"; the body and
// the buttons are Mac's. The apostrophes are U+2019.
const char kUnavailableTitle[] =
    "This account\xE2\x80\x99s data on this device couldn\xE2\x80\x99t be "
    "opened.";
const char kUnavailableBody[] =
    "Your Spaces, pinned tabs and bookmarks aren\xE2\x80\x99t shown until it "
    "can be opened. Nothing was deleted.";

// Mac's first button, the default one, is Try Again; the page puts the
// default last (as AskDeleteSpace).
DialogSpec UnavailableDialog() {
  DialogButton not_now;
  not_now.id = "not_now";
  not_now.label = "Not Now";
  DialogButton try_again;
  try_again.id = "try_again";
  try_again.label = "Try Again";
  try_again.is_default = true;
  DialogSpec dialog;
  dialog.title = kUnavailableTitle;
  dialog.body = kUnavailableBody;
  dialog.buttons = {not_now, try_again};
  return dialog;
}

// The ids under which `dialog` was posted to the overlay, in order.
std::vector<uint32_t> PostedDialogIds(const FakeOverlayPort& port,
                                      const DialogSpec& dialog) {
  std::vector<uint32_t> ids;
  for (const auto& post : port.posts) {
    for (uint32_t id = 1; id < 20; ++id) {
      if (post.json == MakeOverlayOpenDialog(id, dialog)) {
        ids.push_back(id);
      }
    }
  }
  return ids;
}

class StoreUnavailableTest : public OverlaySpacesTest {
 protected:
  StoreUnavailableTest() {
    source_.open_failure = StoreOpenFailure::kAccountDataUnavailable;
    controller_.SetStoreReopener([this] { ++reopens_; });
  }
  // The id of the one dialog shown so far (0: none or several).
  uint32_t DialogId() const {
    const std::vector<uint32_t> ids =
        PostedDialogIds(port_, UnavailableDialog());
    return ids.size() == 1 ? ids[0] : 0;
  }
  void Answer(uint32_t id, const char* button) {
    controller_.OnOverlayMessage(shell_,
                                 Msg("button", id, "button", button).c_str());
  }
  void Dismiss(uint32_t id, const char* reason) {
    controller_.OnOverlayMessage(shell_,
                                 Msg("dismiss", id, "reason", reason).c_str());
  }
  // The Phi window closes and a new one is shown and activated.
  ShellId ReopenWindow() {
    host_.Destroy(shell_);
    controller_.OnShellClosed(shell_);
    controller_.OpenPhiWindow();
    shell_ = host_.shows.back();
    controller_.OnOverlayReady(shell_);
    return shell_;
  }
  int reopens_ = 0;
};

// Without a reopener (no delegate) Try Again only closes the dialog.
TEST_F(OverlaySpacesTest, WithoutAReopenerTryAgainOnlyClosesTheDialog) {
  source_.open_failure = StoreOpenFailure::kAccountDataUnavailable;
  StartWithBrowser();
  const std::vector<uint32_t> ids = PostedDialogIds(port_, UnavailableDialog());
  ASSERT_EQ(1u, ids.size());
  controller_.OnOverlayMessage(
      shell_, Msg("button", ids[0], "button", "try_again").c_str());
  host_.RunTasks();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  EXPECT_EQ(1u, PostedDialogIds(port_, UnavailableDialog()).size());
}

TEST_F(StoreUnavailableTest, ADataCoreFailureShowsMacsDialog) {
  StartWithBrowser();
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
  EXPECT_NE(0u, DialogId());
  EXPECT_FALSE(PostedDialog(port_, Expected(kOtherTitle, kOtherBody)));
}

TEST_F(StoreUnavailableTest, NotNowLeavesTheStoreAsItIs) {
  StartWithBrowser();
  const uint32_t id = DialogId();
  ASSERT_NE(0u, id);
  Answer(id, "not_now");
  host_.RunTasks();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  EXPECT_EQ(0, reopens_);
  EXPECT_TRUE(ShellKey(kVkT, kCtrl));  // The Phi window works.
  EXPECT_EQ(commands_.calls.size(), 1u);
  ReopenWindow();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  EXPECT_EQ(0, reopens_);
}

TEST_F(StoreUnavailableTest, EscapeIsNotNow) {
  StartWithBrowser();
  const uint32_t id = DialogId();
  ASSERT_NE(0u, id);
  Dismiss(id, "escape");
  host_.RunTasks();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  EXPECT_EQ(0, reopens_);
  ReopenWindow();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  EXPECT_EQ(0, reopens_);
}

TEST_F(StoreUnavailableTest, TryAgainAsksForTheAccountAgain) {
  StartWithBrowser();
  const uint32_t id = DialogId();
  ASSERT_NE(0u, id);
  Answer(id, "try_again");
  EXPECT_EQ(0, reopens_);  // Not inside the button's message.
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  host_.RunTasks();
  EXPECT_EQ(1, reopens_);
}

TEST_F(StoreUnavailableTest, TheDialogIsShownOncePerRun) {
  StartWithBrowser();
  const uint32_t id = DialogId();
  ASSERT_NE(0u, id);
  Answer(id, "not_now");
  host_.RunTasks();
  ReopenWindow();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  ReopenWindow();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  EXPECT_EQ(1u, PostedDialogIds(port_, UnavailableDialog()).size());
}

// Linux differs from Mac's code: Mac's problem feed tells only a change
// (DataCoreSyncReport.swift:256-263), so a Try Again that fails again says
// nothing there; Linux has no Sync-pane line to try again from, so the
// dialog comes back after each failed attempt, never by itself.
TEST_F(StoreUnavailableTest, ATryAgainThatFailsAgainAsksAgain) {
  StartWithBrowser();
  const uint32_t first = DialogId();
  ASSERT_NE(0u, first);
  Answer(first, "try_again");
  host_.RunTasks();
  ASSERT_EQ(1, reopens_);
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
  const std::vector<uint32_t> ids = PostedDialogIds(port_, UnavailableDialog());
  ASSERT_EQ(2u, ids.size());
  Answer(ids[1], "not_now");
  host_.RunTasks();
  EXPECT_EQ(1, reopens_);
  ReopenWindow();
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
}

// --- The mount's end during the run and the refused store ---

// Mac DataCoreSyncReport.swift:194-198 (`refused`) and :204-208
// (`runtimeEnded`) with "Mac" -> "device". The apostrophes
// are U+2019.
const char kRefusedTitle[] =
    "This account\xE2\x80\x99s data on this device can\xE2\x80\x99t be used by "
    "this version of Phi.";
const char kStoppedTitle[] =
    "This account\xE2\x80\x99s data on this device stopped responding.";

DialogSpec RefusedDialog() {
  DialogSpec dialog = UnavailableDialog();
  dialog.title = kRefusedTitle;
  return dialog;
}

// Linux-differs: the title only; Mac's body
// says the data is not shown, which is untrue on Linux, where it stays.
DialogSpec StoppedDialog() {
  DialogSpec dialog = UnavailableDialog();
  dialog.title = kStoppedTitle;
  dialog.body = "";
  return dialog;
}

class StoreEndedDialogTest : public OverlaySpacesTest {
 protected:
  StoreEndedDialogTest() {
    controller_.SetStoreReopener([this] { ++reopens_; });
  }
  // The source tells the controller of an end it did not ask for, as from
  // inside a call into the source.
  void End() {
    ASSERT_NE(nullptr, source_.observer);
    source_.observer->OnStoreEnded();
  }
  std::vector<uint32_t> Stopped() const {
    return PostedDialogIds(port_, StoppedDialog());
  }
  void Answer(ShellId shell, uint32_t id, const char* button) {
    controller_.OnOverlayMessage(shell,
                                 Msg("button", id, "button", button).c_str());
  }
  int reopens_ = 0;
};

// Mac AccountDataCore.swift:913-949: the store-problem alert on the window
// in front (`NSApp.mainWindow`), with Try Again (the default) and Not Now.
TEST_F(StoreEndedDialogTest, StoreEndedShowsTheStoppedDialogInTheActiveWindow) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  End();
  // Not from inside the source's call (space_host.h OnStoreEnded).
  EXPECT_TRUE(Stopped().empty());
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  host_.RunTasks();
  EXPECT_EQ(1u, Stopped().size());
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
  EXPECT_TRUE(PostedDialogIds(port_, UnavailableDialog()).empty());
}

// Mac :921 (`NSApp.windows.first` visible): no Phi window in front, any
// Phi window.
TEST_F(StoreEndedDialogTest, StoreEndedWithNoActiveWindowShowsItInAPhiWindow) {
  StartWithBrowser();
  controller_.OnShellDeactivated(shell_);
  End();
  host_.RunTasks();
  EXPECT_EQ(1u, Stopped().size());
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
}

// Linux-differs (no timer): no Phi window at all:
// held for the next Phi window shown and activated, instead of Mac's 2 s
// retries (:921-927).
TEST_F(StoreEndedDialogTest,
       StoreEndedWithoutAPhiWindowTheDialogWaitsForTheNextOne) {
  End();
  host_.RunTasks();
  EXPECT_TRUE(Stopped().empty());
  StartWithBrowser();
  EXPECT_EQ(1u, Stopped().size());
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
}

// The store was replaced (Try Again of another dialog, an account switch)
// before the posted task ran: the end of the old one says nothing.
TEST_F(StoreEndedDialogTest, StoreEndedOfAReplacedSourceShowsNothing) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  End();
  FakeSpaceSource next;
  next.spaces = {Space("default-space")};
  controller_.ReplaceStore(&next);
  host_.RunTasks();
  EXPECT_TRUE(Stopped().empty());
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  controller_.ReplaceStore(&source_);
}

// The same for an end held for want of a Phi window.
TEST_F(StoreEndedDialogTest, StoreEndedHeldForAReplacedSourceShowsNothing) {
  End();
  host_.RunTasks();
  FakeSpaceSource next;
  next.spaces = {Space("default-space")};
  controller_.ReplaceStore(&next);
  StartWithBrowser();
  EXPECT_TRUE(Stopped().empty());
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  controller_.ReplaceStore(&source_);
}

// The overlay refused the dialog (another dialog is open in the window):
// as a refused open-failure dialog, the next Phi window shown and
// activated shows it.
TEST_F(StoreEndedDialogTest, StoreEndedARefusedDialogWaitsForTheNextWindow) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  ASSERT_NE(0u, controller_.overlay().OpenDialog(shell_, OkDialog(), {}));
  End();
  host_.RunTasks();
  EXPECT_TRUE(Stopped().empty());
  host_.Destroy(shell_);
  controller_.OnShellClosed(shell_);
  controller_.OpenPhiWindow();
  shell_ = host_.shows.back();
  controller_.OnOverlayReady(shell_);
  EXPECT_EQ(1u, Stopped().size());
  EXPECT_TRUE(controller_.overlay().DialogOpen(shell_));
}

// Mac storeAlertShown (:928-932): once in a run, until Try Again.
TEST_F(StoreEndedDialogTest, StoreEndedASecondEndInTheRunShowsNoSecondDialog) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  End();
  host_.RunTasks();
  ASSERT_EQ(1u, Stopped().size());
  Answer(shell_, Stopped()[0], "not_now");
  host_.RunTasks();
  End();
  host_.RunTasks();
  EXPECT_EQ(1u, Stopped().size());
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
}

// One flag for every store problem (Mac :928-932): after the "couldn't be
// opened" dialog of this run, an end shows none.
TEST_F(StoreEndedDialogTest,
       StoreEndedAfterTheOpenFailureDialogShowsNoSecondOne) {
  source_.open_failure = StoreOpenFailure::kAccountDataUnavailable;
  StartWithBrowser();
  const std::vector<uint32_t> ids = PostedDialogIds(port_, UnavailableDialog());
  ASSERT_EQ(1u, ids.size());
  Answer(shell_, ids[0], "not_now");
  host_.RunTasks();
  source_.open_failure = StoreOpenFailure::kNone;
  End();
  host_.RunTasks();
  EXPECT_TRUE(Stopped().empty());
}

// Mac :945-947: Try Again opens the store again (the user's click, not
// Mac's automatic re-mount, which Linux leaves out); a new end of the store
// it opened is told again.
TEST_F(StoreEndedDialogTest, StoreEndedTryAgainAsksForTheAccountAgain) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  End();
  host_.RunTasks();
  ASSERT_EQ(1u, Stopped().size());
  Answer(shell_, Stopped()[0], "try_again");
  EXPECT_EQ(0, reopens_);  // Not inside the button's message.
  host_.RunTasks();
  EXPECT_EQ(1, reopens_);
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  End();
  host_.RunTasks();
  EXPECT_EQ(2u, Stopped().size());
}

// Mac :942-943: Not Now leaves the store as it is.
TEST_F(StoreEndedDialogTest, StoreEndedNotNowLeavesItAsItIs) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  End();
  host_.RunTasks();
  ASSERT_EQ(1u, Stopped().size());
  Answer(shell_, Stopped()[0], "not_now");
  host_.RunTasks();
  EXPECT_EQ(0, reopens_);
  EXPECT_FALSE(controller_.overlay().DialogOpen(shell_));
  const ShellId second = framework_.ChromiumBrowser(200);
  ASSERT_NE(second, 0);
  controller_.OnOverlayReady(second);
  EXPECT_FALSE(controller_.overlay().DialogOpen(second));
  EXPECT_EQ(1u, Stopped().size());
}

// Mac :574-584 (`refused`): the refused store's dialog has Mac's refused
// title and Mac's body (true there: only the built-in Space is shown).
TEST_F(StoreEndedDialogTest, StoreEndedARefusedStoreShowsMacsRefusedTitle) {
  source_.open_failure = StoreOpenFailure::kAccountDataRefused;
  StartWithBrowser();
  EXPECT_EQ(1u, PostedDialogIds(port_, RefusedDialog()).size());
  EXPECT_TRUE(PostedDialogIds(port_, UnavailableDialog()).empty());
  EXPECT_FALSE(PostedDialog(port_, Expected(kOtherTitle, kOtherBody)));
}

// The same for the refused store: a Try Again that is
// refused again asks again, with the title of what happened now.
TEST_F(StoreEndedDialogTest, StoreEndedATryAgainThatIsRefusedAgainAsksAgain) {
  source_.open_failure = StoreOpenFailure::kAccountDataRefused;
  StartWithBrowser();
  const std::vector<uint32_t> ids = PostedDialogIds(port_, RefusedDialog());
  ASSERT_EQ(1u, ids.size());
  Answer(shell_, ids[0], "try_again");
  host_.RunTasks();
  EXPECT_EQ(1, reopens_);
  EXPECT_EQ(2u, PostedDialogIds(port_, RefusedDialog()).size());
}

// --- The feedback give-up notice --------------------------------------------

// Windows strings-source.json:4118-4136, title and message joined (the
// notice has one text), the apostrophe U+2019; it stays until dismissed.
const char kGivenUp[] =
    "Your feedback couldn\xE2\x80\x99t be sent. Phi tried for a week without "
    "success. Please send it again.";

// A notice with `text` that stays `timeout_ms` (0: until dismissed) was
// posted to `shell`'s overlay, wherever it sits.
bool PostedNotice(const FakeOverlayPort& port,
                  ShellId shell,
                  const char* text,
                  int timeout_ms) {
  NoticeSpec notice;
  notice.text = text;
  notice.timeout_ms = timeout_ms;
  // Every member but the id and the position.
  base::DictValue made = OverlayMessage(MakeOverlayOpenNotice(1, notice, 0, 0));
  made.Remove("id");
  made.Remove("x");
  made.Remove("y");
  const std::string members = WrittenJson(base::Value(std::move(made)));
  for (const auto& post : port.posts) {
    base::DictValue sent = OverlayMessage(post.json);
    sent.Remove("id");
    sent.Remove("x");
    sent.Remove("y");
    if (post.shell == shell &&
        WrittenJson(base::Value(std::move(sent))) == members) {
      return true;
    }
  }
  return false;
}

// Windows phi_account_feedback.cc:24-50: over the Phi window in front.
TEST_F(OverlaySpacesTest, AGiveUpIsToldInTheActivePhiWindow) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  EXPECT_TRUE(controller_.ShowFeedbackGivenUpNotice());
  EXPECT_EQ(1u, controller_.overlay().NoticeCount(shell_));
  EXPECT_TRUE(PostedNotice(port_, shell_, kGivenUp, 0));
}

// With no Phi window active the notice is held
// and shown once, in the next Phi window shown and activated, where the
// local store's notice is.
TEST_F(OverlaySpacesTest, AGiveUpWithNoActiveWindowIsToldInTheNextOneOnce) {
  EXPECT_FALSE(controller_.ShowFeedbackGivenUpNotice());  // No window yet.
  EXPECT_FALSE(controller_.ShowFeedbackGivenUpNotice());  // Held once.
  StartWithBrowser();
  EXPECT_EQ(1u, controller_.overlay().NoticeCount(shell_));
  EXPECT_TRUE(PostedNotice(port_, shell_, kGivenUp, 0));
  const ShellId second = framework_.ChromiumBrowser(200);
  ASSERT_NE(second, 0);
  controller_.OnOverlayReady(second);
  EXPECT_EQ(0u, controller_.overlay().NoticeCount(second));
}

// A notice the overlay refused is not told: the uploader hears so (and
// logs that the notice waits) and it is held as with no active window.
TEST_F(OverlaySpacesTest, ARefusedNoticeIsNotTold) {
  StartWithBrowser();
  controller_.OnShellActivated(shell_);
  port_.show_result = false;
  EXPECT_FALSE(controller_.ShowFeedbackGivenUpNotice());
  EXPECT_EQ(0u, controller_.overlay().NoticeCount(shell_));
}

TEST_F(OverlaySpacesTest, AnInactiveWindowDoesNotTakeTheNotice) {
  StartWithBrowser();
  controller_.OnShellDeactivated(shell_);
  EXPECT_FALSE(controller_.ShowFeedbackGivenUpNotice());
  EXPECT_EQ(0u, controller_.overlay().NoticeCount(shell_));
}

// --- the host port ---------------------------------------------------------

TEST(HostOverlayPort, ForwardsEachCallToTheHostAndReturnsItsAnswer) {
  FakeShellHost host;
  HostOverlayPort port(&host);
  EXPECT_TRUE(port.Show(7, {1, 2, 30, 40}, {50, 30, 50, 70},
                        {{1, 2, 30, 40}, {100, 0, 5, 6}}, true));
  host.overlay_ready = false;
  EXPECT_FALSE(port.Show(7, {1, 2, 30, 40}, {}, {{1, 2, 30, 40}}, false));
  EXPECT_FALSE(port.Post(7, "{}"));
  host.overlay_ready = true;
  EXPECT_TRUE(port.Post(7, "{\"a\":1}"));
  port.Hide(7);
  // Each Show is ONE ShowOverlayWithRegions (rule 52): the rectangle, the
  // margin and the regions together; never ShowOverlay or SetOverlayMargin.
  ASSERT_EQ(host.regions_calls.size(), 2u);
  const auto& first = host.regions_calls[0];
  EXPECT_EQ(first.shell, 7);
  EXPECT_EQ(first.placement.rect.x, 1);
  EXPECT_EQ(first.placement.rect.y, 2);
  EXPECT_EQ(first.placement.rect.width, 30);
  EXPECT_EQ(first.placement.rect.height, 40);
  EXPECT_EQ(first.placement.margin_left, 50);
  EXPECT_EQ(first.placement.margin_top, 30);
  EXPECT_EQ(first.placement.margin_right, 50);
  EXPECT_EQ(first.placement.margin_bottom, 70);
  ASSERT_EQ(first.regions.size(), 2u);
  EXPECT_EQ(first.regions[1].x, 100);
  EXPECT_EQ(first.regions[1].width, 5);
  EXPECT_EQ(first.regions[1].height, 6);
  EXPECT_TRUE(first.focus);
  EXPECT_FALSE(host.regions_calls[1].focus);
  EXPECT_TRUE(host.overlay_margins.empty());
  EXPECT_EQ(host.overlay_log, (std::vector<std::string>{
                                  "post:7:{}", "post:7:{\"a\":1}", "hide:7"}));
}

// The strip's hover card: the shell page says when and what, the overlay
// draws it (Mac's card is a panel of its own, SpacesStripView.swift:
// 3104-3116), taking no pointer event and no keyboard.
TEST_F(OverlayWiringTest, TheStripsCardIsShownAndHiddenInTheOverlay) {
  Start();
  controller_.OnShellPageMessage(
      shell_, R"({"v":1,"type":"space_card","name":"Gamma","profile":"Work",)"
              R"("index":2,"accent":"#3aa4d5","dark":false,"x":70,"y":50})");
  EXPECT_TRUE(controller_.overlay().HasSpaceCard(shell_));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_TRUE(port_.shows.back().regions.empty());
  bool opened = false;
  for (const auto& post : port_.posts) {
    opened |= OverlayHas(post.json, R"({"kind":"space_card","name":"Gamma"})");
  }
  EXPECT_TRUE(opened);
  controller_.OnShellPageMessage(shell_, R"({"v":1,"type":"space_card_hide"})");
  EXPECT_FALSE(controller_.overlay().HasSpaceCard(shell_));
}

}  // namespace
}  // namespace phi_client
