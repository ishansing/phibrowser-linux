// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent channel with agent tasks: the task verbs answered
// by the UI thread, the list and the page route cut down to a capability's
// tasks, and the framework's session scope pushed to every session.

#include <chrome/browser/phinomenon/phi_framework/phi_framework_api.h>

#include <stdlib.h>

#include <algorithm>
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
#include <utility>
#include <vector>

#include "client/agent_channel.h"
#include "client/agent_task_host.h"
#include "client/agent_verbs.h"
#include "client/test/agent_peer.h"
#include "client/test/fake_ui_poster.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using agent_test::Frame;
using agent_test::Get;
using agent_test::Peer;
using agent_test::Response;
using agent_test::Upgrade;
using agent_test::WaitFor;

// The framework's DevTools transport with its session scope, answering as
// the real one does (phi_devtools_transport.h:46-97): Target.attachToTarget
// of a target whose window is outside the session's scope answers
// {"error":{"code":-32602,"message":"No target with given id found"}}, the
// browser target is always in scope, an unknown id is outside every scope.
// It is told the scope only through SetSessionScope.
class ScopedDevTools : public AgentDevTools {
 public:
  // Target id -> its Browser's window.
  std::map<std::string, int64_t> windows = {{"T7", 7},
                                            {"T8", 8},
                                            {"U1", 1},
                                            {"BROWSER", 0}};

  uint64_t OpenSession(const char* target_id,
                       phi_framework::PhiDevToolsClient* client) override {
    std::lock_guard<std::mutex> lock(mutex_);
    opened_.push_back(target_id);
    const uint64_t id = next_++;
    clients_[id] = client;
    scopes_[id];  // Every session starts with the empty scope.
    return id;
  }
  void SendMessage(uint64_t session, const char* json, size_t length) override {
    const std::string message(json, length);
    phi_framework::PhiDevToolsClient* client = nullptr;
    std::string reply;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      sent_.push_back(message);
      client = clients_.count(session) ? clients_[session] : nullptr;
      reply = Answer(session, message);
    }
    if (client) {
      client->OnDevToolsMessage(session, reply.data(), reply.size());
    }
  }
  void CloseSession(uint64_t session) override {
    std::lock_guard<std::mutex> lock(mutex_);
    clients_.erase(session);
  }
  bool DiscoveryJson(const char* path, std::string* out) override {
    std::lock_guard<std::mutex> lock(mutex_);
    ++discoveries_;
    *out = list_doc;
    return true;
  }
  void SetSessionScope(uint64_t session,
                       const int64_t* scope,
                       int count) override {
    std::lock_guard<std::mutex> lock(mutex_);
    scopes_[session] = std::vector<int64_t>(scope, scope + count);
    ++scope_calls_;
  }

  std::vector<std::string> opened() {
    std::lock_guard<std::mutex> lock(mutex_);
    return opened_;
  }
  std::vector<std::string> sent() {
    std::lock_guard<std::mutex> lock(mutex_);
    return sent_;
  }
  std::optional<std::vector<int64_t>> scope(uint64_t session) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = scopes_.find(session);
    return it == scopes_.end()
               ? std::nullopt
               : std::optional<std::vector<int64_t>>(it->second);
  }
  int scope_calls() {
    std::lock_guard<std::mutex> lock(mutex_);
    return scope_calls_;
  }
  int discoveries() {
    std::lock_guard<std::mutex> lock(mutex_);
    return discoveries_;
  }

  std::string list_doc =
      R"([{"id":"T7","type":"page","url":"file:///agent"},)"
      R"({"id":"U1","type":"page","url":"file:///user"},)"
      R"({"id":"W1","type":"service_worker","url":"file:///sw"}])";

 private:
  // A naive reading of the two fields the fake needs.
  static std::string Field(const std::string& message, const char* key) {
    const std::string marker = std::string("\"") + key + "\":";
    size_t at = message.find(marker);
    if (at == std::string::npos) {
      return "";
    }
    at += marker.size();
    if (message[at] == '"') {
      return message.substr(at + 1, message.find('"', at + 1) - at - 1);
    }
    return message.substr(at, message.find_first_of(",}", at) - at);
  }
  std::string Answer(uint64_t session, const std::string& message) {
    const std::string id = Field(message, "id");
    if (Field(message, "method") != "Target.attachToTarget") {
      return "{\"id\":" + id + ",\"result\":{}}";
    }
    const std::string target = Field(message, "targetId");
    auto window = windows.find(target);
    const std::vector<int64_t>& scope = scopes_[session];
    const bool in_scope =
        window != windows.end() &&
        (target == "BROWSER" ||
         std::find(scope.begin(), scope.end(), window->second) != scope.end());
    if (!in_scope) {
      return "{\"id\":" + id +
             ",\"error\":{\"code\":-32602,\"message\":\"No target with given "
             "id found\"}}";
    }
    return "{\"id\":" + id + ",\"result\":{\"sessionId\":\"S-" + target +
           "\"}}";
  }

  std::mutex mutex_;
  std::vector<std::string> opened_;
  std::vector<std::string> sent_;
  std::map<uint64_t, phi_framework::PhiDevToolsClient*> clients_;
  std::map<uint64_t, std::vector<int64_t>> scopes_;
  int scope_calls_ = 0;
  int discoveries_ = 0;
  uint64_t next_ = 1;
};

