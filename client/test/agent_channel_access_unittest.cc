// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The agent channel while "Allow agents to control Phi" is off: a
// connection that passed the token is held while the UI
// thread asks the user, and goes on or is refused by the answer (Windows
// AuthorizeAgentPeerOnUi, phi_control_dispatcher.cc:335-441).

#include <chrome/browser/phinomenon/phi_framework/phi_framework_api.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/poll.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "client/agent_access_host.h"
#include "client/agent_channel.h"
#include "client/test/agent_peer.h"
#include "client/test/fake_ui_poster.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using agent_test::Get;
using agent_test::Peer;
using agent_test::Response;
using agent_test::Upgrade;
using agent_test::WaitFor;

constexpr char kOffText[] =
    "Phi refused this connection: agent control is off. Turn on "
    "\"Allow agents to control Phi (CDP)\" in Settings > Developer.\n";
constexpr char kVersion[] = R"({"Browser":"Phi/1.0"})";

// The framework's DevTools transport, recorded. A session to a target that
// does not exist is reported closed on the UI thread (phi_framework_api.h:
// 1978-2005); the test raises that from its own thread, the "UI thread".
class FakeDevTools : public AgentDevTools {
 public:
  uint64_t OpenSession(const char* target_id,
                       phi_framework::PhiDevToolsClient* client) override {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t id = next_++;
    targets_[id] = target_id ? target_id : "";
    clients_[id] = client;
    return id;
  }
  void SendMessage(uint64_t, const char*, size_t) override {}
  void CloseSession(uint64_t session) override {
    std::lock_guard<std::mutex> lock(mutex_);
    clients_.erase(session);
    ++closed_;
  }
  bool DiscoveryJson(const char*, std::string* out) override {
    *out = kVersion;
    return true;
  }
  void SetSessionScope(uint64_t, const int64_t*, int) override {}

  // The sessions opened on a target other than the browser's ("").
  std::vector<uint64_t> UnknownTargetSessions() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<uint64_t> ids;
    for (const auto& [id, target] : targets_) {
      if (!target.empty()) {
        ids.push_back(id);
      }
    }
    return ids;
  }
  int BrowserSessions() {
    std::lock_guard<std::mutex> lock(mutex_);
    int count = 0;
    for (const auto& [id, target] : targets_) {
      count += target.empty() ? 1 : 0;
    }
    return count;
  }
  // As the framework reports an unknown target: on the UI thread, while the
  // session is open. False when it is not (closed already).
  bool ReportClosed(uint64_t session) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = clients_.find(session);
    if (it == clients_.end()) {
      return false;
    }
    it->second->OnDevToolsSessionClosed(session);
    return true;
  }

 private:
  std::mutex mutex_;
  std::map<uint64_t, std::string> targets_;
  std::map<uint64_t, phi_framework::PhiDevToolsClient*> clients_;
  int closed_ = 0;
  uint64_t next_ = 1;
};

// The UI thread's side: records the questions and withdrawals; the test
// answers.
class FakeAccessHost : public AgentAccessHost {
 public:
  struct Ask {
    AgentAccessRequest request;
    Reply reply;
  };
  void AskAgentAccess(const AgentAccessRequest& request, Reply reply) override {
    asks.push_back({request, std::move(reply)});
  }
  void WithdrawAgentAccess(uint64_t id) override { withdrawn.push_back(id); }

  std::vector<Ask> asks;
  std::vector<uint64_t> withdrawn;
};

// True when nothing arrives on the peer's socket for `ms`.
bool QuietFor(Peer& peer, int ms) {
  pollfd p = {peer.fd(), POLLIN, 0};
  return poll(&p, 1, ms) == 0;
}

class AgentChannelAccessTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-agent-access-XXXXXX";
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

  void StartChannel(AgentChannelOptions options = {}) {
    channel_ = std::make_unique<AgentChannel>(std::move(options));
    channel_->SetUiPoster(&poster_);
    channel_->SetAccessHost(&host_);
    ASSERT_TRUE(channel_->Start(devtools_, root_ + "/data", root_ + "/run"));
    channel_->SetSwitch(false);
    std::ifstream pointer(root_ + "/data/CDPAgentSocket");
    std::getline(pointer, socket_path_);
    std::getline(pointer, token_);
  }
  std::string TokenHeader() const { return "X-Phi-Token: " + token_ + "\r\n"; }

  // The UI thread's turns: the framework's report of the wake session (once
  // it is open), then the poster's clock, until `done` holds.
  template <typename Condition>
  bool TurnUntil(Condition done) {
    return WaitFor([&] {
      for (uint64_t session : devtools_->UnknownTargetSessions()) {
        devtools_->ReportClosed(session);
      }
      poster_.Advance(20);
      return done();
    });
  }
  // A /json/version request that is held: the question reached the host.
  void AskVersion(Peer& peer, size_t asks_before = 0) {
    peer.Send(Get("/json/version", TokenHeader()));
    ASSERT_TRUE(TurnUntil([&] { return host_.asks.size() > asks_before; }));
  }

  std::string root_;
  std::string socket_path_;
  std::string token_;
  FakeUiPoster poster_;
  FakeAccessHost host_;
  std::shared_ptr<FakeDevTools> devtools_ = std::make_shared<FakeDevTools>();
  std::unique_ptr<AgentChannel> channel_;
};

