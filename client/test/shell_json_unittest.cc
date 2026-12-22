// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/shell_json.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/json_write.h"
#include "client/layout_mode.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"
#include "client/tab_state.h"
#include "client/test/json_equal.h"
#include "client/test/json_member.h"
#include "gtest/gtest.h"

namespace phi_client {

namespace {

// The JSON syntax rules are checked through the smallest message: a
// set_sidebar_width whose width is 300. `Accepts` is true when `json` is read
// as that message.
bool Accepts(std::string_view json) {
  int32_t width = 0;
  return ParseSetSidebarWidth(json, &width) && width == 300;
}

constexpr char kGood[] = R"({"v":1,"type":"set_sidebar_width","width":300})";

}  // namespace

TEST(ShellJsonTest, RecognisesTheSidebarWidthMessage) {
  EXPECT_TRUE(Accepts(kGood));
}

TEST(ShellJsonTest, AllowsWhitespaceMemberOrderAndOtherMembers) {
  EXPECT_TRUE(
      Accepts(" {\n \"n\" : [1, -2.5e3, true, false, null, {\"type\":\"x\"}] ,"
              " \"s\":\"a\\\"b\\u00e9\\n\", \"width\":300, \"v\" : 1 ,"
              " \"type\" :\t\"set_sidebar_width\" } "));
}

TEST(ShellJsonTest, OnlyTheTopLevelMembersCount) {
  EXPECT_FALSE(
      Accepts(R"({"v":1,"a":{"type":"set_sidebar_width","width":300}})"));
  EXPECT_FALSE(
      Accepts(R"({"v":1,"type":"set_sidebar_width","a":{"width":300}})"));
  EXPECT_FALSE(Accepts(R"({"v":1,"type":"set_sidebar_width2","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":1,"type":1,"width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":1,"Type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":1,"width":300})"));
}

// Escapes are written with a doubled backslash so the C++ string holds the
// JSON escape itself.
TEST(ShellJsonTest, EscapedTypeValueIsDecodedBeforeComparing) {
  EXPECT_TRUE(
      Accepts("{\"v\":1,\"type\":\"set_sidebar_\\u0077idth\",\"width\":300}"));
  // W is not w.
  EXPECT_FALSE(
      Accepts("{\"v\":1,\"type\":\"set_sidebar_\\u0057idth\",\"width\":300}"));
  EXPECT_TRUE(
      Accepts("{\"v\":1,\"type\":\"set_sidebar_wid\\u0074h\",\"width\":300}"));
  EXPECT_FALSE(
      Accepts("{\"v\":1,\"type\":\"set_sidebar_\\/width\",\"width\":300}"));
}

TEST(ShellJsonTest, SurrogatePairsAndLoneSurrogatesAreWellFormedStrings) {
  EXPECT_TRUE(Accepts(
      "{\"s\":\"\\ud83d\\ude00\",\"v\":1,\"type\":\"set_sidebar_width\","
      "\"width\":300}"));
  EXPECT_TRUE(
      Accepts("{\"s\":\"\\ud83dx\",\"v\":1,\"type\":\"set_sidebar_width\","
              "\"width\":300}"));
  EXPECT_TRUE(
      Accepts("{\"s\":\"\\ude00\",\"v\":1,\"type\":\"set_sidebar_width\","
              "\"width\":300}"));
}

TEST(ShellJsonTest, MalformedInputIsNeverAMessage) {
  const char* const kBad[] = {
      "",
      "{",
      "}",
      "[]",
      "\"set_sidebar_width\"",
      R"({"v":1,"type":"set_sidebar_width","width":300)",
      R"({"v":1,"type":"set_sidebar_width","width":300,})",
      R"({"v":1,"type":"set_sidebar_width","width":300} x)",
      R"({"v":1,"type":"set_sidebar_width","width":300}{})",
      R"({v:1,"type":"set_sidebar_width","width":300})",
      R"({'v':1,'type':'set_sidebar_width','width':300})",
      R"({"v":1,"type":"set_sidebar_wi)",
      R"({"v":1,"type":"set_sidebar_width\q","width":300})",
      R"({"v":1,"type":"set_sidebar_width\u12","width":300})",
      "{\"v\":1,\"type\":\"set_side\nbar_width\",\"width\":300}",
      R"({"v":1,"type" "set_sidebar_width","width":300})",
      R"({"a":01,"v":1,"type":"set_sidebar_width","width":300})",
      R"({"a":1.,"v":1,"type":"set_sidebar_width","width":300})",
      R"({"a":tru,"v":1,"type":"set_sidebar_width","width":300})",
  };
  for (const char* bad : kBad) {
    EXPECT_FALSE(Accepts(bad)) << bad;
  }
}

TEST(ShellJsonTest, EmbeddedNulCharacterIsMalformed) {
  std::string text(kGood);
  text.push_back('\0');
  text.push_back('x');
  EXPECT_FALSE(Accepts(text));
}

TEST(ShellJsonTest, DeepNestingIsRejectedNotRecursedInto) {
  std::string deep = R"({"v":1,"type":"set_sidebar_width","width":300,"a":)";
  deep.append(100000, '[');
  deep.append(100000, ']');
  deep += "}";
  EXPECT_FALSE(Accepts(deep));
}

// The tests from here to the version member pin what the reader does today
// with input at the edges of JSON; json_reader_edges_unittest.cc runs the
// same bytes through base::JSONReader.

// `kGood` with one more member, "a", whose value is `value`.
std::string WithIgnored(std::string_view value) {
  return R"({"v":1,"type":"set_sidebar_width","width":300,"a":)" +
         std::string(value) + "}";
}

TEST(ShellJsonEdgeTest, ACommentAnywhereIsRejected) {
  EXPECT_FALSE(Accepts(std::string("/* c */") + kGood));
  EXPECT_FALSE(Accepts(std::string("// c\n") + kGood));
  EXPECT_FALSE(
      Accepts(R"({"v":1,/* c */"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(std::string(kGood) + "/* c */"));
  EXPECT_FALSE(Accepts(std::string(kGood) + "// c"));
}

TEST(ShellJsonEdgeTest, AnXEscapeIsRejected) {
  EXPECT_FALSE(Accepts(WithIgnored(R"("\x41")")));
}

// The core's reader decides: it skips a byte order mark. The page's
// messages never start with one (JSON.stringify writes none).
TEST(ShellJsonEdgeTest, AByteOrderMarkIsSkipped) {
  EXPECT_TRUE(Accepts(std::string("\xEF\xBB\xBF") + kGood));
}

// The core's reader decides: a number a double cannot hold spoils the
// message, read or not. JSON.stringify cannot write one.
TEST(ShellJsonEdgeTest, AHugeNumberNobodyReadsIsRejected) {
  EXPECT_FALSE(Accepts(WithIgnored("1e400")));
  EXPECT_FALSE(Accepts(WithIgnored("-1e400")));
  EXPECT_FALSE(Accepts(WithIgnored(std::string(400, '9'))));
}

TEST(ShellJsonEdgeTest, AHugeNumberThatIsReadIsRejected) {
  const std::string head = R"({"v":1,"type":"set_sidebar_width","width":)";
  int32_t width = 0;
  EXPECT_FALSE(ParseSetSidebarWidth(head + "1e400}", &width));
  EXPECT_FALSE(ParseSetSidebarWidth(head + "-1e400}", &width));
  EXPECT_FALSE(
      ParseSetSidebarWidth(head + std::string(400, '9') + "}", &width));
}

// `levels` counts the message's own object: that many containers are open at
// the deepest point.
std::string NestedArrays(size_t levels) {
  return WithIgnored(std::string(levels - 1, '[') +
                     std::string(levels - 1, ']'));
}

std::string NestedObjects(size_t levels) {
  std::string value;
  for (size_t i = 2; i < levels; ++i) {
    value += R"({"a":)";
  }
  value += "{}" + std::string(levels - 2, '}');
  return WithIgnored(value);
}

TEST(ShellJsonEdgeTest, ThirtyTwoLevelsOfNestingAreTheMost) {
  for (const auto& nested : {NestedArrays, NestedObjects}) {
    EXPECT_TRUE(Accepts(nested(31)));
    EXPECT_TRUE(Accepts(nested(32)));
    EXPECT_FALSE(Accepts(nested(33)));
    EXPECT_FALSE(Accepts(nested(199)));
    EXPECT_FALSE(Accepts(nested(200)));
    EXPECT_FALSE(Accepts(nested(201)));
  }
}

// The "text" of a navigate message whose string, between the quotes, is
// `body`; "rejected" when the message is.
std::string NavigateText(std::string_view body) {
  PageAction action;
  if (!ParsePageAction(
          R"({"v":1,"type":"navigate","text":")" + std::string(body) + R"("})",
          &action)) {
    return "rejected";
  }
  return action.text;
}

// The core's reader decides: each maximal invalid part of a sequence becomes
// one U+FFFD. The page's strings reach the client as valid UTF-8.
TEST(ShellJsonEdgeTest, InvalidUtf8InAReadStringBecomesReplacementCharacters) {
  const struct {
    const char* body;
    const char* read;
  } kCases[] = {
      // a continuation byte on its own
      {"a\x80z", "a\xEF\xBF\xBDz"},
      // a 2-byte sequence cut short
      {"a\xC3", "a\xEF\xBF\xBD"},
      // a 3-byte sequence cut short
      {"a\xE2\x82", "a\xEF\xBF\xBD"},
      // an overlong 'A'
      {"a\xC1\x81z", "a\xEF\xBF\xBD\xEF\xBF\xBDz"},
      // an encoded surrogate
      {"a\xED\xA0\x80z", "a\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBDz"},
  };
  for (const auto& c : kCases) {
    EXPECT_EQ(c.read, NavigateText(c.body)) << c.body;
  }
}

TEST(ShellJsonEdgeTest, AnEscapedNulStaysInTheString) {
  EXPECT_EQ(std::string("a\0b", 3), NavigateText(R"(a\u0000b)"));
}

// The second escape is taken with the first and is lost.
TEST(ShellJsonEdgeTest, AHighSurrogateSwallowsTheEscapeAfterIt) {
  EXPECT_EQ("\xEF\xBF\xBD", NavigateText(R"(\ud83d\u0041)"));
}

TEST(ShellJsonEdgeTest, ALoneSurrogateIsReadAsAReplacementCharacter) {
  EXPECT_EQ(
      "\xEF\xBF\xBD"
      "x",
      NavigateText(R"(\ud83dx)"));
  EXPECT_EQ("\xEF\xBF\xBD", NavigateText(R"(\ude00)"));
}

TEST(ShellJsonEdgeTest, AKeyWrittenWithAnEscapeIsTheSameKey) {
  EXPECT_TRUE(
      Accepts(R"({"v":1,"\u0074ype":"set_sidebar_width","width":300})"));
}

TEST(ShellJsonEdgeTest, TheLastDuplicateDecidesGoodOrBad) {
  int32_t width = 0;
  EXPECT_FALSE(ParseSetSidebarWidth(
      R"({"v":1,"type":"set_sidebar_width","width":300,"width":"x"})", &width));
  EXPECT_TRUE(
      Accepts(R"({"v":1,"type":"set_sidebar_width","width":"x","width":300})"));
  EXPECT_TRUE(
      Accepts(R"({"v":1,"type":7,"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(
      Accepts(R"({"v":1,"type":"set_sidebar_width","type":7,"width":300})"));
  PageAction action;
  EXPECT_TRUE(ParsePageAction(
      R"({"v":1,"type":"navigate","text":5,"text":"x"})", &action));
  EXPECT_EQ("x", action.text);
  EXPECT_TRUE(ParsePageAction(
      R"({"v":1,"type":"tab_set_muted","id":1,"muted":3,"muted":true})",
      &action));
  EXPECT_TRUE(action.muted);
  EXPECT_FALSE(ParsePageAction(
      R"({"v":1,"type":"tab_set_muted","id":1,"muted":true,"muted":3})",
      &action));
}

// A value that is not JSON spoils the message, whatever follows it.
TEST(ShellJsonEdgeTest, ABrokenValueIsNotRepairedByALaterDuplicate) {
  EXPECT_FALSE(
      Accepts(R"({"v":1,"type":"set_sidebar_width","width":01,"width":300})"));
}

// The version member: only the protocol's own version is read.
TEST(ShellJsonTest, OnlyProtocolVersionOneIsRead) {
  EXPECT_FALSE(Accepts(R"({"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":2,"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":0,"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":1.5,"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":"1","type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":-1,"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(Accepts(R"({"v":10,"type":"set_sidebar_width","width":300})"));
  // A later duplicate decides, as for every member.
  EXPECT_TRUE(
      Accepts(R"({"v":2,"v":1,"type":"set_sidebar_width","width":300})"));
  EXPECT_FALSE(
      Accepts(R"({"v":1,"v":2,"type":"set_sidebar_width","width":300})"));
}

// ParseIslandColors: the page's "island_colors" (protocol/README.md; header
// rule 51): each member #RRGGBBAA, handed on as ARGB.
TEST(IslandColorsTest, ReadsTheThreeColoursAsArgb) {
  IslandColors colors;
  ASSERT_TRUE(
      ParseIslandColors(R"({"v":1,"type":"island_colors","ground":"#B5D896FF",)"
                        R"("glyph":"#000000d9","hover":"#ffffff14"})",
                        &colors));
  EXPECT_EQ(0xFFB5D896u, colors.ground_argb);
  EXPECT_EQ(0xD9000000u, colors.glyph_argb);
  EXPECT_EQ(0x14FFFFFFu, colors.hover_argb);
}

TEST(IslandColorsTest, AnythingElseIsDroppedAndLeavesTheOutput) {
  const IslandColors before{1, 2, 3};
  const char* const kRejected[] = {
      R"({"v":1,"type":"island_colors","glyph":"#000000D9","hover":"#00000014"})",
      R"({"v":1,"type":"island_colors","ground":"#B5D896","glyph":"#000000D9","hover":"#00000014"})",
      R"({"v":1,"type":"island_colors","ground":"B5D896FFF","glyph":"#000000D9","hover":"#00000014"})",
      R"({"v":1,"type":"island_colors","ground":"#B5D896FG","glyph":"#000000D9","hover":"#00000014"})",
      R"({"v":1,"type":"island_colors","ground":"#B5D896FF0","glyph":"#000000D9","hover":"#00000014"})",
      R"({"v":1,"type":"island_colors","ground":4290107647,"glyph":"#000000D9","hover":"#00000014"})",
      R"({"v":1,"type":"island_colors","ground":"#B5D896FF","glyph":"#000000D9","hover":null})",
      R"({"v":1,"type":"content_rect","ground":"#B5D896FF","glyph":"#000000D9","hover":"#00000014"})",
      R"({"v":1,"type":"island_colors","ground":"#B5D896FF","glyph":"#000000D9","hover":"#00000014")",
  };
  for (const char* bad : kRejected) {
    IslandColors colors = before;
    EXPECT_FALSE(ParseIslandColors(bad, &colors)) << bad;
    EXPECT_EQ(before.ground_argb, colors.ground_argb) << bad;
    EXPECT_EQ(before.glyph_argb, colors.glyph_argb) << bad;
    EXPECT_EQ(before.hover_argb, colors.hover_argb) << bad;
  }
}

// ParseSetSidebarWidth: the page's "set_sidebar_width" intent.
TEST(SidebarWidthTest, ReadsTheWidthExactlyAndLeavesTheOutputWhenRejected) {
  int32_t width = -7;
  ASSERT_TRUE(ParseSetSidebarWidth(
      R"({"v":1,"type":"set_sidebar_width","width":317})", &width));
  EXPECT_EQ(317, width);
  width = -7;
  const char* const kRejected[] = {
      R"({"v":1,"type":"set_sidebar_width"})",
      R"({"v":1,"type":"set_sidebar_width","width":-1})",
      R"({"v":1,"type":"set_sidebar_width","width":300.5})",
      R"({"v":1,"type":"set_sidebar_width","width":"300"})",
      R"({"v":1,"type":"set_sidebar_width","width":100001})",
      R"({"v":1,"type":"content_rect","width":300})",
      R"({"v":1,"type":"set_sidebar_width","width":null})",
  };
  for (const char* bad : kRejected) {
    EXPECT_FALSE(ParseSetSidebarWidth(bad, &width)) << bad;
    EXPECT_EQ(-7, width) << bad;
  }
  EXPECT_FALSE(ParseSetSidebarWidth(kGood, nullptr));
}

TEST(SidebarWidthTest, ClampKeepsTheRangeMacUses) {
  // Mac MainSplitViewController.swift:9-10.
  EXPECT_EQ(193, kMinSidebarWidth);
  EXPECT_EQ(500, kMaxSidebarWidth);
  EXPECT_EQ(193, ClampSidebarWidth(0));
  EXPECT_EQ(193, ClampSidebarWidth(192));
  EXPECT_EQ(193, ClampSidebarWidth(193));
  EXPECT_EQ(300, ClampSidebarWidth(300));
  EXPECT_EQ(500, ClampSidebarWidth(500));
  EXPECT_EQ(500, ClampSidebarWidth(501));
  EXPECT_EQ(500, ClampSidebarWidth(100000));
}

// With window buttons drawn in the head row the narrowest
// width is what the row needs. The numbers are the row's, by hand: the
// sidebar's padding 2 x 8, the buttons n x 32, 9 and the gap 1 before "...",
// four buttons of 24, four gaps of 1, a stretch of 8 and an end padding of 1.
TEST(SidebarWidthTest, TheNarrowestWidthIsWhatTheHeadRowNeeds) {
  EXPECT_EQ(193, SidebarMinWidth(0, LayoutMode::kPerformance));
  // 166 would be less than Mac's 193.
  EXPECT_EQ(193, SidebarMinWidth(1, LayoutMode::kPerformance));
  EXPECT_EQ(198, SidebarMinWidth(2, LayoutMode::kPerformance));
  EXPECT_EQ(230, SidebarMinWidth(3, LayoutMode::kPerformance));
}

// In Balanced the head row holds the sidebar toggle and
// Search Tabs (back, forward and reload and "..." are in the web header):
// 2 x 8, n x 32, 9, two buttons of 24, two gaps of 1, 8 and 1 give 180 with
// three window buttons, less than Mac's 193.
TEST(SidebarWidthTest, BalancedNeedsOnlyTheTwoButtonsOfItsHeadRow) {
  for (int32_t buttons = 0; buttons <= 3; ++buttons) {
    EXPECT_EQ(193, SidebarMinWidth(buttons, LayoutMode::kBalanced)) << buttons;
  }
}

TEST(SidebarWidthTest, TheWindowsModeChoosesItsNarrowestWidth) {
  ShellState state;
  state.has_frame = true;
  state.frame.leading = {"close", "minimize", "maximize"};
  EXPECT_EQ(230, SidebarMinWidth(state));
  state.has_layout_mode = true;
  state.layout_mode = LayoutMode::kBalanced;
  EXPECT_EQ(193, SidebarMinWidth(state));
}

TEST(SidebarWidthTest, ClampKeepsTheNarrowestWidthOfTheWindow) {
  EXPECT_EQ(230, ClampSidebarWidth(0, 230));
  EXPECT_EQ(230, ClampSidebarWidth(229, 230));
  EXPECT_EQ(230, ClampSidebarWidth(230, 230));
  EXPECT_EQ(231, ClampSidebarWidth(231, 230));
  EXPECT_EQ(500, ClampSidebarWidth(900, 230));
}

WindowFrame LeadingFrame(std::vector<std::string> leading) {
  WindowFrame frame;
  frame.leading = std::move(leading);
  frame.trailing = {"minimize"};
  return frame;
}

TEST(SidebarWidthTest, OnlyTheLeadingButtonsOfAPageDrawnFrameCount) {
  ShellState state;
  EXPECT_EQ(0, WindowButtonsInHeadRow(state));  // no frame slice yet
  state.has_frame = true;
  state.frame = LeadingFrame({"close", "minimize", "maximize"});
  EXPECT_EQ(3, WindowButtonsInHeadRow(state));
  state.frame.system = true;
  EXPECT_EQ(0, WindowButtonsInHeadRow(state));
  state.frame.system = false;
  state.frame.fullscreen = true;
  EXPECT_EQ(0, WindowButtonsInHeadRow(state));
  state.frame.fullscreen = false;
  state.frame.leading.clear();
  EXPECT_EQ(0, WindowButtonsInHeadRow(state));
}

TEST(SidebarWidthTest, AStoredWidthBelowTheLimitIsRaisedNotReplaced) {
  ShellState state;
  state.sidebar_width = 200;
  EXPECT_EQ(200, SidebarWidthShown(state));
  state.has_frame = true;
  state.frame = LeadingFrame({"close", "minimize", "maximize"});
  EXPECT_EQ(230, SidebarMinWidth(state));
  EXPECT_EQ(230, SidebarWidthShown(state));
  EXPECT_EQ(200, state.sidebar_width);
  state.sidebar_width = 300;
  EXPECT_EQ(300, SidebarWidthShown(state));
  state.sidebar_width = 240;  // the start width clears the limit
  EXPECT_EQ(240, SidebarWidthShown(state));
}

namespace {

// The "state" member of a state message, read strictly; empty when the text
// is not such a message (the test then fails on the members it looks for).
base::DictValue StateOf(std::string_view message) {
  std::optional<base::DictValue> read =
      base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
  EXPECT_TRUE(read.has_value()) << message;
  if (!read.has_value() || read->FindDict("state") == nullptr) {
    return base::DictValue();
  }
  return read->FindDict("state")->Clone();
}

}  // namespace

TEST(StateMessageTest, TheSidebarSliceNamesTheNarrowestWidthAboveMacs) {
  ShellState state;
  state.sidebar_width = 193;
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":193}}})",
             MakeStateMessage(state, StateSlices::kSidebar)));
  state.has_frame = true;
  state.frame = LeadingFrame({"close", "minimize", "maximize"});
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":230,)"
                     R"("min_width":230}}})",
                     MakeStateMessage(state, StateSlices::kSidebar)));
  state.sidebar_width = 300;
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":300,)"
                     R"("min_width":230}}})",
                     MakeStateMessage(state, StateSlices::kSidebar)));
}

