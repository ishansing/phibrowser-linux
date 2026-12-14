// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/sync_stream_port.h"

#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/curl_http_client.h"
#include "client/store/data_core/sync_token_source.h"
#include "client/test/http_test_server.h"
#include "datacore/sync/ports.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_datacore::sync::HttpCall;
using phi_datacore::sync::StreamEvents;
using phi_datacore::sync::StreamResponseHead;
using Clock = std::chrono::steady_clock;

constexpr char kToken[] = "y6-test-token";

int Ms(Clock::time_point from) {
  return static_cast<int>(
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from)
          .count());
}

bool Contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

// The kernel's call for the stream (datacore/sync/stream_pump.cc: GET of
// the core's path with Accept: text/event-stream).
HttpCall StreamCall(const std::string& path) {
  HttpCall call;
  call.method = "GET";
  call.path = path;
  call.headers = {{"Accept", "text/event-stream"}};
  return call;
}

// A shared, ordered log of what the events and the token source saw.
struct Log {
  std::mutex mutex;
  std::condition_variable changed;
  std::vector<std::string> entries;

  void Add(std::string entry) {
    std::lock_guard<std::mutex> lock(mutex);
    entries.push_back(std::move(entry));
    changed.notify_all();
  }
};

// The kernel's side, recorded: thread-safe; counts what came after the test
// marked the stream closed.
class RecordingEvents : public StreamEvents {
 public:
  explicit RecordingEvents(Log* log = nullptr) : log_(log) {}

  void OnHead(StreamResponseHead head) override {
    Note("head");
    std::lock_guard<std::mutex> lock(mutex_);
    heads_.push_back(std::move(head));
  }
  void OnBytes(std::string bytes) override {
    Note("bytes");
    std::lock_guard<std::mutex> lock(mutex_);
    body_ += bytes;
    changed_.notify_all();
  }
  void OnEnded() override {
    Note("ended");
    std::lock_guard<std::mutex> lock(mutex_);
    ++ended_;
    ended_at_ = Clock::now();
  }
  void OnNoResponse() override {
    Note("no_response");
    std::lock_guard<std::mutex> lock(mutex_);
    ++no_response_;
    ended_at_ = Clock::now();
  }

  // |done| is called without the lock held (it may use the accessors).
  bool WaitUntil(const std::function<bool()>& done, int timeout_ms = 15000) {
    const auto start = Clock::now();
    while (!done()) {
      if (Ms(start) > timeout_ms) {
        return false;
      }
      std::unique_lock<std::mutex> lock(mutex_);
      changed_.wait_for(lock, std::chrono::milliseconds(20));
    }
    return true;
  }
  bool WaitForBody(const std::string& part, int timeout_ms = 15000) {
    return WaitUntil([&] { return Contains(body(), part); }, timeout_ms);
  }
  bool WaitForEnd(int timeout_ms = 15000) {
    return WaitUntil([&] { return ended() + no_response() > 0; }, timeout_ms);
  }
  // From now on every event counts as late.
  void MarkClosed() {
    std::lock_guard<std::mutex> lock(mutex_);
    closed_ = true;
  }

  std::vector<std::string> order() {
    std::lock_guard<std::mutex> lock(mutex_);
    return order_;
  }
  std::vector<StreamResponseHead> heads() {
    std::lock_guard<std::mutex> lock(mutex_);
    return heads_;
  }
  std::string body() {
    std::lock_guard<std::mutex> lock(mutex_);
    return body_;
  }
  int ended() {
    std::lock_guard<std::mutex> lock(mutex_);
    return ended_;
  }
  int no_response() {
    std::lock_guard<std::mutex> lock(mutex_);
    return no_response_;
  }
  int events() {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(order_.size());
  }
  int late() {
    std::lock_guard<std::mutex> lock(mutex_);
    return late_;
  }
  Clock::time_point ended_at() {
    std::lock_guard<std::mutex> lock(mutex_);
    return ended_at_;
  }

 private:
  void Note(const std::string& what) {
    if (log_) {
      log_->Add(what);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    order_.push_back(what);
    if (closed_) {
      ++late_;
    }
    changed_.notify_all();
  }

  Log* log_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::vector<std::string> order_;
  std::vector<StreamResponseHead> heads_;
  std::string body_;
  int ended_ = 0;
  int no_response_ = 0;
  int late_ = 0;
  bool closed_ = false;
  Clock::time_point ended_at_;
};

// A scripted SyncTokenSource: answers inside Get, or holds the answer until
// the test gives it (Answer, from another thread); records Invalidate.
class FakeTokenSource : public SyncTokenSource {
 public:
  explicit FakeTokenSource(std::string token,
                           bool late = false,
                           Log* log = nullptr)
      : token_(std::move(token)), late_(late), log_(log) {}

  void Get(std::function<void(std::string)> done) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ++gets_;
      if (late_) {
        pending_.push_back(std::move(done));
        return;
      }
    }
    done(token_);
  }
  void Invalidate(std::string token) override {
    if (log_) {
      log_->Add("invalidate");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    invalidated_.push_back(std::move(token));
  }

  // Answers every held Get, on a thread of its own (as the UI thread).
  void Answer() {
    std::vector<std::function<void(std::string)>> pending;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      pending.swap(pending_);
    }
    std::thread([&] {
      for (auto& done : pending) {
        done(token_);
      }
    }).join();
  }
  std::vector<std::string> invalidated() {
    std::lock_guard<std::mutex> lock(mutex_);
    return invalidated_;
  }
  int gets() {
    std::lock_guard<std::mutex> lock(mutex_);
    return gets_;
  }

 private:
  const std::string token_;
  const bool late_;
  Log* log_;
  std::mutex mutex_;
  std::vector<std::function<void(std::string)>> pending_;
  std::vector<std::string> invalidated_;
  int gets_ = 0;
};