TEST_F(AgentChannelAccessTest, ASwitchOffConnectionIsHeldAndTheUserIsAsked) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Get("/json/version", TokenHeader()));
  // Held, not refused.
  EXPECT_TRUE(QuietFor(peer, 300));
  ASSERT_TRUE(TurnUntil([&] { return !host_.asks.empty(); }));
  ASSERT_EQ(1u, host_.asks.size());
  EXPECT_EQ(getpid(), host_.asks[0].request.pid);
  EXPECT_EQ(std::filesystem::read_symlink("/proc/self/exe").string(),
            host_.asks[0].request.program);
  EXPECT_TRUE(QuietFor(peer, 100));
}

TEST_F(AgentChannelAccessTest, TheQuestionWakesTheUiThreadWithoutAPoll) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Get("/json/version", TokenHeader()));
  ASSERT_TRUE(
      WaitFor([&] { return devtools_->UnknownTargetSessions().size() == 1; }));
  // Switch off: nothing polls the UI thread, so the question waits ...
  poster_.Advance(1000);
  EXPECT_TRUE(host_.asks.empty());
  EXPECT_EQ(0u, poster_.pending());
  // ... until the framework reports the wake session closed, on the UI
  // thread.
  ASSERT_TRUE(devtools_->ReportClosed(devtools_->UnknownTargetSessions()[0]));
  poster_.Advance(0);
  EXPECT_EQ(1u, host_.asks.size());
}

TEST_F(AgentChannelAccessTest, AllowLetsTheHeldConnectionGoOn) {
  StartChannel();
  Peer peer(socket_path_);
  AskVersion(peer);
  // The UI side turns the switch on before it answers (Windows :435-438).
  channel_->SetSwitch(true);
  host_.asks[0].reply(AgentAccessAnswer::kAllowed);
  const Response response = peer.ReadResponse();
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
  EXPECT_EQ(kVersion, response.body);
}

TEST_F(AgentChannelAccessTest, AnAllowedUpgradeOpensItsSession) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Upgrade("/devtools/browser/x", TokenHeader()));
  ASSERT_TRUE(TurnUntil([&] { return !host_.asks.empty(); }));
  EXPECT_EQ(0, devtools_->BrowserSessions());
  channel_->SetSwitch(true);
  host_.asks[0].reply(AgentAccessAnswer::kAllowed);
  EXPECT_EQ("HTTP/1.1 101 Switching Protocols", peer.ReadResponse().status());
  EXPECT_EQ(1, devtools_->BrowserSessions());
}

TEST_F(AgentChannelAccessTest, AnAllowWhileTheSwitchStaysOffStillRefuses) {
  StartChannel();
  Peer peer(socket_path_);
  AskVersion(peer);
  host_.asks[0].reply(AgentAccessAnswer::kAllowed);
  const Response response = peer.ReadResponse();
  EXPECT_EQ("HTTP/1.1 403 Forbidden", response.status());
}

TEST_F(AgentChannelAccessTest, DenyRefusesThisAndEveryLaterOneWithoutAsking) {
  StartChannel();
  Peer first(socket_path_);
  AskVersion(first);
  host_.asks[0].reply(AgentAccessAnswer::kDenied);
  const Response refused = first.ReadResponse();
  EXPECT_EQ("HTTP/1.1 403 Forbidden", refused.status());
  EXPECT_EQ(kOffText, refused.body);
  const size_t wakes = devtools_->UnknownTargetSessions().size();
  Peer second(socket_path_);
  second.Send(Get("/json/version", TokenHeader()));
  // At once, with no UI turn and no question.
  const Response again = second.ReadResponse();
  EXPECT_EQ("HTTP/1.1 403 Forbidden", again.status());
  EXPECT_EQ(kOffText, again.body);
  poster_.Advance(100);
  EXPECT_EQ(1u, host_.asks.size());
  EXPECT_EQ(wakes, devtools_->UnknownTargetSessions().size());
}

TEST_F(AgentChannelAccessTest, TouchingTheSwitchEndsTheDenial) {
  StartChannel();
  Peer first(socket_path_);
  AskVersion(first);
  host_.asks[0].reply(AgentAccessAnswer::kDenied);
  EXPECT_EQ("HTTP/1.1 403 Forbidden", first.ReadResponse().status());
  channel_->SetSwitch(true);
  channel_->SetSwitch(false);
  Peer second(socket_path_);
  AskVersion(second, 1);
  EXPECT_EQ(2u, host_.asks.size());
}

