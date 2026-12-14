// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/curl_http_client.h"

#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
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
#include "client/curl_api.h"
#include "client/http_client.h"
#include "client/reader_image_inliner.h"
#include "client/test/fake_ui_poster.h"
#include "client/test/http_test_server.h"
#include "client/ui_channel.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using Clock = std::chrono::steady_clock;

int Ms(Clock::time_point from) {
  return static_cast<int>(
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from)
          .count());
}

// What these tests rely on, from the header: a request never blocks the
// caller and completes once on the UI thread; verification is never off;
// the limits and the redirect policy of CurlHttpOptions. Expectations of
// what Windows does are cited there (phi_http.h).
class CurlHttpClientTest : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    char pattern[] = "/tmp/phi-http-test-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    suite_dir = pattern;
    suite_server = new HttpTestServer();
    suite_started = suite_server->Start(suite_dir);
  }
  static void TearDownTestSuite() {
    delete suite_server;
    suite_server = nullptr;
    if (!suite_dir.empty()) {
      std::string cmd = "rm -rf '" + suite_dir + "'";
      if (system(cmd.c_str()) != 0) {
        ADD_FAILURE() << "could not remove " << suite_dir;
      }
    }
  }
  void SetUp() override {
    if (!suite_started) {
      GTEST_SKIP()
          << "no python3 + openssl: the local test server did not start";
    }
    ClearProxyEnvironment();  // The developer's own proxy must not matter.
    channel_ = std::make_unique<UiChannel>(&poster_, 5);
    options_.ca_file = suite_server->ca_file();
  }
  static void ClearProxyEnvironment() {
    for (const char* name :
         {"http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "all_proxy",
          "ALL_PROXY", "no_proxy", "NO_PROXY"}) {
      unsetenv(name);
    }
  }
  void TearDown() override {
    ClearProxyEnvironment();
    client_.reset();
    if (channel_) {
      channel_->Shutdown();
    }
  }

  void MakeClient() {
    client_ = std::make_unique<CurlHttpClient>(channel_.get(), options_);
    ASSERT_TRUE(client_->available()) << client_->unavailable_reason();
  }

  // Runs the "UI thread" until `done` or the timeout.
  bool Wait(const std::function<bool()>& done, int timeout_ms = 15000) {
    auto start = Clock::now();
    while (!done()) {
      if (Ms(start) > timeout_ms) {
        return false;
      }
      poster_.Advance(5);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
  }

  struct Result {
    int calls = 0;
    HttpResponse response;
  };
  uint64_t Start(const HttpRequest& request, Result* result) {
    return client_->SendCancelable(request, [result](HttpResponse r) {
      ++result->calls;
      result->response = std::move(r);
    });
  }
  HttpResponse Do(const HttpRequest& request) {
    Result result;
    Start(request, &result);
    EXPECT_TRUE(Wait([&] { return result.calls > 0; }));
    // Once: nothing more arrives afterwards.
    poster_.Advance(50);
    EXPECT_EQ(1, result.calls);
    return result.response;
  }
  std::string server_url_redirect() {
    return suite_server->TlsUrl("/redirect?to=" +
                                suite_server->TlsUrl("/echo?landed=1"));
  }
  static HttpRequest Get(const std::string& url) {
    HttpRequest r;
    r.method = "GET";
    r.url = url;
    return r;
  }

  static std::string suite_dir;
  static HttpTestServer* suite_server;
  static bool suite_started;
  FakeUiPoster poster_;
  std::unique_ptr<UiChannel> channel_;
  CurlHttpOptions options_;
  std::unique_ptr<CurlHttpClient> client_;
};

std::string CurlHttpClientTest::suite_dir;
HttpTestServer* CurlHttpClientTest::suite_server = nullptr;
bool CurlHttpClientTest::suite_started = false;

bool Contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

// --- the URL policy ---

TEST(IsUrlAllowedTest, HttpsAnywhereHttpOnlyToLoopback) {
  EXPECT_TRUE(IsUrlAllowed("https://example.com/a?b=c"));
  EXPECT_TRUE(IsUrlAllowed("https://example.com:8443/"));
  EXPECT_TRUE(IsUrlAllowed("HTTPS://Example.com/"));
  EXPECT_TRUE(IsUrlAllowed("http://127.0.0.1/"));
  EXPECT_TRUE(IsUrlAllowed("http://127.0.0.1:8080/x"));
  EXPECT_TRUE(IsUrlAllowed("http://localhost:1/"));
  EXPECT_TRUE(IsUrlAllowed("http://[::1]:2/"));
  EXPECT_FALSE(IsUrlAllowed("http://example.com/"));
  EXPECT_FALSE(IsUrlAllowed("http://127.0.0.1.example.com/"));
  EXPECT_FALSE(IsUrlAllowed("http://localhost.example.com/"));
  EXPECT_FALSE(IsUrlAllowed("http://example.com:80@127.0.0.1/"));
  EXPECT_FALSE(IsUrlAllowed("ftp://example.com/"));
  EXPECT_FALSE(IsUrlAllowed("file:///etc/passwd"));
  EXPECT_FALSE(IsUrlAllowed("gopher://127.0.0.1/"));
  EXPECT_FALSE(IsUrlAllowed("https://user:pw@example.com/"));
  EXPECT_FALSE(IsUrlAllowed("https://user@example.com/"));
  EXPECT_FALSE(IsUrlAllowed("https:///path"));
  EXPECT_FALSE(IsUrlAllowed("https://"));
  EXPECT_FALSE(IsUrlAllowed(""));
  EXPECT_FALSE(IsUrlAllowed("example.com"));
  EXPECT_FALSE(IsUrlAllowed("https://exa mple.com/"));
  EXPECT_FALSE(IsUrlAllowed("https://example.com/\r\nX: y"));
}

// --- the library ---

TEST(CurlApiTest, ALibraryThatIsNotThereIsAnErrorNotACrash) {
  std::string error;
  auto api = CurlApi::Load({"libphi-no-such-library.so.9"}, &error);
  EXPECT_EQ(nullptr, api);
  EXPECT_NE(std::string::npos, error.find("libphi-no-such-library.so.9"));
}

TEST(CurlApiTest, AFileThatIsNotLibcurlIsRefused) {
  std::string error;
  // libm opens and lacks every curl entry point.
  auto api = CurlApi::Load({"libm.so.6"}, &error);
  EXPECT_EQ(nullptr, api);
  EXPECT_FALSE(error.empty());
}

TEST(CurlApiTest, TheSystemLibraryLoadsWithATlsBackEnd) {
  std::string error;
  auto api = CurlApi::Load(CurlApi::DefaultSonames(), &error);
  if (!api) {
    GTEST_SKIP() << "no libcurl on this machine: " << error;
  }
  EXPECT_FALSE(api->version.empty());
  EXPECT_FALSE(api->ssl_version.empty());
  EXPECT_FALSE(api->soname.empty());
}

