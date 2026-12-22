// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/key_commands.h"
#include "client/linux_shell_controller.h"
#include "client/shortcut_table.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::kShellKeyAlt;
using phi_framework::kShellKeyCtrl;
using phi_framework::kShellKeyShift;
using phi_framework::ShellId;

constexpr uint32_t kC = kShellKeyCtrl;
constexpr uint32_t kS = kShellKeyShift;
constexpr uint32_t kA = kShellKeyAlt;

class KeyHandlingTest : public testing::Test {
 protected:
  KeyHandlingTest() : controller_(&host_, &NoResource, 10, 4) {
    controller_.SetCommandHost(&commands_);
  }

  // Tasks nobody ran would leak their context under the sanitizers.
  void TearDown() override { host_.RunTasks(); }

  ShellId Open() {
    controller_.OnProfileLoaded();
    return host_.shows.empty() ? 0 : host_.shows[0];
  }
  void NewBrowser(int64_t window) {
    ASSERT_NE(0, framework_.ChromiumBrowser(window));
  }
  // Shell 1 with instance 100 presented.
  ShellId OpenWithInstance() {
    ShellId shell = Open();
    NewBrowser(100);
    return shell;
  }

  // Both entry points; return `handled`.
  bool ShellKey(ShellId shell, int64_t window, int32_t vk, uint32_t mods) {
    bool handled = false;
    controller_.OnShellKey(shell, window, vk, mods, &handled);
    return handled;
  }
  bool PageKey(int64_t window, int32_t vk, uint32_t mods) {
    bool handled = false;
    controller_.OnPageKey(window, vk, (mods & kC) != 0, (mods & kS) != 0,
                          (mods & kA) != 0, &handled);
    return handled;
  }

