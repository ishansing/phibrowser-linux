// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The extensions of the presented instance reach the shell page:
// each Phi window's state carries
// the extensions of the Browser it presents, read with ListExtensionsJson
// again at OnExtensionsChanged (phi_framework_api.h), and their icons are
// served per window. Driven through the controller's public interface with a
// fake host and a fake framework (the tab backend).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/layout_mode.h"
#include "client/linux_shell_controller.h"
#include "client/overlay_port.h"
#include "client/png_encode.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_member.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr char kA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr int32_t kVkDigit1 = 0x31;

class CollectingSink : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t size) override {
    text.append(data, size);
  }
  std::string text;
};

// One row of ListExtensionsJson (the header's format).
std::string Row(const char* id,
                const char* name,
                bool pinned,
                int index,
                const char* badge = "") {
  return std::string("{\"id\":\"") + id + "\",\"name\":\"" + name +
         "\",\"version\":\"1.0\",\"pinned\":" + (pinned ? "true" : "false") +
         ",\"pinnedIndex\":" + std::to_string(index) +
         ",\"forcePinned\":false,\"badgeText\":\"" + badge +
         "\",\"badgeBackground\":\"#FFFF0000\","
         "\"badgeTextColor\":\"#FF202124\",\"visible\":true,"
         "\"enabled\":true,\"grayscale\":false}";
}

std::string List(const std::vector<std::string>& rows) {
  std::string json = "[";
  for (size_t i = 0; i < rows.size(); ++i) {
    json += (i == 0 ? "" : ",") + rows[i];
  }
  return json + "]";
}

class ExtensionsControllerTest : public testing::Test {
 protected:
  ExtensionsControllerTest() : controller_(&host_, &NoResource, 10, 7) {
    source_.spaces = {Space("default-space"), Space("s2", "Work")};
    controller_.SetSpaces(&source_, &instances_);
    controller_.SetCommandHost(&commands_);
    controller_.SetTabBackend(&backend_);
    controller_.SetOverlayPort(&port_);
  }
  void TearDown() override { host_.RunTasks(); }

  ShellId Start() {
    controller_.OnProfileLoaded();
    const ShellId shell = host_.shows.empty() ? 0 : host_.shows[0];
    framework_.ChromiumBrowser(100);
    return shell;
  }
  // Ctrl+`digit` with the keyboard in `window`'s page: switches Space.
  void SpaceKey(int64_t window, int digit) {
    bool handled = false;
    controller_.OnPageKey(window, kVkDigit1 + digit - 1, /*ctrl=*/true,
                          /*shift=*/false, /*alt=*/false, &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }

  // The last state message posted to `shell` with an "extensions" slice,
  // "" when none had.
  std::string LastExtensionsPost(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const FakeShellHost::Post& post = host_.posts[i];
      if (post.shell == shell && HasStateSlice(post.json, "extensions")) {
        return post.json;
      }
    }
    return "";
  }
  // Its "extensions" slice as compact JSON with sorted keys, "<none>" when
  // none had one.
  std::string LastExtensions(ShellId shell) {
    const std::string post = LastExtensionsPost(shell);
    return post.empty() ? "<none>" : SliceOf(post, "extensions");
  }
  size_t ExtensionPosts(ShellId shell) {
    size_t count = 0;
    for (const FakeShellHost::Post& post : host_.posts) {
      count +=
          post.shell == shell && HasStateSlice(post.json, "extensions") ? 1 : 0;
    }
    return count;
  }
  // The ids of the last extensions slice of `shell`, in order.
  std::vector<std::string> Ids(ShellId shell) {
    const std::optional<base::Value> slice =
        StateSlice(LastExtensionsPost(shell), "extensions");
    const base::ListValue* items = slice && slice->is_dict()
                                       ? slice->GetDict().FindList("items")
                                       : nullptr;
    std::vector<std::string> ids;
    if (items) {
      for (const base::Value& item : *items) {
        const std::string* id =
            item.is_dict() ? item.GetDict().FindString("id") : nullptr;
        ids.push_back(id ? *id : "<no id>");
      }
    }
    return ids;
  }
  std::string Fetch(const std::string& path, bool* found) {
    CollectingSink sink;
    controller_.GetShellResource(path.c_str(), &sink, found);
    return sink.text;
  }

  FakeShellHost host_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend backend_;
  FakeOverlayPort port_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
};

TEST_F(ExtensionsControllerTest, ThePresentedInstancesExtensionsReachThePage) {
  backend_.extensions_json[100] =
      List({Row(kB, "Beta", false, -1), Row(kA, "Alpha", true, 0, "7")});
  const ShellId shell = Start();
  EXPECT_EQ(1, backend_.CountCalls("extensions 100"));
  // Mac's order: the pinned one first.
  EXPECT_EQ((std::vector<std::string>{kA, kB}), Ids(shell));
  const std::string slice = LastExtensions(shell);
  EXPECT_TRUE(HasMembers(
      SliceItem(LastExtensionsPost(shell), "extensions", "id", kA),
      R"({"name":"Alpha","pinned":true,"pinned_index":0,)"
      R"("badge_text":"7","badge_background":"#FFFF0000",)"
      R"("badge_text_color":"#FF202124","visible":true,"enabled":true,)"
      R"("grayscale":false})"))
      << slice;
}

// The header: "the first call kicks a refresh and may return the EMPTY list;
// OnExtensionsChanged fires when the cache fills ... callers re-read then".
TEST_F(ExtensionsControllerTest, TheListIsReadAgainAtTheChangeEvent) {
  backend_.extensions_json[100] = "[]";
  const ShellId shell = Start();
  EXPECT_TRUE(Ids(shell).empty());
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  controller_.OnExtensionsChanged(100);
  EXPECT_EQ(std::vector<std::string>{kA}, Ids(shell));
  // Nothing changed: nothing is sent again.
  const size_t posts = ExtensionPosts(shell);
  controller_.OnExtensionsChanged(100);
  EXPECT_EQ(posts, ExtensionPosts(shell));
}

TEST_F(ExtensionsControllerTest, TheFullStateAfterReadyCarriesTheExtensions) {
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  const ShellId shell = Start();
  host_.posts.clear();
  controller_.OnShellPageReady(shell);
  ASSERT_FALSE(host_.posts.empty());
  ASSERT_TRUE(HasStateSlice(host_.posts.back().json, "extensions"));
  ASSERT_FALSE(Ids(shell).empty());
  EXPECT_EQ(kA, Ids(shell)[0]);
}

// Choice: a list the client cannot read shows none (as the downloads list).
TEST_F(ExtensionsControllerTest, AMalformedListShowsNoExtensions) {
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  const ShellId shell = Start();
  ASSERT_EQ(std::vector<std::string>{kA}, Ids(shell));
  backend_.extensions_json[100] = "[{\"id\":";
  controller_.OnExtensionsChanged(100);
  EXPECT_TRUE(
      SliceIs(LastExtensionsPost(shell), "extensions", R"({"items":[]})"));
}

// Mac ExtensionManager.swift:323-327: a Canary (NIGHTLY) build hides one of
// Phi's own extensions.
TEST_F(ExtensionsControllerTest, PhisHiddenExtensionIsNotSent) {
  backend_.extensions_json[100] =
      List({Row("fenmfiepnpdlhplemgijlimpbebebljo", "Phi", true, 0),
            Row(kA, "Alpha", true, 1)});
  const ShellId shell = Start();
  EXPECT_EQ(std::vector<std::string>{kA}, Ids(shell));
}

// The framework announces a profile's refreshed list to the one Browser that
// asked for it (phi_framework_impl.cc OnExtensionsList): every Phi window
// reads its presented instance again.
TEST_F(ExtensionsControllerTest, AChangeEventIsReadByEveryWindow) {
  backend_.extensions_json[100] = "[]";
  backend_.extensions_json[300] = "[]";
  const ShellId a = Start();
  const ShellId b = framework_.ChromiumBrowser(300);
  ASSERT_NE(a, b);
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  backend_.extensions_json[300] = List({Row(kA, "Alpha", true, 0)});
  controller_.OnExtensionsChanged(100);
  EXPECT_EQ(std::vector<std::string>{kA}, Ids(a));
  EXPECT_EQ(std::vector<std::string>{kA}, Ids(b));
}

// Another profile's Space shows that profile's extensions; a Space
// whose Browser has not come yet shows none.
TEST_F(ExtensionsControllerTest, ASpaceSwitchShowsTheOtherProfilesExtensions) {
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  backend_.extensions_json[400] = List({Row(kB, "Beta", true, 0)});
  const ShellId shell = Start();
  ASSERT_EQ(std::vector<std::string>{kA}, Ids(shell));
  SpaceKey(100, 2);  // s2, of Work: its Browser is asked for.
  EXPECT_TRUE(Ids(shell).empty());
  EXPECT_EQ(0, backend_.CountCalls("extensions 0"));
  framework_.RequestedBrowser(400, 1, "Work");
  EXPECT_EQ(std::vector<std::string>{kB}, Ids(shell));
  SpaceKey(400, 1);
  EXPECT_EQ(std::vector<std::string>{kA}, Ids(shell));
}

TEST_F(ExtensionsControllerTest, AChangeOfAnotherProfileLeavesTheWindowAlone) {
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  backend_.extensions_json[400] = List({Row(kB, "Beta", true, 0)});
  const ShellId shell = Start();
  SpaceKey(100, 2);
  framework_.RequestedBrowser(400, 1, "Work");
  ASSERT_EQ(std::vector<std::string>{kB}, Ids(shell));
  // Default's list changes while the window shows Work's Space.
  backend_.extensions_json[100] = List({});
  controller_.OnExtensionsChanged(100);
  EXPECT_EQ(std::vector<std::string>{kB}, Ids(shell));
}

// Header rule 5-6: a call may call the client back before it returns.
TEST_F(ExtensionsControllerTest, AChangeEventInsideTheReadIsNotLost) {
  backend_.extensions_json[100] = "[]";
  const ShellId shell = Start();
  bool once = true;
  backend_.on_call = [&](const std::string& call) {
    if (call == "extensions 100" && once) {
      once = false;
      backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
      controller_.OnExtensionsChanged(100);
    }
  };
  controller_.OnExtensionsChanged(100);
  backend_.on_call = nullptr;
  EXPECT_EQ(std::vector<std::string>{kA}, Ids(shell));
}

