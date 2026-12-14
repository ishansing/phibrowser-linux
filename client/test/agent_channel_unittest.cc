// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_channel.h"

#include <chrome/browser/phinomenon/phi_framework/phi_framework_api.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "client/agent_peer_identity.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Clock = std::chrono::steady_clock;

// Polls `condition` every few milliseconds for at most `ms`.
template <typename Condition>
bool WaitFor(Condition condition, int ms = 3000) {
  const Clock::time_point deadline =
      Clock::now() + std::chrono::milliseconds(ms);
  while (!condition()) {
    if (Clock::now() > deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return true;
}

// The framework's DevTools calls, recorded. Its callbacks can be raised
// synchronously (inside SendMessage, on the channel's thread) or from the
// test's thread, as the real transport raises them on the UI thread.
class FakeDevTools : public AgentDevTools {
 public:
  uint64_t OpenSession(const char* target_id,
                       phi_framework::PhiDevToolsClient* client) override {
    std::lock_guard<std::mutex> lock(mutex_);
    calls_.push_back(std::string("open:") + target_id);
    if (refuse_open) {
      return 0;
    }
    const uint64_t id = next_++;
    clients_[id] = client;
    return id;
  }
  void SendMessage(uint64_t session, const char* json, size_t length) override {
    phi_framework::PhiDevToolsClient* client = nullptr;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      calls_.push_back("send");
      sent_.emplace_back(session, std::string(json, length));
      client = clients_.count(session) ? clients_[session] : nullptr;
    }
    if (echo && client) {
      // Synchronously, inside the call: the reply names what it answers.
      const std::string reply = "{\"echo\":" + std::string(json, length) + "}";
      client->OnDevToolsMessage(session, reply.data(), reply.size());
    }
  }
  void CloseSession(uint64_t session) override {
    std::lock_guard<std::mutex> lock(mutex_);
    calls_.push_back("close");
    closed_.push_back(session);
    clients_.erase(session);
  }
  bool DiscoveryJson(const char* path, std::string* out) override {
    std::lock_guard<std::mutex> lock(mutex_);
    calls_.push_back(std::string("discovery:") + path);
    if (!discovery_ok) {
      return false;
    }
    *out = std::string(path) == "/json/version" ? version_doc : list_doc;
    return true;
  }
  void SetSessionScope(uint64_t, const int64_t*, int) override {}

  // From the test's thread, as the framework's UI thread would.
  void Push(uint64_t session, const std::string& json) {
    phi_framework::PhiDevToolsClient* client = Client(session);
    ASSERT_NE(nullptr, client);
    client->OnDevToolsMessage(session, json.data(), json.size());
  }
  // As Push, but quietly false once the session is closed (the channel
  // may close it between two pushes).
  bool TryPush(uint64_t session, const std::string& json) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!clients_.count(session)) {
      return false;
    }
    // Under the lock: CloseSession waits for it, as the real one waits for
    // a callback in flight.
    clients_[session]->OnDevToolsMessage(session, json.data(), json.size());
    return true;
  }
  void CloseFromFramework(uint64_t session) {
    phi_framework::PhiDevToolsClient* client = Client(session);
    ASSERT_NE(nullptr, client);
    client->OnDevToolsSessionClosed(session);
  }

  std::vector<std::string> calls() {
    std::lock_guard<std::mutex> lock(mutex_);
    return calls_;
  }
  std::vector<std::pair<uint64_t, std::string>> sent() {
    std::lock_guard<std::mutex> lock(mutex_);
    return sent_;
  }
  std::vector<uint64_t> closed() {
    std::lock_guard<std::mutex> lock(mutex_);
    return closed_;
  }
  std::vector<uint64_t> open_sessions() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<uint64_t> ids;
    ids.reserve(clients_.size());
    for (const auto& [id, client] : clients_) {
      ids.push_back(id);
    }
    return ids;
  }

  std::atomic<bool> echo{false};
  std::atomic<bool> refuse_open{false};
  std::atomic<bool> discovery_ok{true};
  std::string version_doc = R"({"Browser":"Phi/1.0","Protocol-Version":"1.3"})";
  std::string list_doc = R"([{"id":"P1","type":"page","url":"file:///a"},)"
                         R"({"id":"P2","type":"page","url":"file:///b"}])";

 private:
  phi_framework::PhiDevToolsClient* Client(uint64_t session) {
    std::lock_guard<std::mutex> lock(mutex_);
    return clients_.count(session) ? clients_[session] : nullptr;
  }

  std::mutex mutex_;
  std::vector<std::string> calls_;
  std::vector<std::pair<uint64_t, std::string>> sent_;
  std::vector<uint64_t> closed_;
  std::map<uint64_t, phi_framework::PhiDevToolsClient*> clients_;
  uint64_t next_ = 1;
};

struct Frame {
  int opcode = -1;
  std::string payload;
};

struct Response {
  std::string head;  // Through the blank line.
  std::string body;
  std::string status() const { return head.substr(0, head.find("\r\n")); }
};

// One peer over AF_UNIX, with a timeout on every read.
class Peer {
 public:
  explicit Peer(const std::string& path) {
    fd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    path.copy(address.sun_path, path.size());
    connected_ = connect(fd_, reinterpret_cast<sockaddr*>(&address),
                         sizeof(address)) == 0;
  }
  ~Peer() { Close(); }
  Peer(const Peer&) = delete;
  Peer& operator=(const Peer&) = delete;