// A Linux choice (the slice's form, protocol/README.md): `hidden` only
// while the sidebar is hidden; the width the user chose stays in the slice.
TEST(StateMessageTest, SidebarToggleHiddenIsInTheSliceOnlyWhileHidden) {
  ShellState state;
  state.sidebar_width = 300;
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":300}}})",
             MakeStateMessage(state, StateSlices::kSidebar)));
  state.sidebar_hidden = true;
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":300,)"
                     R"("hidden":true}}})",
                     MakeStateMessage(state, StateSlices::kSidebar)));
}

// A Linux choice (the message's form, protocol/README.md): the page's
// toggle_sidebar, with no member of its own; extra members are ignored as for
// nav_back.
TEST(ShellJsonTest, SidebarToggleActionIsRead) {
  PageAction action;
  ASSERT_TRUE(ParsePageAction(R"({"v":1,"type":"toggle_sidebar"})", &action));
  EXPECT_EQ(PageActionKind::kToggleSidebar, action.kind);
  action.kind = PageActionKind::kNavigate;
  ASSERT_TRUE(ParsePageAction(
      R"({"v":1,"type":"toggle_sidebar","x":3,"text":"a"})", &action));
  EXPECT_EQ(PageActionKind::kToggleSidebar, action.kind);
}

TEST(ShellJsonTest, FocusAddressBarMessageIsAnEventWithoutPayload) {
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"focus_address_bar"})",
                     MakeFocusAddressBarMessage()));
}

TEST(ShellJsonTest, CopyUrlMessageCarriesTheText) {
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"copy_url","text":"https://a.test/?q=\"1\""})",
             MakeCopyUrlMessage("https://a.test/?q=\"1\"")));
}

// MakeStateMessage: the client's "state" message.
// Mac's default sidebar width, measured on Canary.
TEST(StateMessageTest, TheDefaultSidebarWidthIs240) {
  EXPECT_EQ(240, kDefaultSidebarWidth);
  EXPECT_EQ(240, ShellState{}.sidebar_width);
}

// A stored width below Mac's minimum counts as not stored; anything else is
// clamped (Mac ShellSplitViewController.swift:489-492, ShellSplitGeometry
// .swift:30).
TEST(StateMessageTest, AStoredSidebarWidthIsReadTheWayMacReadsIt) {
  EXPECT_EQ(240, InitialSidebarWidth(0));
  EXPECT_EQ(240, InitialSidebarWidth(-5));
  EXPECT_EQ(240, InitialSidebarWidth(100));
  EXPECT_EQ(240, InitialSidebarWidth(192));
  EXPECT_EQ(193, InitialSidebarWidth(193));
  EXPECT_EQ(300, InitialSidebarWidth(300));
  EXPECT_EQ(500, InitialSidebarWidth(500));
  EXPECT_EQ(500, InitialSidebarWidth(900));
}

TEST(StateMessageTest, HasTheEnvelopeAndAllSlices) {
  ShellState state;
  state.framework_abi = 10;
  state.shell_abi = 2;
  state.sidebar_width = 260;
  state.placeholder_active = true;
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"versions":{"framework_abi":10,)"
             R"("shell_abi":2},"sidebar":{"width":260},)"
             R"("placeholder":{"active":true}}})",
             MakeStateMessage(state, StateSlices::kAll)));
}

TEST(StateMessageTest, PlaceholderSliceSaysActiveOrNot) {
  ShellState state;
  state.placeholder_active = true;
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"placeholder":{"active":true}}})",
      MakeStateMessage(state, StateSlices::kPlaceholder)));
  state.placeholder_active = false;
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"placeholder":{"active":false}}})",
      MakeStateMessage(state, StateSlices::kPlaceholder)));
}

TEST(StateMessageTest, CarriesOnlyTheSlicesAsked) {
  ShellState state;
  state.framework_abi = 4294967295u;
  state.shell_abi = 0;
  state.sidebar_width = 193;
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"sidebar":{"width":193}}})",
             MakeStateMessage(state, StateSlices::kSidebar)));
}

// The slices `tabs` and `nav` (protocol/README.md); the fixtures cover the
// whole shape, these cover selection and escaping.
TabItem Row(int32_t id, const char* title, const char* url) {
  TabItem item;
  item.id = id;
  item.title = title;
  item.url = url;
  return item;
}

TEST(StateMessageTest, TabsAndNavAreInAllOnlyWhenTheStateHasThem) {
  ShellState state;
  state.framework_abi = 10;
  state.shell_abi = 3;
  const base::DictValue without =
      StateOf(MakeStateMessage(state, StateSlices::kAll));
  EXPECT_TRUE(without.contains("sidebar"));
  EXPECT_FALSE(without.contains("tabs"));
  EXPECT_FALSE(without.contains("nav"));

  state.has_tabs = true;
  state.tabs = {Row(7, "t", "u")};
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"versions":{"framework_abi":10,)"
      R"("shell_abi":3},"sidebar":{"width":240},"placeholder":{"active":false},)"
      R"("tabs":{"items":[{"id":7,"title":"t","url":"u","visible_url":"",)"
      R"("active":false,)"
      R"("loading":false,"unloaded":false,"audible":false,"muted":false,)"
      R"("favicon":0}]},"nav":{"url":"","copy_url":"","title":"",)"
      R"("not_secure":"","can_go_back":false,)"
      R"("can_go_forward":false,"loading":false,"reader":false,"page_color":"","progress":1}}})",
      MakeStateMessage(state, StateSlices::kAll)));
}

TEST(StateMessageTest, TabsSliceCarriesGroupsOnlyWhenThereAreAny) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {Row(1, "a", "b"), Row(2, "c", "d")};
  constexpr char kRowOne[] =
      R"({"id":1,"title":"a","url":"b","visible_url":"","active":false,)"
      R"("loading":false,"unloaded":false,"audible":false,"muted":false,)"
      R"("favicon":0})";
  constexpr char kRowTwo[] =
      R"({"id":2,"title":"c","url":"d","visible_url":"","active":false,)"
      R"("loading":false,"unloaded":false,"audible":false,"muted":false,)"
      R"("favicon":0)";
  EXPECT_TRUE(JsonEq(std::string(R"({"v":1,"type":"state","state":{"tabs":)") +
                         R"({"items":[)" + kRowOne + "," + kRowTwo + "}]}}}",
                     MakeStateMessage(state, StateSlices::kTabs)));
  state.tabs[1].group_id = "g\"1";
  TabGroup group;
  group.id = "g\"1";
  group.title = "";
  group.color = phi_framework::TabGroupColor::kOrange;
  group.collapsed = true;
  state.groups = {group};
  EXPECT_TRUE(JsonEq(std::string(R"({"v":1,"type":"state","state":{"tabs":)") +
                         R"({"items":[)" + kRowOne + "," + kRowTwo +
                         R"(,"group":"g\"1"}],)" +
                         R"("groups":[{"id":"g\"1","title":"",)" +
                         R"("color":"orange","collapsed":true}]}}})",
                     MakeStateMessage(state, StateSlices::kTabs)));
}

TEST(StateMessageTest, TabsSliceAloneCarriesNoNav) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {Row(1, "a", "b")};
  state.nav.url = "x";
  const base::DictValue slices =
      StateOf(MakeStateMessage(state, StateSlices::kTabs));
  const base::ListValue* items = slices.FindListByDottedPath("tabs.items");
  ASSERT_NE(nullptr, items);
  ASSERT_EQ(1u, items->size());
  EXPECT_EQ(std::optional<int>(1), (*items)[0].GetDict().FindInt("id"));
  EXPECT_EQ(1u, slices.size());
}

TEST(StateMessageTest, EmptyTabListIsAnEmptyArray) {
  ShellState state;
  state.has_tabs = true;
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"state","state":{"tabs":{"items":[]}}})",
                     MakeStateMessage(state, StateSlices::kTabs)));
}

// The title and the url come from web pages: anything may be in them. The
// title as the page reads it back (strict JSON), or a note why it cannot.
std::string TitleSlice(const std::string& title) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {Row(1, title.c_str(), "")};
  const base::DictValue slices =
      StateOf(MakeStateMessage(state, StateSlices::kTabs));
  const base::ListValue* items = slices.FindListByDottedPath("tabs.items");
  if (items == nullptr || items->size() != 1 || !(*items)[0].is_dict()) {
    return "no tab row";
  }
  const std::string* read = (*items)[0].GetDict().FindString("title");
  return read == nullptr ? "no title" : *read;
}

TEST(StateMessageTest, QuotesAndBackslashesAreEscaped) {
  EXPECT_EQ(R"(say "hi" \ now)", TitleSlice(R"(say "hi" \ now)"));
}

TEST(StateMessageTest, ControlCharactersAreEscaped) {
  const std::string text =
      "a\nb\rc\td\be\ff\x01g\x1f"
      "h";
  EXPECT_EQ(text, TitleSlice(text));
}

TEST(StateMessageTest, ValidUtf8PassesThroughUnchanged) {
  // U+00E9, U+20AC, U+1F600 (outside the BMP), U+10FFFF.
  const std::string text =
      "\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\xF4\x8F\xBF\xBF";
  EXPECT_EQ(text, TitleSlice(text));
}

TEST(StateMessageTest, InvalidUtf8BecomesReplacementCharacters) {
  const std::string bad = "\xEF\xBF\xBD";  // U+FFFD
  // A stray continuation byte, a truncated 3-byte sequence, an overlong
  // 'A', a UTF-16 surrogate (ED A0 80), a code point above U+10FFFF, 0xFF.
  EXPECT_EQ("a" + bad + "b", TitleSlice("a\x80"
                                        "b"));
  // A truncated sequence is one character: the core's writer replaces each
  // maximal invalid subpart, where the hand-written one replaced each byte.
  EXPECT_EQ(bad, TitleSlice("\xE2\x82"));
  EXPECT_EQ(bad + bad, TitleSlice("\xC1\x81"));
  EXPECT_EQ(bad + bad + bad, TitleSlice("\xED\xA0\x80"));
  EXPECT_EQ(bad + bad + bad + bad, TitleSlice("\xF4\x90\x80\x80"));
  EXPECT_EQ(bad, TitleSlice("\xFF"));
}

TEST(StateMessageTest, UrlIsEscapedLikeTheTitle) {
  ShellState state;
  state.has_tabs = true;
  state.tabs = {Row(1, "", "http://x/\"\\")};
  state.nav.url = "q\"";
  const base::DictValue both =
      StateOf(MakeStateMessage(state, StateSlices::kTabsAndNav));
  const base::ListValue* items = both.FindListByDottedPath("tabs.items");
  ASSERT_NE(nullptr, items);
  ASSERT_EQ(1u, items->size());
  const std::string* url = (*items)[0].GetDict().FindString("url");
  ASSERT_NE(nullptr, url);
  EXPECT_EQ("http://x/\"\\", *url);
  const base::DictValue nav_only =
      StateOf(MakeStateMessage(state, StateSlices::kNav));
  const std::string* nav = nav_only.FindStringByDottedPath("nav.url");
  ASSERT_NE(nullptr, nav);
  EXPECT_EQ("q\"", *nav);
}

// ParseContentCover: both members, plain integers in range; else untouched.
TEST(ContentCoverTest, TakesOnlyAWholeMessageInRange) {
  const auto read = [](std::string_view json) {
    ContentCover cover{7, 7};
    const bool taken = ParseContentCover(json, &cover);
    EXPECT_EQ(taken, cover.left != 7) << json;
    return taken;
  };
  EXPECT_TRUE(
      read(R"({"v":1,"type":"content_cover","left":0,"duration_ms":150})"));
  EXPECT_TRUE(
      read(R"({"v":1,"type":"content_cover","left":100000,"duration_ms":0})"));
  for (const char* bad : {
           R"({"v":1,"type":"content_cover","left":240})",
           R"({"v":1,"type":"content_cover","duration_ms":0})",
           R"({"v":1,"type":"content_cover","left":-1,"duration_ms":0})",
           R"({"v":1,"type":"content_cover","left":1.5,"duration_ms":0})",
           R"({"v":1,"type":"content_cover","left":100001,"duration_ms":0})",
           R"({"v":1,"type":"content_cover","left":1,"duration_ms":"0"})",
           R"({"v":2,"type":"content_cover","left":1,"duration_ms":0})",
           R"({"v":1,"type":"content_rect","left":1,"duration_ms":0})",
       }) {
    EXPECT_FALSE(read(bad));
  }
  EXPECT_FALSE(ParseContentCover(
      R"({"v":1,"type":"content_cover","left":0,"duration_ms":0})", nullptr));
}

