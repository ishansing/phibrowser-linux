// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agents' notification cards, case by case against Mac's
// NotificationCardManagerTests.swift and NotificationCardManager.swift.

#include "client/agent_notifications.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Decision = AgentNotificationDecision;

AgentNotificationRequest Request(std::string title = "Ready",
                                 std::string message = "Review the result") {
  AgentNotificationRequest request;
  request.title = std::move(title);
  request.message = std::move(message);
  return request;
}

std::vector<std::string> Ids(const AgentNotifications& model) {
  std::vector<std::string> ids;
  for (const AgentNotificationCard& card : model.cards()) {
    ids.push_back(card.id);
  }
  return ids;
}

// Mac testAgentNotificationRejectsInvalidPayloads (:142-157): a title or a
// message that is empty after white space and new lines are trimmed, and a
// lifetime outside 1...86400.
TEST(AgentNotificationRequestTest, BlankTextsAndBadLifetimesAreInvalid) {
  EXPECT_TRUE(AgentNotificationRequestValid(Request()));
  EXPECT_FALSE(AgentNotificationRequestValid(Request(" ", "Body")));
  EXPECT_FALSE(AgentNotificationRequestValid(Request("Title", "")));
  EXPECT_FALSE(AgentNotificationRequestValid(Request("\n\t ", "Body")));
  AgentNotificationRequest request = Request();
  request.expires_in_seconds = 0;
  EXPECT_FALSE(AgentNotificationRequestValid(request));
  request.expires_in_seconds = 86401;
  EXPECT_FALSE(AgentNotificationRequestValid(request));
  request.expires_in_seconds = 1;
  EXPECT_TRUE(AgentNotificationRequestValid(request));
  request.expires_in_seconds = 86400;
  EXPECT_TRUE(AgentNotificationRequestValid(request));
}

// Swift's .whitespacesAndNewlines is Unicode's White_Space: a no-break
// space, an ideographic space, a line separator are blank too.
TEST(AgentNotificationRequestTest, UnicodeWhiteSpaceIsBlank) {
  EXPECT_FALSE(AgentNotificationRequestValid(Request("\u00a0\u3000", "B")));
  EXPECT_FALSE(AgentNotificationRequestValid(Request("T", "\u2028\u0085")));
  EXPECT_TRUE(AgentNotificationRequestValid(Request("\u00a0x\u00a0", "B")));
}

