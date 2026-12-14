// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent channel's follow-up capture: Chromium answers a
// Page.captureScreenshot of a page whose surface is never drawn (the hidden
// agent Browser) only once a newer frame replaces the forced one; the channel
// sends one capture of its own on the same session shortly after the agent's,
// and keeps its reply to itself. While the agent's is unanswered it sends
// further ones.

#include <chrome/browser/phinomenon/phi_framework/phi_framework_api.h>

#include <stdlib.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/agent_channel.h"
#include "client/agent_json.h"
#include "client/test/agent_peer.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using agent_test::Frame;
using agent_test::Peer;
using agent_test::Response;
using agent_test::Upgrade;
using agent_test::WaitFor;

// The framework's transport, recording what it is sent; its replies come
// later, from the test's thread (the framework's UI thread), when the test
// pushes them.
class RecordingDevTools : public AgentDevTools {
 public:
  uint64_t OpenSession(const char*,
                       phi_framework::PhiDevToolsClient* client) override {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t id = next_++;
    clients_[id] = client;
    return id;
  }
  void SendMessage(uint64_t session, const char* json, size_t length) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sent_.emplace_back(json, length);
    (void)session;
  }
  void CloseSession(uint64_t session) override {
    std::lock_guard<std::mutex> lock(mutex_);
    clients_.erase(session);
    ++closed_;
  }
  bool DiscoveryJson(const char*, std::string*) override { return false; }
  void SetSessionScope(uint64_t, const int64_t*, int) override {}

  // A message from the framework, as its UI thread raises it; false once
  // the channel closed the session.
  bool Push(uint64_t session, const std::string& json) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!clients_.count(session)) {
      return false;
    }
    clients_[session]->OnDevToolsMessage(session, json.data(), json.size());
    return true;
  }
  void CloseFromFramework(uint64_t session) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (clients_.count(session)) {
      clients_[session]->OnDevToolsSessionClosed(session);
    }
  }
  std::vector<std::string> sent() {
    std::lock_guard<std::mutex> lock(mutex_);
    return sent_;
  }
  int closed() {
    std::lock_guard<std::mutex> lock(mutex_);
    return closed_;
  }

 private:
  std::mutex mutex_;
  std::map<uint64_t, phi_framework::PhiDevToolsClient*> clients_;
  std::vector<std::string> sent_;
  uint64_t next_ = 1;
  int closed_ = 0;
};

base::DictValue Parse(const std::string& json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  return dict ? std::move(*dict) : base::DictValue();
}

void Sleep(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

class AgentChannelCaptureTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-agent-shot-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    std::filesystem::create_directories(root_ + "/data");
    std::filesystem::create_directories(root_ + "/run");
  }
  void TearDown() override {
    channel_.reset();
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  void StartChannel(int follow_up_ms = 50) {
    AgentChannelOptions options;
    options.capture_follow_up_ms = follow_up_ms;
    Serve(std::move(options));
  }
  void Serve(AgentChannelOptions options) {
    channel_ = std::make_unique<AgentChannel>(std::move(options));
    ASSERT_TRUE(channel_->Start(devtools_, root_ + "/data", root_ + "/run"));
    channel_->SetSwitch(true);
    std::ifstream pointer(root_ + "/data/CDPAgentSocket");
    std::getline(pointer, socket_path_);
    std::getline(pointer, token_);
  }
  // As StartChannel, on a clock only Advance moves.
  void StartClockedChannel(AgentChannelOptions options = {}) {
    const auto start = std::chrono::steady_clock::now();
    options.now = [this, start] {
      return start + std::chrono::milliseconds(clock_ms_.load());
    };
    Serve(std::move(options));
  }
  // Moves the clock and returns once the channel has done a whole turn at
  // the new time: the pong is written after what was due has been sent.
  void Advance(Peer& peer, int ms) {
    clock_ms_ += ms;
    peer.SendFrame(9, "turn");
    const Frame pong = peer.ReadFrame();
    EXPECT_EQ(10, pong.opcode) << pong.payload.substr(0, 80);
  }
  // A browser-level session (the flattened form's parent); its id.
  uint64_t OpenBrowserSession(Peer& peer) {
    peer.Send(
        Upgrade("/devtools/browser/x", "X-Phi-Token: " + token_ + "\r\n"));
    const Response response = peer.ReadResponse();
    EXPECT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
    return 1;  // The fake counts sessions from 1.
  }

  std::atomic<int> clock_ms_{0};
  std::string root_;
  std::string socket_path_;
  std::string token_;
  std::shared_ptr<RecordingDevTools> devtools_ =
      std::make_shared<RecordingDevTools>();
  std::unique_ptr<AgentChannel> channel_;
};