// ParseContentRect: the page's "content_rect" report.
class ContentRectTest : public testing::Test {
 protected:
  // Returns true and fills rect_ when `json` is accepted. rect_ starts at a
  // sentinel so a rejected message must leave it alone.
  bool Parse(const char* json) {
    rect_ = {-7, -7, -7, -7};
    return ParseContentRect(json, &rect_);
  }
  void ExpectRejected(const char* json) {
    EXPECT_FALSE(Parse(json)) << json;
    EXPECT_EQ(-7, rect_.x) << json;
    EXPECT_EQ(-7, rect_.width) << json;
  }
  ContentRect rect_;
};

TEST_F(ContentRectTest, ReadsFourIntegersExactly) {
  ASSERT_TRUE(Parse(
      R"({"v":1,"type":"content_rect","x":240,"y":3,"width":1040,"height":797})"));
  EXPECT_EQ(240, rect_.x);
  EXPECT_EQ(3, rect_.y);
  EXPECT_EQ(1040, rect_.width);
  EXPECT_EQ(797, rect_.height);
}

TEST_F(ContentRectTest, MemberOrderWhitespaceAndExtraMembersDoNotMatter) {
  ASSERT_TRUE(
      Parse(" {\"height\" : 5 ,\"extra\":[1,{\"x\":99}],\"width\":6,"
            "\"v\":1,\"type\":\"content_rect\",\"y\":7,\"x\":8} "));
  EXPECT_EQ(8, rect_.x);
  EXPECT_EQ(7, rect_.y);
  EXPECT_EQ(6, rect_.width);
  EXPECT_EQ(5, rect_.height);
}

TEST_F(ContentRectTest, ZeroAndTheLimitAreAccepted) {
  ASSERT_TRUE(Parse(
      R"({"v":1,"type":"content_rect","x":0,"y":0,"width":100000,"height":0})"));
  EXPECT_EQ(100000, rect_.width);
  EXPECT_EQ(0, rect_.height);
}

TEST_F(ContentRectTest, OnlyTheTopLevelMembersCount) {
  ExpectRejected(
      R"({"v":1,"type":"content_rect","r":{"x":1,"y":2,"width":3,"height":4}})");
}

TEST_F(ContentRectTest, WrongOrMissingTypeIsRejected) {
  ExpectRejected(R"({"v":1,"type":"hello","x":1,"y":2,"width":3,"height":4})");
  ExpectRejected(R"({"v":1,"x":1,"y":2,"width":3,"height":4})");
}

TEST_F(ContentRectTest, MissingMemberIsRejected) {
  ExpectRejected(R"({"v":1,"type":"content_rect","y":2,"width":3,"height":4})");
  ExpectRejected(R"({"v":1,"type":"content_rect","x":1,"width":3,"height":4})");
  ExpectRejected(R"({"v":1,"type":"content_rect","x":1,"y":2,"height":4})");
  ExpectRejected(R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3})");
}

TEST_F(ContentRectTest, NegativeValuesAreRejected) {
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":-1,"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":-2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":-3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":-4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":-0,"y":2,"width":3,"height":4})");
}

TEST_F(ContentRectTest, OversizedValuesAreRejected) {
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":100001,"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":99999999999,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":4294967296})");
}

TEST_F(ContentRectTest, NonIntegerValuesAreRejected) {
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1.5,"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1.0,"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1e2,"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":"1","y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":null,"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":[1],"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":true,"y":2,"width":3,"height":4})");
}

TEST_F(ContentRectTest, LaterDuplicateMemberDecides) {
  ASSERT_TRUE(Parse(
      R"({"v":1,"type":"content_rect","x":1,"x":9,"y":2,"width":3,"height":4})"));
  EXPECT_EQ(9, rect_.x);
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"x":-9,"y":2,"width":3,"height":4})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"x":"a","y":2,"width":3,"height":4})");
}

TEST_F(ContentRectTest, MalformedJsonIsRejected) {
  ExpectRejected("");
  ExpectRejected("not json");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":4)");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":4}x)");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":01,"y":2,"width":3,"height":4})");
  ExpectRejected(R"([1,2,3,4])");
}

TEST_F(ContentRectTest, NullOutputIsRejectedWithoutCrashing) {
  EXPECT_FALSE(ParseContentRect(
      R"({"v":1,"type":"content_rect","x":1,"y":2,"width":3,"height":4})",
      nullptr));
}

}  // namespace phi_client

namespace phi_client {
namespace {

// ParsePageAction: the page's tab and navigation requests.
class PageActionTest : public testing::Test {
 protected:
  // True and fills action_ when `json` is accepted; action_ starts at a
  // sentinel so a rejected message must leave it alone.
  bool Parse(const std::string& json) {
    action_ = PageAction();
    action_.kind = PageActionKind::kNavStop;
    action_.id = -7;
    action_.text = "sentinel";
    return ParsePageAction(json, &action_);
  }
  void ExpectRejected(const std::string& json) {
    EXPECT_FALSE(Parse(json)) << json;
    EXPECT_EQ(PageActionKind::kNavStop, action_.kind) << json;
    EXPECT_EQ(-7, action_.id) << json;
    EXPECT_EQ("sentinel", action_.text) << json;
  }
  PageAction action_;
};

TEST_F(PageActionTest, EveryActionTypeIsRead) {
  struct Case {
    const char* json;
    PageActionKind kind;
  };
  const Case cases[] = {
      {R"({"v":1,"type":"tab_new"})", PageActionKind::kTabNew},
      {R"({"v":1,"type":"tab_reopen"})", PageActionKind::kTabReopen},
      {R"({"v":1,"type":"nav_back"})", PageActionKind::kNavBack},
      {R"({"v":1,"type":"nav_forward"})", PageActionKind::kNavForward},
      {R"({"v":1,"type":"nav_reload"})", PageActionKind::kNavReload},
      {R"({"v":1,"type":"nav_stop"})", PageActionKind::kNavStop},
      {R"({"v":1,"type":"focus_content"})", PageActionKind::kFocusContent},
  };
  for (const Case& c : cases) {
    action_.kind = PageActionKind::kNavigate;  // Must be overwritten.
    ASSERT_TRUE(ParsePageAction(c.json, &action_)) << c.json;
    EXPECT_EQ(c.kind, action_.kind) << c.json;
  }
}

TEST_F(PageActionTest, TabSelectAndCloseCarryTheId) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_select","id":101})"));
  EXPECT_EQ(PageActionKind::kTabSelect, action_.kind);
  EXPECT_EQ(101, action_.id);
  ASSERT_TRUE(Parse(R"({"v":1,"id":0,"type":"tab_close"})"));
  EXPECT_EQ(PageActionKind::kTabClose, action_.kind);
  EXPECT_EQ(0, action_.id);
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_close","id":2147483647})"));
  EXPECT_EQ(2147483647, action_.id);
}

// A double click on a tab row, with the four modifier
// keys the client's rule looks at (Mac Tab.swift:753-762).
TEST_F(PageActionTest, TabDoubleClickCarriesTheIdAndTheModifiers) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_double_click","id":101,"ctrl":false,)"
                    R"("shift":false,"alt":false,"meta":false})"));
  EXPECT_EQ(PageActionKind::kTabDoubleClick, action_.kind);
  EXPECT_EQ(101, action_.id);
  EXPECT_FALSE(action_.ctrl || action_.shift || action_.alt || action_.meta);
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_double_click","id":7,"ctrl":true,)"
                    R"("shift":false,"alt":true,"meta":false})"));
  EXPECT_TRUE(action_.ctrl);
  EXPECT_FALSE(action_.shift);
  EXPECT_TRUE(action_.alt);
  EXPECT_FALSE(action_.meta);
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_double_click","id":7,"ctrl":false,)"
                    R"("shift":true,"alt":false,"meta":true})"));
  EXPECT_TRUE(action_.shift);
  EXPECT_TRUE(action_.meta);
}

TEST_F(PageActionTest, TabDoubleClickNeedsTheIdAndEveryModifier) {
  ExpectRejected(
      R"({"v":1,"type":"tab_double_click","ctrl":false,"shift":false,)"
      R"("alt":false,"meta":false})");
  ExpectRejected(R"({"v":1,"type":"tab_double_click","id":1})");
  ExpectRejected(
      R"({"v":1,"type":"tab_double_click","id":1,"ctrl":false,"shift":false,)"
      R"("alt":false})");
  ExpectRejected(
      R"({"v":1,"type":"tab_double_click","id":1,"ctrl":"no","shift":false,)"
      R"("alt":false,"meta":false})");
}

TEST_F(PageActionTest, IdMustBeAPlainNonNegativeInteger) {
  ExpectRejected(R"({"v":1,"type":"tab_select"})");
  ExpectRejected(R"({"v":1,"type":"tab_select","id":-1})");
  ExpectRejected(R"({"v":1,"type":"tab_select","id":1.5})");
  ExpectRejected(R"({"v":1,"type":"tab_select","id":1e2})");
  ExpectRejected(R"({"v":1,"type":"tab_select","id":"7"})");
  ExpectRejected(R"({"v":1,"type":"tab_select","id":null})");
  ExpectRejected(R"({"v":1,"type":"tab_select","id":true})");
  ExpectRejected(R"({"v":1,"type":"tab_select","id":2147483648})");
  ExpectRejected(R"({"v":1,"type":"tab_close","id":99999999999999999999})");
  ExpectRejected(R"({"v":1,"type":"tab_close","id":[1]})");
}

TEST_F(PageActionTest, LaterDuplicateIdDecides) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_select","id":1,"id":2})"));
  EXPECT_EQ(2, action_.id);
  ExpectRejected(R"({"v":1,"type":"tab_select","id":1,"id":"x"})");
}

TEST_F(PageActionTest, SetMutedCarriesTheWantedState) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_set_muted","id":102,"muted":true})"));
  EXPECT_EQ(PageActionKind::kTabSetMuted, action_.kind);
  EXPECT_EQ(102, action_.id);
  EXPECT_TRUE(action_.muted);
  ASSERT_TRUE(
      Parse(R"({"v":1,"type":"tab_set_muted","id":102,"muted":false})"));
  EXPECT_FALSE(action_.muted);
}

TEST_F(PageActionTest, SetMutedNeedsABooleanAndAnId) {
  ExpectRejected(R"({"v":1,"type":"tab_set_muted","id":1})");
  ExpectRejected(R"({"v":1,"type":"tab_set_muted","muted":true})");
  ExpectRejected(R"({"v":1,"type":"tab_set_muted","id":1,"muted":"true"})");
  ExpectRejected(R"({"v":1,"type":"tab_set_muted","id":1,"muted":1})");
  ExpectRejected(R"({"v":1,"type":"tab_set_muted","id":1,"muted":null})");
}

// A drag of a tab row in the list: the tab and the tab it is to stand
// before, 0 for after the last one (protocol/README.md, "Slices tabs and
// nav").
TEST_F(PageActionTest, TabMoveCarriesTheTabAndTheOneItGoesBefore) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_move","id":101,"before":102})"));
  EXPECT_EQ(PageActionKind::kTabMove, action_.kind);
  EXPECT_EQ(101, action_.id);
  EXPECT_EQ(102, action_.before);
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_move","id":101,"before":0})"));
  EXPECT_EQ(0, action_.before);
}

TEST_F(PageActionTest, TabMoveNeedsAPlainNonNegativeBefore) {
  ExpectRejected(R"({"v":1,"type":"tab_move","id":101})");
  ExpectRejected(R"({"v":1,"type":"tab_move","before":102})");
  ExpectRejected(R"({"v":1,"type":"tab_move","id":101,"before":-1})");
  ExpectRejected(R"({"v":1,"type":"tab_move","id":101,"before":1.5})");
  ExpectRejected(R"({"v":1,"type":"tab_move","id":101,"before":"102"})");
  ExpectRejected(R"({"v":1,"type":"tab_move","id":101,"before":null})");
  ExpectRejected(R"({"v":1,"type":"tab_move","id":101,"before":true})");
  ExpectRejected(R"({"v":1,"type":"tab_move","id":101,"before":2147483648})");
}

// A drag of a pinned cell: its record and the one it is to stand before, ""
// for after the last one (protocol/README.md, "Slice pinned").
TEST_F(PageActionTest, PinMoveCarriesTheRecordAndTheOneItGoesBefore) {
  ASSERT_TRUE(
      Parse(R"({"v":1,"type":"pin_move","guid":"A","before_guid":"C"})"));
  EXPECT_EQ(PageActionKind::kPinMove, action_.kind);
  EXPECT_EQ("A", action_.guid);
  EXPECT_EQ("C", action_.before_guid);
  ASSERT_TRUE(
      Parse(R"({"v":1,"type":"pin_move","guid":"A","before_guid":""})"));
  EXPECT_EQ("", action_.before_guid);
}

TEST_F(PageActionTest, PinMoveNeedsAGuidAndATextToStandBefore) {
  ExpectRejected(R"({"v":1,"type":"pin_move","before_guid":"C"})");
  ExpectRejected(R"({"v":1,"type":"pin_move","guid":"","before_guid":"C"})");
  ExpectRejected(R"({"v":1,"type":"pin_move","guid":"A"})");
  ExpectRejected(R"({"v":1,"type":"pin_move","guid":"A","before_guid":null})");
  ExpectRejected(R"({"v":1,"type":"pin_move","guid":"A","before_guid":3})");
  ExpectRejected(R"({"v":1,"type":"pin_move","guid":"A","before_guid":true})");
  ExpectRejected(R"({"v":1,"type":"pin_move","guid":"A","before":0})");
}

// Another action does not read the member: a stray one changes nothing.
TEST_F(PageActionTest, BeforeIsOnlyTheMovesMember) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_select","id":101,"before":102})"));
  EXPECT_EQ(0, action_.before);
}

TEST_F(PageActionTest, NavigateCarriesTheTextUnescaped) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"navigate","text":"hello world"})"));
  EXPECT_EQ(PageActionKind::kNavigate, action_.kind);
  EXPECT_EQ("hello world", action_.text);
  ASSERT_TRUE(Parse(R"({"v":1,"type":"navigate","text":"a\"b\\c\/d\n\te"})"));
  EXPECT_EQ("a\"b\\c/d\n\te", action_.text);
  ASSERT_TRUE(
      Parse(R"({"v":1,"type":"navigate","text":"\u00e9\ud83d\ude00"})"));
  EXPECT_EQ("\xC3\xA9\xF0\x9F\x98\x80", action_.text);
  ASSERT_TRUE(Parse(R"({"v":1,"type":"navigate","text":""})"));
  EXPECT_EQ("", action_.text);
}

TEST_F(PageActionTest, NavigateNeedsAString) {
  ExpectRejected(R"({"v":1,"type":"navigate"})");
  ExpectRejected(R"({"v":1,"type":"navigate","text":7})");
  ExpectRejected(R"({"v":1,"type":"navigate","text":null})");
  ExpectRejected(R"({"v":1,"type":"navigate","text":"x","text":5})");
  ExpectRejected(R"({"v":1,"type":"navigate","text":"bad \q escape"})");
  ExpectRejected(R"({"v":1,"type":"navigate","text":"unterminated})");
}

TEST_F(PageActionTest, EnvelopeIsChecked) {
  ExpectRejected(R"({"type":"tab_new"})");
  ExpectRejected(R"({"v":2,"type":"tab_new"})");
  ExpectRejected(R"({"v":"1","type":"tab_new"})");
  ExpectRejected(R"({"v":1.0,"type":"tab_new"})");
  ExpectRejected(R"({"v":1})");
  ExpectRejected(R"({"v":1,"type":7})");
  ExpectRejected(R"({"v":1,"type":"tab_unknown"})");
  ExpectRejected(
      R"({"v":1,"type":"content_rect","x":1,"y":1,"width":1,"height":1})");
  ExpectRejected(R"({"v":1,"type":"tab_new"} trailing)");
  ExpectRejected(R"({"v":1,"type":"tab_new")");
  ExpectRejected("");
  ExpectRejected("[]");
}

TEST_F(PageActionTest, MembersTheTypeDoesNotNeedAreIgnored) {
  ASSERT_TRUE(Parse(R"({"v":1,"type":"tab_new","id":"x","extra":{"a":[1]}})"));
  EXPECT_EQ(PageActionKind::kTabNew, action_.kind);
  ASSERT_TRUE(Parse(R"({"v":1,"type":"nav_back","text":5,"muted":3})"));
  EXPECT_EQ(PageActionKind::kNavBack, action_.kind);
}

TEST_F(PageActionTest, NullOutputIsRejectedWithoutCrashing) {
  EXPECT_FALSE(ParsePageAction(R"({"v":1,"type":"tab_new"})", nullptr));
}

}  // namespace

