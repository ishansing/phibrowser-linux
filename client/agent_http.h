// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_HTTP_H_
#define CLIENT_AGENT_HTTP_H_

#include <sys/types.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phi_client {

// The pure HTTP/1.1 half of the agent control channel (agent_channel.h): the
// request head, the route it asks for, the token comparison and the
// WebSocket handshake value. The wire is the Windows client's control pipe
// (phibrowser-win client/phi_control_server.cc:83-275), rewritten here; no
// I/O.

// One request head. Header names are lower-cased (RFC 9110: they are
// case-insensitive; Node lower-cases them, other clients do not).
struct HttpRequestHead {
  std::string method;
  std::string target;  // As sent: path, query and all.
  std::vector<std::pair<std::string, std::string>> headers;

  // The value of the first header named `lower_name`, trimmed.
  std::optional<std::string> Header(std::string_view lower_name) const;
};

enum class HeadParse {
  kNeedMore,   // No blank line yet, and under the size bound.
  kComplete,   // `head` and `consumed` are filled.
  kTooLarge,   // `max_bytes` read without the blank line.
  kMalformed,  // No "METHOD target HTTP/1.x" request line.
};

// Looks for a complete head (through "\r\n\r\n") at the start of `buffer`.
// On kComplete, `consumed` is the head's length: what follows it is already
// the peer's next bytes (a pipelined WebSocket frame).
HeadParse ParseRequestHead(std::string_view buffer,
                           size_t max_bytes,
                           HttpRequestHead* head,
                           size_t* consumed);

// The target's path without query, fragment and trailing slashes:
// "/json/list/?x=1" is "/json/list" (Windows NormalizePath, :153-163).
std::string NormalizePath(std::string_view target);

// What a request asks for (Windows HandleConnection, :998-1056).
enum class AgentRoute {
  kJsonVersion,      // GET /json/version
  kJsonList,         // GET /json, GET /json/list
  kBrowserSession,   // WebSocket /devtools/browser[/<id>]
  kTargetSession,    // WebSocket /devtools/<other kind>/<id>
  kControl,          // /phi-agent (the upgrade is checked by the handshake)
  kNoSuchWebSocket,  // a WebSocket upgrade to any other path
  kNotFound,         // anything else
};
AgentRoute ChooseRoute(const HttpRequestHead& head);

// The target id of a kTargetSession route ("" for any other).
std::string TargetIdOf(const HttpRequestHead& head);

bool IsWebSocketUpgrade(const HttpRequestHead& head);

// Whether `presented` is the launch token `expected`, compared in constant
// time over `expected`'s length: a wrong guess costs what a near miss costs
// (Windows TokenMatches, :172-183). Hex digits match in either case.
bool TokenMatches(std::string_view expected, std::string_view presented);

// The wire form of an agent capability, [A-Za-z0-9_-]{32,128} (Windows
// IsCapabilityToken :188-201; the skill's cdp.mjs:239-241).
bool IsCapabilityToken(std::string_view value);

// A complete response with Content-Length and "Connection: close".
std::string HttpResponse(std::string_view status,
                         std::string_view content_type,
                         std::string_view body);
std::string HttpText(std::string_view status, std::string_view body);

// Sec-WebSocket-Accept for a Sec-WebSocket-Key (RFC 6455 section 1.3):
// base64(SHA-1(key + the protocol's GUID)).
std::string WebSocketAccept(std::string_view key);

// The 101 for a valid upgrade (true), or a 400 with a body (false), in
// `response` (Windows BuildWsHandshake, :509-544). `capability` rides as
// X-Phi-Agent-Capability when it has the wire form; `protocol` 2 is
// confirmed as X-Phi-Protocol: 2, 1 is not mentioned. `agent_pid`, the
// agent process the client resolved for the connection, rides as
// X-Phi-Agent-Pid and is left out when there is none (Mac
// AgentDirectChannel.swift:459); whatever the head itself claims is never
// read for it.
bool BuildWebSocketHandshake(const HttpRequestHead& head,
                             std::string_view capability,
                             int protocol,
                             std::optional<pid_t> agent_pid,
                             std::string* response);

// The control wire the peer asked for on its /phi-agent upgrade: 2 for
// "X-Phi-Protocol: 2", else 1 (Windows RequestedProtocol, :547-550).
int RequestedProtocol(const HttpRequestHead& head);

}  // namespace phi_client

#endif  // CLIENT_AGENT_HTTP_H_
