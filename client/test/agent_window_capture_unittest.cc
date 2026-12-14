// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// Reading a Phi window's shell page over a DevTools session of
// the client's own, its messages, and the work done
// off the UI thread.

#include "client/agent_window_capture.h"

#include <stdlib.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/agent_capture_json.h"
#include "client/agent_channel.h"
#include "client/png_encode.h"
#include "client/window_picture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// --- The messages ------------------------------------------------------------

TEST(AgentCaptureJsonTest, ReadsThePayload) {
  AgentCapturePayload p =
      ReadAgentCapturePayload(R"({"taskId":"t1","webPath":"/tmp/w.png"})");
  EXPECT_TRUE(p.is_object);
  EXPECT_EQ("t1", p.task_id.value_or(""));
  EXPECT_EQ("/tmp/w.png", p.web_path.value_or(""));
  EXPECT_FALSE(p.has_out_path);
  // Mac's `as? String`: another kind is no taskId, no webPath.
  p = ReadAgentCapturePayload(R"({"taskId":1,"webPath":2,"outPath":null})");
  EXPECT_FALSE(p.task_id);
  EXPECT_FALSE(p.web_path);
  EXPECT_TRUE(p.has_out_path);
  EXPECT_FALSE(ReadAgentCapturePayload(R"([])").is_object);
  EXPECT_FALSE(ReadAgentCapturePayload("{").is_object);
  EXPECT_FALSE(ReadAgentCapturePayload(R"({"webPath":""})").web_path);
}

TEST(AgentCaptureJsonTest, AnswersThePath) {
  EXPECT_EQ(R"({"path":"/run/a \"b\".png"})",
            AgentCapturePathJson("/run/a \"b\".png"));
}

// Only the Phi windows' shell pages: not the overlay, another kind's page, a
// tab, or a page at a path below the shell's.
TEST(AgentCaptureJsonTest, FindsTheShellPages) {
  const std::string list = R"([
    {"id":"A","type":"page","url":"chrome://phi-shell/"},
    {"id":"B","type":"page","url":"chrome://phi-shell/overlay.html"},
    {"id":"C","type":"page","url":"chrome://phi-shell/settings"},
    {"id":"D","type":"page","url":"http://127.0.0.1/"},
    {"id":"E","type":"iframe","url":"chrome://phi-shell/"},
    {"id":"F","type":"page","url":"chrome://phi-shell/"}])";
  EXPECT_EQ((std::vector<std::string>{"A", "F"}), ShellPageTargets(list));
  EXPECT_TRUE(ShellPageTargets("nonsense").empty());
}

// The measure is a read-only evaluation (no method that acts on the page).
TEST(AgentCaptureJsonTest, TheRequests) {
  const std::string measure = ShellPageMeasureRequest(5);
  EXPECT_NE(std::string::npos, measure.find(R"("id":5)"));
  EXPECT_NE(std::string::npos, measure.find(R"("method":"Runtime.evaluate")"));
  EXPECT_NE(std::string::npos, measure.find("devicePixelRatio"));
  EXPECT_NE(std::string::npos, measure.find("main.content"));
  EXPECT_NE(std::string::npos, measure.find("space-item[aria-pressed=true]"));
  const std::string capture = ShellPageCaptureRequest(6);
  EXPECT_NE(std::string::npos, capture.find(R"("id":6)"));
  EXPECT_NE(std::string::npos,
            capture.find(R"("method":"Page.captureScreenshot")"));
  EXPECT_NE(std::string::npos, capture.find(R"("format":"png")"));
}

TEST(AgentCaptureJsonTest, ReadsTheReplies) {
  EXPECT_EQ(3, DevToolsReplyId(R"({"id":3,"result":{}})").value_or(-1));
  EXPECT_FALSE(DevToolsReplyId(R"({"method":"Page.frameNavigated"})"));
  const std::optional<ShellPageMetrics> metrics = ParseShellPageMetrics(
      R"({"id":1,"result":{"result":{"type":"string",)"
      R"("value":"[925,596,1.5,true,[240,0,685,596],\"agentspace-1\"]"}}})");
  ASSERT_TRUE(metrics.has_value());
  const ShellPageMetrics got = metrics.value_or(ShellPageMetrics());
  EXPECT_EQ(925, got.css_width);
  EXPECT_EQ(596, got.css_height);
  EXPECT_DOUBLE_EQ(1.5, got.scale);
  EXPECT_TRUE(got.dark);
  EXPECT_EQ((PictureRect{240, 0, 685, 596}), got.content);
  EXPECT_EQ("agentspace-1", got.space_id);
  EXPECT_FALSE(ParseShellPageMetrics(R"({"id":1,"error":{"message":"x"}})"));
  EXPECT_FALSE(ParseShellPageMetrics(
      R"({"id":1,"result":{"result":{"type":"string","value":"[1,2]"}}})"));
  // "aGk=" is "hi".
  EXPECT_EQ(
      "hi",
      ParseScreenshotPng(R"({"id":2,"result":{"data":"aGk="}})").value_or(""));
  EXPECT_FALSE(ParseScreenshotPng(R"({"id":2,"error":{"code":-32000}})"));
}