TEST(ShellJsonTest, ParsesEachOnboardingMessage) {
  OnboardingMessage m;
  ASSERT_TRUE(ParseOnboardingMessage(R"({"v":1,"type":"onb_sign_in"})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kSignIn);
  ASSERT_TRUE(
      ParseOnboardingMessage(R"({"v":1,"type":"onb_cancel_sign_in"})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kCancelSignIn);
  ASSERT_TRUE(ParseOnboardingMessage(R"({"v":1,"type":"onb_back"})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kBack);
  ASSERT_TRUE(ParseOnboardingMessage(
      R"({"v":1,"type":"onb_guest","share_metrics":true,"consent":false})",
      &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kGuest);
  EXPECT_TRUE(m.share_metrics);
  EXPECT_FALSE(m.consent);
  ASSERT_TRUE(ParseOnboardingMessage(
      R"({"v":1,"type":"onb_guest","share_metrics":false,"consent":true})",
      &m));
  EXPECT_TRUE(m.consent);
  ASSERT_TRUE(ParseOnboardingMessage(R"({"v":1,"type":"onb_guest_view"})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kGuestView);
  ASSERT_TRUE(ParseOnboardingMessage(
      R"({"v":1,"type":"onb_finish","share_metrics":false})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kFinish);
  EXPECT_FALSE(m.share_metrics);
  ASSERT_TRUE(ParseOnboardingMessage(
      R"({"v":1,"type":"onb_name","text":"A\u00e9 \"x\""})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kName);
  EXPECT_EQ(m.text, "A\xC3\xA9 \"x\"");
  ASSERT_TRUE(ParseOnboardingMessage(
      R"({"v":1,"type":"onb_link","text":"http://a/"})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kLink);
  EXPECT_EQ(m.text, "http://a/");
  ASSERT_TRUE(ParseOnboardingMessage(
      R"({"v":1,"type":"onb_layout","text":"performance"})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kLayout);
  EXPECT_EQ(m.text, "performance");
  ASSERT_TRUE(ParseOnboardingMessage(
      R"({"v":1,"type":"onb_login_area","x":1,"y":2,"width":3,"height":4})",
      &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kLoginArea);
  EXPECT_EQ(m.rect.x, 1);
  EXPECT_EQ(m.rect.y, 2);
  EXPECT_EQ(m.rect.width, 3);
  EXPECT_EQ(m.rect.height, 4);
}

TEST(ShellJsonTest, RefusesAnOnboardingMessageThatIsNotWellFormed) {
  OnboardingMessage m;
  m.type = OnboardingMessage::Type::kLink;
  m.text = "kept";
  for (const char* json :
       {"", "{", "[]", R"({"v":1})", R"({"type":"onb_sign_in"})",
        R"({"v":2,"type":"onb_sign_in"})", R"({"v":1,"type":"onb_nope"})",
        R"({"v":1,"type":"tab_new"})",
        // A needed member missing or of the wrong kind.
        R"({"v":1,"type":"onb_guest"})",
        R"({"v":1,"type":"onb_guest","share_metrics":true})",
        R"({"v":1,"type":"onb_guest","share_metrics":true,"consent":"yes"})",
        R"({"v":1,"type":"onb_guest","share_metrics":"true"})",
        R"({"v":1,"type":"onb_guest","share_metrics":1})",
        R"({"v":1,"type":"onb_name"})", R"({"v":1,"type":"onb_name","text":5})",
        R"({"v":1,"type":"onb_link"})", R"({"v":1,"type":"onb_layout"})",
        R"({"v":1,"type":"onb_layout","text":5})",
        R"({"v":1,"type":"onb_login_area","x":1,"y":2,"width":3})",
        R"({"v":1,"type":"onb_login_area","x":-1,"y":2,"width":3,"height":4})",
        R"({"v":1,"type":"onb_login_area","x":1,"y":2,"width":3,"height":1.5})",
        R"({"v":1,"type":"onb_sign_in"} trailing)"}) {
    EXPECT_FALSE(ParseOnboardingMessage(json, &m)) << json;
  }
  EXPECT_EQ(m.type, OnboardingMessage::Type::kLink);
  EXPECT_EQ(m.text, "kept");
  EXPECT_FALSE(
      ParseOnboardingMessage(R"({"v":1,"type":"onb_sign_in"})", nullptr));
}

TEST(ShellJsonTest, TheOnboardingStateEscapesWhatTheUserTyped) {
  OnboardingView view;
  view.page = "setName";
  view.prefilled_name = "A\"b\\c\n";
  view.name_status = "failed";
  view.sign_in_failed = true;
  view.sign_in_timed_out = true;
  view.metrics_default = false;
  view.busy = true;
  view.token_save_failed = true;
  view.session_may_return = true;
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"onb_state","page":"setName","sign_in_failed":true,)"
      R"("sign_in_timed_out":true,)"
      R"("prefilled_name":"A\"b\\c\n","name_status":"failed",)"
      R"("metrics_default":false,"busy":true,)"
      R"("token_save_failed":true,"session_may_return":true,)"
      R"("guest_offered":true,"close_button":"trailing"})",
      MakeOnboardingState(view)));
}

// The page draws the window's one close button where the desktop's
// layout puts close, or none with the system's frame.
TEST(ShellJsonTest, TheOnboardingStateSaysWhereTheCloseButtonIs) {
  OnboardingView view;
  view.page = "login";
  for (const char* side : {"leading", "trailing", "none"}) {
    view.close_button = side;
    EXPECT_TRUE(JsonEq(std::string("\"") + side + "\"",
                       Member(MakeOnboardingState(view), "close_button")))
        << side;
  }
}

TEST(ShellJsonTest, ParsesTheOnboardingClose) {
  OnboardingMessage m;
  ASSERT_TRUE(ParseOnboardingMessage(R"({"v":1,"type":"onb_close"})", &m));
  EXPECT_EQ(m.type, OnboardingMessage::Type::kClose);
  EXPECT_FALSE(ParseOnboardingMessage(R"({"v":2,"type":"onb_close"})", &m));
}

}  // namespace phi_client

namespace phi_client {

// ---- Settings window ------------------------------------------------

TEST(ShellJsonTest, ParsesEachSettingsMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(R"({"v":1,"type":"set_sign_out"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSignOut);
  ASSERT_TRUE(ParseSettingsMessage(R"({"v":1,"type":"set_close"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kClose);
}

TEST(ShellJsonTest, ParsesTheGeneralPanesMessages) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_new_tab","text":"omnibox"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kNewTab);
  EXPECT_EQ(m.text, "omnibox");
  // The engine and the folder requests name the profile.
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_engine","profile_id":"P 1","text":"bing.com"})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kEngine);
  EXPECT_EQ(m.profile_id, "P 1");
  EXPECT_EQ(m.text, "bing.com");
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_open","profile_id":"P 1","text":"privacy"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kOpenPage);
  EXPECT_EQ(m.text, "privacy");
  // Advanced "Additional browser settings": no profile and no text.
  ASSERT_TRUE(
      ParseSettingsMessage(R"({"v":1,"type":"set_open_settings"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kOpenSettings);
  // Each needs its text, and the engine its profile.
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_engine","profile_id":"P"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_engine","text":"bing.com"})", &m));
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_folder","profile_id":"P 1"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kChooseFolder);
  EXPECT_EQ(m.profile_id, "P 1");
  EXPECT_EQ(m.text, "");
  EXPECT_FALSE(ParseSettingsMessage(R"({"v":1,"type":"set_folder"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_folder","profile_id":""})", &m));
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_open","text":3})", &m));
}

// The page says whose settings it shows.
TEST(ShellJsonTest, ParsesTheProfileShowMessageWithItsId) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_show","profile_id":"Profile 1"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kShowProfile);
  EXPECT_EQ(m.profile_id, "Profile 1");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_profile_show"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_show","profile_id":""})", &m));
}

TEST(ShellJsonTest, ParsesTheProfileHideMessageWithItsId) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_hide","profile_id":"Profile 1"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kHideProfile);
  EXPECT_EQ(m.profile_id, "Profile 1");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_profile_hide"})", &m));
}

TEST(ShellJsonTest, TheSettingsStateNamesTheProfileOfItsSettings) {
  SettingsView view;
  view.settings_profile = "Profile \"1\"";
  EXPECT_TRUE(JsonEq(R"("Profile \"1\"")",
                     Member(MakeSettingsState(view), "settings_profile")));
  EXPECT_EQ(Member(MakeSettingsState(view), "settings_loading"), "(absent)");
  view.settings_loading = true;
  EXPECT_TRUE(
      JsonEq(R"(true)", Member(MakeSettingsState(view), "settings_loading")));
}

TEST(ShellJsonTest, ParsesTheProfileCreateMessageWithItsName) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_create","text":"Work"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kCreateProfile);
  EXPECT_EQ(m.text, "Work");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_profile_create"})", &m));
}

TEST(ShellJsonTest,
     TheSettingsStateNamesTheProfileJustCreatedOnlyWhenThereIsOne) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "created"), "(absent)");
  view.created = "Profile 1";
  EXPECT_TRUE(
      JsonEq(R"("Profile 1")", Member(MakeSettingsState(view), "created")));
}

TEST(ShellJsonTest, ParsesTheProfileRenameMessageWithItsIdAndName) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_rename","profile_id":"Profile 1",)"
      R"("text":"Projects"})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kRenameProfile);
  EXPECT_EQ(m.profile_id, "Profile 1");
  EXPECT_EQ(m.text, "Projects");
  // Both members are required, and the id may not be empty.
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_rename","text":"Projects"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_rename","profile_id":"P"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_rename","profile_id":"","text":"x"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_rename","profile_id":3,"text":"x"})", &m));
}

// The Spaces pane's icon and colour messages carry the
// Space's id and the value.
TEST(ShellJsonTest, ParsesTheSpaceIconAndThemeMessagesWithTheirSpaceId) {
  SettingsMessage m;
  ASSERT_TRUE(
      ParseSettingsMessage(R"({"v":1,"type":"set_space_icon","space_id":"s2",)"
                           R"("text":"phi:phi-icon-camera"})",
                           &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSpaceIcon);
  EXPECT_EQ(m.space_id, "s2");
  EXPECT_EQ(m.text, "phi:phi-icon-camera");
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_theme","space_id":"s2","text":"coral"})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSpaceTheme);
  EXPECT_EQ(m.space_id, "s2");
  EXPECT_EQ(m.text, "coral");
  for (const char* type : {"set_space_icon", "set_space_theme"}) {
    const std::string t = type;
    // The id and the text are both required; the id may not be empty or
    // another kind; a profile_id is not a space_id.
    EXPECT_FALSE(ParseSettingsMessage(
        R"({"v":1,"type":")" + t + R"(","text":"x"})", &m));
    EXPECT_FALSE(ParseSettingsMessage(
        R"({"v":1,"type":")" + t + R"(","space_id":"s2"})", &m));
    EXPECT_FALSE(ParseSettingsMessage(
        R"({"v":1,"type":")" + t + R"(","space_id":"","text":"x"})", &m));
    EXPECT_FALSE(ParseSettingsMessage(
        R"({"v":1,"type":")" + t + R"(","space_id":3,"text":"x"})", &m));
    EXPECT_FALSE(ParseSettingsMessage(
        R"({"v":1,"type":")" + t + R"(","profile_id":"s2","text":"x"})", &m));
  }
}

// A Space's name typed in its row.
TEST(ShellJsonTest, ParsesTheSpaceRenameMessageWithItsIdAndName) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_rename","space_id":"space-2",)"
      R"("text":" Play "})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kRenameSpace);
  EXPECT_EQ(m.space_id, "space-2");
  EXPECT_EQ(m.text, " Play ");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_rename","text":"Play"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_rename","space_id":"s"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_rename","space_id":"","text":"x"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_rename","space_id":3,"text":"x"})", &m));
  // The profile's id is not the Space's.
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_rename","profile_id":"P","text":"x"})", &m));
}

// The Space whose deletion the user confirmed.
TEST(ShellJsonTest, ParsesTheSpaceDeleteMessageWithItsIdAndNoText) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_delete","space_id":"space-2"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kDeleteSpace);
  EXPECT_EQ(m.space_id, "space-2");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_space_delete"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_delete","space_id":""})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_delete","space_id":3})", &m));
  // The profile's id is not the Space's.
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_delete","profile_id":"P"})", &m));
}

// The new Space the dialog asked for. The name may be
// empty (the client names it); the profile, the request and the three strings
// of the look must be there.
TEST(ShellJsonTest, ParsesTheSpaceCreateMessageWithItsLook) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":" Work ","profile_id":"P 1","icon":"phi:phi-icon-mail","theme":"mint","color":"#8AE25A","request":"r1"})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kCreateSpace);
  EXPECT_EQ(m.text, " Work ");
  EXPECT_EQ(m.profile_id, "P 1");
  EXPECT_EQ(m.icon, "phi:phi-icon-mail");
  EXPECT_EQ(m.theme, "mint");
  EXPECT_EQ(m.color, "#8AE25A");
  EXPECT_EQ(m.request, "r1");
  // An empty name is allowed.
  EXPECT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P","icon":"i","theme":"t","color":"c","request":"r"})",
      &m));
  // Each of the others is needed.
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","profile_id":"P","icon":"i","theme":"t","color":"c","request":"r"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"","icon":"i","theme":"t","color":"c","request":"r"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P","theme":"t","color":"c","request":"r"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P","icon":"i","color":"c","request":"r"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P","icon":"i","theme":"t","request":"r"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P","icon":"i","theme":"t","color":"c"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P","icon":"i","theme":"t","color":"c","request":""})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_create","text":"","profile_id":"P","icon":3,"theme":"t","color":"c","request":"r"})",
      &m));
}

// The answer to the last create stays in every state after it, named by the
// page's request, until the next create replaces it.
TEST(ShellJsonTest,
     TheSettingsStateCarriesTheLastCreateAnswerOnlyWhenThereIsOne) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "space_create"), "(absent)");
  view.space_create_request = "r 1";
  view.space_create_ok = true;
  EXPECT_TRUE(JsonEq(R"({"request":"r 1","ok":true})",
                     Member(MakeSettingsState(view), "space_create")));
  view.space_create_ok = false;
  EXPECT_TRUE(JsonEq(R"({"request":"r 1","ok":false})",
                     Member(MakeSettingsState(view), "space_create")));
}

// A custom filter list to add: the page's token and exactly one source.
std::string ContentBlockingAdd(const std::string& members) {
  return R"({"v":1,"type":"set_content_blocking_add",)" + members + "}";
}

TEST(ShellJsonTest, ParsesAnAddedCustomListWithItsTokenAndItsOneSource) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      ContentBlockingAdd(
          R"("profile_id":"P 1","request":"r1","text":"Mine","url":"http://a/l.txt")"),
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kContentBlockingAdd);
  EXPECT_EQ(m.profile_id, "P 1");
  EXPECT_EQ(m.request, "r1");
  EXPECT_EQ(m.text, "Mine");
  EXPECT_EQ(m.url, "http://a/l.txt");
  EXPECT_EQ(m.rules, "");
  ASSERT_TRUE(ParseSettingsMessage(
      ContentBlockingAdd(
          R"("profile_id":"P 1","request":"r2","text":"Typed","url":"","rules":" ||a^\n\n! \u00e9 ")"),
      &m));
  EXPECT_EQ(m.request, "r2");
  EXPECT_EQ(m.url, "");
  EXPECT_EQ(m.rules, " ||a^\n\n! \xc3\xa9 ");
}

TEST(ShellJsonTest, DropsAnAddedCustomListWithoutATokenOrWithoutOneSource) {
  const std::string longest(128, 'r');
  SettingsMessage m;
  EXPECT_TRUE(ParseSettingsMessage(
      ContentBlockingAdd(
          R"("profile_id":"P","text":"n","url":"u","request":")" + longest +
          "\""),
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      ContentBlockingAdd(
          R"("profile_id":"P","text":"n","url":"u","request":"r)" + longest +
          "\""),
      &m));
  for (const char* members : {
           R"("profile_id":"P","text":"n","url":"u")",
           R"("profile_id":"P","text":"n","url":"u","request":"")",
           R"("profile_id":"P","text":"n","url":"u","request":7)",
           R"("profile_id":"P","request":"r","url":"u")",
           R"("text":"n","request":"r","url":"u")",
           R"("profile_id":"","text":"n","request":"r","url":"u")",
           R"("profile_id":"P","text":"n","request":"r")",
           R"("profile_id":"P","text":"n","request":"r","url":"","rules":"")",
           R"("profile_id":"P","text":"n","request":"r","url":["u"])",
           R"("profile_id":"P","text":"n","request":"r","url":"u","rules":"x")",
       }) {
    EXPECT_FALSE(ParseSettingsMessage(ContentBlockingAdd(members), &m))
        << members;
  }
}

// Rules are often pasted whole: many lines, which arrive byte for byte.
TEST(ShellJsonTest, ReadsAMegabyteOfTypedRulesByteForByte) {
  std::string rules;
  for (int i = 0; rules.size() < size_t{1024} * 1024; ++i) {
    rules += "||host-" + std::to_string(i) + ".example^\n";
  }
  base::DictValue message = base::DictValue()
                                .Set("v", 1)
                                .Set("type", "set_content_blocking_add")
                                .Set("profile_id", "P")
                                .Set("request", "r")
                                .Set("text", "Big")
                                .Set("rules", rules);
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(WriteJson(message), &m));
  EXPECT_TRUE(m.rules == rules) << m.rules.size() << " bytes";
}

TEST(ShellJsonTest, ParsesTheCustomListToRemove) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_content_blocking_remove","profile_id":"P","text":"custom-1"})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kContentBlockingRemove);
  EXPECT_EQ(m.profile_id, "P");
  EXPECT_EQ(m.text, "custom-1");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_content_blocking_remove","profile_id":"","text":"custom-1"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_content_blocking_remove","profile_id":"P"})", &m));
}

