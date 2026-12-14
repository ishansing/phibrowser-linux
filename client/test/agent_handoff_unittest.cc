// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_handoff.h"

#include <cstdint>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The expectations are Mac's prompt (AgentSpaceManager.swift:1012-1094,
// adb9b209) and Windows' SanitizeMessage (phi_agent_handoff_prompt.cc:
// 24-60, origin/dev); the Linux rules are this client's own.

HandoffEntry Entry(const std::string& space,
                   uint64_t serial,
                   const std::string& message = "",
                   bool shown = false) {
  HandoffEntry entry;
  entry.space = space;
  entry.host = 7;
  entry.serial = serial;
  entry.message = message;
  entry.shown = shown;
  return entry;
}

TEST(HandoffBodyTest, AnEmptyMessageIsTheDefaultBody) {
  EXPECT_EQ(
      "The agent handed control back to you to finish a step \xE2\x80\x94 for "
      "example, signing in.",
      HandoffBody(""));
}

TEST(HandoffBodyTest, ABlankMessageIsTheDefaultBodyToo) {
  EXPECT_EQ(HandoffBody(""), HandoffBody(" \n\r\n  "));
}

TEST(HandoffBodyTest, TheAgentsWordsStand) {
  EXPECT_EQ("Sign in, please", HandoffBody("Sign in, please"));
}

TEST(HandoffBodyTest, ControlCharactersGoAndTabsStay) {
  EXPECT_EQ("a\tb", HandoffBody(std::string("a\x01\x07\x1b") + "\tb"));
}

TEST(HandoffBodyTest, RunsOfLineBreaksCollapseToOne) {
  EXPECT_EQ("one\ntwo", HandoffBody("one\r\n\r\n\n\ntwo"));
}

TEST(HandoffBodyTest, TheEndsAreTrimmed) {
  EXPECT_EQ("hi there", HandoffBody("\n \n  hi there \n\n "));
}

TEST(HandoffBodyTest, ALongMessageIsCutAt500AndEndsInAnEllipsis) {
  const std::string body = HandoffBody(std::string(600, 'x'));
  EXPECT_EQ(std::string(500, 'x') + "\xE2\x80\xA6", body);
}

TEST(HandoffBodyTest, AMessageOf500IsKeptWhole) {
  EXPECT_EQ(std::string(500, 'y'), HandoffBody(std::string(500, 'y')));
}

TEST(HandoffBodyTest, TheCutNeverSplitsACharacter) {
  // 499 bytes then a two-byte letter: the cut at 500 would fall inside it.
  const std::string message = std::string(499, 'a') + "\xC3\xA9" + "tail";
  EXPECT_EQ(std::string(499, 'a') + "\xE2\x80\xA6", HandoffBody(message));
}

TEST(HandoffBodyTest, MarkupIsKeptAsTheTextItIs) {
  EXPECT_EQ("<b>bold</b> & <script>x</script>",
            HandoffBody("<b>bold</b> & <script>x</script>"));
}

TEST(HandoffCardLifeTest, ThereIsNoCardUntilAHandoff) {
  HandoffCardLife life;
  EXPECT_FALSE(life.Update({}, 0).has_value());
}

TEST(HandoffCardLifeTest, AHandoffShowsACardWithItsBody) {
  HandoffCardLife life;
  const auto card = life.Update({Entry("agentspace-1", 1, "Sign in")}, 0);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ("agentspace-1", card->space);
  EXPECT_EQ(7, card->host);
  EXPECT_EQ("Sign in", card->body);
}

TEST(HandoffCardLifeTest, AnEmptyMessageShowsTheDefaultBody) {
  HandoffCardLife life;
  const auto card = life.Update({Entry("agentspace-1", 1)}, 0);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ(HandoffBody(""), card->body);
}

TEST(HandoffCardLifeTest, TheCardStaysWhileNothingChanges) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1, "a")}, 0);
  EXPECT_TRUE(life.Update({Entry("agentspace-1", 1, "a")}, 0).has_value());
}

TEST(HandoffCardLifeTest, ItGoesWhenTheTaskIsNoLongerWaitingForTheUser) {
  // Hand back, the agent's takeover, completion and deletion all leave the
  // task without a pending handoff (or without its entry).
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 0);
  EXPECT_FALSE(life.Update({}, 0).has_value());
}

TEST(HandoffCardLifeTest, ItDoesNotComeBackWhenTheSameHandoffReturns) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 0);
  life.Update({}, 0);
  EXPECT_FALSE(life.Update({Entry("agentspace-1", 1)}, 0).has_value());
}

TEST(HandoffCardLifeTest, ASecondHandoffOfTheSameTaskShowsANewCard) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1, "first")}, 0);
  life.Update({}, 0);
  const auto card = life.Update({Entry("agentspace-1", 2, "second")}, 0);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ("second", card->body);
}