// The UI thread's side, run by the test's thread: it records what it was
// asked and replies at once or when the test says.
class FakeTaskHost : public AgentTaskHost {
 public:
  struct Call {
    AgentPrincipal principal;
    std::string type;
    std::string payload;
    Reply reply;
  };

  void RunAgentVerb(const AgentPrincipal& principal,
                    const std::string& type,
                    const std::string& payload_json,
                    Reply reply) override {
    calls.push_back({principal, type, payload_json, reply});
    if (answer_at_once) {
      reply(AgentVerbResult::Ok(R"({"answered":")" + type + "\"}"));
    }
  }
  std::vector<bool> AgentTargetsVisible(
      const std::string& owner,
      const std::vector<AgentTargetRef>& targets) override {
    asked_owner = owner;
    asked = targets;
    std::vector<bool> out;
    out.reserve(targets.size());
    for (const AgentTargetRef& target : targets) {
      out.push_back(visible.count(target.id) != 0);
    }
    return out;
  }
  void SetAgentTaskObserver(AgentTaskObserver* o) override {
    observer = o;
    if (observer) {
      observer->OnAgentTasksChanged(snapshot);
    }
  }
  void Publish(AgentTaskSnapshot next) {
    snapshot = std::move(next);
    if (observer) {
      observer->OnAgentTasksChanged(snapshot);
    }
  }

  // Answers every verb not answered at once, in order.
  void ReplyAll() {
    for (Call& call : calls) {
      if (!answer_at_once) {
        call.reply(AgentVerbResult::Ok(R"({"answered":")" + call.type + "\"}"));
      }
    }
  }

  bool answer_at_once = true;
  std::vector<Call> calls;
  std::set<std::string> visible;
  std::string asked_owner;
  std::vector<AgentTargetRef> asked;
  AgentTaskObserver* observer = nullptr;
  AgentTaskSnapshot snapshot;
};

class AgentChannelTasksTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-agent-tasks-XXXXXX";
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

  void StartChannel(AgentChannelOptions options = {}, bool with_poster = true) {
    channel_ = std::make_unique<AgentChannel>(std::move(options));
    if (with_poster) {
      channel_->SetUiPoster(&poster_);
    }
    channel_->SetTaskHost(&host_);
    ASSERT_TRUE(channel_->Start(devtools_, root_ + "/data", root_ + "/run"));
    channel_->SetSwitch(true);
    std::ifstream pointer(root_ + "/data/CDPAgentSocket");
    std::getline(pointer, socket_path_);
    std::getline(pointer, token_);
  }
  std::string TokenHeader() const { return "X-Phi-Token: " + token_ + "\r\n"; }

  // The UI thread's turns: the poster's clock advances by its poll, until
  // `done` holds or about two seconds of real time passed.
  template <typename Condition>
  bool TurnUntil(Condition done) {
    return WaitFor([&] {
      poster_.Advance(20);
      return done();
    });
  }
  // A frame, while the UI thread keeps turning.
  Frame FrameWhileTurning(Peer& peer) {
    Frame frame;
    WaitFor([&] {
      poster_.Advance(20);
      frame = peer.ReadFrame(5);
      return frame.opcode != -1;
    });
    return frame;
  }
  Response ResponseWhileTurning(Peer& peer) {
    // The response comes once the UI thread answered; the peer reads
    // after a few turns.
    TurnUntil([this] { return !host_.asked_owner.empty(); });
    for (int i = 0; i < 20; ++i) {
      poster_.Advance(20);
    }
    return peer.ReadResponse();
  }
  std::string Capability(Peer& peer) {
    peer.Send(Upgrade("/phi-agent", TokenHeader() + "X-Phi-Protocol: 2\r\n"));
    const Response response = peer.ReadResponse();
    const size_t at = response.head.find("X-Phi-Agent-Capability: ");
    return at == std::string::npos ? "" : response.head.substr(at + 24, 64);
  }
  uint64_t OpenBrowserSession(Peer& peer) {
    peer.Send(Upgrade("/devtools/browser/x", TokenHeader()));
    const Response response = peer.ReadResponse();
    EXPECT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
    return devtools_->opened().size();  // Session ids count from 1.
  }
  // `capability`'s tasks and windows, as the UI thread publishes them.
  void PublishTask(const std::string& capability,
                   std::vector<int64_t> windows,
                   std::vector<std::string> tasks = {"t1"}) {
    AgentTaskSnapshot snapshot;
    snapshot.windows[capability] = std::move(windows);
    snapshot.tasks[capability] = std::move(tasks);
    host_.Publish(snapshot);
  }
  // The capability of this launch, from a control upgrade of its own.
  std::string LaunchCapability() {
    Peer peer(socket_path_);
    return Capability(peer);
  }

  std::string root_;
  std::string socket_path_;
  std::string token_;
  FakeUiPoster poster_;
  FakeTaskHost host_;
  std::shared_ptr<ScopedDevTools> devtools_ =
      std::make_shared<ScopedDevTools>();
  std::unique_ptr<AgentChannel> channel_;
};

// --- The task verbs -------------------------------------------------------

TEST_F(AgentChannelTasksTest, ATaskVerbIsAnsweredByTheUiThread) {
  StartChannel();
  Peer peer(socket_path_);
  const std::string capability = Capability(peer);
  ASSERT_EQ(64u, capability.size());
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.list","payload":{}})");
  const Frame frame = FrameWhileTurning(peer);
  EXPECT_EQ(R"({"id":1,"ok":true,"result":{"answered":"agentSpace.list"}})",
            frame.payload);
  ASSERT_EQ(1u, host_.calls.size());
  EXPECT_EQ("agentSpace.list", host_.calls[0].type);
  EXPECT_EQ(capability, host_.calls[0].principal.capability_id);
  EXPECT_EQ(2, host_.calls[0].principal.protocol);
}

// Each connection is named to the UI thread by
// a number of its own (the drive context's tag).
TEST_F(AgentChannelTasksTest, EachConnectionHasANumberOfItsOwn) {
  StartChannel();
  Peer first(socket_path_);
  Capability(first);
  first.SendFrame(1, R"({"id":1,"type":"agentSpace.list","payload":{}})");
  FrameWhileTurning(first);
  Peer second(socket_path_);
  Capability(second);
  second.SendFrame(1, R"({"id":1,"type":"agentSpace.list","payload":{}})");
  FrameWhileTurning(second);
  first.SendFrame(1, R"({"id":2,"type":"agentSpace.list","payload":{}})");
  FrameWhileTurning(first);
  ASSERT_EQ(3u, host_.calls.size());
  EXPECT_NE(0u, host_.calls[0].principal.connection);
  EXPECT_NE(host_.calls[0].principal.connection,
            host_.calls[1].principal.connection);
  EXPECT_EQ(host_.calls[0].principal.connection,
            host_.calls[2].principal.connection);
}

TEST_F(AgentChannelTasksTest, EveryTaskRowGoesToTheUiThread) {
  StartChannel();
  Peer peer(socket_path_);
  Capability(peer);
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.create",)"
                    R"("payload":{"taskId":"t"}})");
  peer.SendFrame(1, R"({"id":2,"type":"agentSpace.complete",)"
                    R"("payload":{"taskId":"t"}})");
  peer.SendFrame(1, R"({"id":3,"type":"agentSpace.ping",)"
                    R"("payload":{"taskId":"t"}})");
  for (int i = 0; i < 3; ++i) {
    EXPECT_NE(-1, FrameWhileTurning(peer).opcode);
  }
  ASSERT_EQ(3u, host_.calls.size());
  EXPECT_EQ("agentSpace.create", host_.calls[0].type);
  EXPECT_EQ(R"({"taskId":"t"})", host_.calls[0].payload);
  EXPECT_EQ("agentSpace.complete", host_.calls[1].type);
  EXPECT_EQ("agentSpace.ping", host_.calls[2].type);
}

