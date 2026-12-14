// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// An agent's notification card through the shell controller:
// the verb notification.show as the agent channel runs it on the UI thread,
// the card in every Phi window's sidebar slice, and the decision the user's
// press or the clock sends back as the event notification.response. Mac
// NotificationCardManagerTests.swift case by case.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_task_host.h"
#include "client/agent_verbs.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::ShellId;

constexpr char kCapA[] = "capability-a";
constexpr char kCapB[] = "capability-b";
constexpr char kIdPrefix[] = "agent-notification:";

class RecordingObserver : public AgentTaskObserver {
 public:
  void OnAgentTasksChanged(const AgentTaskSnapshot&) override {}
  void OnAgentEvent(const std::string& owner,
                    const std::string& type,
                    const std::string& payload_json) override {
    events.push_back(owner + " " + type + " " + payload_json);
  }
  std::vector<std::string> events;
};

AgentPrincipal Principal(const std::string& capability) {
  AgentPrincipal principal;
  principal.protocol = 2;
  principal.capability_id = capability;
  principal.capabilities = kAgentSpaceCapability;
  return principal;
}

class AgentNotifyTest : public IncognitoSpaceTest {
 protected:
  AgentNotifyTest() {
    controller_.SetClock([this] { return now_ms_; });
    tasks()->SetAgentTaskObserver(&observer_);
  }
  void TearDown() override {
    tasks()->SetAgentTaskObserver(nullptr);
    IncognitoSpaceTest::TearDown();
  }

  AgentTaskHost* tasks() { return controller_.agent_tasks(); }

  struct Answer {
    bool came = false;
    AgentVerbResult result;
  };
  Answer* Show(const std::string& payload,
               const std::string& capability = kCapA) {
    answers_.push_back(std::make_unique<Answer>());
    Answer* answer = answers_.back().get();
    tasks()->RunAgentVerb(Principal(capability), "notification.show", payload,
                          [answer](const AgentVerbResult& result) {
                            EXPECT_FALSE(answer->came) << "replied twice";
                            answer->came = true;
                            answer->result = result;
                          });
    return answer;
  }
  // The id an answer carries; "" when it is not one.
  static std::string IdOf(const Answer* answer) {
    const std::string& fields = answer->result.fields_json;
    const std::string head = std::string("{\"notificationId\":\"") + kIdPrefix;
    if (!answer->came || !answer->result.ok || fields.rfind(head, 0) != 0) {
      return "";
    }
    return fields.substr(head.size(), fields.size() - head.size() - 2);
  }
  // A second Phi window, Browser `window`, with its pages ready.
  ShellId SecondWindow(int64_t window) {
    const ShellId shell = framework_.ChromiumBrowser(window);
    host_.RunTasks();
    controller_.OnShellPageReady(shell);
    controller_.OnOverlayReady(shell);
    host_.RunTasks();
    return shell;
  }
  std::string ShowCard(const std::string& title = "Ready",
                       const std::string& capability = kCapA) {
    return IdOf(
        Show("{\"title\":\"" + title + "\",\"message\":\"Review the result\"}",
             capability));
  }
  // The last agent_notifications slice posted to `shell`'s page as compact
  // JSON with sorted keys, "" for none.
  std::string LastSlice(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      const std::optional<base::Value> slice =
          host_.posts[i].shell == shell
              ? StateSlice(host_.posts[i].json, "agent_notifications")
              : std::nullopt;
      if (slice) {
        return Canonical(*slice);
      }
    }
    return "";
  }
  static std::string Response(const char* owner,
                              const std::string& id,
                              const char* decision) {
    return std::string(owner) + " notification.response {\"decision\":\"" +
           decision + "\",\"notificationId\":\"" + id + "\"}";
  }
  void Pass(int64_t ms) {
    now_ms_ += ms;
    host_.RunTasks();
  }

  int64_t now_ms_ = 1000;
  RecordingObserver observer_;
  std::vector<std::unique_ptr<Answer>> answers_;
};

// Mac testAgentNotificationRequiresAuthenticatedDirectSession (:126-140):
// a caller without an agent session. Linux's wire for it is Windows's:
// capability_required, reason agent_session_required.
TEST_F(AgentNotifyTest, WithoutAnAgentSessionNoCardIsShown) {
  const ShellId shell = Start();
  Answer* answer = Show(R"({"title":"T","message":"M"})", "");
  ASSERT_TRUE(answer->came);
  EXPECT_FALSE(answer->result.ok);
  EXPECT_EQ(AgentErrorCode::kCapabilityRequired, answer->result.code);
  EXPECT_EQ("agent_session_required", answer->result.reason);
  EXPECT_EQ("", LastSlice(shell));
}

