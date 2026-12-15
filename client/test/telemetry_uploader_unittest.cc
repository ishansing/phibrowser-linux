// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The telemetry uploader: the real kernel behind fake
// ports (a task queue that records the delays and runs on demand, clocks the
// test sets, ids it counts, a log it keeps), FakeHttp and FakePreferences,
// and real files in a temporary directory. Every configuration here is
// made up: https://collector.invalid/batch/ and the key test-key-1.

#include "client/store/telemetry_uploader.h"

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/http_client.h"
#include "client/test/fake_access.h"
#include "client/test/fake_auth.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

namespace fs = std::filesystem;

constexpr char kEndpoint[] = "https://collector.invalid/batch/";
constexpr char kKey[] = "test-key-1";
// A made-up account id and metrics client id.
constexpr char kSub[] = "sub-test-1";
constexpr char kClientId[] = "00000000-0000-4000-8000-000000000001";

class FakePorts : public TelemetryPorts {
 public:
  struct Posted {
    int delay_ms = 0;
    std::function<void()> task;
    bool ran = false;
  };
  void PostDelayed(int delay_ms, std::function<void()> task) override {
    posted.push_back({delay_ms, std::move(task), false});
  }
  int64_t NowMonotonicMs() override { return monotonic_ms; }
  int64_t NowUnixMs() override { return unix_ms; }
  // Shaped and cased as the process's ids (upper-case UUID text).
  std::string NewId() override { return Id(++ids); }
  static std::string Id(int n) {
    const std::string digits = std::to_string(n);
    return "AAAAAAAA-0000-4000-8000-" + std::string(12 - digits.size(), '0') +
           digits;
  }
  void Log(const std::string& line) override { logs.push_back(line); }

  // Runs the posted tasks that have not run, in post order, including the
  // ones they post, until none is left or `limit` ran. A task with a delay
  // moves the monotonic clock by that delay first.
  int RunAll(int limit = 100) {
    int count = 0;
    for (size_t i = 0; i < posted.size() && count < limit; ++i) {
      if (posted[i].ran) {
        continue;
      }
      RunAt(i);
      ++count;
    }
    return count;
  }
  // Runs only the delay-0 tasks that are waiting (not the waits).
  int RunWakes() {
    int count = 0;
    for (size_t i = 0; i < posted.size(); ++i) {
      if (!posted[i].ran && posted[i].delay_ms == 0) {
        RunAt(i);
        ++count;
      }
    }
    return count;
  }
  void RunAt(size_t index) {
    posted[index].ran = true;
    monotonic_ms += posted[index].delay_ms;
    auto task = posted[index].task;
    task();
  }
  int OutstandingWakes() const {
    int count = 0;
    for (const Posted& p : posted) {
      count += (!p.ran && p.delay_ms == 0) ? 1 : 0;
    }
    return count;
  }
  std::vector<int> Delays() const {
    std::vector<int> delays;
    delays.reserve(posted.size());
    for (const Posted& p : posted) {
      delays.push_back(p.delay_ms);
    }
    return delays;
  }

  std::vector<Posted> posted;
  int64_t monotonic_ms = 1000;
  int64_t unix_ms = 1765000000000;  // 2025-12-06T05:46:40Z.
  int ids = 0;
  std::vector<std::string> logs;
};

class TelemetryUploaderTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_telemetry_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "Phi");
    config_ = (root_ / "phi_telemetry.json").string();
    spool_ = (root_ / "Phi" / "phi_telemetry_spool.json").string();
  }
  void TearDown() override {
    // Test 9 (NothingLogged): no line of any test holds the made-up key,
    // the endpoint or the temporary path.
    for (const std::string& line : ports_.logs) {
      EXPECT_EQ(line.find(kKey), std::string::npos) << line;
      EXPECT_EQ(line.find("collector.invalid"), std::string::npos) << line;
      EXPECT_EQ(line.find("127.0.0.1"), std::string::npos) << line;
      EXPECT_EQ(line.find(root_.string()), std::string::npos) << line;
    }
    fs::remove_all(root_);
  }

  void WriteConfigText(const std::string& text) {
    std::ofstream(config_, std::ios::binary) << text;
  }
  void WriteConfig(const std::string& endpoint = kEndpoint,
                   const std::string& key = kKey,
                   const std::string& format = "posthog") {
    base::DictValue dict;
    dict.Set("analytics_endpoint", endpoint);
    dict.Set("analytics_key", key);
    dict.Set("analytics_format", format);
    WriteConfigText(base::WriteJson(dict).value_or(""));
  }

  std::unique_ptr<Telemetry> Make() {
    return std::make_unique<Telemetry>(ports_, http_, preferences_);
  }
  // `consent`: the user's metrics consent the start reads.
  std::unique_ptr<Telemetry> Started(bool consent = false) {
    auto telemetry = Make();
    base::DictValue sender;
    sender.Set("$lib", "phibrowser-linux");
    telemetry->Start(
        config_, spool_, std::move(sender),
        [this, consent] {
          ++consent_reads_;
          return consent;
        },
        /*report=*/true);
    return telemetry;
  }
  // The request's body as JSON.
  static base::DictValue Body(const HttpRequest& request) {
    std::optional<base::Value> value = base::JSONReader::Read(request.body);
    if (!value || !value->is_dict()) {
      ADD_FAILURE() << "not a JSON object";
      return base::DictValue();
    }
    return std::move(*value).TakeDict();
  }
  // The events' names of a request, in order.
  static std::vector<std::string> Names(const HttpRequest& request) {
    std::vector<std::string> names;
    base::DictValue body = Body(request);
    if (const base::ListValue* batch = body.FindList("batch")) {
      for (const base::Value& event : *batch) {
        const std::string* name = event.GetDict().FindString("event");
        names.push_back(name ? *name : "");
      }
    }
    return names;
  }
  bool SpoolExists() const { return fs::exists(spool_); }
  std::string ReadSpool() const {
    std::ifstream in(spool_, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  }
  // The rows of the spool file; 0 when it is not a spool.
  size_t SpoolRows() const {
    std::optional<base::Value> spool = base::JSONReader::Read(ReadSpool());
    if (!spool || !spool->is_dict()) {
      return 0;
    }
    const base::ListValue* batch = spool->GetDict().FindList("batch");
    return batch ? batch->size() : 0;
  }
  void Capture(Telemetry& telemetry, const std::string& name) {
    telemetry.Capture("app", name, base::DictValue());
  }

  // The events of request `index`.
  std::vector<base::DictValue> Events(size_t index) {
    std::vector<base::DictValue> events;
    base::DictValue body = Body(http_.requests.at(index));
    if (const base::ListValue* batch = body.FindList("batch")) {
      for (const base::Value& event : *batch) {
        events.push_back(event.GetDict().Clone());
      }
    }
    return events;
  }

  // The text at the dotted `path` of `dict`; "" when there is none.
  static std::string Text(const base::DictValue& dict, const char* path) {
    const std::string* text = dict.FindStringByDottedPath(path);
    return text ? *text : std::string();
  }

  fs::path root_;
  std::string config_;
  int consent_reads_ = 0;
  std::string spool_;
  FakePorts ports_;
  FakeHttp http_;
  FakePreferences preferences_;
};

// 1. No path, or no file: off; captures send nothing, post nothing, write
// nothing.
TEST_F(TelemetryUploaderTest, NoFileNoReporting) {
  for (const bool with_path : {false, true}) {
    auto telemetry = Make();
    telemetry->Start(
        with_path ? config_ : std::string(), spool_, base::DictValue(),
        [this] {
          ++consent_reads_;
          return true;
        },
        /*report=*/true);
    // The identity calls do nothing either.
    telemetry->SetConsent(true);
    telemetry->Identify(kSub, kClientId);
    telemetry->Reset();
    EXPECT_FALSE(telemetry->configured());
    for (int i = 0; i < 10; ++i) {
      Capture(*telemetry, "Application Opened");
    }
    ports_.RunAll();
    telemetry->WriteSpoolAtExit();
    EXPECT_TRUE(http_.requests.empty());
    EXPECT_TRUE(ports_.posted.empty());
    EXPECT_FALSE(SpoolExists());
    EXPECT_TRUE(preferences_.log.empty());
  }
  EXPECT_EQ(consent_reads_, 0);  // Unconfigured: the consent is not read.
  EXPECT_EQ(ports_.logs,
            std::vector<std::string>({"telemetry: off (no configuration)",
                                      "telemetry: off (no configuration)"}));
}

// A build that reports nothing (Mac compiles PostHog out of its open-source
// build, AppController.swift:316-321) stays off with a usable file beside
// it: nothing is read, sent, posted or written, and one line says why.
TEST_F(TelemetryUploaderTest, ABuildThatDoesNotReportIgnoresTheFile) {
  WriteConfig();
  auto telemetry = Make();
  telemetry->Start(
      config_, spool_, base::DictValue(),
      [this] {
        ++consent_reads_;
        return true;
      },
      /*report=*/false);
  telemetry->SetConsent(true);
  telemetry->Identify(kSub, kClientId);
  EXPECT_FALSE(telemetry->configured());
  Capture(*telemetry, "Application Opened");
  ports_.RunAll();
  telemetry->WriteSpoolAtExit();
  EXPECT_TRUE(http_.requests.empty());
  EXPECT_TRUE(ports_.posted.empty());
  EXPECT_FALSE(SpoolExists());
  EXPECT_TRUE(preferences_.log.empty());
  EXPECT_EQ(consent_reads_, 0);
  EXPECT_EQ(ports_.logs, std::vector<std::string>(
                             {"telemetry: off (this build does not report)"}));
}

