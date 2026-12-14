// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads module alone, driven through its interface with
// a fake of the narrow host it is given: that it stands without the shell
// controller. What the popup and the toasts do for the user is proved
// through the controller (linux_shell_controller_downloads_unittest.cc);
// these show the module's own contract: the rows come from the Browser
// presented at that moment, a call out that re-enters leaves
// nothing dangling and acts on nothing old, a forgotten window's state is
// gone, and the "..." button's toggle.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/downloads_ui.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_downloads_source.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kShell = 7;

std::string Row(int id, const char* state) {
  return "{\"id\":" + std::to_string(id) +
         ",\"name\":\"f.bin\",\"url\":\"http://h/f.bin\",\"host\":\"h\","
         "\"path\":\"/d/f.bin\",\"state\":\"" +
         state +
         "\",\"paused\":false,\"received\":1,\"total\":2,\"speed\":0,"
         "\"endTime\":0,\"exists\":true,\"danger\":\"normal\"}";
}

// A source whose read can call back synchronously, as the framework may.
class ReenteringSource : public FakeDownloadsSource {
 public:
  std::string ListJson(int64_t window_id) override {
    std::string list = FakeDownloadsSource::ListJson(window_id);
    if (on_read) {
      std::function<void()> once = std::move(on_read);
      on_read = nullptr;
      once();
    }
    return list;
  }
  std::function<void()> on_read;
};

class DownloadsUiTest : public testing::Test {
 protected:
  DownloadsUiTest() : host_(&port_), downloads_(host_) {
    downloads_.set_source(&source_);
    host_.presented[kShell] = 100;
    host_.Overlay().SetContentArea(kShell, {260, 40, 740, 560});
    host_.Overlay().OnOverlayReady(kShell);
  }

  // The page's downloads action: the "..." button's box, 24 square.
  void Open(int x = 250, int y = 32) {
    PageAction anchor;
    anchor.kind = PageActionKind::kDownloads;
    anchor.x = x;
    anchor.y = y;
    anchor.width = 24;
    anchor.height = 24;
    anchor.view_width = 1000;
    anchor.view_height = 600;
    downloads_.OpenDownloads(kShell, anchor);
  }
  // The window goes, as the controller's ForgetWindow tells it.
  void CloseWindow() {
    host_.presented.erase(kShell);
    downloads_.ForgetWindow(kShell);
  }
  // How many toasts the overlay shows for the window.
  size_t Toasts() { return host_.Overlay().ToastCount(kShell); }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  ReenteringSource source_;
  DownloadsUi downloads_;
};

TEST_F(DownloadsUiTest, TheRowsAreReadFromTheBrowserPresentedAtThatMoment) {
  Open();
  ASSERT_EQ(source_.reads, (std::vector<int64_t>{100}));
  // The window switched Spaces: the next read is the new Browser's.
  host_.presented[kShell] = 200;
  downloads_.OnDownloadsChanged(kShell);
  EXPECT_EQ(source_.reads, (std::vector<int64_t>{100, 200}));
}

// The two tests below pin the behaviour as it was before the module
// (df1462c:client/linux_shell_downloads.cc:142-163, which read
// window.presented after the read): the action goes to the Browser
// presented after the read, 0 when the window went. Kept as it was by this
// refactoring; a behaviour to look at.
TEST_F(DownloadsUiTest, ARowsActionAfterASwitchDuringItsReadGoesToTheNewOne) {
  source_.lists[100] = "[" + Row(4, "in_progress") + "]";
  source_.lists[200] = source_.lists[100];
  source_.on_read = [this] { host_.presented[kShell] = 200; };
  downloads_.OnDownloadAction(kShell, 4, "cancel");
  EXPECT_EQ(source_.acts, (std::vector<std::string>{"200 4 cancel"}));
}

TEST_F(DownloadsUiTest, TheWindowGoingDuringAToastsReadLeavesNothingBehind) {
  downloads_.OnBrowserPresented(kShell);
  source_.lists[100] = "[" + Row(4, "in_progress") + "]";
  downloads_.OnDownloadsChanged(kShell);
  ASSERT_EQ(Toasts(), 1u);
  source_.on_read = [this] { CloseWindow(); };
  downloads_.OnToastAction(kShell, 4, "cancel");
  // Nothing acted on the gone window's Browser (the act names no Browser),
  // and no toast was posted.
  EXPECT_EQ(source_.acts, (std::vector<std::string>{"0 4 cancel"}));
  EXPECT_EQ(Toasts(), 1u);
}