TEST_F(AgentChannelAccessTest, ARefusalIsNotRemembered) {
  StartChannel();
  Peer first(socket_path_);
  AskVersion(first);
  // No Phi window to ask in.
  host_.asks[0].reply(AgentAccessAnswer::kRefused);
  EXPECT_EQ("HTTP/1.1 403 Forbidden", first.ReadResponse().status());
  Peer second(socket_path_);
  AskVersion(second, 1);
  EXPECT_EQ(2u, host_.asks.size());
}

TEST_F(AgentChannelAccessTest, TwoHeldConnectionsBothHearTheirAnswer) {
  StartChannel();
  Peer first(socket_path_);
  Peer second(socket_path_);
  AskVersion(first);
  AskVersion(second, 1);
  EXPECT_NE(host_.asks[0].request.id, host_.asks[1].request.id);
  channel_->SetSwitch(true);
  host_.asks[0].reply(AgentAccessAnswer::kAllowed);
  host_.asks[1].reply(AgentAccessAnswer::kAllowed);
  EXPECT_EQ("HTTP/1.1 200 OK", first.ReadResponse().status());
  EXPECT_EQ("HTTP/1.1 200 OK", second.ReadResponse().status());
}

TEST_F(AgentChannelAccessTest, AHeldConnectionThatGoesAwayIsWithdrawn) {
  StartChannel();
  Peer peer(socket_path_);
  AskVersion(peer);
  peer.Close();
  ASSERT_TRUE(TurnUntil([&] { return !host_.withdrawn.empty(); }));
  EXPECT_EQ(std::vector<uint64_t>{host_.asks[0].request.id}, host_.withdrawn);
  // The late answer goes nowhere.
  host_.asks[0].reply(AgentAccessAnswer::kAllowed);
}

TEST_F(AgentChannelAccessTest, NoAnswerInTimeIsARefusalAndAWithdrawal) {
  AgentChannelOptions options;
  options.consent_timeout_ms = 300;
  StartChannel(options);
  Peer peer(socket_path_);
  AskVersion(peer);
  const Response response = peer.ReadResponse();
  EXPECT_EQ("HTTP/1.1 403 Forbidden", response.status());
  ASSERT_TRUE(TurnUntil([&] { return !host_.withdrawn.empty(); }));
  EXPECT_EQ(std::vector<uint64_t>{host_.asks[0].request.id}, host_.withdrawn);
  // Not remembered: the next one is asked.
  host_.asks[0].reply(AgentAccessAnswer::kRefused);
  Peer second(socket_path_);
  AskVersion(second, 1);
}

TEST_F(AgentChannelAccessTest, TheSwitchGoingOffCutsAHeldConnection) {
  StartChannel();
  Peer peer(socket_path_);
  AskVersion(peer);
  // The user turns the switch on in Settings and off again (Developer mode
  // off) while the question is open: the switch's cut reaches it.
  channel_->SetSwitch(true);
  channel_->SetSwitch(false);
  EXPECT_TRUE(peer.ClosedSilently());
  ASSERT_TRUE(TurnUntil([&] { return !host_.withdrawn.empty(); }));
  host_.asks[0].reply(AgentAccessAnswer::kRefused);
}

TEST_F(AgentChannelAccessTest, DeveloperModeOffCutsAHeldConnection) {
  StartChannel();
  Peer peer(socket_path_);
  AskVersion(peer);
  // Developer mode goes off while the switch is off already: the switch's
  // value does not change, the kill switch still cuts.
  channel_->Sever();
  EXPECT_TRUE(peer.ClosedSilently());
  ASSERT_TRUE(TurnUntil([&] { return !host_.withdrawn.empty(); }));
  host_.asks[0].reply(AgentAccessAnswer::kRefused);
  // Not a denial: the next one is asked.
  Peer second(socket_path_);
  AskVersion(second, 1);
}

TEST_F(AgentChannelAccessTest, WithoutAnAccessHostTheSwitchOffIs403) {
  channel_ = std::make_unique<AgentChannel>();
  channel_->SetUiPoster(&poster_);
  ASSERT_TRUE(channel_->Start(devtools_, root_ + "/data", root_ + "/run"));
  std::ifstream pointer(root_ + "/data/CDPAgentSocket");
  std::getline(pointer, socket_path_);
  std::getline(pointer, token_);
  Peer peer(socket_path_);
  peer.Send(Get("/json/version", TokenHeader()));
  EXPECT_EQ("HTTP/1.1 403 Forbidden", peer.ReadResponse().status());
}

}  // namespace
}  // namespace phi_client
