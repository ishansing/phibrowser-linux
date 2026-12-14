// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Session restore: the user's close of a whole Phi window is announced to the
// framework (Mac SpaceManager.swift:11383-11397 shellRequestedClose,
// :4657-4674 sendWindowCloseRecord), and Undo Close brings every member of
// that close back into ONE Phi window (Mac SpaceManager.swift:4590-4607
// slotForTabRestoredWindow, PhiChromiumCoordinator.swift:2879-2915). The
// cases are those of Mac's WindowCloseUndoRoutingTests.swift:143-217,
// 285-320.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/session_restore/restore_record.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr int32_t kVkDigit1 = 0x31;
constexpr int32_t kVkW = 0x57;

class UndoCloseTest : public testing::Test {
 protected:
  UndoCloseTest() : controller_(&host_, &NoResource, 10, 7) {
    source_.spaces = {Space("default-space"), Space("s2"), Space("s3"),
                      Space("w1", "Profile 1")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The user presses Ctrl(+Shift)+`vk` with the keyboard in `window`'s page.
  void Key(int64_t window, int32_t vk, bool shift = false) {
    bool handled = false;
    controller_.OnPageKey(window, vk, /*ctrl=*/true, shift, /*alt=*/false,
                          &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  // Window A (Browser 100 on default-space) and window B: Ctrl+N (300 on
  // default-space), then s2 (400) and s3 (500) visited, B showing s3.
  void TwoWindows() {
    controller_.OnProfileLoaded();
    a_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    b_ = framework_.ChromiumBrowser(300);
    Key(300, kVkDigit1 + 1);
    framework_.RequestedBrowser(400, instances_.next_token - 1);
    Key(400, kVkDigit1 + 2);
    framework_.RequestedBrowser(500, instances_.next_token - 1);
    host_.RunTasks();
  }
  // Window A only: Browser 100 on default-space.
  void OneWindow() {
    controller_.OnProfileLoaded();
    a_ = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
  }
  // The window the last PresentInstance in `shell` named.
  int64_t PresentedIn(ShellId shell) {
    for (size_t i = host_.presents.size(); i-- > 0;) {
      if (host_.presents[i].shell == shell) {
        return host_.presents[i].window;
      }
    }
    return 0;
  }
  bool WasPresented(int64_t window) {
    return std::any_of(host_.presents.begin(), host_.presents.end(),
                       [window](const FakeShellHost::Present& p) {
                         return p.window == window;
                       });
  }
  std::string BoundSpace(int64_t window) {
    for (const auto& [id, space] : instances_.bound) {
      if (id == window) {
        return space;
      }
    }
    return "<none>";
  }
  // The "current" member of the last spaces slice posted to `shell`, once
  // its page is ready (which sends the whole state).
  std::string CurrentPostedTo(ShellId shell) {
    controller_.OnShellPageReady(shell);
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const FakeShellHost::Post& post = host_.posts[i];
      size_t at = post.json.find("\"current\":\"");
      if (post.shell == shell &&
          post.json.find("\"spaces\"") != std::string::npos &&
          at != std::string::npos) {
        at += 11;
        return post.json.substr(at, post.json.find('"', at) - at);
      }
    }
    return "<none>";
  }
  static std::vector<int64_t> Sorted(std::vector<int64_t> ids) {
    std::sort(ids.begin(), ids.end());
    return ids;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId a_ = 0;
  ShellId b_ = 0;
};

// Mac WindowCloseUndoRoutingTests.swift:285-301.
TEST_F(UndoCloseTest, TheCloseIsAnnouncedBeforeTheCloseRequest) {
  TwoWindows();
  ASSERT_NE(b_, 0);
  ASSERT_NE(b_, a_);
  size_t requests_at_announce = 99;
  instances_.on_window_close = [&] {
    requests_at_announce = host_.close_requests.size();
  };
  Key(500, kVkW, /*shift=*/true);  // Ctrl+Shift+W in B.
  ASSERT_EQ(instances_.window_closes.size(), 1u);
  const FakeInstanceHost::WindowClose& close = instances_.window_closes[0];
  EXPECT_FALSE(close.close_id.empty());
  EXPECT_EQ(Sorted(close.members), (std::vector<int64_t>{300, 400, 500}));
  EXPECT_EQ(close.front, 500);
  EXPECT_EQ(requests_at_announce, 0u);
  ASSERT_EQ(host_.close_requests.size(), 1u);
  EXPECT_EQ(host_.close_requests[0], b_);
}

// The window manager's close (the frame's button, Alt+F4) announces the same.
TEST_F(UndoCloseTest, TheFrameCloseButtonAnnouncesTheCloseToo) {
  TwoWindows();
  controller_.OnShellCloseRequested(b_);
  ASSERT_EQ(instances_.window_closes.size(), 1u);
  EXPECT_EQ(Sorted(instances_.window_closes[0].members),
            (std::vector<int64_t>{300, 400, 500}));
  EXPECT_EQ(instances_.window_closes[0].front, 500);
  // A second request while the close is pending announces nothing more (Mac
  // SpaceManager.swift:11385, isCascadingSlotClose).
  controller_.OnShellCloseRequested(b_);
  Key(500, kVkW, /*shift=*/true);
  EXPECT_EQ(instances_.window_closes.size(), 1u);
}

// Closing the last Phi window is the quit; Mac's quit sends no
// close record (SpaceManager.swift:4699-4716).
TEST_F(UndoCloseTest, TheLastWindowAnnouncesNoClose) {
  controller_.OnProfileLoaded();
  framework_.ChromiumBrowser(100);
  Key(100, kVkDigit1 + 1);
  framework_.RequestedBrowser(200, instances_.next_token - 1);
  Key(200, kVkW, /*shift=*/true);
  EXPECT_TRUE(instances_.window_closes.empty());
  EXPECT_EQ(host_.close_requests.size(), 1u);
}

// Mac WindowCloseUndoRoutingTests.swift:303-319, recoverFromVetoedCascade
// (SpaceManager.swift:13400-13408).
TEST_F(UndoCloseTest, AVetoTakesTheRecordBackForTheInstancesThatStayed) {
  TwoWindows();
  Key(500, kVkW, /*shift=*/true);
  ASSERT_EQ(instances_.window_closes.size(), 1u);
  // s2's Browser closed; a page of the others said "stay" (rule 19).
  controller_.OnBrowserWindowClosing(400);
  host_.KillWindow(400);
  controller_.OnShellCloseCancelled(b_);
  ASSERT_EQ(instances_.window_closes.size(), 2u);
  const FakeInstanceHost::WindowClose& back = instances_.window_closes[1];
  EXPECT_EQ(back.close_id, "");
  EXPECT_EQ(Sorted(back.members), (std::vector<int64_t>{300, 500}));
  EXPECT_EQ(back.front, 0);
  // A later close of the window is a close of its own: announced again.
  Key(500, kVkW, /*shift=*/true);
  ASSERT_EQ(instances_.window_closes.size(), 3u);
  EXPECT_FALSE(instances_.window_closes[2].close_id.empty());
  EXPECT_NE(instances_.window_closes[2].close_id,
            instances_.window_closes[0].close_id);
}

// Mac WindowCloseUndoRoutingTests.swift:143-150 and 184-197: the members of
// one close share the window the first (the front one) opened on its Space;
// the front one is shown, the others are Space instances not shown.
TEST_F(UndoCloseTest, ThreeMembersOfOneCloseComeBackAsOneWindow) {
  OneWindow();
  const int creates = host_.create_calls;
  const ShellId front = framework_.UndoCloseMember(600, "s3", "C1", true);
  const ShellId second = framework_.UndoCloseMember(700, "s2", "C1", false);
  const ShellId third =
      framework_.UndoCloseMember(800, "default-space", "C1", false);
  controller_.OnWindowCloseSetSettled("C1");
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates + 1);
  ASSERT_NE(front, 0);
  EXPECT_NE(front, a_);
  EXPECT_EQ(second, front);
  EXPECT_EQ(third, front);
  EXPECT_EQ(PresentedIn(front), 600);
  EXPECT_FALSE(WasPresented(700));
  EXPECT_FALSE(WasPresented(800));
  EXPECT_EQ(BoundSpace(600), "s3");
  EXPECT_EQ(BoundSpace(700), "s2");
  EXPECT_EQ(BoundSpace(800), "default-space");
  EXPECT_EQ(CurrentPostedTo(front), "s3");
}

// Mac WindowCloseUndoRoutingTests.swift:152-157.
TEST_F(UndoCloseTest, AnotherCloseIdGetsAnotherWindow) {
  OneWindow();
  const ShellId first = framework_.UndoCloseMember(600, "s3", "C1", true);
  const ShellId other = framework_.UndoCloseMember(700, "s2", "C2", true);
  ASSERT_NE(first, 0);
  ASSERT_NE(other, 0);
  EXPECT_NE(first, other);
  EXPECT_EQ(PresentedIn(other), 700);
}

// Mac WindowCloseUndoRoutingTests.swift:159-165.
TEST_F(UndoCloseTest, AfterSettledTheSameIdOpensANewWindow) {
  OneWindow();
  const ShellId before = framework_.UndoCloseMember(600, "s3", "C1", true);
  controller_.OnWindowCloseSetSettled("C1");
  const ShellId after = framework_.UndoCloseMember(700, "s2", "C1", false);
  ASSERT_NE(after, 0);
  EXPECT_NE(before, after);
  EXPECT_EQ(PresentedIn(after), 700);
}

// Mac WindowCloseUndoRoutingTests.swift:167-174.
TEST_F(UndoCloseTest, AWindowThatIsGoneIsNotJoined) {
  OneWindow();
  const ShellId gone = framework_.UndoCloseMember(600, "s3", "C1", true);
  controller_.OnShellCloseRequested(gone);
  controller_.OnBrowserWindowClosing(600);
  host_.KillWindow(600);
  host_.Destroy(gone);
  controller_.OnShellClosed(gone);
  const ShellId late = framework_.UndoCloseMember(700, "s2", "C1", false);
  ASSERT_NE(late, 0);
  EXPECT_NE(late, gone);
  EXPECT_EQ(PresentedIn(late), 700);
}

// A window that is being closed is not joined either.
TEST_F(UndoCloseTest, AWindowBeingClosedIsNotJoined) {
  OneWindow();
  const ShellId closing = framework_.UndoCloseMember(600, "s3", "C1", true);
  controller_.OnShellCloseRequested(closing);
  const ShellId late = framework_.UndoCloseMember(700, "s2", "C1", false);
  ASSERT_NE(late, 0);
  EXPECT_NE(late, closing);
}

// Mac WindowCloseUndoRoutingTests.swift:176-182: as before this slice.
TEST_F(UndoCloseTest, WithoutACloseIdEachBrowserGetsItsOwnWindow) {
  OneWindow();
  const ShellId first = framework_.TabRestoredBrowser(600, "s3");
  const ShellId other = framework_.TabRestoredBrowser(700, "s2");
  ASSERT_NE(first, 0);
  EXPECT_NE(first, other);
  EXPECT_EQ(PresentedIn(other), 700);
  EXPECT_EQ(CurrentPostedTo(other), "s2");
}

// Mac WindowCloseUndoRoutingTests.swift:184-197: Chromium shows every
// window it restores; a sibling's show is not the user switching to it.
TEST_F(UndoCloseTest, ASiblingsShowDoesNotSwitchTheWindow) {
  OneWindow();
  const ShellId front = framework_.UndoCloseMember(600, "s3", "C1", true);
  framework_.UndoCloseMember(700, "s2", "C1", false);
  controller_.OnWindowCloseSetSettled("C1");
  host_.RunTasks();  // The creations are over.
  bool handled = false;
  controller_.OnHostedWindowShow(700, /*activate=*/true, &handled);
  host_.RunTasks();
  EXPECT_EQ(PresentedIn(front), 600);
  EXPECT_FALSE(WasPresented(700));
  EXPECT_EQ(CurrentPostedTo(front), "s3");
}

// Mac WindowCloseUndoRoutingTests.swift:199-217.
TEST_F(UndoCloseTest, AMemberOfAnotherProfileJoinsTheWindowTheFrontOpened) {
  OneWindow();
  const ShellId front = framework_.UndoCloseMember(600, "s3", "C1", true);
  const ShellId other =
      framework_.UndoCloseMember(700, "w1", "C1", false, "Profile 1");
  EXPECT_EQ(other, front);
  EXPECT_EQ(BoundSpace(700), "w1");
  EXPECT_FALSE(WasPresented(700));
  EXPECT_EQ(PresentedIn(front), 600);
}

// Shell header rule 28: a parked window the close takes along comes back
// with its previous id as `restored_from` and the close id; the close id
// decides.
TEST_F(UndoCloseTest, AMemberWithRestoredFromIsRoutedByItsCloseId) {
  OneWindow();
  const ShellId front = framework_.UndoCloseMember(600, "s3", "C1", true);
  const ShellId ghost = framework_.Create({.window = 700,
                                           .restored_space = "s2",
                                           .restored_from = 55,
                                           .restored_closed_window = 55,
                                           .close_id = "C1"});
  EXPECT_EQ(ghost, front);
  EXPECT_EQ(BoundSpace(700), "s2");
  EXPECT_FALSE(WasPresented(700));
}

// Mac (WindowCloseUndoRoutingTests.swift:219-222 and
// PhiChromiumCoordinator.swift:2878-2888): a member whose Space was deleted
// gets no window and no Space instance; it is held hidden, then marked to
// record nothing and closed from a task. The rest come back as one window.
TEST_F(UndoCloseTest, AMemberOnADeletedSpaceIsClosedOnArrival) {
  OneWindow();
  const int creates = host_.create_calls;
  const ShellId front = framework_.UndoCloseMember(600, "s3", "C1", true);
  const ShellId lost = framework_.UndoCloseMember(700, "deleted", "C1", false);
  const ShellId third = framework_.UndoCloseMember(800, "s2", "C1", false);
  controller_.OnWindowCloseSetSettled("C1");
  EXPECT_EQ(host_.create_calls, creates + 1);
  EXPECT_EQ(lost, a_);  // Held in the user's window, not the one brought back.
  EXPECT_EQ(third, front);
  EXPECT_FALSE(WasPresented(700));
  EXPECT_EQ(BoundSpace(700), "<none>");
  // Not inside its creation: from a task.
  EXPECT_TRUE(instances_.marked.empty());
  EXPECT_TRUE(host_.forced_closes.empty());
  host_.RunTasks();
  EXPECT_EQ(instances_.marked, (std::vector<int64_t>{700}));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{700}));
  EXPECT_EQ(PresentedIn(front), 600);
  EXPECT_EQ(CurrentPostedTo(front), "s3");
}

// Mac WindowCloseUndoRoutingTests.swift:248-255: marked to record nothing,
// then closed; both from a task, after its creation.
TEST_F(UndoCloseTest, ADiscardedMemberIsMarkedThenClosedFromATask) {
  OneWindow();
  framework_.UndoCloseMember(600, "s3", "C1", true);
  framework_.UndoCloseMember(700, "deleted", "C1", false);
  size_t closes_at_mark = 99;
  instances_.on_mark = [&] { closes_at_mark = host_.forced_closes.size(); };
  host_.RunTasks();
  EXPECT_EQ(closes_at_mark, 0u);
  EXPECT_EQ(instances_.marked, (std::vector<int64_t>{700}));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{700}));
}