// 2. A file that is not usable: off, one line that names no value.
TEST_F(TelemetryUploaderTest, BadFileIsOff) {
  base::DictValue no_endpoint;
  no_endpoint.Set("analytics_key", kKey);
  no_endpoint.Set("analytics_format", "posthog");
  base::DictValue no_key;
  no_key.Set("analytics_endpoint", kEndpoint);
  no_key.Set("analytics_format", "posthog");
  base::DictValue no_format;
  no_format.Set("analytics_endpoint", kEndpoint);
  no_format.Set("analytics_key", kKey);
  base::DictValue too_large;
  too_large.Set("analytics_endpoint", kEndpoint);
  too_large.Set("analytics_key", kKey);
  too_large.Set("analytics_format", "posthog");
  too_large.Set("padding", std::string(kTelemetryConfigMaxBytes, 'x'));
  const std::vector<std::function<void()>> writes = {
      [&] { WriteConfigText("not json " + std::string(kKey)); },
      [&] { WriteConfigText(base::WriteJson(no_endpoint).value_or("")); },
      [&] { WriteConfigText(base::WriteJson(no_key).value_or("")); },
      [&] { WriteConfig(kEndpoint, ""); },
      [&] { WriteConfigText(base::WriteJson(no_format).value_or("")); },
      [&] { WriteConfig(kEndpoint, kKey, "generic"); },
      // The kernel takes plain http to a private address; Linux's HTTP
      // client does not (IsUrlAllowed), so it would never connect.
      [&] { WriteConfig("http://10.0.0.1/batch/"); },
      [&] { WriteConfigText(base::WriteJson(too_large).value_or("")); },
  };
  for (size_t i = 0; i < writes.size(); ++i) {
    SCOPED_TRACE(i);
    ports_.logs.clear();
    writes[i]();
    auto telemetry = Started();
    EXPECT_FALSE(telemetry->configured());
    Capture(*telemetry, "Application Opened");
    ports_.RunAll();
    ASSERT_EQ(ports_.logs, std::vector<std::string>(
                               {"telemetry: off (configuration not usable)"}));
    EXPECT_EQ(ports_.logs[0].find("10.0.0.1"), std::string::npos);
  }
  EXPECT_TRUE(http_.requests.empty());
  EXPECT_TRUE(ports_.posted.empty());
  EXPECT_FALSE(SpoolExists());
  EXPECT_TRUE(preferences_.log.empty());
}

// A file of exactly the limit is read.
TEST_F(TelemetryUploaderTest, AFileOfTheLimitIsRead) {
  base::DictValue dict;
  dict.Set("analytics_endpoint", kEndpoint);
  dict.Set("analytics_key", kKey);
  dict.Set("analytics_format", "posthog");
  dict.Set("padding", "");
  const size_t base_size = base::WriteJson(dict).value_or("").size();
  dict.Set("padding", std::string(kTelemetryConfigMaxBytes - base_size, 'x'));
  const std::string text = base::WriteJson(dict).value_or("");
  ASSERT_EQ(text.size(), kTelemetryConfigMaxBytes);
  WriteConfigText(text);
  auto telemetry = Started();
  EXPECT_TRUE(telemetry->configured());
}

// 3. The first start creates the identity and stores it at once; the next
// start reads it back.
TEST_F(TelemetryUploaderTest, FirstStartStoresTheIdentity) {
  WriteConfig();
  {
    auto telemetry = Started();
    EXPECT_TRUE(telemetry->configured());
  }
  const std::string id = preferences_.strings[kPosthogAnonymousId.name];
  EXPECT_FALSE(id.empty());
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], id);
  EXPECT_EQ(preferences_.log.size(), 2u);
  {
    auto telemetry = Started();
    EXPECT_TRUE(telemetry->configured());
  }
  EXPECT_EQ(preferences_.strings[kPosthogAnonymousId.name], id);
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], id);
  EXPECT_EQ(preferences_.log.size(), 2u);  // Nothing written again.
  EXPECT_EQ(ports_.logs.back(), "telemetry: on");
}