// The answer to the last added list, named by the page's request.
TEST(ShellJsonTest, TheSettingsStateCarriesTheLastAddAnswerOnlyWhenThereIsOne) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "content_blocking_add"),
            "(absent)");
  view.content_blocking_add = {.request = "r 1", .ok = true, .error = ""};
  EXPECT_TRUE(JsonEq(R"({"request":"r 1","ok":true,"error":""})",
                     Member(MakeSettingsState(view), "content_blocking_add")));
  view.content_blocking_add = {
      .request = "r 2", .ok = false, .error = "not \"added\""};
  EXPECT_TRUE(JsonEq(R"({"request":"r 2","ok":false,"error":"not \"added\""})",
                     Member(MakeSettingsState(view), "content_blocking_add")));
}

// The Space and the profile the user confirmed in the
// pane's change of profile.
TEST(ShellJsonTest, ParsesTheSpaceProfileMessageWithBothIds) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_profile","space_id":"space-2",)"
      R"("profile_id":"Profile 1"})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSpaceProfile);
  EXPECT_EQ(m.space_id, "space-2");
  EXPECT_EQ(m.profile_id, "Profile 1");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_profile","space_id":"space-2"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_profile","profile_id":"P"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_profile","space_id":"","profile_id":"P"})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_profile","space_id":"s","profile_id":""})",
      &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_space_profile","space_id":3,"profile_id":"P"})",
      &m));
}

TEST(ShellJsonTest, TheSettingsStateSaysARenameFailedOnlyWhenItDid) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "rename_failed"), "(absent)");
  view.rename_failed = true;
  EXPECT_TRUE(
      JsonEq(R"(true)", Member(MakeSettingsState(view), "rename_failed")));
}

// The delete request names the profile and nothing else.
TEST(ShellJsonTest, ParsesTheProfileDeleteMessageWithItsId) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_delete","profile_id":"Profile 1"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kDeleteProfile);
  EXPECT_EQ(m.profile_id, "Profile 1");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_profile_delete"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_delete","profile_id":""})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_profile_delete","profile_id":7})", &m));
}

TEST(ShellJsonTest, TheSettingsStateSaysWhyADeleteFailedOnlyWhenItDid) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "delete_failed"), "(absent)");
  view.delete_failed = SettingsView::DeleteFailure::kInUse;
  EXPECT_TRUE(
      JsonEq(R"("in_use")", Member(MakeSettingsState(view), "delete_failed")));
  view.delete_failed = SettingsView::DeleteFailure::kUnknown;
  EXPECT_TRUE(
      JsonEq(R"("unknown")", Member(MakeSettingsState(view), "delete_failed")));
}

TEST(ShellJsonTest, DropsMalformedSettingsMessages) {
  SettingsMessage m;
  m.type = SettingsMessage::Type::kClose;
  for (const char* json :
       {"", "{", "[]", R"({"type":"set_sign_out"})",
        R"({"v":2,"type":"set_sign_out"})", R"({"v":1,"type":"onb_sign_in"})",
        R"({"v":1,"type":"set_other"})"}) {
    EXPECT_FALSE(ParseSettingsMessage(json, &m)) << json;
  }
  EXPECT_EQ(m.type, SettingsMessage::Type::kClose);  // Untouched.
  EXPECT_FALSE(ParseSettingsMessage(R"({"v":1,"type":"set_close"})", nullptr));
}

TEST(ShellJsonTest, TheSettingsStateNamesTheAccount) {
  SettingsView view;
  view.signed_in = true;
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"set_state","account":"signedIn",)"
                     R"("new_tab":"ntp","settings_profile":"","engines":[],)"
                     R"("engine":"","download_dir":"","profiles":[],)"
                     R"("spaces":[],"default_space":"","pin_scope":"profile",)"
                     R"("agent_profiles":[],"skill_targets":[]})",
                     MakeSettingsState(view)));
  view.signed_in = false;
  EXPECT_TRUE(JsonEq(R"("guest")", Member(MakeSettingsState(view), "account")));
}

TEST(ShellJsonTest, TheSettingsStateCarriesTheGeneralPane) {
  SettingsView view;
  view.new_tab_omnibox = true;
  view.engines = {{"google.com", "Google"}, {"x\"y", "X \"Y\""}};
  view.engine = "google.com";
  view.download_dir = "/home/u/Down \"x\"";
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"set_state","account":"guest",)"
             R"("new_tab":"omnibox","settings_profile":"",)"
             R"("engines":[{"keyword":"google.com",)"
             R"("name":"Google"},{"keyword":"x\"y","name":"X \"Y\""}],)"
             R"("engine":"google.com","download_dir":"/home/u/Down \"x\"",)"
             R"("profiles":[],"spaces":[],"default_space":"",)"
             R"("pin_scope":"profile",)"
             R"("agent_profiles":[],"skill_targets":[]})",
             MakeSettingsState(view)));
}

// The two switches are left out while off, the list is always
// there.
TEST(ShellJsonTest, TheSettingsStateCarriesTheDeveloperSwitches) {
  SettingsView view;
  view.developer_mode = true;
  view.agent_profiles = {{"P \"1\"", "Wo\"rk", false}};
  const std::string on = MakeSettingsState(view);
  EXPECT_TRUE(JsonEq(R"(true)", Member(on, "developer_mode"))) << on;
  EXPECT_EQ(Member(on, "agent_access"), "(absent)") << on;
  EXPECT_TRUE(JsonEq(R"([{"id":"P \"1\"","name":"Wo\"rk","allowed":false}])",
                     Member(on, "agent_profiles")))
      << on;
  view.agent_access = true;
  EXPECT_TRUE(
      JsonEq(R"(true)", Member(MakeSettingsState(view), "agent_access")));
}

// The targets always, the question and the notice only when
// there is one; a notice is "installed" or "failed", never both.
TEST(ShellJsonTest, TheSettingsStateCarriesTheSkillInstaller) {
  SettingsView view;
  view.skill_targets = {{"a\"b", "N \"1\"", "~/.x", false, "m\"i"}};
  const std::string plain = MakeSettingsState(view);
  EXPECT_TRUE(JsonEq(R"([{"id":"a\"b","name":"N \"1\"","folder":"~/.x",)"
                     R"("image":"m\"i","installed":false}])",
                     Member(plain, "skill_targets")));
  EXPECT_EQ(Member(plain, "skill_question"), "(absent)");
  EXPECT_EQ(Member(plain, "skill_notice"), "(absent)");
  view.skill_question = "/h/\"p\"";
  view.skill_installed = {"A", "B"};
  view.skill_failed = {"ignored"};
  const std::string busy = MakeSettingsState(view);
  EXPECT_TRUE(JsonEq(R"("/h/\"p\"")", Member(busy, "skill_question")));
  EXPECT_TRUE(
      JsonEq(R"({"installed":["A","B"]})", Member(busy, "skill_notice")));
  view.skill_question.clear();
  view.skill_installed.clear();
  EXPECT_TRUE(JsonEq(R"({"failed":["ignored"]})",
                     Member(MakeSettingsState(view), "skill_notice")));
}

TEST(ShellJsonTest, ParsesTheSkillMessages) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_skill_install","text":"all"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSkillInstall);
  EXPECT_EQ(m.text, "all");
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_skill_answer","text":"cancel"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSkillAnswer);
  EXPECT_EQ(m.text, "cancel");
  // The text is required.
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_skill_install"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_skill_answer","text":1})", &m));
}

TEST(ShellJsonTest, ParsesTheDeveloperMessages) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_developer_mode","text":"on"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kDeveloperMode);
  EXPECT_EQ(m.text, "on");
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_agent_access","text":"off"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kAgentAccess);
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_agent_profile","profile_id":"P 1","text":"off"})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kAgentProfile);
  EXPECT_EQ(m.profile_id, "P 1");
  // A text is needed, and a profile for the profile's switch.
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_developer_mode"})", &m));
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_agent_profile","text":"on"})", &m));
}

// The switch is left out while off.
TEST(ShellJsonTest, TheSettingsStateCarriesTheDoubleClickSwitchWhileOn) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "double_click_close"), "(absent)");
  view.double_click_close = true;
  EXPECT_TRUE(
      JsonEq(R"(true)", Member(MakeSettingsState(view), "double_click_close")));
}

TEST(ShellJsonTest, ParsesTheDoubleClickMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_double_click_close","text":"on"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kDoubleClickClose);
  EXPECT_EQ(m.text, "on");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_double_click_close"})", &m));
}

// The switch is left out while off.
TEST(ShellJsonTest, TheSettingsStateCarriesTheGroupLinksSwitchWhileOn) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "group_tabs_from_links"),
            "(absent)");
  view.group_tabs_from_links = true;
  EXPECT_TRUE(JsonEq(R"(true)",
                     Member(MakeSettingsState(view), "group_tabs_from_links")));
}

TEST(ShellJsonTest, ParsesAShortcutChange) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_shortcut","command_id":34014,)"
      R"("key":{"vk":120,"ctrl":true,"shift":false,"alt":true}})",
      &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSetShortcut);
  EXPECT_EQ(m.command_id, 34014);
  ASSERT_TRUE(m.shortcut_key);
  const auto key = m.shortcut_key.value_or(phi_framework::PhiShellChord{});
  EXPECT_EQ(key.vk, 120);
  EXPECT_EQ(key.modifiers,
            phi_framework::kShellKeyCtrl | phi_framework::kShellKeyAlt);
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_shortcut","command_id":34014,"key":null})", &m));
  EXPECT_FALSE(m.shortcut_key);
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_shortcut_reset","command_id":40010})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kResetShortcut);
  EXPECT_EQ(m.command_id, 40010);
}

TEST(ShellJsonTest, DropsAMalformedShortcutChange) {
  SettingsMessage m;
  for (const char* json : {
           R"({"v":1,"type":"set_shortcut","key":null})",
           R"({"v":1,"type":"set_shortcut","command_id":"1","key":null})",
           R"({"v":1,"type":"set_shortcut","command_id":1})",
           R"({"v":1,"type":"set_shortcut","command_id":1,"key":"Ctrl+T"})",
           R"({"v":1,"type":"set_shortcut","command_id":1,"key":{"vk":"84",)"
           R"("ctrl":true,"shift":false,"alt":false}})",
           R"({"v":1,"type":"set_shortcut","command_id":1,"key":{"vk":84.5,)"
           R"("ctrl":true,"shift":false,"alt":false}})",
           R"({"v":1,"type":"set_shortcut","command_id":1,"key":{"vk":84,)"
           R"("ctrl":true,"shift":false}})",
           R"({"v":1,"type":"set_shortcut_reset"})",
           R"({"v":1,"type":"set_shortcut_recording"})",
       }) {
    EXPECT_FALSE(ParseSettingsMessage(json, &m)) << json;
  }
}

TEST(ShellJsonTest, ParsesTheGroupLinksMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_group_tabs_from_links","text":"on"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kGroupTabsFromLinks);
  EXPECT_EQ(m.text, "on");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_group_tabs_from_links"})", &m));
}

// The switch is on by default, so the state says so only
// while it is off.
TEST(ShellJsonTest, TheSettingsStateCarriesTheRestoreSwitchOnlyWhileOff) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "restore_last_session"),
            "(absent)");
  view.restore_last_session = false;
  EXPECT_TRUE(JsonEq(R"(false)",
                     Member(MakeSettingsState(view), "restore_last_session")));
}

TEST(ShellJsonTest, ParsesTheRestoreMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_restore_last_session","text":"off"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kRestoreLastSession);
  EXPECT_EQ(m.text, "off");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_restore_last_session"})", &m));
}

// The settings page's "layout_mode", left out while Performance;
// the page's choice "set_layout_mode" with its text.
TEST(ShellJsonTest, TheSettingsStateCarriesTheLayoutModeWhenBalanced) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "layout_mode"), "(absent)");
  view.layout_mode = LayoutMode::kBalanced;
  EXPECT_TRUE(
      JsonEq(R"("balanced")", Member(MakeSettingsState(view), "layout_mode")));
}

TEST(ShellJsonTest, ParsesTheLayoutModeMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_layout_mode","text":"balanced"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kLayoutMode);
  EXPECT_EQ(m.text, "balanced");
  EXPECT_FALSE(ParseSettingsMessage(R"({"v":1,"type":"set_layout_mode"})", &m));
}

// The shell page's slice "layout_mode" (protocol/README.md), the
// mode's name; in the full state only once the client has told it.
TEST(ShellJsonTest, TheLayoutModeSliceIsOnlyInTheFullStateWhenKnown) {
  ShellState state;
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                   .contains("layout_mode"));
  state.has_layout_mode = true;
  const base::DictValue full =
      StateOf(MakeStateMessage(state, StateSlices::kAll));
  ASSERT_TRUE(full.FindString("layout_mode"));
  EXPECT_EQ("performance", *full.FindString("layout_mode"));
  state.layout_mode = LayoutMode::kBalanced;
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"layout_mode":"balanced"}})",
             MakeStateMessage(state, StateSlices::kLayoutMode)));
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kTabs))
                   .contains("layout_mode"));
}

// "new_tabs_at_top" is left out while false (Mac's
// default, "At the bottom").
TEST(ShellJsonTest, TheSettingsStateCarriesNewTabsAtTopOnlyWhenTrue) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "new_tabs_at_top"), "(absent)");
  view.new_tabs_at_top = true;
  EXPECT_TRUE(
      JsonEq(R"(true)", Member(MakeSettingsState(view), "new_tabs_at_top")));
}

TEST(ShellJsonTest, ParsesTheNewTabsAtTopMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_new_tabs_at_top","text":"on"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kNewTabsAtTop);
  EXPECT_EQ(m.text, "on");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_new_tabs_at_top"})", &m));
}

// The slice of the shell page's state (protocol/README.md "Slice
// new_tabs_at_top"): in the full state only once the client has told it.
TEST(ShellJsonTest, TheNewTabsAtTopSliceIsOnlyInTheFullStateWhenKnown) {
  ShellState state;
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                   .contains("new_tabs_at_top"));
  state.has_new_tabs_at_top = true;
  EXPECT_EQ(std::optional<bool>(false),
            StateOf(MakeStateMessage(state, StateSlices::kAll))
                .FindBool("new_tabs_at_top"));
  state.new_tabs_at_top = true;
  EXPECT_TRUE(
      JsonEq(R"({"v":1,"type":"state","state":{"new_tabs_at_top":true}})",
             MakeStateMessage(state, StateSlices::kNewTabsAtTop)));
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kTabs))
                   .contains("new_tabs_at_top"));
}

// "always_show_url_path" is left out while off (Mac default),
// and its message.
TEST(ShellJsonTest, TheSettingsStateAndMessageCarryAlwaysShowUrlPath) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "always_show_url_path"),
            "(absent)");
  view.always_show_url_path = true;
  EXPECT_TRUE(JsonEq(R"(true)",
                     Member(MakeSettingsState(view), "always_show_url_path")));
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_always_show_url_path","text":"on"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kAlwaysShowUrlPath);
  EXPECT_EQ(m.text, "on");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_always_show_url_path"})", &m));
}

// "open_tab_indicators" is left out while off,
// "unloaded_tab_indicators" while on (Mac defaults).
TEST(ShellJsonTest,
     TheSettingsStateCarriesTheTabIndicatorSwitchesOffTheirDefaults) {
  SettingsView view;
  const std::string plain = MakeSettingsState(view);
  EXPECT_EQ(Member(plain, "open_tab_indicators"), "(absent)");
  EXPECT_EQ(Member(plain, "unloaded_tab_indicators"), "(absent)");
  view.open_tab_indicators = true;
  view.unloaded_tab_indicators = false;
  const std::string set = MakeSettingsState(view);
  EXPECT_TRUE(JsonEq(R"(true)", Member(set, "open_tab_indicators")));
  EXPECT_TRUE(JsonEq(R"(false)", Member(set, "unloaded_tab_indicators")));
}

TEST(ShellJsonTest, ParsesTheTabIndicatorMessages) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_open_tab_indicators","text":"on"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kOpenTabIndicators);
  EXPECT_EQ(m.text, "on");
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_unloaded_tab_indicators","text":"off"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kUnloadedTabIndicators);
  EXPECT_EQ(m.text, "off");
  EXPECT_FALSE(
      ParseSettingsMessage(R"({"v":1,"type":"set_open_tab_indicators"})", &m));
}

// "keep_pinned_tabs_loaded" is left out while on
// (Mac default), and its message.
TEST(ShellJsonTest, TheSettingsStateCarriesKeepPinnedTabsLoadedWhileOff) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "keep_pinned_tabs_loaded"),
            "(absent)");
  view.keep_pinned_tabs_loaded = false;
  EXPECT_TRUE(JsonEq(
      R"(false)", Member(MakeSettingsState(view), "keep_pinned_tabs_loaded")));
}

TEST(ShellJsonTest, ParsesTheKeepPinnedTabsLoadedMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_keep_pinned_tabs_loaded","text":"off"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kKeepPinnedTabsLoaded);
  EXPECT_EQ(m.text, "off");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_keep_pinned_tabs_loaded"})", &m));
}

// "auto_picture_in_picture" is left out while on (Mac default), and its
// message.
TEST(ShellJsonTest, TheSettingsStateCarriesAutoPictureInPictureWhileOff) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "auto_picture_in_picture"),
            "(absent)");
  view.auto_picture_in_picture = false;
  EXPECT_TRUE(JsonEq(
      R"(false)", Member(MakeSettingsState(view), "auto_picture_in_picture")));
}

TEST(ShellJsonTest, ParsesTheAutoPictureInPictureMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_auto_picture_in_picture","text":"off"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kAutoPictureInPicture);
  EXPECT_EQ(m.text, "off");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_auto_picture_in_picture"})", &m));
}