// Mac WindowCloseUndoRoutingTests.swift:229-235: the Space moved to another
// profile since the close; its tabs are not moved into a Space of theirs.
TEST_F(UndoCloseTest, AMemberWhoseSpaceMovedToAnotherProfileIsClosedOnArrival) {
  OneWindow();
  const ShellId front = framework_.UndoCloseMember(600, "s3", "C1", true);
  framework_.UndoCloseMember(700, "w1", "C1", false, "Default");
  host_.RunTasks();
  EXPECT_EQ(BoundSpace(700), "<none>");
  EXPECT_FALSE(WasPresented(700));
  EXPECT_EQ(instances_.marked, (std::vector<int64_t>{700}));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{700}));
  EXPECT_EQ(PresentedIn(front), 600);
}

// Mac WindowCloseUndoRoutingTests.swift:242-246: a Browser that is no
// member of a close (Undo Close of a single Browser) keeps today's
// fallback: a window of its own, shown, nothing marked or closed.
TEST_F(UndoCloseTest, ABrowserWithoutACloseIdKeepsTodaysFallback) {
  OneWindow();
  const ShellId own = framework_.TabRestoredBrowser(600, "deleted");
  host_.RunTasks();
  ASSERT_NE(own, 0);
  EXPECT_NE(own, a_);
  EXPECT_EQ(PresentedIn(own), 600);
  EXPECT_TRUE(instances_.marked.empty());
  EXPECT_TRUE(host_.forced_closes.empty());
}