constexpr char kCapture[] =
    R"({"id":1,"sessionId":"S1","method":"Page.captureScreenshot",)"
    R"("params":{"format":"jpeg","quality":80}})";

TEST_F(AgentChannelCaptureTest, ACaptureIsFollowedByOneOfTheChannelsOwn) {
  StartChannel(200);
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 1; }));
  EXPECT_EQ(kCapture, devtools_->sent()[0]);
  // Not before the delay.
  Sleep(100);
  EXPECT_EQ(1u, devtools_->sent().size());
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 2; }, 1000));
  const base::DictValue own = Parse(devtools_->sent()[1]);
  ASSERT_NE(nullptr, own.FindString("method"));
  EXPECT_EQ("Page.captureScreenshot", *own.FindString("method"));
  ASSERT_NE(nullptr, own.FindString("sessionId"));
  EXPECT_EQ("S1", *own.FindString("sessionId"));
  const base::DictValue* params = own.FindDict("params");
  ASSERT_NE(nullptr, params);
  EXPECT_EQ(2u, params->size());
  ASSERT_NE(nullptr, params->FindString("format"));
  EXPECT_EQ("png", *params->FindString("format"));
  EXPECT_EQ(false, params->FindBool("fromSurface"));
  EXPECT_EQ(kAgentReservedIdMax, own.FindInt("id"));
  // Exactly one.
  Sleep(400);
  EXPECT_EQ(2u, devtools_->sent().size());
}

// What the agent reads is what the framework sent for the agent's own ids
// and its events, in order and byte for byte; the channel's capture, its
// reply (Chromium's form, id first, sessionId last) and its refusal by the
// framework's scope (phi_devtools_transport.cc:349-367, keys sorted, so the
// id is not first) are not.
TEST_F(AgentChannelCaptureTest, TheChannelsCaptureIsNeverAnsweredToTheAgent) {
  StartChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  // Three of the channel's captures, on three child sessions.
  peer.SendFrame(1, kCapture);
  peer.SendFrame(1, R"({"id":2,"sessionId":"S2",)"
                    R"("method":"Page.captureScreenshot"})");
  peer.SendFrame(1, R"({"id":3,"sessionId":"S3",)"
                    R"("method":"Page.captureScreenshot"})");
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 6; }));
  std::map<std::string, std::string> own;  // sessionId -> its id.
  for (size_t i = 3; i < 6; ++i) {
    const base::DictValue message = Parse(devtools_->sent()[i]);
    ASSERT_NE(nullptr, message.FindString("sessionId"));
    own[*message.FindString("sessionId")] =
        std::to_string(message.FindInt("id").value_or(0));
  }
  const std::string big(size_t{3} << 20, 'A');  // Megabytes of base64.
  const std::vector<std::string> agents = {
      R"({"method":"Page.frameNavigated","params":{},"sessionId":"S1"})",
      R"({"id":1,"result":{"data":"QUFB"},"sessionId":"S1"})",
      R"({"error":{"code":-32000,"message":"x"}})",
      R"({"id":2,"error":{"code":-32601,"message":"y"}})",
  };
  const std::vector<std::string> owns = {
      R"({"id":)" + own["S1"] + R"(,"result":{"data":")" + big +
          R"("},"sessionId":"S1"})",
      R"({"id":)" + own["S2"] +
          R"(,"error":{"code":-32001,"message":"Session )"
          R"(with given id not found."}})",
      R"({"error":{"code":-32001,"message":"Session with given id not )"
      R"(found."},"id":)" +
          own["S3"] + R"(,"sessionId":"S3"})",
  };
  ASSERT_TRUE(devtools_->Push(session, agents[0]));
  ASSERT_TRUE(devtools_->Push(session, owns[0]));
  ASSERT_TRUE(devtools_->Push(session, agents[1]));
  ASSERT_TRUE(devtools_->Push(session, owns[1]));
  ASSERT_TRUE(devtools_->Push(session, agents[2]));
  ASSERT_TRUE(devtools_->Push(session, owns[2]));
  ASSERT_TRUE(devtools_->Push(session, agents[3]));
  for (const std::string& expected : agents) {
    const Frame frame = peer.ReadFrame();
    ASSERT_EQ(1, frame.opcode);
    EXPECT_TRUE(expected == frame.payload) << frame.payload.substr(0, 80);
  }
  EXPECT_EQ(-1, peer.ReadFrame(300).opcode);
}