// Only the anonymous id stored (a Linux choice): events go under it.
TEST_F(TelemetryUploaderTest, AnAnonymousIdAloneIsTheDistinctId) {
  WriteConfig();
  preferences_.strings[kPosthogAnonymousId.name] = "ANON-1";
  auto telemetry = Started();
  EXPECT_EQ(preferences_.strings[kPosthogAnonymousId.name], "ANON-1");
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], "ANON-1");
}

// SetConsent comes before any event. Started without
// consent (until the identity follows), a stored identified id is reset to a
// new anonymous one before the first event is recorded; events are sent without
// consent (kGatesIdentity).
TEST_F(TelemetryUploaderTest, ConsentOffAtStartResetsBeforeTheFirstEvent) {
  WriteConfig();
  preferences_.strings[kPosthogAnonymousId.name] = "ANON-1";
  preferences_.strings[kPosthogDistinctId.name] = "ACCOUNT-SUB";
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  const std::string id = preferences_.strings[kPosthogAnonymousId.name];
  EXPECT_NE(id, "ANON-1");
  EXPECT_NE(id, "ACCOUNT-SUB");
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], id);
  Capture(*telemetry, "Application Opened");
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  base::DictValue body = Body(http_.requests[0]);
  const base::ListValue* batch = body.FindList("batch");
  ASSERT_TRUE(batch);
  ASSERT_EQ(batch->size(), 1u);
  EXPECT_EQ(
      *(*batch)[0].GetDict().FindStringByDottedPath("properties.distinct_id"),
      id);
}

// 5. The request: POST to the endpoint with the two headers; the body is
// PostHog's batch with the key, the event's allowed properties, the sender
// properties and the kernel's distinct_id and phi_module.
TEST_F(TelemetryUploaderTest, TheLaunchEventIsPostedAsAPostHogBatch) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  base::DictValue opened;
  opened.Set("from_background", false);
  opened.Set("version", "0.1.3");
  opened.Set("build", "0");
  opened.Set("layout_mode", "balanced");
  opened.Set("ai_enabled", false);
  opened.Set("is_guest_mode", true);
  opened.Set("not_allowed", "x");
  telemetry->Capture("app", "Application Opened", opened);
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  const HttpRequest& request = http_.requests[0];
  EXPECT_EQ(request.method, "POST");
  EXPECT_EQ(request.url, kEndpoint);
  EXPECT_EQ(request.headers, (std::vector<std::pair<std::string, std::string>>{
                                 {"Content-Type", "application/json"},
                                 {"Authorization", "Bearer test-key-1"}}));
  base::DictValue body = Body(request);
  EXPECT_EQ(*body.FindString("api_key"), kKey);
  const base::ListValue* batch = body.FindList("batch");
  ASSERT_TRUE(batch);
  ASSERT_EQ(batch->size(), 1u);
  const base::DictValue& event = (*batch)[0].GetDict();
  EXPECT_EQ(*event.FindString("event"), "Application Opened");
  EXPECT_EQ(*event.FindString("timestamp"), "2025-12-06T05:46:40.000Z");
  const base::DictValue* properties = event.FindDict("properties");
  ASSERT_TRUE(properties);
  std::vector<std::string> keys;
  for (const auto entry : *properties) {
    keys.push_back(entry.first);
  }
  EXPECT_EQ(keys, std::vector<std::string>({"$lib", "ai_enabled", "build",
                                            "distinct_id", "from_background",
                                            "is_guest_mode", "layout_mode",
                                            "phi_module", "version"}));
  EXPECT_EQ(*properties->FindString("$lib"), "phibrowser-linux");
  EXPECT_EQ(*properties->FindString("phi_module"), "app");
  EXPECT_EQ(*properties->FindString("distinct_id"),
            preferences_.strings[kPosthogDistinctId.name]);
  EXPECT_EQ(properties->FindBool("is_guest_mode"), true);
}

// W1: PostTask cannot be cancelled; a task that a newer one superseded
// does nothing when it runs.
TEST_F(TelemetryUploaderTest, ASupersededTaskDoesNothing) {
  WriteConfig();
  http_.hold = true;
  auto telemetry = Started();
  ports_.RunWakes();  // Nothing queued: the idle wait is posted.
  ASSERT_EQ(ports_.Delays(), std::vector<int>({0, 30000}));
  Capture(*telemetry, "A");  // A new wake supersedes the wait.
  ASSERT_EQ(ports_.Delays(), std::vector<int>({0, 30000, 0}));
  ports_.RunAt(1);  // The stale wait.
  EXPECT_TRUE(http_.requests.empty());
  EXPECT_EQ(ports_.posted.size(), 3u);
  ports_.RunAt(2);
  EXPECT_EQ(http_.requests.size(), 1u);
}