// Mac WindowCloseUndoRoutingTests.swift:265-281: the front member's Space
// was deleted; the next member opens the window on its own Space, shown,
// and the window has no instance for the deleted Space.
TEST_F(UndoCloseTest, AnUnusableFrontLeavesTheWindowToTheNextMember) {
  OneWindow();
  const int creates = host_.create_calls;
  framework_.UndoCloseMember(600, "deleted", "C1", true);
  const ShellId next = framework_.UndoCloseMember(700, "s2", "C1", false);
  const ShellId third = framework_.UndoCloseMember(800, "s3", "C1", false);
  controller_.OnWindowCloseSetSettled("C1");
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates + 1);
  ASSERT_NE(next, 0);
  EXPECT_NE(next, a_);
  EXPECT_EQ(third, next);
  EXPECT_EQ(PresentedIn(next), 700);
  EXPECT_FALSE(WasPresented(600));
  EXPECT_FALSE(WasPresented(800));
  EXPECT_EQ(CurrentPostedTo(next), "s2");
  EXPECT_EQ(BoundSpace(600), "<none>");
  EXPECT_EQ(instances_.marked, (std::vector<int64_t>{600}));
}

// Mac PhiChromiumCoordinator.swift:2871-2877: a member on a
// profile no Space is bound to goes too and, being a member, records
// nothing. (No Space stamped, so that only this branch can take it.)
TEST_F(UndoCloseTest, AMemberOnAProfileWithoutSpaceRecordsNothing) {
  OneWindow();
  const int creates = host_.create_calls;
  framework_.UndoCloseMember(600, "", "C1", true, "Profile 9");
  host_.RunTasks();
  EXPECT_EQ(host_.create_calls, creates);
  EXPECT_FALSE(WasPresented(600));
  EXPECT_EQ(instances_.marked, (std::vector<int64_t>{600}));
  EXPECT_EQ(host_.forced_closes, (std::vector<int64_t>{600}));
}

