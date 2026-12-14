// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A page a URL rule routes to a Space whose window is still parked: the
// switch rebuilds the parked window, and the page waits
// for that Browser and opens in it once, as Mac opens it in the target once
// its window registers (Mac routeAskedURL, SpaceManager.swift:8147-8183 at
// phibrowser-mac d908843d; Linux waits for the Browser's arrival, no timer).
// A rebuild that fails sends the page to the source Browser once (Mac's last
// attempt, :8176-8181); with the Phi window gone it is dropped, as a page
// waiting on a request is (ForgetWindow drops pending_).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/client_delegate.h"
#include "client/linux_shell_controller.h"
#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/restore_record.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::GhostRebuildFailure;
using phi_framework::ShellId;
using session_restore::RestoreEntry;

constexpr int32_t kVkDigit1 = 0x31;
constexpr char kUrl[] = "http://localhost:8123/routed?n=1";
constexpr char kUrl2[] = "http://localhost:8123/routed?n=2";

class RouteToParkedTest : public testing::Test {
 protected:
  RouteToParkedTest() : controller_(&host_, &NoResource, 10, 7) {
    source_.spaces = {Space("default-space"), Space("s2")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetTabBackend(&tabs_);
    controller_.SetProfiles({{"Default", "Person 1", true}});
  }
  void TearDown() override { Settle(); }

  // The last quit left one Phi window on default-space (Browser 7) with s2's
  // window parked behind it (8). The start rebuilds 7 as Browser 200; s2
  // stays parked.
  void StartWithS2Parked() {
    RestoreEntry entry;
    entry.window_map = {{7, "default-space"}, {8, "s2"}};
    entry.active_space = "default-space";
    entry.landing = true;
    source_.record = {entry};
    controller_.OnProfileLoaded();
    shell_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnColdStartParkedWindows(
        R"([{"profile":"Default","windowIds":[8]}])");
    framework_.SessionRestoredBrowser(200, 7);
    Settle();
    tabs_.calls.clear();
    commands_.calls.clear();
  }
  void Settle() {
    for (int turn = 0; turn < 8 && !host_.tasks.empty(); ++turn) {
      host_.RunTasks();
    }
  }
  // A silent hit for s2 from a page of Browser 200, and the loop turns.
  void Route(const char* url) {
    controller_.RouteUrlToSpace("s2", url, 200);
    Settle();
  }
  // The framework rebuilds the parked window inside the call, as Browser
  // `window` (a loaded profile).
  void RebuildInsideTheCallAs(int64_t window) {
    instances_.on_materialize = [this, window](int ghost) {
      framework_.SessionRestoredBrowser(window, ghost);
    };
  }
  std::vector<std::string> Opens() const {
    std::vector<std::string> opens;
    for (const std::string& call : tabs_.calls) {
      if (call.rfind("open", 0) == 0 || call.rfind("navigate", 0) == 0) {
        opens.push_back(call);
      }
    }
    return opens;
  }
  static std::string OpenIn(int64_t window, const char* url) {
    return "open_bypass " + std::to_string(window) + " " + url;
  }
  std::string CurrentPosted() {
    controller_.OnShellPageReady(shell_);
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const FakeShellHost::Post& post = host_.posts[i];
      size_t at = post.json.find("\"current\":\"");
      if (post.shell == shell_ &&
          post.json.find("\"spaces\"") != std::string::npos &&
          at != std::string::npos) {
        at += 11;
        return post.json.substr(at, post.json.find('"', at) - at);
      }
    }
    return "<none>";
  }
  bool RecordNamesParked8() const {
    for (const RestoreEntry& entry : source_.record) {
      if (entry.window_map.count(8) != 0) {
        return true;
      }
    }
    return false;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId shell_ = 0;
};

// --- The page opens in the rebuilt Browser, once ----------------------------

// The first press: the window shows s2 and the page is in s2's
// rebuilt Browser, never in the source's.
TEST_F(RouteToParkedTest, APageWaitsForTheRebuildInsideTheCallAndOpensThere) {
  StartWithS2Parked();
  RebuildInsideTheCallAs(300);
  Route(kUrl);
  ASSERT_EQ(instances_.materialized.size(), 1u);
  EXPECT_TRUE(instances_.requested_profiles.empty()) << "no fresh Browser";
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(300, kUrl)});
  EXPECT_EQ(CurrentPosted(), "s2");
}