  bool connected() const { return connected_; }
  void Close() {
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
  }
  void Send(const std::string& bytes) {
    ASSERT_EQ(static_cast<ssize_t>(bytes.size()),
              send(fd_, bytes.data(), bytes.size(), MSG_NOSIGNAL));
  }
  // For bytes sent to a connection the channel is closing on purpose: the
  // send races with that close and may fail (EPIPE).
  void TrySend(const std::string& bytes) {
    (void)!send(fd_, bytes.data(), bytes.size(), MSG_NOSIGNAL);
  }
  // Reads one chunk into the buffer; false on EOF, error or timeout.
  bool ReadMore(int timeout_ms = 3000) {
    pollfd p = {fd_, POLLIN, 0};
    if (poll(&p, 1, timeout_ms) <= 0) {
      timed_out_ = true;
      return false;
    }
    char chunk[65536];
    const ssize_t n = recv(fd_, chunk, sizeof(chunk), 0);
    if (n <= 0) {
      eof_ = true;
      return false;
    }
    buffer_.append(chunk, static_cast<size_t>(n));
    return true;
  }
  // A response head and, unless it is a 101, its body; an empty head when
  // nothing whole arrived.
  Response ReadResponse() {
    size_t end = 0;
    while ((end = buffer_.find("\r\n\r\n")) == std::string::npos) {
      if (!ReadMore()) {
        return {};
      }
    }
    Response response;
    response.head = buffer_.substr(0, end + 4);
    buffer_.erase(0, end + 4);
    const size_t length_at = response.head.find("Content-Length: ");
    if (length_at != std::string::npos) {
      const size_t length =
          std::strtoul(response.head.c_str() + length_at + 16, nullptr, 10);
      while (buffer_.size() < length) {
        if (!ReadMore()) {
          return {};
        }
      }
      response.body = buffer_.substr(0, length);
      buffer_.erase(0, length);
    }
    return response;
  }
  // True when the server closed without sending another byte.
  bool ClosedSilently(int timeout_ms = 3000) {
    while (ReadMore(timeout_ms)) {
    }
    return eof_ && buffer_.empty();
  }
  bool SeesEof(int timeout_ms = 3000) {
    while (ReadMore(timeout_ms)) {
    }
    return eof_;
  }
  void SendFrame(int opcode, const std::string& payload) {
    std::string frame;
    frame.push_back(static_cast<char>(0x80 | opcode));
    const size_t len = payload.size();
    if (len < 126) {
      frame.push_back(static_cast<char>(0x80 | len));
    } else {
      frame.push_back(static_cast<char>(0x80 | 126));
      frame.push_back(static_cast<char>(len >> 8));
      frame.push_back(static_cast<char>(len & 0xff));
    }
    const char mask[4] = {1, 2, 3, 4};
    frame.append(mask, 4);
    for (size_t i = 0; i < len; ++i) {
      frame.push_back(static_cast<char>(payload[i] ^ mask[i % 4]));
    }
    Send(frame);
  }
  // One unmasked server frame; opcode -1 when none arrived.
  Frame ReadFrame(int timeout_ms = 3000) {
    for (;;) {
      if (buffer_.size() >= 2) {
        const int opcode = static_cast<uint8_t>(buffer_[0]) & 0x0f;
        uint64_t len = static_cast<uint8_t>(buffer_[1]) & 0x7f;
        size_t offset = 2;
        if (len == 126 && buffer_.size() >= 4) {
          len = (static_cast<uint64_t>(static_cast<uint8_t>(buffer_[2])) << 8) |
                static_cast<uint8_t>(buffer_[3]);
          offset = 4;
        } else if (len == 127 && buffer_.size() >= 10) {
          len = 0;
          for (size_t i = 2; i < 10; ++i) {
            len = (len << 8) | static_cast<uint8_t>(buffer_[i]);
          }
          offset = 10;
        } else if (len >= 126) {
          offset = SIZE_MAX;
        }
        if (offset != SIZE_MAX && buffer_.size() >= offset + len) {
          Frame frame{opcode, buffer_.substr(offset, len)};
          buffer_.erase(0, offset + len);
          return frame;
        }
      }
      if (!ReadMore(timeout_ms)) {
        return {};
      }
    }
  }
  int fd() const { return fd_; }

 private:
  int fd_ = -1;
  bool connected_ = false;
  bool eof_ = false;
  bool timed_out_ = false;
  std::string buffer_;
};

std::string Get(const std::string& path, const std::string& headers) {
  return "GET " + path + " HTTP/1.1\r\nHost: phi\r\n" + headers + "\r\n";
}

std::string Upgrade(const std::string& path, const std::string& headers) {
  return Get(path, headers +
                       "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                       "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                       "Sec-WebSocket-Version: 13\r\n");
}

constexpr char kOffText[] =
    "Phi refused this connection: agent control is off. Turn on "
    "\"Allow agents to control Phi (CDP)\" in Settings > Developer.\n";

class AgentChannelTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-agent-chan-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    user_data_dir_ = root_ + "/data";
    runtime_dir_ = root_ + "/run";
    std::filesystem::create_directories(user_data_dir_);
    std::filesystem::create_directories(runtime_dir_);
  }
  void TearDown() override {
    channel_.reset();
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  void StartChannel(AgentChannelOptions options = {}, bool on = true) {
    channel_ = std::make_unique<AgentChannel>(std::move(options));
    ASSERT_TRUE(
        channel_->Start(shared_devtools_, user_data_dir_, runtime_dir_));
    channel_->SetSwitch(on);
    std::ifstream pointer(user_data_dir_ + "/CDPAgentSocket");
    std::getline(pointer, socket_path_);
    std::getline(pointer, token_);
    ASSERT_EQ(channel_->paths().socket, socket_path_);
    ASSERT_EQ(64u, token_.size());
  }
  std::string TokenHeader() const { return "X-Phi-Token: " + token_ + "\r\n"; }

  // An admitted browser session: the 101 read, the session's id.
  uint64_t OpenBrowserSession(Peer& peer) {
    peer.Send(Upgrade("/devtools/browser/abc", TokenHeader()));
    const Response response = peer.ReadResponse();
    EXPECT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
    const std::vector<uint64_t> open = devtools_.open_sessions();
    return open.empty() ? 0 : open.back();
  }

  std::string root_;
  std::string user_data_dir_;
  std::string runtime_dir_;
  std::string socket_path_;
  std::string token_;
  std::shared_ptr<FakeDevTools> shared_devtools_ =
      std::make_shared<FakeDevTools>();
  FakeDevTools& devtools_ = *shared_devtools_;
  std::unique_ptr<AgentChannel> channel_;
};

// --- The switch ---------------------------------------------------------

TEST(AgentControlSwitchTest, BothKeysAreNeeded) {
  FakePreferences preferences;
  EXPECT_FALSE(AgentControlSwitchOn(preferences));
  preferences.settings["PhiDeveloperModeEnabled"] = true;
  EXPECT_FALSE(AgentControlSwitchOn(preferences));
  preferences.settings["PhiDeveloperModeEnabled"] = false;
  preferences.settings["PhiCDPAgentAccessEnabled"] = true;
  EXPECT_FALSE(AgentControlSwitchOn(preferences));
  preferences.settings["PhiDeveloperModeEnabled"] = true;
  EXPECT_TRUE(AgentControlSwitchOn(preferences));
}

// --- Start and the files --------------------------------------------------