// Mac WindowCloseUndoRoutingTests.swift:257-263: a Browser
// without a close id on such a profile goes as today (its window and it
// closed), and its close is recorded: nothing is marked.
TEST_F(UndoCloseTest,
       ABrowserWithoutACloseIdOnAProfileWithoutSpaceStillRecords) {
  OneWindow();
  const ShellId own = framework_.TabRestoredBrowser(600, "s2", "Profile 9");
  host_.RunTasks();
  ASSERT_NE(own, 0);
  EXPECT_NE(std::find(host_.closes.begin(), host_.closes.end(), own),
            host_.closes.end());
  EXPECT_TRUE(instances_.marked.empty());
}

// Members that arrive while the discarded one closes, or
// after it closed, are routed as if it had never come.
TEST_F(UndoCloseTest, MembersAfterADiscardedOneAreRoutedAsBefore) {
  OneWindow();
  framework_.UndoCloseMember(600, "deleted", "C1", true);
  const ShellId next = framework_.UndoCloseMember(700, "s2", "C1", false);
  host_.RunTasks();  // Its close is asked for...
  const ShellId during = framework_.UndoCloseMember(800, "s3", "C1", false);
  controller_.OnBrowserWindowClosing(600);  // ...and done.
  host_.KillWindow(600);
  const ShellId after =
      framework_.UndoCloseMember(900, "default-space", "C1", false);
  controller_.OnWindowCloseSetSettled("C1");
  host_.RunTasks();
  ASSERT_NE(next, 0);
  EXPECT_EQ(during, next);
  EXPECT_EQ(after, next);
  EXPECT_EQ(PresentedIn(next), 700);
  EXPECT_EQ(BoundSpace(800), "s3");
  EXPECT_EQ(BoundSpace(900), "default-space");
}