// Only the answer to a capture the channel sent and that is still
// unanswered is dropped. A reply with a reserved id the channel did not send
// reaches the agent: an agent's message with two ids passes the judge with
// the last (base::JSONReader) while Chromium answers the first (crdtp
// dispatch.cc:210-222). So does a second reply to one capture.
TEST_F(AgentChannelCaptureTest, OnlyTheChannelsPendingIdsAreDropped) {
  StartChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 2; }));
  const std::string own =
      std::to_string(Parse(devtools_->sent()[1]).FindInt("id").value_or(0));
  const std::string foreign =
      R"({"id":-2000000000,"error":{"code":-32600,"message":"dup"}})";
  const std::string twice = R"({"id":)" + own + R"(,"result":{}})";
  ASSERT_TRUE(devtools_->Push(session, foreign));
  ASSERT_TRUE(devtools_->Push(session, twice));  // Dropped: the answer.
  ASSERT_TRUE(devtools_->Push(session, twice));  // Not asked for any more.
  EXPECT_EQ(foreign, peer.ReadFrame().payload);
  EXPECT_EQ(twice, peer.ReadFrame().payload);
  EXPECT_EQ(-1, peer.ReadFrame(300).opcode);
}

// The captures waited for are bounded (1024): past that the oldest is
// forgotten, and an answer it gets later reaches the agent.
TEST_F(AgentChannelCaptureTest, TheUnansweredCapturesAreBounded) {
  AgentChannelOptions options;
  options.capture_follow_up_ms = 0;
  options.capture_repeat_limit_ms = 0;  // One follow-up each.
  Serve(std::move(options));
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  for (int i = 0; i < 1025; ++i) {
    peer.SendFrame(1, "{\"id\":" + std::to_string(i + 1) +
                          ",\"sessionId\":\"C" + std::to_string(i) +
                          "\",\"method\":\"Page.captureScreenshot\"}");
    // One at a time, so each gets its own id in order.
    ASSERT_TRUE(WaitFor(
        [&] { return devtools_->sent().size() == size_t(2 * (i + 1)); }));
  }
  const std::string oldest =
      "{\"id\":" + std::to_string(kAgentReservedIdMax) + ",\"result\":{}}";
  const std::string newest =
      "{\"id\":" + std::to_string(kAgentReservedIdMax - 1024) +
      ",\"result\":{}}";
  ASSERT_TRUE(devtools_->Push(session, newest));
  ASSERT_TRUE(devtools_->Push(session, oldest));
  EXPECT_EQ(oldest, peer.ReadFrame().payload);
  EXPECT_EQ(-1, peer.ReadFrame(300).opcode);
}