TEST_F(AgentChannelTasksTest, APingWithoutATaskIsStillAnsweredHere) {
  StartChannel();
  Peer peer(socket_path_);
  Capability(peer);
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.ping","payload":{}})");
  // No UI turn: answered by the I/O thread.
  EXPECT_EQ(R"({"id":1,"ok":true,"result":{}})", peer.ReadFrame().payload);
  EXPECT_TRUE(host_.calls.empty());
}

TEST_F(AgentChannelTasksTest, ALaterAnswerKeepsTheOrderOfTheMessages) {
  StartChannel();
  host_.answer_at_once = false;
  Peer peer(socket_path_);
  Capability(peer);
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.create",)"
                    R"("payload":{"taskId":"t"}})");
  peer.SendFrame(1, R"({"id":2,"type":"agentSpace.ping","payload":{}})");
  ASSERT_TRUE(TurnUntil([this] { return host_.calls.size() == 1; }));
  // The ping, answerable at once, waits behind the create.
  EXPECT_EQ(-1, peer.ReadFrame(100).opcode);
  host_.calls[0].reply(AgentVerbResult::Ok(R"({"windowId":7})"));
  EXPECT_EQ(R"({"id":1,"ok":true,"result":{"windowId":7}})",
            peer.ReadFrame().payload);
  EXPECT_EQ(R"({"id":2,"ok":true,"result":{}})", peer.ReadFrame().payload);
}

TEST_F(AgentChannelTasksTest, AnAnswerTheUiThreadNeverGivesTimesOut) {
  AgentChannelOptions options;
  options.ui_call_timeout_ms = 150;
  options.create_timeout_ms = 300;
  StartChannel(std::move(options));
  host_.answer_at_once = false;
  Peer peer(socket_path_);
  Capability(peer);
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.list","payload":{}})");
  Frame frame = peer.ReadFrame();
  EXPECT_EQ(R"({"error":{"code":"timeout"},"id":1,"ok":false})", frame.payload);
  peer.SendFrame(1, R"({"id":2,"type":"agentSpace.create",)"
                    R"("payload":{"taskId":"t"}})");
  // Not before create's own, longer, limit.
  EXPECT_EQ(-1, peer.ReadFrame(150).opcode);
  frame = peer.ReadFrame();
  EXPECT_EQ(R"({"error":{"code":"timeout"},"id":2,"ok":false})", frame.payload);
  // A reply that comes after the timeout is dropped.
  ASSERT_TRUE(TurnUntil([this] { return host_.calls.size() == 2; }));
  host_.calls[1].reply(AgentVerbResult::Ok());
  peer.SendFrame(1, R"({"id":3,"type":"agentSpace.ping","payload":{}})");
  EXPECT_EQ(R"({"id":3,"ok":true,"result":{}})", peer.ReadFrame().payload);
}

// A reply that comes after its verb timed out is not the answer to the
// next verb that waits on the same connection.
TEST_F(AgentChannelTasksTest, ALateReplyIsNeverTheNextVerbsAnswer) {
  AgentChannelOptions options;
  options.ui_call_timeout_ms = 150;
  StartChannel(std::move(options));
  host_.answer_at_once = false;
  Peer peer(socket_path_);
  Capability(peer);
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.list","payload":{}})");
  EXPECT_EQ(R"({"error":{"code":"timeout"},"id":1,"ok":false})",
            peer.ReadFrame().payload);
  peer.SendFrame(1, R"({"id":2,"type":"agentSpace.list","payload":{}})");
  ASSERT_TRUE(TurnUntil([this] { return host_.calls.size() == 2; }));
  host_.calls[0].reply(AgentVerbResult::Ok(R"({"which":1})"));
  host_.calls[1].reply(AgentVerbResult::Ok(R"({"which":2})"));
  EXPECT_EQ(R"({"id":2,"ok":true,"result":{"which":2}})",
            peer.ReadFrame().payload);
}

