// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The sync HTTP port over the real curl client in its mode without a
// channel, against a loopback server only: client/test/http_test_server.py.
// What a request carries and what its answer becomes are Mac's
// DataCoreHTTP.request / answer (DataCoreHTTP.swift:104-169) and
// phi-data-core's include/phi_host.proto HttpRequest / HttpAnswer.

#include "client/store/data_core/sync_http_port.h"

#include <stdlib.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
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
using phi_datacore::sync::HttpResult;

constexpr char kToken[] = "y5b-token-marker";

// A token source a test scripts: it answers inside Get, or holds the call
// until the test answers it (from any thread), or answers "" (no token). It
// records every Invalidate.
class FakeTokenSource : public SyncTokenSource {
 public:
  void Get(std::function<void(std::string)> done) override {
    std::unique_lock<std::mutex> lock(mutex);
    ++gets;
    if (hold) {
      held.push_back(std::move(done));
      return;
    }
    const std::string answer = token;
    lock.unlock();
    done(answer);
  }
  void Invalidate(std::string value) override {
    std::lock_guard<std::mutex> lock(mutex);
    invalidated.push_back(std::move(value));
  }
  // Answers every held call with `token`.
  void AnswerHeld() {
    std::vector<std::function<void(std::string)>> calls;
    {
      std::lock_guard<std::mutex> lock(mutex);
      calls.swap(held);
    }
    for (auto& done : calls) {
      done(token);
    }
  }

  std::mutex mutex;
  std::string token = kToken;
  bool hold = false;
  int gets = 0;
  std::vector<std::function<void(std::string)>> held;
  std::vector<std::string> invalidated;
};

// Every answer and every note line, under a lock.
struct Record {
  std::mutex mutex;
  std::condition_variable changed;
  std::vector<HttpResult> results;
  std::vector<std::string> notes;

  std::function<void(HttpResult)> Done() {
    return [this](HttpResult result) {
      std::lock_guard<std::mutex> lock(mutex);
      results.push_back(std::move(result));
      changed.notify_all();
    };
  }
  std::function<void(const std::string&)> Note() {
    return [this](const std::string& line) {
      std::lock_guard<std::mutex> lock(mutex);
      notes.push_back(line);
    };
  }
  bool WaitFor(size_t count, int timeout_ms = 20000) {
    std::unique_lock<std::mutex> lock(mutex);
    return changed.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                            [&] { return results.size() >= count; });
  }
  HttpResult Last() {
    std::lock_guard<std::mutex> lock(mutex);
    return results.back();
  }
  size_t count() {
    std::lock_guard<std::mutex> lock(mutex);
    return results.size();
  }
  std::vector<std::string> Notes() {
    std::lock_guard<std::mutex> lock(mutex);
    return notes;
  }
};

HttpCall Call(std::string method,
              std::string path,
              std::optional<std::string> body = std::nullopt) {
  HttpCall call;
  call.method = std::move(method);
  call.path = std::move(path);
  call.body = std::move(body);
  // The fields the kernel fixes (datacore/sync/ports.h HttpCall).
  if (call.method == "GET") {
    call.headers.emplace_back("Cache-Control", "no-cache");
  }
  if (call.body) {
    call.headers.emplace_back("Content-Type", "application/octet-stream");
  }
  return call;
}

// The JSON object `json`, read by value.
// An empty object, with a failure, when `json` is no JSON object.
base::DictValue Dict(const std::string& json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict.has_value()) {
    ADD_FAILURE() << "not a JSON object: " << json;
    return base::DictValue();
  }
  return std::move(dict).value();
}

std::string StringAt(const base::DictValue& dict, std::string_view path) {
  const std::string* value = dict.FindStringByDottedPath(path);
  return value ? *value : std::string("(absent)");
}

bool Contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

class SyncHttpPortTest : public testing::Test {
 protected:
  static void SetUpTestSuite() {
    char pattern[] = "/tmp/phi-sync-http-test-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    suite_dir = pattern;
    suite_server = new HttpTestServer();
    suite_started = suite_server->Start(suite_dir);
  }
  static void TearDownTestSuite() {
    delete suite_server;
    suite_server = nullptr;
    if (!suite_dir.empty()) {
      std::error_code error;
      std::filesystem::remove_all(suite_dir, error);
      if (error) {
        ADD_FAILURE() << "could not remove " << suite_dir;
      }
    }
  }
  void SetUp() override {
    if (!suite_started) {
      GTEST_SKIP()
          << "no python3 + openssl: the local test server did not start";
    }
    for (const char* name :
         {"http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "all_proxy",
          "ALL_PROXY", "no_proxy", "NO_PROXY"}) {
      unsetenv(name);
    }
  }
  void TearDown() override {
    port_.reset();
    client_.reset();
  }