// The icon (ExtensionIconBgra, raw BGRA) is served as a PNG made with the
// client's own encoder, per window, at a path that changes with the pixels
// (a changed icon is not shown stale). A Linux choice: the revision is
// a CRC-32 of the pixels and the size.
TEST_F(ExtensionsControllerTest, TheIconIsServedAsAPngOfItsPixels) {
  backend_.extensions_json[100] =
      List({Row(kA, "Alpha", true, 0), Row(kB, "Beta", true, 1)});
  backend_.extension_icons[kA] = SolidFavicon(128, 128, 20);
  const ShellId shell = Start();
  const std::string slice = LastExtensions(shell);
  const std::string prefix =
      "/exticon/" + std::to_string(shell) + "/" + kA + "/";
  const size_t at = slice.find("\"icon\":\"" + prefix);
  ASSERT_NE(std::string::npos, at) << slice;
  const std::string path =
      slice.substr(at + 8, slice.find('"', at + 8) - at - 8);
  // B has no icon yet.
  EXPECT_NE(std::string::npos, slice.find("\"icon\":\"\"")) << slice;
  bool found = false;
  const FaviconBitmap& icon = backend_.extension_icons[kA];
  EXPECT_EQ(EncodePngFromBgra(icon.bgra.data(), 128, 128), Fetch(path, &found));
  EXPECT_TRUE(found);

  // Other pixels: another path, so the page does not show the old one.
  backend_.extension_icons[kA] = SolidFavicon(128, 128, 90);
  controller_.OnExtensionsChanged(100);
  const std::string again = LastExtensions(shell);
  EXPECT_EQ(std::string::npos, again.find(path)) << again;
  EXPECT_NE(std::string::npos, again.find("\"icon\":\"" + prefix)) << again;
}

// Choice: only an extension of that window's list and only the current
// revision is served (as the pinned icons, ServePinFavicon).
TEST_F(ExtensionsControllerTest, AnIconIsRefusedUnlessTheWindowListsIt) {
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  backend_.extensions_json[400] = List({Row(kB, "Beta", true, 0)});
  backend_.extension_icons[kA] = SolidFavicon(16, 16, 20);
  backend_.extension_icons[kB] = SolidFavicon(16, 16, 40);
  const ShellId shell = Start();
  const std::string window = std::to_string(shell);
  bool found = true;
  // B is not an extension of the presented instance's profile.
  backend_.calls.clear();
  Fetch("/exticon/" + window + "/" + kB + "/1.png", &found);
  EXPECT_FALSE(found);
  for (const std::string& path :
       {"/exticon/9999/" + std::string(kA) + "/1.png",
        "/exticon/0/" + std::string(kA) + "/1.png",
        "/exticon/" + window + "/" + kA + "/x.png",
        "/exticon/" + window + "/" + kA + "/1.jpg",
        "/exticon/" + window + "/" + kA + "/.png",
        "/exticon/" + window + "/" + kA + "/1", "/exticon/" + window + "/" + kA,
        "/exticon/" + window + "//1.png",
        "/exticon/" + window + "/zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz/1.png",
        std::string("/exticon/")}) {
    found = true;
    EXPECT_EQ("", Fetch(path, &found)) << path;
    EXPECT_FALSE(found) << path;
  }
  EXPECT_EQ(0, backend_.CountCalls("exticon"));
  // The name of other pixels than the framework's now (pinned icons do the
  // same: an old name never gets newer pixels).
  const std::string slice = LastExtensions(shell);
  const size_t at = slice.find("\"icon\":\"/exticon/");
  ASSERT_NE(std::string::npos, at) << slice;
  const std::string path =
      slice.substr(at + 8, slice.find('"', at + 8) - at - 8);
  Fetch(path, &found);
  ASSERT_TRUE(found);
  backend_.extension_icons[kA] = SolidFavicon(16, 16, 21);
  found = true;
  Fetch(path, &found);
  EXPECT_FALSE(found);
  // An icon that is gone since the list was read.
  backend_.extension_icons.erase(kA);
  found = true;
  Fetch(path, &found);
  EXPECT_FALSE(found);
}

TEST_F(ExtensionsControllerTest, NothingIsReadWithoutAPresentedInstance) {
  backend_.extensions_json[100] = List({Row(kA, "Alpha", true, 0)});
  controller_.OnProfileLoaded();
  backend_.calls.clear();
  controller_.OnExtensionsChanged(100);
  EXPECT_EQ(0, backend_.CountCalls("extensions"));
}

// --- the extensions popup ---------------------------------------------------

constexpr char kC[] = "cccccccccccccccccccccccccccccccc";

class ExtensionsPopupTest : public ExtensionsControllerTest {
 protected:
  ShellId StartWithAlphaAndBeta() {
    backend_.extensions_json[100] =
        List({Row(kA, "Alpha", true, 0), Row(kB, "Beta", false, -1)});
    const ShellId shell = Start();
    controller_.OnOverlayReady(shell);
    return shell;
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  // The button's box (x, y, 24 x 24) and the client area's size.
  void ClickButton(ShellId shell,
                   int x = 228,
                   int y = 52,
                   int view_width = 1000,
                   int view_height = 700) {
    Page(shell, "{\"v\":1,\"type\":\"extensions_menu\",\"x\":" +
                    std::to_string(x) + ",\"y\":" + std::to_string(y) +
                    ",\"width\":24,\"height\":24,\"view_width\":" +
                    std::to_string(view_width) +
                    ",\"view_height\":" + std::to_string(view_height) + "}");
  }
  // A press of the framework outside the overlay, and the page's word that
  // the press reached the button.
  void OutsidePress(ShellId shell, int x, int y) {
    controller_.OnOverlayOutsidePress(shell, x, y);
    host_.RunTasks();
  }
  void ButtonPress(ShellId shell, bool left = true) {
    Page(shell,
         std::string("{\"v\":1,\"type\":\"extensions_press\",\"left\":") +
             (left ? "true" : "false") + "}");
  }
  // The last overlay post of `type` for `shell`, "" for none.
  std::string LastOverlay(ShellId shell, const std::string& needle) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      if (port_.posts[i].shell == shell &&
          port_.posts[i].json.find(needle) != std::string::npos) {
        return port_.posts[i].json;
      }
    }
    return "";
  }
  std::string LastOpen(ShellId shell) {
    return LastOverlay(shell, "\"kind\":\"extensions\"");
  }
  uint32_t OpenId(ShellId shell) { return OverlayId(LastOpen(shell)); }
  void Overlay(ShellId shell,
               const std::string& type,
               const std::string& rest) {
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"" + type +
                "\",\"id\":" + std::to_string(OpenId(shell)) + rest + "}")
                   .c_str());
    host_.RunTasks();
  }
  void Pin(ShellId shell, const char* extension, bool pinned) {
    Overlay(shell, "extension_pin",
            std::string(",\"extension\":\"") + extension +
                "\",\"pinned\":" + (pinned ? "true" : "false"));
  }
  bool IsOpen(ShellId shell) {
    return controller_.overlay().ExtensionsOpen(shell);
  }
};

TEST_F(ExtensionsPopupTest, TheButtonOpensItWithEveryExtensionReadAnew) {
  const ShellId shell = StartWithAlphaAndBeta();
  // Mac reads the list when the popover appears (ExtensionList.swift:171-173).
  backend_.extensions_json[100] =
      List({Row(kA, "Alpha", true, 0), Row(kB, "Beta", false, -1),
            Row(kC, "Gamma", false, -1)});
  backend_.calls.clear();
  ClickButton(shell);
  ASSERT_TRUE(IsOpen(shell));
  EXPECT_EQ(1, backend_.CountCalls("extensions 100"));
  const std::string open = LastOpen(shell);
  // Unpinned ones too, the pinned one first.
  EXPECT_NE(std::string::npos, open.find("Alpha")) << open;
  EXPECT_NE(std::string::npos, open.find("Gamma")) << open;
  EXPECT_LT(open.find("Alpha"), open.find("Beta")) << open;
}

// A Linux choice: centred under the button as Mac's popover is under
// its anchor, 2 below it, kept 8 inside the Phi window.
TEST_F(ExtensionsPopupTest, ItOpensCentredUnderTheButtonInsideTheWindow) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell, 228, 52, 1000, 700);  // centre 240, 240 - 121 = 119
  EXPECT_TRUE(
      OverlayHas(LastOpen(shell), R"({"x":119,"y":78,"max_height":614})"))
      << LastOpen(shell);
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  ClickButton(shell, 100, 52, 1000, 700);  // would start left of 8
  EXPECT_NE(std::string::npos, LastOpen(shell).find("\"x\":8,\"y\":78"))
      << LastOpen(shell);
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  ClickButton(shell, 370, 52, 400, 337);  // would end right of 400 - 8
  EXPECT_TRUE(
      OverlayHas(LastOpen(shell), R"({"x":150,"y":78,"max_height":251})"))
      << LastOpen(shell);
}

// Mac's button toggles its popover (SideAddressBar.swift:829-832).
TEST_F(ExtensionsPopupTest, ASecondPressOnTheButtonClosesItOnly) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  OutsidePress(shell, 240, 60);  // on the button
  EXPECT_FALSE(IsOpen(shell));
  ButtonPress(shell);
  ClickButton(shell);
  EXPECT_FALSE(IsOpen(shell));
  // The next click opens it again.
  ButtonPress(shell);
  ClickButton(shell);
  EXPECT_TRUE(IsOpen(shell));
}

// As the downloads popup's button.
TEST_F(ExtensionsPopupTest, APressElsewhereLeavesTheNextClickAnOpen) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  OutsidePress(shell, 600, 400);
  EXPECT_FALSE(IsOpen(shell));
  ButtonPress(shell);
  ClickButton(shell);
  EXPECT_TRUE(IsOpen(shell));
  // A right press on the button clicks nothing: it arms nothing.
  OutsidePress(shell, 240, 60);
  ButtonPress(shell, /*left=*/false);
  ClickButton(shell);
  EXPECT_TRUE(IsOpen(shell));
}