TEST_F(AgentChannelTest, StartWritesThePointerFileForTheSocket) {
  StartChannel();
  struct stat st = {};
  ASSERT_EQ(0, stat((user_data_dir_ + "/CDPAgentSocket").c_str(), &st));
  EXPECT_EQ(0600u, st.st_mode & 07777);
  EXPECT_EQ(0u, socket_path_.rfind(runtime_dir_ + "/phi-cdp.", 0));
  ASSERT_EQ(0, stat(socket_path_.c_str(), &st));
  EXPECT_TRUE(S_ISSOCK(st.st_mode));
  EXPECT_EQ(0600u, st.st_mode & 07777);
}

TEST_F(AgentChannelTest, WithoutARandomSourceNothingIsServed) {
  AgentChannelOptions options;
  options.random = [](uint8_t*, size_t) { return false; };
  AgentChannel channel(std::move(options));
  EXPECT_FALSE(channel.Start(shared_devtools_, user_data_dir_, runtime_dir_));
  EXPECT_FALSE(std::filesystem::exists(user_data_dir_ + "/CDPAgentSocket"));
  EXPECT_TRUE(std::filesystem::is_empty(runtime_dir_));
}

TEST_F(AgentChannelTest, EachStartHasANewToken) {
  StartChannel();
  const std::string first = token_;
  channel_.reset();
  EXPECT_FALSE(std::filesystem::exists(user_data_dir_ + "/CDPAgentSocket"));
  StartChannel();
  EXPECT_NE(first, token_);
}

// The token is the random bytes in lower-case hex, two digits a byte, the
// high one first.
TEST_F(AgentChannelTest, TheTokenIsTheRandomBytesInLowerCaseHex) {
  AgentChannelOptions options;
  options.random = [](uint8_t* data, size_t size) {
    constexpr std::array<uint8_t, 4> kBytes = {0x00, 0x0f, 0xf0, 0xab};
    for (size_t i = 0; i < size; ++i) {
      data[i] = kBytes[i % kBytes.size()];
    }
    return true;
  };
  StartChannel(std::move(options));
  std::string expected;
  for (int i = 0; i < 8; ++i) {
    expected += "000ff0ab";
  }
  EXPECT_EQ(expected, token_);
}

// --- The gates -------------------------------------------------------------

TEST_F(AgentChannelTest, NoTokenOrAWrongTokenIs403AndTouchesNothing) {
  StartChannel();
  for (const std::string& headers :
       {std::string(),
        std::string("X-Phi-Token: ") + std::string(64, '0') + "\r\n"}) {
    Peer peer(socket_path_);
    peer.Send(Upgrade("/devtools/browser", headers));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 403 Forbidden", response.status());
    EXPECT_EQ("Missing or invalid X-Phi-Token.\n", response.body);
    EXPECT_TRUE(peer.SeesEof());
  }
  EXPECT_TRUE(devtools_.calls().empty());
}

TEST_F(AgentChannelTest, TheSwitchOffIs403AndOpensNoSession) {
  StartChannel({}, /*on=*/false);
  for (const std::string& path :
       {std::string("/devtools/browser"), std::string("/phi-agent")}) {
    Peer peer(socket_path_);
    peer.Send(Upgrade(path, TokenHeader()));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 403 Forbidden", response.status());
    EXPECT_EQ(kOffText, response.body);
  }
  Peer json(socket_path_);
  json.Send(Get("/json/version", TokenHeader()));
  ASSERT_FALSE(json.ReadResponse().head.empty());
  EXPECT_TRUE(devtools_.calls().empty());
}

TEST_F(AgentChannelTest, ASwitchPushedBeforeStartHolds) {
  channel_ = std::make_unique<AgentChannel>();
  channel_->SetSwitch(true);
  ASSERT_TRUE(channel_->Start(shared_devtools_, user_data_dir_, runtime_dir_));
  std::ifstream pointer(user_data_dir_ + "/CDPAgentSocket");
  std::getline(pointer, socket_path_);
  std::getline(pointer, token_);
  Peer peer(socket_path_);
  peer.Send(Get("/json/version", TokenHeader()));
  const Response response = peer.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
}

TEST_F(AgentChannelTest, ThePresentedCapabilityNeverStandsInForTheSwitch) {
  StartChannel();
  Peer first(socket_path_);
  first.Send(Upgrade("/phi-agent", TokenHeader()));
  const Response admitted = first.ReadResponse();
  ASSERT_FALSE(admitted.head.empty());
  const size_t at = admitted.head.find("X-Phi-Agent-Capability: ");
  ASSERT_NE(std::string::npos, at);
  const std::string capability = admitted.head.substr(at + 24, 64);
  channel_->SetSwitch(false);
  Peer second(socket_path_);
  second.Send(Upgrade("/phi-agent", TokenHeader() + "X-Phi-Agent-Capability: " +
                                        capability + "\r\n"));
  const Response refused = second.ReadResponse();
  ASSERT_FALSE(refused.head.empty());
  EXPECT_EQ(kOffText, refused.body);
}

// Mac AppController+Settings.swift:54-90, Windows
// SeverAgentConnections, phi_control_server.cc:1455-): the switch going off
// cuts every connection that is open, at once, and a new one is refused.
TEST_F(AgentChannelTest, TheSwitchGoingOffClosesEveryHeldConnection) {
  StartChannel();
  Peer browser(socket_path_);
  const uint64_t session = OpenBrowserSession(browser);
  ASSERT_NE(0u, session);
  Peer control(socket_path_);
  control.Send(Upgrade("/phi-agent", TokenHeader()));
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols",
            control.ReadResponse().status());
  channel_->SetSwitch(false);
  // Within two seconds, not at the next request.
  EXPECT_TRUE(browser.SeesEof(2000));
  EXPECT_TRUE(control.SeesEof(2000));
  ASSERT_TRUE(WaitFor([&] { return !devtools_.closed().empty(); }, 2000));
  EXPECT_EQ(std::vector<uint64_t>{session}, devtools_.closed());
  Peer again(socket_path_);
  again.Send(Get("/json/version", TokenHeader()));
  const Response refused = again.ReadResponse();
  EXPECT_EQ("HTTP/1.1 403 Forbidden", refused.status());
  EXPECT_EQ(kOffText, refused.body);
}

// A switch turned off and on again before the I/O thread looks has still cut
// the connections of the first "on": the turn off is counted, not sampled.
TEST_F(AgentChannelTest, AQuickOffAndOnStillCutsTheOldConnections) {
  StartChannel();
  Peer held(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(held));
  channel_->SetSwitch(false);
  channel_->SetSwitch(true);
  EXPECT_TRUE(held.SeesEof(2000));
  // And what connects after the second turn on is let in and stays.
  Peer fresh(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(fresh));
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  fresh.SendFrame(9, "hi");
  const auto pong = fresh.ReadFrame();
  EXPECT_EQ(10, pong.opcode);
}