// Each capture moves the due time: captures close together are released by
// one capture of the channel's own, sent the delay after the last.
TEST_F(AgentChannelCaptureTest, CapturesCloseTogetherShareOne) {
  StartChannel(300);
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 1; }));
  Sleep(100);
  peer.SendFrame(1, R"({"id":2,"sessionId":"S1",)"
                    R"("method":"Page.captureScreenshot"})");
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 2; }));
  // 350 ms after the first: the first's due time has passed, the second's
  // has not.
  Sleep(250);
  EXPECT_EQ(2u, devtools_->sent().size());
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 3; }, 1000));
  EXPECT_NE(std::string::npos, devtools_->sent()[2].find("\"id\":-1073741825"));
  Sleep(400);
  EXPECT_EQ(3u, devtools_->sent().size());
}

// Two child sessions each get their own.
TEST_F(AgentChannelCaptureTest, EachChildSessionHasItsOwn) {
  StartChannel();
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  peer.SendFrame(1, R"({"id":2,"sessionId":"S2",)"
                    R"("method":"Page.captureScreenshot"})");
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 4; }));
  Sleep(200);
  const std::vector<std::string> sent = devtools_->sent();
  ASSERT_EQ(4u, sent.size());
  std::set<std::string> sessions;
  std::set<int> ids;
  for (size_t i = 2; i < 4; ++i) {
    const base::DictValue own = Parse(sent[i]);
    ASSERT_NE(nullptr, own.FindString("sessionId"));
    sessions.insert(*own.FindString("sessionId"));
    ids.insert(own.FindInt("id").value_or(0));
  }
  EXPECT_EQ((std::set<std::string>{"S1", "S2"}), sessions);
  EXPECT_EQ((std::set<int>{kAgentReservedIdMax, kAgentReservedIdMax - 1}), ids);
}

// None for a capture the browser target answers itself (it has no page), a
// refused message, one that is no capture, or on the control channel.
TEST_F(AgentChannelCaptureTest, NoneWhereNoPageCaptureWasForwarded) {
  StartChannel();
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, R"({"id":1,"method":"Page.captureScreenshot"})");
  peer.SendFrame(1, R"({"id":-1073741825,"sessionId":"S1",)"
                    R"("method":"Page.captureScreenshot"})");
  EXPECT_EQ(R"({"error":{"code":-32600,"message":"Request id reserved by )"
            R"(Phi"},"id":-1073741825,"sessionId":"S1"})",
            peer.ReadFrame().payload);
  peer.SendFrame(1, R"({"id":2,"sessionId":"S1","method":"Target.)"
                    R"(createTarget","params":{"url":"about:blank"}})");
  peer.SendFrame(1, R"(not json "Page.captureScreenshot")");
  Peer control(socket_path_);
  control.Send(Upgrade("/phi-agent", "X-Phi-Token: " + token_ + "\r\n"));
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols",
            control.ReadResponse().status());
  control.SendFrame(1, R"({"id":3,"sessionId":"S1",)"
                       R"("method":"Page.captureScreenshot"})");
  ASSERT_NE(-1, control.ReadFrame().opcode);  // Its refusal.
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 2; }));
  Sleep(300);
  const std::vector<std::string> sent = devtools_->sent();
  ASSERT_EQ(2u, sent.size());
  EXPECT_EQ(R"({"id":1,"method":"Page.captureScreenshot"})", sent[0]);
  EXPECT_EQ(R"(not json "Page.captureScreenshot")", sent[1]);
}

// A connection that ends with one pending sends nothing more and frees it:
// the peer hangs up, or the framework closes the session (the task's page
// went away). A reply that comes after has no session to reach.
TEST_F(AgentChannelCaptureTest, AnEndedConnectionSendsNone) {
  StartChannel(200);
  {
    Peer peer(socket_path_);
    OpenBrowserSession(peer);
    peer.SendFrame(1, kCapture);
    ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 1; }));
    peer.Close();
    ASSERT_TRUE(WaitFor([&] { return devtools_->closed() == 1; }));
  }
  EXPECT_FALSE(devtools_->Push(1, R"({"id":1,"result":{}})"));
  Peer second(socket_path_);
  OpenBrowserSession(second);  // Session 2.
  second.SendFrame(1, kCapture);
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 2; }));
  devtools_->CloseFromFramework(2);
  EXPECT_TRUE(second.SeesEof());
  Sleep(400);
  EXPECT_EQ(2u, devtools_->sent().size());
}