TEST(HandoffCardLifeTest, ASecondTasksHandoffReplacesTheCard) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1, "first")}, 0);
  const auto card = life.Update(
      {Entry("agentspace-1", 1, "first"), Entry("agentspace-2", 2, "second")},
      0);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ("agentspace-2", card->space);
}

TEST(HandoffCardLifeTest, TheFirstTasksEndDoesNotRemoveTheSecondsCard) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 0);
  life.Update({Entry("agentspace-1", 1), Entry("agentspace-2", 2, "second")},
              0);
  const auto card = life.Update({Entry("agentspace-2", 2, "second")}, 0);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ("agentspace-2", card->space);
}

TEST(HandoffCardLifeTest, TheSecondTasksEndDoesNotBringTheFirstsCardBack) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 0);
  life.Update({Entry("agentspace-1", 1), Entry("agentspace-2", 2)}, 0);
  EXPECT_FALSE(life.Update({Entry("agentspace-1", 1)}, 0).has_value());
}

TEST(HandoffCardLifeTest, DismissingTakesTheCardAndItStaysGone) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 0);
  life.Dismiss();
  EXPECT_FALSE(life.card().has_value());
  EXPECT_FALSE(life.Update({Entry("agentspace-1", 1)}, 0).has_value());
}

TEST(HandoffCardLifeTest, AHandoffToASpaceTheWindowShowsHasNoCard) {
  HandoffCardLife life;
  EXPECT_FALSE(life.Update({Entry("agentspace-1", 1, "m", /*shown=*/true)}, 7)
                   .has_value());
}

TEST(HandoffCardLifeTest, ASecondHandoffToAShownSpaceStillTakesTheOldCard) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 0);
  EXPECT_FALSE(life.Update({Entry("agentspace-1", 1),
                            Entry("agentspace-2", 2, "m", /*shown=*/true)},
                           7)
                   .has_value());
}

TEST(HandoffCardLifeTest, TheUserEnteringTheSpaceAnotherWayTakesTheCard) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 0);
  EXPECT_FALSE(life.Update({Entry("agentspace-1", 1, "", /*shown=*/true)}, 0)
                   .has_value());
  // Leaving it again does not bring the card back.
  EXPECT_FALSE(life.Update({Entry("agentspace-1", 1)}, 0).has_value());
}

// The card is placed once, in the Phi window
// active then, else in the host window (Mac places its panel in the key
// window, AgentSpaceManager.swift:1061-1070).
TEST(HandoffCardLifeTest, TheCardIsPlacedInTheActiveWindow) {
  HandoffCardLife life;
  const auto card = life.Update({Entry("agentspace-1", 1)}, 9);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ(9, card->window);
  EXPECT_FALSE(card->away);
  // It does not follow a later activation.
  const auto later = life.Update({Entry("agentspace-1", 1)}, 7);
  if (!later.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ(9, later->window);
}

TEST(HandoffCardLifeTest, WithNoActiveWindowTheCardIsInTheHostAndAway) {
  HandoffCardLife life;
  const auto card = life.Update({Entry("agentspace-1", 1)}, 0);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ(7, card->window);
  EXPECT_TRUE(card->away);
}

// "No card" is only for the user who is there: the host shows the Space
// and is the active window.
TEST(HandoffCardLifeTest, AShownSpaceHasACardWhenTheHostIsNotActive) {
  HandoffCardLife life;
  const auto card =
      life.Update({Entry("agentspace-1", 1, "m", /*shown=*/true)}, 9);
  if (!card.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ(9, card->window);
  // Still shown: nobody entered it since.
  EXPECT_TRUE(life.Update({Entry("agentspace-1", 1, "m", /*shown=*/true)}, 9)
                  .has_value());
}

TEST(HandoffCardLifeTest, ACardWhoseWindowClosedIsPlacedAgain) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1)}, 9);
  EXPECT_FALSE(life.WindowClosed(8));
  EXPECT_TRUE(life.WindowClosed(9));
  // It waits until it is placed.
  const auto waiting = life.Update({Entry("agentspace-1", 1)}, 8);
  if (!waiting.has_value()) {
    FAIL() << "the card was lost";
  }
  EXPECT_EQ(0, waiting->window);
  life.Place(0);
  const auto placed = life.card();
  if (!placed.has_value()) {
    FAIL() << "no card";
  }
  EXPECT_EQ(7, placed->window);
  EXPECT_TRUE(placed->away);
}

TEST(HandoffCardLifeTest, ACardPlacedAgainBeforeTheUserWhoIsThereGoes) {
  HandoffCardLife life;
  life.Update({Entry("agentspace-1", 1, "m", /*shown=*/true)}, 9);
  life.WindowClosed(9);
  life.Place(7);
  EXPECT_FALSE(life.card().has_value());
}

}  // namespace
}  // namespace phi_client