TEST_F(AgentChannelTest, TheSwitchGoingOnClosesNothing) {
  StartChannel({}, /*on=*/false);
  channel_->SetSwitch(true);
  Peer held(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(held));
  // On again (the same value), and a settings change that leaves it on.
  channel_->SetSwitch(true);
  channel_->SetSwitch(true);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  held.SendFrame(9, "still");
  const auto pong = held.ReadFrame();
  ASSERT_NE(-1, pong.opcode);
  EXPECT_EQ(10, pong.opcode);
  EXPECT_TRUE(devtools_.closed().empty());
}

TEST_F(AgentChannelTest, TurningTheSwitchOffWhileItIsOffCutsNothingNew) {
  StartChannel({}, /*on=*/false);
  channel_->SetSwitch(false);
  channel_->SetSwitch(true);
  Peer later(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(later));
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  later.SendFrame(9, "x");
  EXPECT_EQ(10, later.ReadFrame().opcode);
}

TEST_F(AgentChannelTest, TheConnectionAfterTheCapGets429) {
  StartChannel();
  std::vector<std::unique_ptr<Peer>> held;
  for (int i = 0; i < 16; ++i) {
    held.push_back(std::make_unique<Peer>(socket_path_));
    held.back()->Send("GET /json/version HTTP/1.1\r\n");  // Not finished.
  }
  Peer seventeenth(socket_path_);
  const Response response = seventeenth.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_EQ("HTTP/1.1 429 Too Many Requests", response.status());
  EXPECT_TRUE(devtools_.calls().empty());
  held.clear();
  // Once they are gone a new connection is served (the channel notices the
  // hang-ups on its own thread, so the first tries may still meet 429).
  EXPECT_TRUE(WaitFor([&] {
    Peer peer(socket_path_);
    peer.TrySend(Get("/json/version", TokenHeader()));
    const Response again = peer.ReadResponse();
    return again.status() == "HTTP/1.1 200 OK";
  }));
}

TEST_F(AgentChannelTest, APeerOfAnotherUidIsClosedWithoutAnAnswer) {
  AgentChannelOptions options;
  options.peer_uid = getuid() + 1;  // Every real peer is now "another uid".
  StartChannel(std::move(options));
  Peer peer(socket_path_);
  peer.TrySend(Get("/json/version", TokenHeader()));
  EXPECT_TRUE(peer.ClosedSilently());
  EXPECT_TRUE(devtools_.calls().empty());
}

TEST_F(AgentChannelTest, APeerThatHalfClosesAfterItsRequestIsAnswered) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Get("/json/version", TokenHeader()));
  ASSERT_EQ(0, shutdown(peer.fd(), SHUT_WR));
  const Response response = peer.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
  Peer refused(socket_path_);
  refused.Send(Get("/json/version", ""));
  ASSERT_EQ(0, shutdown(refused.fd(), SHUT_WR));
  const Response forbidden = refused.ReadResponse();
  ASSERT_FALSE(forbidden.head.empty());
  EXPECT_EQ("HTTP/1.1 403 Forbidden", forbidden.status());
}

TEST_F(AgentChannelTest, AHalfHeadThenAHalfCloseIsClosedAtOnce) {
  StartChannel();  // Head timeout 10 s: closing sooner is the peer's EOF.
  Peer peer(socket_path_);
  peer.Send("GET /json/version HTTP/1.1\r\n");
  ASSERT_EQ(0, shutdown(peer.fd(), SHUT_WR));
  const Clock::time_point before = Clock::now();
  EXPECT_TRUE(peer.ClosedSilently());
  EXPECT_LT(Clock::now() - before, std::chrono::seconds(2));
}

TEST_F(AgentChannelTest, AHeadThatNeverEndsIsClosedAtTheTimeout) {
  AgentChannelOptions options;
  options.head_timeout_ms = 200;
  StartChannel(std::move(options));
  Peer peer(socket_path_);
  peer.Send("GET /json/version HTTP/1.1\r\n");
  EXPECT_TRUE(peer.ClosedSilently());
}

// --- Discovery -------------------------------------------------------------

TEST_F(AgentChannelTest, VersionIsTheFrameworksDocument) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Get("/json/version", TokenHeader()));
  const Response response = peer.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_EQ("HTTP/1.1 200 OK", response.status());
  EXPECT_NE(std::string::npos,
            response.head.find("Content-Type: application/json"));
  EXPECT_EQ(devtools_.version_doc, response.body);
}

TEST_F(AgentChannelTest, TheListShowsNoTargetWhateverTheFrameworkLists) {
  StartChannel();
  for (const char* path : {"/json", "/json/list"}) {
    Peer peer(socket_path_);
    peer.Send(Get(path, TokenHeader()));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 200 OK", response.status());
    EXPECT_EQ("[]", response.body);
  }
}

TEST_F(AgentChannelTest, AMissingOrMalformedDocumentIs503) {
  StartChannel();
  devtools_.version_doc = "[]";
  devtools_.list_doc = "{}";
  for (const char* path : {"/json/version", "/json/list"}) {
    Peer peer(socket_path_);
    peer.Send(Get(path, TokenHeader()));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 503 Service Unavailable", response.status());
  }
  devtools_.discovery_ok = false;
  Peer peer(socket_path_);
  peer.Send(Get("/json/version", TokenHeader()));
  const Response response = peer.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_EQ("HTTP/1.1 503 Service Unavailable", response.status());
}

TEST_F(AgentChannelTest, OtherPathsAre404) {
  StartChannel();
  {
    Peer peer(socket_path_);
    peer.Send(Get("/elsewhere", TokenHeader()));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 404 Not Found", response.status());
  }
  {
    Peer peer(socket_path_);
    peer.Send(Upgrade("/devtools/page/P1", TokenHeader()));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 404 Not Found", response.status());
    EXPECT_EQ("No such target.\n", response.body);
  }
  {
    Peer peer(socket_path_);
    peer.Send(Upgrade("/other", TokenHeader()));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 404 Not Found", response.status());
  }
  for (const std::string& call : devtools_.calls()) {
    EXPECT_EQ(std::string::npos, call.find("open")) << call;
  }
}

// --- The browser session -----------------------------------------------------

TEST_F(AgentChannelTest, TheBrowserPathOpensTheBrowserTargetWhateverItsId) {
  StartChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  ASSERT_NE(0u, session);
  EXPECT_EQ(std::vector<std::string>{"open:"}, devtools_.calls());
}