// The channel stopping with one pending sends nothing.
TEST_F(AgentChannelCaptureTest, StoppingSendsNone) {
  StartChannel(200);
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 1; }));
  channel_->Stop();
  Sleep(400);
  EXPECT_EQ(1u, devtools_->sent().size());
}

// A capture sent while the page's dialog was open is not
// released by the follow-up sent then, so the
// channel sends another every 2 s while it is unanswered.
TEST_F(AgentChannelCaptureTest, AnUnansweredCaptureGetsAnotherEveryTwoSeconds) {
  StartClockedChannel();
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  Advance(peer, 0);
  ASSERT_EQ(1u, devtools_->sent().size());
  Advance(peer, 50);
  ASSERT_EQ(2u, devtools_->sent().size());
  Advance(peer, 1999);
  EXPECT_EQ(2u, devtools_->sent().size());
  Advance(peer, 1);
  ASSERT_EQ(3u, devtools_->sent().size());
  Advance(peer, 2000);
  ASSERT_EQ(4u, devtools_->sent().size());
  std::set<int> ids;
  for (size_t i = 1; i < 4; ++i) {
    const base::DictValue own = Parse(devtools_->sent()[i]);
    ASSERT_NE(nullptr, own.FindString("sessionId"));
    EXPECT_EQ("S1", *own.FindString("sessionId"));
    ids.insert(own.FindInt("id").value_or(0));
  }
  EXPECT_EQ(3u, ids.size()) << "each its own id";
}

TEST_F(AgentChannelCaptureTest, TheAnswerStopsTheFurtherCaptures) {
  StartClockedChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  Advance(peer, 0);
  Advance(peer, 50);
  Advance(peer, 2000);
  ASSERT_EQ(3u, devtools_->sent().size());
  // The framework answers all three, the channel's first.
  const std::string answer =
      R"({"id":1,"result":{"data":"QUFB"},"sessionId":"S1"})";
  for (size_t i = 1; i < 3; ++i) {
    const int own = Parse(devtools_->sent()[i]).FindInt("id").value_or(0);
    ASSERT_TRUE(devtools_->Push(
        session, "{\"id\":" + std::to_string(own) +
                     R"(,"result":{"data":"AA"},"sessionId":"S1"})"));
  }
  ASSERT_TRUE(devtools_->Push(session, answer));
  // One answer, the agent's own.
  EXPECT_EQ(answer, peer.ReadFrame().payload);
  Advance(peer, 2000);
  Advance(peer, 2000);
  EXPECT_EQ(3u, devtools_->sent().size());
}

// Answered before the first follow-up is due: that one still goes, no
// further one.
TEST_F(AgentChannelCaptureTest, ACaptureAnsweredAtOnceGetsOneFollowUpOnly) {
  StartClockedChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  Advance(peer, 0);
  // A refusal by the framework's scope, its keys sorted: an answer too.
  const std::string refusal =
      R"({"error":{"code":-32000,"message":"m"},"id":1,"sessionId":"S1"})";
  ASSERT_TRUE(devtools_->Push(session, refusal));
  EXPECT_EQ(refusal, peer.ReadFrame().payload);
  Advance(peer, 50);
  EXPECT_EQ(2u, devtools_->sent().size());
  Advance(peer, 2000);
  Advance(peer, 2000);
  EXPECT_EQ(2u, devtools_->sent().size());
}

// One after 50 ms, then every 2 s while within 30 s of the agent's.
TEST_F(AgentChannelCaptureTest, TheFurtherCapturesStopAfterThirtySeconds) {
  StartClockedChannel();
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  Advance(peer, 0);
  Advance(peer, 50);
  for (int i = 0; i < 14; ++i) {
    Advance(peer, 2000);  // The last of these at 28.05 s.
  }
  EXPECT_EQ(16u, devtools_->sent().size());
  for (int i = 0; i < 5; ++i) {
    Advance(peer, 2000);
  }
  EXPECT_EQ(16u, devtools_->sent().size());
}