// W2: a burst of captures in one task leaves one wake outstanding and makes
// one request.
TEST_F(TelemetryUploaderTest, ABurstPostsOneWake) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  for (int i = 0; i < 100; ++i) {
    Capture(*telemetry, "E" + std::to_string(i));
  }
  EXPECT_EQ(ports_.OutstandingWakes(), 1);
  ports_.RunAt(0);
  EXPECT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(Names(http_.requests[0]).size(), 64u);
}

// Capture never sends from inside the call, and an answer that comes
// before Send returns does not start the next pass inline.
TEST_F(TelemetryUploaderTest, NothingIsSentInline) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  for (int i = 0; i < 70; ++i) {
    Capture(*telemetry, "E" + std::to_string(i));
  }
  EXPECT_TRUE(http_.requests.empty());
  ports_.RunAt(0);
  EXPECT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(ports_.OutstandingWakes(), 1);  // The answer only posted.
}

// The kernel's waits reach the host exactly: the back-off after
// failures (5xx and no answer alike), the idle wait after a success.
TEST_F(TelemetryUploaderTest, TheWaitsArePostedExactly) {
  WriteConfig();
  http_.Answer(FakeHttp::Status(503, ""));
  http_.Answer(FakeHttp::Offline());
  http_.Answer(FakeHttp::Status(503, ""));
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  Capture(*telemetry, "A");
  ports_.RunAll(9);
  EXPECT_EQ(http_.requests.size(), 4u);
  std::vector<int> waits;
  for (int delay : ports_.Delays()) {
    if (delay != 0) {
      waits.push_back(delay);
    }
  }
  // The ninth task is the first idle wait, which posts the next one.
  EXPECT_EQ(waits, std::vector<int>({5000, 10000, 20000, 30000, 30000}));
}

// A 4xx drops the batch and waits the idle wait.
TEST_F(TelemetryUploaderTest, ARefusedBatchIsDropped) {
  WriteConfig();
  http_.Answer(FakeHttp::Status(400, ""));
  auto telemetry = Started();
  Capture(*telemetry, "A");
  ports_.RunWakes();
  ports_.RunWakes();
  EXPECT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(ports_.Delays().back(), 30000);
  EXPECT_FALSE(SpoolExists());
}

// At exit the queue, with the request in flight, is written
// once; a late answer writes and posts nothing; the next start sends the
// spooled events first, in order.
TEST_F(TelemetryUploaderTest, ExitWritesTheSpoolAndTheNextStartSendsIt) {
  WriteConfig();
  http_.hold = true;
  {
    auto telemetry = Started();
    Capture(*telemetry, "E1");
    Capture(*telemetry, "E2");
    Capture(*telemetry, "E3");
    ports_.RunWakes();
    ASSERT_EQ(http_.held.size(), 1u);
    telemetry->WriteSpoolAtExit();
    const std::string at_exit = ReadSpool();
    EXPECT_EQ(SpoolRows(), 3u);
    const size_t posts = ports_.posted.size();
    http_.Release(0, FakeHttp::Ok("{}"));
    EXPECT_EQ(ReadSpool(), at_exit);
    EXPECT_EQ(ports_.posted.size(), posts);
    Capture(*telemetry, "after exit");
    telemetry->WriteSpoolAtExit();
    EXPECT_EQ(ReadSpool(), at_exit);
    EXPECT_EQ(ports_.posted.size(), posts);
  }
  http_.hold = false;
  http_.requests.clear();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  Capture(*telemetry, "Application Opened");
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(Names(http_.requests[0]),
            std::vector<std::string>({"E1", "E2", "E3", "Application Opened"}));
}

// Test 8: the spool follows the results: removed after a success, kept
// after a failure.
TEST_F(TelemetryUploaderTest, TheSpoolFollowsTheResult) {
  WriteConfig();
  http_.hold = true;
  auto telemetry = Started();
  Capture(*telemetry, "A");
  ports_.RunWakes();
  EXPECT_TRUE(SpoolExists());  // Written by the pass, not by Capture.
  http_.Release(0, FakeHttp::Status(503, ""));
  EXPECT_TRUE(SpoolExists());
  EXPECT_EQ(SpoolRows(), 1u);
  ports_.RunWakes();  // Posts the back-off.
  ports_.RunAll(1);   // The back-off ends: the batch goes again.
  ASSERT_EQ(http_.held.size(), 2u);
  http_.Release(1, FakeHttp::Ok("{}"));
  EXPECT_FALSE(SpoolExists());
}