// "unstyled_operating_page" is left out while off (Mac default),
// and its message.
TEST(ShellJsonTest, TheSettingsStateCarriesTheUnstyledOperatingPageWhileOn) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "unstyled_operating_page"),
            "(absent)");
  view.unstyled_operating_page = true;
  EXPECT_TRUE(JsonEq(
      R"(true)", Member(MakeSettingsState(view), "unstyled_operating_page")));
}

TEST(ShellJsonTest, ParsesTheUnstyledOperatingPageMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_unstyled_operating_page","text":"on"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kUnstyledOperatingPage);
  EXPECT_EQ(m.text, "on");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_unstyled_operating_page"})", &m));
}

// "user_space_operations" is left out while off (Linux's
// default), and its message.
TEST(ShellJsonTest, TheSettingsStateCarriesTheUserSpaceOperationsWhileOn) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "user_space_operations"),
            "(absent)");
  view.user_space_operations = true;
  EXPECT_TRUE(JsonEq(R"(true)",
                     Member(MakeSettingsState(view), "user_space_operations")));
}

TEST(ShellJsonTest, ParsesTheUserSpaceOperationsMessage) {
  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_user_space_operations","text":"off"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kUserSpaceOperations);
  EXPECT_EQ(m.text, "off");
  EXPECT_FALSE(ParseSettingsMessage(
      R"({"v":1,"type":"set_user_space_operations"})", &m));
}

// The default-browser card: "default_browser" is left out while
// the client has not read it, and its two messages carry no fields.
TEST(ShellJsonTest, TheSettingsStateCarriesTheDefaultBrowserOnceRead) {
  SettingsView view;
  EXPECT_EQ(Member(MakeSettingsState(view), "default_browser"), "(absent)");
  for (const char* state : {"default", "not_default", "cannot_set"}) {
    view.default_browser = state;
    EXPECT_TRUE(JsonEq(std::string("\"") + state + "\"",
                       Member(MakeSettingsState(view), "default_browser")))
        << state;
  }
}

TEST(ShellJsonTest, ParsesTheDefaultBrowserMessages) {
  SettingsMessage m;
  ASSERT_TRUE(
      ParseSettingsMessage(R"({"v":1,"type":"set_default_browser"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kSetDefaultBrowser);
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_default_browser_check"})", &m));
  EXPECT_EQ(m.type, SettingsMessage::Type::kCheckDefaultBrowser);
}

// The slice of the shell page's state (protocol/README.md "Slice
// tab_indicators"): both values, always; in the full state only once the
// client has told them.
TEST(ShellJsonTest,
     TheTabIndicatorsSliceIsBothValuesAndOnlyInTheFullStateWhenKnown) {
  ShellState state;
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kAll))
                   .contains("tab_indicators"));
  state.has_tab_indicators = true;
  state.tab_indicators = {true, false};
  const base::DictValue all =
      StateOf(MakeStateMessage(state, StateSlices::kAll));
  const base::DictValue* indicators = all.FindDict("tab_indicators");
  ASSERT_NE(nullptr, indicators);
  EXPECT_TRUE(*indicators ==
              base::DictValue().Set("open", true).Set("unloaded", false));
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"state","state":{"tab_indicators":)"
                     R"({"open":true,"unloaded":false}}})",
                     MakeStateMessage(state, StateSlices::kTabIndicators)));
  EXPECT_FALSE(StateOf(MakeStateMessage(state, StateSlices::kTabs))
                   .contains("tab_indicators"));
}

TEST(ShellJsonTest, TheSettingsStateCarriesTheProfiles) {
  SettingsView view;
  view.profiles = {{"Default", "Person 1", true, true, 2},
                   {"P \"1\"", "Wo\"rk", false, false, 0}};
  EXPECT_TRUE(JsonEq(R"([{"id":"Default","name":"Person 1","default":true,)"
                     R"("spaces":2},{"id":"P \"1\"","name":"Wo\"rk",)"
                     R"("default":false,"spaces":0}])",
                     Member(MakeSettingsState(view), "profiles")));
}

TEST(ShellJsonTest, TheSettingsStateCarriesTheSpacesAndTheDefaultOne) {
  SettingsView view;
  view.spaces = {
      {"default-space", "Per\"sonal", "phi:phi-icon-3", "pure", "Default",
       false, true},
      {"space-2", "Work", "emoji:1F600", "", "Profile 1", true, false}};
  view.default_space = "default-space";
  const std::string json = MakeSettingsState(view);
  EXPECT_TRUE(JsonEq(R"([{"id":"default-space","name":"Per\"sonal",)"
                     R"("icon":"phi:phi-icon-3","theme":"pure",)"
                     R"("profile_id":"Default","deletable":false,)"
                     R"("profile_locked":true},)"
                     R"({"id":"space-2","name":"Work","icon":"emoji:1F600",)"
                     R"("theme":"","profile_id":"Profile 1",)"
                     R"("deletable":true,"profile_locked":false}])",
                     Member(json, "spaces")));
  EXPECT_TRUE(JsonEq(R"("default-space")", Member(json, "default_space")))
      << json;
}

TEST(ShellJsonTest, TheSettingsStateAlwaysHasASpaceListEvenWhenEmpty) {
  const std::string json = MakeSettingsState(SettingsView());
  EXPECT_TRUE(JsonEq("[]", Member(json, "spaces"))) << json;
  EXPECT_TRUE(JsonEq(R"("")", Member(json, "default_space"))) << json;
}

// ---- About window ----------------------------------------------------------

TEST(ShellJsonTest, ParsesEachAboutMessage) {
  AboutMessage m;
  ASSERT_TRUE(ParseAboutMessage(R"({"v":1,"type":"about_close"})", &m));
  EXPECT_EQ(m.type, AboutMessage::Type::kClose);
  ASSERT_TRUE(
      ParseAboutMessage(R"({"v":1,"type":"about_open","text":"credits"})", &m));
  EXPECT_EQ(m.type, AboutMessage::Type::kOpenLink);
  EXPECT_EQ(m.text, "credits");
}

TEST(ShellJsonTest, DropsMalformedAboutMessages) {
  AboutMessage m;
  m.type = AboutMessage::Type::kClose;
  for (const char* json :
       {"", "{", "[]", R"({"type":"about_close"})",
        R"({"v":2,"type":"about_close"})", R"({"v":1,"type":"set_close"})",
        R"({"v":1,"type":"about_open"})",
        R"({"v":1,"type":"about_open","text":3})"}) {
    EXPECT_FALSE(ParseAboutMessage(json, &m)) << json;
  }
  EXPECT_EQ(m.type, AboutMessage::Type::kClose);  // Untouched.
  EXPECT_FALSE(ParseAboutMessage(R"({"v":1,"type":"about_close"})", nullptr));
}

TEST(ShellJsonTest, TheAboutStateCarriesTheNameAndVersion) {
  AboutView view;
  view.name = "Phi";
  view.version = "0.0.5";
  view.build = "0";
  EXPECT_TRUE(JsonEq(R"({"v":1,"type":"about_state","name":"Phi",)"
                     R"("version":"0.0.5","build":"0"})",
                     MakeAboutState(view)));
}

// The Sync pane's intents carry
// nothing but their type; other members are ignored as for every intent.
TEST(ShellJsonTest, ParsesTheSyncPanesMessages) {
  const std::pair<const char*, SettingsMessage::Type> cases[] = {
      {"set_sync_pane_show", SettingsMessage::Type::kSyncPaneShow},
      {"set_sync_pane_hide", SettingsMessage::Type::kSyncPaneHide},
      {"set_sync_now", SettingsMessage::Type::kSyncNow},
      {"set_sync_set_up", SettingsMessage::Type::kSyncSetUp},
      {"set_sync_sign_in", SettingsMessage::Type::kSyncSignIn},
      {"set_sync_key_retry", SettingsMessage::Type::kSyncKeyRetry},
  };
  for (const auto& [type, expected] : cases) {
    SettingsMessage m;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"("})", &m))
        << type;
    EXPECT_EQ(expected, m.type) << type;
    SettingsMessage extra;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"(","text":"x"})", &extra))
        << type;
    EXPECT_EQ(expected, extra.type) << type;
    EXPECT_EQ("", extra.text) << type;
    EXPECT_FALSE(ParseSettingsMessage(
        std::string(R"({"v":2,"type":")") + type + R"("})", &m))
        << type;
  }
}

// No "sync" member without the pane; with
// it, the words and numbers as the pane gives them, the optional members
// left out (protocol/README.md "Settings window"). Milliseconds are JSON
// numbers written from a double (a Linux choice).
TEST(ShellJsonTest, TheSettingsStateCarriesTheSyncPaneOnlyWhenOffered) {
  SettingsView view;
  view.signed_in = true;
  EXPECT_EQ("(absent)", Member(MakeSettingsState(view), "sync"));
  view.sync.emplace();
  EXPECT_TRUE(JsonEq(R"({"state":"not_started","set_up":"hidden",)"
                     R"("keyring":"checking","devices":"loading",)"
                     R"("device_list":[]})",
                     Member(MakeSettingsState(view), "sync")));
}

TEST(ShellJsonTest, TheSettingsStatesSyncMemberHasEveryField) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  sync.pane.state = "ready";
  sync.pane.sync_now = true;
  sync.pane.key_store_locked = true;
  SyncPaneReport report;
  report.problem = "unnamed_failure";
  report.status = "none";
  report.failed_rounds = 3;
  report.last_success_ms = int64_t{1765500000123};
  sync.pane.report = report;
  sync.pane.listing = "listed";
  SyncPaneDevice gone;
  gone.name = "Old \"Box\" \xC3\xA9";
  gone.platform = "macos";
  gone.status = "revoked";
  gone.created_ms = 1000;
  gone.revoked_ms = 2000;
  SyncPaneDevice self;
  self.name = "Laptop";
  self.platform = "linux";
  self.status = "active";
  self.created_ms = 3000;
  self.this_device = true;
  sync.pane.devices = {gone, self};
  sync.set_up = "disabled";
  sync.keyring = "usable";
  EXPECT_TRUE(JsonEq(
      R"({"state":"ready","report":{"problem":"unnamed_failure",)"
      R"("status":"none","failed_rounds":3,)"
      R"("last_success_ms":1765500000123},"sync_now":true,)"
      R"("set_up":"disabled","keyring":"usable","key_store_locked":true,)"
      R"("devices":"listed","device_list":[)"
      R"({"name":"Old \"Box\" \u00e9","platform":"macos","status":"revoked",)"
      R"("created_ms":1000,"revoked_ms":2000},)"
      R"({"name":"Laptop","platform":"linux","status":"active",)"
      R"("created_ms":3000,"this_device":true}]})",
      Member(MakeSettingsState(view), "sync")))
      << MakeSettingsState(view);
  sync.pane.report->last_success_ms.reset();
  EXPECT_TRUE(
      JsonEq(R"({"problem":"unnamed_failure","status":"none",)"
             R"("failed_rounds":3})",
             Member(Member(MakeSettingsState(view), "sync"), "report")));
}

// Mac: VIEW:118-283 (what each page shows); a Linux choice (the code with the
// state). The "setup" member of
// "sync", left out while no setup is open; each flag only when true; the code
// and the problem only as the snapshot carries them (the pane checks the page).
TEST(ShellJsonTest, TheSyncMembersSetupHasItsWordsAndFlags) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  EXPECT_EQ("(absent)",
            Member(Member(MakeSettingsState(view), "sync"), "setup"));
  SettingsSyncSetup& setup = sync.setup.emplace();
  setup.snapshot.page = "introduction";
  EXPECT_TRUE(JsonEq(R"({"page":"introduction"})",
                     Member(Member(MakeSettingsState(view), "sync"), "setup")));
  setup.snapshot.page = "confirm_code";
  setup.snapshot.wrong_code = true;
  setup.snapshot.can_show_again = true;
  EXPECT_TRUE(JsonEq(
      R"({"page":"confirm_code","wrong_code":true,"can_show_again":true})",
      Member(Member(MakeSettingsState(view), "sync"), "setup")));
  setup.snapshot = SyncSetupSnapshot();
  setup.snapshot.page = "recovery_code";
  setup.recovery_code = "ABCD-EFGH";
  EXPECT_TRUE(JsonEq(R"({"page":"recovery_code","recovery_code":"ABCD-EFGH"})",
                     Member(Member(MakeSettingsState(view), "sync"), "setup")));
  setup.recovery_code.clear();
  setup.snapshot.page = "problem";
  setup.snapshot.problem = "not_joinable";
  EXPECT_TRUE(JsonEq(R"({"page":"problem","problem":"not_joinable"})",
                     Member(Member(MakeSettingsState(view), "sync"), "setup")));
  setup.snapshot = SyncSetupSnapshot();
  setup.snapshot.page = "cancelled";
  setup.snapshot.device_stays = true;
  EXPECT_TRUE(JsonEq(R"({"page":"cancelled","device_stays":true})",
                     Member(Member(MakeSettingsState(view), "sync"), "setup")));
}

// The cleanup's four intents, extra
// members ignored as every intent's (ParseByTable).
TEST(ShellJsonTest, ParsesTheSyncCleanupsMessages) {
  const std::pair<const char*, SettingsMessage::Type> cases[] = {
      {"set_sync_remove_this_device",
       SettingsMessage::Type::kSyncRemoveThisDevice},
      {"set_sync_reset", SettingsMessage::Type::kSyncReset},
      {"set_sync_set_up_again", SettingsMessage::Type::kSyncSetUpAgain},
      {"set_sync_cleanup_retry", SettingsMessage::Type::kSyncCleanupRetry},
  };
  for (const auto& [type, expected] : cases) {
    SettingsMessage m;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"(","text":"x"})", &m))
        << type;
    EXPECT_EQ(expected, m.type) << type;
    EXPECT_EQ("", m.text) << type;
  }
}

// The member "cleanup", its flags only when true and the
// message only when set; absent without one.
TEST(ShellJsonTest, TheSyncMembersCleanupHasItsFlagsAndMessage) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  EXPECT_EQ("(absent)",
            Member(Member(MakeSettingsState(view), "sync"), "cleanup"));
  SettingsSyncCleanup& cleanup = sync.cleanup.emplace();
  EXPECT_TRUE(
      JsonEq("{}", Member(Member(MakeSettingsState(view), "sync"), "cleanup")));
  cleanup.remove_and_reset = true;
  cleanup.set_up_again = true;
  cleanup.running = true;
  cleanup.message = "device_removed";
  EXPECT_TRUE(
      JsonEq(R"({"remove_and_reset":true,"set_up_again":true,"running":true,)"
             R"("message":"device_removed"})",
             Member(Member(MakeSettingsState(view), "sync"), "cleanup")));
  cleanup = SettingsSyncCleanup();
  cleanup.pending = true;
  EXPECT_TRUE(
      JsonEq(R"({"pending":true})",
             Member(Member(MakeSettingsState(view), "sync"), "cleanup")));
}

// "requests" only with at
// least one request, in order, every field, "busy" only on a busy one;
// "request_note" only with a note (Mac DataCoreSyncPaneView.swift:637-679,
// :508-539; the service's strings pass escaped).
TEST(ShellJsonTest, TheSyncMembersRequestsAndNote) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  EXPECT_EQ("(absent)",
            Member(Member(MakeSettingsState(view), "sync"), "requests"));
  EXPECT_EQ("(absent)",
            Member(Member(MakeSettingsState(view), "sync"), "request_note"));
  SyncPaneRequest first;
  first.request_id = "req-1";
  first.name = "Old \"Box\" \xC3\xA9";
  first.platform = "macos";
  first.verification_code = "ABCD-1234";
  first.expires_ms = int64_t{1765500000123};
  SyncPaneRequest second;
  second.request_id = "req-2";
  second.name = "Laptop";
  second.platform = "linux";
  second.verification_code = "EFGH-5678";
  second.expires_ms = 2000;
  second.busy = true;
  sync.pane.requests = {first, second};
  sync.pane.request_note = "changed";
  EXPECT_TRUE(JsonEq(
      R"([{"request_id":"req-1","name":"Old \"Box\" \u00e9",)"
      R"("platform":"macos","verification_code":"ABCD-1234",)"
      R"("expires_ms":1765500000123},)"
      R"({"request_id":"req-2","name":"Laptop","platform":"linux",)"
      R"("verification_code":"EFGH-5678","expires_ms":2000,"busy":true}])",
      Member(Member(MakeSettingsState(view), "sync"), "requests")))
      << MakeSettingsState(view);
  EXPECT_EQ(R"("changed")",
            Member(Member(MakeSettingsState(view), "sync"), "request_note"));
}