  void Make(const std::string& base, int idle_timeout_ms = kSyncIdleTimeoutMs) {
    CurlHttpOptions options = SyncHttpOptions(idle_timeout_ms);
    options.log = nullptr;  // Quiet in the tests.
    client_ = std::make_unique<CurlHttpClient>(options);
    ASSERT_TRUE(client_->available()) << client_->unavailable_reason();
    port_ = std::make_unique<SyncHttpPort>(base, &tokens_, client_.get(),
                                           record_.Note());
  }
  HttpResult SendAndWait(HttpCall call) {
    const size_t before = record_.count();
    port_->Send(std::move(call), record_.Done());
    if (!record_.WaitFor(before + 1)) {
      ADD_FAILURE() << "no answer";
      // Fails every expectation on an answer, "no response" included.
      HttpResult none;
      none.responded = true;
      none.status = 999;
      return none;
    }
    return record_.Last();
  }

  static std::string suite_dir;
  static HttpTestServer* suite_server;
  static bool suite_started;
  FakeTokenSource tokens_;
  Record record_;
  std::unique_ptr<CurlHttpClient> client_;
  std::unique_ptr<SyncHttpPort> port_;
};

std::string SyncHttpPortTest::suite_dir;
HttpTestServer* SyncHttpPortTest::suite_server = nullptr;
bool SyncHttpPortTest::suite_started = false;

TEST(SyncHttpOptionsTest, TheUsersLimits) {
  // 10 s to connect, 45 s without data, no total limit; 16 MiB.
  const CurlHttpOptions options = SyncHttpOptions();
  EXPECT_EQ(10000, options.connect_timeout_ms);
  EXPECT_EQ(45000, options.idle_timeout_ms);
  EXPECT_EQ(0, options.total_timeout_ms);
  EXPECT_EQ(size_t{16} * 1024 * 1024, options.max_response_bytes);
  EXPECT_TRUE(static_cast<bool>(options.log));
  EXPECT_EQ(1000, SyncHttpOptions(1000).idle_timeout_ms);
}

TEST_F(SyncHttpPortTest, AGetCarriesTheBearerAndTheKernelsFields) {
  Make(suite_server->HttpUrl("/"));
  const HttpResult result = SendAndWait(Call("GET", "/echo?q=a%20b&r=1"));
  ASSERT_TRUE(result.responded);
  EXPECT_EQ(200u, result.status);
  // http.server adds one Date field to every answer.
  EXPECT_EQ(1u, result.date.size());
  const base::DictValue echo = Dict(result.body);
  EXPECT_EQ("GET", StringAt(echo, "method"));
  EXPECT_EQ("/echo?q=a%20b&r=1", StringAt(echo, "path"));
  EXPECT_EQ(std::string("Bearer ") + kToken,
            StringAt(echo, "headers.authorization"));
  EXPECT_EQ("no-cache", StringAt(echo, "headers.cache-control"));
  EXPECT_EQ("(absent)", StringAt(echo, "headers.cookie"));
}

TEST_F(SyncHttpPortTest, ABodyArrivesAsItWas) {
  Make(suite_server->HttpUrl(""));
  const std::string bytes("a\0b\xff", 4);
  const HttpResult result = SendAndWait(Call("POST", "/echo", bytes));
  ASSERT_TRUE(result.responded);
  const base::DictValue echo = Dict(result.body);
  EXPECT_EQ("POST", StringAt(echo, "method"));
  // The server reads the body as Latin-1, so 0xff comes back as U+00FF.
  EXPECT_EQ(std::string("a\0b\xc3\xbf", 5), StringAt(echo, "body"));
  EXPECT_EQ("4", StringAt(echo, "headers.content-length"));
  EXPECT_EQ("application/octet-stream", StringAt(echo, "headers.content-type"));
  // A present body of no bytes is sent as one.
  const HttpResult empty = SendAndWait(Call("PUT", "/echo", std::string()));
  const base::DictValue put = Dict(empty.body);
  EXPECT_EQ("PUT", StringAt(put, "method"));
  EXPECT_EQ("0", StringAt(put, "headers.content-length"));
}