TEST_F(AgentChannelTest, MessagesAreForwardedInOrderAndAnswersDelivered) {
  StartChannel();
  devtools_.echo = true;
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  ASSERT_NE(0u, session);
  const auto command = [](int id) {
    return "{\"id\":" + std::to_string(id) +
           ",\"method\":\"Browser.getVersion\"}";
  };
  for (int id = 1; id <= 3; ++id) {
    peer.SendFrame(1, command(id));
  }
  for (int id = 1; id <= 3; ++id) {
    const auto frame = peer.ReadFrame();
    ASSERT_NE(-1, frame.opcode);
    EXPECT_EQ(1, frame.opcode);
    EXPECT_EQ("{\"echo\":" + command(id) + "}", frame.payload);
  }
  // An event raised from another thread (the UI thread) arrives too.
  devtools_.Push(session, R"({"method":"Target.targetCreated"})");
  const auto event = peer.ReadFrame();
  ASSERT_NE(-1, event.opcode);
  EXPECT_EQ(R"({"method":"Target.targetCreated"})", event.payload);
  const auto sent = devtools_.sent();
  ASSERT_EQ(3u, sent.size());
  EXPECT_EQ(session, sent[0].first);
  EXPECT_EQ(command(1), sent[0].second);
  EXPECT_EQ(command(3), sent[2].second);
  peer.SendFrame(9, "hi");  // Ping.
  const auto pong = peer.ReadFrame();
  ASSERT_NE(-1, pong.opcode);
  EXPECT_EQ(10, pong.opcode);
  EXPECT_EQ("hi", pong.payload);
}

TEST_F(AgentChannelTest, CreateTargetIsAnsweredAndNotForwarded) {
  StartChannel();
  Peer peer(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(peer));
  peer.SendFrame(1, R"({"id":5,"method":"Target.createTarget",)"
                    R"("params":{"url":"file:///tmp/x.html"}})");
  const auto reply = peer.ReadFrame();
  ASSERT_NE(-1, reply.opcode);
  EXPECT_EQ(
      R"({"error":{"code":-32000,"message":"Not allowed in this session"},)"
      R"("id":5})",
      reply.payload);
  peer.SendFrame(1, R"({"id":6,"method":"Target.getTargets"})");
  ASSERT_TRUE(WaitFor([&] { return devtools_.sent().size() == 1; }));
  EXPECT_EQ(R"({"id":6,"method":"Target.getTargets"})",
            devtools_.sent()[0].second);
}

// A refusal is answered at once; a forwarded command is answered when the
// framework answers (on the UI thread, later), as Chromium answers its own
// asynchronous commands out of order: the peer matches answers by id. What
// is kept is the order of the forwarded commands and of the refusals.
TEST_F(AgentChannelTest, ARefusedCommandIsAnsweredInOrderAndNotForwarded) {
  StartChannel();
  devtools_.echo = true;
  Peer peer(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(peer));
  const std::string first = R"({"id":1,"method":"Target.getTargets"})";
  const std::string last = R"({"id":4,"method":"Browser.getVersion"})";
  const auto refusal = [](int id) {
    return R"({"error":{"code":-32000,"message":"Not allowed in this )"
           R"(session"},"id":)" +
           std::to_string(id) + "}";
  };
  peer.SendFrame(1, first);
  peer.SendFrame(1, R"({"id":2,"method":"Target.createTarget","params":{}})");
  peer.SendFrame(1, R"({"id":3,"method":"Target.createTarget","params":{}})");
  peer.SendFrame(1, last);
  std::vector<std::string> answers;
  for (int i = 0; i < 4; ++i) {
    const auto frame = peer.ReadFrame();
    ASSERT_NE(-1, frame.opcode);
    answers.push_back(frame.payload);
  }
  const auto at = [&answers](const std::string& answer) {
    return std::ranges::find(answers, answer) - answers.begin();
  };
  EXPECT_LT(at("{\"echo\":" + first + "}"), at("{\"echo\":" + last + "}"));
  EXPECT_LT(at(refusal(2)), at(refusal(3)));
  EXPECT_LT(at(refusal(3)), 4);
  const auto sent = devtools_.sent();
  ASSERT_EQ(2u, sent.size());
  EXPECT_EQ(first, sent[0].second);
  EXPECT_EQ(last, sent[1].second);
}

// The framework's scope alone judges the rest,
// so what the client once refused reaches it, unchanged and in order.
TEST_F(AgentChannelTest, EverythingButCreateTargetIsForwardedUnchanged) {
  StartChannel();
  Peer peer(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(peer));
  const std::string attach =
      R"({"id":3,"method":"Target.attachToTarget",)"
      R"("params":{"targetId":"BROWSER","flatten":true}})";
  const std::vector<std::string> messages = {
      R"({"id":1,"method":"Target.getBrowserContexts"})",
      R"({"id":2,"method":"Target.attachToBrowserTarget"})",
      attach,
      R"({"id":4,"method":"Fetch.enable","params":{}})",
      "not json",
      R"({"id":5,"sessionId":"S1","method":"Target.getTargets"})",
  };
  for (const std::string& message : messages) {
    peer.SendFrame(1, message);
  }
  ASSERT_TRUE(
      WaitFor([&] { return devtools_.sent().size() == messages.size(); }));
  const auto sent = devtools_.sent();
  for (size_t i = 0; i < messages.size(); ++i) {
    EXPECT_EQ(messages[i], sent[i].second) << i;
  }
}

TEST_F(AgentChannelTest, ThePeerHangingUpClosesTheSessionOnce) {
  StartChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  ASSERT_NE(0u, session);
  peer.Close();
  ASSERT_TRUE(WaitFor([&] { return !devtools_.closed().empty(); }));
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  EXPECT_EQ(std::vector<uint64_t>{session}, devtools_.closed());
}

TEST_F(AgentChannelTest, TheFrameworkClosingTheSessionEndsTheConnection) {
  StartChannel();
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  ASSERT_NE(0u, session);
  devtools_.CloseFromFramework(session);
  const auto frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(8, frame.opcode);
  EXPECT_EQ(std::string("\x03\xe9", 2), frame.payload);  // 1001.
  EXPECT_TRUE(peer.SeesEof());
  ASSERT_TRUE(WaitFor([&] { return !devtools_.closed().empty(); }));
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  EXPECT_EQ(std::vector<uint64_t>{session}, devtools_.closed());
}