// set_sync_request_approve carries
// request_id (1 to 128 bytes) and verification_code (1 to 64 bytes);
// set_sync_request_deny the id only; a member too many is ignored, as
// every intent's (ParseByTable).
TEST(ShellJsonTest, ParsesTheSyncRequestsMessages) {
  SettingsMessage approve;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_request_approve","request_id":"req-1",)"
      R"("verification_code":"ABCD-1234","extra":"x"})",
      &approve));
  EXPECT_EQ(SettingsMessage::Type::kSyncRequestApprove, approve.type);
  EXPECT_EQ("req-1", approve.request_id);
  EXPECT_EQ("ABCD-1234", approve.verification_code);
  SettingsMessage deny;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_request_deny","request_id":"req-2",)"
      R"("verification_code":"ignored"})",
      &deny));
  EXPECT_EQ(SettingsMessage::Type::kSyncRequestDeny, deny.type);
  EXPECT_EQ("req-2", deny.request_id);
  EXPECT_EQ("", deny.verification_code);
  SettingsMessage longest;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_request_approve","request_id":")" +
          std::string(128, 'i') + R"(","verification_code":")" +
          std::string(64, 'c') + R"("})",
      &longest));
  EXPECT_EQ(128U, longest.request_id.size());
  EXPECT_EQ(64U, longest.verification_code.size());
  // Each message built from its members (one literal per entry).
  const auto approve_with = [](const std::string& members) {
    return R"({"v":1,"type":"set_sync_request_approve")" + members + "}";
  };
  const auto deny_with = [](const std::string& members) {
    return R"({"v":1,"type":"set_sync_request_deny")" + members + "}";
  };
  const std::string code = R"(,"verification_code":"ABCD-1234")";
  const std::string refused[] = {
      approve_with(R"(,"request_id":"req-1")"),
      approve_with(code),
      approve_with(R"(,"request_id":"")" + code),
      approve_with(R"(,"request_id":"req-1","verification_code":"")"),
      approve_with(R"(,"request_id":7)" + code),
      approve_with(R"(,"request_id":"req-1","verification_code":7)"),
      approve_with(R"(,"request_id":")" + std::string(129, 'i') + "\"" + code),
      approve_with(R"(,"request_id":"req-1","verification_code":")" +
                   std::string(65, 'c') + "\""),
      deny_with(""),
      deny_with(R"(,"request_id":"")"),
      deny_with(R"(,"request_id":")" + std::string(129, 'i') + "\""),
  };
  for (const std::string& json : refused) {
    SettingsMessage m;
    m.request_id = "untouched";
    EXPECT_FALSE(ParseSettingsMessage(json, &m)) << json.substr(0, 90);
    EXPECT_EQ("untouched", m.request_id);
  }
}

// "start_over"
// only with a request, every field by value (a quote and a non-ASCII letter
// pass escaped), the dates as numbers, "verification_code" left out when
// empty, "approvable" always (Mac DataCoreSyncPaneView.swift:680-707).
TEST(ShellJsonTest, TheSyncMembersStartOverRequest) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  EXPECT_EQ("(absent)",
            Member(Member(MakeSettingsState(view), "sync"), "start_over"));
  SyncPaneStartOver& request = sync.pane.start_over.emplace();
  request.join_request_id = "join-1";
  request.name = "Old \"Box\" \xC3\xA9";
  request.platform = "linux";
  request.verification_code = "ABCD-1234";
  request.created_ms = int64_t{1765500000123};
  request.execute_after_ms = int64_t{1765672800123};
  request.approvable = true;
  EXPECT_TRUE(
      JsonEq(R"({"join_request_id":"join-1","name":"Old \"Box\" \u00e9",)"
             R"("platform":"linux","verification_code":"ABCD-1234",)"
             R"("created_ms":1765500000123,"execute_after_ms":1765672800123,)"
             R"("approvable":true})",
             Member(Member(MakeSettingsState(view), "sync"), "start_over")))
      << MakeSettingsState(view);
  request.verification_code.clear();
  request.approvable = false;
  EXPECT_TRUE(
      JsonEq(R"({"join_request_id":"join-1","name":"Old \"Box\" \u00e9",)"
             R"("platform":"linux","created_ms":1765500000123,)"
             R"("execute_after_ms":1765672800123,"approvable":false})",
             Member(Member(MakeSettingsState(view), "sync"), "start_over")))
      << MakeSettingsState(view);
}

// "start_over_answering" only while true;
// "start_over_answer" only with an answer; "start_over_answer_note" only
// with "failed" (Mac DataCoreSyncPaneView.swift:789-805).
TEST(ShellJsonTest, TheSyncMembersStartOverAnswer) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  const auto member = [&view](const char* name) {
    return Member(Member(MakeSettingsState(view), "sync"), name);
  };
  EXPECT_EQ("(absent)", member("start_over_answering"));
  EXPECT_EQ("(absent)", member("start_over_answer"));
  EXPECT_EQ("(absent)", member("start_over_answer_note"));
  sync.pane.start_over_answering = true;
  EXPECT_EQ("true", member("start_over_answering"));
  for (const char* word : {"approved", "declined"}) {
    sync.pane.start_over_answer = word;
    sync.pane.start_over_answer_note = "expired";
    EXPECT_EQ(std::string("\"") + word + "\"", member("start_over_answer"));
    EXPECT_EQ("(absent)", member("start_over_answer_note")) << word;
  }
  for (const char* note : {"expired", "changed", "not_ready", "not_enrolled",
                           "not_signed_in", "failed"}) {
    sync.pane.start_over_answer = "failed";
    sync.pane.start_over_answer_note = note;
    EXPECT_EQ(R"("failed")", member("start_over_answer"));
    EXPECT_EQ(std::string("\"") + note + "\"",
              member("start_over_answer_note"));
  }
}

// set_sync_start_over_approve
// carries join_request_id (1 to 128 bytes) and verification_code (1 to 64
// bytes); set_sync_start_over_decline the id only; answer_seen and
// open_account_page nothing. A member too many is ignored.
TEST(ShellJsonTest, ParsesTheSyncStartOverAnswerMessages) {
  SettingsMessage approve;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_start_over_approve",)"
      R"("join_request_id":"join-1","verification_code":"ABCD-1234",)"
      R"("extra":"x"})",
      &approve));
  EXPECT_EQ(SettingsMessage::Type::kSyncStartOverApprove, approve.type);
  EXPECT_EQ("join-1", approve.request_id);
  EXPECT_EQ("ABCD-1234", approve.verification_code);
  SettingsMessage decline;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_start_over_decline",)"
      R"("join_request_id":"join-2","verification_code":"ignored"})",
      &decline));
  EXPECT_EQ(SettingsMessage::Type::kSyncStartOverDecline, decline.type);
  EXPECT_EQ("join-2", decline.request_id);
  EXPECT_EQ("", decline.verification_code);
  SettingsMessage seen;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_start_over_answer_seen"})", &seen));
  EXPECT_EQ(SettingsMessage::Type::kSyncStartOverAnswerSeen, seen.type);
  SettingsMessage open;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_open_account_page","extra":1})", &open));
  EXPECT_EQ(SettingsMessage::Type::kSyncOpenAccountPage, open.type);
  SettingsMessage longest;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_start_over_approve","join_request_id":")" +
          std::string(128, 'i') + R"(","verification_code":")" +
          std::string(64, 'c') + R"("})",
      &longest));
  EXPECT_EQ(128U, longest.request_id.size());
  EXPECT_EQ(64U, longest.verification_code.size());
  const auto approve_with = [](const std::string& members) {
    return R"({"v":1,"type":"set_sync_start_over_approve")" + members + "}";
  };
  const auto decline_with = [](const std::string& members) {
    return R"({"v":1,"type":"set_sync_start_over_decline")" + members + "}";
  };
  const std::string code = R"(,"verification_code":"ABCD-1234")";
  const std::string refused[] = {
      approve_with(R"(,"join_request_id":"join-1")"),
      approve_with(code),
      // The join row's wire name is join_request_id, not request_id.
      approve_with(R"(,"request_id":"join-1")" + code),
      approve_with(R"(,"join_request_id":"")" + code),
      approve_with(R"(,"join_request_id":"join-1","verification_code":"")"),
      approve_with(R"(,"join_request_id":7)" + code),
      approve_with(R"(,"join_request_id":"join-1","verification_code":7)"),
      approve_with(R"(,"join_request_id":")" + std::string(129, 'i') + "\"" +
                   code),
      approve_with(R"(,"join_request_id":"join-1","verification_code":")" +
                   std::string(65, 'c') + "\""),
      decline_with(""),
      decline_with(R"(,"request_id":"join-1")"),
      decline_with(R"(,"join_request_id":"")"),
      decline_with(R"(,"join_request_id":")" + std::string(129, 'i') + "\""),
  };
  for (const std::string& json : refused) {
    SettingsMessage m;
    m.request_id = "untouched";
    EXPECT_FALSE(ParseSettingsMessage(json, &m)) << json.substr(0, 90);
    EXPECT_EQ("untouched", m.request_id);
  }
}

// The layer's intents carry their type;
// set_sync_setup_confirm carries `code`, a string of 1 to 4096 bytes
// (a Linux choice), as typed.
TEST(ShellJsonTest, ParsesTheSyncSetupsMessages) {
  const std::pair<const char*, SettingsMessage::Type> cases[] = {
      {"set_sync_setup_begin", SettingsMessage::Type::kSyncSetupBegin},
      {"set_sync_setup_code_saved", SettingsMessage::Type::kSyncSetupCodeSaved},
      {"set_sync_setup_show_again", SettingsMessage::Type::kSyncSetupShowAgain},
      {"set_sync_setup_retry", SettingsMessage::Type::kSyncSetupRetry},
      {"set_sync_setup_cancel", SettingsMessage::Type::kSyncSetupCancel},
      {"set_sync_setup_done", SettingsMessage::Type::kSyncSetupDone},
  };
  for (const auto& [type, expected] : cases) {
    SettingsMessage m;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"("})", &m))
        << type;
    EXPECT_EQ(expected, m.type) << type;
    EXPECT_EQ("", m.code) << type;
  }
  SettingsMessage confirm;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_confirm","code":" ab-CD 1 "})",
      &confirm));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupConfirm, confirm.type);
  EXPECT_EQ(" ab-CD 1 ", confirm.code) << "as typed";
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_confirm","code":")" +
          std::string(4096, 'x') + R"("})",
      &confirm));
  EXPECT_EQ(4096U, confirm.code.size());
  const std::string refused[] = {
      R"({"v":1,"type":"set_sync_setup_confirm"})",
      R"({"v":1,"type":"set_sync_setup_confirm","code":""})",
      R"({"v":1,"type":"set_sync_setup_confirm","code":7})",
      R"({"v":1,"type":"set_sync_setup_confirm","code":")" +
          std::string(4097, 'x') + R"("})",
  };
  for (const std::string& json : refused) {
    SettingsMessage m;
    m.code = "untouched";
    EXPECT_FALSE(ParseSettingsMessage(json, &m)) << json.substr(0, 60);
    EXPECT_EQ("untouched", m.code);
  }
}

// The join pages on the wire. Mac:
// VIEW:149-219, :286-319, :442-463; Core: proto:4309-4315 (the code as the
// core gave it; expires_ms 0 while not known: left out). wrong_code also
// with join_code; verification_code and expires_ms only with
// waiting_for_approval.
TEST(ShellJsonTest, JoinPagesOnTheWire) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  SettingsSyncSetup& setup = sync.setup.emplace();
  const auto wire = [&] {
    return Member(Member(MakeSettingsState(view), "sync"), "setup");
  };
  const struct {
    const char* page;
    bool wrong_code;
    int64_t expires_ms;
    const char* expected;
  } cases[] = {
      {"join_method", false, 0, R"({"page":"join_method"})"},
      {"join_code", false, 0, R"({"page":"join_code"})"},
      {"join_code", true, 0, R"({"page":"join_code","wrong_code":true})"},
      {"waiting_for_approval", false, 0,
       R"({"page":"waiting_for_approval","verification_code":"AB12-CD34"})"},
      {"waiting_for_approval", false, 1700000000123,
       R"({"page":"waiting_for_approval","verification_code":"AB12-CD34",)"
       R"("expires_ms":1700000000123})"},
      {"approval_denied", false, 0, R"({"page":"approval_denied"})"},
      {"approval_expired", false, 0, R"({"page":"approval_expired"})"},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(std::string(c.page) + " " + std::to_string(c.expires_ms));
    setup.snapshot = SyncSetupSnapshot();
    setup.snapshot.page = c.page;
    setup.snapshot.wrong_code = c.wrong_code;
    if (std::string(c.page) == "waiting_for_approval") {
      setup.snapshot.verification_code = "AB12-CD34";
      setup.snapshot.expires_ms = c.expires_ms;
      setup.snapshot.polls = true;
    }
    EXPECT_TRUE(JsonEq(c.expected, wire())) << wire();
  }
  // Never on another page, whatever the snapshot holds.
  for (const char* page :
       {"join_method", "working", "approval_denied", "pairing", "problem"}) {
    SCOPED_TRACE(page);
    setup.snapshot = SyncSetupSnapshot();
    setup.snapshot.page = page;
    setup.snapshot.verification_code = "AB12-CD34";
    setup.snapshot.expires_ms = 1700000000123;
    const std::string member = wire();
    EXPECT_EQ("(absent)", Member(member, "verification_code")) << member;
    EXPECT_EQ("(absent)", Member(member, "expires_ms")) << member;
  }
}

// The join's intents carry their
// type; set_sync_setup_join carries `code`, 1 to 4096 bytes, as typed
// (a Linux choice).
TEST(ShellJsonTest, ParsesTheSyncJoinsMessages) {
  const std::pair<const char*, SettingsMessage::Type> cases[] = {
      {"set_sync_setup_request_approval",
       SettingsMessage::Type::kSyncSetupRequestApproval},
      {"set_sync_setup_choose_code",
       SettingsMessage::Type::kSyncSetupChooseCode},
      {"set_sync_setup_use_code", SettingsMessage::Type::kSyncSetupUseCode},
  };
  for (const auto& [type, expected] : cases) {
    SettingsMessage m;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"("})", &m))
        << type;
    EXPECT_EQ(expected, m.type) << type;
    EXPECT_EQ("", m.code) << type;
  }
  SettingsMessage join;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_join","code":" ab-CD 1 "})", &join));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupJoin, join.type);
  EXPECT_EQ(" ab-CD 1 ", join.code) << "as typed";
  ASSERT_TRUE(ParseSettingsMessage(R"({"v":1,"type":"set_sync_setup_join",)"
                                   R"("code":")" +
                                       std::string(4096, 'x') + R"("})",
                                   &join));
  EXPECT_EQ(4096U, join.code.size());
  const std::string refused[] = {
      R"({"v":1,"type":"set_sync_setup_join"})",
      R"({"v":1,"type":"set_sync_setup_join","code":""})",
      R"({"v":1,"type":"set_sync_setup_join","code":7})",
      R"({"v":1,"type":"set_sync_setup_join","code":")" +
          std::string(4097, 'x') + R"("})",
  };
  for (const std::string& json : refused) {
    SettingsMessage m;
    m.code = "untouched";
    EXPECT_FALSE(ParseSettingsMessage(json, &m)) << json.substr(0, 60);
    EXPECT_EQ("untouched", m.code);
  }
}

// The start-over pages
// on the wire. Each member with its page only; flags only when true, the
// dates as the pane's milliseconds. Mac: VIEW:166-169,
// :69-86, :179-197, :1230-1283.
TEST(ShellJsonTest, StartOverPagesOnTheWire) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  SettingsSyncSetup& setup = sync.setup.emplace();
  const auto wire = [&] {
    return Member(Member(MakeSettingsState(view), "sync"), "setup");
  };
  const auto page = [](const char* word) {
    SyncSetupSnapshot snapshot;
    snapshot.page = word;
    return snapshot;
  };
  struct Case {
    SyncSetupSnapshot snapshot;
    const char* expected;
  };
  std::vector<Case> cases;
  SyncSetupSnapshot method = page("join_method");
  method.offers_start_over = true;
  cases.push_back(
      {method, R"({"page":"join_method","offers_start_over":true})"});
  cases.push_back({page("join_method"), R"({"page":"join_method"})"});
  cases.push_back(
      {page("start_over_explanation"), R"({"page":"start_over_explanation"})"});
  for (const char* note : {"sign_in_failed", "wrong_account"}) {
    SyncSetupSnapshot explanation = page("start_over_explanation");
    explanation.start_over_note = note;
    cases.push_back({explanation, nullptr});
  }
  cases.push_back(
      {page("start_over_signing_in"), R"({"page":"start_over_signing_in"})"});
  SyncSetupSnapshot waiting = page("start_over_waiting");
  waiting.verification_code = "EF56-GH78";
  waiting.execute_after_ms = 1700000000456;
  waiting.polls = true;
  cases.push_back({waiting,
                   R"({"page":"start_over_waiting","verification_code":)"
                   R"("EF56-GH78","execute_after_ms":1700000000456})"});
  // After the service's TOO_EARLY: no code until the next read.
  SyncSetupSnapshot too_early = waiting;
  too_early.verification_code.clear();
  cases.push_back(
      {too_early,
       R"({"page":"start_over_waiting","execute_after_ms":1700000000456})"});
  // Section 5: the date with the waiting page always (0 when the core
  // named none; a PENDING answer always names one).
  SyncSetupSnapshot no_date = too_early;
  no_date.execute_after_ms = 0;
  cases.push_back(
      {no_date, R"({"page":"start_over_waiting","execute_after_ms":0})"});
  SyncSetupSnapshot ready = page("start_over_ready");
  ready.verification_code = "EF56-GH78";
  cases.push_back(
      {ready,
       R"({"page":"start_over_ready","verification_code":"EF56-GH78"})"});
  SyncSetupSnapshot active = page("start_over_ended");
  active.start_over_end = "devices_active";
  active.last_active_ms = 1690000000789;
  cases.push_back({active,
                   R"({"page":"start_over_ended","start_over_end":)"
                   R"("devices_active","last_active_ms":1690000000789})"});
  SyncSetupSnapshot blocked_no_date = page("start_over_ended");
  blocked_no_date.start_over_end = "blocked";
  cases.push_back(
      {blocked_no_date,
       R"({"page":"start_over_ended","start_over_end":"blocked"})"});
  SyncSetupSnapshot exists = page("start_over_ended");
  exists.start_over_end = "request_exists";
  exists.execute_after_ms = 1700000000456;
  cases.push_back({exists,
                   R"({"page":"start_over_ended","start_over_end":)"
                   R"("request_exists","execute_after_ms":1700000000456})"});
  for (const char* end : {"denied", "expired"}) {
    SyncSetupSnapshot ended = page("start_over_ended");
    ended.start_over_end = end;
    cases.push_back({ended, nullptr});
  }
  for (const char* problem :
       {"start_over_not_sent", "stale_sign_in", "start_over_not_finished",
        "start_over_not_cancelled"}) {
    SyncSetupSnapshot shown = page("problem");
    shown.problem = problem;
    cases.push_back({shown, nullptr});
  }
  for (const Case& c : cases) {
    SCOPED_TRACE(c.snapshot.page + " " + c.snapshot.start_over_note + " " +
                 c.snapshot.start_over_end + " " + c.snapshot.problem);
    setup.snapshot = c.snapshot;
    std::string expected;
    if (c.expected) {
      expected = c.expected;
    } else if (!c.snapshot.start_over_note.empty()) {
      expected = R"({"page":"start_over_explanation","start_over_note":")" +
                 c.snapshot.start_over_note + R"("})";
    } else if (!c.snapshot.start_over_end.empty()) {
      expected = R"({"page":"start_over_ended","start_over_end":")" +
                 c.snapshot.start_over_end + R"("})";
    } else {
      expected =
          R"({"page":"problem","problem":")" + c.snapshot.problem + R"("})";
    }
    EXPECT_TRUE(JsonEq(expected, wire())) << wire();
  }
  // Never on another page, whatever the snapshot holds.
  for (const char* other : {"working", "join_code", "waiting_for_approval",
                            "problem", "pairing", "introduction"}) {
    SCOPED_TRACE(other);
    SyncSetupSnapshot all = page(other);
    all.offers_start_over = true;
    all.start_over_note = "wrong_account";
    all.execute_after_ms = 1700000000456;
    all.start_over_end = "blocked";
    all.last_active_ms = 1690000000789;
    setup.snapshot = all;
    const std::string member = wire();
    for (const char* key :
         {"offers_start_over", "start_over_note", "execute_after_ms",
          "start_over_end", "last_active_ms"}) {
      EXPECT_EQ("(absent)", Member(member, key)) << key << " " << member;
    }
  }
}