TEST_F(SyncHttpPortTest, AnAnswerOverSixteenMebibytesIsNoResponse) {
  Make(suite_server->HttpUrl(""));
  const size_t limit = size_t{16} * 1024 * 1024;
  const HttpResult at =
      SendAndWait(Call("GET", "/big?n=" + std::to_string(limit)));
  ASSERT_TRUE(at.responded);
  EXPECT_EQ(limit, at.body.size());
  const HttpResult over =
      SendAndWait(Call("GET", "/big?n=" + std::to_string(limit + 1)));
  EXPECT_FALSE(over.responded);
  EXPECT_TRUE(over.body.empty());
}

// A path that is no path is not sent and asks for no
// token.
TEST_F(SyncHttpPortTest, APathWithoutASlashIsNotSent) {
  Make(suite_server->HttpUrl(""));
  const HttpResult result = SendAndWait(Call("GET", "echo"));
  EXPECT_FALSE(result.responded);
  std::lock_guard<std::mutex> lock(tokens_.mutex);
  EXPECT_EQ(0, tokens_.gets);
}

// The port destroyed while a request is under way, and while its
// token is still being fetched.
TEST_F(SyncHttpPortTest, NothingHappensAfterThePortIsGone) {
  Make(suite_server->HttpUrl(""));
  port_->Send(Call("GET", "/sleep?ms=600"), record_.Done());
  {
    std::lock_guard<std::mutex> lock(tokens_.mutex);
    tokens_.hold = true;
  }
  port_->Send(Call("GET", "/echo"), record_.Done());
  port_.reset();
  tokens_.AnswerHeld();
  std::this_thread::sleep_for(std::chrono::milliseconds(1200));
  EXPECT_EQ(0u, record_.count());
  EXPECT_TRUE(record_.Notes().empty());
}

// A request the client refuses completes inside its Send (curl_http_client.h:
// a header with a line break). Its `done` runs outside the port's lock: here
// it waits for another thread that destroys the port, which takes that lock.
TEST_F(SyncHttpPortTest, ARefusedRequestIsAnsweredOutsideThePortsLock) {
  Make(suite_server->HttpUrl(""));
  HttpCall call = Call("GET", "/echo");
  call.headers.emplace_back("X-Test", "a\r\nb");
  std::mutex mutex;
  std::condition_variable changed;
  bool destroyed = false;
  bool destroyed_in_time = false;
  int calls = 0;
  bool responded = true;
  std::thread destroyer;
  port_->Send(std::move(call), [&](const HttpResult& result) {
    ++calls;
    responded = result.responded;
    destroyer = std::thread([&] {
      port_.reset();
      std::lock_guard<std::mutex> lock(mutex);
      destroyed = true;
      changed.notify_all();
    });
    std::unique_lock<std::mutex> lock(mutex);
    destroyed_in_time = changed.wait_for(lock, std::chrono::seconds(2),
                                         [&] { return destroyed; });
  });
  // Joined here: a port lock still held inside `done` is let go by now.
  if (destroyer.joinable()) {
    destroyer.join();
  }
  EXPECT_EQ(1, calls);
  EXPECT_FALSE(responded);
  EXPECT_TRUE(destroyed_in_time);
}

// The note says the method, the path without its query, the
// outcome and the times; never the token, the query, a header or the body.
TEST_F(SyncHttpPortTest, TheNoteKeepsTheSecretsOut) {
  Make(suite_server->HttpUrl(""));
  HttpCall call = Call("POST", "/echo?query-marker=1", "body-marker");
  call.headers.emplace_back("X-Test", "header-marker");
  const HttpResult result = SendAndWait(std::move(call));
  ASSERT_TRUE(result.responded);
  // The note is written before `done` runs.
  const std::vector<std::string> notes = record_.Notes();
  ASSERT_EQ(1u, notes.size());
  const std::string& line = notes[0];
  EXPECT_EQ(
      0u, line.rfind("http POST /echo: status 200, " +
                         std::to_string(result.body.size()) + " bytes, token ",
                     0))
      << line;
  EXPECT_TRUE(Contains(line, " ms, request ")) << line;
  EXPECT_EQ(line.size() - 3, line.rfind(" ms")) << line;
  for (const char* secret : {kToken, "query-marker", "body-marker",
                             "header-marker", "Bearer", "?"}) {
    EXPECT_FALSE(Contains(line, secret)) << secret << " in " << line;
  }
  // A transport failure is "no response".
  const HttpResult over =
      SendAndWait(Call("GET", "/big?n=" + std::to_string(17 * 1024 * 1024)));
  EXPECT_FALSE(over.responded);
  const std::vector<std::string> both = record_.Notes();
  ASSERT_EQ(2u, both.size());
  EXPECT_EQ(0u, both[1].rfind("http GET /big: no response, token ", 0))
      << both[1];
}

}  // namespace
}  // namespace phi_client