// ADR 0001: a read may switch the window to another Space; the rows of the
// Browser left are not taken for the new one's profile.
TEST_F(DownloadsUiTest, RowsReadBeforeASwitchDoNotReachTheIndicator) {
  host_.spaces[kShell] = {"a", "Default"};
  downloads_.OnBrowserPresented(kShell);
  source_.lists[100] = "[" + Row(4, "in_progress") + "]";
  source_.on_read = [this] {
    host_.presented[kShell] = 200;
    host_.spaces[kShell] = {"b", "Work"};
  };
  downloads_.OnDownloadsChanged(kShell);
  // As the first presentation left it.
  EXPECT_EQ(downloads_.Indicator(kShell),
            std::optional<DownloadIndicatorView>(DownloadIndicatorView{}));
}

TEST_F(DownloadsUiTest, AWindowGoingDuringTheFirstReadIsNotStarted) {
  source_.on_read = [this] { CloseWindow(); };
  downloads_.OnBrowserPresented(kShell);
  source_.lists[100] = "[" + Row(4, "in_progress") + "]";
  downloads_.OnDownloadsChanged(kShell);
  EXPECT_EQ(Toasts(), 0u);
}

TEST_F(DownloadsUiTest, AForgottenWindowsStateIsGone) {
  downloads_.OnBrowserPresented(kShell);
  source_.lists[100] = "[" + Row(4, "in_progress") + "]";
  downloads_.OnDownloadsChanged(kShell);
  ASSERT_EQ(Toasts(), 1u);
  // Forgotten while the host still answers for the shell: its toasts are
  // forgotten too, so the closed toast changes nothing.
  downloads_.ForgetWindow(kShell);
  downloads_.OnToastClosed(kShell, 4);
  EXPECT_EQ(Toasts(), 1u);
}

TEST_F(DownloadsUiTest, ALateOverlayResultOfAGoneWindowDoesNothing) {
  Open();
  const std::string open = port_.posts.back().json;
  ASSERT_NE(OverlayId(open), 0u);
  const std::string id = std::to_string(OverlayId(open));
  CloseWindow();
  // The footer's answer arrives after the window went.
  host_.Overlay().OnOverlayMessage(
      kShell,
      "{\"v\":1,\"type\":\"button\",\"id\":" + id + ",\"button\":\"page\"}");
  host_.Overlay().OnShellGone(kShell);
  EXPECT_TRUE(host_.downloads_shown.empty());
}

TEST_F(DownloadsUiTest, TheFootersAnswerShowsTheDownloadsAndClosesThePopup) {
  Open();
  const std::string open = port_.posts.back().json;
  ASSERT_NE(OverlayId(open), 0u);
  host_.Overlay().OnOverlayMessage(
      kShell, "{\"v\":1,\"type\":\"button\",\"id\":" +
                  std::to_string(OverlayId(open)) + ",\"button\":\"page\"}");
  EXPECT_EQ(host_.downloads_shown,
            (std::vector<std::pair<ShellId, int64_t>>{{kShell, 100}}));
  EXPECT_FALSE(host_.Overlay().DownloadsOpen(kShell));
  EXPECT_TRUE(host_.commands.calls.empty());
}

TEST_F(DownloadsUiTest, ThePressOnTheButtonThatClosedThePopupOpensNoMenu) {
  Open(250, 32);
  EXPECT_EQ(host_.MoreButton(kShell), (OverlayRect{250, 32, 24, 24}));
  downloads_.NotePress(kShell, 260, 40);  // on the button
  host_.Overlay().OnOutsidePress(kShell);
  downloads_.OnMorePress(kShell, true);
  EXPECT_TRUE(downloads_.TakeMoreToggle(kShell));
  // Once: the next click opens the menu.
  EXPECT_FALSE(downloads_.TakeMoreToggle(kShell));
}

TEST_F(DownloadsUiTest, APressElsewhereLeavesTheButtonsClick) {
  Open(250, 32);
  downloads_.NotePress(kShell, 100, 300);  // not on the button
  host_.Overlay().OnOutsidePress(kShell);
  downloads_.OnMorePress(kShell, true);
  EXPECT_FALSE(downloads_.TakeMoreToggle(kShell));
}

}  // namespace
}  // namespace phi_client
