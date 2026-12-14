// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_NOTIFICATIONS_H_
#define CLIENT_AGENT_NOTIFICATIONS_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phi_client {

// The cards an agent shows the user with `notification.show`,
// and the decisions they send back with `notification.response`: Mac's
// NotificationCardManager (phibrowser-mac Sources/Notifications/MessageCard/
// NotificationCardManager.swift) for agent cards, without the extension
// cards; with the hide state and the popup mode. Pure: the clock
// and the ids come from the caller. UI thread.

// What the agent asked for, decoded (Mac AgentNotificationRequest,
// :224-229). `button_title` is "" when not given (or null).
struct AgentNotificationRequest {
  std::string title;
  std::string message;
  std::string button_title;
  int expires_in_seconds = 300;
};

// Mac's checks after decoding (:240-242): title and message not empty once
// Unicode white space and new lines are trimmed (Swift's
// .whitespacesAndNewlines), and a lifetime within 1...86400 seconds.
bool AgentNotificationRequestValid(const AgentNotificationRequest& request);

// "agent-notification:" and the 16 bytes as an RFC 4122 version 4 UUID in
// upper case, as Foundation writes UUID().uuidString (Mac :245).
std::string FormatAgentNotificationId(const uint8_t (&bytes)[16]);

// What the user decided (Mac Card.Decision, :125-127, without `ignore`,
// which nothing sends).
enum class AgentNotificationDecision { kAccept, kReject, kTimeout };
std::string_view AgentNotificationDecisionName(AgentNotificationDecision d);

struct AgentNotificationCard {
  std::string id;
  // The capability of the agent that asked: who hears the decision.
  std::string owner;
  std::string title;
  std::string message;
  std::string button_title;
  int64_t expires_at_ms = 0;
};

// A decision to send: `notification.response {notificationId, decision}` to
// the control connections of `owner` (Mac sendDecision, :466-473).
struct AgentNotificationResponse {
  std::string owner;
  std::string id;
  AgentNotificationDecision decision = AgentNotificationDecision::kTimeout;
  bool operator==(const AgentNotificationResponse&) const = default;
};

class AgentNotifications {
 public:
  // Mac maxQueueSize (:131).
  static constexpr size_t kMaxCards = 5;

  // Adds a card first (Mac enqueueCard, :311-347): the button "Run" when
  // `request` names none (:252, :280), expiring the lifetime after
  // `now_ms`. With kMaxCards already, the oldest card goes first and its
  // timeout is returned (:322-327). `request` must be valid.
  std::vector<AgentNotificationResponse> Show(
      std::string id,
      std::string owner,
      const AgentNotificationRequest& request,
      int64_t now_ms);
  // The user's decision on the card `id` (Mac decide, :379-387): the card
  // goes and its response is returned; nothing for a card that is gone
  // (answered once).
  std::optional<AgentNotificationResponse> Decide(
      const std::string& id,
      AgentNotificationDecision decision);
  // The cards whose time ran out by `now_ms` go, each with its timeout
  // (Mac expire, :455-460), the earliest first.
  std::vector<AgentNotificationResponse> Expire(int64_t now_ms);
  // When the next card runs out; nothing without a card.
  std::optional<int64_t> NextExpiry() const;

  // The pager (Mac showPrevious, showNext, :418-428): wraps around, and
  // moves only with more than one card.
  void ShowPrevious();
  void ShowNext();

  // The stack's three states (Mac NotificationCardManager
  // isExplicitlyHidden, isManuallyShown and the popup mode). The hide
  // button (Mac hideCard, :158-163): the stack goes, nothing is decided.
  void Hide();
  // The bulb (Mac showManually, :146-156): only with a card.
  void ShowManually();
  // The popup mode "mute" (true) or "popup" (Mac
  // AccountUserDefaults.notificationPopupMode, :361-386).
  void SetMuted(bool muted);
  bool muted() const { return muted_; }
  // Whether the sidebars draw the stack (Mac shouldShowInSidebar, :59-69).
  bool shown() const;

  // Newest first.
  const std::vector<AgentNotificationCard>& cards() const { return cards_; }
  // The card shown, an index into cards(); 0 without cards. Not reset by a
  // new card, clamped when cards go (Mac publishLatestLocked, :513-519).
  size_t current_index() const { return current_; }

 private:
  // After a card went: the pager clamped, and Mac's rules of
  // publishLatestLocked (:496-521) for the states. `latest_before` is the
  // id of the newest card before.
  void Removed(const std::string& latest_before);

  std::vector<AgentNotificationCard> cards_;
  size_t current_ = 0;
  bool hidden_ = false;
  bool manually_shown_ = false;
  bool muted_ = false;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_NOTIFICATIONS_H_
