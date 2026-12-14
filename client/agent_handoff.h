// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_HANDOFF_H_
#define CLIENT_AGENT_HANDOFF_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace phi_client {

// The text of the handoff card (Mac presentHandoffPrompt,
// AgentSpaceManager.swift:1012-1081): the agent's message cleaned as
// Windows does (SanitizeMessage, phi_agent_handoff_prompt.cc:24-60:
// control characters go, runs of line breaks become one, the ends are
// trimmed, at most 500 bytes cut at a character with an ellipsis), or
// Mac's default body when nothing is left.
std::string HandoffBody(const std::string& message);

// One task that waits for the user after agentSpace.handoff, as the pips
// say (AgentPip): `serial` counts the handoffs (a later one is larger),
// `shown`: its host Phi window shows its Space now.
struct HandoffEntry {
  std::string space;
  int64_t host = 0;
  uint64_t serial = 0;
  std::string message;
  bool shown = false;
};

struct HandoffCard {
  std::string space;
  int64_t host = 0;
  uint64_t serial = 0;
  std::string body;
  // The Phi window the card is drawn in, 0 while it waits to be placed
  // again.
  int64_t window = 0;
  // No Phi window was active when it was placed there, so it is in the host
  // window, which then asks for attention.
  bool away = false;
  bool operator==(const HandoffCard&) const = default;
};

// The life of the one card (Mac keeps one prompt, :1013, :404-405, and
// takes it away for its own task only, :1085-1094). It has no side effect and
// reads only what it is given, the entries the pips give now and the active
// Phi window: a handoff newer than any seen places its card in place of the one
// up, in the active Phi window, else in the host window (Mac places its panel
// once, in the key window, :1061-1070), unless the user is
// there: the host window is active and shows the Space. The card goes with its
// entry (hand back, takeover, completion, deletion) or when the host comes to
// show the Space, and never comes back for the same handoff, so the end of
// another task changes nothing.
class HandoffCardLife {
 public:
  // `entries`: every unfinished task whose handoff is pending. `active`:
  // the active Phi window, 0 when none is.
  const std::optional<HandoffCard>& Update(
      const std::vector<HandoffEntry>& entries,
      int64_t active);
  // The card's window closed: true when the card was in it, and then it
  // waits for Place (Mac's panel outlives any window).
  bool WindowClosed(int64_t window);
  // Places a card that waits, by the rule of its appearance.
  void Place(int64_t active);
  // "Later" and "Switch to Agent Space": the card goes.
  void Dismiss() { card_.reset(); }
  const std::optional<HandoffCard>& card() const { return card_; }

 private:
  uint64_t seen_ = 0;
  // The card's Space was shown by its host at the last look.
  bool shown_ = false;
  std::optional<HandoffCard> card_;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_HANDOFF_H_
