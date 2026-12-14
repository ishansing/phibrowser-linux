// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space icon picker's module alone, driven through
// its interface with a fake of the narrow host it is given: the anchor
// handshake with the shell page, where the picker sits, and that the icon
// lands on the Space recorded when it opened, looked up again first.

#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/shell_json.h"
#include "client/space_icon_picker_ui.h"
#include "client/space_model.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kShell = 7;

SpaceInfo Space(const std::string& id, const std::string& icon) {
  SpaceInfo space;
  space.id = id;
  space.name = id;
  space.icon = icon;
  return space;
}

class SpaceIconPickerUiTest : public testing::Test {
 protected:
  SpaceIconPickerUiTest() : host_(&port_), picker_(host_) {
    host_.presented[kShell] = 100;
    host_.space_list = {Space("home", "phi:phi-icon-mail"),
                        Space("work", "phi:phi-icon-bell")};
    host_.current_spaces[kShell] = {"work", "p"};
    host_.Overlay().SetContentArea(kShell, {193, 40, 807, 660});
    host_.Overlay().OnOverlayReady(kShell);
  }

  // The page's icon_picker answer: the item of `space`, 24 square at (x, y),
  // in a client area `view_width` wide.
  PageAction Anchor(const std::string& space,
                    int x,
                    int y = 40,
                    int view_width = 1000) {
    PageAction anchor;
    anchor.kind = PageActionKind::kIconPicker;
    anchor.space_id = space;
    anchor.x = x;
    anchor.y = y;
    anchor.width = 24;
    anchor.height = 24;
    anchor.view_width = view_width;
    anchor.view_height = 700;
    return anchor;
  }

  // The page posts that say so, in order.
  std::vector<std::string> PostsWith(const std::string& text) const {
    std::vector<std::string> out;
    for (const std::string& post : host_.page_posts) {
      if (post.find(text) != std::string::npos) {
        out.push_back(post);
      }
    }
    return out;
  }

  // Asks and answers for the current Space "work".
  uint32_t OpenFor(int x = 159, int view_width = 1000) {
    picker_.Ask(kShell);
    picker_.Open(kShell, Anchor("work", x, 40, view_width));
    return host_.Overlay().IconPickerOpen(kShell) ? LastPickerId() : 0;
  }

  // The id of the picker the overlay page was told to open.
  uint32_t LastPickerId() const {
    uint32_t id = 0;
    for (const auto& post : port_.posts) {
      if (post.json.find("\"kind\":\"icon_picker\"") != std::string::npos) {
        id = OverlayId(post.json);
      }
    }
    return id;
  }

  void Choose(uint32_t id, const std::string& icon) {
    host_.Overlay().OnOverlayMessage(
        kShell, "{\"v\":1,\"type\":\"choose\",\"id\":" + std::to_string(id) +
                    ",\"item\":\"" + icon + "\"}");
  }

  FakeOverlayPort port_;
  FakeFeatureHost host_;
  SpaceIconPickerUi picker_;
};