// --- the client ---

TEST_F(CurlHttpClientTest, AGetOverPlainHttpToLoopback) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/echo?a=1")));
  EXPECT_TRUE(r.transport_ok);
  EXPECT_EQ(200, r.status);
  EXPECT_TRUE(Contains(r.body, "\"method\": \"GET\""));
  EXPECT_TRUE(Contains(r.body, "\"path\": \"/echo?a=1\""));
  EXPECT_TRUE(Contains(r.body, "\"user-agent\": \"PhiBrowser-Linux\""));
}

TEST_F(CurlHttpClientTest, APostCarriesItsHeadersAndABinaryBody) {
  MakeClient();
  HttpRequest request;
  request.method = "POST";
  request.url = suite_server->HttpUrl("/echo");
  request.headers = {{"Content-Type", "application/json"},
                     {"X-Phi-Test", "yes"}};
  request.body = std::string("a\0b\xff", 4);
  HttpResponse r = Do(request);
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ(200, r.status);
  EXPECT_TRUE(Contains(r.body, "\"method\": \"POST\""));
  EXPECT_TRUE(Contains(r.body, "\"x-phi-test\": \"yes\""));
  EXPECT_TRUE(Contains(r.body, "\"content-type\": \"application/json\""));
  EXPECT_TRUE(Contains(r.body, "\"content-length\": \"4\""));
  EXPECT_TRUE(Contains(r.body, "\"body\": \"a\\u0000b\\u00ff\""));
}

TEST_F(CurlHttpClientTest, PutAndDeleteUseTheirMethod) {
  MakeClient();
  HttpRequest put;
  put.method = "PUT";
  put.url = suite_server->HttpUrl("/echo");
  put.body = "x";
  EXPECT_TRUE(Contains(Do(put).body, "\"method\": \"PUT\""));
  HttpRequest del;
  del.method = "DELETE";
  del.url = suite_server->HttpUrl("/echo");
  EXPECT_TRUE(Contains(Do(del).body, "\"method\": \"DELETE\""));
}

// phi-data-core's include/phi_host.proto HttpMethod PATCH: the method, the
// body and its length arrive.
TEST_F(CurlHttpClientTest, APatchCarriesItsBody) {
  MakeClient();
  HttpRequest patch;
  patch.method = "PATCH";
  patch.url = suite_server->HttpUrl("/echo");
  patch.headers = {{"Content-Type", "application/json"}};
  patch.body = R"({"a":1})";
  HttpResponse r = Do(patch);
  ASSERT_TRUE(r.transport_ok);
  EXPECT_TRUE(Contains(r.body, "\"method\": \"PATCH\"")) << r.body;
  EXPECT_TRUE(Contains(r.body, "\"content-length\": \"7\"")) << r.body;
  EXPECT_TRUE(Contains(r.body, R"("body": "{\"a\":1}")")) << r.body;
}

// A PUT or PATCH whose body is present and empty goes with a body of
// zero bytes, as a POST does; a GET, and a PUT without a body, have none.
TEST_F(CurlHttpClientTest, APresentEmptyBodyIsSentAsZeroBytes) {
  MakeClient();
  for (const char* method : {"PUT", "PATCH"}) {
    HttpRequest request;
    request.method = method;
    request.url = suite_server->HttpUrl("/echo");
    request.has_body = true;
    HttpResponse r = Do(request);
    ASSERT_TRUE(r.transport_ok) << method;
    EXPECT_TRUE(Contains(r.body, "\"content-length\": \"0\"")) << r.body;
  }
  HttpRequest bodiless;
  bodiless.method = "PUT";
  bodiless.url = suite_server->HttpUrl("/echo");
  EXPECT_FALSE(Contains(Do(bodiless).body, "content-length"));
  EXPECT_FALSE(
      Contains(Do(Get(suite_server->HttpUrl("/echo"))).body, "content-length"));
  // A GET with a present body would go out as a POST: refused.
  HttpRequest get = Get(suite_server->HttpUrl("/echo"));
  get.has_body = true;
  EXPECT_FALSE(Do(get).transport_ok);
}

TEST_F(CurlHttpClientTest, AnErrorStatusIsAnAnswerWithItsBody) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/status/401")));
  EXPECT_TRUE(r.transport_ok);
  EXPECT_EQ(401, r.status);
  EXPECT_EQ("status body", r.body);
  r = Do(Get(suite_server->HttpUrl("/status/503")));
  EXPECT_TRUE(r.transport_ok);
  EXPECT_EQ(503, r.status);
}

// What the answer says it is (an avatar must be an image).
TEST_F(CurlHttpClientTest, TheAnswersContentTypeComesBack) {
  MakeClient();
  EXPECT_EQ("application/json",
            Do(Get(suite_server->HttpUrl("/echo"))).content_type);
  // The test server's /status/<n> sends no Content-Type.
  EXPECT_EQ("", Do(Get(suite_server->HttpUrl("/status/200"))).content_type);
}

// phi-data-core's include/phi_host.proto HttpResponse.date, retry_after (every
// field, one value each, as it came): both fields of each name, in order,
// whatever the case of the name, without the spaces and tabs around them.
TEST_F(CurlHttpClientTest, EveryDateAndRetryAfterFieldComesBack) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/two-dates")));
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ((std::vector<std::string>{"first date", "second date"}), r.date);
  EXPECT_EQ((std::vector<std::string>{"7", "120"}), r.retry_after);
}

// An informational head (103) is not the answer: only the final
// head's fields count.
TEST_F(CurlHttpClientTest, OnlyTheFinalHeadsFieldsComeBack) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/early-hints")));
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ(200, r.status);
  EXPECT_EQ(std::vector<std::string>{"final date"}, r.date);
  EXPECT_TRUE(r.retry_after.empty());
  EXPECT_EQ("ok", r.body);
}

// The head's fields only: a chunked body's trailer is not the head
// (libcurl hands trailer lines to the same callback).
TEST_F(CurlHttpClientTest, ATrailersFieldsAreNotTheHeads) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/trailer-date")));
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ("ok", r.body);
  EXPECT_EQ(std::vector<std::string>{"head date"}, r.date);
  EXPECT_TRUE(r.retry_after.empty());
}

// None in the answer, or no answer at all: nothing.
TEST_F(CurlHttpClientTest, NoSuchFieldOrNoAnswerGivesNoValues) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/no-date")));
  ASSERT_TRUE(r.transport_ok);
  EXPECT_TRUE(r.date.empty());
  EXPECT_TRUE(r.retry_after.empty());
  HttpResponse failed = Do(Get(suite_server->WrongNameUrl("/two-dates")));
  EXPECT_FALSE(failed.transport_ok);
  EXPECT_TRUE(failed.date.empty());
  EXPECT_TRUE(failed.retry_after.empty());
}

TEST_F(CurlHttpClientTest, AChunkedBodyIsJoined) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/chunked")));
  EXPECT_EQ("abcdefgh", r.body);
}