TEST_F(AgentChannelTasksTest, WithoutAUiPosterATaskVerbIsInternal) {
  StartChannel({}, /*with_poster=*/false);
  Peer peer(socket_path_);
  Capability(peer);
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.list","payload":{}})");
  EXPECT_EQ(R"({"error":{"code":"internal"},"id":1,"ok":false})",
            peer.ReadFrame().payload);
}

TEST_F(AgentChannelTasksTest, TheUiThreadIsPolledOnlyWhileTheSwitchIsOn) {
  AgentChannel channel;
  channel.SetUiPoster(&poster_);
  EXPECT_EQ(0u, poster_.pending());
  channel.SetSwitch(true);
  EXPECT_EQ(1u, poster_.pending());
  poster_.Advance(20);
  EXPECT_EQ(1u, poster_.pending());  // Re-armed: it polls.
  channel.SetSwitch(false);
  poster_.Advance(20);
  EXPECT_EQ(0u, poster_.pending());  // Released: the poll stops.
}

TEST_F(AgentChannelTasksTest, CapabilitiesNameTheCapabilitysTasks) {
  StartChannel();
  const std::string capability = LaunchCapability();
  PublishTask(capability, {7}, {"t1", "t2"});
  Peer peer(socket_path_);
  Capability(peer);
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.capabilities"})");
  EXPECT_NE(std::string::npos,
            peer.ReadFrame().payload.find(R"("tasks":["t1","t2"])"));
}

// --- Events -----------------------------------------------------------------

// Windows PushEvent (phi_control_server.cc:1514-1530): one event, the wire's
// two spellings; the skill reads both (cdp.mjs:756-768).
TEST_F(AgentChannelTasksTest, AnEventReachesTheOwnersControlConnections) {
  StartChannel();
  Peer two(socket_path_);
  const std::string capability = Capability(two);
  Peer one(socket_path_);
  one.Send(Upgrade("/phi-agent", TokenHeader()));
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols", one.ReadResponse().status());
  channel_->OnAgentEvent(capability, "agentSpace.ownershipChanged",
                         R"({"owner":"user","taskId":"t \"1\""})");
  EXPECT_EQ(
      R"({"event":"agentSpace.ownershipChanged","payload":{"owner":"user","taskId":"t \"1\""}})",
      two.ReadFrame().payload);
  EXPECT_EQ(
      R"({"event":"agentSpace.ownershipChanged","payloadJson":"{\"owner\":\"user\",\"taskId\":\"t \\\"1\\\"\"}"})",
      one.ReadFrame().payload);
}

// Mac broadcastToTaskDriver (AgentSpaceManager.swift:1554-1559), Windows
// EventAudience (phi_control_server.h:117-123): another capability's event
// reaches no connection, and a CDP session never gets one.
TEST_F(AgentChannelTasksTest, AnEventReachesNobodyElse) {
  StartChannel();
  Peer control(socket_path_);
  const std::string capability = Capability(control);
  Peer cdp(socket_path_);
  OpenBrowserSession(cdp);
  channel_->OnAgentEvent(std::string(64, 'x'), "agentSpace.ownershipChanged",
                         R"({"owner":"user","taskId":"t1"})");
  EXPECT_EQ(-1, control.ReadFrame(200).opcode);
  channel_->OnAgentEvent(capability, "agentSpace.ownershipChanged",
                         R"({"owner":"agent","taskId":"t1"})");
  EXPECT_NE(std::string::npos,
            control.ReadFrame().payload.find(R"("owner":"agent")"));
  EXPECT_EQ(-1, cdp.ReadFrame(200).opcode);
}

// Windows answers a verb after the event it caused
// (phi_verbs_lifecycle.cc:361): the event, queued with the UI thread's
// answers, goes out before a verb answered later.
TEST_F(AgentChannelTasksTest, AnEventGoesBeforeALaterAnswer) {
  host_.answer_at_once = false;
  StartChannel();
  Peer peer(socket_path_);
  const std::string capability = Capability(peer);
  peer.SendFrame(
      1, R"({"id":1,"type":"agentSpace.takeover","payload":{"taskId":"t1"}})");
  ASSERT_TRUE(TurnUntil([this] { return !host_.calls.empty(); }));
  channel_->OnAgentEvent(capability, "agentSpace.ownershipChanged",
                         R"({"owner":"agent","taskId":"t1"})");
  host_.ReplyAll();
  EXPECT_NE(std::string::npos,
            FrameWhileTurning(peer).payload.find(R"("event")"));
  EXPECT_EQ(R"({"id":1,"ok":true,"result":{"answered":"agentSpace.takeover"}})",
            FrameWhileTurning(peer).payload);
}

