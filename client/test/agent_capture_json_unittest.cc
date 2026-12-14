// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The judging of a session message for the channel's follow-up capture
// Which messages are captures, the reserved ids, and which
// framework messages answer the channel's own requests.

#include <cstddef>
#include <limits>
#include <optional>
#include <string>

#include "client/agent_json.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

std::string Id(int id) {
  return std::to_string(id);
}

TEST(AgentCaptureJsonTest, ACaptureIsMarkedWithItsSessionId) {
  const AgentCdpVerdict child = JudgeBrowserSessionMessage(
      R"({"id":3,"sessionId":"S1","method":"Page.captureScreenshot"})");
  EXPECT_EQ(AgentCdpVerdict::Action::kForward, child.action);
  EXPECT_TRUE(child.capture);
  EXPECT_EQ("S1", child.session_id);
  const AgentCdpVerdict own = JudgeBrowserSessionMessage(
      R"({"id":4,"method":"Page.captureScreenshot","params":{}})");
  EXPECT_TRUE(own.capture);
  EXPECT_EQ("", own.session_id);
}

TEST(AgentCaptureJsonTest, NothingElseIsACapture) {
  for (const char* message : {
           R"({"id":1,"method":"Page.captureSnapshot"})",
           R"({"id":1,"method":"Page.captureScreenshotX"})",
           R"({"id":1,"method":"Target.createTarget"})",
           R"({"id":1,"sessionId":7,"method":"Page.captureScreenshot"})",
           R"(not json "Page.captureScreenshot")",
           R"({"id":1,"params":{"method":"Page.captureScreenshot"}})",
       }) {
    EXPECT_FALSE(JudgeBrowserSessionMessage(message).capture) << message;
  }
}

TEST(AgentCaptureJsonTest, TheChannelsCaptureIsTheDefaultPng) {
  EXPECT_EQ(R"({"id":-1073741825,"method":"Page.captureScreenshot",)"
            R"("params":{"format":"png","fromSurface":false}})",
            AgentFollowUpCapture(kAgentReservedIdMax, ""));
  EXPECT_EQ(R"({"id":-1073741826,"method":"Page.captureScreenshot",)"
            R"("params":{"format":"png","fromSurface":false},)"
            R"("sessionId":"S1"})",
            AgentFollowUpCapture(kAgentReservedIdMax - 1, "S1"));
}

// An agent that uses a reserved id gets a refusal, as a refused command is
// answered, and the framework never sees it: its reply would be dropped.
TEST(AgentCaptureJsonTest, AReservedIdFromTheAgentIsRefused) {
  const AgentCdpVerdict refused = JudgeBrowserSessionMessage(
      R"({"id":-1073741825,"sessionId":"S1","method":"Runtime.evaluate"})");
  EXPECT_EQ(AgentCdpVerdict::Action::kAnswer, refused.action);
  EXPECT_EQ(R"({"error":{"code":-32600,"message":"Request id reserved by )"
            R"(Phi"},"id":-1073741825,"sessionId":"S1"})",
            refused.answer);
  EXPECT_FALSE(refused.capture);
  // The lowest int32, and an integral number written as a double (Chromium
  // reads it as that int32, crdtp json.cc:849-855).
  EXPECT_EQ(AgentCdpVerdict::Action::kAnswer,
            JudgeBrowserSessionMessage(
                R"({"id":-2147483648,"method":"Page.captureScreenshot"})")
                .action);
  EXPECT_EQ(AgentCdpVerdict::Action::kAnswer,
            JudgeBrowserSessionMessage(
                R"({"id":-1.5e9,"method":"Page.captureScreenshot"})")
                .action);
  // Just above the range, and an id no int32 can hold: Chromium's.
  for (const char* message : {
           R"({"id":-1073741824,"method":"Runtime.evaluate"})",
           R"({"id":-3e9,"method":"Runtime.evaluate"})",
           R"({"id":1073741824,"method":"Runtime.evaluate"})",
       }) {
    EXPECT_EQ(AgentCdpVerdict::Action::kForward,
              JudgeBrowserSessionMessage(message).action)
        << message;
  }
}

TEST(AgentCaptureJsonTest, ChromiumsRepliesToAReservedIdAreKnown) {
  const int lowest = std::numeric_limits<int>::min();
  EXPECT_EQ(kAgentReservedIdMax,
            ReservedReplyId(R"({"id":)" + Id(kAgentReservedIdMax) +
                            R"(,"result":{"data":"AA"}})"));
  EXPECT_EQ(lowest, ReservedReplyId(R"({"id":)" + Id(lowest) +
                                    R"(,"result":{},"sessionId":"S1"})"));
  EXPECT_EQ(kAgentReservedIdMax - 7,
            ReservedReplyId(R"({"id":)" + Id(kAgentReservedIdMax - 7) +
                            R"(,"error":{"code":-32001}})"));
  EXPECT_EQ(kAgentReservedIdMax,
            ReservedReplyId(R"({"id":)" + Id(kAgentReservedIdMax) + "}"));
}

TEST(AgentCaptureJsonTest, TheFrameworksRefusalOfAReservedIdIsKnown) {
  EXPECT_EQ(kAgentReservedIdMax - 3,
            ReservedReplyId(
                R"({"error":{"code":-32001,"message":"Session with given id )"
                R"(not found."},"id":)" +
                Id(kAgentReservedIdMax - 3) + R"(,"sessionId":"S1"})"));
  EXPECT_EQ(std::nullopt,
            ReservedReplyId(R"({"error":{"code":-32001,"message":"m"},)"
                            R"("id":5,"sessionId":"S1"})"));
  EXPECT_EQ(std::nullopt, ReservedReplyId(R"({"error":{"code":-32700}})"));
}