// Mac ExtensionManager.swift:446-452 (togglePin, for the asking window).
TEST_F(ExtensionsPopupTest, APinReachesTheFrameworkForThatWindowsBrowser) {
  const ShellId a = StartWithAlphaAndBeta();
  backend_.extensions_json[300] = List({Row(kB, "Beta", false, -1)});
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(b);
  controller_.OnOverlayReady(b);
  host_.RunTasks();
  ASSERT_NE(a, b);
  ClickButton(b);
  ASSERT_TRUE(IsOpen(b));
  backend_.calls.clear();
  Pin(b, kB, true);
  EXPECT_EQ(1, backend_.CountCalls("pin_extension"));
  EXPECT_EQ(
      1, backend_.CountCalls(std::string("pin_extension 300 ") + kB + " true"));
  EXPECT_TRUE(IsOpen(b));
  ClickButton(a);
  Pin(a, kA, false);
  EXPECT_EQ(1, backend_.CountCalls(std::string("pin_extension 100 ") + kA +
                                   " false"));
}

// The client refuses an id that is not in the window's list.
TEST_F(ExtensionsPopupTest, AnIdTheWindowDoesNotListIsRefused) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  backend_.calls.clear();
  Pin(shell, kC, true);
  Pin(shell, "", true);
  EXPECT_EQ(0, backend_.CountCalls("pin_extension"));
}

// No optimistic state: the row and the popup change when the framework says.
TEST_F(ExtensionsPopupTest, TheNewStateComesFromTheFrameworkToBoth) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  const size_t row_posts = ExtensionPosts(shell);
  Pin(shell, kB, true);
  EXPECT_EQ(row_posts, ExtensionPosts(shell));
  EXPECT_EQ("", LastOverlay(shell, "extensions_list"));
  backend_.extensions_json[100] =
      List({Row(kA, "Alpha", true, 0), Row(kB, "Beta", true, 1)});
  controller_.OnExtensionsChanged(100);
  EXPECT_TRUE(
      HasMembers(SliceItem(LastExtensionsPost(shell), "extensions", "id", kB),
                 R"({"pinned":true,"pinned_index":1})"));
  const std::string list = LastOverlay(shell, "extensions_list");
  EXPECT_NE(std::string::npos, list.find("\\\"pinned_index\\\":1")) << list;
  EXPECT_TRUE(IsOpen(shell));
}

// Mac ExtensionList.swift:122-129 (phi:// is chrome:// to the framework,
// URLProcessor.swift:21-22).
TEST_F(ExtensionsPopupTest, ManageExtensionsOpensThePageInANewTab) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  backend_.calls.clear();
  Overlay(shell, "button", ",\"button\":\"manage\"");
  EXPECT_FALSE(IsOpen(shell));
  EXPECT_EQ(1, backend_.CountCalls("open 100 chrome://extensions"));
}

// Closed on what the downloads popup closes on.
TEST_F(ExtensionsPopupTest, ASpaceSwitchClosesIt) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  ASSERT_TRUE(IsOpen(shell));
  SpaceKey(100, 2);
  EXPECT_FALSE(IsOpen(shell));
}

// Mac ExtensionManager.swift:300-310 (the manager is the window's, so the
// profile's): the row of a Space of another profile has that profile's list,
// and so has the popup opened there.
TEST_F(ExtensionsPopupTest, ItListsThePresentedProfilesExtensions) {
  const ShellId shell = StartWithAlphaAndBeta();
  SpaceKey(100, 2);
  ASSERT_EQ(instances_.requested_profiles.size(), 1u);
  backend_.extensions_json[200] = List({Row(kC, "Gamma", false, -1)});
  framework_.RequestedBrowser(200, 1, "Work");
  host_.RunTasks();
  ClickButton(shell);
  const std::string open = LastOpen(shell);
  EXPECT_NE(std::string::npos, open.find("Gamma")) << open;
  EXPECT_EQ(std::string::npos, open.find("Alpha")) << open;
}

// The shell page keeps the row shown while the popup is open (Mac
// SidebarViewController.swift:668-672, :688-692).
TEST_F(ExtensionsPopupTest, ThePageIsToldWhileThePopupIsOpen) {
  const ShellId shell = StartWithAlphaAndBeta();
  const auto told = [this, shell] {
    std::string last;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell &&
          post.json.find("\"extensions_popup\"") != std::string::npos) {
        last = Member(post.json, "open");
      }
    }
    return last;
  };
  ClickButton(shell);
  EXPECT_EQ("true", told());
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  EXPECT_EQ("false", told());
  ClickButton(shell);
  OutsidePress(shell, 600, 400);
  EXPECT_EQ("false", told());
  ClickButton(shell);
  Overlay(shell, "button", ",\"button\":\"manage\"");
  EXPECT_EQ("false", told());
}

// --- presses on an extension ------------------------------------------------

// One row whose action is disabled on the active tab (the header's
// `enabled` false: "a click must fall back to ShowExtensionContextMenu").
std::string DisabledRow(const char* id, const char* name) {
  std::string row = Row(id, name, true, 1);
  const std::string on = "\"enabled\":true";
  row.replace(row.find(on), on.size(), "\"enabled\":false");
  return row;
}

class ExtensionPressTest : public ExtensionsPopupTest {
 protected:
  // A left click on a pinned icon: its box, and where its menu opens when
  // the action is disabled.
  void Click(ShellId shell,
             const char* extension,
             int x = 180,
             int y = 52,
             int menu_x = 180,
             int menu_y = 76) {
    Page(shell, std::string("{\"v\":1,\"type\":\"extension_action\","
                            "\"extension\":\"") +
                    extension + "\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) +
                    ",\"width\":24,\"height\":24,\"menu_x\":" +
                    std::to_string(menu_x) +
                    ",\"menu_y\":" + std::to_string(menu_y) + "}");
  }
  void RightPress(ShellId shell, const char* extension, int x, int y) {
    Page(shell, std::string("{\"v\":1,\"type\":\"extension_context\","
                            "\"extension\":\"") +
                    extension + "\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) + "}");
  }
  void CellClick(ShellId shell, const char* extension, int x, int y) {
    Overlay(shell, "extension_action",
            std::string(",\"extension\":\"") + extension + "\",\"x\":" +
                std::to_string(x) + ",\"y\":" + std::to_string(y));
  }
  void CellRightPress(ShellId shell, const char* extension, int x, int y) {
    Overlay(shell, "extension_context",
            std::string(",\"extension\":\"") + extension + "\",\"x\":" +
                std::to_string(x) + ",\"y\":" + std::to_string(y));
  }
  // The overlay_open events posted to `shell` since the last call, as a string
  // of 1 (open) and 0.
  std::string OverlayOpens(ShellId shell) {
    std::string opens;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell &&
          post.json.find("\"overlay_open\"") != std::string::npos) {
        opens +=
            post.json.find("\"open\":true") != std::string::npos ? '1' : '0';
      }
    }
    host_.posts.clear();
    return opens;
  }
  // The page's report of the extensions menu button's box.
  void ButtonAt(ShellId shell, int x = 228, int y = 52) {
    Page(shell,
         "{\"v\":1,\"type\":\"extensions_button\",\"x\":" + std::to_string(x) +
             ",\"y\":" + std::to_string(y) + ",\"width\":24,\"height\":24}");
  }
  // ExtensionsButtonRectInShell as "x,y,widthxheight", "none" when false.
  std::string ButtonRect(ShellId shell, int64_t window) {
    int32_t x = -1;
    int32_t y = -1;
    int32_t width = -1;
    int32_t height = -1;
    if (!controller_.ExtensionsButtonRectInShell(shell, window, &x, &y, &width,
                                                 &height)) {
      return "none";
    }
    return std::to_string(x) + "," + std::to_string(y) + "," +
           std::to_string(width) + "x" + std::to_string(height);
  }
  std::string Trigger(ShellId shell,
                      int64_t window,
                      const char* id,
                      const char* rect) {
    return std::to_string(shell) + ":" + std::to_string(window) + ":" + id +
           ":" + rect;
  }
};

// Mac: SideAddressBar.swift:636-640 and PinnedTabViewController.swift:1118-
// 1122: the action runs with the clicked icon's rectangle as the anchor.
TEST_F(ExtensionPressTest, ALeftClickRunsTheActionUnderTheIcon) {
  const ShellId shell = StartWithAlphaAndBeta();
  Click(shell, kA, 180, 52);
  EXPECT_EQ(std::vector<std::string>{Trigger(shell, 100, kA, "180,52,24x24")},
            host_.extension_triggers);
  EXPECT_TRUE(host_.extension_menus.empty());
}

// Mac: SideAddressBar.swift:621-631, PinnedTabViewController.swift:1110-1115:
// the list's `enabled` decides, not the grey look (`grayscale`).
TEST_F(ExtensionPressTest, ADisabledActionOpensItsMenuInstead) {
  backend_.extensions_json[100] =
      List({Row(kA, "Alpha", true, 0), DisabledRow(kB, "Beta")});
  const ShellId shell = Start();
  Click(shell, kB, 206, 52, 206, 76);
  EXPECT_TRUE(host_.extension_triggers.empty());
  EXPECT_EQ(std::vector<std::string>{std::to_string(shell) + ":100:" + kB +
                                     ":206,76"},
            host_.extension_menus);
}

// Chromium's popup closes before the menu
// opens, for a right press and for a disabled action's left press.
TEST_F(ExtensionPressTest, TheMenuClosesThePopupFirst) {
  backend_.extensions_json[100] =
      List({Row(kA, "Alpha", true, 0), DisabledRow(kB, "Beta")});
  const ShellId shell = Start();
  std::vector<std::string> order;
  backend_.on_closing = [&](const std::string& call) {
    order.push_back(call + " before " +
                    std::to_string(host_.extension_menus.size()));
  };
  RightPress(shell, kA, 180, 76);
  Click(shell, kB);
  EXPECT_EQ((std::vector<std::string>{"close_extension_popup 100 before 0",
                                      "close_extension_popup 100 before 1"}),
            order);
  EXPECT_EQ(2u, host_.extension_menus.size());
}