// --- The reader --------------------------------------------------------------

// The DevTools calls (the channel's AgentDevTools), with the pages' answers
// held until the test sends them.
class FakeDevTools : public AgentDevTools {
 public:
  uint64_t OpenSession(const char* target,
                       phi_framework::PhiDevToolsClient* client) override {
    const uint64_t session = next_session++;
    targets[session] = target;
    this->client = client;
    return session;
  }
  void SendMessage(uint64_t session, const char* json, size_t length) override {
    sent.push_back(targets[session] + " " + std::string(json, length));
  }
  void CloseSession(uint64_t session) override { closed.push_back(session); }
  bool DiscoveryJson(const char* path, std::string* out) override {
    *out = list;
    return true;
  }
  void SetSessionScope(uint64_t, const int64_t*, int) override {
    ADD_FAILURE() << "the reader's sessions are not scoped";
  }

  // The page `target` answers the message `id` with `result`.
  void Reply(const std::string& target, int id, const std::string& result) {
    for (const auto& [session, name] : targets) {
      if (name == target) {
        const std::string message =
            "{\"id\":" + std::to_string(id) + "," + result + "}";
        client->OnDevToolsMessage(session, message.data(), message.size());
        return;
      }
    }
    ADD_FAILURE() << "no session on " << target;
  }
  void Measures(const std::string& target, const std::string& value) {
    Reply(target, LastId(target),
          R"("result":{"result":{"type":"string","value":")" + value + "\"}}");
  }
  // The id of the last message sent to `target`.
  int LastId(const std::string& target) {
    for (size_t i = sent.size(); i-- > 0;) {
      if (sent[i].rfind(target + " ", 0) == 0) {
        const size_t at = sent[i].find("\"id\":") + 5;
        return std::stoi(sent[i].substr(at));
      }
    }
    return -1;
  }

  std::string list;
  uint64_t next_session = 41;
  std::map<uint64_t, std::string> targets;
  phi_framework::PhiDevToolsClient* client = nullptr;
  std::vector<std::string> sent;
  std::vector<uint64_t> closed;
};

class ShellPageReaderTest : public testing::Test {
 protected:
  void Read(std::vector<std::string> targets, bool pixels) {
    reader_ = std::make_unique<ShellPageReader>(
        devtools_, std::move(targets),
        ShellPageQuery{{240, 0, 400, 300}, "agentspace-1", pixels},
        [this](const ShellPageReading& reading) {
          EXPECT_FALSE(reading_) << "done twice";
          reading_ = reading;
        });
    reader_->Start();
  }
  void Shot(const std::string& target) {
    devtools_.Reply(target, devtools_.LastId(target),
                    R"("result":{"data":"aGk="})");
  }

  // What the reader answered (asserted to be there first).
  ShellPageReading Got() const { return reading_.value_or(ShellPageReading()); }

  FakeDevTools devtools_;
  std::unique_ptr<ShellPageReader> reader_;
  std::optional<ShellPageReading> reading_;
};

// The window's page: its content area is the query's, its strip shows the
// agent's Space.
constexpr char kOwn[] = R"([640,300,2,false,[240,0,400,300],\"agentspace-1\"])";
// The same window showing the user's Space.
constexpr char kOwnUsers[] =
    R"([640,300,2,false,[240,0,400,300],\"default-space\"])";
// Another window, laid out otherwise.
constexpr char kOther[] = R"([900,700,1,false,[300,0,600,700],\"s2\"])";

// The discovery is the caller's (off the UI thread): the shell pages of a
// discovery document, and nothing else, are what the reader is handed.
TEST(ShellPageTargetsTest, ComeFromTheDiscoveryDocument) {
  FakeDevTools devtools;
  devtools.list =
      R"([{"id":"A","type":"page","url":"chrome://phi-shell/"},)"
      R"({"id":"B","type":"page","url":"chrome://phi-shell/overlay.html"}])";
  EXPECT_EQ(std::vector<std::string>{"A"}, DiscoverShellPages(devtools));
}