// The spool is written by a pass, never from Capture itself.
TEST_F(TelemetryUploaderTest, CaptureWritesNoFile) {
  WriteConfig();
  auto telemetry = Started();
  Capture(*telemetry, "A");
  EXPECT_FALSE(SpoolExists());
}

// The wall clock going back changes no order: the batch keeps capture
// order with the times as they were given.
TEST_F(TelemetryUploaderTest, TheWallClockGoingBackKeepsTheOrder) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  Capture(*telemetry, "A");
  ports_.unix_ms -= int64_t{3600} * 1000;
  Capture(*telemetry, "B");
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(Names(http_.requests[0]), std::vector<std::string>({"A", "B"}));
  base::DictValue body = Body(http_.requests[0]);
  const base::ListValue* batch = body.FindList("batch");
  EXPECT_EQ(*(*batch)[0].GetDict().FindString("timestamp"),
            "2025-12-06T05:46:40.000Z");
  EXPECT_EQ(*(*batch)[1].GetDict().FindString("timestamp"),
            "2025-12-06T04:46:40.000Z");
}

// An event recorded at exit posts no task (the
// shell host may be gone) and is in the spool the exit writes, which the
// next start sends; after the exit write it is dropped.
TEST_F(TelemetryUploaderTest, AnEventAtExitPostsNothingAndIsInTheSpool) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  {
    auto telemetry = Started();
    ports_.RunWakes();  // The start's pass: nothing queued.
    const size_t posts = ports_.posted.size();
    telemetry->CaptureAtExit("oobe", "oobe_interrupted", base::DictValue());
    EXPECT_EQ(ports_.posted.size(), posts);
    EXPECT_FALSE(SpoolExists());
    telemetry->WriteSpoolAtExit();
    EXPECT_EQ(SpoolRows(), 1u);
    const std::string at_exit = ReadSpool();
    telemetry->CaptureAtExit("oobe", "late", base::DictValue());
    telemetry->WriteSpoolAtExit();
    EXPECT_EQ(ReadSpool(), at_exit);
    EXPECT_EQ(ports_.posted.size(), posts);
  }
  http_.requests.clear();
  auto telemetry = Started();
  ports_.RunAll(4);  // The wake and the kernel's idle wait.
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(Names(http_.requests[0]),
            std::vector<std::string>({"oobe_interrupted"}));
}

// The analytics service drops a copy of an event with the same uuid, name,
// distinct id and day, and asks for one id per event that a retry reuses
// (PostHog's documentation, "Events": event deduplication). Each capture
// gets a fresh id from the ports, sent as the row's top-level "uuid".
TEST_F(TelemetryUploaderTest, EachCaptureHasItsOwnId) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  const int ids_before = ports_.ids;
  Capture(*telemetry, "A");
  Capture(*telemetry, "B");
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  const std::vector<base::DictValue> events = Events(0);
  ASSERT_EQ(events.size(), 2u);
  // The fake ports' ids, in lower case.
  EXPECT_EQ(
      Text(events[0], "uuid"),
      "aaaaaaaa-0000-4000-8000-" + FakePorts::Id(ids_before + 1).substr(24));
  EXPECT_EQ(
      Text(events[1], "uuid"),
      "aaaaaaaa-0000-4000-8000-" + FakePorts::Id(ids_before + 2).substr(24));
}

// The id an event goes out with is the process's random UUID in the
// canonical form: lower case (RFC 9562 section 4: written in lower case, read
// in either), 36 characters with dashes at 8, 13, 18 and 23, version 4 (the
// client's base library makes no version 7).
TEST_F(TelemetryUploaderTest, AnEventIdIsALowerCaseVersion4Uuid) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  std::vector<std::function<void()>> tasks;
  TelemetryProcessPorts ports([&tasks](int, std::function<void()> task) {
    tasks.push_back(std::move(task));
  });
  Telemetry telemetry(ports, http_, preferences_);
  telemetry.Start(
      config_, spool_, base::DictValue(), [] { return false; },
      /*report=*/true);
  telemetry.Capture("app", "A", base::DictValue());
  ASSERT_FALSE(tasks.empty());
  auto wake = tasks.front();  // The start's pass; it takes the capture.
  wake();
  ASSERT_EQ(http_.requests.size(), 1u);
  const std::vector<base::DictValue> events = Events(0);
  ASSERT_EQ(events.size(), 1u);
  const std::string id = Text(events[0], "uuid");
  ASSERT_EQ(id.size(), 36u) << id;
  for (size_t i = 0; i < id.size(); ++i) {
    const char c = id[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      EXPECT_EQ(c, '-') << id;
    } else {
      EXPECT_TRUE((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) << id;
    }
  }
  EXPECT_EQ(id[14], '4') << id;
}