// Mac: SideAddressBar.swift:553-565 (the point the page names: the icon's
// lower left corner in the address row, the pointer in the row above the
// pinned tabs).
TEST_F(ExtensionPressTest, ARightPressOpensTheMenuAtThePoint) {
  const ShellId shell = StartWithAlphaAndBeta();
  RightPress(shell, kA, 180, 76);
  EXPECT_EQ(std::vector<std::string>{std::to_string(shell) + ":100:" + kA +
                                     ":180,76"},
            host_.extension_menus);
  ASSERT_EQ(1u, host_.menu_requests.size());
  EXPECT_NE(0u, host_.menu_requests[0].id);
  EXPECT_NE(nullptr, host_.menu_requests[0].closed);
  EXPECT_TRUE(host_.extension_triggers.empty());
}

// A Linux choice: an id the window does not list, and a
// press while no instance is presented, are refused.
TEST_F(ExtensionPressTest, AnUnlistedIdOrNoInstanceIsRefused) {
  const ShellId shell = StartWithAlphaAndBeta();
  Click(shell, kC);
  RightPress(shell, kC, 1, 1);
  Click(shell, "");
  // A Space whose Browser has not come: nothing is presented.
  SpaceKey(100, 2);
  Click(shell, kA);
  RightPress(shell, kA, 1, 1);
  EXPECT_TRUE(host_.extension_triggers.empty());
  EXPECT_TRUE(host_.extension_menus.empty());
}

// Mac: ExtensionManager.swift:300-310: the window's presented Space's profile.
TEST_F(ExtensionPressTest, AnotherProfilesSpaceActsOnItsOwnBrowser) {
  const ShellId shell = StartWithAlphaAndBeta();
  SpaceKey(100, 2);
  backend_.extensions_json[200] = List({Row(kC, "Gamma", true, 0)});
  framework_.RequestedBrowser(200, 1, "Work");
  host_.RunTasks();
  Click(shell, kA);  // Not in this profile's list.
  Click(shell, kC);
  RightPress(shell, kC, 5, 6);
  EXPECT_EQ(std::vector<std::string>{Trigger(shell, 200, kC, "180,52,24x24")},
            host_.extension_triggers);
  EXPECT_EQ(
      std::vector<std::string>{std::to_string(shell) + ":200:" + kC + ":5,6"},
      host_.extension_menus);
}

// Mac: ExtensionManager.swift:300-310 (each window acts on its own
// presented Browser).
TEST_F(ExtensionPressTest, TwoWindowsEachActOnTheirOwn) {
  const ShellId a = StartWithAlphaAndBeta();
  backend_.extensions_json[300] = List({Row(kB, "Beta", true, 0)});
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(b);
  host_.RunTasks();
  ASSERT_NE(a, b);
  Click(b, kA);  // Window b does not list Alpha.
  Click(b, kB);
  Click(a, kB);
  EXPECT_EQ((std::vector<std::string>{Trigger(b, 300, kB, "180,52,24x24"),
                                      Trigger(a, 100, kB, "180,52,24x24")}),
            host_.extension_triggers);
}

// Mac: ExtensionList.swift:240-262: the popup is dismissed first and the
// action anchors at the extensions menu button (the cell dies with it).
TEST_F(ExtensionPressTest, ACellClosesThePopupFirstAndAnchorsAtTheButton) {
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell, 228, 52);
  ASSERT_TRUE(IsOpen(shell));
  bool open_at_trigger = true;
  host_.on_extension_trigger = [&] { open_at_trigger = IsOpen(shell); };
  CellClick(shell, kB, 300, 140);
  EXPECT_FALSE(open_at_trigger);
  EXPECT_FALSE(IsOpen(shell));
  EXPECT_EQ(std::vector<std::string>{Trigger(shell, 100, kB, "228,52,24x24")},
            host_.extension_triggers);
}

// Mac: ExtensionList.swift:246-250, :271-277: a disabled cell's left click and
// a cell's right press open the menu at the pointer; the popup stays.
TEST_F(ExtensionPressTest, ACellsMenuOpensAtThePointerAndThePopupStays) {
  backend_.extensions_json[100] =
      List({Row(kA, "Alpha", true, 0), DisabledRow(kB, "Beta")});
  const ShellId shell = Start();
  controller_.OnOverlayReady(shell);
  ClickButton(shell);
  CellClick(shell, kB, 300, 140);
  CellRightPress(shell, kA, 310, 150);
  EXPECT_TRUE(IsOpen(shell));
  EXPECT_TRUE(host_.extension_triggers.empty());
  EXPECT_EQ((std::vector<std::string>{
                std::to_string(shell) + ":100:" + kB + ":300,140",
                std::to_string(shell) + ":100:" + kA + ":310,150"}),
            host_.extension_menus);
  // An unlisted id from the popup is refused too.
  CellClick(shell, kC, 1, 1);
  CellRightPress(shell, kC, 1, 1);
  EXPECT_EQ(2u, host_.extension_menus.size());
  EXPECT_TRUE(host_.extension_triggers.empty());
  EXPECT_TRUE(IsOpen(shell));
}

// The page keeps the sidebar it shows over the web content while the menu is
// open, as it does for a menu of the overlay. The completion is all that is
// told of the end: it is the same for a chosen row and for none.
TEST_F(ExtensionPressTest, ThePageHearsWhenTheMenuOpensAndCloses) {
  const ShellId shell = StartWithAlphaAndBeta();
  host_.posts.clear();
  RightPress(shell, kA, 180, 76);
  EXPECT_EQ("1", OverlayOpens(shell));
  ASSERT_EQ(1u, host_.menu_requests.size());
  // A newer menu replaces it: one is open all along.
  RightPress(shell, kB, 204, 76);
  ASSERT_EQ(2u, host_.menu_requests.size());
  host_.menu_requests[0].closed(host_.menu_requests[0].id);
  EXPECT_EQ("", OverlayOpens(shell));
  // A page that loads again starts with none open.
  controller_.OnShellPageReady(shell);
  EXPECT_EQ("1", OverlayOpens(shell));
  host_.menu_requests[1].closed(host_.menu_requests[1].id);
  EXPECT_EQ("0", OverlayOpens(shell));
  controller_.OnShellPageReady(shell);
  EXPECT_EQ("", OverlayOpens(shell));
}

TEST_F(ExtensionPressTest, AMenuThatClosesAtOnceLeavesThePageWithNoneOpen) {
  const ShellId shell = StartWithAlphaAndBeta();
  host_.posts.clear();
  host_.close_menus_at_once = true;
  RightPress(shell, kA, 180, 76);
  EXPECT_EQ("10", OverlayOpens(shell));
}

TEST_F(ExtensionPressTest, TheOverlayOpeningOverTheMenuIsNoChangeForThePage) {
  const ShellId shell = StartWithAlphaAndBeta();
  host_.posts.clear();
  RightPress(shell, kA, 180, 76);
  ASSERT_EQ(1u, host_.menu_requests.size());
  ClickButton(shell, 228, 52);
  host_.menu_requests[0].closed(host_.menu_requests[0].id);
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  EXPECT_EQ("10", OverlayOpens(shell));
}

// Windows: phi_shell_window.cc:4621-4623, :6860-6874: Phi's
// own overlay opening closes Chromium's popup and the menu first.
TEST_F(ExtensionPressTest, AnOverlayOpeningClosesThePopupAndTheMenuFirst) {
  const ShellId shell = StartWithAlphaAndBeta();
  RightPress(shell, kA, 180, 76);
  ASSERT_EQ(1u, host_.menu_requests.size());
  const std::string cancel =
      "cancel_extension_menu 100 " + std::to_string(host_.menu_requests[0].id);
  std::vector<std::string> order;
  backend_.on_closing = [&](const std::string& call) {
    if (call == "close_extension_popup 100" || call == cancel) {
      order.push_back(call + " after " +
                      std::to_string(host_.overlay_log.size()));
    }
  };
  const size_t shows = host_.overlay_log.size();
  ClickButton(shell);  // The extensions popup.
  ASSERT_TRUE(IsOpen(shell));
  EXPECT_EQ((std::vector<std::string>{
                "close_extension_popup 100 after " + std::to_string(shows),
                cancel + " after " + std::to_string(shows)}),
            order);
}

TEST_F(ExtensionPressTest, EveryKindOfOverlayClosesThePopupFirst) {
  const ShellId shell = StartWithAlphaAndBeta();
  const auto closes = [this] {
    return backend_.CountClosing("close_extension_popup 100");
  };
  int before = closes();
  Page(shell,
       "{\"v\":1,\"type\":\"app_menu\",\"x\":8,\"y\":52,"
       "\"width\":24,\"height\":24}");
  EXPECT_EQ(before + 1, closes()) << "app menu";
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  before = closes();
  Page(shell,
       "{\"v\":1,\"type\":\"address_panel\",\"text\":\"\","
       "\"x\":0,\"y\":0,\"width\":0}");
  EXPECT_EQ(before + 1, closes()) << "address panel";
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  before = closes();
  Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":5,\"y\":500}");
  EXPECT_EQ(before + 1, closes()) << "a context menu";
}

// Windows: phi_browser_host.cc:687, :768: the Space left closes its popup and
// its menu.
TEST_F(ExtensionPressTest, ASpaceSwitchClosesThemForTheSpaceLeft) {
  const ShellId shell = StartWithAlphaAndBeta();
  RightPress(shell, kA, 180, 76);
  ASSERT_EQ(1u, host_.menu_requests.size());
  const uint64_t request = host_.menu_requests[0].id;
  backend_.closing_calls.clear();
  SpaceKey(100, 2);
  EXPECT_EQ(1, backend_.CountClosing("close_extension_popup 100"));
  EXPECT_EQ(1, backend_.CountClosing("cancel_extension_menu 100 " +
                                     std::to_string(request)));
}