TEST_F(AgentChannelTest, APeerThatStopsReadingIsDroppedAtTheCap) {
  AgentChannelOptions options;
  options.max_queued_bytes = size_t{256} * 1024;
  StartChannel(std::move(options));
  Peer peer(socket_path_);
  const uint64_t session = OpenBrowserSession(peer);
  ASSERT_NE(0u, session);
  const std::string message = "\"" + std::string(size_t{64} * 1024, 'x') + "\"";
  Clock::duration slowest{};
  // The peer reads nothing from here on. Each callback must return at once:
  // it is the UI thread.
  for (int i = 0; i < 200; ++i) {
    const Clock::time_point before = Clock::now();
    if (!devtools_.TryPush(session, message)) {
      break;
    }
    slowest = std::max(slowest, Clock::now() - before);
  }
  EXPECT_TRUE(WaitFor([&] { return !devtools_.closed().empty(); }));
  EXPECT_LT(slowest, std::chrono::milliseconds(50));
  EXPECT_EQ(std::vector<uint64_t>{session}, devtools_.closed());
}

TEST_F(AgentChannelTest, StopClosesEverySessionAndRemovesTheFiles) {
  StartChannel();
  Peer a(socket_path_);
  Peer b(socket_path_);
  const uint64_t first = OpenBrowserSession(a);
  const uint64_t second = OpenBrowserSession(b);
  ASSERT_NE(first, second);
  const AgentSocketPaths paths = channel_->paths();
  channel_->Stop();
  std::vector<uint64_t> closed = devtools_.closed();
  std::sort(closed.begin(), closed.end());
  EXPECT_EQ((std::vector<uint64_t>{first, second}), closed);
  EXPECT_TRUE(a.SeesEof());
  EXPECT_FALSE(std::filesystem::exists(paths.pointer));
  EXPECT_FALSE(std::filesystem::exists(paths.socket));
  EXPECT_FALSE(std::filesystem::exists(paths.directory));
  channel_->Stop();  // Idempotent.
}

// --- The control channel
// -------------------------------------------------------

TEST_F(AgentChannelTest, TheCapabilityIsEchoedOnThe101AndIsNotTheToken) {
  StartChannel();
  std::string capabilities[2];
  for (std::string& capability : capabilities) {
    Peer peer(socket_path_);
    peer.Send(Upgrade("/phi-agent", TokenHeader()));
    const Response response = peer.ReadResponse();
    ASSERT_FALSE(response.head.empty());
    EXPECT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
    const size_t at = response.head.find("X-Phi-Agent-Capability: ");
    ASSERT_NE(std::string::npos, at);
    capability =
        response.head.substr(at + 24, response.head.find("\r\n", at) - at - 24);
    EXPECT_EQ(64u, capability.size());
    EXPECT_NE(token_, capability);
    EXPECT_EQ(std::string::npos, response.head.find(token_));
    EXPECT_EQ(std::string::npos, response.head.find("X-Phi-Protocol"));
  }
  // One per launch, shared by every admitted connection.
  EXPECT_EQ(capabilities[0], capabilities[1]);
  Peer browser(socket_path_);
  browser.Send(Upgrade("/devtools/browser", TokenHeader()));
  const Response response = browser.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_NE(std::string::npos,
            response.head.find("X-Phi-Agent-Capability: " + capabilities[0]));
}

// Mac: the /phi-agent 101 echoes the agent pid resolved from the peer's
// own ancestry (AgentDirectChannel.swift:459, AgentCDPListener.swift:454),
// never the pid the peer claims (:386-391); here the peer is this test
// program, which is its own agent. Other routes echo none (Mac hands them to
// Chromium).
TEST_F(AgentChannelTest, TheControl101EchoesTheResolvedAgentPidNotTheClaim) {
  StartChannel();
  const std::string resolved =
      "X-Phi-Agent-Pid: " + std::to_string(getpid()) + "\r\n";
  Peer peer(socket_path_);
  peer.Send(Upgrade("/phi-agent?agentPid=1",
                    TokenHeader() + "X-Phi-Agent-Pid: 1\r\n"));
  Response response = peer.ReadResponse();
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
  EXPECT_NE(std::string::npos, response.head.find(resolved));
  EXPECT_EQ(std::string::npos, response.head.find("X-Phi-Agent-Pid: 1\r\n"));
  Peer browser(socket_path_);
  browser.Send(Upgrade("/devtools/browser", TokenHeader()));
  response = browser.ReadResponse();
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
  EXPECT_EQ(std::string::npos, response.head.find("X-Phi-Agent-Pid"));
}

TEST_F(AgentChannelTest, ProtocolOneVerbs) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Upgrade("/phi-agent?agentPid=1", TokenHeader()));
  ASSERT_FALSE(peer.ReadResponse().head.empty());
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.ping","payloadJson":"{}"})");
  auto frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(R"({"id":1,"responseJson":"{\"ok\":true}"})", frame.payload);
  peer.SendFrame(1, R"({"id":2,"type":"agentSpace.capabilities"})");
  frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_NE(std::string::npos, frame.payload.find(R"(\"protocol\":1)"));
  EXPECT_NE(std::string::npos,
            frame.payload.find(R"(\"capabilities\":[\"agentSpace\"])"));
  peer.SendFrame(1, R"({"id":3,"type":"spaces.list"})");
  frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(
      R"({"id":3,"responseJson":"{\"error\":\"unknown_verb\",\"ok\":false}"})",
      frame.payload);
  peer.SendFrame(1, "not json");
  frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(R"({"error":"bad json"})", frame.payload);
  EXPECT_TRUE(devtools_.calls().empty());
}

