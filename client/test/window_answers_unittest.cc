// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The three questions a Phi window's surfaces ask of what it presents, for
// each kind of thing a window can present (Mac BrowserState.swift:631-649,
// :899-907): a normal Space takes part in Spaces, keeps profile data and
// shows the profile's pinned tabs and bookmarks; a standalone incognito
// window does none of it (Mac: isIncognito, and participatesInSpaces is false
// for it); an Incognito Space takes part in Spaces and keeps and shows
// nothing (Mac: isIncognito and participatesInSpaces both true for it); an
// agent Space takes part in Spaces and keeps profile data but shows no pinned
// tabs and no bookmarks (Mac: not isIncognito, but isIsolated).

#include "client/window_answers.h"

#include "gtest/gtest.h"

namespace phi_client {
namespace {

TEST(WindowAnswersTest, ANormalSpaceTakesPartInSpacesAndKeepsProfileData) {
  const WindowAnswers answers = AnswersFor(Presents::kSpace);
  EXPECT_TRUE(answers.takes_part_in_spaces);
  EXPECT_TRUE(answers.keeps_profile_data);
  EXPECT_TRUE(answers.shows_pins_and_bookmarks);
}

TEST(WindowAnswersTest, AnIncognitoWindowDoesNone) {
  const WindowAnswers answers = AnswersFor(Presents::kIncognitoWindow);
  EXPECT_FALSE(answers.takes_part_in_spaces);
  EXPECT_FALSE(answers.keeps_profile_data);
  EXPECT_FALSE(answers.shows_pins_and_bookmarks);
}

TEST(WindowAnswersTest, AnIncognitoSpaceTakesPartInSpacesAndKeepsNothing) {
  const WindowAnswers answers = AnswersFor(Presents::kIncognitoSpace);
  EXPECT_TRUE(answers.takes_part_in_spaces);
  EXPECT_FALSE(answers.keeps_profile_data);
  EXPECT_FALSE(answers.shows_pins_and_bookmarks);
}

TEST(WindowAnswersTest, AnAgentSpaceKeepsProfileDataButShowsNoPinsOrBookmarks) {
  const WindowAnswers answers = AnswersFor(Presents::kAgentSpace);
  EXPECT_TRUE(answers.takes_part_in_spaces);
  EXPECT_TRUE(answers.keeps_profile_data);
  EXPECT_FALSE(answers.shows_pins_and_bookmarks);
}

}  // namespace
}  // namespace phi_client