// Mac: the shared ShowExtensionContextMenu's completion (phi_framework_api.h,
// rule 49): `closed` comes once per
// request; the client forgets the request then, so nothing is cancelled
// after it; a newer menu replaces the request it keeps.
TEST_F(ExtensionPressTest, EachMenuHasItsRequestAndItsCloseIsHandled) {
  const ShellId shell = StartWithAlphaAndBeta();
  RightPress(shell, kA, 180, 76);
  RightPress(shell, kB, 206, 76);
  ASSERT_EQ(2u, host_.menu_requests.size());
  const FakeShellHost::MenuRequest first = host_.menu_requests[0];
  const FakeShellHost::MenuRequest second = host_.menu_requests[1];
  EXPECT_NE(first.id, second.id);
  first.closed(first.id);  // The replaced one: the newer one stays open.
  backend_.closing_calls.clear();
  ClickButton(shell);
  EXPECT_EQ(1, backend_.CountClosing("cancel_extension_menu 100 " +
                                     std::to_string(second.id)));
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  second.closed(second.id);
  second.closed(second.id);  // A second completion changes nothing.
  backend_.closing_calls.clear();
  ClickButton(shell);
  EXPECT_EQ(1u, backend_.closing_calls.size());  // The popup's close only.
}

// Choice: a completion after the window is gone is dropped.
TEST_F(ExtensionPressTest, AMenuClosedAfterItsWindowIsGoneIsHarmless) {
  const ShellId shell = StartWithAlphaAndBeta();
  RightPress(shell, kA, 180, 76);
  ASSERT_EQ(1u, host_.menu_requests.size());
  const FakeShellHost::MenuRequest menu = host_.menu_requests[0];
  controller_.OnShellClosed(shell);
  menu.closed(menu.id);
}

// Answered from the
// box the page last reported whenever the button is laid out, also while the
// row is faded out (Mac's notice anchors at it then too); no framework call.
TEST_F(ExtensionPressTest, TheButtonsRectIsTheBoxThePageReported) {
  const ShellId shell = StartWithAlphaAndBeta();
  EXPECT_EQ("none", ButtonRect(shell, 100));  // Never reported.
  ButtonAt(shell, 228, 52);
  backend_.calls.clear();
  backend_.closing_calls.clear();
  EXPECT_EQ("228,52,24x24", ButtonRect(shell, 100));
  EXPECT_TRUE(backend_.calls.empty());
  EXPECT_TRUE(backend_.closing_calls.empty());
  EXPECT_EQ("none", ButtonRect(shell, 999));  // Not this window's instance.
  EXPECT_EQ("none", ButtonRect(shell + 100, 100));
  ButtonAt(shell, 240, 52);
  EXPECT_EQ("240,52,24x24", ButtonRect(shell, 100));
}

TEST_F(ExtensionPressTest, ThePlaceholderWindowHasNoButton) {
  const ShellId shell = StartWithAlphaAndBeta();
  ButtonAt(shell);
  controller_.OnPlaceholderModeChanged(100, true);
  host_.RunTasks();
  EXPECT_EQ("none", ButtonRect(shell, 100));
}

TEST_F(ExtensionPressTest, TwoWindowsAnswerTheirOwnButton) {
  const ShellId a = StartWithAlphaAndBeta();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(b);
  host_.RunTasks();
  ButtonAt(a, 228, 52);
  ButtonAt(b, 300, 60);
  EXPECT_EQ("228,52,24x24", ButtonRect(a, 100));
  EXPECT_EQ("300,60,24x24", ButtonRect(b, 300));
  EXPECT_EQ("none", ButtonRect(a, 300));
}

// Windows: phi_shell_window.cc:2603-2620: a row of the "..." menu's Extensions
// submenu runs the action anchored at the "..." button; the page names the
// button's box and the menu opens 2 below it, its left edge on the button's.
TEST_F(ExtensionPressTest, AMenuRowRunsTheActionUnderTheMoreButton) {
  const ShellId shell = StartWithAlphaAndBeta();
  Page(shell,
       "{\"v\":1,\"type\":\"app_menu\",\"x\":8,\"y\":52,"
       "\"width\":24,\"height\":24}");
  const std::string open = LastOverlay(shell, "\"kind\":\"menu\"");
  ASSERT_NE(std::string::npos, open.find("\"x\":8,\"y\":78")) << open;
  const std::string menu = std::to_string(OverlayId(open));
  const auto choose = [&](const std::string& item) {
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" + menu + ",\"item\":\"" +
                item + "\"}")
                   .c_str());
    host_.RunTasks();
  };
  choose(std::string("app_extension:") + kA);
  EXPECT_EQ(std::vector<std::string>{Trigger(shell, 100, kA, "8,52,24x24")},
            host_.extension_triggers);
  EXPECT_TRUE(host_.extension_menus.empty());
}

// Windows: phi_app_menu.cc:762-803 (the rows are the window's list); a row's
// id that is not listed any more runs nothing.
TEST_F(ExtensionPressTest, AMenuRowOfAnExtensionGoneRunsNothing) {
  const ShellId shell = StartWithAlphaAndBeta();
  Page(shell,
       "{\"v\":1,\"type\":\"app_menu\",\"x\":8,\"y\":52,"
       "\"width\":24,\"height\":24}");
  const std::string open = LastOverlay(shell, "\"kind\":\"menu\"");
  const std::string menu = std::to_string(OverlayId(open));
  backend_.extensions_json[100] = List({Row(kB, "Beta", true, 0)});
  controller_.OnExtensionsChanged(100);
  controller_.OnOverlayMessage(shell,
                               ("{\"v\":1,\"type\":\"choose\",\"id\":" + menu +
                                ",\"item\":\"app_extension:" + kA + "\"}")
                                   .c_str());
  host_.RunTasks();
  EXPECT_TRUE(host_.extension_triggers.empty());
}

// A Linux choice, after Chromium's toolbar button
// (toolbar_action_view.cc:267-302): a press while the popup shows closes it
// and its release does not open it again. The 2 s and 1 s windows are a
// Linux choice. Here the
// framework closes the popup when the press activates the shell; the click
// that follows within a second of that is taken (seen on x64: the popup takes
// the keyboard about 60 ms after the action runs, the click comes about 60 ms
// after the activation).
class ExtensionToggleTest : public ExtensionPressTest {
 protected:
  ExtensionToggleTest() {
    controller_.SetClock([this] { return now_; });
  }
  int64_t now_ = 1000;
};

TEST_F(ExtensionToggleTest, AClickThatClosedThePopupOpensNone) {
  const ShellId shell = StartWithAlphaAndBeta();
  Click(shell, kA);
  controller_.OnShellDeactivated(shell);  // The popup took the keyboard.
  now_ += 3000;
  controller_.OnShellActivated(shell);  // The press closed it.
  now_ += 60;
  Click(shell, kA);
  EXPECT_EQ(1u, host_.extension_triggers.size());
  // The next click opens it again.
  now_ += 2000;
  Click(shell, kA);
  EXPECT_EQ(2u, host_.extension_triggers.size());
}

TEST_F(ExtensionToggleTest, AClickLongAfterThePopupClosedOpensIt) {
  const ShellId shell = StartWithAlphaAndBeta();
  Click(shell, kA);
  controller_.OnShellDeactivated(shell);
  controller_.OnShellActivated(shell);  // Escape closed it.
  now_ += 1500;
  Click(shell, kA);
  EXPECT_EQ(2u, host_.extension_triggers.size());
}

TEST_F(ExtensionToggleTest, AnotherExtensionsClickIsNotTaken) {
  const ShellId shell = StartWithAlphaAndBeta();
  Click(shell, kA);
  controller_.OnShellDeactivated(shell);
  controller_.OnShellActivated(shell);
  now_ += 60;
  Click(shell, kB);
  EXPECT_EQ(2u, host_.extension_triggers.size());
}

// An action without a popup takes no keyboard: a later deactivation (another
// application) is not its popup's, and the click that comes back is not
// taken.
TEST_F(ExtensionToggleTest, ADeactivationLongAfterTheActionIsNoPopup) {
  const ShellId shell = StartWithAlphaAndBeta();
  Click(shell, kA);
  now_ += 5000;
  controller_.OnShellDeactivated(shell);
  controller_.OnShellActivated(shell);
  now_ += 60;
  Click(shell, kA);
  EXPECT_EQ(2u, host_.extension_triggers.size());
}

// A Linux choice: the popup the client closes itself before its own
// overlay opens is not a press on the icon; the framework may give the shell
// the keyboard back inside that call.
TEST_F(ExtensionToggleTest, ThePopupTheClientClosedLeavesTheNextClickAnOpen) {
  const ShellId shell = StartWithAlphaAndBeta();
  Click(shell, kA);
  controller_.OnShellDeactivated(shell);
  backend_.on_closing = [&](const std::string& call) {
    if (call == "close_extension_popup 100") {
      controller_.OnShellActivated(shell);
    }
  };
  ClickButton(shell);  // The extensions popup opens; Chromium's closes.
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  now_ += 60;
  Click(shell, kA);
  EXPECT_EQ(2u, host_.extension_triggers.size());
}

// --- the Website section ---------------------------------------------------
//
// Mac ExtensionList.swift:87, :136-186, :559-651; Windows
// phi_shell_window.cc:6548-6619; the framework's SiteMenuJson and
// ClearActiveSiteData (phi_framework_api.h).

std::string SiteMenu(const std::string& security,
                     const std::string& url = "http://127.0.0.1:8080/a?b=1") {
  return "{\"url\":\"" + url + "\",\"security\":\"" + security +
         "\",\"hasCertificate\":false}";
}

