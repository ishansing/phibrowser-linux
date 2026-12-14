// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The page of the fresh sign-in's window: its state
// names the window's mode and the frame, and the area the page reports for
// the login Browser reads like a content_rect.

#include "client/sign_in_window_page.h"

#include <optional>
#include <string>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/shell_json.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Linux-differs: the sign-in window's page is told it is one, and gets the
// frame slice a Phi window gets (protocol/README.md "frame").
TEST(SignInWindowPageTest, SignInStripStateNamesTheSignInModeAndTheFrame) {
  WindowFrame frame;
  frame.active = true;
  frame.maximized = true;
  frame.leading = {"close"};
  frame.trailing = {"minimize", "maximize"};
  const std::string message = MakeSignInWindowState(frame);
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
  ASSERT_TRUE(dict.has_value()) << message;
  if (!dict.has_value()) {
    return;
  }
  EXPECT_EQ(dict->FindInt("v"), 1);
  const std::string* type = dict->FindString("type");
  ASSERT_TRUE(type);
  EXPECT_EQ(*type, "state");
  const base::DictValue* state = dict->FindDict("state");
  ASSERT_TRUE(state);
  const std::string* mode = state->FindStringByDottedPath("window.mode");
  ASSERT_TRUE(mode) << message;
  EXPECT_EQ(*mode, "sign_in");
  const base::DictValue* sent = state->FindDict("frame");
  ASSERT_TRUE(sent) << message;
  EXPECT_EQ(sent->FindBool("system"), false);
  EXPECT_EQ(sent->FindBool("maximized"), true);
  EXPECT_EQ(sent->FindBool("active"), true);
  const base::ListValue* leading = sent->FindList("leading");
  ASSERT_TRUE(leading);
  ASSERT_EQ(leading->size(), 1u);
  EXPECT_EQ((*leading)[0], base::Value("close"));
  const base::ListValue* trailing = sent->FindList("trailing");
  ASSERT_TRUE(trailing);
  ASSERT_EQ(trailing->size(), 2u);
  EXPECT_EQ((*trailing)[0], base::Value("minimize"));
  EXPECT_EQ((*trailing)[1], base::Value("maximize"));
  // Nothing of a Phi window's state: no sidebar, no Spaces, no tabs.
  EXPECT_EQ(state->size(), 2u) << message;
}

// A Linux choice (the system frame is told as it is: the page then draws no
// strip).
TEST(SignInWindowPageTest, SignInStripStateCarriesTheSystemFrame) {
  WindowFrame frame;
  frame.system = true;
  const std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      MakeSignInWindowState(frame), base::JSON_PARSE_RFC);
  ASSERT_TRUE(dict.has_value());
  if (!dict.has_value()) {
    return;
  }
  EXPECT_EQ(dict->FindBoolByDottedPath("state.frame.system"), true);
}

// A Linux choice (sign_in_area has content_rect's validity,
// protocol/README.md).
TEST(SignInWindowPageTest, SignInStripAreaParsesLikeAContentRect) {
  ContentRect rect;
  ASSERT_TRUE(ParseSignInArea(
      R"({"v":1,"type":"sign_in_area","x":0,"y":28,"width":640,"height":772})",
      &rect));
  EXPECT_EQ(rect.x, 0);
  EXPECT_EQ(rect.y, 28);
  EXPECT_EQ(rect.width, 640);
  EXPECT_EQ(rect.height, 772);
  ASSERT_TRUE(ParseSignInArea(
      R"({"v":1,"type":"sign_in_area","x":100000,"y":0,"width":1,"height":1})",
      &rect));
  EXPECT_EQ(rect.x, 100000);

  const ContentRect before = rect;
  for (
      const char* bad : {
          // Another type, also content_rect.
          R"({"v":1,"type":"content_rect","x":0,"y":0,"width":1,"height":1})",
          // A member missing.
          R"({"v":1,"type":"sign_in_area","x":0,"y":0,"width":1})",
          // Fractional.
          R"({"v":1,"type":"sign_in_area","x":0,"y":0.5,"width":1,"height":1})",
          R"({"v":1,"type":"sign_in_area","x":0,"y":1.0,"width":1,"height":1})",
          R"({"v":1,"type":"sign_in_area","x":0,"y":1e1,"width":1,"height":1})",
          // Negative.
          R"({"v":1,"type":"sign_in_area","x":-1,"y":0,"width":1,"height":1})",
          // Above 100000.
          R"({"v":1,"type":"sign_in_area","x":0,"y":0,"width":100001,"height":1})",
          // Wrong type of member.
          R"({"v":1,"type":"sign_in_area","x":"0","y":0,"width":1,"height":1})",
          // Another version, no version, malformed.
          R"({"v":2,"type":"sign_in_area","x":0,"y":0,"width":1,"height":1})",
          R"({"type":"sign_in_area","x":0,"y":0,"width":1,"height":1})",
          R"({"v":1,"type":"sign_in_area","x":0,"y":0,"width":1,"height":1)",
          R"([1,2])",
      }) {
    EXPECT_FALSE(ParseSignInArea(bad, &rect)) << bad;
    EXPECT_EQ(rect.y, before.y) << bad;
    EXPECT_EQ(rect.width, before.width) << bad;
  }
  EXPECT_FALSE(ParseSignInArea(
      R"({"v":1,"type":"sign_in_area","x":0,"y":0,"width":1,"height":1})",
      nullptr));
}

}  // namespace
}  // namespace phi_client