// The seven start-over intents carry
// their type and nothing else.
TEST(ShellJsonTest, ParsesTheSyncStartOverMessages) {
  const std::pair<const char*, SettingsMessage::Type> cases[] = {
      {"set_sync_setup_start_over", SettingsMessage::Type::kSyncSetupStartOver},
      {"set_sync_setup_start_over_back",
       SettingsMessage::Type::kSyncSetupStartOverBack},
      {"set_sync_setup_start_over_again",
       SettingsMessage::Type::kSyncSetupStartOverAgain},
      {"set_sync_setup_start_over_continue",
       SettingsMessage::Type::kSyncSetupStartOverContinue},
      {"set_sync_setup_start_over_sign_in_cancel",
       SettingsMessage::Type::kSyncSetupStartOverSignInCancel},
      {"set_sync_setup_start_over_cancel_request",
       SettingsMessage::Type::kSyncSetupStartOverCancelRequest},
      {"set_sync_setup_start_over_finish",
       SettingsMessage::Type::kSyncSetupStartOverFinish},
  };
  for (const auto& [type, expected] : cases) {
    SettingsMessage m;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"("})", &m))
        << type;
    EXPECT_EQ(expected, m.type) << type;
    EXPECT_EQ("", m.code) << type;
    EXPECT_FALSE(ParseSettingsMessage(
        std::string(R"({"v":2,"type":")") + type + R"("})", &m))
        << type << ": another version";
  }
}

// The pairing page on the wire. Mac: VIEW:555-814 (the step, the note, the
// rows, the change values); numbers as JSON numbers; a member left out when
// false, empty or absent.
TEST(ShellJsonTest, PairingOnTheWire) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  SettingsSyncSetup& setup = sync.setup.emplace();
  const auto wire = [&] {
    return Member(Member(MakeSettingsState(view), "sync"), "setup");
  };
  SyncSetupSnapshot& snapshot = setup.snapshot;
  snapshot.page = "pairing";
  snapshot.step = "review";
  snapshot.note = "refused";
  snapshot.evaluating = true;
  SyncPairingRows rows;
  rows.skipped = 3;
  SyncPairingProfile fixed{"Default", "Person 1", true,
                           "acct-1",  false,      {"acct-1"}};
  SyncPairingProfile as_new{"P1", "Work", false, "", true, {"acct-2"}};
  SyncPairingProfile unchosen{"P2", "Home", false, "", false, {}};
  rows.profiles = {fixed, as_new, unchosen};
  rows.account_profiles = {{"acct-1", "Main"}, {"acct-2", std::nullopt}};
  rows.account_rows = {{"acct-2", "adopt", "P1", true, {"P1", "P2"}},
                       {"acct-3", "create", "", true, {}},
                       {"acct-4", "none", "", false, {}}};
  rows.spaces = {{"s1", "Alpha", "x1", false, {"x1", "x2"}},
                 {"s2", "Gamma", "", true, {}},
                 {"s3", "Delta", "", false, {"x2"}}};
  rows.account_spaces = {{"x1", "Alpha"}, {"x2", "Beta"}};
  SyncPairingValue text;
  text.kind = "text";
  text.text = "Alpha";
  SyncPairingValue icon;
  icon.kind = "icon";
  icon.text = "star";
  SyncPairingValue percent;
  percent.kind = "percent";
  percent.percent = 40;
  const SyncPairingValue default_value;
  rows.overwrites = {{"s1",
                      "Alpha",
                      {{"name", text, text},
                       {"icon", icon, default_value},
                       {"opacity_dark", percent, default_value}}}};
  rows.unassigned_account_spaces = 2;
  rows.complete = true;
  snapshot.pairing = rows;
  const char* expected =
      R"({"page":"pairing","step":"review","note":"refused",)"
      R"("evaluating":true,"pairing":{"skipped":3,"profiles":[)"
      R"({"id":"Default","name":"Person 1","fixed":true,)"
      R"("selection":{"account_profile":"acct-1"},"options":["acct-1"]},)"
      R"({"id":"P1","name":"Work","fixed":false,)"
      R"("selection":{"register_new":true},"options":["acct-2"]},)"
      R"({"id":"P2","name":"Home","fixed":false,"options":[]}],)"
      R"("account_profiles":[{"id":"acct-1","name":"Main"},{"id":"acct-2"}],)"
      R"("account_rows":[)"
      R"({"account_profile":"acct-2","choice":{"adopted_by":"P1"},)"
      R"("creatable":true,"adopters":["P1","P2"]},)"
      R"({"account_profile":"acct-3","choice":"create","creatable":true,)"
      R"("adopters":[]},)"
      R"({"account_profile":"acct-4","choice":"none","creatable":false,)"
      R"("adopters":[]}],)"
      R"("spaces":[{"id":"s1","name":"Alpha",)"
      R"("choice":{"account_space":"x1"},"options":["x1","x2"]},)"
      R"({"id":"s2","name":"Gamma","choice":{"add_as_new":true},)"
      R"("options":[]},)"
      R"({"id":"s3","name":"Delta","options":["x2"]}],)"
      R"("account_spaces":[{"id":"x1","name":"Alpha"},{"id":"x2","name":"Beta"}],)"
      R"("overwrites":[{"space":"s1","name":"Alpha","changes":[)"
      R"({"field":"name","local":{"text":"Alpha"},"account":{"text":"Alpha"}},)"
      R"({"field":"icon","local":{"icon":"star"},"account":{"default":true}},)"
      R"({"field":"opacity_dark","local":{"percent":40},)"
      R"("account":{"default":true}}]}],)"
      R"("unassigned_account_spaces":2,"complete":true}})";
  EXPECT_TRUE(JsonEq(expected, wire())) << wire();

  // No note, not evaluating: both left out.
  snapshot.note.clear();
  snapshot.evaluating = false;
  const std::string quiet = wire();
  EXPECT_EQ("(absent)", Member(quiet, "note")) << quiet;
  EXPECT_EQ("(absent)", Member(quiet, "evaluating")) << quiet;
  EXPECT_EQ(R"("review")", Member(quiet, "step")) << quiet;

  // Off the pairing page nothing of it goes, whatever the snapshot holds.
  for (const char* page : {"working", "done", "problem", "join_code"}) {
    SCOPED_TRACE(page);
    snapshot.page = page;
    snapshot.note = "refused";
    snapshot.evaluating = true;
    const std::string member = wire();
    for (const char* name : {"step", "note", "evaluating", "pairing"}) {
      EXPECT_EQ("(absent)", Member(member, name)) << name << " " << member;
    }
  }
}

// The pairing intents carry their type and
// members; extra members are ignored (as every intent); a
// member of the wrong type, a missing one, or both targets at once ->
// refused.
TEST(ShellJsonTest, ParsesThePairingMessages) {
  const std::pair<const char*, SettingsMessage::Type> plain[] = {
      {"set_sync_setup_pairing_continue",
       SettingsMessage::Type::kSyncSetupPairingContinue},
      {"set_sync_setup_pairing_back",
       SettingsMessage::Type::kSyncSetupPairingBack},
      {"set_sync_setup_finish", SettingsMessage::Type::kSyncSetupFinish},
  };
  for (const auto& [type, expected] : plain) {
    SettingsMessage m;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"(","extra":1})", &m))
        << type;
    EXPECT_EQ(expected, m.type) << type;
  }

  SettingsMessage m;
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
      R"("account_profile":"acct-1"})",
      &m));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupChooseProfile, m.type);
  EXPECT_EQ("P1", m.profile_id);
  EXPECT_EQ("acct-1", m.account_profile);
  EXPECT_FALSE(m.as_new);
  m = SettingsMessage();
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
      R"("register_new":true})",
      &m));
  EXPECT_EQ("P1", m.profile_id);
  EXPECT_EQ("", m.account_profile);
  EXPECT_TRUE(m.as_new);

  for (const char* choice : {"none", "create"}) {
    m = SettingsMessage();
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
                    R"("account_profile":"acct-2","choice":")") +
            choice + R"(","adopted_by":"ignored"})",
        &m))
        << choice;
    EXPECT_EQ(SettingsMessage::Type::kSyncSetupChooseAccountProfile, m.type);
    EXPECT_EQ("acct-2", m.account_profile);
    EXPECT_EQ(choice, m.text);
    EXPECT_EQ("", m.adopted_by) << "only with adopt";
  }
  m = SettingsMessage();
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
      R"("account_profile":"acct-2","choice":"adopt","adopted_by":"P2"})",
      &m));
  EXPECT_EQ("adopt", m.text);
  EXPECT_EQ("P2", m.adopted_by);

  m = SettingsMessage();
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_choose_space","space":"s1",)"
      R"("account_space":"x1"})",
      &m));
  EXPECT_EQ(SettingsMessage::Type::kSyncSetupChooseSpace, m.type);
  EXPECT_EQ("s1", m.space_id);
  EXPECT_EQ("x1", m.account_space);
  EXPECT_FALSE(m.as_new);
  m = SettingsMessage();
  ASSERT_TRUE(ParseSettingsMessage(
      R"({"v":1,"type":"set_sync_setup_choose_space","space":"s1",)"
      R"("add_as_new":true})",
      &m));
  EXPECT_EQ("s1", m.space_id);
  EXPECT_EQ("", m.account_space);
  EXPECT_TRUE(m.as_new);

  const char* refused[] = {
      // choose_profile: no profile, an empty or non-string one, no target,
      // both targets, register_new false or not a bool, an empty target.
      R"({"v":1,"type":"set_sync_setup_choose_profile","account_profile":"a"})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"",)"
      R"("account_profile":"a"})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":7,)"
      R"("account_profile":"a"})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1"})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
      R"("account_profile":"a","register_new":true})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
      R"("register_new":false})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
      R"("register_new":"true"})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
      R"("account_profile":""})",
      R"({"v":1,"type":"set_sync_setup_choose_profile","profile":"P1",)"
      R"("account_profile":5})",
      // choose_account_profile: no row, an unknown choice, adopt without
      // (or with an empty) adopter, a choice that is not a string.
      R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
      R"("choice":"none"})",
      R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
      R"("account_profile":"a","choice":"keep"})",
      R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
      R"("account_profile":"a","choice":"adopt"})",
      R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
      R"("account_profile":"a","choice":"adopt","adopted_by":""})",
      R"({"v":1,"type":"set_sync_setup_choose_account_profile",)"
      R"("account_profile":"a","choice":1})",
      // choose_space: as choose_profile.
      R"({"v":1,"type":"set_sync_setup_choose_space","account_space":"x"})",
      R"({"v":1,"type":"set_sync_setup_choose_space","space":"s1"})",
      R"({"v":1,"type":"set_sync_setup_choose_space","space":"s1",)"
      R"("account_space":"x","add_as_new":true})",
      R"({"v":1,"type":"set_sync_setup_choose_space","space":"s1",)"
      R"("add_as_new":1})",
      R"({"v":1,"type":"set_sync_setup_choose_space","space":true,)"
      R"("add_as_new":true})",
  };
  for (const char* json : refused) {
    SettingsMessage untouched;
    untouched.text = "untouched";
    EXPECT_FALSE(ParseSettingsMessage(json, &untouched)) << json;
    EXPECT_EQ("untouched", untouched.text) << json;
  }
}

// The offer, the plan's change and the
// refusal on the wire; counts as JSON numbers; `items` left out when
// unknown; `default_unavailable` is the opposite of `replaceable`.
TEST(ShellJsonTest, ReplaceOnTheWire) {
  SettingsView view;
  SettingsSync& sync = view.sync.emplace();
  SettingsSyncSetup& setup = sync.setup.emplace();
  const auto wire = [&] {
    return Member(Member(MakeSettingsState(view), "sync"), "setup");
  };
  SyncSetupSnapshot& snapshot = setup.snapshot;
  snapshot.page = "confirm_replace";
  SyncReplaceOffer offer;
  offer.replaceable = true;
  offer.device_profiles = 2;
  offer.device_spaces = 3;
  offer.device_bookmarks = 4;
  offer.device_pins = 5;
  offer.device_rules = 6;
  offer.account_profiles = 7;
  offer.account_spaces = 8;
  offer.account_items = SyncReplaceOffer::Items{9, 10, 11};
  offer.removed_profiles = {"Home", "Profile 3"};
  snapshot.offer = offer;
  snapshot.plan_changed = true;
  EXPECT_TRUE(JsonEq(
      R"({"page":"confirm_replace","plan_changed":true,"offer":{)"
      R"("replaceable":true,"default_unavailable":false,)"
      R"("device":{"profiles":2,"spaces":3,"bookmarks":4,"pins":5,"rules":6},)"
      R"("account":{"profiles":7,"spaces":8,)"
      R"("items":{"bookmarks":9,"pins":10,"rules":11}},)"
      R"("removed_profiles":["Home","Profile 3"]}})",
      wire()))
      << wire();

  // Unknown items left out; not replaceable; no change: left out.
  snapshot.offer->account_items.reset();
  snapshot.offer->replaceable = false;
  snapshot.plan_changed = false;
  snapshot.page = "method";
  const std::string method = wire();
  EXPECT_EQ("(absent)", Member(method, "plan_changed")) << method;
  const std::string sent = Member(method, "offer");
  EXPECT_EQ("false", Member(sent, "replaceable")) << sent;
  EXPECT_EQ("true", Member(sent, "default_unavailable")) << sent;
  EXPECT_EQ("(absent)", Member(Member(sent, "account"), "items")) << sent;

  // The refusal.
  snapshot = SyncSetupSnapshot();
  snapshot.page = "replace_refused";
  snapshot.refusal = "windows_stayed";
  EXPECT_TRUE(JsonEq(R"({"page":"replace_refused","refusal":"windows_stayed"})",
                     wire()))
      << wire();
}

// The five messages have no members; extra ones are
// ignored as for every intent.
TEST(ShellJsonTest, ParsesTheReplaceMessages) {
  const std::pair<const char*, SettingsMessage::Type> plain[] = {
      {"set_sync_setup_merge", SettingsMessage::Type::kSyncSetupMerge},
      {"set_sync_setup_use_account",
       SettingsMessage::Type::kSyncSetupUseAccount},
      {"set_sync_setup_back_to_method",
       SettingsMessage::Type::kSyncSetupBackToMethod},
      {"set_sync_setup_replace", SettingsMessage::Type::kSyncSetupReplace},
      {"set_sync_setup_replace_retry",
       SettingsMessage::Type::kSyncSetupReplaceRetry},
  };
  for (const auto& [type, expected] : plain) {
    SettingsMessage m;
    ASSERT_TRUE(ParseSettingsMessage(
        std::string(R"({"v":1,"type":")") + type + R"(","extra":1})", &m))
        << type;
    EXPECT_EQ(expected, m.type) << type;
  }
}

}  // namespace phi_client