// --- What the agent sees ---------------------------------------------------

TEST_F(AgentChannelTasksTest, WithoutATaskTheListIsEmptyAndNobodyIsAsked) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Get("/json/list", TokenHeader()));
  const Response response = peer.ReadResponse();
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
  EXPECT_EQ("[]", response.body);
  EXPECT_TRUE(host_.asked_owner.empty());
}

TEST_F(AgentChannelTasksTest, TheListHasOnlyThePagesTheUiThreadAdmits) {
  StartChannel();
  const std::string capability = LaunchCapability();
  PublishTask(capability, {7});
  host_.visible = {"T7"};
  Peer peer(socket_path_);
  peer.Send(Get("/json/list", TokenHeader()));
  const Response response = ResponseWhileTurning(peer);
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
  EXPECT_EQ(R"([{"id":"T7","type":"page","url":"file:///agent"}])",
            response.body);
  EXPECT_EQ(capability, host_.asked_owner);
  ASSERT_EQ(3u, host_.asked.size());
  EXPECT_EQ("U1", host_.asked[1].id);
  EXPECT_EQ("service_worker", host_.asked[2].type);
}

TEST_F(AgentChannelTasksTest, AListTheUiThreadNeverAnswersShowsNothing) {
  AgentChannelOptions options;
  options.ui_call_timeout_ms = 150;
  StartChannel(std::move(options));
  PublishTask(LaunchCapability(), {7});
  host_.visible = {"T7"};
  Peer peer(socket_path_);
  peer.Send(Get("/json", TokenHeader()));
  // Nobody turns the UI thread: after the limit, fail closed.
  const Response response = peer.ReadResponse();
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
  EXPECT_EQ("[]", response.body);
}

TEST_F(AgentChannelTasksTest, WithNobodyToAskTheListOfATaskIsEmpty) {
  StartChannel({}, /*with_poster=*/false);
  PublishTask("any", {7});
  // The launch's capability, as the UI thread would publish it.
  Peer control(socket_path_);
  PublishTask(Capability(control), {7});
  Peer peer(socket_path_);
  peer.Send(Get("/json/list", TokenHeader()));
  const Response response = peer.ReadResponse();
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
  EXPECT_EQ("[]", response.body);
}

// The switch going off cuts a connection that was let in, also one whose
// answer waits for the UI thread.
TEST_F(AgentChannelTasksTest, TheSwitchGoingOffCutsARequestWaitingForTheUi) {
  StartChannel();
  PublishTask(LaunchCapability(), {7});
  Peer peer(socket_path_);
  peer.Send(Get("/json/list", TokenHeader()));
  // Nobody turns the UI thread: the list waits.
  EXPECT_EQ(-1, peer.ReadFrame(200).opcode);
  channel_->SetSwitch(false);
  EXPECT_TRUE(peer.ClosedSilently(2000));
}

// The six download verbs go to the UI thread like every task
// verb, and any other action name is no verb at all. They are refused where
// every verb is: off, the switch cuts the connection and
// nothing more reaches the UI thread.
TEST_F(AgentChannelTasksTest,
       ADownloadVerbReachesTheUiThreadOnlyWithTheSwitchOn) {
  StartChannel();
  Peer peer(socket_path_);
  Capability(peer);
  const char* verbs[] = {"list", "get", "pause", "resume", "cancel", "remove"};
  int id = 0;
  for (const char* verb : verbs) {
    peer.SendFrame(1, R"({"id":)" + std::to_string(++id) +
                          R"(,"type":"agentSpace.downloads.)" + verb +
                          R"(","payload":{"taskId":"t","guid":"g"}})");
    EXPECT_NE(-1, FrameWhileTurning(peer).opcode) << verb;
  }
  ASSERT_EQ(6u, host_.calls.size());
  EXPECT_EQ("agentSpace.downloads.list", host_.calls[0].type);
  EXPECT_EQ("agentSpace.downloads.remove", host_.calls[5].type);
  for (const char* verb : {"open", "show"}) {
    peer.SendFrame(1, R"({"id":)" + std::to_string(++id) +
                          R"(,"type":"agentSpace.downloads.)" + verb +
                          R"(","payload":{"taskId":"t","guid":"g"}})");
    EXPECT_NE(std::string::npos,
              FrameWhileTurning(peer).payload.find("unknown_verb"))
        << verb;
  }
  EXPECT_EQ(6u, host_.calls.size());
  channel_->SetSwitch(false);
  peer.TrySend(
      Peer::MaskedFrame(1, R"({"id":9,"type":"agentSpace.downloads.cancel",)"
                           R"("payload":{"taskId":"t","guid":"g"}})"));
  EXPECT_TRUE(peer.ClosedSilently(2000));
  EXPECT_EQ(6u, host_.calls.size());
}