// Mac :245: "agent-notification:" and Foundation's upper-case UUID text.
TEST(AgentNotificationIdTest, IsAPrefixedUpperCaseVersionFourUuid) {
  const uint8_t bytes[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                             0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
  EXPECT_EQ("agent-notification:00112233-4455-4677-8899-AABBCCDDEEFF",
            FormatAgentNotificationId(bytes));
}

// Mac testAgentNotificationAcknowledgesAndRoutesDecisionOnlyToOwner
// (:159-191): the card as asked, its expiry the lifetime from now, and one
// decision only, to the card's owner.
TEST(AgentNotificationsTest, ACardIsAnsweredOnceToItsOwner) {
  AgentNotifications model;
  AgentNotificationRequest request = Request();
  request.button_title = "Review";
  request.expires_in_seconds = 60;
  EXPECT_TRUE(model.Show("n1", "agent-a", request, 1000).empty());
  ASSERT_EQ(1u, model.cards().size());
  EXPECT_EQ("Ready", model.cards()[0].title);
  EXPECT_EQ("Review the result", model.cards()[0].message);
  EXPECT_EQ("Review", model.cards()[0].button_title);
  EXPECT_EQ(61000, model.cards()[0].expires_at_ms);

  const std::optional<AgentNotificationResponse> first =
      model.Decide("n1", Decision::kAccept);
  EXPECT_EQ(std::optional<AgentNotificationResponse>(
                {"agent-a", "n1", Decision::kAccept}),
            first);
  EXPECT_FALSE(model.Decide("n1", Decision::kReject));
  EXPECT_TRUE(model.cards().empty());
}

// Mac :252, :280 (testFallsBackToRunWhenButtonTitleMissingOrEmpty, :98-124;
// testHidingAgentCard... :220-221): "Run", and 300 seconds.
TEST(AgentNotificationsTest, TheButtonIsRunAndTheLifetimeFiveMinutesByDefault) {
  AgentNotifications model;
  model.Show("n1", "agent-a", Request(), 1000);
  AgentNotificationRequest empty = Request();
  empty.button_title = "";
  model.Show("n2", "agent-a", empty, 1000);
  AgentNotificationRequest blank = Request();
  blank.button_title = "  ";
  model.Show("n3", "agent-a", blank, 1000);
  EXPECT_EQ("Run", model.cards()[2].button_title);
  EXPECT_EQ(301000, model.cards()[2].expires_at_ms);
  EXPECT_EQ("Run", model.cards()[1].button_title);
  // All white space is kept as it is (Mac :280 only replaces "").
  EXPECT_EQ("  ", model.cards()[0].button_title);
}

// Mac :322-328 (testAgentNotificationsHaveUniqueIDsAndEvictionNotifies
// OriginalOwner, :193-207): five cards, newest first; a sixth pushes the
// oldest out with a timeout to that card's owner.
TEST(AgentNotificationsTest, ASixthCardPushesTheOldestOutWithATimeout) {
  AgentNotifications model;
  for (const char* id : {"n1", "n2", "n3", "n4", "n5"}) {
    EXPECT_TRUE(model.Show(id, "agent-a", Request(), 1000).empty());
  }
  EXPECT_EQ((std::vector<std::string>{"n5", "n4", "n3", "n2", "n1"}),
            Ids(model));
  const std::vector<AgentNotificationResponse> pushed =
      model.Show("n6", "agent-b", Request(), 1000);
  EXPECT_EQ((std::vector<AgentNotificationResponse>{
                {"agent-a", "n1", Decision::kTimeout}}),
            pushed);
  EXPECT_EQ((std::vector<std::string>{"n6", "n5", "n4", "n3", "n2"}),
            Ids(model));
}

// Mac :437-460: each card's own timer sends a timeout when it runs out.
TEST(AgentNotificationsTest, AnExpiredCardSendsATimeout) {
  AgentNotifications model;
  AgentNotificationRequest short_lived = Request();
  short_lived.expires_in_seconds = 2;
  model.Show("n1", "agent-a", short_lived, 1000);
  model.Show("n2", "agent-b", Request(), 1000);
  EXPECT_EQ(std::optional<int64_t>(3000), model.NextExpiry());
  EXPECT_TRUE(model.Expire(2999).empty());
  EXPECT_EQ((std::vector<AgentNotificationResponse>{
                {"agent-a", "n1", Decision::kTimeout}}),
            model.Expire(3000));
  EXPECT_EQ((std::vector<std::string>{"n2"}), Ids(model));
  EXPECT_EQ(std::optional<int64_t>(301000), model.NextExpiry());
  // A decided card has no timer any more.
  model.Decide("n2", Decision::kReject);
  EXPECT_EQ(std::nullopt, model.NextExpiry());
  EXPECT_TRUE(model.Expire(400000).empty());
}

// Mac :418-435, :513-519: the pager wraps around, moves only with more than
// one card, is not reset by a new card, and is clamped when cards go.
TEST(AgentNotificationsTest, ThePagerIsMacs) {
  AgentNotifications model;
  model.ShowNext();
  EXPECT_EQ(0u, model.current_index());
  model.Show("n1", "agent-a", Request(), 1000);
  model.ShowNext();
  EXPECT_EQ(0u, model.current_index());
  model.Show("n2", "agent-a", Request(), 1000);
  model.Show("n3", "agent-a", Request(), 1000);
  model.ShowPrevious();
  EXPECT_EQ(2u, model.current_index());
  model.ShowNext();
  EXPECT_EQ(0u, model.current_index());
  model.ShowNext();
  model.ShowNext();
  EXPECT_EQ(2u, model.current_index());
  // A new card leaves the position where it is (the content moves on).
  model.Show("n4", "agent-a", Request(), 1000);
  EXPECT_EQ(2u, model.current_index());
  // n2 is shown; deciding the last two clamps to the new end.
  model.Decide("n1", Decision::kReject);
  model.Decide("n2", Decision::kReject);
  EXPECT_EQ(1u, model.current_index());
  model.Decide("n3", Decision::kReject);
  model.Decide("n4", Decision::kReject);
  EXPECT_EQ(0u, model.current_index());
}

// Mac NotificationCardManager.swift: the stack is shown when
// there is a card, it is not hidden, and the popup mode is "popup" or the
// user asked for it (:59-69).
TEST(AgentNotificationsTest,
     ANewCardShowsTheStackAndHideHidesItKeepingTheCard) {
  AgentNotifications model;
  EXPECT_FALSE(model.shown());
  model.Show("n1", "agent-a", Request(), 1000);
  EXPECT_TRUE(model.shown());
  // hideCard (:158-163): the stack goes, the card stays queued.
  model.Hide();
  EXPECT_FALSE(model.shown());
  EXPECT_EQ((std::vector<std::string>{"n1"}), Ids(model));
  // It still expires as ever.
  EXPECT_EQ(1u, model.Expire(301000).size());
  EXPECT_FALSE(model.shown());
}

// showManually (:146-156): only with a card.
TEST(AgentNotificationsTest, ShowManuallyNeedsACard) {
  AgentNotifications model;
  model.ShowManually();
  EXPECT_FALSE(model.shown());
  model.Show("n1", "agent-a", Request(), 1000);
  model.Hide();
  model.ShowManually();
  EXPECT_TRUE(model.shown());
}

// publishLatestLocked (:506-509): a new latest card ends "hidden".
TEST(AgentNotificationsTest, ANewLatestCardEndsHidden) {
  AgentNotifications model;
  model.Show("n1", "agent-a", Request(), 1000);
  model.Show("n2", "agent-a", Request(), 1000);
  model.Hide();
  model.Show("n3", "agent-a", Request(), 1000);
  EXPECT_TRUE(model.shown());
}

// The same lines compare the latest id only: answering a card that is not
// the latest keeps the stack hidden; answering the latest, when another
// card takes its place, shows it again.
TEST(AgentNotificationsTest, OnlyAChangeOfTheLatestCardEndsHidden) {
  AgentNotifications model;
  model.Show("n1", "agent-a", Request(), 1000);
  model.Show("n2", "agent-a", Request(), 1000);
  model.Show("n3", "agent-a", Request(), 1000);
  model.Hide();
  model.Decide("n1", Decision::kReject);
  EXPECT_FALSE(model.shown());
  model.Decide("n3", Decision::kReject);
  EXPECT_TRUE(model.shown());
}

// An empty queue resets the pager, "manually shown" and "hidden"
// (:513-516): muted, a card shown by hand, answered; the next card does
// not appear by itself.
TEST(AgentNotificationsTest, AnEmptyQueueForgetsTheManualShow) {
  AgentNotifications model;
  model.SetMuted(true);
  model.Show("n1", "agent-a", Request(), 1000);
  model.ShowManually();
  ASSERT_TRUE(model.shown());
  model.Decide("n1", Decision::kAccept);
  EXPECT_FALSE(model.shown());
  model.Show("n2", "agent-a", Request(), 1000);
  EXPECT_FALSE(model.shown());
}

// Mute (:93-96, AccountUserDefaults.swift:361-386): cards are queued and
// expire, but do not appear by themselves; the bulb shows them; "Pop up"
// again shows the stack at once.
TEST(AgentNotificationsTest, MutedCardsAreQueuedButNotShown) {
  AgentNotifications model;
  EXPECT_FALSE(model.muted());
  model.SetMuted(true);
  EXPECT_TRUE(model.muted());
  model.Show("n1", "agent-a", Request(), 1000);
  model.Show("n2", "agent-a", Request(), 1000);
  EXPECT_FALSE(model.shown());
  EXPECT_EQ((std::vector<std::string>{"n2", "n1"}), Ids(model));
  model.ShowManually();
  EXPECT_TRUE(model.shown());
  model.Hide();
  EXPECT_FALSE(model.shown());
  model.SetMuted(false);
  // Still hidden: the popup mode does not end "hidden" (:59-69).
  EXPECT_FALSE(model.shown());
  model.Show("n3", "agent-a", Request(), 1000);
  EXPECT_TRUE(model.shown());
}

TEST(AgentNotificationsTest, PopUpAgainShowsTheQueuedCards) {
  AgentNotifications model;
  model.SetMuted(true);
  model.Show("n1", "agent-a", Request(), 1000);
  EXPECT_FALSE(model.shown());
  model.SetMuted(false);
  EXPECT_TRUE(model.shown());
}

}  // namespace
}  // namespace phi_client