// A profile that was not loaded: the framework answers 0 and the Browser
// comes later (phi_framework_api.h MaterializeGhostWindow).
TEST_F(RouteToParkedTest, APageWaitsForARebuildThatArrivesLater) {
  StartWithS2Parked();
  Route(kUrl);
  ASSERT_EQ(instances_.materialized.size(), 1u);
  EXPECT_TRUE(Opens().empty()) << "no Browser of s2 yet, none of the source";
  framework_.SessionRestoredBrowser(300, 8);
  EXPECT_TRUE(Opens().empty()) << "not inside the Browser's creation";
  Settle();
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(300, kUrl)});
  EXPECT_EQ(CurrentPosted(), "s2");
}

// A failure word after the Browser came (it cannot follow a rebuild that
// happened, phi_framework_api.h OnGhostWindowRebuildFailed, but a stale one
// must not reopen the page): the page stays opened once, in the rebuilt
// Browser.
TEST_F(RouteToParkedTest, AFailureAfterTheRebuiltBrowserCameOpensNothingMore) {
  StartWithS2Parked();
  Route(kUrl);
  framework_.SessionRestoredBrowser(300, 8);
  Settle();
  controller_.OnGhostWindowRebuildFailed("Default", 8,
                                         GhostRebuildFailure::kRefusedForNow);
  Settle();
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(300, kUrl)});
  EXPECT_EQ(CurrentPosted(), "s2");
}

// --- Several pages while the Browser is on its way --------------------------

TEST_F(RouteToParkedTest, SeveralPagesWaitForOneRebuildAndOpenInOrder) {
  StartWithS2Parked();
  Route(kUrl);
  Route(kUrl2);
  EXPECT_EQ(instances_.materialized.size(), 1u) << "one rebuild";
  EXPECT_TRUE(instances_.requested_profiles.empty());
  framework_.SessionRestoredBrowser(300, 8);
  Settle();
  EXPECT_EQ(Opens(),
            (std::vector<std::string>{OpenIn(300, kUrl), OpenIn(300, kUrl2)}));
}

// --- A rebuild that fails, or a wait that ends ------------------------------

// Refused for now: the window goes back and the
// page goes to the source Browser, once.
TEST_F(RouteToParkedTest, ARefusedRebuildSendsThePageToTheSourceOnce) {
  StartWithS2Parked();
  instances_.materialize_answer = session_restore::kGhostRefusedForNow;
  Route(kUrl);
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(200, kUrl)});
  EXPECT_EQ(CurrentPosted(), "default-space");
}

TEST_F(RouteToParkedTest, NoSuchGhostSendsThePageToTheSourceOnce) {
  StartWithS2Parked();
  instances_.materialize_answer = session_restore::kGhostNoSuchGhost;
  Route(kUrl);
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(200, kUrl)});
}

// The deferred rebuild the answer 0 promised does not happen
// (OnGhostWindowRebuildFailed, ABI 13), no page waiting: the note is gone,
// the record kept for a profile that did not load (Mac failMaterialize
// .recordKept, SpaceManager.swift:10260-10264), and the next switch tries
// again (the repeat gate is released).
TEST_F(RouteToParkedTest, ALaterFailureReleasesTheRebuildForTheNextSwitch) {
  StartWithS2Parked();
  bool handled = false;
  controller_.OnPageKey(200, kVkDigit1 + 1, true, false, false, &handled);
  Settle();
  ASSERT_EQ(instances_.materialized.size(), 1u);
  controller_.OnGhostWindowRebuildFailed(
      "Default", 8, GhostRebuildFailure::kProfileNotLoaded);
  Settle();
  EXPECT_TRUE(RecordNamesParked8());
  EXPECT_EQ(CurrentPosted(), "default-space");
  controller_.OnPageKey(200, kVkDigit1 + 1, true, false, false, &handled);
  Settle();
  EXPECT_EQ(instances_.materialized.size(), 2u);
}