TEST_F(AgentChannelTasksTest, APageOfATaskOpensScopedToTheTasks) {
  StartChannel();
  PublishTask(LaunchCapability(), {7});
  host_.visible = {"T7"};
  Peer peer(socket_path_);
  peer.Send(Upgrade("/devtools/page/T7", TokenHeader()));
  const Response response = ResponseWhileTurning(peer);
  EXPECT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
  ASSERT_EQ(std::vector<std::string>{"T7"}, devtools_->opened());
  ASSERT_EQ(1u, host_.asked.size());
  EXPECT_EQ("T7", host_.asked[0].id);
  EXPECT_EQ(std::vector<int64_t>{7}, devtools_->scope(1));
}

TEST_F(AgentChannelTasksTest, APageTheUiThreadDoesNotAdmitIs404) {
  StartChannel();
  PublishTask(LaunchCapability(), {7});
  host_.visible = {"T7"};
  Peer peer(socket_path_);
  peer.Send(Upgrade("/devtools/page/U1", TokenHeader()));
  const Response response = ResponseWhileTurning(peer);
  EXPECT_EQ("HTTP/1.1 404 Not Found", response.status());
  EXPECT_TRUE(devtools_->opened().empty());
}

TEST_F(AgentChannelTasksTest, WithoutATaskNoPageIsAskedFor) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Upgrade("/devtools/page/T7", TokenHeader()));
  EXPECT_EQ("HTTP/1.1 404 Not Found", peer.ReadResponse().status());
  EXPECT_TRUE(host_.asked_owner.empty());
  EXPECT_TRUE(devtools_->opened().empty());
}

TEST_F(AgentChannelTasksTest, TheScopeFollowsTheTasksInEveryOpenSession) {
  StartChannel();
  const std::string capability = LaunchCapability();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  ASSERT_EQ(1u, session);
  EXPECT_EQ(std::vector<int64_t>{}, devtools_->scope(session));
  PublishTask(capability, {7, 8});
  EXPECT_TRUE(WaitFor([&] {
    return devtools_->scope(session) == std::vector<int64_t>({7, 8});
  }));
  PublishTask(capability, {8});
  EXPECT_TRUE(WaitFor(
      [&] { return devtools_->scope(session) == std::vector<int64_t>({8}); }));
  host_.Publish(AgentTaskSnapshot());
  EXPECT_TRUE(WaitFor(
      [&] { return devtools_->scope(session) == std::vector<int64_t>(); }));
  // Another capability's tasks are not this session's.
  PublishTask("someone-else", {9});
  WaitFor([&] { return devtools_->scope_calls() >= 5; });
  EXPECT_EQ(std::vector<int64_t>{}, devtools_->scope(session));
}

// Windows has one capability for every
// admitted connection, phi_control_dispatcher.h:77-91): a scope of the user's
// windows the agent named, with no task of its own, is every session's, a
// page session's and a browser session's alike; a later change reaches
// both. A guard: the channel once took the windows per capability.
TEST_F(AgentChannelTasksTest, ANamedScopeIsEverySessionsAlike) {
  StartChannel();
  const std::string capability = LaunchCapability();
  AgentTaskSnapshot named;
  named.windows[capability] = {100};
  host_.Publish(named);
  host_.visible = {"U1"};
  // The snapshot reached the I/O thread before the next connection.
  WaitFor([&] { return false; }, 50);
  Peer browser(socket_path_);
  const uint64_t first = OpenBrowserSession(browser);
  Peer page(socket_path_);
  page.Send(Upgrade("/devtools/page/U1", TokenHeader()));
  EXPECT_EQ("HTTP/1.1 101 Switching Protocols",
            ResponseWhileTurning(page).status());
  const uint64_t second = devtools_->opened().size();
  ASSERT_EQ(2u, second);
  EXPECT_EQ(std::vector<int64_t>{100}, devtools_->scope(first));
  EXPECT_EQ(std::vector<int64_t>{100}, devtools_->scope(second));
  named.windows[capability] = {100, 500};
  host_.Publish(named);
  EXPECT_TRUE(WaitFor([&] {
    return devtools_->scope(first) == std::vector<int64_t>({100, 500}) &&
           devtools_->scope(second) == std::vector<int64_t>({100, 500});
  }));
}