  FakeShellHost host_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

// What each chord of the shortcut table that runs a command must do, by
// hand: key, modifiers, calls on window 100.
struct KeyRun {
  int32_t vk;
  uint32_t mods;
  const char* call;
};
constexpr KeyRun kRuns[] = {
    {'T', kC, "new_tab 100 ''"},      {'W', kC, "exec 100 34015"},
    {'T', kC | kS, "exec 100 34028"}, {'N', kC, "exec 100 34000"},
    {'R', kC, "reload 100"},          {0x74, 0, "reload 100"},
    {0x25, kA, "back 100"},           {0x27, kA, "forward 100"},
};

TEST_F(KeyHandlingTest, ReservedKeysAreDeclaredBeforeTheFirstShellExists) {
  size_t declared_at_create = 99;
  host_.on_create = [&] { declared_at_create = host_.reserved.size(); };
  controller_.OnProfileLoaded();
  controller_.OnProfileLoaded();
  EXPECT_EQ(ShortcutTable().ReservedChords().size(), declared_at_create);
  EXPECT_EQ(1, host_.reserved_calls);
  std::set<std::pair<int32_t, uint32_t>> got;
  for (const auto& chord : host_.reserved) {
    got.insert({chord.vk, chord.modifiers});
  }
  EXPECT_EQ(25u, got.size());  // With Ctrl+Alt+N.
  EXPECT_EQ(1u, got.count({'T', kC}));
  EXPECT_EQ(1u, got.count({'9', kC}));
  EXPECT_EQ(1u, got.count({0x22, kC}));       // Ctrl+PageDown
  EXPECT_EQ(1u, got.count({0x09, kC | kS}));  // Ctrl+Shift+Tab
  EXPECT_EQ(1u, got.count({0x21, kC | kA}));  // Ctrl+Alt+PageUp
  EXPECT_EQ(1u, got.count({0x22, kC | kA}));  // Ctrl+Alt+PageDown
  EXPECT_EQ(0u, got.count({'L', kC}));        // Page-first.
}

TEST_F(KeyHandlingTest, ShellKeysRunTheirCommandLaterOnThePresentedWindow) {
  ShellId shell = OpenWithInstance();
  for (const KeyRun& run : kRuns) {
    commands_.calls.clear();
    EXPECT_TRUE(ShellKey(shell, 100, run.vk, run.mods)) << run.call;
    EXPECT_TRUE(commands_.calls.empty()) << "ran inside the callback";
    host_.RunTasks();
    ASSERT_EQ(1u, commands_.calls.size()) << run.call;
    EXPECT_EQ(run.call, commands_.calls[0]);
  }
}

TEST_F(KeyHandlingTest, PageKeysRunTheirCommandLaterOnTheirWindow) {
  OpenWithInstance();
  NewBrowser(200);
  for (const KeyRun& run : kRuns) {
    commands_.calls.clear();
    EXPECT_TRUE(PageKey(200, run.vk, run.mods)) << run.call;
    EXPECT_TRUE(commands_.calls.empty()) << "ran inside the callback";
    host_.RunTasks();
    ASSERT_EQ(1u, commands_.calls.size()) << run.call;
    std::string want = run.call;
    want.replace(want.find("100"), 3, "200");
    EXPECT_EQ(want, commands_.calls[0]);
  }
}

TEST_F(KeyHandlingTest, CloseWindowRequestsTheShellCloseLikeTheCloseButton) {
  ShellId shell = OpenWithInstance();
  EXPECT_TRUE(ShellKey(shell, 100, 'W', kC | kS));
  EXPECT_TRUE(host_.close_requests.empty());
  host_.RunTasks();
  ASSERT_EQ(1u, host_.close_requests.size());
  EXPECT_EQ(shell, host_.close_requests[0]);
  EXPECT_TRUE(commands_.calls.empty());  // Not a Chromium command.
  EXPECT_EQ(0u, host_.closes.size());    // Not the forced close.
}

TEST_F(KeyHandlingTest, PageCloseWindowRequestsTheShellClose) {
  ShellId shell = OpenWithInstance();
  EXPECT_TRUE(PageKey(100, 'W', kC | kS));
  host_.RunTasks();
  ASSERT_EQ(1u, host_.close_requests.size());
  EXPECT_EQ(shell, host_.close_requests[0]);
}

// In placeholder mode Ctrl+W closes the
// whole window (Mac phi_app_controller_mac.mm:2727-2760).
TEST_F(KeyHandlingTest, CtrlWInPlaceholderModeClosesTheWindowNotTheTab) {
  ShellId shell = OpenWithInstance();
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_TRUE(ShellKey(shell, 100, 'W', kC));
  host_.RunTasks();
  ASSERT_EQ(1u, host_.close_requests.size());
  EXPECT_EQ(shell, host_.close_requests[0]);
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(KeyHandlingTest, PageCtrlWInPlaceholderModeClosesTheWindow) {
  OpenWithInstance();
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_TRUE(PageKey(100, 'W', kC));
  host_.RunTasks();
  EXPECT_EQ(1u, host_.close_requests.size());
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(KeyHandlingTest, CtrlWAfterPlaceholderModeEndedClosesTheTab) {
  ShellId shell = OpenWithInstance();
  controller_.OnPlaceholderModeChanged(100, true);
  controller_.OnPlaceholderModeChanged(100, false);
  EXPECT_TRUE(ShellKey(shell, 100, 'W', kC));
  host_.RunTasks();
  EXPECT_TRUE(host_.close_requests.empty());
  ASSERT_EQ(1u, commands_.calls.size());
  EXPECT_EQ("exec 100 34015", commands_.calls[0]);
}

// Ctrl+T in placeholder mode opens a tab (and so ends the
// mode, which the framework does by itself).
TEST_F(KeyHandlingTest, CtrlTInPlaceholderModeOpensATab) {
  ShellId shell = OpenWithInstance();
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_TRUE(ShellKey(shell, 100, 'T', kC));
  host_.RunTasks();
  ASSERT_EQ(1u, commands_.calls.size());
  EXPECT_EQ("new_tab 100 ''", commands_.calls[0]);
}

TEST_F(KeyHandlingTest, CtrlShiftWInPlaceholderModeClosesTheWindow) {
  ShellId shell = OpenWithInstance();
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_TRUE(ShellKey(shell, 100, 'W', kC | kS));
  host_.RunTasks();
  EXPECT_EQ(1u, host_.close_requests.size());
}

TEST_F(KeyHandlingTest, KeysWithoutAUiAreRecordedAndConsumedNothingElse) {
  ShellId shell = OpenWithInstance();
  const KeyRun recorded[] = {
      {'D', kC, nullptr},       {'1', kC, nullptr},
      {'9', kC, nullptr},       {0x25, kC | kA, nullptr},
      {0x27, kC | kA, nullptr}, {0x21, kC | kA, nullptr},
      {0x22, kC | kA, nullptr},
  };
  const Command want[] = {Command::kBookmarkTab, Command::kSelectSpace,
                          Command::kSelectSpace, Command::kPreviousSpace,
                          Command::kNextSpace,   Command::kPreviousSpace,
                          Command::kNextSpace};
  const int space[] = {0, 0, 8, 0, 0, 0, 0};
  size_t i = 0;
  for (const KeyRun& run : recorded) {
    EXPECT_TRUE(ShellKey(shell, 100, run.vk, run.mods));
    EXPECT_TRUE(PageKey(100, run.vk, run.mods));
    ASSERT_EQ(2 * (i + 1), controller_.recorded_commands().size());
    for (size_t k = 2 * i; k < 2 * i + 2; ++k) {
      const RecordedCommand& got = controller_.recorded_commands()[k];
      EXPECT_EQ(want[i], got.command);
      EXPECT_EQ(space[i], got.space_index);
      EXPECT_EQ(100, got.window_id);
    }
    ++i;
  }
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(host_.close_requests.empty());
}

TEST_F(KeyHandlingTest, UnknownChordsStayUnhandled) {
  ShellId shell = OpenWithInstance();
  const std::pair<int32_t, uint32_t> keys[] = {
      // Ctrl+S is Toggle Sidebar; Ctrl+Shift+S is not.
      {'W', kC | kA},  {'L', kC | kA},  {'A', 0},       {0x21, kC | kS},
      {0x22, kC | kS}, {0x09, kC | kA}, {'S', kC | kS}, {0x1B, 0},
  };
  for (const auto& key : keys) {
    EXPECT_FALSE(ShellKey(shell, 100, key.first, key.second));
    EXPECT_FALSE(PageKey(100, key.first, key.second));
  }
  EXPECT_TRUE(host_.tasks.empty());
  EXPECT_TRUE(controller_.recorded_commands().empty());
}

// The chord is taken (so Chromium's accelerator does not run) and
// nothing happens.
TEST_F(KeyHandlingTest, InertChordsAreConsumedAndDoNothing) {
  ShellId shell = OpenWithInstance();
  EXPECT_TRUE(ShellKey(shell, 100, 'O', kC | kS));
  EXPECT_TRUE(PageKey(100, 'O', kC | kS));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(controller_.recorded_commands().empty());
}

TEST_F(KeyHandlingTest, PageKeyFromAForeignWindowIsNotOurs) {
  OpenWithInstance();
  EXPECT_FALSE(PageKey(999, 'T', kC));
  EXPECT_FALSE(PageKey(0, 'T', kC));
  EXPECT_FALSE(PageKey(999, 'L', kC));
  EXPECT_TRUE(host_.tasks.empty());
  EXPECT_TRUE(controller_.recorded_commands().empty());
}

TEST_F(KeyHandlingTest, ShellKeyOfAnotherShellOrForeignWindowIsNotOurs) {
  ShellId shell = OpenWithInstance();
  EXPECT_FALSE(ShellKey(shell + 5, 100, 'T', kC));
  EXPECT_FALSE(ShellKey(0, 100, 'T', kC));
  EXPECT_FALSE(ShellKey(shell, 999, 'T', kC));
  EXPECT_TRUE(host_.tasks.empty());
}

TEST_F(KeyHandlingTest, ShellKeyWithNoPresentedInstanceUsesWindowZero) {
  ShellId shell = Open();
  // Nothing to act on: consumed, no call.
  EXPECT_TRUE(ShellKey(shell, 0, 'T', kC));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  // Closing the window still works: it is the shell's.
  EXPECT_TRUE(ShellKey(shell, 0, 'W', kC | kS));
  EXPECT_TRUE(ShellKey(shell, 0, 'W', kC));
  host_.RunTasks();
  EXPECT_EQ(2u, host_.close_requests.size());
}

// Quit is "close every window" (the shell's user close), not Chromium's
// IDC_EXIT: that closes the Browsers but the shell keeps the process alive
// (seen on the real binary).
// The chord first asks; the chord again confirms.
TEST_F(KeyHandlingTest, QuitIsTheFrameworksQuitFromAnyWindowOrNone) {
  ShellId shell = OpenWithInstance();
  EXPECT_TRUE(ShellKey(shell, 100, 'Q', kC));
  host_.RunTasks();
  EXPECT_TRUE(ShellKey(shell, 100, 'Q', kC));
  EXPECT_EQ(0, host_.quit_requests);  // From a later task.
  host_.RunTasks();
  EXPECT_EQ(1, host_.quit_requests);
  EXPECT_TRUE(host_.close_requests.empty());  // The framework closes them.
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(ShellKey(shell, 0, 'Q', kC));
  host_.RunTasks();
  EXPECT_TRUE(ShellKey(shell, 0, 'Q', kC));
  host_.RunTasks();
  EXPECT_EQ(2, host_.quit_requests);
}

TEST_F(KeyHandlingTest, TheWindowMayCloseBeforeTheTaskRuns) {
  ShellId shell = OpenWithInstance();
  EXPECT_TRUE(ShellKey(shell, 100, 'T', kC));
  host_.KillWindow(100);
  controller_.OnBrowserWindowClosing(100);
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
}

TEST_F(KeyHandlingTest, TheShellMayCloseBeforeTheTaskRuns) {
  ShellId shell = OpenWithInstance();
  EXPECT_TRUE(ShellKey(shell, 100, 'W', kC | kS));
  host_.Destroy(shell);
  controller_.OnShellClosed(shell);
  host_.RunTasks();
  EXPECT_EQ(0, host_.dead_id_calls);
  EXPECT_TRUE(host_.close_requests.empty());
}

TEST_F(KeyHandlingTest, AfterTheShellClosedPageKeysAreNotOurs) {
  ShellId shell = OpenWithInstance();
  host_.Destroy(shell);
  controller_.OnShellClosed(shell);
  EXPECT_FALSE(PageKey(100, 'T', kC));
  EXPECT_FALSE(ShellKey(shell, 100, 'T', kC));
}

TEST_F(KeyHandlingTest, WithoutACommandHostAChordIsStillConsumedHarmlessly) {
  LinuxShellController bare(&host_, &NoResource, 10, 4);
  bare.OnProfileLoaded();
  bool handled = false;
  bare.OnShellKey(host_.shows.back(), 0, 'T', kC, &handled);
  EXPECT_TRUE(handled);
  host_.RunTasks();
}

TEST_F(KeyHandlingTest, TheRecordedListIsBounded) {
  ShellId shell = OpenWithInstance();
  for (size_t i = 0; i < kMaxRecorded + 10; ++i) {
    ShellKey(shell, 100, 'D', kC);
  }
  EXPECT_EQ(kMaxRecorded, controller_.recorded_commands().size());
}

// --- Ctrl+L: the page focuses its address bar ------------------------------

constexpr char kFocusMessage[] = R"({"v":1,"type":"focus_address_bar"})";

TEST_F(KeyHandlingTest, CtrlLPostsFocusAddressBarToThePageLater) {
  ShellId shell = OpenWithInstance();
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'L', kC));
  EXPECT_TRUE(host_.posts.empty()) << "posted inside the callback";
  host_.RunTasks();
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(shell, host_.posts[0].shell);
  EXPECT_TRUE(JsonEq(kFocusMessage, host_.posts[0].json));
  EXPECT_TRUE(commands_.calls.empty());  // Not a Chromium command.
  EXPECT_TRUE(controller_.recorded_commands().empty());
}

TEST_F(KeyHandlingTest, CtrlLGivesTheShellPageTheKeyboardBeforeTellingIt) {
  ShellId shell = OpenWithInstance();
  host_.focus_log.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'L', kC));
  host_.RunTasks();
  // Header rule 24; the page's address field is then focused in a document
  // that has the keyboard.
  EXPECT_EQ((std::vector<std::string>{"shell-page", "post"}), host_.focus_log);
}