TEST_F(AgentChannelTest, ProtocolTwoVerbs) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Upgrade("/phi-agent", TokenHeader() + "X-Phi-Protocol: 2\r\n"));
  const Response response = peer.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_NE(std::string::npos, response.head.find("X-Phi-Protocol: 2\r\n"));
  peer.SendFrame(1, R"({"id":1,"type":"agentSpace.ping","payload":{}})");
  auto frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(R"({"id":1,"ok":true,"result":{}})", frame.payload);
  peer.SendFrame(1, R"({"id":2,"type":"agentSpace.capabilities"})");
  frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_NE(std::string::npos, frame.payload.find(R"("protocol":2)"));
  EXPECT_NE(
      std::string::npos,
      frame.payload.find(R"("verbs":["agentSpace.ping","agentSpace.list",)"
                         R"("agentSpace.capabilities",)"
                         R"("agentSpace.app.info","agentSpace.create",)"
                         R"("agentSpace.complete","agentSpace.getOwnership",)"
                         R"("agentSpace.handoff","agentSpace.takeover",)"
                         R"("agentSpace.setState","agentSpace.log",)"
                         R"("agentSpace.markError",)"
                         R"("agentSpace.readUserMessages",)"
                         R"("agentSpace.openTab","agentSpace.listProfiles",)"
                         R"("agentSpace.panelSize","agentSpace.cursor",)"
                         R"("agentSpace.effect",)"
                         R"("agentSpace.resolveTabIds",)"
                         R"("agentSpace.getJavaScriptDialogState",)"
                         R"("agentSpace.handleJavaScriptDialog",)"
                         R"("agentSpace.urlRules.list",)"
                         R"("agentSpace.urlRules.add",)"
                         R"("agentSpace.urlRules.update",)"
                         R"("agentSpace.urlRules.delete",)"
                         R"("agentSpace.bookmarks.list",)"
                         R"("agentSpace.bookmarks.add",)"
                         R"("agentSpace.bookmarks.addFolder",)"
                         R"("agentSpace.bookmarks.update",)"
                         R"("agentSpace.bookmarks.move",)"
                         R"("agentSpace.bookmarks.remove",)"
                         R"("agentSpace.pinnedTabs.list",)"
                         R"("agentSpace.pinnedTabs.add",)"
                         R"("agentSpace.pinnedTabs.update",)"
                         R"("agentSpace.pinnedTabs.remove",)"
                         R"("agentSpace.tabGroups.list",)"
                         R"("agentSpace.tabGroups.create",)"
                         R"("agentSpace.tabGroups.update",)"
                         R"("agentSpace.tabGroups.addTabs",)"
                         R"("agentSpace.tabGroups.removeTabs",)"
                         R"("agentSpace.tabGroups.ungroup",)"
                         R"("agentSpace.tabGroups.close",)"
                         R"("agentSpace.splitView.list",)"
                         R"("agentSpace.splitView.create",)"
                         R"("agentSpace.splitView.update",)"
                         R"("agentSpace.splitView.swap",)"
                         R"("agentSpace.splitView.remove",)"
                         R"("agentSpace.downloads.list",)"
                         R"("agentSpace.downloads.get",)"
                         R"("agentSpace.downloads.pause",)"
                         R"("agentSpace.downloads.resume",)"
                         R"("agentSpace.downloads.cancel",)"
                         R"("agentSpace.downloads.remove",)"
                         R"("agentSpace.captureWindow",)"
                         R"("agentSpace.readerArticle",)"
                         R"("agentSpace.readerDocument",)"
                         R"("agentSpace.spaces.list",)"
                         R"("agentSpace.spaces.listTabs",)"
                         R"("agentSpace.spaces.focus",)"
                         R"("agentSpace.spaces.openTab",)"
                         R"("agentSpace.spaces.activate",)"
                         R"("notification.show",)"
                         R"("agentSpace.spaces.create",)"
                         R"("agentSpace.spaces.update",)"
                         R"("agentSpace.spaces.delete",)"
                         R"("agentSpace.profiles.create",)"
                         R"("agentSpace.profiles.rename"])"));
  peer.SendFrame(1, R"({"id":3,"type":"bookmarks.list"})");
  frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(R"({"error":{"code":"unknown_verb","message":"no verb named )"
            R"(`bookmarks.list`"},"id":3,"ok":false})",
            frame.payload);
  peer.SendFrame(1, "{");
  frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(
      R"({"error":{"code":"invalid_payload","message":"bad json"},"ok":false})",
      frame.payload);
}

TEST_F(AgentChannelTest, AControlUpgradeWithoutAKeyIs400) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Get("/phi-agent", TokenHeader()));
  const Response response = peer.ReadResponse();
  ASSERT_FALSE(response.head.empty());
  EXPECT_EQ("HTTP/1.1 400 Bad Request", response.status());
}

TEST_F(AgentChannelTest, AnUnmaskedFrameEndsTheConnectionWith1002) {
  StartChannel();
  Peer peer(socket_path_);
  peer.Send(Upgrade("/phi-agent", TokenHeader()));
  ASSERT_FALSE(peer.ReadResponse().head.empty());
  peer.Send(std::string("\x81\x02hi", 4));
  const auto frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(8, frame.opcode);
  EXPECT_EQ(std::string("\x03\xea", 2), frame.payload);
  EXPECT_TRUE(peer.SeesEof());
}

TEST_F(AgentChannelTest, ACloseFrameIsEchoed) {
  StartChannel();
  Peer peer(socket_path_);
  ASSERT_NE(0u, OpenBrowserSession(peer));
  peer.SendFrame(8, std::string("\x03\xe8", 2));
  const auto frame = peer.ReadFrame();
  ASSERT_NE(-1, frame.opcode);
  EXPECT_EQ(8, frame.opcode);
  EXPECT_EQ(std::string("\x03\xe8", 2), frame.payload);
  EXPECT_TRUE(peer.SeesEof());
  EXPECT_TRUE(WaitFor([&] { return devtools_.closed().size() == 1; }));
}

// --- The agent walk off the I/O thread ------------------------------------

// The process table as /proc has it, except that every read waits while the
// test holds it shut: a script path on a file system that does not answer.
class StuckTable final : public ProcessTable {
 public:
  void Hold() {
    std::lock_guard<std::mutex> lock(mutex_);
    held_ = true;
  }
  void Release() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      held_ = false;
    }
    cv_.notify_all();
  }
  // Reads that are waiting now, and reads so far.
  int stuck() const { return stuck_.load(); }
  int reads() const { return reads_.load(); }

  std::optional<pid_t> Parent(pid_t pid) const override {
    Wait();
    return proc_.Parent(pid);
  }
  std::optional<std::string> Executable(pid_t pid) const override {
    Wait();
    return proc_.Executable(pid);
  }
  std::optional<std::vector<std::string>> Argv(pid_t pid) const override {
    Wait();
    return proc_.Argv(pid);
  }
  bool EnvironHas(pid_t pid, std::string_view entry) const override {
    Wait();
    return proc_.EnvironHas(pid, entry);
  }
  std::optional<std::string> WorkingDirectory(pid_t pid) const override {
    Wait();
    return proc_.WorkingDirectory(pid);
  }
  bool FileExists(pid_t pid, std::string_view path) const override {
    Wait();
    return proc_.FileExists(pid, path);
  }

 private:
  void Wait() const {
    std::unique_lock<std::mutex> lock(mutex_);
    ++reads_;
    ++stuck_;
    cv_.wait(lock, [this] { return !held_; });
    --stuck_;
  }

  const ProcProcessTable proc_;
  mutable std::mutex mutex_;
  mutable std::condition_variable cv_;
  bool held_ = false;
  mutable std::atomic<int> stuck_{0};
  mutable std::atomic<int> reads_{0};
};

