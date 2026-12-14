// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_notifications.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/i18n.h"

namespace phi_client {

namespace {

// Unicode's White_Space characters (Swift's CharacterSet
// .whitespacesAndNewlines), as UTF-8.
constexpr std::string_view kWhiteSpace[] = {
    "\t",     "\n",     "\v",     "\f",     "\r",     " ",      "\u0085",
    "\u00a0", "\u1680", "\u2000", "\u2001", "\u2002", "\u2003", "\u2004",
    "\u2005", "\u2006", "\u2007", "\u2008", "\u2009", "\u200a", "\u2028",
    "\u2029", "\u202f", "\u205f", "\u3000",
};

// Whether `text` is nothing but white space and new lines.
bool Blank(std::string_view text) {
  while (!text.empty()) {
    const auto found =
        std::find_if(std::begin(kWhiteSpace), std::end(kWhiteSpace),
                     [text](std::string_view space) {
                       return text.substr(0, space.size()) == space;
                     });
    if (found == std::end(kWhiteSpace)) {
      return false;
    }
    text.remove_prefix(found->size());
  }
  return true;
}

constexpr int kMinLifetimeSeconds = 1;
constexpr int kMaxLifetimeSeconds = 86400;

}  // namespace

bool AgentNotificationRequestValid(const AgentNotificationRequest& request) {
  return !Blank(request.title) && !Blank(request.message) &&
         request.expires_in_seconds >= kMinLifetimeSeconds &&
         request.expires_in_seconds <= kMaxLifetimeSeconds;
}

std::string FormatAgentNotificationId(const uint8_t (&bytes)[16]) {
  constexpr char kHex[] = "0123456789ABCDEF";
  std::string out = "agent-notification:";
  for (size_t i = 0; i < 16; ++i) {
    uint8_t byte = bytes[i];
    if (i == 6) {
      byte = static_cast<uint8_t>((byte & 0x0f) | 0x40);  // Version 4.
    } else if (i == 8) {
      byte = static_cast<uint8_t>((byte & 0x3f) | 0x80);  // RFC 4122.
    }
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      out += '-';
    }
    out += kHex[byte >> 4];
    out += kHex[byte & 0x0f];
  }
  return out;
}

std::string_view AgentNotificationDecisionName(AgentNotificationDecision d) {
  switch (d) {
    case AgentNotificationDecision::kAccept:
      return "accept";
    case AgentNotificationDecision::kReject:
      return "reject";
    case AgentNotificationDecision::kTimeout:
      return "timeout";
  }
  return "timeout";
}

std::vector<AgentNotificationResponse> AgentNotifications::Show(
    std::string id,
    std::string owner,
    const AgentNotificationRequest& request,
    int64_t now_ms) {
  std::vector<AgentNotificationResponse> pushed;
  if (cards_.size() >= kMaxCards) {
    const AgentNotificationCard& oldest = cards_.back();
    pushed.push_back(
        {oldest.owner, oldest.id, AgentNotificationDecision::kTimeout});
    cards_.pop_back();
  }
  AgentNotificationCard card;
  card.id = std::move(id);
  card.owner = std::move(owner);
  card.title = request.title;
  card.message = request.message;
  card.button_title = request.button_title.empty()
                          ? std::string(i18n::T("notifications.card.runButton"))
                          : request.button_title;
  card.expires_at_ms =
      now_ms + static_cast<int64_t>(request.expires_in_seconds) * 1000;
  cards_.insert(cards_.begin(), std::move(card));
  // A new latest card ends "hidden" (Mac publishLatestLocked, :506-509).
  hidden_ = false;
  return pushed;
}

std::optional<AgentNotificationResponse> AgentNotifications::Decide(
    const std::string& id,
    AgentNotificationDecision decision) {
  const auto it = std::find_if(
      cards_.begin(), cards_.end(),
      [&id](const AgentNotificationCard& c) { return c.id == id; });
  if (it == cards_.end()) {
    return std::nullopt;
  }
  AgentNotificationResponse response{it->owner, it->id, decision};
  const std::string latest_before = cards_.front().id;
  cards_.erase(it);
  Removed(latest_before);
  return response;
}

std::vector<AgentNotificationResponse> AgentNotifications::Expire(
    int64_t now_ms) {
  std::vector<AgentNotificationCard> expired;
  for (const AgentNotificationCard& card : cards_) {
    if (card.expires_at_ms <= now_ms) {
      expired.push_back(card);
    }
  }
  // The earliest first; of the same moment, the oldest first.
  std::reverse(expired.begin(), expired.end());
  std::stable_sort(
      expired.begin(), expired.end(),
      [](const AgentNotificationCard& a, const AgentNotificationCard& b) {
        return a.expires_at_ms < b.expires_at_ms;
      });
  std::vector<AgentNotificationResponse> responses;
  for (const AgentNotificationCard& card : expired) {
    if (std::optional<AgentNotificationResponse> response =
            Decide(card.id, AgentNotificationDecision::kTimeout)) {
      responses.push_back(std::move(*response));
    }
  }
  return responses;
}

std::optional<int64_t> AgentNotifications::NextExpiry() const {
  std::optional<int64_t> next;
  for (const AgentNotificationCard& card : cards_) {
    if (!next || card.expires_at_ms < *next) {
      next = card.expires_at_ms;
    }
  }
  return next;
}

void AgentNotifications::ShowPrevious() {
  if (cards_.size() > 1) {
    current_ = (current_ + cards_.size() - 1) % cards_.size();
  }
}

void AgentNotifications::ShowNext() {
  if (cards_.size() > 1) {
    current_ = (current_ + 1) % cards_.size();
  }
}

void AgentNotifications::Hide() {
  manually_shown_ = false;
  hidden_ = true;
}

void AgentNotifications::ShowManually() {
  if (cards_.empty()) {
    return;
  }
  manually_shown_ = true;
  hidden_ = false;
}

void AgentNotifications::SetMuted(bool muted) {
  muted_ = muted;
}

bool AgentNotifications::shown() const {
  return !cards_.empty() && !hidden_ && (!muted_ || manually_shown_);
}

void AgentNotifications::Removed(const std::string& latest_before) {
  if (cards_.empty()) {
    current_ = 0;
    manually_shown_ = false;
    hidden_ = false;
    return;
  }
  if (cards_.front().id != latest_before) {
    hidden_ = false;  // Mac publishLatestLocked, :506-509.
  }
  if (current_ >= cards_.size()) {
    current_ = cards_.size() - 1;
  }
}

}  // namespace phi_client