TEST_F(KeyHandlingTest,
       FocusContentGivesTheKeyboardBackToThePresentedInstance) {
  ShellId shell = OpenWithInstance();
  host_.focus_log.clear();
  controller_.OnShellPageMessage(shell, R"({"v":1,"type":"focus_content"})");
  EXPECT_EQ((std::vector<std::string>{"instance"}), host_.focus_log);
}

TEST_F(KeyHandlingTest, FocusContentWithNothingPresentedDoesNothing) {
  ShellId shell = Open();
  host_.focus_log.clear();
  controller_.OnShellPageMessage(shell, R"({"v":1,"type":"focus_content"})");
  EXPECT_TRUE(host_.focus_log.empty());
}

TEST_F(KeyHandlingTest, PageCtrlLPostsFocusAddressBarToo) {
  ShellId shell = OpenWithInstance();
  host_.posts.clear();
  EXPECT_TRUE(PageKey(100, 'L', kC));
  host_.RunTasks();
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(shell, host_.posts[0].shell);
  EXPECT_TRUE(JsonEq(kFocusMessage, host_.posts[0].json));
}

TEST_F(KeyHandlingTest, EachCtrlLPostsOneMessage) {
  ShellId shell = OpenWithInstance();
  host_.posts.clear();
  ShellKey(shell, 100, 'L', kC);
  ShellKey(shell, 100, 'L', kC);
  host_.RunTasks();
  EXPECT_EQ(2u, host_.posts.size());
}