// Mac testAgentNotificationRejectsInvalidPayloads (:142-157); Linux's wire
// is Windows's: invalid_payload, reason invalid_params.
TEST_F(AgentNotifyTest, EachBadPayloadIsInvalidParamsAndShowsNoCard) {
  const ShellId shell = Start();
  for (const char* payload : {
           "not json",
           "{}",
           R"({"title":" ","message":"Body"})",
           R"({"title":"Title","message":""})",
           R"({"title":"Title","message":"Body","buttonTitle":1})",
           R"({"title":"Title","message":"Body","expiresInSeconds":0})",
           R"({"title":"Title","message":"Body","expiresInSeconds":86401})",
           R"({"title":"Title","message":"Body","expiresInSeconds":1.5})",
           R"({"title":"Title","message":"Body","expiresInSeconds":"60"})",
           R"({"title":1,"message":"Body"})",
       }) {
    Answer* answer = Show(payload);
    ASSERT_TRUE(answer->came) << payload;
    EXPECT_FALSE(answer->result.ok) << payload;
    EXPECT_EQ(AgentErrorCode::kInvalidPayload, answer->result.code) << payload;
    EXPECT_EQ("invalid_params", answer->result.reason) << payload;
  }
  EXPECT_EQ("", LastSlice(shell));
}

// Mac :238-252 with Swift's decoding: null is absent; a whole number
// written with a fraction is a number of seconds.
TEST_F(AgentNotifyTest, NullsAreDefaultsAndAWholeFractionIsSeconds) {
  Start();
  EXPECT_NE(
      "",
      IdOf(Show(
          R"({"title":"T","message":"M","buttonTitle":null,"expiresInSeconds":null})")));
  EXPECT_NE(
      "", IdOf(Show(R"({"title":"T","message":"M","expiresInSeconds":60.0})")));
}

// Mac testAgentNotificationAcknowledgesAndRoutesDecisionOnlyToOwner
// (:159-191): the answer is the id at once, and nothing is sent yet.
TEST_F(AgentNotifyTest, TheAnswerIsTheIdAndTheCardIsInEveryWindow) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  const std::string id = IdOf(Show(
      R"({"title":"Ready <b>","message":"Review the result","buttonTitle":"Review","expiresInSeconds":60})"));
  ASSERT_NE("", id);
  EXPECT_EQ(36u, id.size());
  EXPECT_TRUE(observer_.events.empty());
  const std::string slice =
      std::string(R"({"cards":[{"id":")") + kIdPrefix + id +
      R"(","title":"Ready <b>","message":"Review the result","button":"Review"}],"current":0,"shown":true})";
  EXPECT_TRUE(JsonEq(slice, LastSlice(first)));
  EXPECT_TRUE(JsonEq(slice, LastSlice(second)));
  // Two cards have two ids (Mac :193-201).
  EXPECT_NE(id, ShowCard());
}

TEST_F(AgentNotifyTest, TheMainButtonAcceptsOnceAndTheCardGoesEverywhere) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  const std::string id = kIdPrefix + ShowCard();
  Page(first, R"({"v":1,"type":"notification_accept","guid":")" + id + "\"}");
  EXPECT_EQ((std::vector<std::string>{Response(kCapA, id, "accept")}),
            observer_.events);
  EXPECT_EQ(R"({"cards":[],"current":0)", LastSlice(first).substr(0, 23));
  EXPECT_EQ(R"({"cards":[],"current":0)", LastSlice(second).substr(0, 23));
  // A second press (another window's stale card) sends nothing.
  Page(second, R"({"v":1,"type":"notification_reject","guid":")" + id + "\"}");
  EXPECT_EQ(1u, observer_.events.size());
}

TEST_F(AgentNotifyTest, TheCloseBoxRejectsToTheCardsOwnerOnly) {
  const ShellId shell = Start();
  const std::string a = kIdPrefix + ShowCard("A", kCapA);
  const std::string b = kIdPrefix + ShowCard("B", kCapB);
  Page(shell, R"({"v":1,"type":"notification_reject","guid":")" + a + "\"}");
  EXPECT_EQ((std::vector<std::string>{Response(kCapA, a, "reject")}),
            observer_.events);
  Page(shell, R"({"v":1,"type":"notification_reject","guid":")" + b + "\"}");
  ASSERT_EQ(2u, observer_.events.size());
  EXPECT_EQ(Response(kCapB, b, "reject"), observer_.events.back());
}

