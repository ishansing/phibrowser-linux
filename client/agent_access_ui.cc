// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_access_ui.h"

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_access_host.h"
#include "client/i18n.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/shell_feature_host.h"

namespace phi_client {

namespace {

// The longest path shown whole, in characters; a longer one keeps its first
// kHead and last kTail around an ellipsis (a path the
// dialog cannot wrap sensibly stays readable at both ends).
constexpr size_t kMaxProgramChars = 100;
constexpr size_t kHead = 49;
constexpr size_t kTail = 50;

constexpr char kAllowId[] = "allow";
constexpr char kDenyId[] = "deny";

// Splits UTF-8 text into characters (a malformed byte is one character; the
// JSON writer shows it as U+FFFD), control characters replaced by '?'.
std::vector<std::string> Characters(const std::string& text) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<unsigned char>(text[i]);
    if (lead < 0x20 || lead == 0x7f) {
      out.emplace_back("?");
      ++i;
      continue;
    }
    size_t length = 1;
    if (lead >= 0xc0 && lead < 0xe0) {
      length = 2;
    } else if (lead >= 0xe0 && lead < 0xf0) {
      length = 3;
    } else if (lead >= 0xf0 && lead < 0xf8) {
      length = 4;
    }
    size_t end = i + 1;
    while (end < text.size() && end < i + length &&
           (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) {
      ++end;
    }
    out.push_back(text.substr(i, end - i));
    i = end;
  }
  return out;
}

}  // namespace

std::string AgentProgramText(const std::string& program, pid_t pid) {
  std::string shown;
  if (program.empty()) {
    shown = std::string(i18n::T("linux.agentAccess.unknownProgram"));
  } else {
    const std::vector<std::string> chars = Characters(program);
    if (chars.size() <= kMaxProgramChars) {
      for (const std::string& c : chars) {
        shown += c;
      }
    } else {
      for (size_t i = 0; i < kHead; ++i) {
        shown += chars[i];
      }
      shown += "\xE2\x80\xA6";
      for (size_t i = chars.size() - kTail; i < chars.size(); ++i) {
        shown += chars[i];
      }
    }
  }
  return i18n::Tf("linux.agentAccess.program",
                  {shown, base::NumberToString(pid)});
}

AgentAccessUi::AgentAccessUi(ShellFeatureHost& host) : host_(host) {}

AgentAccessUi::~AgentAccessUi() {
  // Every reply is called once (agent_access_host.h).
  AnswerAll(AgentAccessAnswer::kRefused);
}

void AgentAccessUi::SetTurnOn(std::function<void()> turn_on) {
  turn_on_ = std::move(turn_on);
}

void AgentAccessUi::AskAgentAccess(const AgentAccessRequest& request,
                                   Reply reply) {
  if (dialog_ != 0) {
    // One question at a time (Windows parks later admissions behind the
    // prompt, phi_control_dispatcher.cc:298-306): this one waits for it.
    waiting_[request.id] = std::move(reply);
    return;
  }
  // The normal Phi window used last; none (only the settings window, a
  // standalone incognito window, the onboarding window, or nothing): no
  // question, nothing remembered (Windows phi_control_dispatcher.cc:
  // 420-425).
  const phi_framework::ShellId shell = host_.AgentHostShell();
  if (shell == 0 || !turn_on_) {
    reply(AgentAccessAnswer::kRefused);
    return;
  }
  DialogSpec dialog;
  dialog.title = std::string(i18n::T("linux.agentAccess.title"));
  // The program as text (the page draws a text node), never a secret.
  dialog.body = i18n::Tf("linux.agentAccess.body",
                         {AgentProgramText(request.program, request.pid)});
  DialogButton allow;
  allow.id = kAllowId;
  allow.label = std::string(i18n::T("linux.agentAccess.allow"));
  // "Deny is the default action, so a stray Enter refuses" (Windows
  // phi_control_dispatcher.cc:427-433); the page puts the default last, as
  // Windows' Deny is.
  DialogButton deny;
  deny.id = kDenyId;
  deny.label = std::string(i18n::T("linux.agentAccess.deny"));
  deny.is_default = true;
  dialog.buttons = {allow, deny};
  // The id is known only once OpenDialog returns; a callback that would run
  // before that (none does) finds dialog_ 0 and is ignored.
  auto opened = std::make_shared<uint32_t>(0);
  const uint32_t id = host_.Overlay().OpenDialog(
      shell, std::move(dialog), [this, opened](const OverlayResult& result) {
        OnAnswer(*opened, result);
      });
  if (id == 0) {
    // Another dialog of that window is open (a dialog is modal): nobody is
    // asked, nothing remembered.
    reply(AgentAccessAnswer::kRefused);
    return;
  }
  *opened = id;
  shell_ = shell;
  dialog_ = id;
  waiting_[request.id] = std::move(reply);
}

void AgentAccessUi::WithdrawAgentAccess(uint64_t id) {
  auto it = waiting_.find(id);
  if (it == waiting_.end()) {
    return;
  }
  Reply reply = std::move(it->second);
  waiting_.erase(it);
  if (waiting_.empty() && dialog_ != 0) {
    // Nobody waits any more: the question goes, unanswered and not
    // remembered.
    const phi_framework::ShellId shell = shell_;
    const uint32_t dialog = dialog_;
    shell_ = 0;
    dialog_ = 0;
    host_.Overlay().CloseDialog(shell, dialog);
  }
  reply(AgentAccessAnswer::kRefused);
}

void AgentAccessUi::OnAnswer(uint32_t dialog, const OverlayResult& result) {
  if (dialog == 0 || dialog != dialog_) {
    return;  // Closed by WithdrawAgentAccess: already answered.
  }
  if (result.kind == OverlayResult::Kind::kButton && result.id == kAllowId) {
    // The switch first, so a connection let in finds it on (Windows
    // phi_control_dispatcher.cc:435-438; Mac turns Developer mode on too,
    // AgentCDPListener.swift:928-940).
    turn_on_();
    AnswerAll(AgentAccessAnswer::kAllowed);
    return;
  }
  // The overlay page reloading is nobody's answer: refused, not remembered.
  if (result.kind == OverlayResult::Kind::kDismissed &&
      result.reason == DismissReason::kPageReloaded) {
    AnswerAll(AgentAccessAnswer::kRefused);
    return;
  }
  // Deny, Enter (the default button), Escape, the window closing: Deny.
  AnswerAll(AgentAccessAnswer::kDenied);
}

void AgentAccessUi::AnswerAll(AgentAccessAnswer answer) {
  std::map<uint64_t, Reply> waiting = std::move(waiting_);
  waiting_.clear();
  shell_ = 0;
  dialog_ = 0;
  for (auto& [id, reply] : waiting) {
    reply(answer);
  }
}

}  // namespace phi_client