TEST_F(KeyHandlingTest, CtrlLInPlaceholderModeStillFocusesTheAddressBar) {
  ShellId shell = OpenWithInstance();
  controller_.OnPlaceholderModeChanged(100, true);
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'L', kC));
  host_.RunTasks();
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kFocusMessage, host_.posts[0].json));
}

TEST_F(KeyHandlingTest, CtrlLFromAnInstanceThatIsNotPresentedPostsNothing) {
  OpenWithInstance();
  NewBrowser(200);  // The first stays presented.
  host_.posts.clear();
  EXPECT_TRUE(PageKey(200, 'L', kC));
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(KeyHandlingTest, CtrlLWithNothingPresentedPostsNothing) {
  ShellId shell = Open();
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 0, 'L', kC));
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(KeyHandlingTest, CtrlLAfterTheWindowOrShellClosedPostsNothing) {
  ShellId shell = OpenWithInstance();
  host_.posts.clear();
  ShellKey(shell, 100, 'L', kC);
  controller_.OnBrowserWindowClosing(100);
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());

  NewBrowser(101);
  host_.posts.clear();
  ShellKey(shell, 101, 'L', kC);
  controller_.OnShellClosed(shell);
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());
}

TEST_F(KeyHandlingTest, CtrlLWhilePageIsNotReadyIsDroppedHarmlessly) {
  ShellId shell = OpenWithInstance();
  host_.page_ready = false;
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'L', kC));
  host_.RunTasks();  // The host drops the post; nothing is retried.
  EXPECT_TRUE(host_.posts.empty());
}