// Mac :437-464: the card's own clock.
TEST_F(AgentNotifyTest, AnExpiredCardSendsATimeoutAndGoes) {
  const ShellId shell = Start();
  const std::string id =
      kIdPrefix +
      IdOf(Show(R"({"title":"T","message":"M","expiresInSeconds":2})"));
  Pass(1999);
  EXPECT_TRUE(observer_.events.empty());
  Pass(1);
  EXPECT_EQ((std::vector<std::string>{Response(kCapA, id, "timeout")}),
            observer_.events);
  EXPECT_EQ(R"({"cards":[],"current":0)", LastSlice(shell).substr(0, 23));
  Pass(400000);
  EXPECT_EQ(1u, observer_.events.size());
}

// Mac :322-327: the sixth card pushes the first out with a timeout, after
// the sixth's own answer.
TEST_F(AgentNotifyTest, ASixthCardTimesTheFirstOut) {
  Start();
  const std::string first = kIdPrefix + ShowCard("1", kCapB);
  for (const char* title : {"2", "3", "4", "5"}) {
    ShowCard(title);
  }
  EXPECT_TRUE(observer_.events.empty());
  Answer* sixth = Show(R"({"title":"6","message":"M"})");
  EXPECT_TRUE(sixth->came);
  EXPECT_EQ((std::vector<std::string>{Response(kCapB, first, "timeout")}),
            observer_.events);
}

// Mac :418-428: the pager is one for every window.
TEST_F(AgentNotifyTest, ThePagerMovesInEveryWindow) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  ShowCard("1");
  ShowCard("2");
  Page(first, R"({"v":1,"type":"notification_next"})");
  EXPECT_NE(std::string::npos, LastSlice(second).find("\"current\":1,"));
  Page(second, R"({"v":1,"type":"notification_previous"})");
  EXPECT_NE(std::string::npos, LastSlice(first).find("\"current\":0,"));
}

// Mac keeps a card when its agent goes (nothing clears the manager by
// connection or switch) and sends the decision to nobody then.
TEST_F(AgentNotifyTest, ACardOutlivesItsAgentAndItsAnswerGoesNowhere) {
  const ShellId shell = Start();
  const std::string id = kIdPrefix + ShowCard();
  tasks()->SetAgentTaskObserver(nullptr);  // The channel stopped.
  EXPECT_NE(std::string::npos, LastSlice(shell).find(id));
  Page(shell, R"({"v":1,"type":"notification_accept","guid":")" + id + "\"}");
  EXPECT_EQ(R"({"cards":[],"current":0)", LastSlice(shell).substr(0, 23));
  tasks()->SetAgentTaskObserver(&observer_);
  EXPECT_TRUE(observer_.events.empty());
}

// A Phi window opened later, and a page that loads again, get the cards in
// their first state.
TEST_F(AgentNotifyTest, AWindowOpenedLaterHasTheCards) {
  Start();
  const std::string id = ShowCard();
  const ShellId later = SecondWindow(200);
  EXPECT_NE(std::string::npos, LastSlice(later).find(id));
}

// The hide button, the bulb and the menu "Pop up / Mute" (Mac
// NotificationCardManager.swift, NotificationMessageCardView.swift).

// Mac hideCard (:158-163; NotificationCardManagerTests.swift:209-232): the
// stack goes in every window, the card stays queued,
// nothing reaches the agent.
TEST_F(AgentNotifyTest, HideSendsNothingAndTheStackGoesEverywhere) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  const std::string id = kIdPrefix + ShowCard();
  EXPECT_NE(std::string::npos, LastSlice(second).find("\"shown\":true"));
  Page(first, R"({"v":1,"type":"notification_hide"})");
  EXPECT_TRUE(observer_.events.empty());
  for (ShellId shell : {first, second}) {
    EXPECT_NE(std::string::npos, LastSlice(shell).find("\"shown\":false"));
    EXPECT_NE(std::string::npos, LastSlice(shell).find(id));
  }
  // It still expires as ever (Mac :437-464).
  Pass(300000);
  EXPECT_EQ((std::vector<std::string>{Response(kCapA, id, "timeout")}),
            observer_.events);
}

