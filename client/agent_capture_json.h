// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_CAPTURE_JSON_H_
#define CLIENT_AGENT_CAPTURE_JSON_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/window_picture.h"

namespace phi_client {

// The JSON of agentSpace.captureWindow: its payload and answer,
// and the client's own DevTools messages on the shell page.

// The payload: {taskId, webPath?} as the skill sends it (helpers.mjs:
// 3968-3969); outPath is the host's (Windows phi_verb_registry.cc:1245-1247).
struct AgentCapturePayload {
  bool is_object = false;
  std::optional<std::string> task_id;   // When a string.
  bool has_out_path = false;            // outPath of any kind.
  std::optional<std::string> web_path;  // When a non-empty string.
};
AgentCapturePayload ReadAgentCapturePayload(std::string_view payload_json);

// The answer: {path} (Mac AgentSpaceRouter+Capture.swift:54-57, Windows
// phi_verbs_lifecycle.cc:686-688).
std::string AgentCapturePathJson(const std::string& path);

// The DevTools targets of the Phi windows' shell pages in a discovery
// document (/json/list): pages at exactly chrome://phi-shell/ (the overlay
// and the other kinds of window have pages of their own paths,
// shell_kind.h page_path). Their ids, in the document's order.
std::vector<std::string> ShellPageTargets(std::string_view discovery_json);

// The client's two requests, with the message id `id`: a read-only
// Runtime.evaluate of the page's size, scale, appearance, content area and
// current Space,
// and Page.captureScreenshot as PNG.
std::string ShellPageMeasureRequest(int id);
std::string ShellPageCaptureRequest(int id);

// The id of a reply, nullopt for an event.
std::optional<int> DevToolsReplyId(std::string_view message);

// What the measure answered; nullopt for an error or another shape.
struct ShellPageMetrics {
  int css_width = 0;
  int css_height = 0;
  double scale = 1.0;
  bool dark = false;
  PictureRect content;   // The page's content area, CSS pixels.
  std::string space_id;  // The Space its strip shows as current; "" none.
};
std::optional<ShellPageMetrics> ParseShellPageMetrics(std::string_view reply);

// The PNG bytes of a captureScreenshot reply; nullopt for an error.
std::optional<std::string> ParseScreenshotPng(std::string_view reply);

}  // namespace phi_client

#endif  // CLIENT_AGENT_CAPTURE_JSON_H_