// Rows of Chromium's Linux table (accelerator_table.cc :60, :114, :153,
// :76, :63) as the shell interface exports them (rule 67).
constexpr char kChromiumRows[] =
    R"([{"command":34015,"vk":87,"ctrl":true,"shift":false,"alt":false,)"
    R"("reserved":true},)"
    R"({"command":34015,"vk":115,"ctrl":true,"shift":false,"alt":false,)"
    R"("reserved":true},)"
    R"({"command":40010,"vk":72,"ctrl":true,"shift":false,"alt":false,)"
    R"("reserved":false},)"
    R"({"command":35004,"vk":83,"ctrl":true,"shift":false,"alt":false,)"
    R"("reserved":false},)"
    R"({"command":37000,"vk":70,"ctrl":true,"shift":false,"alt":false,)"
    R"("reserved":false}])";

ShortcutOverride CustomKey(int32_t vk, uint32_t mods) {
  return {ShortcutOverride::Kind::kCustom, {vk, mods}};
}

std::set<std::pair<int32_t, uint32_t>> DeclaredBy(const FakeShellHost& host) {
  std::set<std::pair<int32_t, uint32_t>> got;
  for (const auto& chord : host.reserved) {
    got.insert({chord.vk, chord.modifiers});
  }
  return got;
}

// The whole set is sent again when the table changes; Chromium's
// table is read once.
TEST_F(KeyHandlingTest, AnOverrideDeclaresTheReservedKeysAgain) {
  host_.chromium_accelerators = kChromiumRows;
  OpenWithInstance();
  ASSERT_EQ(1, host_.reserved_calls);
  EXPECT_EQ(25u, DeclaredBy(host_).size());
  controller_.SetShortcutOverrides(
      {{kCommandIdCloseTab, CustomKey('W', kC | kA)}});
  EXPECT_EQ(2, host_.reserved_calls);
  auto got = DeclaredBy(host_);
  EXPECT_EQ(27u, got.size());
  EXPECT_EQ(1u, got.count({'W', kC}));       // Dead.
  EXPECT_EQ(1u, got.count({0x73, kC}));      // Ctrl+F4, dead.
  EXPECT_EQ(1u, got.count({'W', kC | kA}));  // Close Tab's new key.
  controller_.SetShortcutOverrides({});
  EXPECT_EQ(3, host_.reserved_calls);
  got = DeclaredBy(host_);
  EXPECT_EQ(25u, got.size());
  EXPECT_EQ(0u, got.count({0x73, kC}));
  EXPECT_EQ(1, host_.accelerator_reads);
}