class SiteInfoTest : public ExtensionsPopupTest {
 protected:
  // The popup of `shell` opened over a page the framework calls `security`.
  ShellId OpenWith(const std::string& security) {
    backend_.site_menu_json[100] = SiteMenu(security);
    const ShellId shell = StartWithAlphaAndBeta();
    ClickButton(shell);
    EXPECT_TRUE(IsOpen(shell));
    return shell;
  }
  void SettingsRow(ShellId shell, int x = 250, int y = 140) {
    Overlay(shell, "site_settings",
            ",\"x\":" + std::to_string(x) + ",\"y\":" + std::to_string(y));
  }
  std::string LastMenuOpen(ShellId shell) {
    return LastOverlay(shell, "\"kind\":\"menu\"");
  }
  void Choose(ShellId shell, const std::string& item) {
    const std::string open = LastMenuOpen(shell);
    ASSERT_NE(0u, OverlayId(open));
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" +
                std::to_string(OverlayId(open)) + ",\"item\":\"" + item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  uint32_t MenuId(ShellId shell) { return OverlayId(LastMenuOpen(shell)); }
  void DismissMenu(ShellId shell, const std::string& reason) {
    controller_.OnOverlayMessage(
        shell,
        ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
         std::to_string(MenuId(shell)) + ",\"reason\":\"" + reason + "\"}")
            .c_str());
    host_.RunTasks();
  }
  bool Closed(ShellId shell, uint32_t id) {
    for (const auto& post : port_.posts) {
      if (post.shell == shell && IsOverlayClose(post.json, id)) {
        return true;
      }
    }
    return false;
  }
  // The page changed under the open popup: the framework's snapshot of the
  // window, as the address row learns of it.
  void PageChanged(int64_t window, const std::string& url) {
    TabsSnapshot snapshot;
    snapshot.nav.url = url;
    ViewOf view(window, snapshot);
    controller_.OnWindowChanged(view.view,
                                phi_framework::WindowChangeReason::kNavigation);
    host_.RunTasks();
  }
};

TEST_F(SiteInfoTest, ThePopupOpensWithTheSectionOfThePresentedBrowsersPage) {
  backend_.site_menu_json[100] = SiteMenu("insecure");
  const ShellId shell = StartWithAlphaAndBeta();
  backend_.calls.clear();
  ClickButton(shell);
  EXPECT_EQ(1, backend_.CountCalls("site_menu 100"));
  EXPECT_NE(std::string::npos, LastOpen(shell).find("\"site\":\"insecure\""))
      << LastOpen(shell);
}

TEST_F(SiteInfoTest, EachOfTheFourValuesIsSent) {
  const ShellId shell = StartWithAlphaAndBeta();
  for (const char* value : {"secure", "partial", "insecure", "unknown"}) {
    backend_.site_menu_json[100] = SiteMenu(value);
    ClickButton(shell);
    ASSERT_TRUE(IsOpen(shell)) << value;
    EXPECT_NE(std::string::npos,
              LastOpen(shell).find(std::string("\"site\":\"") + value + "\""))
        << LastOpen(shell);
    Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  }
}

// Mac shouldShowSecuritySection: chrome:// and phi:// pages have none; a
// framework that says nothing usable gives none either.
TEST_F(SiteInfoTest, NoSectionWhenTheFrameworkGivesNoState) {
  const ShellId shell = StartWithAlphaAndBeta();
  for (const char* json : {"{\"url\":\"chrome://version/\",\"security\":\"\"}",
                           "{\"url\":\"http://a.test/\"}", "{", ""}) {
    backend_.site_menu_json[100] = json;
    ClickButton(shell);
    ASSERT_TRUE(IsOpen(shell)) << json;
    EXPECT_EQ(std::string::npos, LastOpen(shell).find("\"site\"")) << json;
    Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  }
}

TEST_F(SiteInfoTest, AnotherWindowsPopupAsksItsOwnBrowser) {
  backend_.site_menu_json[100] = SiteMenu("secure");
  backend_.site_menu_json[300] = SiteMenu("insecure");
  backend_.extensions_json[300] = List({Row(kB, "Beta", false, -1)});
  const ShellId a = StartWithAlphaAndBeta();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(b);
  controller_.OnOverlayReady(b);
  host_.RunTasks();
  ClickButton(b);
  EXPECT_NE(std::string::npos, LastOpen(b).find("\"site\":\"insecure\""));
  ClickButton(a);
  EXPECT_NE(std::string::npos, LastOpen(a).find("\"site\":\"secure\""));
}

// Mac's menu opens beside the row with the popover still under it
// (ExtensionList.swift:664-667).
TEST_F(SiteInfoTest, TheSettingsRowOpensTheMenuAtThePointAndTheItemsInOrder) {
  const ShellId shell = OpenWith("secure");
  const uint32_t popup = OpenId(shell);
  SettingsRow(shell, 250, 140);
  EXPECT_TRUE(IsOpen(shell));
  const std::string menu = LastMenuOpen(shell);
  ASSERT_FALSE(menu.empty());
  EXPECT_NE(std::string::npos, menu.find("\"x\":250,\"y\":140")) << menu;
  EXPECT_NE(std::string::npos, menu.find("\"over\":" + std::to_string(popup)))
      << menu;
  const size_t cookie = menu.find("Clear Cookie");
  const size_t cache = menu.find("Clear Cache");
  const size_t more = menu.find("More Settings");
  ASSERT_NE(std::string::npos, cookie) << menu;
  ASSERT_NE(std::string::npos, cache) << menu;
  ASSERT_NE(std::string::npos, more) << menu;
  EXPECT_LT(cookie, cache);
  EXPECT_LT(cache, more);
  EXPECT_NE(std::string::npos, menu.find("\"separator\":true")) << menu;
  EXPECT_FALSE(Closed(shell, popup));
}

// No flash: the overlay is never hidden on the way; it grows
// to the client area, where the menu's backdrop takes every press, with the
// popup drawn in its place.
TEST_F(SiteInfoTest, ThePopupIsNeverHiddenWhileTheMenuComesAndGoes) {
  const ShellId shell = OpenWith("secure");
  ASSERT_FALSE(port_.shows.empty());
  const OverlayRect box = port_.shows.back().rect;
  const size_t hides = port_.hides.size();
  SettingsRow(shell);
  ASSERT_FALSE(port_.shows.empty());
  // The client area (OverlayManager::FullArea; the host cuts it).
  EXPECT_EQ((OverlayRect{0, 0, 100000, 100000}), port_.shows.back().rect);
  EXPECT_TRUE(port_.shows.back().focus);
  DismissMenu(shell, "escape");
  EXPECT_EQ(box, port_.shows.back().rect);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(hides, port_.hides.size());
}

// Escape and a press anywhere (on the popup or outside both) end the menu
// only: Mac calls the popover's dismiss from a chosen item alone
// (ExtensionList.swift:634-638); NSMenu takes the key and the press.
TEST_F(SiteInfoTest, EscapeOrAPressEndsTheMenuAndThePopupStays) {
  for (const char* reason : {"escape", "outside"}) {
    const ShellId shell = OpenWith("secure");
    const uint32_t popup = OpenId(shell);
    SettingsRow(shell);
    const uint32_t menu = MenuId(shell);
    ASSERT_NE(0u, menu) << reason;
    backend_.calls.clear();
    DismissMenu(shell, reason);
    EXPECT_TRUE(IsOpen(shell)) << reason;
    EXPECT_EQ(popup, OpenId(shell)) << reason;
    EXPECT_TRUE(Closed(shell, menu)) << reason;
    EXPECT_FALSE(Closed(shell, popup)) << reason;
    EXPECT_EQ(0, backend_.CountCalls("clear_site")) << reason;
    // The Settings row opens it again.
    SettingsRow(shell);
    EXPECT_NE(menu, MenuId(shell)) << reason;
    Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
    EXPECT_FALSE(IsOpen(shell)) << reason;
  }
}

// The popup ending by any other way takes its menu with it, and the menu's
// items do nothing then.
TEST_F(SiteInfoTest, ThePopupEndingTakesItsMenu) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  const uint32_t menu = MenuId(shell);
  controller_.overlay().SetContentArea(shell, {0, 0, 900, 600});
  EXPECT_FALSE(IsOpen(shell));
  EXPECT_TRUE(Closed(shell, menu));
  backend_.calls.clear();
  Choose(shell, "cookie");
  EXPECT_EQ(0, backend_.CountCalls("clear_site"));
}

TEST_F(SiteInfoTest, ClearCookieClearsTheCookiesOfThePresentedBrowserOnly) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  backend_.calls.clear();
  Choose(shell, "cookie");
  EXPECT_EQ(1, backend_.CountCalls("clear_site"));
  EXPECT_EQ(1, backend_.CountCalls("clear_site 100 cookies"));
  EXPECT_EQ(0, backend_.CountCalls("open "));
  EXPECT_FALSE(IsOpen(shell));
}

TEST_F(SiteInfoTest, ClearCacheClearsTheCache) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  backend_.calls.clear();
  Choose(shell, "cache");
  EXPECT_EQ(1, backend_.CountCalls("clear_site"));
  EXPECT_EQ(1, backend_.CountCalls("clear_site 100 cache"));
}

TEST_F(SiteInfoTest, MoreSettingsOpensTheSiteDetailsOfTheOriginInANewTab) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  backend_.calls.clear();
  Choose(shell, "more");
  EXPECT_EQ(1, backend_.CountCalls(
                   "open 100 chrome://settings/content/siteDetails?site="
                   "http%3A%2F%2F127.0.0.1%3A8080"));
  EXPECT_EQ(0, backend_.CountCalls("clear_site"));
}

// The framework's word wins over what the client saw when the popup opened.
TEST_F(SiteInfoTest, MoreSettingsReadsThePageAtTheMomentOfThePress) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  backend_.site_menu_json[100] = SiteMenu("secure", "https://b.test:9443/x");
  backend_.calls.clear();
  Choose(shell, "more");
  EXPECT_EQ(1, backend_.CountCalls(
                   "open 100 chrome://settings/content/siteDetails?site="
                   "https%3A%2F%2Fb.test%3A9443"));
}

TEST_F(SiteInfoTest, AFalseAnswerOfAClearDoesNothingMore) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  backend_.clear_site_succeeds = false;
  backend_.calls.clear();
  Choose(shell, "cookie");
  EXPECT_EQ(1, backend_.CountCalls("clear_site"));
  EXPECT_EQ(0, backend_.CountCalls("open "));
  EXPECT_FALSE(IsOpen(shell));
}