TEST_F(CurlHttpClientTest, SendDoesNotBlockAndDoneIsNeverCalledInsideSend) {
  MakeClient();
  Result result;
  auto start = Clock::now();
  Start(Get(suite_server->HttpUrl("/sleep?ms=400")), &result);
  EXPECT_LT(Ms(start), 150);
  EXPECT_EQ(0, result.calls);
  poster_.Advance(10);
  EXPECT_EQ(0, result.calls);  // the server is still asleep
  ASSERT_TRUE(Wait([&] { return result.calls > 0; }));
  EXPECT_GE(Ms(start), 350);
  EXPECT_EQ(200, result.response.status);
}

TEST_F(CurlHttpClientTest, ManyRequestsRunTogetherAndEachCompletesOnce) {
  MakeClient();
  constexpr int kCount = 20;
  std::vector<Result> results(kCount);
  auto start = Clock::now();
  for (int i = 0; i < kCount; ++i) {
    Start(Get(suite_server->HttpUrl("/sleep?ms=300")), &results[i]);
  }
  ASSERT_TRUE(Wait([&] {
    for (auto& r : results) {
      if (r.calls == 0) {
        return false;
      }
    }
    return true;
  }));
  EXPECT_LT(Ms(start), 2500);  // one after the other would be 6 s
  poster_.Advance(50);
  for (auto& r : results) {
    EXPECT_EQ(1, r.calls);
    EXPECT_EQ(200, r.response.status);
  }
}

TEST_F(CurlHttpClientTest, CancelCompletesAHungRequestAtOnce) {
  MakeClient();
  Result result;
  uint64_t id = Start(Get(suite_server->HttpUrl("/hang")), &result);
  poster_.Advance(10);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  auto start = Clock::now();
  client_->Cancel(id);
  ASSERT_TRUE(Wait([&] { return result.calls > 0; }, 3000));
  EXPECT_LT(Ms(start), 500);
  EXPECT_FALSE(result.response.transport_ok);
  poster_.Advance(50);
  EXPECT_EQ(1, result.calls);
}

TEST_F(CurlHttpClientTest, CancelOfAnUnknownOrFinishedIdDoesNothing) {
  MakeClient();
  client_->Cancel(12345);
  Result result;
  uint64_t id = Start(Get(suite_server->HttpUrl("/status/200")), &result);
  ASSERT_TRUE(Wait([&] { return result.calls > 0; }));
  client_->Cancel(id);
  poster_.Advance(50);
  EXPECT_EQ(1, result.calls);
  EXPECT_TRUE(result.response.transport_ok);
}

TEST_F(CurlHttpClientTest, ATimeoutIsATransportFailure) {
  options_.total_timeout_ms = 300;
  MakeClient();
  auto start = Clock::now();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/sleep?ms=3000")));
  EXPECT_FALSE(r.transport_ok);
  EXPECT_EQ(0, r.status);
  EXPECT_LT(Ms(start), 2000);
}

TEST_F(CurlHttpClientTest, ABodyOverTheLimitIsATransportFailure) {
  options_.max_response_bytes = 1000;
  MakeClient();
  HttpResponse small = Do(Get(suite_server->HttpUrl("/big?n=1000")));
  EXPECT_TRUE(small.transport_ok);
  EXPECT_EQ(1000u, small.body.size());
  HttpResponse big = Do(Get(suite_server->HttpUrl("/big?n=1001")));
  EXPECT_FALSE(big.transport_ok);
  EXPECT_TRUE(big.body.empty());
  // A body that is not announced (chunked) is cut at the limit too.
  options_.max_response_bytes = 4;
  MakeClient();
  EXPECT_FALSE(Do(Get(suite_server->HttpUrl("/chunked"))).transport_ok);
}

// The sync requests' read limit is 16 MiB: exactly the limit is an answer,
// one byte more is not.
TEST_F(CurlHttpClientTest, TheSixteenMebibyteLimitIsExact) {
  options_.max_response_bytes = size_t{16} * 1024 * 1024;
  MakeClient();
  HttpResponse at = Do(Get(suite_server->HttpUrl("/big?n=16777216")));
  ASSERT_TRUE(at.transport_ok);
  EXPECT_EQ(size_t{16} * 1024 * 1024, at.body.size());
  EXPECT_FALSE(Do(Get(suite_server->HttpUrl("/big?n=16777217"))).transport_ok);
}

// Cut when no data at all moved for the limit, no limit on the whole
// request. (i) Silence after the head ends the
// transfer near the limit.
TEST_F(CurlHttpClientTest, NoDataForTheIdleLimitIsATransportFailure) {
  std::vector<std::string> logged;
  options_.log = [&](const std::string& line) { logged.push_back(line); };
  options_.idle_timeout_ms = 2000;
  options_.total_timeout_ms = 0;
  MakeClient();
  auto start = Clock::now();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/head-then-pause?ms=4000")));
  EXPECT_FALSE(r.transport_ok);
  EXPECT_GE(Ms(start), 2000);
  EXPECT_LT(Ms(start), 3500);
  ASSERT_FALSE(logged.empty());
  EXPECT_EQ("http: no data for 2000 ms", logged.back());
}

// (ii) A body that keeps moving, one byte every 1.5 s, is never cut by a 2 s
// idle limit, though it takes 6 s (an averaged low-speed limit of 1 byte/s
// would cut it).
TEST_F(CurlHttpClientTest, ASlowButMovingBodyIsNotCut) {
  options_.idle_timeout_ms = 2000;
  options_.total_timeout_ms = 0;
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/trickle?n=4&ms=1500")));
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ("tttt", r.body);
}

// (iii) Waiting for the head after the request went out counts as no data.
TEST_F(CurlHttpClientTest, WaitingForTheHeadCountsAsNoData) {
  options_.idle_timeout_ms = 2000;
  options_.total_timeout_ms = 0;
  MakeClient();
  auto start = Clock::now();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/sleep?ms=4000")));
  EXPECT_FALSE(r.transport_ok);
  EXPECT_GE(Ms(start), 2000);
  EXPECT_LT(Ms(start), 3500);
}

// A total limit of 0 is none. The same slow answer is cut by a
// total limit and completes without one. (A guard: libcurl's own meaning of
// 0; it passed before the change.)
TEST_F(CurlHttpClientTest, ATotalLimitOfZeroIsNone) {
  options_.total_timeout_ms = 1500;
  MakeClient();
  EXPECT_FALSE(
      Do(Get(suite_server->HttpUrl("/trickle?n=3&ms=1000"))).transport_ok);
  options_.total_timeout_ms = 0;
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/trickle?n=3&ms=1000")));
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ("ttt", r.body);
}

// A TCP listener on 127.0.0.1 that never accepts: the kernel completes the
// TCP handshake from its backlog, a TLS hello is never answered.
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