// An event captured at exit has its id already in the spool, and the next
// start sends it under that id.
TEST_F(TelemetryUploaderTest, AnEventAtExitKeepsItsIdIntoTheNextStart) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  std::string id;
  {
    auto telemetry = Started();
    ports_.RunWakes();
    telemetry->CaptureAtExit("oobe", "oobe_interrupted", base::DictValue());
    telemetry->WriteSpoolAtExit();
    const base::DictValue spool =
        base::JSONReader::ReadDict(ReadSpool()).value_or(base::DictValue());
    const base::ListValue* rows = spool.FindList("batch");
    ASSERT_TRUE(rows && rows->size() == 1u && rows->front().is_dict());
    id = Text(rows->front().GetDict(), "uuid");
    EXPECT_FALSE(id.empty());
  }
  http_.requests.clear();
  auto telemetry = Started();
  ports_.RunAll(4);  // The wake and the kernel's idle wait.
  ASSERT_EQ(http_.requests.size(), 1u);
  const std::vector<base::DictValue> events = Events(0);
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(Text(events[0], "uuid"), id);
}

// A batch that is out when the browser exits stays in the spool and goes
// again at the next start: with the same ids, so that the service keeps one
// copy of each event.
TEST_F(TelemetryUploaderTest, ABatchCutOffAtExitIsSentAgainWithItsIds) {
  WriteConfig();
  http_.hold = true;
  std::vector<std::string> first;
  {
    auto telemetry = Started();
    Capture(*telemetry, "E1");
    Capture(*telemetry, "E2");
    ports_.RunWakes();
    ASSERT_EQ(http_.held.size(), 1u);
    for (const base::DictValue& event : Events(0)) {
      first.push_back(Text(event, "uuid"));
    }
    telemetry->WriteSpoolAtExit();
  }
  ASSERT_EQ(first.size(), 2u);
  EXPECT_FALSE(first[0].empty());
  EXPECT_NE(first[0], first[1]);
  http_.hold = false;
  http_.requests.clear();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started();
  ports_.RunAll(4);  // The wake and the kernel's idle wait.
  ASSERT_EQ(http_.requests.size(), 1u);
  std::vector<std::string> again;
  for (const base::DictValue& event : Events(0)) {
    again.push_back(Text(event, "uuid"));
  }
  EXPECT_EQ(again, first);
}

// Unconfigured, an event at exit is nothing, as every call.
TEST_F(TelemetryUploaderTest, AnEventAtExitUnconfiguredIsNothing) {
  auto telemetry = Started();
  telemetry->CaptureAtExit("oobe", "oobe_interrupted", base::DictValue());
  telemetry->WriteSpoolAtExit();
  EXPECT_TRUE(ports_.posted.empty());
  EXPECT_FALSE(SpoolExists());
}

// --- The identity (Mac Account.swift:187-264). The
// sub and the client id are made up. ---

// With the consent on: the stored account id stays (Mac
// resets at launch only an anonymous launch, AppController.swift:368-370).
TEST_F(TelemetryUploaderTest, TelemetryConsentOnAtStartKeepsTheIdentity) {
  WriteConfig();
  preferences_.strings[kPosthogAnonymousId.name] = "ANON-1";
  preferences_.strings[kPosthogDistinctId.name] = kSub;
  auto telemetry = Started(/*consent=*/true);
  EXPECT_EQ(consent_reads_, 1);
  EXPECT_EQ(preferences_.strings[kPosthogAnonymousId.name], "ANON-1");
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], kSub);
}

// Test 4. After Identify the next batch carries one $identify under the
// sub with the anonymous id before it and the client id as $set (Mac
// :196-200), and later events go under the sub. The
// identity is stored at once. No log line holds the sub or the id.
TEST_F(TelemetryUploaderTest, TelemetryIdentifyLinksTheNextEvents) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started(/*consent=*/true);
  const std::string anonymous = preferences_.strings[kPosthogAnonymousId.name];
  ASSERT_FALSE(anonymous.empty());
  telemetry->Identify(kSub, kClientId);
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], kSub);
  EXPECT_EQ(preferences_.strings[kPosthogAnonymousId.name], anonymous);
  Capture(*telemetry, "Application Opened");
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  const std::vector<base::DictValue> events = Events(0);
  ASSERT_EQ(events.size(), 2u);
  EXPECT_EQ(Text(events[0], "event"), "$identify");
  EXPECT_EQ(Text(events[0], "properties.distinct_id"), kSub);
  EXPECT_EQ(Text(events[0], "properties.$anon_distinct_id"), anonymous);
  const base::DictValue* set =
      events[0].FindDictByDottedPath("properties.$set");
  ASSERT_TRUE(set);
  EXPECT_EQ(set->size(), 1u);
  EXPECT_EQ(Text(*set, "chromium_metrics_client_id"), kClientId);
  EXPECT_EQ(Text(events[1], "event"), "Application Opened");
  EXPECT_EQ(Text(events[1], "properties.distinct_id"), kSub);
  for (const std::string& line : ports_.logs) {
    EXPECT_EQ(line.find(kSub), std::string::npos) << line;
    EXPECT_EQ(line.find(kClientId), std::string::npos) << line;
  }
}