// A page that has no section (the framework said so) is not asked about.
TEST_F(SiteInfoTest, ASettingsPressWithoutASectionOpensNothing) {
  backend_.site_menu_json[100] = SiteMenu("");
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  SettingsRow(shell);
  EXPECT_TRUE(IsOpen(shell));
  EXPECT_TRUE(LastMenuOpen(shell).empty());
}

TEST_F(SiteInfoTest, ADismissedMenuClearsNothing) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  backend_.calls.clear();
  controller_.OnOverlayMessage(shell,
                               ("{\"v\":1,\"type\":\"dismiss\",\"id\":" +
                                std::to_string(OverlayId(LastMenuOpen(shell))) +
                                ",\"reason\":\"escape\"}")
                                   .c_str());
  host_.RunTasks();
  EXPECT_EQ(0, backend_.CountCalls("clear_site"));
  EXPECT_EQ(0, backend_.CountCalls("open "));
}

// A Space switch between the press and the item: the menu is gone with it
// (the Browser the menu was opened for is not the one presented).
TEST_F(SiteInfoTest, AnItemOfAMenuOfAnotherBrowserActsOnNothing) {
  const ShellId shell = OpenWith("secure");
  SettingsRow(shell);
  SpaceKey(100, 2);  // Work's Browser is asked for: nothing presented.
  backend_.calls.clear();
  Choose(shell, "cookie");
  EXPECT_EQ(0, backend_.CountCalls("clear_site"));
}

TEST_F(SiteInfoTest, ThePageChangingUnderTheOpenPopupSendsTheNewState) {
  const ShellId shell = OpenWith("secure");
  const size_t before = port_.posts.size();
  backend_.site_menu_json[100] = SiteMenu("insecure", "http://a.test/");
  PageChanged(100, "http://a.test/");
  ASSERT_GT(port_.posts.size(), before);
  const std::string post = LastOverlay(shell, "\"type\":\"extensions_site\"");
  EXPECT_NE(std::string::npos, post.find("\"site\":\"insecure\"")) << post;
  // The same state again sends nothing.
  const size_t again = port_.posts.size();
  PageChanged(100, "http://a.test/other");
  EXPECT_EQ(again, port_.posts.size());
  // A chrome:// page takes the section away.
  backend_.site_menu_json[100] = SiteMenu("", "chrome://version/");
  PageChanged(100, "chrome://version/");
  EXPECT_NE(
      std::string::npos,
      LastOverlay(shell, "\"type\":\"extensions_site\"").find("\"site\":\"\""));
}

// --- the certificate row ---------------------------------------------------
//
// Mac ExtensionList.swift:146-158, :188-190, :480-535; the framework's
// hasCertificate, its Linux key certificateValid and
// ShowActiveSiteCertificate (phi_framework_api.h).

std::string CertificateMenu(const std::string& security,
                            bool has_certificate,
                            bool valid) {
  return std::string("{\"url\":\"https://127.0.0.1:8443/\",\"security\":\"") +
         security +
         "\",\"hasCertificate\":" + (has_certificate ? "true" : "false") +
         ",\"certificateValid\":" + (valid ? "true" : "false") + "}";
}

class SiteCertificateTest : public SiteInfoTest {
 protected:
  ShellId OpenWithCertificate(bool valid) {
    backend_.site_menu_json[100] = CertificateMenu("insecure", true, valid);
    const ShellId shell = StartWithAlphaAndBeta();
    ClickButton(shell);
    EXPECT_TRUE(IsOpen(shell));
    return shell;
  }
  void CertificateRowPressed(ShellId shell) {
    Overlay(shell, "site_certificate", "");
  }
};

TEST_F(SiteCertificateTest, ThePopupOpensWithTheRowOfThePagesCertificate) {
  const ShellId shell = StartWithAlphaAndBeta();
  backend_.site_menu_json[100] = CertificateMenu("secure", true, true);
  ClickButton(shell);
  EXPECT_NE(std::string::npos,
            LastOpen(shell).find("\"certificate\":\"valid\""))
      << LastOpen(shell);
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  backend_.site_menu_json[100] = CertificateMenu("insecure", true, false);
  ClickButton(shell);
  EXPECT_NE(std::string::npos,
            LastOpen(shell).find("\"certificate\":\"invalid\""))
      << LastOpen(shell);
  Overlay(shell, "dismiss", ",\"reason\":\"escape\"");
  // No certificate (a plain http page): no row.
  backend_.site_menu_json[100] = CertificateMenu("partial", false, false);
  ClickButton(shell);
  EXPECT_EQ(std::string::npos, LastOpen(shell).find("\"certificate\""))
      << LastOpen(shell);
}

// The overlay holds one item at a time, and
// the viewer opens over the page, so the popup goes first.
TEST_F(SiteCertificateTest,
       APressClosesThePopupThenShowsThePresentedCertificate) {
  const ShellId shell = OpenWithCertificate(false);
  bool open_at_call = true;
  backend_.on_show_certificate = [&] { open_at_call = IsOpen(shell); };
  backend_.calls.clear();
  CertificateRowPressed(shell);
  EXPECT_EQ(1, backend_.CountCalls("show_certificate"));
  EXPECT_EQ(1, backend_.CountCalls("show_certificate 100"));
  EXPECT_FALSE(open_at_call);
  EXPECT_FALSE(IsOpen(shell));
}

TEST_F(SiteCertificateTest, AnotherWindowsRowShowsItsOwnBrowsersCertificate) {
  backend_.site_menu_json[100] = CertificateMenu("secure", true, true);
  backend_.site_menu_json[300] = CertificateMenu("insecure", true, false);
  backend_.extensions_json[300] = List({Row(kB, "Beta", false, -1)});
  StartWithAlphaAndBeta();
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(b);
  controller_.OnOverlayReady(b);
  host_.RunTasks();
  ClickButton(b);
  backend_.calls.clear();
  CertificateRowPressed(b);
  EXPECT_EQ(1, backend_.CountCalls("show_certificate 300"));
  EXPECT_EQ(0, backend_.CountCalls("show_certificate 100"));
}

TEST_F(SiteCertificateTest, AFalseAnswerDoesNothingMore) {
  const ShellId shell = OpenWithCertificate(true);
  backend_.show_certificate_succeeds = false;
  backend_.calls.clear();
  const size_t posts = port_.posts.size();
  CertificateRowPressed(shell);
  EXPECT_EQ(1, backend_.CountCalls("show_certificate 100"));
  EXPECT_EQ(1u, backend_.calls.size()) << backend_.calls.back();
  EXPECT_FALSE(IsOpen(shell));
  EXPECT_TRUE(LastMenuOpen(shell).empty());
  // Nothing opened after the popup went.
  for (size_t i = posts; i < port_.posts.size(); ++i) {
    EXPECT_EQ(std::string::npos, port_.posts[i].json.find("\"type\":\"open\""))
        << port_.posts[i].json;
  }
}

// The page had no certificate when the popup opened: no row, no press.
TEST_F(SiteCertificateTest, APressWithoutARowShowsNothing) {
  backend_.site_menu_json[100] = CertificateMenu("partial", false, false);
  const ShellId shell = StartWithAlphaAndBeta();
  ClickButton(shell);
  backend_.calls.clear();
  CertificateRowPressed(shell);
  EXPECT_EQ(0, backend_.CountCalls("show_certificate"));
  EXPECT_TRUE(IsOpen(shell));
}

TEST_F(SiteCertificateTest, ThePageChangingUnderThePopupSendsTheNewRow) {
  const ShellId shell = OpenWithCertificate(true);
  // The same connection state, another certificate state.
  backend_.site_menu_json[100] = CertificateMenu("insecure", true, false);
  PageChanged(100, "https://127.0.0.1:8443/other");
  const std::string post = LastOverlay(shell, "\"type\":\"extensions_site\"");
  EXPECT_NE(std::string::npos, post.find("\"site\":\"insecure\"")) << post;
  EXPECT_NE(std::string::npos, post.find("\"certificate\":\"invalid\""))
      << post;
  // A page without a certificate takes the row away.
  backend_.site_menu_json[100] = CertificateMenu("insecure", false, false);
  PageChanged(100, "http://a.test/");
  EXPECT_NE(std::string::npos,
            LastOverlay(shell, "\"type\":\"extensions_site\"")
                .find("\"certificate\":\"\""));
}

TEST_F(SiteInfoTest, NothingIsReadForAPageChangeWhileNoPopupIsOpen) {
  backend_.site_menu_json[100] = SiteMenu("secure");
  const ShellId shell = StartWithAlphaAndBeta();
  (void)shell;
  backend_.calls.clear();
  PageChanged(100, "http://a.test/");
  EXPECT_EQ(0, backend_.CountCalls("site_menu"));
}

// --- the Balanced address bar's site menu ---------------------------------
//
// Mac WebContentAddressBarMenu.swift:24-248; the page's `site_menu` message
// carries the button's box; the menu opens with its left edge on the box's
// and 6 below it (:243).

class SiteBarMenuTest : public SiteInfoTest {
 protected:
  void SetUp() override {
    ExtensionsControllerTest::SetUp();
    controller_.SetLayoutMode(LayoutMode::kBalanced);
  }
  ShellId StartBalanced(const std::string& menu_json) {
    backend_.site_menu_json[100] = menu_json;
    return StartWithAlphaAndBeta();
  }
  void PressSiteButton(ShellId shell, int x = 618, int y = 6) {
    Page(shell, "{\"v\":1,\"type\":\"site_menu\",\"x\":" + std::to_string(x) +
                    ",\"y\":" + std::to_string(y) +
                    ",\"width\":24,\"height\":24}");
  }
  // The last site_menu_open event the page was sent: "true", "false" or "".
  std::string Told(ShellId shell) {
    std::string last;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell &&
          post.json.find("\"site_menu_open\"") != std::string::npos) {
        last = Member(post.json, "open");
      }
    }
    return last;
  }
  // The text of the last state slice "always_show_url_path" sent, "" for none.
  std::string PathSlice(ShellId shell) {
    std::string last;
    for (const FakeShellHost::Post& post : host_.posts) {
      if (post.shell == shell &&
          post.json.find("\"always_show_url_path\"") != std::string::npos) {
        last = Member(Member(post.json, "state"), "always_show_url_path");
      }
    }
    return last;
  }
};