// The connect phase (TCP and TLS) is the connect limit's; the idle
// limit starts after it.
TEST_F(CurlHttpClientTest, TheConnectPhaseIsTheConnectLimits) {
  SilentListener listener;
  ASSERT_NE(0, listener.port());
  const std::string url =
      "https://127.0.0.1:" + std::to_string(listener.port()) + "/";
  options_.connect_timeout_ms = 500;
  options_.total_timeout_ms = 0;
  MakeClient();
  auto start = Clock::now();
  EXPECT_FALSE(Do(Get(url)).transport_ok);
  EXPECT_GE(Ms(start), 450);
  EXPECT_LT(Ms(start), 2000);

  options_.connect_timeout_ms = 3000;
  options_.idle_timeout_ms = 300;
  MakeClient();
  start = Clock::now();
  EXPECT_FALSE(Do(Get(url)).transport_ok);
  EXPECT_GE(Ms(start), 2500);
  EXPECT_LT(Ms(start), 5000);
}

// An article's images (3 MB each): a body
// over the limit is given up as soon as the limit is known to be passed,
// not when all of it came or the request timed out: an announced length at
// once, an unannounced body when its bytes pass the limit. Both servers
// hold the connection afterwards.
TEST_F(CurlHttpClientTest, ABodyOverTheLimitIsGivenUpAtOnce) {
  options_.max_response_bytes = 1000;
  MakeClient();
  auto start = Clock::now();
  EXPECT_FALSE(
      Do(Get(suite_server->HttpUrl("/declare-then-hang?n=1001"))).transport_ok);
  EXPECT_LT(Ms(start), 3000);
  start = Clock::now();
  EXPECT_FALSE(
      Do(Get(suite_server->HttpUrl("/stream-then-hang?n=1001"))).transport_ok);
  EXPECT_LT(Ms(start), 3000);
}

// The images' client: Mac's limits per image, and a
// plain GET through the fetcher.
TEST_F(CurlHttpClientTest, TheImagesClientHasTheImagesLimits) {
  const CurlHttpOptions images = ReaderImageHttpOptions();
  EXPECT_EQ(size_t{3} * 1024 * 1024, images.max_response_bytes);
  EXPECT_EQ(10000, images.total_timeout_ms);
  EXPECT_EQ(10000, images.connect_timeout_ms);
  MakeClient();
  CurlReaderImageFetcher fetcher(client_.get());
  Result result;
  fetcher.Fetch(suite_server->HttpUrl("/echo"), [&result](HttpResponse r) {
    ++result.calls;
    result.response = std::move(r);
  });
  ASSERT_TRUE(Wait([&] { return result.calls > 0; }));
  EXPECT_TRUE(Contains(result.response.body, R"("method": "GET")"));
  const uint64_t id =
      fetcher.Fetch(suite_server->HttpUrl("/hang"), [&result](HttpResponse r) {
        ++result.calls;
        result.response = std::move(r);
      });
  fetcher.Cancel(id);
  ASSERT_TRUE(Wait([&] { return result.calls > 1; }, 3000));
  EXPECT_FALSE(result.response.transport_ok);
}

TEST_F(CurlHttpClientTest, TlsWithATrustedCa) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->TlsUrl("/echo")));
  EXPECT_TRUE(r.transport_ok);
  EXPECT_EQ(200, r.status);
}

TEST_F(CurlHttpClientTest, ACertificateForAnotherNameIsRefused) {
  MakeClient();
  EXPECT_FALSE(Do(Get(suite_server->WrongNameUrl("/echo"))).transport_ok);
}

TEST_F(CurlHttpClientTest, ASelfSignedCertificateIsRefused) {
  MakeClient();
  EXPECT_FALSE(Do(Get(suite_server->SelfSignedUrl("/echo"))).transport_ok);
}

TEST_F(CurlHttpClientTest, ACaThatDidNotSignTheServerIsRefused) {
  options_.ca_file = suite_server->other_ca_file();
  MakeClient();
  EXPECT_FALSE(Do(Get(suite_server->TlsUrl("/echo"))).transport_ok);
}

TEST_F(CurlHttpClientTest, WithoutTheTestCaTheSystemStoreRefusesIt) {
  options_.ca_file.clear();
  MakeClient();
  EXPECT_FALSE(Do(Get(suite_server->TlsUrl("/echo"))).transport_ok);
}

TEST_F(CurlHttpClientTest, AGetFollowsARedirectToHttps) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->TlsUrl(
      "/redirect?to=" + suite_server->TlsUrl("/echo?landed=1"))));
  EXPECT_EQ(200, r.status);
  EXPECT_TRUE(Contains(r.body, "landed=1"));
}

TEST_F(CurlHttpClientTest, ARequestWithAuthorizationNeverFollows) {
  MakeClient();
  HttpRequest request = Get(suite_server->TlsUrl(
      "/redirect?to=" + suite_server->TlsUrl("/echo?landed=1")));
  request.headers = {{"authorization", "Bearer SECRET"}};
  HttpResponse r = Do(request);
  EXPECT_TRUE(r.transport_ok);
  EXPECT_EQ(302, r.status);
}

// Any header may carry a credential, not only Authorization: a request that
// has one other than the plain ones is not redirected.
TEST_F(CurlHttpClientTest, ARequestWithACredentialHeaderOfAnyNameNeverFollows) {
  MakeClient();
  for (const char* name :
       {"Cookie", "X-Api-Key", "Proxy-Authorization", "X-Phi-Anything"}) {
    HttpRequest request = Get(server_url_redirect());
    request.headers = {{name, "SECRET"}};
    HttpResponse r = Do(request);
    EXPECT_EQ(302, r.status) << name;
  }
  // The plain ones do not stop a redirect.
  HttpRequest plain = Get(server_url_redirect());
  plain.headers = {{"Accept", "application/json"},
                   {"Cache-Control", "no-cache"}};
  EXPECT_EQ(200, Do(plain).status);
}

TEST_F(CurlHttpClientTest, APostIsNotFollowed) {
  MakeClient();
  HttpRequest request;
  request.method = "POST";
  request.url = suite_server->TlsUrl("/redirect?to=" +
                                     suite_server->TlsUrl("/echo?landed=1"));
  request.body = "x";
  EXPECT_EQ(302, Do(request).status);
}

TEST_F(CurlHttpClientTest, ARedirectToPlainHttpIsNotFollowed) {
  MakeClient();
  HttpResponse r = Do(Get(suite_server->TlsUrl(
      "/redirect?to=" + suite_server->HttpUrl("/echo?landed=1"))));
  EXPECT_FALSE(r.transport_ok);
}

TEST_F(CurlHttpClientTest, RedirectsAreBounded) {
  options_.max_redirects = 2;
  MakeClient();
  std::string loop = suite_server->TlsUrl("/redirect?to=");
  // The server redirects to itself forever.
  HttpResponse r = Do(Get(loop + suite_server->TlsUrl("/redirect?to=" + loop)));
  EXPECT_FALSE(r.transport_ok);
}