// Mac :196-198: no client id, no $set.
TEST_F(TelemetryUploaderTest, TelemetryIdentifyWithoutAClientIdSetsNothing) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started(/*consent=*/true);
  telemetry->Identify(kSub, "");
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  const std::vector<base::DictValue> events = Events(0);
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(Text(events[0], "event"), "$identify");
  EXPECT_FALSE(events[0].FindByDottedPath("properties.$set"));
}

// Test 3's second grant of the same account: no new anonymous id and no
// second $identify (the kernel's rule; Mac :266-278).
TEST_F(TelemetryUploaderTest, TelemetryTheSameSubAgainKeepsTheIdentity) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started(/*consent=*/true);
  const std::string anonymous = preferences_.strings[kPosthogAnonymousId.name];
  telemetry->Identify(kSub, "");
  telemetry->Identify(kSub, "");
  EXPECT_EQ(preferences_.strings[kPosthogAnonymousId.name], anonymous);
  ports_.RunWakes();
  ASSERT_EQ(http_.requests.size(), 1u);
  EXPECT_EQ(Names(http_.requests[0]), std::vector<std::string>({"$identify"}));
}

// Without the consent Identify changes nothing (the kernel's kGatesIdentity;
// :189-192).
TEST_F(TelemetryUploaderTest, TelemetryIdentifyNeedsTheConsent) {
  WriteConfig();
  http_.Answer(FakeHttp::Ok("{}"));
  auto telemetry = Started(/*consent=*/false);
  const std::string anonymous = preferences_.strings[kPosthogAnonymousId.name];
  telemetry->Identify(kSub, kClientId);
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], anonymous);
  ports_.RunWakes();
  EXPECT_TRUE(http_.requests.empty());
  // Switched on in this run, then identified: linked.
  telemetry->SetConsent(true);
  telemetry->Identify(kSub, kClientId);
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], kSub);
}

// Mac :247-264 with reuseAnonymousId off (AppController.swift:330): a reset
// goes to a new anonymous id, stored at once; a second one does nothing.
TEST_F(TelemetryUploaderTest, TelemetryResetGoesToANewAnonymousId) {
  WriteConfig();
  auto telemetry = Started(/*consent=*/true);
  const std::string anonymous = preferences_.strings[kPosthogAnonymousId.name];
  telemetry->Identify(kSub, kClientId);
  telemetry->Reset();
  const std::string fresh = preferences_.strings[kPosthogAnonymousId.name];
  EXPECT_NE(fresh, anonymous);
  EXPECT_NE(fresh, kSub);
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], fresh);
  telemetry->Reset();
  EXPECT_EQ(preferences_.strings[kPosthogAnonymousId.name], fresh);
}

// Switching the consent off resets at that call.
TEST_F(TelemetryUploaderTest, TelemetryConsentOffResetsAnIdentifiedUser) {
  WriteConfig();
  auto telemetry = Started(/*consent=*/true);
  telemetry->Identify(kSub, kClientId);
  telemetry->SetConsent(false);
  EXPECT_NE(preferences_.strings[kPosthogDistinctId.name], kSub);
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name],
            preferences_.strings[kPosthogAnonymousId.name]);
}

// After the exit write the identity calls do nothing.
TEST_F(TelemetryUploaderTest, TelemetryIdentityAfterTheExitIsNothing) {
  WriteConfig();
  auto telemetry = Started(/*consent=*/true);
  const std::string anonymous = preferences_.strings[kPosthogAnonymousId.name];
  telemetry->WriteSpoolAtExit();
  const size_t posted = ports_.posted.size();
  telemetry->Identify(kSub, kClientId);
  telemetry->SetConsent(false);
  telemetry->Reset();
  EXPECT_EQ(preferences_.strings[kPosthogDistinctId.name], anonymous);
  EXPECT_EQ(ports_.posted.size(), posted);
}

}  // namespace
}  // namespace phi_client