// The extra shortcuts are in every declaration, the ones sent again too
// (each call replaces the whole set).
TEST_F(KeyHandlingTest, TheExtraShortcutsAreDeclaredAgainWithTheTable) {
  class Extra final : public LinuxShellController::ExtraShortcuts {
   public:
    std::vector<phi_framework::PhiShellChord> Chords() override {
      return {{'K', kC | kA}};
    }
    void OnChord(ShellId, int32_t, uint32_t) override {}
  } extra;
  controller_.SetExtraShortcuts(&extra);
  OpenWithInstance();
  EXPECT_EQ(1u, DeclaredBy(host_).count({'K', kC | kA}));
  controller_.SetShortcutOverrides(
      {{kCommandIdCloseTab, CustomKey('W', kC | kA)}});
  ASSERT_EQ(2, host_.reserved_calls);
  EXPECT_EQ(1u, DeclaredBy(host_).count({'K', kC | kA}));
  EXPECT_EQ(1u, DeclaredBy(host_).count({'W', kC | kA}));
  controller_.SetExtraShortcuts(nullptr);
}

// Before the profile loads nothing is declared; the first declaration
// holds the overrides.
TEST_F(KeyHandlingTest, AnEarlyOverrideIsInTheFirstDeclaration) {
  host_.chromium_accelerators = kChromiumRows;
  controller_.SetShortcutOverrides(
      {{kCommandIdCloseTab, CustomKey('W', kC | kA)}});
  EXPECT_EQ(0, host_.reserved_calls);
  Open();
  EXPECT_EQ(1, host_.reserved_calls);
  EXPECT_EQ(1u, DeclaredBy(host_).count({0x73, kC}));
}

// A dead key is taken and runs nothing; the new key runs.
TEST_F(KeyHandlingTest, ADeadKeyIsTakenAndRunsNothing) {
  host_.chromium_accelerators = kChromiumRows;
  const ShellId shell = OpenWithInstance();
  controller_.SetShortcutOverrides(
      {{kCommandIdCloseTab, CustomKey('W', kC | kA)}});
  EXPECT_TRUE(ShellKey(shell, 100, 'W', kC));
  EXPECT_TRUE(ShellKey(shell, 100, 0x73, kC));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(ShellKey(shell, 100, 'W', kC | kA));
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"exec 100 34015"}, commands_.calls);
}

// An old key the page left is taken when Chromium binds the moved
// command to it (no History tab), and left to Chromium otherwise (Save
// Page on Ctrl+S).
TEST_F(KeyHandlingTest, AnOldPageFirstKeyIsTakenOnlyForTheMovedCommand) {
  host_.chromium_accelerators = kChromiumRows;
  OpenWithInstance();
  controller_.SetShortcutOverrides(
      {{kCommandIdShowHistory, CustomKey('H', kC | kA)},
       {kCommandIdToggleSidebar, CustomKey('S', kC | kA)}});
  EXPECT_EQ(0u, DeclaredBy(host_).count({'H', kC}));
  EXPECT_TRUE(PageKey(100, 'H', kC));
  EXPECT_FALSE(PageKey(100, 'S', kC));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
}

// In placeholder mode a Chromium page command given a key runs nothing, as
// Mac disables its tab commands there (AppController+Menu.swift:3580-3612);
// another Chromium command is Chromium's to allow.
TEST_F(KeyHandlingTest, AChromiumPageCommandRunsNothingInPlaceholderMode) {
  host_.chromium_accelerators = kChromiumRows;
  const ShellId shell = OpenWithInstance();
  controller_.SetShortcutOverrides(
      {{37000, CustomKey('F', kC | kS)}, {40011, CustomKey('B', kC | kA)}});
  controller_.OnPlaceholderModeChanged(100, true);
  EXPECT_TRUE(ShellKey(shell, 100, 'F', kC | kS));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
  EXPECT_TRUE(ShellKey(shell, 100, 'B', kC | kA));
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"exec 100 40011"}, commands_.calls);
}