TEST_F(AgentChannelTasksTest, ANewSessionIsScopedBeforeItsFirstMessage) {
  StartChannel();
  PublishTask(LaunchCapability(), {7});
  // The snapshot reached the I/O thread before the next connection.
  WaitFor([&] { return false; }, 50);
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  EXPECT_EQ(std::vector<int64_t>{7}, devtools_->scope(session));
}

TEST_F(AgentChannelTasksTest, TheFrameworksScopeRefusesWhatIsNotATasks) {
  StartChannel();
  PublishTask(LaunchCapability(), {7});
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  ASSERT_TRUE(WaitFor(
      [&] { return devtools_->scope(session) == std::vector<int64_t>{7}; }));
  const auto attach = [&](int id, const std::string& target) {
    peer.SendFrame(1, "{\"id\":" + std::to_string(id) +
                          ",\"method\":\"Target.attachToTarget\",\"params\":{"
                          "\"targetId\":\"" +
                          target + "\",\"flatten\":true}}");
    return peer.ReadFrame().payload;
  };
  EXPECT_EQ(R"({"id":1,"result":{"sessionId":"S-T7"}})", attach(1, "T7"));
  const std::string refused =
      R"("error":{"code":-32602,"message":"No target with given id found"})";
  EXPECT_NE(std::string::npos, attach(2, "U1").find(refused));
  EXPECT_NE(std::string::npos, attach(3, "nope").find(refused));
  // The browser target's own id: the framework admits it.
  EXPECT_EQ(R"({"id":4,"result":{"sessionId":"S-BROWSER"}})",
            attach(4, "BROWSER"));
  // The channel judged none of them: all four reached the framework.
  EXPECT_EQ(4u, devtools_->sent().size());
}

TEST_F(AgentChannelTasksTest, CreateTargetIsRefusedInATasksPageSession) {
  StartChannel();
  PublishTask(LaunchCapability(), {7});
  host_.visible = {"T7"};
  Peer peer(socket_path_);
  peer.Send(Upgrade("/devtools/page/T7", TokenHeader()));
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols",
            ResponseWhileTurning(peer).status());
  peer.SendFrame(1, R"({"id":9,"method":"Target.createTarget",)"
                    R"("params":{"url":"file:///x"}})");
  EXPECT_EQ(
      R"({"error":{"code":-32000,"message":"Not allowed in this session"},)"
      R"("id":9})",
      peer.ReadFrame().payload);
  EXPECT_TRUE(devtools_->sent().empty());
}

// On a task's page session a capture has no sessionId; the
// channel's own follows it on the same session, without one, and the
// framework's answer to it never reaches the peer.
TEST_F(AgentChannelTasksTest, ACaptureOnAPageSessionIsFollowedUnseen) {
  StartChannel();
  PublishTask(LaunchCapability(), {7});
  host_.visible = {"T7"};
  Peer peer(socket_path_);
  peer.Send(Upgrade("/devtools/page/T7", TokenHeader()));
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols",
            ResponseWhileTurning(peer).status());
  const std::string capture =
      R"({"id":5,"method":"Page.captureScreenshot","params":{}})";
  peer.SendFrame(1, capture);
  EXPECT_EQ(R"({"id":5,"result":{}})", peer.ReadFrame().payload);
  ASSERT_TRUE(WaitFor([&] { return devtools_->sent().size() == 2; }));
  EXPECT_EQ(capture, devtools_->sent()[0]);
  EXPECT_EQ(R"({"id":-1073741825,"method":"Page.captureScreenshot",)"
            R"("params":{"format":"png","fromSurface":false}})",
            devtools_->sent()[1]);
  EXPECT_EQ(-1, peer.ReadFrame(300).opcode);
}

}  // namespace
}  // namespace phi_client