TEST_F(CurlHttpClientTest, AUrlThatIsNotAllowedNeverReachesTheNetwork) {
  MakeClient();
  EXPECT_FALSE(Do(Get("http://example.invalid/")).transport_ok);
  EXPECT_FALSE(Do(Get("file:///etc/passwd")).transport_ok);
  EXPECT_FALSE(Do(Get("https://user:pw@127.0.0.1/")).transport_ok);
}

TEST_F(CurlHttpClientTest, AHeaderWithALineBreakIsRefused) {
  MakeClient();
  HttpRequest request = Get(suite_server->HttpUrl("/echo"));
  request.headers = {{"X-A", "b\r\nX-Injected: 1"}};
  EXPECT_FALSE(Do(request).transport_ok);
  request.headers = {{"X-A\r\nX-Injected", "1"}};
  EXPECT_FALSE(Do(request).transport_ok);
  request.headers = {{"", "1"}};
  EXPECT_FALSE(Do(request).transport_ok);
  request.headers = {{"X A", "1"}};
  EXPECT_FALSE(Do(request).transport_ok);
}

TEST_F(CurlHttpClientTest, AMethodThatIsNotKnownIsRefused) {
  MakeClient();
  HttpRequest request = Get(suite_server->HttpUrl("/echo"));
  request.method = "GET\r\nX: y";
  EXPECT_FALSE(Do(request).transport_ok);
  request.method = "";
  EXPECT_FALSE(Do(request).transport_ok);
}

// The test server doubles as an https proxy (CONNECT) and records the
// tunnels, so that "went through the proxy" is observable.
TEST_F(CurlHttpClientTest, HttpsGoesThroughHttpsProxyFromTheEnvironment) {
  setenv("https_proxy", suite_server->HttpUrl("/").c_str(), 1);
  MakeClient();
  const std::string target =
      "localhost:" + std::to_string(suite_server->tls_port());
  HttpResponse r = Do(Get("https://" + target + "/echo"));
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ(200, r.status);
  ClearProxyEnvironment();
  HttpResponse seen = Do(Get(suite_server->HttpUrl("/connects")));
  EXPECT_TRUE(Contains(seen.body, target)) << seen.body;
}

TEST_F(CurlHttpClientTest, NoProxyKeepsHttpsOffTheProxy) {
  // The list of tunnels is the server's, across tests: compare before/after.
  MakeClient();
  const std::string before = Do(Get(suite_server->HttpUrl("/connects"))).body;
  setenv("https_proxy", suite_server->HttpUrl("/").c_str(), 1);
  setenv("no_proxy", "localhost", 1);
  client_.reset();
  MakeClient();
  HttpResponse r =
      Do(Get("https://localhost:" + std::to_string(suite_server->tls_port()) +
             "/echo"));
  ClearProxyEnvironment();
  ASSERT_TRUE(r.transport_ok);
  EXPECT_EQ(before, Do(Get(suite_server->HttpUrl("/connects"))).body);
}

// A bearer token over plain http, even to loopback, never goes to a proxy.
TEST_F(CurlHttpClientTest, PlainHttpToLoopbackBypassesTheProxy) {
  setenv("http_proxy", suite_server->HttpUrl("/").c_str(), 1);
  MakeClient();
  HttpResponse r = Do(Get(suite_server->HttpUrl("/echo")));
  ClearProxyEnvironment();
  ASSERT_TRUE(r.transport_ok);
  EXPECT_TRUE(Contains(r.body, "\"path\": \"/echo\""));  // origin form
}

// The scheme is not case sensitive (RFC 3986): the rule that keeps plain http
// off a proxy must not be either.
TEST_F(CurlHttpClientTest, AMixedCaseHttpSchemeNeverGoesToAProxy) {
  setenv("http_proxy", suite_server->HttpUrl("/").c_str(), 1);
  setenv("all_proxy", suite_server->HttpUrl("/").c_str(), 1);
  MakeClient();
  const std::string rest =
      "://127.0.0.1:" + std::to_string(suite_server->http_port()) + "/echo";
  for (const char* scheme : {"http", "Http", "hTTP", "HTTP"}) {
    HttpResponse r = Do(Get(std::string(scheme) + rest));
    ASSERT_TRUE(r.transport_ok) << scheme;
    EXPECT_TRUE(Contains(r.body, "\"path\": \"/echo\"")) << scheme << r.body;
  }
  ClearProxyEnvironment();
  // And nothing went through the proxy as a tunnel either.
  EXPECT_FALSE(
      Contains(Do(Get(suite_server->HttpUrl("/connects"))).body, "127.0.0.1"));
}

// What the request carries must not be in the CONNECT request a proxy sees.
TEST_F(CurlHttpClientTest, RequestHeadersAreNotSentToTheProxyInConnect) {
  setenv("https_proxy", suite_server->HttpUrl("/").c_str(), 1);
  MakeClient();
  HttpRequest request =
      Get("https://localhost:" + std::to_string(suite_server->tls_port()) +
          "/echo");
  request.headers = {{"Authorization", "Bearer SECRET-TOKEN"},
                     {"X-Phi-Marker", "marker-value"}};
  HttpResponse r = Do(request);
  ClearProxyEnvironment();
  ASSERT_TRUE(r.transport_ok);
  EXPECT_TRUE(Contains(r.body, "secret-token") ||
              Contains(r.body, "SECRET-TOKEN"));  // It reached the server.
  HttpResponse seen = Do(Get(suite_server->HttpUrl("/connect-headers")));
  EXPECT_TRUE(Contains(seen.body, "\"host\""))
      << seen.body;  // A CONNECT was seen.
  EXPECT_FALSE(Contains(seen.body, "SECRET-TOKEN")) << seen.body;
  EXPECT_FALSE(Contains(seen.body, "marker-value")) << seen.body;
}

// A completion that was queued before the client was destroyed does not call
// `done` afterwards: the caller may have destroyed what `done` uses with it.
TEST_F(CurlHttpClientTest, ACompletionQueuedBeforeDestructionIsNotDelivered) {
  MakeClient();
  struct Owner {
    int* hits;
  };
  int hits = 0;
  auto owner = std::make_unique<Owner>(Owner{&hits});
  Owner* raw = owner.get();
  client_->Send(Get(suite_server->HttpUrl("/echo")),
                [raw](const HttpResponse&) { ++*raw->hits; });
  // Let the answer arrive and be queued on the channel, but do not run it.
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  client_.reset();  // The caller's teardown: the client ...
  owner.reset();    // ... and the state `done` uses go together.
  poster_.Advance(50);
  poster_.Advance(50);
  EXPECT_EQ(0, hits);
  EXPECT_EQ(0u, poster_.pending());  // The hold on the channel is let go.
}

