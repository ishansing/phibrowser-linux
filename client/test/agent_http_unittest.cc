// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_http.h"

#include <cstddef>
#include <optional>
#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

HttpRequestHead Parse(const std::string& text) {
  HttpRequestHead head;
  size_t consumed = 0;
  EXPECT_EQ(HeadParse::kComplete,
            ParseRequestHead(text, 1 << 20, &head, &consumed));
  return head;
}

TEST(AgentHttpTest, ACompleteHeadGivesItsRequestLineAndHeaders) {
  const std::string text =
      "GET /json/version HTTP/1.1\r\n"
      "Host: phi\r\n"
      "X-Phi-Token:  abc \r\n"
      "\r\n";
  HttpRequestHead head;
  size_t consumed = 0;
  ASSERT_EQ(HeadParse::kComplete,
            ParseRequestHead(text + "tail", 4096, &head, &consumed));
  EXPECT_EQ(text.size(), consumed);
  EXPECT_EQ("GET", head.method);
  EXPECT_EQ("/json/version", head.target);
  EXPECT_EQ("phi", head.Header("host"));
  EXPECT_EQ("abc", head.Header("x-phi-token"));
  EXPECT_EQ(std::nullopt, head.Header("upgrade"));
}

TEST(AgentHttpTest, HeaderNamesMatchWhateverTheirCase) {
  const HttpRequestHead head =
      Parse("GET / HTTP/1.1\r\nx-PHI-tOkEn: v\r\nUPGRADE: websocket\r\n\r\n");
  EXPECT_EQ("v", head.Header("x-phi-token"));
  EXPECT_EQ("websocket", head.Header("upgrade"));
}

TEST(AgentHttpTest, AHeadThatHasNotEndedNeedsMore) {
  HttpRequestHead head;
  size_t consumed = 0;
  EXPECT_EQ(HeadParse::kNeedMore,
            ParseRequestHead("GET / HTTP/1.1\r\nHost: phi\r\n", 4096, &head,
                             &consumed));
}

TEST(AgentHttpTest, AHeadThatNeverEndsIsTooLargeAtTheBound) {
  HttpRequestHead head;
  size_t consumed = 0;
  const std::string endless = "GET / HTTP/1.1\r\nX: " + std::string(100, 'a');
  EXPECT_EQ(HeadParse::kTooLarge,
            ParseRequestHead(endless, 64, &head, &consumed));
  // A complete head longer than the bound is too large as well.
  EXPECT_EQ(HeadParse::kTooLarge,
            ParseRequestHead(endless + "\r\n\r\n", 64, &head, &consumed));
}

TEST(AgentHttpTest, AHeadWithoutARequestLineIsMalformed) {
  HttpRequestHead head;
  size_t consumed = 0;
  EXPECT_EQ(HeadParse::kMalformed,
            ParseRequestHead("hello\r\n\r\n", 4096, &head, &consumed));
  EXPECT_EQ(HeadParse::kMalformed,
            ParseRequestHead("GET /\r\n\r\n", 4096, &head, &consumed));
}

TEST(AgentHttpTest, NormalizePathDropsQueryFragmentAndTrailingSlashes) {
  EXPECT_EQ("/json/list", NormalizePath("/json/list/?x=1"));
  EXPECT_EQ("/phi-agent", NormalizePath("/phi-agent?agentPid=12"));
  EXPECT_EQ("/json", NormalizePath("/json#a"));
  EXPECT_EQ("/", NormalizePath("/"));
}