// kNoSuchGhost later drops the record, as the answer 2 does (Mac
// materializeFailure, SpaceManager.swift:4345-4358).
TEST_F(RouteToParkedTest, ALaterNoSuchGhostDropsTheRecord) {
  StartWithS2Parked();
  Route(kUrl);
  controller_.OnGhostWindowRebuildFailed("Default", 8,
                                         GhostRebuildFailure::kNoSuchGhost);
  Settle();
  EXPECT_FALSE(RecordNamesParked8());
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(200, kUrl)});
}

TEST_F(RouteToParkedTest, ALaterFailureSendsThePageToTheSourceOnce) {
  StartWithS2Parked();
  Route(kUrl);
  controller_.OnGhostWindowRebuildFailed("Default", 8,
                                         GhostRebuildFailure::kRefusedForNow);
  Settle();
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(200, kUrl)});
  // A second word about the same rebuild changes nothing.
  controller_.OnGhostWindowRebuildFailed("Default", 8,
                                         GhostRebuildFailure::kRefusedForNow);
  Settle();
  EXPECT_EQ(Opens().size(), 1u);
}

TEST_F(RouteToParkedTest, ALaterFailureSendsSeveralPagesToTheSourceInOrder) {
  StartWithS2Parked();
  Route(kUrl);
  Route(kUrl2);
  controller_.OnGhostWindowRebuildFailed(
      "Default", 8, GhostRebuildFailure::kProfileNotLoaded);
  Settle();
  EXPECT_EQ(Opens(),
            (std::vector<std::string>{OpenIn(200, kUrl), OpenIn(200, kUrl2)}));
}

// The framework's word comes through the delegate (phi_framework_api.h
// OnGhostWindowRebuildFailed, ABI 13) to the controller.
TEST_F(RouteToParkedTest, TheDelegatePassesALaterFailureToTheController) {
  ClientDelegate delegate;
  delegate.SetShell(&controller_);
  StartWithS2Parked();
  Route(kUrl);
  delegate.OnGhostWindowRebuildFailed("Default", 8,
                                      GhostRebuildFailure::kRefusedForNow);
  Settle();
  EXPECT_EQ(Opens(), std::vector<std::string>{OpenIn(200, kUrl)});
  ClientDelegate without_shell;
  without_shell.OnGhostWindowRebuildFailed(nullptr, 8,
                                           GhostRebuildFailure::kNoSuchGhost);
}

// The Phi window closes while the page waits (a quit closes it too): the
// page is dropped with the rebuild, as a page waiting on a request is; a
// Browser or a failure that comes after opens nothing.
TEST_F(RouteToParkedTest, APageWaitingWhenTheWindowClosesIsDropped) {
  StartWithS2Parked();
  Route(kUrl);
  controller_.OnShellCloseRequested(shell_);
  controller_.OnBrowserWindowClosing(200);
  host_.Destroy(shell_);
  controller_.OnShellClosed(shell_);
  Settle();
  framework_.SessionRestoredBrowser(300, 8);
  controller_.OnGhostWindowRebuildFailed("Default", 8,
                                         GhostRebuildFailure::kRefusedForNow);
  Settle();
  EXPECT_TRUE(Opens().empty());
}

// A rebuild for a switch with no routed page: a failure opens nothing.
TEST_F(RouteToParkedTest, AFailedRebuildWithNoPageOpensNothing) {
  StartWithS2Parked();
  instances_.materialize_answer = session_restore::kGhostRefusedForNow;
  bool handled = false;
  controller_.OnPageKey(200, kVkDigit1 + 1, true, false, false, &handled);
  Settle();
  EXPECT_TRUE(Opens().empty());
}

}  // namespace
}  // namespace phi_client