// Not watched: measured, never captured; the session closed.
TEST_F(ShellPageReaderTest, MeasuresWithoutPixels) {
  Read({"A"}, false);
  ASSERT_EQ(1u, devtools_.sent.size());
  EXPECT_NE(std::string::npos, devtools_.sent[0].find("Runtime.evaluate"));
  devtools_.Measures("A", kOwn);
  ASSERT_TRUE(reading_.has_value());
  EXPECT_TRUE(Got().found);
  EXPECT_EQ(640, Got().css_width);
  EXPECT_EQ(300, Got().css_height);
  EXPECT_DOUBLE_EQ(2.0, Got().scale);
  EXPECT_TRUE(Got().png.empty());
  EXPECT_EQ(1u, devtools_.sent.size());
  EXPECT_EQ(std::vector<uint64_t>{41}, devtools_.closed);
  EXPECT_TRUE(reader_->finished());
}

// Watched: the page that matches and shows the agent's Space is captured.
TEST_F(ShellPageReaderTest, CapturesTheMatchingPage) {
  Read({"A"}, true);
  devtools_.Measures("A", kOwn);
  ASSERT_FALSE(reading_);
  ASSERT_EQ(2u, devtools_.sent.size());
  EXPECT_NE(std::string::npos,
            devtools_.sent[1].find("Page.captureScreenshot"));
  Shot("A");
  ASSERT_TRUE(reading_.has_value());
  EXPECT_TRUE(Got().found);
  EXPECT_EQ("hi", Got().png);
  EXPECT_EQ(std::vector<uint64_t>{41}, devtools_.closed);
}

// The page still draws the user's Space (it follows the controller a frame
// later): the size is known, but no pixels are taken (in doubt, the
// ground).
TEST_F(ShellPageReaderTest, APageShowingAnotherSpaceGivesNoPixels) {
  Read({"A"}, true);
  devtools_.Measures("A", kOwnUsers);
  ASSERT_TRUE(reading_.has_value());
  EXPECT_TRUE(Got().found);
  EXPECT_TRUE(Got().png.empty());
  EXPECT_EQ(1u, devtools_.sent.size());
}

// Two Phi windows: the one whose content area is the query's is the one;
// the other is measured only.
TEST_F(ShellPageReaderTest, TellsTwoWindowsApartByTheirContentArea) {
  Read({"A", "B"}, true);
  devtools_.Measures("A", kOther);
  devtools_.Measures("B", kOwn);
  ASSERT_EQ(3u, devtools_.sent.size());
  EXPECT_EQ("B ", devtools_.sent[2].substr(0, 2));
  Shot("B");
  ASSERT_TRUE(reading_.has_value());
  EXPECT_EQ(640, Got().css_width);
  EXPECT_EQ("hi", Got().png);
  EXPECT_EQ(2u, devtools_.closed.size());
}

// Two windows alike: the size is known, but which page is the window's is
// not, so no pixels are taken.
TEST_F(ShellPageReaderTest, TwoAlikeAreAmbiguous) {
  Read({"A", "B"}, true);
  devtools_.Measures("A", kOwn);
  devtools_.Measures("B", kOwn);
  ASSERT_TRUE(reading_.has_value());
  EXPECT_TRUE(Got().found);
  EXPECT_TRUE(Got().ambiguous);
  EXPECT_TRUE(Got().png.empty());
  EXPECT_EQ(2u, devtools_.sent.size());
}

// A page that could not be measured might have been the window's: the
// other one that matches is not trusted with pixels (fails closed).
TEST_F(ShellPageReaderTest, AnUnmeasuredPageWithholdsThePixels) {
  Read({"A", "B"}, true);
  devtools_.Reply("A", devtools_.LastId("A"), R"("error":{"code":-32000})");
  devtools_.Measures("B", kOwn);
  ASSERT_TRUE(reading_.has_value());
  EXPECT_TRUE(Got().found);
  EXPECT_TRUE(Got().png.empty());
  reading_.reset();
  devtools_.targets.clear();
  devtools_.sent.clear();
  Read({"A", "B"}, true);
  devtools_.client->OnDevToolsSessionClosed(devtools_.next_session - 2);
  devtools_.Measures("B", kOwn);
  ASSERT_TRUE(reading_.has_value());
  EXPECT_TRUE(Got().png.empty());
}

// No page matches (the window is being resized) or none is listed: nothing
// found.
TEST_F(ShellPageReaderTest, NothingMatches) {
  Read({"A"}, false);
  devtools_.Measures("A",
                     R"([640,300,1,false,[200,0,440,300],\"agentspace-1\"])");
  ASSERT_TRUE(reading_.has_value());
  EXPECT_FALSE(Got().found);
  reading_.reset();
  Read({}, false);
  ASSERT_TRUE(reading_.has_value());
  EXPECT_FALSE(Got().found);
}

