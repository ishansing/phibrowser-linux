// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_handoff.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "client/i18n.h"

namespace phi_client {

namespace {

// Windows kMaxMessageChars (phi_agent_handoff_prompt.cc:21), counted in
// bytes there as here.
constexpr size_t kMaxMessage = 500;

constexpr char kEllipsis[] = "\xE2\x80\xA6";

bool IsBlank(char c) {
  return c == ' ' || c == '\n';
}

// Windows SanitizeMessage (phi_agent_handoff_prompt.cc:24-60).
std::string Sanitize(const std::string& in) {
  std::string out;
  out.reserve(std::min(in.size(), kMaxMessage));
  for (const char c : in) {
    const auto u = static_cast<unsigned char>(c);
    if (u == '\n' || u == '\r') {
      if (out.empty() || out.back() != '\n') {
        out.push_back('\n');
      }
      continue;
    }
    if (u < 0x20 && u != '\t') {
      continue;
    }
    out.push_back(c);
  }
  while (!out.empty() && IsBlank(out.back())) {
    out.pop_back();
  }
  size_t start = 0;
  while (start < out.size() && IsBlank(out[start])) {
    ++start;
  }
  out.erase(0, start);
  if (out.size() > kMaxMessage) {
    size_t cut = kMaxMessage;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) {
      --cut;
    }
    out.resize(cut);
    out += kEllipsis;
  }
  return out;
}

}  // namespace

std::string HandoffBody(const std::string& message) {
  std::string body = Sanitize(message);
  return body.empty() ? std::string(i18n::T("agent.handoffPrompt.message"))
                      : body;
}

const std::optional<HandoffCard>& HandoffCardLife::Update(
    const std::vector<HandoffEntry>& entries,
    int64_t active) {
  const HandoffEntry* newest = nullptr;
  for (const HandoffEntry& entry : entries) {
    if (entry.serial != 0 && (!newest || entry.serial > newest->serial)) {
      newest = &entry;
    }
  }
  if (newest && newest->serial > seen_) {
    // A handoff nobody has seen: it replaces the card up (Mac dismisses the
    // old prompt first, :1013).
    seen_ = newest->serial;
    card_.reset();
    card_ = HandoffCard{newest->space, newest->host, newest->serial,
                        HandoffBody(newest->message)};
    shown_ = newest->shown;
    Place(active);
    return card_;
  }
  if (card_) {
    const auto mine =
        std::find_if(entries.begin(), entries.end(), [this](const auto& e) {
          return e.space == card_->space && e.serial == card_->serial;
        });
    if (mine == entries.end() || (mine->shown && !shown_)) {
      card_.reset();
    } else {
      shown_ = mine->shown;
    }
  }
  return card_;
}

bool HandoffCardLife::WindowClosed(int64_t window) {
  if (!card_ || card_->window != window) {
    return false;
  }
  card_->window = 0;
  return true;
}

void HandoffCardLife::Place(int64_t active) {
  if (!card_ || card_->window != 0) {
    return;
  }
  if (shown_ && active == card_->host) {
    card_.reset();
    return;
  }
  card_->window = active != 0 ? active : card_->host;
  card_->away = active == 0;
}

}  // namespace phi_client