// The bulb (Mac showManually, SidebarViewController.swift:1618-1621).
TEST_F(AgentNotifyTest, TheBulbShowsTheStackAgain) {
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  ShowCard();
  Page(first, R"({"v":1,"type":"notification_hide"})");
  Page(second, R"({"v":1,"type":"notification_show"})");
  EXPECT_NE(std::string::npos, LastSlice(first).find("\"shown\":true"));
  EXPECT_TRUE(observer_.events.empty());
}

// A new card while hidden is shown (Mac publishLatestLocked, :506-509).
TEST_F(AgentNotifyTest, ANewCardWhileHiddenIsShown) {
  const ShellId shell = Start();
  ShowCard("1");
  Page(shell, R"({"v":1,"type":"notification_hide"})");
  ShowCard("2");
  EXPECT_NE(std::string::npos, LastSlice(shell).find("\"shown\":true"));
}

// The card head's menu (Mac NotificationCardMenuButton,
// NotificationMessageCardView.swift:359-421): "Pop up" and "Mute", the
// current one ticked, opened where it was pressed.
TEST_F(AgentNotifyTest, TheMenuOffersPopUpAndMuteWithTheCurrentTicked) {
  const ShellId shell = Start();
  ShowCard();
  Page(shell, R"({"v":1,"type":"notification_menu","x":40,"y":700})");
  const std::string menu = LastMenu(shell);
  ASSERT_FALSE(menu.empty());
  EXPECT_NE(std::string::npos, menu.find("\"x\":40,\"y\":700"));
  const size_t popup = menu.find("\"label\":\"Pop up\"");
  const size_t mute = menu.find("\"label\":\"Mute\"");
  ASSERT_NE(std::string::npos, popup);
  ASSERT_NE(std::string::npos, mute);
  EXPECT_LT(popup, mute);
  // Ticked: "Pop up" (the default), not "Mute".
  EXPECT_TRUE(OverlayHas(menu, R"({"label":"Pop up","checked":true})"));
  EXPECT_FALSE(OverlayHas(menu, R"({"label":"Mute","checked":true})"));
}

// Mute (Mac AccountUserDefaults.swift:361-386, NotificationCardManager
// .swift:59-69): stored at once, every window, the next card is queued but
// not shown; the bulb shows it; "Pop up" again shows the cards.
TEST_F(AgentNotifyTest, MuteFromTheMenuIsStoredAndHoldsInEveryWindow) {
  std::vector<bool> stored;
  controller_.SetNotificationMute(
      false, [&stored](bool muted) { stored.push_back(muted); });
  const ShellId first = Start();
  const ShellId second = SecondWindow(200);
  ShowCard("1");
  Page(first, R"({"v":1,"type":"notification_menu","x":40,"y":700})");
  ChooseIn(first, "notification_mute");
  EXPECT_EQ((std::vector<bool>{true}), stored);
  EXPECT_NE(std::string::npos, LastSlice(second).find("\"shown\":false"));
  const std::string id = kIdPrefix + ShowCard("2");
  EXPECT_NE(std::string::npos, LastSlice(second).find(id));
  EXPECT_NE(std::string::npos, LastSlice(second).find("\"shown\":false"));
  Page(second, R"({"v":1,"type":"notification_show"})");
  EXPECT_NE(std::string::npos, LastSlice(first).find("\"shown\":true"));
  // The menu ticks "Mute" now.
  Page(second, R"({"v":1,"type":"notification_menu","x":40,"y":700})");
  const std::string menu = LastMenu(second);
  EXPECT_TRUE(OverlayHas(menu, R"({"label":"Mute","checked":true})"));
  ChooseIn(second, "notification_popup");
  EXPECT_EQ((std::vector<bool>{true, false}), stored);
  // "Pop up" again: the next card appears by itself in both windows.
  Page(first, R"({"v":1,"type":"notification_hide"})");
  ShowCard("3");
  EXPECT_NE(std::string::npos, LastSlice(first).find("\"shown\":true"));
  EXPECT_TRUE(observer_.events.empty());
}

// The stored mode is the model's from the start: muted, a card does not
// appear by itself.
TEST_F(AgentNotifyTest, AStoredMuteHoldsFromTheStart) {
  controller_.SetNotificationMute(true, [](bool) {});
  const ShellId shell = Start();
  ShowCard();
  EXPECT_NE(std::string::npos, LastSlice(shell).find("\"shown\":false"));
}

}  // namespace
}  // namespace phi_client