// Its close is not the user's close of a window: nothing is
// announced, no window is asked to close.
TEST_F(UndoCloseTest, ADiscardedMemberAnnouncesNoClose) {
  OneWindow();
  const ShellId front = framework_.UndoCloseMember(600, "s3", "C1", true);
  framework_.UndoCloseMember(700, "deleted", "C1", false);
  controller_.OnWindowCloseSetSettled("C1");
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(700);
  host_.KillWindow(700);
  host_.RunTasks();
  EXPECT_TRUE(instances_.window_closes.empty());
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(PresentedIn(front), 600);
  EXPECT_EQ(PresentedIn(a_), 100);
}

// The only member that came is discarded; its close ends
// no window and does not quit (each shell keeps the process alive, shell
// header rule 38; the client quits only when asked, RequestQuit).
TEST_F(UndoCloseTest, ADiscardedMemberAloneDoesNotEndTheProgram) {
  OneWindow();
  const ShellId held = framework_.UndoCloseMember(600, "deleted", "C1", true);
  controller_.OnWindowCloseSetSettled("C1");
  host_.RunTasks();
  controller_.OnBrowserWindowClosing(600);
  host_.KillWindow(600);
  host_.RunTasks();
  EXPECT_EQ(held, a_);
  EXPECT_EQ(host_.quit_requests, 0);
  EXPECT_TRUE(host_.close_requests.empty());
  EXPECT_TRUE(host_.closes.empty());
  EXPECT_EQ(PresentedIn(a_), 100);
  EXPECT_EQ(CurrentPostedTo(a_), "default-space");
}