TEST(AgentCaptureJsonTest, EverythingElseReachesThePeer) {
  for (const std::string& message : {
           std::string(R"({"id":1,"result":{}})"),
           R"({"id":)" + Id(kAgentReservedIdMax + 1) + R"(,"result":{}})",
           std::string(R"({"id":1073741824,"result":{}})"),
           std::string(R"({"method":"Page.loadEventFired","params":{}})"),
           std::string(R"({"id":"-1073741825","result":{}})"),
           std::string(R"({"id":-1073741825.5,"result":{}})"),
           std::string(R"({"id":-99999999999,"result":{}})"),
           std::string(R"({"id":-,"result":{}})"),
           std::string(R"({"id":)"),
           std::string(R"( {"id":-1073741825,"result":{}})"),
           std::string(),
       }) {
    EXPECT_EQ(std::nullopt, ReservedReplyId(message)) << message;
  }
}

// The channel remembers which request each capture was.
TEST(AgentCaptureJsonTest, ACaptureIsMarkedWithItsRequestId) {
  EXPECT_EQ(3, JudgeBrowserSessionMessage(
                   R"({"id":3,"method":"Page.captureScreenshot"})")
                   .id);
  // As Chromium reads it: an integral double is that int32.
  EXPECT_EQ(7, JudgeBrowserSessionMessage(
                   R"({"id":7.0,"method":"Page.captureScreenshot"})")
                   .id);
  for (const char* message : {
           R"({"method":"Page.captureScreenshot"})",
           R"({"id":"3","method":"Page.captureScreenshot"})",
           R"({"id":1.5,"method":"Page.captureScreenshot"})",
           R"({"id":3e9,"method":"Page.captureScreenshot"})",
       }) {
    const AgentCdpVerdict verdict = JudgeBrowserSessionMessage(message);
    EXPECT_TRUE(verdict.capture) << message;
    EXPECT_EQ(std::nullopt, verdict.id) << message;
  }
}

void ExpectReplyTo(const std::string& message,
                   int id,
                   const std::string& session_id) {
  const std::optional<AgentReplyTo> reply = ReadReplyTo(message);
  if (!reply) {
    ADD_FAILURE() << "no reply read from " << message.substr(0, 80);
    return;
  }
  EXPECT_EQ(id, reply->id) << message.substr(0, 80);
  EXPECT_EQ(session_id, reply->session_id) << message.substr(0, 80);
}

TEST(AgentCaptureJsonTest, AReplyNamesItsRequestAndSession) {
  const std::string data(size_t{1} << 20, 'A');
  ExpectReplyTo(
      R"({"id":3,"result":{"data":")" + data + R"("},"sessionId":"S1"})", 3,
      "S1");
  ExpectReplyTo(R"({"id":3,"result":{"data":")" + data + R"("}})", 3, "");
  ExpectReplyTo(R"({"id":-5,"error":{"code":-32000}})", -5, "");
  // The framework's refusal, its keys sorted.
  ExpectReplyTo(
      R"({"error":{"code":-32001,"message":"m"},"id":4,"sessionId":"S2"})", 4,
      "S2");
  // A sessionId inside the result is not the reply's.
  ExpectReplyTo(R"({"id":6,"result":{"a":1,"sessionId":"X"}})", 6, "");
  ExpectReplyTo(R"({"id":6,"result":{"sessionId":"X"},"sessionId":"S3"})", 6,
                "S3");
}

// Chromium's refusal of a message to a session that is gone (crdtp
// dispatch.cc writes the code, then the message) and the framework's own.
TEST(AgentCaptureJsonTest, ARefusalOfAGoneSessionIsKnown) {
  for (const char* reply : {
           R"({"id":5,"error":{"code":-32001,"message":"Session with given )"
           R"(id not found."}})",
           R"({"error":{"code":-32001,"message":"m"},"id":5})",
           R"({"id":5,"error":{"code":-32001,"message":"m"},"sessionId":"S"})",
       }) {
    EXPECT_TRUE(IsSessionGone(reply)) << reply;
  }
}

TEST(AgentCaptureJsonTest, AnythingElseIsNotAGoneSession) {
  const std::string big(size_t{3} << 20, 'A');
  for (const std::string& reply : {
           std::string(R"({"id":5,"error":{"code":-32000,"message":"x"}})"),
           std::string(R"({"id":5,"result":{}})"),
           std::string(R"({"id":5,"error":{"message":"x"}})"),
           std::string(R"({"id":5,"error":{"code":"-32001"}})"),
           std::string("not json"),
           std::string(),
           // A capture's answer: far over the limit, never read here.
           R"({"id":5,"error":{"code":-32001,"message":")" + big + R"("}})",
       }) {
    EXPECT_FALSE(IsSessionGone(reply)) << reply.substr(0, 80);
  }
}

TEST(AgentCaptureJsonTest, AnEventIsNoReply) {
  for (const char* message : {
           R"({"method":"Page.loadEventFired","params":{},"sessionId":"S1"})",
           R"({"error":{"code":-32700}})",
           R"({"id":"3","result":{}})",
           R"(not json)",
           "",
       }) {
    EXPECT_FALSE(ReadReplyTo(message)) << message;
  }
}

}  // namespace
}  // namespace phi_client