// A Chromium command on a key of its own runs on the presented
// instance, from the page and from the sidebar; its old key runs nothing.
TEST_F(KeyHandlingTest, AChromiumCommandRunsOnItsNewKey) {
  host_.chromium_accelerators = kChromiumRows;
  const ShellId shell = OpenWithInstance();
  controller_.SetShortcutOverrides({{37000, CustomKey('F', kC | kS)}});
  EXPECT_TRUE(PageKey(100, 'F', kC | kS));
  EXPECT_TRUE(commands_.calls.empty()) << "ran inside the callback";
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"exec 100 37000"}, commands_.calls);
  commands_.calls.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'F', kC | kS));
  host_.RunTasks();
  EXPECT_EQ(std::vector<std::string>{"exec 100 37000"}, commands_.calls);
  commands_.calls.clear();
  EXPECT_TRUE(PageKey(100, 'F', kC));
  host_.RunTasks();
  EXPECT_TRUE(commands_.calls.empty());
}

// --- Copy URL: a key given to the row posts the address to the page ----------

constexpr char kCopyUrlMessage[] =
    R"({"v":1,"type":"copy_url","text":"https://one.test/a"})";

// The window's page now at `url` (the framework's window change).
void ShowAddress(LinuxShellController& controller,
                 int64_t window,
                 const char* url) {
  TabsSnapshot snapshot;
  TabItem tab;
  tab.id = 7;
  tab.url = url;
  tab.active = true;
  snapshot.items = {tab};
  snapshot.nav.url = url;
  snapshot.nav.copy_url = url;
  ViewOf view(window, snapshot);
  controller.OnWindowChanged(view.view,
                             phi_framework::WindowChangeReason::kNavigation);
}

// Mac CommandDispatcher.swift:306-310 (PHI_COPY_URL) copies the page command
// target's address; here the shell page writes it, so the key posts it.
TEST_F(KeyHandlingTest, CopyUrlKeyPostsTheActiveTabsAddressToTheShellPage) {
  controller_.SetTabBackend(&tabs_);
  const ShellId shell = OpenWithInstance();
  controller_.SetShortcutOverrides(
      {{kCommandIdCopyUrl, CustomKey('Y', kC | kA)}});
  ShowAddress(controller_, 100, "https://one.test/a");
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'Y', kC | kA));
  EXPECT_TRUE(host_.posts.empty()) << "posted inside the callback";
  host_.RunTasks();
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_EQ(shell, host_.posts[0].shell);
  EXPECT_TRUE(JsonEq(kCopyUrlMessage, host_.posts[0].json));
  EXPECT_TRUE(commands_.calls.empty());  // Not a Chromium command.
  // From the page the keyboard was in, too.
  host_.posts.clear();
  EXPECT_TRUE(PageKey(100, 'Y', kC | kA));
  host_.RunTasks();
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(kCopyUrlMessage, host_.posts[0].json));
}

// A Chromium page is copied under Phi's own scheme, as Copy Link does.
TEST_F(KeyHandlingTest, CopyUrlKeyPostsAChromiumPageAsPhi) {
  controller_.SetTabBackend(&tabs_);
  const ShellId shell = OpenWithInstance();
  controller_.SetShortcutOverrides(
      {{kCommandIdCopyUrl, CustomKey('Y', kC | kA)}});
  ShowAddress(controller_, 100, "chrome://version/");
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'Y', kC | kA));
  host_.RunTasks();
  ASSERT_EQ(1u, host_.posts.size());
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"copy_url","text":"phi://version/"})",
                     host_.posts[0].json));
}

// The chord stays taken in every case (Mac CommandDispatcher.swift:444-459).
TEST_F(KeyHandlingTest, CopyUrlKeyPostsNothingWithoutAnAddress) {
  controller_.SetTabBackend(&tabs_);
  const ShellId shell = OpenWithInstance();
  controller_.SetShortcutOverrides(
      {{kCommandIdCopyUrl, CustomKey('Y', kC | kA)}});
  // No page yet: an empty address.
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'Y', kC | kA));
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());
  // Placeholder mode: no tab to copy from.
  ShowAddress(controller_, 100, "https://one.test/a");
  controller_.OnPlaceholderModeChanged(100, true);
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 100, 'Y', kC | kA));
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());
  // A window without an instance.
  controller_.OnBrowserWindowClosing(100);
  host_.posts.clear();
  EXPECT_TRUE(ShellKey(shell, 0, 'Y', kC | kA));
  host_.RunTasks();
  EXPECT_TRUE(host_.posts.empty());
}

}  // namespace
}  // namespace phi_client
