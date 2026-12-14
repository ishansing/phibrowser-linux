// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_http.h"

#include <sys/types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"

namespace phi_client {

namespace {

constexpr std::string_view kDevToolsPrefix = "/devtools/";
constexpr std::string_view kCapabilityEcho = "X-Phi-Agent-Capability";
constexpr std::string_view kProtocolEcho = "X-Phi-Protocol";
constexpr std::string_view kAgentPidEcho = "X-Phi-Agent-Pid";
// RFC 6455 section 1.3.
constexpr std::string_view kWebSocketGuid =
    "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

char LowerAscii(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string LowerAscii(std::string_view s) {
  std::string out(s);
  for (char& c : out) {
    c = LowerAscii(c);
  }
  return out;
}

std::string_view Trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
    s.remove_prefix(1);
  }
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
    s.remove_suffix(1);
  }
  return s;
}

uint32_t RotateLeft(uint32_t value, int bits) {
  return (value << bits) | (value >> (32 - bits));
}

// FIPS 180-4 SHA-1; used only for the handshake value, never for security.
std::array<uint8_t, 20> Sha1(std::string_view data) {
  std::array<uint32_t, 5> h = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu,
                               0x10325476u, 0xC3D2E1F0u};
  std::string message(data);
  const uint64_t bit_length = static_cast<uint64_t>(data.size()) * 8;
  message.push_back(static_cast<char>(0x80));
  while (message.size() % 64 != 56) {
    message.push_back('\0');
  }
  for (int shift = 56; shift >= 0; shift -= 8) {
    message.push_back(static_cast<char>((bit_length >> shift) & 0xff));
  }
  for (size_t block = 0; block < message.size(); block += 64) {
    std::array<uint32_t, 80> w = {};
    for (size_t i = 0; i < 16; ++i) {
      for (size_t b = 0; b < 4; ++b) {
        w[i] = (w[i] << 8) | static_cast<uint8_t>(message[block + (i * 4) + b]);
      }
    }
    for (size_t i = 16; i < 80; ++i) {
      w[i] = RotateLeft(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    uint32_t a = h[0];
    uint32_t b = h[1];
    uint32_t c = h[2];
    uint32_t d = h[3];
    uint32_t e = h[4];
    for (size_t i = 0; i < 80; ++i) {
      uint32_t f = 0;
      uint32_t k = 0;
      if (i < 20) {
        f = (b & c) | (~b & d);
        k = 0x5A827999u;
      } else if (i < 40) {
        f = b ^ c ^ d;
        k = 0x6ED9EBA1u;
      } else if (i < 60) {
        f = (b & c) | (b & d) | (c & d);
        k = 0x8F1BBCDCu;
      } else {
        f = b ^ c ^ d;
        k = 0xCA62C1D6u;
      }
      const uint32_t next = RotateLeft(a, 5) + f + e + k + w[i];
      e = d;
      d = c;
      c = RotateLeft(b, 30);
      b = a;
      a = next;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
  }
  std::array<uint8_t, 20> digest = {};
  for (size_t i = 0; i < 5; ++i) {
    for (size_t b = 0; b < 4; ++b) {
      digest[(i * 4) + b] = static_cast<uint8_t>(h[i] >> (24 - (b * 8)));
    }
  }
  return digest;
}

}  // namespace

std::optional<std::string> HttpRequestHead::Header(
    std::string_view lower_name) const {
  for (const auto& [name, value] : headers) {
    if (name == lower_name) {
      return value;
    }
  }
  return std::nullopt;
}

HeadParse ParseRequestHead(std::string_view buffer,
                           size_t max_bytes,
                           HttpRequestHead* head,
                           size_t* consumed) {
  const size_t end = buffer.find("\r\n\r\n");
  if (end == std::string_view::npos) {
    return buffer.size() >= max_bytes ? HeadParse::kTooLarge
                                      : HeadParse::kNeedMore;
  }
  if (end + 4 > max_bytes) {
    return HeadParse::kTooLarge;
  }
  const std::string_view text = buffer.substr(0, end + 2);
  const size_t line_end = text.find("\r\n");
  const std::string_view request_line = text.substr(0, line_end);
  const size_t sp1 = request_line.find(' ');
  const size_t sp2 = sp1 == std::string_view::npos
                         ? std::string_view::npos
                         : request_line.find(' ', sp1 + 1);
  if (sp1 == 0 || sp2 == std::string_view::npos || sp2 == sp1 + 1 ||
      request_line.substr(sp2 + 1).rfind("HTTP/1.", 0) != 0) {
    return HeadParse::kMalformed;
  }
  HttpRequestHead parsed;
  parsed.method = std::string(request_line.substr(0, sp1));
  parsed.target = std::string(request_line.substr(sp1 + 1, sp2 - sp1 - 1));
  size_t pos = line_end + 2;
  while (pos < text.size()) {
    const size_t eol = text.find("\r\n", pos);
    const std::string_view line = text.substr(pos, eol - pos);
    pos = eol + 2;
    const size_t colon = line.find(':');
    if (colon == std::string_view::npos) {
      continue;  // Not a header; nothing reads it.
    }
    parsed.headers.emplace_back(LowerAscii(Trim(line.substr(0, colon))),
                                std::string(Trim(line.substr(colon + 1))));
  }
  *head = std::move(parsed);
  *consumed = end + 4;
  return HeadParse::kComplete;
}

std::string NormalizePath(std::string_view target) {
  std::string path(target.substr(0, target.find_first_of("?#")));
  while (path.size() > 1 && path.back() == '/') {
    path.pop_back();
  }
  return path;
}

bool IsWebSocketUpgrade(const HttpRequestHead& head) {
  const std::optional<std::string> upgrade = head.Header("upgrade");
  return upgrade && LowerAscii(*upgrade).find("websocket") != std::string::npos;
}

AgentRoute ChooseRoute(const HttpRequestHead& head) {
  const std::string path = NormalizePath(head.target);
  if (path == "/phi-agent") {
    return AgentRoute::kControl;
  }
  if (IsWebSocketUpgrade(head)) {
    if (path.rfind(kDevToolsPrefix, 0) != 0) {
      return AgentRoute::kNoSuchWebSocket;
    }
    const std::string_view rest =
        std::string_view(path).substr(kDevToolsPrefix.size());
    // /devtools/browser/<id> is always THE browser target, whatever id it
    // carries (Windows :1016-1022: an id passed through would let a page
    // ride the browser path).
    return rest.substr(0, rest.find('/')) == "browser"
               ? AgentRoute::kBrowserSession
               : AgentRoute::kTargetSession;
  }
  if (head.method == "GET") {
    if (path == "/json/version") {
      return AgentRoute::kJsonVersion;
    }
    if (path == "/json" || path == "/json/list") {
      return AgentRoute::kJsonList;
    }
  }
  return AgentRoute::kNotFound;
}

std::string TargetIdOf(const HttpRequestHead& head) {
  if (ChooseRoute(head) != AgentRoute::kTargetSession) {
    return {};
  }
  const std::string path = NormalizePath(head.target);
  const size_t slash = path.find('/', kDevToolsPrefix.size());
  return slash == std::string::npos ? std::string() : path.substr(slash + 1);
}

bool TokenMatches(std::string_view expected, std::string_view presented) {
  unsigned diff = expected.empty() || presented.size() != expected.size();
  for (size_t i = 0; i < expected.size(); ++i) {
    const char given = i < presented.size() ? LowerAscii(presented[i]) : '\0';
    diff |= static_cast<unsigned>(static_cast<unsigned char>(given) ^
                                  static_cast<unsigned char>(expected[i]));
  }
  return diff == 0;
}

bool IsCapabilityToken(std::string_view value) {
  if (value.size() < 32 || value.size() > 128) {
    return false;
  }
  for (char c : value) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

std::string HttpResponse(std::string_view status,
                         std::string_view content_type,
                         std::string_view body) {
  std::string out = "HTTP/1.1 ";
  out.append(status);
  out.append("\r\nContent-Type: ");
  out.append(content_type);
  out.append("\r\nContent-Length: ");
  out.append(std::to_string(body.size()));
  out.append("\r\nConnection: close\r\n\r\n");
  out.append(body);
  return out;
}

std::string HttpText(std::string_view status, std::string_view body) {
  return HttpResponse(status, "text/plain; charset=UTF-8", body);
}

std::string WebSocketAccept(std::string_view key) {
  std::string input(key);
  input.append(kWebSocketGuid);
  const std::array<uint8_t, 20> digest = Sha1(input);
  return base::Base64Encode(std::string_view(
      reinterpret_cast<const char*>(digest.data()), digest.size()));
}

bool BuildWebSocketHandshake(const HttpRequestHead& head,
                             std::string_view capability,
                             int protocol,
                             std::optional<pid_t> agent_pid,
                             std::string* response) {
  const std::optional<std::string> key = head.Header("sec-websocket-key");
  if (!IsWebSocketUpgrade(head) || !key || key->empty()) {
    *response =
        HttpText("400 Bad Request",
                 "WebSocket upgrade required: send Upgrade: websocket and "
                 "Sec-WebSocket-Key.\n");
    return false;
  }
  std::string out =
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Accept: ";
  out.append(WebSocketAccept(*key));
  out.append("\r\n");
  if (IsCapabilityToken(capability)) {
    out.append(kCapabilityEcho);
    out.append(": ");
    out.append(capability);
    out.append("\r\n");
  }
  if (agent_pid && *agent_pid > 0) {
    out.append(kAgentPidEcho);
    out.append(": ");
    out.append(std::to_string(*agent_pid));
    out.append("\r\n");
  }
  // Confirmed, never assumed: no echo means protocol 1 to the skill
  // (cdp.mjs:430-431).
  if (protocol == 2) {
    out.append(kProtocolEcho);
    out.append(": 2\r\n");
  }
  out.append("\r\n");
  *response = std::move(out);
  return true;
}

int RequestedProtocol(const HttpRequestHead& head) {
  const std::optional<std::string> value = head.Header("x-phi-protocol");
  return value && *value == "2" ? 2 : 1;
}

}  // namespace phi_client