TEST_F(CurlHttpClientTest, HeadersThatFrameTheRequestAreRefused) {
  MakeClient();
  for (const char* name : {"Host", "Content-Length", "Transfer-Encoding",
                           "Connection", "Expect", "TE", "Upgrade"}) {
    HttpRequest request = Get(suite_server->HttpUrl("/echo"));
    request.headers = {{name, "x"}};
    EXPECT_FALSE(Do(request).transport_ok) << name;
  }
}

TEST_F(CurlHttpClientTest, AGetWithABodyAndABackslashUrlAreRefused) {
  MakeClient();
  HttpRequest request = Get(suite_server->HttpUrl("/echo"));
  request.body = "x";
  EXPECT_FALSE(Do(request).transport_ok);  // It would go out as a POST.
  EXPECT_FALSE(IsUrlAllowed("https://good.example\\evil.example/"));
  EXPECT_FALSE(IsUrlAllowed("https://good.example\\@127.0.0.1/"));
}

TEST_F(CurlHttpClientTest, ANullDoneIsIgnoredNotACrash) {
  MakeClient();
  client_->Send(Get(suite_server->HttpUrl("/echo")), nullptr);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  poster_.Advance(50);
  poster_.Advance(50);
  EXPECT_EQ(0u, poster_.pending());
}

// `done` may destroy the client and the channel (sign-out, shutdown): what
// runs after it must not touch them.
TEST_F(CurlHttpClientTest, DoneMayDestroyTheChannelAndTheClient) {
  MakeClient();
  bool called = false;
  client_->Send(Get(suite_server->HttpUrl("/echo")), [&](const HttpResponse&) {
    called = true;
    client_.reset();
    channel_.reset();
  });
  ASSERT_TRUE(Wait([&] { return called; }));
  poster_.Advance(50);
}

TEST_F(CurlHttpClientTest, NothingSecretIsLogged) {
  std::vector<std::string> logged;
  options_.log = [&](const std::string& line) { logged.push_back(line); };
  MakeClient();
  HttpRequest request =
      Get(suite_server->WrongNameUrl("/echo?token=SECRET-IN-URL"));
  request.headers = {{"Authorization", "Bearer SECRET-IN-HEADER"}};
  Do(request);
  request.method = "POST";
  request.body = "SECRET-IN-BODY";
  request.url = "http://example.invalid/?t=SECRET-IN-URL";
  Do(request);
  EXPECT_FALSE(logged.empty());  // a failure is reported ...
  for (const std::string& line : logged) {
    EXPECT_FALSE(Contains(line, "SECRET")) << line;  // ... without secrets
    EXPECT_FALSE(Contains(line, "127.0.0.1")) << line;
  }
}

TEST_F(CurlHttpClientTest, WithoutTheLibraryARequestFailsOnTheUiThread) {
  options_.sonames = {"libphi-no-such-library.so.9"};
  client_ = std::make_unique<CurlHttpClient>(channel_.get(), options_);
  EXPECT_FALSE(client_->available());
  EXPECT_FALSE(client_->unavailable_reason().empty());
  Result result;
  Start(Get(suite_server->HttpUrl("/echo")), &result);
  ASSERT_TRUE(Wait([&] { return result.calls > 0; }, 2000));
  EXPECT_FALSE(result.response.transport_ok);
  poster_.Advance(50);
  EXPECT_EQ(1, result.calls);
}

TEST_F(CurlHttpClientTest, DestroyingTheClientDropsWhatIsInFlight) {
  MakeClient();
  Result result;
  Start(Get(suite_server->HttpUrl("/hang")), &result);
  poster_.Advance(10);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  auto start = Clock::now();
  client_.reset();
  EXPECT_LT(Ms(start), 1500);  // the I/O thread was woken, not waited out
  poster_.Advance(100);
  EXPECT_EQ(0, result.calls);
  // Balanced: nothing keeps polling.
  poster_.Advance(100);
  EXPECT_EQ(0u, poster_.pending());
}

TEST_F(CurlHttpClientTest, ARequestAfterTheChannelIsShutDownIsHarmless) {
  MakeClient();
  channel_->Shutdown();
  Result result;
  Start(Get(suite_server->HttpUrl("/echo")), &result);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  poster_.RunAll();
  EXPECT_EQ(0, result.calls);
}

TEST_F(CurlHttpClientTest, ThePollingStopsWhenNothingIsInFlight) {
  MakeClient();
  Do(Get(suite_server->HttpUrl("/echo")));
  poster_.Advance(50);
  poster_.Advance(50);
  EXPECT_EQ(0u, poster_.pending());
}

// --- the mode without a channel: Send, SendCancelable
// and Cancel from any thread, `done` on the I/O thread. These tests wait on
// a condition variable, never on the channel. ---

class AnyThreadCurlHttpClientTest : public CurlHttpClientTest {
 protected:
  void MakeAnyThreadClient() {
    client_ = std::make_unique<CurlHttpClient>(options_);
    ASSERT_TRUE(client_->available()) << client_->unavailable_reason();
  }

  // What every `done` saw, under a lock.
  struct Record {
    std::mutex mutex;
    std::condition_variable changed;
    int calls = 0;
    std::vector<std::thread::id> threads;
    std::vector<HttpResponse> responses;
    bool any_inside_send = false;

    std::function<void(HttpResponse)> Done() {
      return [this](HttpResponse r) {
        std::lock_guard<std::mutex> lock(mutex);
        ++calls;
        threads.push_back(std::this_thread::get_id());
        responses.push_back(std::move(r));
        any_inside_send = any_inside_send || inside_send;
        changed.notify_all();
      };
    }
    bool WaitFor(int count, int timeout_ms = 15000) {
      std::unique_lock<std::mutex> lock(mutex);
      return changed.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                              [&] { return calls >= count; });
    }
    int Calls() {
      std::lock_guard<std::mutex> lock(mutex);
      return calls;
    }
    static thread_local bool inside_send;
  };

  // Send with the flag that `done` checks set around the call.
  static uint64_t SendMarked(CurlHttpClient* client,
                             const HttpRequest& request,
                             Record* record) {
    Record::inside_send = true;
    const uint64_t id = client->SendCancelable(request, record->Done());
    Record::inside_send = false;
    return id;
  }
};

thread_local bool AnyThreadCurlHttpClientTest::Record::inside_send = false;