TEST_F(SiteBarMenuTest, TheMenuOpensAtTheButtonsLeftEdgeAndSixBelowIt) {
  const ShellId shell = StartBalanced(CertificateMenu("secure", true, true));
  PressSiteButton(shell, 618, 6);
  const std::string menu = LastMenuOpen(shell);
  ASSERT_FALSE(menu.empty());
  EXPECT_NE(std::string::npos, menu.find("\"x\":618,\"y\":36")) << menu;
  // Site Settings, Always Show URL Path and the connection row; no Share, no
  // content blocking, no Extensions.
  const size_t settings = menu.find("Site Settings");
  const size_t path = menu.find("Always Show URL Path");
  const size_t connection = menu.find("Connection is secure");
  ASSERT_NE(std::string::npos, settings) << menu;
  ASSERT_NE(std::string::npos, path) << menu;
  ASSERT_NE(std::string::npos, connection) << menu;
  EXPECT_LT(settings, path);
  EXPECT_LT(path, connection);
  EXPECT_EQ(std::string::npos, menu.find("Share")) << menu;
  EXPECT_EQ(std::string::npos, menu.find("Extensions")) << menu;
  EXPECT_EQ(std::string::npos, menu.find("blocking")) << menu;
}

TEST_F(SiteBarMenuTest, TheMenuIsReadWhenItOpens) {
  const ShellId shell = StartBalanced(CertificateMenu("secure", true, true));
  backend_.calls.clear();
  PressSiteButton(shell);
  EXPECT_EQ(1, backend_.CountCalls("site_menu 100"));
}

TEST_F(SiteBarMenuTest, APageWithNoConnectionStateHasNoConnectionRow) {
  const ShellId shell = StartBalanced(SiteMenu(""));
  PressSiteButton(shell);
  const std::string menu = LastMenuOpen(shell);
  ASSERT_FALSE(menu.empty());
  EXPECT_EQ(std::string::npos, menu.find("Connection")) << menu;
  EXPECT_EQ(std::string::npos, menu.find("Unknown")) << menu;
}

TEST_F(SiteBarMenuTest, TheSiteSettingsSubmenuHasCacheThenCookie) {
  const ShellId shell = StartBalanced(SiteMenu("secure"));
  PressSiteButton(shell);
  const std::string menu = LastMenuOpen(shell);
  const size_t cache = menu.find("Clear Cache");
  const size_t cookie = menu.find("Clear Cookie");
  const size_t more = menu.find("More Settings");
  ASSERT_NE(std::string::npos, cache) << menu;
  ASSERT_NE(std::string::npos, cookie) << menu;
  ASSERT_NE(std::string::npos, more) << menu;
  EXPECT_LT(cache, cookie);
  EXPECT_LT(cookie, more);
}

TEST_F(SiteBarMenuTest, ThePageIsToldWhileTheMenuIsOpenAndWhenItClosesAnyWay) {
  const ShellId shell = StartBalanced(SiteMenu("secure"));
  EXPECT_EQ("", Told(shell));
  PressSiteButton(shell);
  EXPECT_EQ("true", Told(shell));
  DismissMenu(shell, "escape");
  EXPECT_EQ("false", Told(shell));
  PressSiteButton(shell);
  EXPECT_EQ("true", Told(shell));
  Choose(shell, "cache");
  EXPECT_EQ("false", Told(shell));
}

TEST_F(SiteBarMenuTest, ClearCacheAndCookieAndMoreActOnThePresentedBrowser) {
  const ShellId shell = StartBalanced(SiteMenu("secure"));
  PressSiteButton(shell);
  backend_.calls.clear();
  Choose(shell, "cache");
  EXPECT_EQ(1, backend_.CountCalls("clear_site 100 cache"));
  PressSiteButton(shell);
  Choose(shell, "cookie");
  EXPECT_EQ(1, backend_.CountCalls("clear_site 100 cookies"));
  PressSiteButton(shell);
  Choose(shell, "more");
  EXPECT_EQ(1, backend_.CountCalls(
                   "open 100 chrome://settings/content/siteDetails?site="
                   "http%3A%2F%2F127.0.0.1%3A8080"));
}

// Mac WebContentAddressBarMenu.swift:159-162: More Settings opens a page for
// any address, an empty one too.
TEST_F(SiteBarMenuTest, MoreSettingsOffTheWebOpensTheGeneralSettingsPage) {
  const ShellId shell = StartBalanced(SiteMenu(""));
  for (const char* url : {"chrome://version/", ""}) {
    backend_.site_menu_json[100] = SiteMenu("", url);
    PressSiteButton(shell);
    backend_.calls.clear();
    Choose(shell, "more");
    EXPECT_EQ(1, backend_.CountCalls("open 100 chrome://settings/content"))
        << url;
    EXPECT_EQ(1, backend_.CountCalls("open ")) << url;
  }
}

TEST_F(SiteBarMenuTest, TheConnectionRowShowsTheCertificateWhenThereIsOne) {
  const ShellId shell = StartBalanced(CertificateMenu("secure", true, true));
  PressSiteButton(shell);
  backend_.calls.clear();
  Choose(shell, "security");
  EXPECT_EQ(1, backend_.CountCalls("show_certificate 100"));
}

TEST_F(SiteBarMenuTest, TheConnectionRowOfAPageWithNoCertificateDoesNothing) {
  const ShellId shell = StartBalanced(CertificateMenu("partial", false, false));
  PressSiteButton(shell);
  EXPECT_NE(std::string::npos,
            LastMenuOpen(shell).find("Connection is not fully secure"));
  backend_.calls.clear();
  Choose(shell, "security");
  EXPECT_EQ(0, backend_.CountCalls("show_certificate"));
  EXPECT_EQ("false", Told(shell));
}

TEST_F(SiteBarMenuTest, TheRowFlipsTheSettingAndTheNextMenuShowsTheTick) {
  const ShellId shell = StartBalanced(SiteMenu("secure"));
  std::vector<bool> stored;
  controller_.SetAlwaysShowUrlPathStore([&](bool always) {
    stored.push_back(always);
    controller_.SetAlwaysShowUrlPath(always);
  });
  PressSiteButton(shell);
  EXPECT_EQ(std::string::npos, LastMenuOpen(shell).find("\"checked\":true"))
      << LastMenuOpen(shell);
  Choose(shell, "show_path");
  EXPECT_EQ((std::vector<bool>{true}), stored);
  EXPECT_TRUE(controller_.always_show_url_path());
  EXPECT_EQ("true", PathSlice(shell));
  PressSiteButton(shell);
  EXPECT_NE(std::string::npos, LastMenuOpen(shell).find("\"checked\":true"))
      << LastMenuOpen(shell);
  Choose(shell, "show_path");
  EXPECT_EQ((std::vector<bool>{true, false}), stored);
  EXPECT_FALSE(controller_.always_show_url_path());
  EXPECT_EQ("false", PathSlice(shell));
}

TEST_F(SiteBarMenuTest, TheSettingIsSentToEveryWindowAndToANewOne) {
  const ShellId a = StartBalanced(SiteMenu("secure"));
  backend_.extensions_json[300] = List({Row(kB, "Beta", false, -1)});
  const ShellId b = framework_.ChromiumBrowser(300);
  controller_.OnShellPageReady(b);
  host_.RunTasks();
  controller_.SetAlwaysShowUrlPath(true);
  host_.RunTasks();
  EXPECT_EQ("true", PathSlice(a));
  EXPECT_EQ("true", PathSlice(b));
  // The same value again sends nothing more.
  const size_t posts = host_.posts.size();
  controller_.SetAlwaysShowUrlPath(true);
  EXPECT_EQ(posts, host_.posts.size());
}

TEST_F(SiteBarMenuTest, AMenuOfAnotherBrowserActsOnNothing) {
  const ShellId shell = StartBalanced(SiteMenu("secure"));
  PressSiteButton(shell);
  SpaceKey(100, 2);  // Work's Browser is asked for: nothing presented.
  backend_.calls.clear();
  Choose(shell, "cache");
  EXPECT_EQ(0, backend_.CountCalls("clear_site"));
}

TEST_F(SiteBarMenuTest, PerformanceOpensNoSiteMenu) {
  const ShellId shell = StartBalanced(SiteMenu("secure"));
  controller_.SetLayoutMode(LayoutMode::kPerformance);
  PressSiteButton(shell);
  EXPECT_EQ("", LastMenuOpen(shell));
  EXPECT_EQ("", Told(shell));
}

// Mac HeaderExtensionsView.swift:305, ExtensionList.
// swift:87, :137): the Balanced popup has no Website section.
TEST_F(SiteBarMenuTest, TheBalancedExtensionsPopupHasNoWebsiteSection) {
  const ShellId shell = StartBalanced(CertificateMenu("secure", true, true));
  backend_.calls.clear();
  ClickButton(shell);
  const std::string open = LastOpen(shell);
  EXPECT_EQ(std::string::npos, open.find("\"site\":\"secure\"")) << open;
  EXPECT_EQ(std::string::npos, open.find("\"certificate\":\"valid\"")) << open;
  // A page change under the open popup sends no section either.
  backend_.site_menu_json[100] = CertificateMenu("insecure", true, false);
  PageChanged(100, "https://127.0.0.1:8443/other");
  EXPECT_EQ("", LastOverlay(shell, "\"type\":\"extensions_site\""));
}

TEST_F(SiteBarMenuTest, ThePerformancePopupKeepsItsWebsiteSection) {
  const ShellId shell = StartBalanced(CertificateMenu("secure", true, true));
  controller_.SetLayoutMode(LayoutMode::kPerformance);
  ClickButton(shell);
  const std::string open = LastOpen(shell);
  EXPECT_NE(std::string::npos, open.find("\"site\":\"secure\"")) << open;
  EXPECT_NE(std::string::npos, open.find("\"certificate\":\"valid\"")) << open;
}

}  // namespace
}  // namespace phi_client