TEST(AgentHttpTest, RoutesFollowTheWindowsPipe) {
  const std::string upgrade =
      "Upgrade: websocket\r\nConnection: Upgrade\r\n"
      "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";
  EXPECT_EQ(AgentRoute::kJsonVersion,
            ChooseRoute(Parse("GET /json/version HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(AgentRoute::kJsonList,
            ChooseRoute(Parse("GET /json HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(AgentRoute::kJsonList,
            ChooseRoute(Parse("GET /json/list/ HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(AgentRoute::kNotFound,
            ChooseRoute(Parse("POST /json/version HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(AgentRoute::kBrowserSession,
            ChooseRoute(Parse(
                std::string("GET /devtools/browser HTTP/1.1\r\n") + upgrade)));
  const HttpRequestHead browser_with_id = Parse(
      std::string("GET /devtools/browser/some-id HTTP/1.1\r\n") + upgrade);
  EXPECT_EQ(AgentRoute::kBrowserSession, ChooseRoute(browser_with_id));
  EXPECT_EQ("", TargetIdOf(browser_with_id));
  const HttpRequestHead page =
      Parse(std::string("GET /devtools/page/ABC HTTP/1.1\r\n") + upgrade);
  EXPECT_EQ(AgentRoute::kTargetSession, ChooseRoute(page));
  EXPECT_EQ("ABC", TargetIdOf(page));
  // Without the upgrade a /devtools path is no route at all.
  EXPECT_EQ(AgentRoute::kNotFound,
            ChooseRoute(Parse("GET /devtools/browser HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(
      AgentRoute::kNoSuchWebSocket,
      ChooseRoute(Parse(std::string("GET /other HTTP/1.1\r\n") + upgrade)));
  EXPECT_EQ(AgentRoute::kControl,
            ChooseRoute(Parse(std::string("GET /phi-agent?agentPid=3 "
                                          "HTTP/1.1\r\n") +
                              upgrade)));
  // The control route is chosen without the upgrade too: the handshake
  // answers 400 for it (Windows ServeControlChannel).
  EXPECT_EQ(AgentRoute::kControl,
            ChooseRoute(Parse("GET /phi-agent HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(AgentRoute::kNotFound,
            ChooseRoute(Parse("GET /phi-agentx HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(AgentRoute::kNotFound,
            ChooseRoute(Parse("GET /anything HTTP/1.1\r\n\r\n")));
}

TEST(AgentHttpTest, TokenMatchesOnlyTheWholeToken) {
  const std::string token = "0123456789abcdef0123456789abcdef";
  EXPECT_TRUE(TokenMatches(token, token));
  EXPECT_TRUE(TokenMatches(token, "0123456789ABCDEF0123456789ABCDEF"));
  EXPECT_FALSE(TokenMatches(token, token.substr(0, 31)));
  EXPECT_FALSE(TokenMatches(token, token + "0"));
  EXPECT_FALSE(TokenMatches(token, ""));
  EXPECT_FALSE(TokenMatches(token, "1123456789abcdef0123456789abcdef"));
  // An empty expected token (nothing served) matches nothing.
  EXPECT_FALSE(TokenMatches("", ""));
}

TEST(AgentHttpTest, CapabilityTokensHaveTheSkillsAlphabetAndLength) {
  EXPECT_TRUE(IsCapabilityToken(std::string(32, 'a')));
  EXPECT_TRUE(IsCapabilityToken(std::string(128, 'Z')));
  EXPECT_TRUE(IsCapabilityToken("abcdefghijklmnopqrstuvwxyz-_0123"));
  EXPECT_FALSE(IsCapabilityToken(std::string(31, 'a')));
  EXPECT_FALSE(IsCapabilityToken(std::string(129, 'a')));
  EXPECT_FALSE(IsCapabilityToken(std::string(31, 'a') + "!"));
}

TEST(AgentHttpTest, ResponsesCarryLengthAndClose) {
  EXPECT_EQ(
      "HTTP/1.1 403 Forbidden\r\n"
      "Content-Type: text/plain; charset=UTF-8\r\n"
      "Content-Length: 3\r\n"
      "Connection: close\r\n\r\nno\n",
      HttpText("403 Forbidden", "no\n"));
}

TEST(AgentHttpTest, WebSocketAcceptIsTheRfc6455Sample) {
  // RFC 6455 section 1.3.
  EXPECT_EQ("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=",
            WebSocketAccept("dGhlIHNhbXBsZSBub25jZQ=="));
}

TEST(AgentHttpTest, TheHandshakeConfirmsWhatWasAskedFor) {
  const HttpRequestHead head = Parse(
      "GET /phi-agent HTTP/1.1\r\nUpgrade: websocket\r\n"
      "Connection: Upgrade\r\nX-Phi-Protocol: 2\r\n"
      "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
  EXPECT_EQ(2, RequestedProtocol(head));
  const std::string capability(64, 'c');
  std::string response;
  ASSERT_TRUE(
      BuildWebSocketHandshake(head, capability, 2, std::nullopt, &response));
  EXPECT_EQ(
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
      "X-Phi-Agent-Capability: " +
          capability +
          "\r\n"
          "X-Phi-Protocol: 2\r\n\r\n",
      response);
  ASSERT_TRUE(
      BuildWebSocketHandshake(head, capability, 1, std::nullopt, &response));
  EXPECT_EQ(std::string::npos, response.find("X-Phi-Protocol"));
}

TEST(AgentHttpTest, ProtocolOneUnlessTwoIsAskedFor) {
  EXPECT_EQ(1, RequestedProtocol(Parse("GET / HTTP/1.1\r\n\r\n")));
  EXPECT_EQ(1, RequestedProtocol(Parse("GET / HTTP/1.1\r\nX-Phi-Protocol: 3\r\n"
                                       "\r\n")));
}

TEST(AgentHttpTest, AnUpgradeWithoutAKeyIsA400) {
  std::string response;
  EXPECT_FALSE(BuildWebSocketHandshake(
      Parse("GET /phi-agent HTTP/1.1\r\nUpgrade: websocket\r\n\r\n"),
      std::string(64, 'c'), 1, std::nullopt, &response));
  EXPECT_EQ(0u, response.rfind("HTTP/1.1 400 Bad Request\r\n", 0));
  EXPECT_FALSE(BuildWebSocketHandshake(Parse("GET /phi-agent HTTP/1.1\r\n\r\n"),
                                       std::string(64, 'c'), 1, std::nullopt,
                                       &response));
}

// Mac: the 101 carries X-Phi-Agent-Pid when the app resolved the agent
// process, and nothing when it did not (AgentDirectChannel.swift:459).
TEST(AgentHttpTest, TheHandshakeEchoesTheResolvedAgentPidOnly) {
  const HttpRequestHead head = Parse(
      "GET /phi-agent HTTP/1.1\r\nUpgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
  std::string response;
  ASSERT_TRUE(
      BuildWebSocketHandshake(head, std::string(64, 'c'), 2, 4242, &response));
  EXPECT_NE(std::string::npos, response.find("\r\nX-Phi-Agent-Pid: 4242\r\n"));
  EXPECT_EQ(response.size() - 4, response.find("\r\n\r\n"));
  ASSERT_TRUE(BuildWebSocketHandshake(head, std::string(64, 'c'), 2,
                                      std::nullopt, &response));
  EXPECT_EQ(std::string::npos, response.find("X-Phi-Agent-Pid"));
}

// Mac: the pid a peer claims is identification only and never what the app
// echoes (AgentCDPListener.swift:386-391, :454).
TEST(AgentHttpTest, APeersOwnClaimIsNeverEchoed) {
  const HttpRequestHead head = Parse(
      "GET /phi-agent?agentPid=999 HTTP/1.1\r\nUpgrade: websocket\r\n"
      "Connection: Upgrade\r\nX-Phi-Agent-Pid: 999\r\n"
      "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n");
  std::string response;
  ASSERT_TRUE(BuildWebSocketHandshake(head, std::string(64, 'c'), 2,
                                      std::nullopt, &response));
  EXPECT_EQ(std::string::npos, response.find("X-Phi-Agent-Pid"));
  EXPECT_EQ(std::string::npos, response.find("999"));
  ASSERT_TRUE(
      BuildWebSocketHandshake(head, std::string(64, 'c'), 2, 7, &response));
  EXPECT_NE(std::string::npos, response.find("X-Phi-Agent-Pid: 7\r\n"));
  EXPECT_EQ(std::string::npos, response.find("999"));
}

}  // namespace
}  // namespace phi_client