class AgentChannelWalkTest : public AgentChannelTest {
 protected:
  void TearDown() override {
    table_->Release();  // Whatever a test left stuck ends.
    AgentChannelTest::TearDown();
  }
  void StartWithTable(AgentChannelOptions options = {}) {
    options.process_table = table_;
    StartChannel(std::move(options));
  }
  // Sends the /phi-agent upgrade, protocol 2.
  void Upgrade2(Peer& peer) {
    peer.Send(Upgrade("/phi-agent", TokenHeader() + "X-Phi-Protocol: 2\r\n"));
  }
  bool Pings(Peer& peer, int id) {
    peer.SendFrame(1, "{\"id\":" + std::to_string(id) +
                          ",\"type\":\"agentSpace.ping\",\"payload\":{}}");
    const Frame frame = peer.ReadFrame();
    return frame.payload ==
           "{\"id\":" + std::to_string(id) + ",\"ok\":true,\"result\":{}}";
  }

  std::shared_ptr<StuckTable> table_ = std::make_shared<StuckTable>();
};

// Mac resolves on a serial queue of its own, never on the I/O queue
// (AgentCDPListener.swift:349-359): a stuck walk holds up no connection that
// is already open.
TEST_F(AgentChannelWalkTest, AnOpenConnectionWorksWhileAWalkIsStuck) {
  StartWithTable();
  Peer open(socket_path_);
  Upgrade2(open);
  ASSERT_EQ("HTTP/1.1 101 Switching Protocols", open.ReadResponse().status());
  table_->Hold();
  Peer next(socket_path_);
  Upgrade2(next);
  ASSERT_TRUE(WaitFor([&] { return table_->stuck() == 1; }));
  EXPECT_TRUE(Pings(open, 7));
  table_->Release();
  const Response response = next.ReadResponse();
  EXPECT_EQ("HTTP/1.1 101 Switching Protocols", response.status());
  EXPECT_NE(std::string::npos,
            response.head.find("X-Phi-Agent-Pid: " + std::to_string(getpid()) +
                               "\r\n"));
  EXPECT_TRUE(Pings(next, 8));
}

// One walk at a time, in the order the handshakes came (Mac's serial
// queue): the second waits behind the stuck first, and both are answered
// once it ends; a frame sent behind the upgrade is answered after the 101.
TEST_F(AgentChannelWalkTest, HandshakesAreAnsweredOneAfterTheOther) {
  StartWithTable();
  table_->Hold();
  Peer first(socket_path_);
  Upgrade2(first);
  ASSERT_TRUE(WaitFor([&] { return table_->stuck() == 1; }));
  Peer second(socket_path_);
  Upgrade2(second);
  second.SendFrame(1, R"({"id":3,"type":"agentSpace.ping","payload":{}})");
  EXPECT_FALSE(second.ReadMore(300));  // Nothing while the first is stuck.
  EXPECT_EQ(1, table_->stuck());       // And no second walk beside it.
  table_->Release();
  EXPECT_EQ("HTTP/1.1 101 Switching Protocols", first.ReadResponse().status());
  EXPECT_EQ("HTTP/1.1 101 Switching Protocols", second.ReadResponse().status());
  EXPECT_EQ(R"({"id":3,"ok":true,"result":{}})", second.ReadFrame().payload);
}

// A peer that goes while its walk is stuck gets nothing and frees its slot
// at once (the cap counts it no more).
TEST_F(AgentChannelWalkTest, APeerThatGoesWhileWaitingGetsNothing) {
  AgentChannelOptions options;
  options.max_connections = 1;
  StartWithTable(options);
  table_->Hold();
  Peer gone(socket_path_);
  Upgrade2(gone);
  ASSERT_TRUE(WaitFor([&] { return table_->stuck() == 1; }));
  ASSERT_EQ(0, shutdown(gone.fd(), SHUT_WR));
  EXPECT_TRUE(gone.ClosedSilently());
  Peer version(socket_path_);
  version.Send(Get("/json/version", TokenHeader()));
  EXPECT_EQ("HTTP/1.1 200 OK", version.ReadResponse().status());
  table_->Release();
}

// A peer that goes while its walk is still queued behind a stuck one is
// never walked for.
TEST_F(AgentChannelWalkTest, AQueuedWalkOfAPeerThatWentIsDropped) {
  StartWithTable();
  {
    Peer once(socket_path_);  // How many reads one walk takes.
    Upgrade2(once);
    ASSERT_EQ("HTTP/1.1 101 Switching Protocols", once.ReadResponse().status());
  }
  const int per_walk = table_->reads();
  ASSERT_GT(per_walk, 0);
  table_->Hold();
  Peer first(socket_path_);
  Upgrade2(first);
  ASSERT_TRUE(WaitFor([&] { return table_->stuck() == 1; }));
  {
    Peer queued(socket_path_);
    Upgrade2(queued);
  }  // Gone before its walk began.
  // Read after the departure: the channel has dropped it by the time this
  // is answered.
  Peer version(socket_path_);
  version.Send(Get("/json/version", TokenHeader()));
  ASSERT_EQ("HTTP/1.1 200 OK", version.ReadResponse().status());
  table_->Release();
  EXPECT_EQ("HTTP/1.1 101 Switching Protocols", first.ReadResponse().status());
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  EXPECT_EQ(2 * per_walk, table_->reads());
}

// Mac's stop does not wait for the auth queue (AgentCDPListener.swift:
// 304-321): Stop returns at once with a walk stuck, and the peer is closed.
TEST_F(AgentChannelWalkTest, StopDoesNotWaitForAStuckWalk) {
  AgentChannelOptions options;
  options.stop_wait_ms = 10000;
  StartWithTable(options);
  table_->Hold();
  Peer peer(socket_path_);
  Upgrade2(peer);
  ASSERT_TRUE(WaitFor([&] { return table_->stuck() == 1; }));
  const Clock::time_point before = Clock::now();
  channel_->Stop();
  EXPECT_LT(Clock::now() - before, std::chrono::milliseconds(1000));
  EXPECT_TRUE(peer.ClosedSilently());
  table_->Release();
  EXPECT_TRUE(WaitFor([&] { return table_->stuck() == 0; }));
}

}  // namespace
}  // namespace phi_client