TEST_F(ShellPageReaderTest, AClosedSessionCountsAsNoPage) {
  Read({"A"}, true);
  devtools_.client->OnDevToolsSessionClosed(41);
  ASSERT_TRUE(reading_.has_value());
  EXPECT_FALSE(Got().found);
}

// A failed capture is nothing found too.
TEST_F(ShellPageReaderTest, AFailedCaptureFindsNothing) {
  Read({"A"}, true);
  devtools_.Measures("A", kOwn);
  devtools_.Reply("A", devtools_.LastId("A"), R"("error":{"code":-32000})");
  ASSERT_TRUE(reading_.has_value());
  EXPECT_FALSE(Got().found);
}

// Called off: every session closed, nothing answered later.
TEST_F(ShellPageReaderTest, CancelClosesAndAnswersNothing) {
  Read({"A"}, true);
  reader_->Cancel();
  EXPECT_EQ(std::vector<uint64_t>{41}, devtools_.closed);
  EXPECT_TRUE(reader_->finished());
  EXPECT_FALSE(reading_);
}

// --- The work off the UI thread ----------------------------------------------

class WindowCaptureJobTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-capture-job-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
  }
  void TearDown() override {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }
  static std::string Solid(int width,
                           int height,
                           uint8_t r,
                           uint8_t g,
                           uint8_t b) {
    std::vector<uint8_t> bgra;
    for (int i = 0; i < width * height; ++i) {
      bgra.insert(bgra.end(), {b, g, r, 255});
    }
    return EncodePngFromBgra(bgra.data(), width, height);
  }
  PictureImage Written(const std::optional<std::string>& path) {
    EXPECT_TRUE(path);
    std::ifstream in(path.value_or(""), std::ios::binary);
    std::stringstream bytes;
    bytes << in.rdbuf();
    return DecodeCapturePng(bytes.str()).value_or(PictureImage());
  }
  WindowCaptureJob Job() {
    WindowCaptureJob job;
    job.css_width = 8;
    job.css_height = 4;
    job.scale = 1.0;
    job.page = {4, 0, 4, 4};
    job.directory = root_ + "/out";
    job.owner = geteuid();
    return job;
  }

  std::string root_;
};

// The shell's pixels set the canvas, and the scale the page's place in it
// (the shell picture's width over the page's CSS width).
TEST_F(WindowCaptureJobTest, TheShellPictureSetsTheCanvas) {
  WindowCaptureJob job = Job();
  job.scale = 1.5;
  job.shell_png = Solid(12, 6, 1, 2, 3);
  const PictureImage image = Written(RunWindowCapture(job));
  ASSERT_EQ(12, image.width);
  ASSERT_EQ(6, image.height);
  EXPECT_EQ(1, image.rgba[0]);
}

// Without shell pixels (or with ones that do not decode), the ground at the
// scaled size; the dark ground when asked.
TEST_F(WindowCaptureJobTest, WithoutShellPixelsTheGround) {
  WindowCaptureJob job = Job();
  job.scale = 2.0;
  job.ground = kShellGroundDark;
  job.shell_png = "not a png";
  const PictureImage image = Written(RunWindowCapture(job));
  ASSERT_EQ(16, image.width);
  ASSERT_EQ(8, image.height);
  EXPECT_EQ(0x2a, image.rgba[0]);
}

// The page picture is read from webPath and placed in the page's rect.
TEST_F(WindowCaptureJobTest, ThePagePictureIsPlaced) {
  WindowCaptureJob job = Job();
  job.web_path = root_ + "/web.png";
  std::ofstream(job.web_path, std::ios::binary) << Solid(4, 4, 0, 0, 200);
  const PictureImage image = Written(RunWindowCapture(job));
  EXPECT_EQ(0xf3, image.rgba[0]);
  EXPECT_EQ(200, image.rgba[(4 * 4) + 2]);
}

// Nothing to write into, or a canvas too large to encode: no file.
TEST_F(WindowCaptureJobTest, FailsWithoutADirectoryOrACanvas) {
  WindowCaptureJob job = Job();
  job.directory = "";
  EXPECT_FALSE(RunWindowCapture(job));
  job = Job();
  job.css_width = 0;
  EXPECT_FALSE(RunWindowCapture(job));
  job = Job();
  job.css_width = kMaxPictureSide + 1;
  EXPECT_FALSE(RunWindowCapture(job));
  EXPECT_FALSE(std::filesystem::exists(root_ + "/out/x"));
}

}  // namespace
}  // namespace phi_client