// Three threads send ten requests each at once: thirty answers, each
// once, all on one thread that is none of the senders', none inside Send.
TEST_F(AnyThreadCurlHttpClientTest, SendFromManyThreadsDoneOnTheIoThread) {
  MakeAnyThreadClient();
  Record record;
  std::vector<std::thread::id> senders = {std::this_thread::get_id()};
  std::mutex senders_mutex;
  std::vector<std::thread> threads;
  threads.reserve(3);
  for (int t = 0; t < 3; ++t) {
    threads.emplace_back([&] {
      {
        std::lock_guard<std::mutex> lock(senders_mutex);
        senders.push_back(std::this_thread::get_id());
      }
      for (int i = 0; i < 10; ++i) {
        SendMarked(client_.get(),
                   Get(suite_server->HttpUrl("/echo?i=" + std::to_string(i))),
                   &record);
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  ASSERT_TRUE(record.WaitFor(30));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  std::lock_guard<std::mutex> lock(record.mutex);
  EXPECT_EQ(30, record.calls);
  EXPECT_FALSE(record.any_inside_send);
  for (const HttpResponse& r : record.responses) {
    EXPECT_TRUE(r.transport_ok);
    EXPECT_EQ(200, r.status);
  }
  for (const std::thread::id& id : record.threads) {
    EXPECT_EQ(record.threads.front(), id);
    for (const std::thread::id& sender : senders) {
      EXPECT_NE(sender, id);
    }
  }
}

// The client destroyed on another thread with requests in
// flight: no `done` after the destructor returned, though what `done` uses
// is gone (ASan sees a use).
TEST_F(AnyThreadCurlHttpClientTest, NoDoneAfterTheDestructorReturned) {
  MakeAnyThreadClient();
  auto hits = std::make_unique<std::atomic<int>>(0);
  std::atomic<int>* raw = hits.get();
  std::thread other([&] {
    for (int i = 0; i < 5; ++i) {
      client_->Send(Get(suite_server->HttpUrl("/hang")),
                    [raw](const HttpResponse&) { ++*raw; });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    auto start = Clock::now();
    client_.reset();
    EXPECT_LT(Ms(start), 1500);
  });
  other.join();
  EXPECT_EQ(0, hits->load());
  hits.reset();
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
}

// Cancel from a thread that is not the sender's: the request
// completes as a transport failure, once.
TEST_F(AnyThreadCurlHttpClientTest, CancelFromAnotherThreadCompletesOnce) {
  MakeAnyThreadClient();
  Record record;
  const uint64_t id =
      SendMarked(client_.get(), Get(suite_server->HttpUrl("/hang")), &record);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::thread([&] { client_->Cancel(id); }).join();
  ASSERT_TRUE(record.WaitFor(1, 3000));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  std::lock_guard<std::mutex> lock(record.mutex);
  ASSERT_EQ(1, record.calls);
  EXPECT_FALSE(record.responses.front().transport_ok);
}

// A request refused before it is sent completes inside Send (the kernel's
// port allows it, datacore/sync/ports.h HttpPort), with no answer.
TEST_F(AnyThreadCurlHttpClientTest, ARefusedRequestCompletesInsideSend) {
  MakeAnyThreadClient();
  Record record;
  SendMarked(client_.get(), Get("http://example.invalid/"), &record);
  std::lock_guard<std::mutex> lock(record.mutex);
  ASSERT_EQ(1, record.calls);
  EXPECT_TRUE(record.any_inside_send);
  EXPECT_FALSE(record.responses.front().transport_ok);
}

// The same answers as the channel mode: the fields and the body come back.
TEST_F(AnyThreadCurlHttpClientTest, AnAnswerCarriesItsFields) {
  MakeAnyThreadClient();
  Record record;
  SendMarked(client_.get(), Get(suite_server->HttpUrl("/two-dates")), &record);
  ASSERT_TRUE(record.WaitFor(1));
  std::lock_guard<std::mutex> lock(record.mutex);
  const HttpResponse& r = record.responses.front();
  EXPECT_EQ(200, r.status);
  EXPECT_EQ("ok", r.body);
  EXPECT_EQ(2u, r.date.size());
}

// --- the streamed request: the head as soon
// as it ended, each read of the body as it came, the end last; nothing
// after a cancel. ---

class StreamCurlHttpClientTest : public AnyThreadCurlHttpClientTest {
 protected:
  // What the callbacks of one stream saw, under a lock.
  struct StreamRecord {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::string> order;  // "head", "bytes", "end"
    std::vector<HttpStreamHead> heads;
    std::string body;
    int ends = 0;
    bool headed = false;
    Clock::time_point head_at;
    Clock::time_point first_bytes_at;
    int callbacks = 0;

    HttpStreamCallbacks Callbacks() {
      HttpStreamCallbacks callbacks;
      callbacks.on_head = [this](HttpStreamHead head) {
        std::lock_guard<std::mutex> lock(mutex);
        ++this->callbacks;
        order.push_back("head");
        heads.push_back(std::move(head));
        head_at = Clock::now();
        changed.notify_all();
      };
      callbacks.on_bytes = [this](const std::string& bytes) {
        std::lock_guard<std::mutex> lock(mutex);
        ++this->callbacks;
        if (order.empty() || order.back() != "bytes") {
          order.push_back("bytes");
        }
        if (body.empty()) {
          first_bytes_at = Clock::now();
        }
        body += bytes;
        changed.notify_all();
      };
      callbacks.on_end = [this](bool was_headed) {
        std::lock_guard<std::mutex> lock(mutex);
        ++this->callbacks;
        order.push_back("end");
        ++ends;
        headed = was_headed;
        changed.notify_all();
      };
      return callbacks;
    }
    bool WaitUntil(const std::function<bool()>& done, int timeout_ms = 15000) {
      std::unique_lock<std::mutex> lock(mutex);
      return changed.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                              done);
    }
    int CallbackCount() {
      std::lock_guard<std::mutex> lock(mutex);
      return callbacks;
    }
  };

  // Ends the client when it goes, which is before the records declared
  // ahead of it: the client's destructor returns only when no callback can
  // come any more, so a stream still open (an endless one, or any on an
  // ASSERT's early return) never writes into a record that is gone.
  class EndsTheClientFirst {
   public:
    explicit EndsTheClientFirst(std::unique_ptr<CurlHttpClient>& client)
        : client_(client) {}
    ~EndsTheClientFirst() { client_.reset(); }

   private:
    std::unique_ptr<CurlHttpClient>& client_;
  };

  // GET /closed?id=X on a separate client: whether the server saw that
  // stream's connection closed.
  bool ServerSawClosed(const std::string& id) {
    CurlHttpClient probe(options_);
    Record record;
    SendMarked(&probe, Get(suite_server->HttpUrl("/closed?id=" + id)), &record);
    if (!record.WaitFor(1)) {
      return false;
    }
    std::lock_guard<std::mutex> lock(record.mutex);
    const std::optional<base::DictValue> answer =
        base::JSONReader::ReadDict(record.responses.front().body);
    return answer && answer->FindBool("closed") == true;
  }
};

// The head comes when it ended, before the body was sent; then the
// body; then the end, with a head.
TEST_F(StreamCurlHttpClientTest, TheHeadComesBeforeTheBody) {
  MakeAnyThreadClient();
  StreamRecord record;
  const EndsTheClientFirst ends_first(client_);
  const auto start = Clock::now();
  client_->OpenStream(Get(suite_server->HttpUrl("/head-then-pause?ms=1000")),
                      record.Callbacks());
  ASSERT_TRUE(record.WaitUntil([&] { return record.ends > 0; }));
  std::lock_guard<std::mutex> lock(record.mutex);
  EXPECT_EQ((std::vector<std::string>{"head", "bytes", "end"}), record.order);
  ASSERT_EQ(1u, record.heads.size());
  EXPECT_EQ(200, record.heads[0].status);
  EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(
                record.head_at - start)
                .count(),
            700);
  EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(
                record.first_bytes_at - record.head_at)
                .count(),
            700);
  EXPECT_EQ("body", record.body);
  EXPECT_TRUE(record.headed);
  EXPECT_EQ(1, record.ends);
}

// Every Date and Retry-After field of the head; the Content-Type; a
// 103 head first is skipped and the final head reported once.
TEST_F(StreamCurlHttpClientTest, TheHeadCarriesEveryFieldAndSkipsA1xxHead) {
  MakeAnyThreadClient();
  StreamRecord two;
  client_->OpenStream(Get(suite_server->HttpUrl("/two-dates")),
                      two.Callbacks());
  StreamRecord typed;
  client_->OpenStream(Get(suite_server->HttpUrl("/stream-forever?id=t2")),
                      typed.Callbacks());
  StreamRecord early;
  const EndsTheClientFirst ends_first(client_);
  client_->OpenStream(Get(suite_server->HttpUrl("/early-hints")),
                      early.Callbacks());
  ASSERT_TRUE(two.WaitUntil([&] { return two.ends > 0; }));
  ASSERT_TRUE(early.WaitUntil([&] { return early.ends > 0; }));
  ASSERT_TRUE(typed.WaitUntil([&] { return !typed.heads.empty(); }));
  {
    std::lock_guard<std::mutex> lock(two.mutex);
    ASSERT_EQ(1u, two.heads.size());
    EXPECT_EQ((std::vector<std::string>{"first date", "second date"}),
              two.heads[0].date);
    EXPECT_EQ((std::vector<std::string>{"7", "120"}), two.heads[0].retry_after);
    EXPECT_EQ("ok", two.body);
  }
  {
    std::lock_guard<std::mutex> lock(typed.mutex);
    EXPECT_EQ((std::vector<std::string>{"text/event-stream", "text/plain"}),
              typed.heads[0].content_type);
  }
  std::lock_guard<std::mutex> lock(early.mutex);
  ASSERT_EQ(1u, early.heads.size());
  EXPECT_EQ(200, early.heads[0].status);
  EXPECT_EQ(std::vector<std::string>{"final date"}, early.heads[0].date);
  EXPECT_TRUE(early.heads[0].retry_after.empty());
}

// No connection: the end only, without a head.
TEST_F(StreamCurlHttpClientTest, ARefusedConnectionEndsWithoutAHead) {
  int port = 0;
  {
    SilentListener bound;  // Bound, then closed: nothing listens there.
    port = bound.port();
  }
  ASSERT_NE(0, port);
  MakeAnyThreadClient();
  StreamRecord record;
  const EndsTheClientFirst ends_first(client_);
  client_->OpenStream(
      Get("http://127.0.0.1:" + std::to_string(port) + "/stream"),
      record.Callbacks());
  ASSERT_TRUE(record.WaitUntil([&] { return record.ends > 0; }));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  std::lock_guard<std::mutex> lock(record.mutex);
  EXPECT_EQ(std::vector<std::string>{"end"}, record.order);
  EXPECT_FALSE(record.headed);
}

// A request that is not acceptable ends inside OpenStream, without a head.
TEST_F(StreamCurlHttpClientTest, ARefusedRequestEndsInsideOpenStream) {
  MakeAnyThreadClient();
  StreamRecord record;
  const EndsTheClientFirst ends_first(client_);
  client_->OpenStream(Get("http://example.invalid/"), record.Callbacks());
  std::lock_guard<std::mutex> lock(record.mutex);
  EXPECT_EQ(std::vector<std::string>{"end"}, record.order);
  EXPECT_FALSE(record.headed);
}

// Cancel mid-body from another thread: no callback after the
// cancel was handled, no end; the server sees the connection closed.
TEST_F(StreamCurlHttpClientTest, CancelMidBodyStopsEveryCallback) {
  MakeAnyThreadClient();
  StreamRecord record;
  const EndsTheClientFirst ends_first(client_);
  const uint64_t id = client_->OpenStream(
      Get(suite_server->HttpUrl("/stream-forever?id=c4")), record.Callbacks());
  ASSERT_TRUE(record.WaitUntil([&] { return record.body.size() >= 20; }));
  std::thread([&] { client_->Cancel(id); }).join();
  // The I/O thread handles it at its next turn: within a poll of 1 s.
  std::this_thread::sleep_for(std::chrono::milliseconds(1200));
  const int after_cancel = record.CallbackCount();
  std::this_thread::sleep_for(std::chrono::milliseconds(1000));
  EXPECT_EQ(after_cancel, record.CallbackCount());
  {
    std::lock_guard<std::mutex> lock(record.mutex);
    EXPECT_EQ(0, record.ends);
  }
  EXPECT_TRUE(ServerSawClosed("c4"));
}

// A redirect is never followed, even without a credential field:
// the 302 is the head, and nothing comes after it but its own body.
TEST_F(StreamCurlHttpClientTest, ARedirectIsAHeadNeverFollowed) {
  MakeAnyThreadClient();
  StreamRecord record;
  const EndsTheClientFirst ends_first(client_);
  client_->OpenStream(
      Get(suite_server->TlsUrl("/redirect?to=" +
                               suite_server->TlsUrl("/echo?landed=1"))),
      record.Callbacks());
  ASSERT_TRUE(record.WaitUntil([&] { return record.ends > 0; }));
  std::lock_guard<std::mutex> lock(record.mutex);
  ASSERT_EQ(1u, record.heads.size());
  EXPECT_EQ(302, record.heads[0].status);
  EXPECT_FALSE(Contains(record.body, "landed"));
  EXPECT_TRUE(record.headed);
}

// 3 MiB, chunked, through a client whose read limit is far lower:
// every byte comes, in order, and the stream ends with its head.
TEST_F(StreamCurlHttpClientTest, ALargeBodyIsHandedOnWithoutACap) {
  options_.max_response_bytes = 1024;
  MakeAnyThreadClient();
  StreamRecord record;
  const EndsTheClientFirst ends_first(client_);
  const size_t n = size_t{3} * 1024 * 1024;
  client_->OpenStream(
      Get(suite_server->HttpUrl("/chunked-big?n=" + std::to_string(n))),
      record.Callbacks());
  ASSERT_TRUE(record.WaitUntil([&] { return record.ends > 0; }));
  std::lock_guard<std::mutex> lock(record.mutex);
  ASSERT_EQ(n, record.body.size());
  bool same = true;
  for (size_t i = 0; i < n && same; ++i) {
    same = static_cast<unsigned char>(record.body[i]) == i % 251;
  }
  EXPECT_TRUE(same);
  EXPECT_TRUE(record.headed);
}

}  // namespace
}  // namespace phi_client