// The same request id on two child sessions: each is answered for itself.
TEST_F(AgentChannelCaptureTest, TwoSessionsCapturesDoNotDisturbEachOther) {
  StartClockedChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);  // id 1 on S1.
  peer.SendFrame(1, R"({"id":1,"sessionId":"S2",)"
                    R"("method":"Page.captureScreenshot"})");
  Advance(peer, 0);
  Advance(peer, 50);
  ASSERT_EQ(4u, devtools_->sent().size());
  const std::string first = R"({"id":1,"result":{},"sessionId":"S1"})";
  ASSERT_TRUE(devtools_->Push(session, first));
  EXPECT_EQ(first, peer.ReadFrame().payload);
  Advance(peer, 2000);
  ASSERT_EQ(5u, devtools_->sent().size());
  EXPECT_NE(std::string::npos,
            devtools_->sent()[4].find(R"("sessionId":"S2")"));
  const std::string second = R"({"id":1,"result":{},"sessionId":"S2"})";
  ASSERT_TRUE(devtools_->Push(session, second));
  EXPECT_EQ(second, peer.ReadFrame().payload);
  Advance(peer, 2000);
  Advance(peer, 2000);
  EXPECT_EQ(5u, devtools_->sent().size());
}

// A child session that is gone: Chromium refuses what is sent to it from the
// root session, without a sessionId (devtools_session.cc, "Session with
// given id not found."), so the refusal of the channel's own capture is what
// says so.
TEST_F(AgentChannelCaptureTest, AGoneChildSessionGetsNoFurtherCaptures) {
  StartClockedChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  Advance(peer, 0);
  Advance(peer, 50);
  ASSERT_EQ(2u, devtools_->sent().size());
  const int own = Parse(devtools_->sent()[1]).FindInt("id").value_or(0);
  ASSERT_TRUE(
      devtools_->Push(session, "{\"id\":" + std::to_string(own) +
                                   R"(,"error":{"code":-32001,"message":)"
                                   R"("Session with given id not found."}})"));
  Advance(peer, 2000);  // The refusal is swallowed: the pong comes next.
  Advance(peer, 2000);
  EXPECT_EQ(2u, devtools_->sent().size());
}

// The connection's end stops them, whether the peer hangs up or the
// framework closes the session, also in the turn one would be due.
TEST_F(AgentChannelCaptureTest, AnEndedSessionGetsNoFurtherCaptures) {
  StartClockedChannel();
  Peer first(socket_path_);
  OpenBrowserSession(first);  // Session 1.
  first.SendFrame(1, kCapture);
  Advance(first, 0);
  Advance(first, 50);
  ASSERT_EQ(2u, devtools_->sent().size());
  clock_ms_ += 2000;
  first.Close();
  ASSERT_TRUE(WaitFor([&] { return devtools_->closed() == 1; }));

  Peer second(socket_path_);
  OpenBrowserSession(second);  // Session 2.
  second.SendFrame(1, kCapture);
  Advance(second, 0);
  Advance(second, 50);
  ASSERT_EQ(4u, devtools_->sent().size());
  clock_ms_ += 2000;
  devtools_->CloseFromFramework(2);
  EXPECT_TRUE(second.SeesEof());

  Peer third(socket_path_);
  OpenBrowserSession(third);
  Advance(third, 10000);
  EXPECT_EQ(4u, devtools_->sent().size());
}

TEST_F(AgentChannelCaptureTest, StoppingSendsNoFurtherCapture) {
  StartClockedChannel();
  Peer peer(socket_path_);
  OpenBrowserSession(peer);
  peer.SendFrame(1, kCapture);
  Advance(peer, 0);
  Advance(peer, 50);
  ASSERT_EQ(2u, devtools_->sent().size());
  clock_ms_ += 2000;
  channel_->Stop();
  EXPECT_EQ(2u, devtools_->sent().size());
}

}  // namespace
}  // namespace phi_client
