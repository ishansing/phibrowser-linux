// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_pill.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "client/agent_tasks.h"
#include "client/i18n.h"
#include "client/overlay_content.h"

namespace phi_client {

namespace {

// U+2026 and U+26A0 U+FE0E, as Mac writes them (PILL :591, :595, :628).
constexpr char kEllipsis[] = "\xE2\x80\xA6";
constexpr char kWarning[] = "\xE2\x9A\xA0\xEF\xB8\x8E";
// PILL :347 (captionCharacterLimit).
constexpr size_t kCaptionLimit = 240;

std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return out;
}

bool Has(const std::string& text, std::string_view needle) {
  return text.find(needle) != std::string::npos;
}

bool StartsWith(const std::string& text, std::string_view prefix) {
  return text.compare(0, prefix.size(), prefix) == 0;
}

bool IsBlank(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' ||
         c == '\f';
}

// Mac friendlyName (AgentSpaceManager.swift:241-248): trimmed of spaces,
// "" for "Unknown process", the last non-empty dotted part when it has a
// dot.
std::string FriendlyName(std::string_view raw) {
  size_t begin = 0;
  size_t end = raw.size();
  while (begin < end && (raw[begin] == ' ' || raw[begin] == '\t')) {
    ++begin;
  }
  while (end > begin && (raw[end - 1] == ' ' || raw[end - 1] == '\t')) {
    --end;
  }
  std::string trimmed(raw.substr(begin, end - begin));
  if (trimmed.empty() || trimmed == "Unknown process") {
    return "";
  }
  if (!Has(trimmed, ".")) {
    return trimmed;
  }
  std::string last;
  size_t from = 0;
  while (from <= trimmed.size()) {
    const size_t dot = trimmed.find('.', from);
    const size_t stop = dot == std::string::npos ? trimmed.size() : dot;
    if (stop > from) {
      last = trimmed.substr(from, stop - from);
    }
    if (dot == std::string::npos) {
      break;
    }
    from = dot + 1;
  }
  return last;
}

// Mac setCaption (PILL :625-632): whitespace runs become one space, the
// ends none; past 240 characters cut there with an ellipsis. Characters are
// counted as UTF-8 code points (Swift counts grapheme clusters).
std::string OneLine(const std::string& text) {
  std::string flat;
  bool gap = false;
  for (char c : text) {
    if (IsBlank(c)) {
      gap = !flat.empty();
      continue;
    }
    if (gap) {
      flat.push_back(' ');
      gap = false;
    }
    flat.push_back(c);
  }
  size_t count = 0;
  for (size_t i = 0; i < flat.size(); ++i) {
    if ((static_cast<unsigned char>(flat[i]) & 0xC0) == 0x80) {
      continue;  // A continuation byte.
    }
    if (count == kCaptionLimit) {
      return flat.substr(0, i) + kEllipsis;
    }
    ++count;
  }
  return flat;
}

}  // namespace

AgentDriverLabel LabelForAgent(std::string_view agent_name) {
  const std::string lower = Lower(agent_name);
  // Mac's order (AgentSpaceManager.swift:146-207); its "Phi" rows (:124-127,
  // :141-144) are left out.
  const auto known = [](const char* text, const char* image) {
    return AgentDriverLabel{text, image};
  };
  if (Has(lower, "claude")) {
    return known("Claude Code", "agent-claude");
  }
  if (Has(lower, "codex") || Has(lower, "openai") || Has(lower, "chatgpt")) {
    return known("Codex", "agent-openai");
  }
  if (Has(lower, "openclaw")) {
    return known("OpenClaw", "agent-openclaw");
  }
  if (Has(lower, "hermes")) {
    return known("Hermes", "agent-hermes");
  }
  if (Has(lower, "cursor")) {
    return known("Cursor", "agent-cursor");
  }
  // "grok bot" before "grok" (:174-180).
  static constexpr struct {
    const char* needle;
    const char* label;
    const char* image;
  } kSkillOnly[] = {
      {"grok bot", "Grok Bot", "agent-grokbot"},
      {"grok", "Grok Build", "agent-grok"},
      {"antigravity", "Antigravity", "agent-antigravity"},
      {"copilot", "GitHub Copilot", "agent-copilot"},
      {"opencode", "OpenCode", "agent-opencode"},
      {"qwen", "Qwen Code", "agent-qwen"},
      {"codebuddy", "CodeBuddy", "agent-codebuddy"},
  };
  for (const auto& row : kSkillOnly) {
    if (Has(lower, row.needle)) {
      return known(row.label, row.image);
    }
  }
  // "pi" exactly, as Mac matches the short token (:194-201).
  if (lower == "pi" || StartsWith(lower, "pi.") || StartsWith(lower, "pi-") ||
      Has(lower, "pi.dev") || Has(lower, ".pi.")) {
    return known("Pi", "agent-pi");
  }
  const std::string friendly = FriendlyName(agent_name);
  return {friendly.empty() ? std::string(i18n::T("linux.agentPill.codeAgent"))
                           : friendly,
          ""};
}

AgentPillSpec PillForTask(const AgentTask& task) {
  const AgentDriverLabel label = LabelForAgent(task.agent_name);
  AgentPillSpec pill;
  pill.name = label.text;
  pill.mark = label.image.empty() ? "terminal" : label.image;
  pill.user = task.ownership == AgentOwnership::kUser;
  if (task.status == "failed") {
    pill.caption = OneLine(std::string(kWarning) + " " + task.error_message);
    pill.error = true;
  } else if (!task.caption.empty()) {
    pill.caption = OneLine(task.caption);
  } else {
    pill.caption = std::string(i18n::T(pill.user ? "linux.agentPill.paused"
                                                 : "linux.agentPill.working"));
  }
  return pill;
}

AgentPillSpec PillForUserTab(bool driving, std::string_view agent_name) {
  const AgentDriverLabel label = LabelForAgent(agent_name);
  AgentPillSpec pill;
  pill.name = label.text;
  pill.mark = label.image.empty() ? "terminal" : label.image;
  pill.user = !driving;
  // Mac :4228-4230, character for character.
  pill.caption = std::string(i18n::T(driving ? "linux.agentPill.usingTab"
                                             : "linux.agentPill.waiting"));
  return pill;
}

std::string SoleAgentName(const std::vector<std::string>& names) {
  std::string sole;
  for (const std::string& name : names) {
    if (name.empty() || name == sole) {
      continue;
    }
    if (!sole.empty()) {
      return "";
    }
    sole = name;
  }
  return sole;
}

}  // namespace phi_client