// The menu row asks the shell page for the current Space item's box (the
// downloads handshake's shape); nothing opens before the page answers.
TEST_F(SpaceIconPickerUiTest, TheRowAsksThePageForTheAnchor) {
  picker_.Ask(kShell);
  EXPECT_EQ(PostsWith("\"type\":\"open_icon_picker\"").size(), 1u);
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// Under the item, centred on it, 2 below, kept 8 inside the client area
// left and right (downloads_ui.cc kEdge).
TEST_F(SpaceIconPickerUiTest, ThePickerSitsCentredUnderTheItem) {
  struct Case {
    const char* what;
    int item_x;
    int view_width;
    int x;
  };
  const Case cases[] = {
      // The strip's first item: centred it would start at 22 - 131.
      {"left end", 10, 1000, 8},
      // The last item of a 193 wide sidebar (its right edge at 183):
      // 171 - 131.
      {"right end at 193", 159, 1000, 40},
      // The last item of a 240 wide sidebar: 218 - 131.
      {"right end at 240", 206, 1000, 87},
      // Centred it would end past 400 - 8.
      {"near the right edge", 300, 400, 400 - 8 - 262},
      // Narrower than 262 + 16: the left edge is kept.
      {"narrow window", 159, 270, 8},
  };
  for (const Case& c : cases) {
    ASSERT_GT(OpenFor(c.item_x, c.view_width), 0u) << c.what;
    ASSERT_FALSE(port_.shows.empty());
    EXPECT_EQ(port_.shows.back().rect,
              (OverlayRect{c.x, 40 + 24 + 2, 262, 280}))
        << c.what;
  }
}

// The Space's icon is the selected one.
TEST_F(SpaceIconPickerUiTest, TheSpacesIconIsSelected) {
  const uint32_t id = OpenFor();
  ASSERT_GT(id, 0u);
  IconPickerSpec spec;
  spec.x = 40;
  spec.y = 66;
  spec.selected = "phi:phi-icon-bell";
  bool posted = false;
  for (const auto& post : port_.posts) {
    posted |= post.json == MakeOverlayOpenIconPicker(id, spec);
  }
  EXPECT_TRUE(posted);
}

// A press on an icon applies it to the Space that was current when the
// picker opened (Mac SpacesStripView.swift:1476-1479).
TEST_F(SpaceIconPickerUiTest, TheChoiceLandsOnTheSpaceRecordedAtOpen) {
  const uint32_t id = OpenFor();
  ASSERT_GT(id, 0u);
  // The window shows another Space by now; the choice is still "work"'s.
  host_.current_spaces[kShell] = {"home", "p"};
  Choose(id, "phi:phi-icon-sun");
  EXPECT_EQ(host_.space_icons,
            (std::vector<std::string>{"work phi:phi-icon-sun"}));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// An emoji of the catalog lands as the Space's icon (Mac
// IconPickerSelection.swift:19-33).
TEST_F(SpaceIconPickerUiTest, AnEmojiOfTheCatalogLands) {
  const uint32_t id = OpenFor();
  ASSERT_GT(id, 0u);
  Choose(id, "emoji:1F680");
  EXPECT_EQ(host_.space_icons, (std::vector<std::string>{"work emoji:1F680"}));
}

// Looked up again when the choice comes: a Space deleted in the
// meantime gets nothing.
TEST_F(SpaceIconPickerUiTest, NothingLandsOnASpaceDeletedMeanwhile) {
  const uint32_t id = OpenFor();
  ASSERT_GT(id, 0u);
  host_.space_list = {Space("home", "phi:phi-icon-mail")};
  Choose(id, "phi:phi-icon-sun");
  EXPECT_TRUE(host_.space_icons.empty());
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// What is no Space icon value is ignored (IsSpaceIconValue): nothing lands
// and the picker stays.
TEST_F(SpaceIconPickerUiTest, AnInvalidValueIsIgnored) {
  const uint32_t id = OpenFor();
  ASSERT_GT(id, 0u);
  Choose(id, "javascript:alert(1)");
  Choose(id, "phi:phi-icon-");
  Choose(id, "emoji:1f680");
  EXPECT_TRUE(host_.space_icons.empty());
  EXPECT_TRUE(host_.Overlay().IconPickerOpen(kShell));
}

// The page answers for the Space it shows; one that switched in between, an
// answer nobody asked for and a second answer open nothing.
TEST_F(SpaceIconPickerUiTest, AnAnswerForAnotherSpaceOrUnaskedOpensNothing) {
  picker_.Open(kShell, Anchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));

  picker_.Ask(kShell);
  picker_.Open(kShell, Anchor("home", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
  // The request was used up.
  picker_.Open(kShell, Anchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));

  // Asked for "work", switched to "home" before the answer came.
  picker_.Ask(kShell);
  host_.current_spaces[kShell] = {"home", "p"};
  picker_.Open(kShell, Anchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// No row without Spaces, a window or a current Space: nothing is asked.
TEST_F(SpaceIconPickerUiTest, NothingIsAskedWithoutACurrentSpace) {
  host_.current_spaces.erase(kShell);
  picker_.Ask(kShell);
  picker_.Ask(99);
  host_.current_spaces[kShell] = {"work", "p"};
  host_.spaces_on = false;
  picker_.Ask(kShell);
  EXPECT_TRUE(PostsWith("open_icon_picker").empty());
}

// The shell page holds back the hover card while the picker is open (Mac
// SpacesStripView.swift:1562-1564): told when it opens and when it closes,
// whatever closed it.
TEST_F(SpaceIconPickerUiTest, ThePageIsToldWhileThePickerIsOpen) {
  ASSERT_GT(OpenFor(), 0u);
  EXPECT_EQ(
      PostsWith("icon_picker_state"),
      (std::vector<std::string>{"7 " + MakeIconPickerStateMessage(true)}));
  host_.Overlay().OnSpaceSwitched(kShell);
  EXPECT_EQ(PostsWith("icon_picker_state").back(),
            "7 " + MakeIconPickerStateMessage(false));
  EXPECT_EQ(PostsWith("icon_picker_state").size(), 2u);
}

// A forgotten window's request is gone.
TEST_F(SpaceIconPickerUiTest, AForgottenWindowsRequestIsGone) {
  picker_.Ask(kShell);
  picker_.ForgetWindow(kShell);
  picker_.Open(kShell, Anchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// --- the Edit Theme strip -------------------------------------------------

class ThemeStripTest : public SpaceIconPickerUiTest {
 protected:
  ThemeStripTest() {
    host_.space_list[0].theme = "mint";
    host_.space_list[1].theme = "coral";
  }

  PageAction ThemeAnchor(const std::string& space,
                         int x,
                         int y = 40,
                         int view_width = 1000) {
    PageAction anchor = Anchor(space, x, y, view_width);
    anchor.kind = PageActionKind::kThemePicker;
    return anchor;
  }

  // Asks and answers for the current Space "work".
  uint32_t OpenThemeFor(int x = 159, int view_width = 1000) {
    picker_.AskTheme(kShell);
    picker_.OpenTheme(kShell, ThemeAnchor("work", x, 40, view_width));
    return host_.Overlay().ThemePickerOpen(kShell) ? LastStripId() : 0;
  }

  uint32_t LastStripId() const {
    uint32_t id = 0;
    for (const auto& post : port_.posts) {
      if (post.json.find("\"kind\":\"theme_picker\"") != std::string::npos) {
        id = OverlayId(post.json);
      }
    }
    return id;
  }
};

// The row asks the shell page for the current Space item's box with its own
// event; nothing opens before the page answers, and the icon picker's
// question is not asked.
TEST_F(ThemeStripTest, TheRowAsksThePageForTheAnchor) {
  picker_.AskTheme(kShell);
  EXPECT_EQ(PostsWith("\"type\":\"open_theme_picker\"").size(), 1u);
  EXPECT_TRUE(PostsWith("\"type\":\"open_icon_picker\"").empty());
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// Under the item, centred on it, 2 below, kept 8 inside the client area
// left and right (the icon picker's rule with the strip's 232).
TEST_F(ThemeStripTest, TheStripSitsCentredUnderTheItem) {
  struct Case {
    const char* what;
    int item_x;
    int view_width;
    int x;
  };
  const Case cases[] = {
      // The strip's first item: centred it would start at 22 - 116.
      {"left end", 10, 1000, 8},
      // The last item of a 193 wide sidebar (its right edge at 183):
      // 171 - 116.
      {"right end at 193", 159, 1000, 55},
      // The last item of a 240 wide sidebar: 218 - 116.
      {"right end at 240", 206, 1000, 102},
      // Centred it would end past 400 - 8.
      {"near the right edge", 300, 400, 400 - 8 - 232},
      // Narrower than 232 + 16: the left edge is kept.
      {"narrow window", 159, 240, 8},
  };
  for (const Case& c : cases) {
    ASSERT_GT(OpenThemeFor(c.item_x, c.view_width), 0u) << c.what;
    ASSERT_FALSE(port_.shows.empty());
    EXPECT_EQ(port_.shows.back().rect,
              (OverlayRect{c.x, 40 + 24 + 2, 232,
                           OverlayManager::kThemePickerHeight}))
        << c.what;
  }
}

// The Space's theme is the one shown selected ("" when it has none: the
// page shows the default theme's swatch).
TEST_F(ThemeStripTest, TheSpacesThemeIsSelected) {
  const uint32_t id = OpenThemeFor();
  ASSERT_GT(id, 0u);
  ThemePickerSpec spec;
  spec.x = 55;
  spec.y = 66;
  spec.selected = "coral";
  bool posted = false;
  for (const auto& post : port_.posts) {
    posted |= post.json == MakeOverlayOpenThemePicker(id, spec);
  }
  EXPECT_TRUE(posted);
}

// A press on a swatch applies the theme to the Space that was current when
// the strip opened, at once.
TEST_F(ThemeStripTest, TheThemeLandsOnTheSpaceRecordedAtOpen) {
  const uint32_t id = OpenThemeFor();
  ASSERT_GT(id, 0u);
  // The window shows another Space by now; the choice is still "work"'s.
  host_.current_spaces[kShell] = {"home", "p"};
  Choose(id, "iris");
  EXPECT_EQ(host_.space_themes, (std::vector<std::string>{"work iris"}));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// Looked up again when the choice comes: a Space deleted in the
// meantime gets nothing.
TEST_F(ThemeStripTest, NothingLandsOnASpaceDeletedMeanwhile) {
  const uint32_t id = OpenThemeFor();
  ASSERT_GT(id, 0u);
  host_.space_list = {Space("home", "phi:phi-icon-mail")};
  Choose(id, "iris");
  EXPECT_TRUE(host_.space_themes.empty());
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// An Incognito Space is no stored Space: even if the
// strip were opened for it, nothing lands.
TEST_F(ThemeStripTest, NothingLandsOnAnIncognitoSpace) {
  host_.space_list.push_back(Space("space.incognito.1", ""));
  host_.current_spaces[kShell] = {"space.incognito.1", "p"};
  picker_.AskTheme(kShell);
  picker_.OpenTheme(kShell, ThemeAnchor("space.incognito.1", 159));
  const uint32_t id = LastStripId();
  Choose(id, "iris");
  EXPECT_TRUE(host_.space_themes.empty());
}

// What is no built-in theme id is dropped by the overlay and the strip stays.
TEST_F(ThemeStripTest, AnInvalidValueIsIgnored) {
  const uint32_t id = OpenThemeFor();
  ASSERT_GT(id, 0u);
  Choose(id, "javascript:alert(1)");
  Choose(id, "phi:phi-icon-bell");
  Choose(id, "Coral");
  EXPECT_TRUE(host_.space_themes.empty());
  EXPECT_TRUE(host_.Overlay().ThemePickerOpen(kShell));
}

// The page answers for the Space it shows; one that switched in between, an
// answer nobody asked for, a second answer and an answer of the other
// picker's kind open nothing.
TEST_F(ThemeStripTest, AnAnswerForAnotherSpaceOrUnaskedOpensNothing) {
  picker_.OpenTheme(kShell, ThemeAnchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));

  picker_.AskTheme(kShell);
  picker_.OpenTheme(kShell, ThemeAnchor("home", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
  // The request was used up.
  picker_.OpenTheme(kShell, ThemeAnchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));

  // Asked for "work", switched to "home" before the answer came.
  picker_.AskTheme(kShell);
  host_.current_spaces[kShell] = {"home", "p"};
  picker_.OpenTheme(kShell, ThemeAnchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));

  // The icon picker's question is not the strip's: its answer opens no
  // strip, and the strip's answer opens no icon picker.
  host_.current_spaces[kShell] = {"work", "p"};
  picker_.AskTheme(kShell);
  picker_.Open(kShell, Anchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
  picker_.ForgetWindow(kShell);
  picker_.Ask(kShell);
  picker_.OpenTheme(kShell, ThemeAnchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

// No row without Spaces, a window or a current Space: nothing is asked.
TEST_F(ThemeStripTest, NothingIsAskedWithoutACurrentSpace) {
  host_.current_spaces.erase(kShell);
  picker_.AskTheme(kShell);
  picker_.AskTheme(99);
  host_.current_spaces[kShell] = {"work", "p"};
  host_.spaces_on = false;
  picker_.AskTheme(kShell);
  EXPECT_TRUE(PostsWith("open_theme_picker").empty());
}

// The strip's open and close are told to the shell page (the hover cards
// wait while a picker of the strip is open): once each, whatever closed it.
TEST_F(ThemeStripTest, ThePageIsToldWhileTheStripIsOpen) {
  ASSERT_GT(OpenThemeFor(), 0u);
  EXPECT_EQ(
      PostsWith("icon_picker_state"),
      (std::vector<std::string>{"7 " + MakeIconPickerStateMessage(true)}));
  host_.Overlay().OnSpaceSwitched(kShell);
  EXPECT_EQ(PostsWith("icon_picker_state").back(),
            "7 " + MakeIconPickerStateMessage(false));
  EXPECT_EQ(PostsWith("icon_picker_state").size(), 2u);
}

// A forgotten window's request is gone.
TEST_F(ThemeStripTest, AForgottenWindowsRequestIsGone) {
  picker_.AskTheme(kShell);
  picker_.ForgetWindow(kShell);
  picker_.OpenTheme(kShell, ThemeAnchor("work", 159));
  EXPECT_FALSE(host_.Overlay().ModalOpen(kShell));
}

}  // namespace
}  // namespace phi_client