// A TCP listener on 127.0.0.1 that never accepts: the TCP handshake
// completes from the backlog, a TLS hello is never answered (as the curl
// client's tests' SilentListener).
class SilentListener {
 public:
  SilentListener() {
    fd_ = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    if (fd_ < 0 ||
        bind(fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) !=
            0 ||
        listen(fd_, 4) != 0 ||
        getsockname(fd_, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
      return;
    }
    port_ = ntohs(address.sin_port);
  }
  ~SilentListener() {
    if (fd_ >= 0) {
      close(fd_);
    }
  }
  int port() const { return port_; }

 private:
  int fd_ = -1;
  int port_ = 0;
};

class SyncStreamPortTest : public ::testing::Test {
 protected:
  void SetUp() override {
    for (const char* name :
         {"http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "all_proxy",
          "ALL_PROXY", "no_proxy", "NO_PROXY"}) {
      unsetenv(name);
    }
    options_ = SyncStreamOptions();
    options_.log = [this](const std::string& line) {
      std::lock_guard<std::mutex> lock(log_mutex_);
      client_log_.push_back(line);
    };
  }

  void MakeClient() {
    client_ = std::make_unique<CurlHttpClient>(options_);
    ASSERT_TRUE(client_->available()) << client_->unavailable_reason();
  }
  void MakePort(const std::string& base, SyncTokenSource* tokens) {
    MakeClient();
    port_ = std::make_unique<SyncStreamPort>(base, tokens, client_.get());
  }

  void TearDown() override {
    port_.reset();
    client_.reset();
  }

  CurlHttpOptions options_;
  std::unique_ptr<CurlHttpClient> client_;
  std::unique_ptr<SyncStreamPort> port_;
  std::mutex log_mutex_;
  std::vector<std::string> client_log_;
};

// The fields, Accept among them: the request is sent to the test server's
// /echo, whose body is what it received.
TEST_F(SyncStreamPortTest, TheKernelsFieldsAndTheBearerAreSent) {
  char pattern[] = "/tmp/phi-stream-test-XXXXXX";
  ASSERT_NE(nullptr, mkdtemp(pattern));
  const std::string dir = pattern;
  HttpTestServer server;
  if (!server.Start(dir)) {
    GTEST_SKIP() << "no python3 + openssl: the local test server did not start";
  }
  FakeTokenSource tokens(kToken);
  MakePort(server.HttpUrl(""), &tokens);
  auto events = std::make_shared<RecordingEvents>();
  port_->Open(StreamCall("/echo?client_id=abc"), events);
  ASSERT_TRUE(events->WaitForEnd());
  EXPECT_EQ(1, events->ended());
  const base::DictValue echo =
      base::JSONReader::ReadDict(events->body()).value_or(base::DictValue());
  ASSERT_FALSE(echo.empty()) << events->body();
  EXPECT_EQ("GET", *echo.FindString("method"));
  EXPECT_EQ("/echo?client_id=abc", *echo.FindString("path"));
  const base::DictValue* headers = echo.FindDict("headers");
  ASSERT_TRUE(headers);
  EXPECT_EQ("text/event-stream", *headers->FindString("accept"));
  EXPECT_EQ(std::string("Bearer ") + kToken,
            *headers->FindString("authorization"));
  EXPECT_EQ(nullptr, headers->FindString("cookie"));
  server.Stop();
  const std::string cmd = "rm -rf '" + dir + "'";
  EXPECT_EQ(0, system(cmd.c_str()));
}

// A path that does not start with a slash is not sent.
TEST_F(SyncStreamPortTest, APathWithoutASlashIsNoResponse) {
  FakeTokenSource tokens(kToken);
  MakePort("http://127.0.0.1:9", &tokens);
  auto events = std::make_shared<RecordingEvents>();
  port_->Open(StreamCall("sync/invalidations"), events);
  ASSERT_TRUE(events->WaitForEnd(3000));
  EXPECT_EQ(std::vector<std::string>{"no_response"}, events->order());
  EXPECT_EQ(0, tokens.gets());
}

// The connect limit: a host that never answers the TLS
// hello is no response after the limit.
TEST_F(SyncStreamPortTest, TheConnectLimitIsNoResponse) {
  SilentListener listener;
  ASSERT_NE(0, listener.port());
  options_.connect_timeout_ms = 500;
  FakeTokenSource tokens(kToken);
  MakePort("https://127.0.0.1:" + std::to_string(listener.port()), &tokens);
  auto events = std::make_shared<RecordingEvents>();
  const auto start = Clock::now();
  port_->Open(StreamCall("/sync/invalidations?client_id=a"), events);
  ASSERT_TRUE(events->WaitForEnd(5000));
  const int after =
      static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                           events->ended_at() - start)
                           .count());
  EXPECT_GE(after, 450);
  EXPECT_LE(after, 2000);
  EXPECT_EQ(std::vector<std::string>{"no_response"}, events->order());
}

// The product's values, as Mac's.
TEST(SyncStreamOptionsTest, AsDecidedTenSecondsToConnectFortyFiveWithNoData) {
  const CurlHttpOptions options = SyncStreamOptions();
  EXPECT_EQ(10000, options.connect_timeout_ms);
  EXPECT_EQ(45000, options.idle_timeout_ms);
  EXPECT_EQ(0, options.total_timeout_ms);
}

}  // namespace
}  // namespace phi_client