// With no Phi window to hold it (the only one is closing), the member is
// the bare window of rule 12 for a moment: still marked, then closed.
TEST_F(UndoCloseTest, ADiscardedMemberWithNoWindowToHoldItIsMarkedAndClosed) {
  OneWindow();
  std::vector<int64_t> stray_closes;
  size_t closes_at_mark = 99;
  controller_.SetStrayCloser(
      [&](int64_t window) { stray_closes.push_back(window); });
  instances_.on_mark = [&] { closes_at_mark = stray_closes.size(); };
  controller_.OnShellCloseRequested(a_);
  const ShellId held = framework_.UndoCloseMember(600, "deleted", "C1", true);
  EXPECT_EQ(held, 0);
  EXPECT_TRUE(instances_.marked.empty());
  host_.RunTasks();
  EXPECT_EQ(closes_at_mark, 0u);
  EXPECT_EQ(instances_.marked, (std::vector<int64_t>{600}));
  EXPECT_EQ(stray_closes, (std::vector<int64_t>{600}));
}

// The record holds the window Undo Close
// brought back as one entry with its three Spaces, showing the front one, so
// that the next start brings it back as one window.
TEST_F(UndoCloseTest, TheRestoreRecordHoldsTheBroughtBackWindowAsOne) {
  OneWindow();
  framework_.UndoCloseMember(600, "s3", "C1", true);
  framework_.UndoCloseMember(700, "s2", "C1", false);
  framework_.UndoCloseMember(800, "default-space", "C1", false);
  controller_.OnWindowCloseSetSettled("C1");
  host_.RunTasks();
  ASSERT_EQ(source_.record.size(), 2u);
  const auto brought =
      std::find_if(source_.record.begin(), source_.record.end(),
                   [](const session_restore::RestoreEntry& entry) {
                     return entry.window_map.count(600) != 0;
                   });
  ASSERT_NE(brought, source_.record.end());
  EXPECT_EQ(brought->window_map,
            (std::map<int64_t, std::string>{
                {600, "s3"}, {700, "s2"}, {800, "default-space"}}));
  EXPECT_EQ(brought->active_space, "s3");
}

}  // namespace
}  // namespace phi_client
