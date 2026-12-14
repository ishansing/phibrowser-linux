// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.captureWindow on the agent's own task (Mac
// AgentSpaceRouter+Capture.swift:21-59; Windows phi_verbs_lifecycle.cc:
// 650-689 for the shape without outPath).

#include <stdlib.h>
#include <sys/stat.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_verbs.h"
#include "client/agent_window_capture.h"
#include "client/png_encode.h"
#include "client/profile_list.h"
#include "client/tab_state.h"
#include "client/test/framework_driver.h"
#include "client/test/incognito_space_fixture.h"
#include "client/window_picture.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::ShellId;
using phi_framework::WindowKind;

constexpr char kCapA[] = "capability-a";
constexpr char kCapB[] = "capability-b";

using Rgba = std::vector<uint8_t>;

// A PNG of one colour, as Chromium's captures are (8-bit RGBA).
std::string SolidPng(int width, int height, const Rgba& colour) {
  std::vector<uint8_t> bgra;
  for (int i = 0; i < width * height; ++i) {
    bgra.insert(bgra.end(), {colour[2], colour[1], colour[0], colour[3]});
  }
  return EncodePngFromBgra(bgra.data(), width, height);
}

std::string ReadFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

// The framework's part the agent tasks use, with the shell page's reading
// held until the test answers it, the work "off the UI thread" run at once,
// and the panes' bounds as the test sets them.
class CapturingBrowsers : public AgentBrowsers {
 public:
  uint64_t RequestAgentBrowser(const std::string&) override {
    return next_token++;
  }
  std::vector<ProfileInfo> Profiles() override {
    return {{"Default", "Your Phi", true}};
  }
  std::vector<std::string> DisallowedProfiles() override { return {}; }
  void CloseBrowser(int64_t window) override {}
  int32_t TabOfTarget(const std::string&) override { return -1; }
  std::string JavaScriptDialogState(const std::string&) override { return ""; }
  bool HandleJavaScriptDialog(const std::string&,
                              bool,
                              const std::optional<std::string>&,
                              bool*) override {
    return false;
  }
  void SetAgentMode(int64_t, bool) override {}
  std::string DownloadsJson(int64_t) override { return "[]"; }
  bool DownloadActionByGuid(int64_t,
                            const std::string&,
                            const std::string&) override {
    return false;
  }
  std::vector<std::string> DiscoverShellPages() override {
    ++discoveries;
    return {"shell-page"};
  }
  void ReadShellPage(
      uint64_t request,
      const std::vector<std::string>& targets,
      const ShellPageQuery& query,
      std::function<void(const ShellPageReading&)> done) override {
    reads.push_back({request, targets, query});
    pending = std::move(done);
  }
  void CancelShellPage(uint64_t request) override {
    cancelled.push_back(request);
  }
  bool TabContentBounds(int64_t window,
                        int32_t tab,
                        PictureRect* bounds) override {
    const auto it = panes.find(tab);
    if (it == panes.end()) {
      return false;
    }
    *bounds = it->second;
    return true;
  }
  std::string CaptureDirectory() override { return directory; }
  // Off the UI thread: at once, or held until the test runs it.
  void RunOffUiThread(std::function<void()> work) override {
    ++off_ui;
    if (hold_off_ui) {
      held.push_back(std::move(work));
    } else {
      work();
    }
  }

  // Answers the last reading.
  void Answer(const ShellPageReading& reading) {
    ASSERT_TRUE(pending) << "no reading was asked for";
    auto done = std::move(pending);
    pending = nullptr;
    done(reading);
  }

  struct Read {
    uint64_t request;
    std::vector<std::string> targets;
    ShellPageQuery query;
  };
  uint64_t next_token = 7000;
  std::vector<Read> reads;
  std::function<void(const ShellPageReading&)> pending;
  std::vector<uint64_t> cancelled;
  std::map<int32_t, PictureRect> panes;
  std::string directory;
  int off_ui = 0;
  int discoveries = 0;
  bool hold_off_ui = false;
  std::vector<std::function<void()>> held;
};

class AgentCaptureWindowTest : public IncognitoSpaceTest {
 protected:
  AgentCaptureWindowTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetClock([this] { return now_ms_; });
  }
  void SetUp() override {
    char pattern[] = "/tmp/phi-capture-verb-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
    browsers_.directory = root_ + "/phi-capture.test";
  }
  void TearDown() override {
    IncognitoSpaceTest::TearDown();
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  static AgentPrincipal Principal(const char* capability) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = capability;
    principal.capabilities = kAgentSpaceCapability;
    return principal;
  }
  // Starts a verb; its answer lands in `answer_`.
  void Begin(const std::string& payload, const char* capability = kCapA) {
    answer_.reset();
    controller_.agent_tasks()->RunAgentVerb(
        Principal(capability), "agentSpace.captureWindow", payload,
        [this](const AgentVerbResult& result) {
          EXPECT_FALSE(answer_.has_value()) << "answered twice";
          answer_ = result;
        });
    host_.RunTasks();
  }
  AgentVerbResult Answered() {
    host_.RunTasks();
    EXPECT_TRUE(answer_.has_value()) << "not answered";
    return answer_.value_or(AgentVerbResult());
  }
  // A task `id` of kCapA whose Browser `window` came.
  void TaskRuns(const char* id, int64_t window) {
    controller_.agent_tasks()->RunAgentVerb(
        Principal(kCapA), "agentSpace.create",
        std::string(R"({"taskId":")") + id + "\"}",
        [](const AgentVerbResult&) {});
    tabs_.windows[window] = ThreeTabs();
    framework_.Create({.window = window,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
    host_.RunTasks();
  }
  // The page reports its content area (DIPs).
  void ContentArea(int x, int y, int width, int height) {
    Page(first_, "{\"v\":1,\"type\":\"content_rect\",\"x\":" +
                     std::to_string(x) + ",\"y\":" + std::to_string(y) +
                     ",\"width\":" + std::to_string(width) +
                     ",\"height\":" + std::to_string(height) + "}");
  }
  void Watch() {
    Page(first_,
         "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"agentspace-1\"}");
  }
  void Unwatch() {
    Page(first_,
         "{\"v\":1,\"type\":\"space_select\",\"space_id\":\"default-space\"}");
  }
  // The agent's page picture, a file of one colour.
  std::string WebPicture(int width, int height, const Rgba& colour) {
    const std::string path = root_ + "/web.png";
    std::ofstream(path, std::ios::binary) << SolidPng(width, height, colour);
    return path;
  }
  // The shell page as the reading gives it: `width` x `height` CSS pixels at
  // `scale`, its pixels one colour when given.
  static ShellPageReading Reading(int width,
                                  int height,
                                  double scale,
                                  std::optional<Rgba> pixels) {
    ShellPageReading reading;
    reading.found = true;
    reading.css_width = width;
    reading.css_height = height;
    reading.scale = scale;
    if (pixels) {
      reading.png = SolidPng(static_cast<int>(width * scale),
                             static_cast<int>(height * scale), *pixels);
    }
    return reading;
  }
  // The answer's picture.
  PictureImage Picture(const AgentVerbResult& result) {
    const std::string prefix = R"({"path":")";
    EXPECT_EQ(prefix, result.fields_json.substr(0, prefix.size()));
    const std::string path = result.fields_json.substr(
        prefix.size(), result.fields_json.size() - prefix.size() - 2);
    EXPECT_EQ(browsers_.directory + "/",
              path.substr(0, browsers_.directory.size() + 1));
    std::optional<PictureImage> image = DecodeCapturePng(ReadFile(path));
    EXPECT_TRUE(image) << path;
    return image.value_or(PictureImage());
  }
  static Rgba At(const PictureImage& image, int x, int y) {
    const size_t at = (static_cast<size_t>(y) * image.width + x) * 4;
    return {image.rgba[at], image.rgba[at + 1], image.rgba[at + 2],
            image.rgba[at + 3]};
  }

  CapturingBrowsers browsers_;
  int64_t now_ms_ = 10'000'000;
  std::string root_;
  std::optional<AgentVerbResult> answer_;
};

const Rgba kShellPixels = {10, 20, 30, 255};
const Rgba kPage = {0, 0, 200, 255};
const Rgba kGround = {0xf3, 0xf3, 0xf5, 255};

// --- The payload and the task ------------------------------------------------

// outPath (a path of the caller's choosing) is the host's capability, which
// no agent holds here: refused before anything else (Windows
// phi_control_dispatcher.cc:1027-1029, the gate before the handler;
// :636-644 names it test_rig_only).
TEST_F(AgentCaptureWindowTest, OutPathIsRefused) {
  Start();
  TaskRuns("t1", 300);
  Begin(R"({"taskId":"t1","outPath":"/tmp/x.png"})");
  const AgentVerbResult result = Answered();
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(AgentErrorCode::kTestRigOnly, result.code);
  Begin(R"({"outPath":""})");
  EXPECT_EQ(AgentErrorCode::kTestRigOnly, Answered().code);
  EXPECT_TRUE(browsers_.reads.empty());
  EXPECT_FALSE(std::filesystem::exists(browsers_.directory));
}

// Mac :22-26: a taskId string is required.
TEST_F(AgentCaptureWindowTest, ATaskIdIsRequired) {
  Start();
  TaskRuns("t1", 300);
  Begin(R"({})");
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, Answered().code);
  Begin(R"({"taskId":7})");
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, Answered().code);
  Begin(R"([1])");
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, Answered().code);
  EXPECT_TRUE(browsers_.reads.empty());
}

// Another capability's task, and one not there, are unknown (Mac :28-31);
// a task whose Browser has not come too (:34-37).
TEST_F(AgentCaptureWindowTest, AnotherCallersTaskIsUnknown) {
  Start();
  TaskRuns("t1", 300);
  Begin(R"({"taskId":"t1"})", kCapB);
  EXPECT_EQ(AgentErrorCode::kUnknownTask, Answered().code);
  Begin(R"({"taskId":"nope"})");
  EXPECT_EQ(AgentErrorCode::kUnknownTask, Answered().code);
  controller_.agent_tasks()->RunAgentVerb(Principal(kCapA), "agentSpace.create",
                                          R"({"taskId":"t2"})",
                                          [](const AgentVerbResult&) {});
  host_.RunTasks();
  Begin(R"({"taskId":"t2"})");
  EXPECT_EQ(AgentErrorCode::kUnknownTask, Answered().code);
  EXPECT_TRUE(browsers_.reads.empty());
}

// The verb does not prolong the task's life (Mac :28-29 touchKeepAlive:
// false), unlike every other task verb here.
TEST_F(AgentCaptureWindowTest, TheTaskIsNotKeptAlive) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  const auto remaining = [this] {
    std::string listed;
    controller_.agent_tasks()->RunAgentVerb(
        Principal(kCapA), "agentSpace.list", "{}",
        [&listed](const AgentVerbResult& result) {
          listed = result.fields_json;
        });
    const size_t at = listed.find("\"keepAliveRemainingSeconds\":");
    EXPECT_NE(std::string::npos, at) << listed;
    return listed.substr(at, listed.find_first_of(",}", at) - at);
  };
  const std::string before = remaining();
  now_ms_ += 5000;
  const std::string later = remaining();
  ASSERT_NE(before, later);
  Begin(R"({"taskId":"t1"})");
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  ASSERT_TRUE(Answered().ok);
  // A touch would have put the clock back to where it began.
  EXPECT_EQ(later, remaining());
}

// --- The picture -------------------------------------------------------------

// Not watched: the shell page is only measured, never captured; the
// sidebar's column is the ground colour and the page is in the content
// area. The work is done off the UI thread.
TEST_F(AgentCaptureWindowTest, NotWatchedTheSidebarIsTheGround) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Begin(R"({"taskId":"t1","webPath":")" + WebPicture(400, 300, kPage) + "\"}");
  ASSERT_EQ(1u, browsers_.reads.size());
  EXPECT_EQ(std::vector<std::string>{"shell-page"}, browsers_.reads[0].targets);
  EXPECT_EQ("agentspace-1", browsers_.reads[0].query.space_id);
  EXPECT_FALSE(browsers_.reads[0].query.pixels);
  EXPECT_EQ((PictureRect{240, 0, 400, 300}), browsers_.reads[0].query.content);
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  const PictureImage image = Picture(Answered());
  ASSERT_EQ(640, image.width);
  ASSERT_EQ(300, image.height);
  EXPECT_EQ(kGround, At(image, 10, 10));
  EXPECT_EQ(kGround, At(image, 239, 299));
  EXPECT_EQ(kPage, At(image, 240, 0));
  EXPECT_EQ(kPage, At(image, 440, 150));
  // The discovery and the picture, both off the UI thread.
  EXPECT_EQ(2, browsers_.off_ui);
  EXPECT_EQ(1, browsers_.discoveries);
}

// The shell page is not read before the discovery, done off the UI thread,
// has come back; the answer is given on the UI thread once the picture is
// written.
TEST_F(AgentCaptureWindowTest, TheWorkOffTheUiThreadIsWaitedFor) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  browsers_.hold_off_ui = true;
  Begin(R"({"taskId":"t1"})");
  EXPECT_TRUE(browsers_.reads.empty());
  ASSERT_EQ(1u, browsers_.held.size());
  browsers_.held[0]();
  host_.RunTasks();
  ASSERT_EQ(1u, browsers_.reads.size());
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  host_.RunTasks();
  EXPECT_FALSE(answer_.has_value());
  ASSERT_EQ(2u, browsers_.held.size());
  browsers_.held[1]();
  EXPECT_FALSE(answer_.has_value());
  EXPECT_TRUE(Answered().ok);
}

// At most four captures at once; a fifth answers busy.
TEST_F(AgentCaptureWindowTest, AFifthCaptureAtOnceIsBusy) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  browsers_.hold_off_ui = true;
  int answered = 0;
  for (int i = 0; i < 4; ++i) {
    controller_.agent_tasks()->RunAgentVerb(
        Principal(kCapA), "agentSpace.captureWindow", R"({"taskId":"t1"})",
        [&answered](const AgentVerbResult&) { ++answered; });
  }
  EXPECT_EQ(0, answered);
  Begin(R"({"taskId":"t1"})");
  EXPECT_EQ(AgentErrorCode::kBusy, Answered().code);
  now_ms_ += AgentSpacesUi::kCaptureTimeoutMs;
  host_.RunTasks();
  EXPECT_EQ(4, answered);
}

// Even when the reading brings pixels for a Space nobody watches, none of
// them is used: no pixel outside the content area comes from the shell.
TEST_F(AgentCaptureWindowTest, NotWatchedNoShellPixelIsUsed) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Begin(R"({"taskId":"t1"})");
  browsers_.Answer(Reading(640, 300, 1.0, kShellPixels));
  const PictureImage image = Picture(Answered());
  for (int y = 0; y < image.height; y += 7) {
    for (int x = 0; x < 240; x += 7) {
      ASSERT_EQ(kGround, At(image, x, y)) << x << "," << y;
    }
  }
}

// Watched (as Mac): the shell page's own capture, with the page over
// the content area.
TEST_F(AgentCaptureWindowTest, WatchedIsTheShellPageWithThePage) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Watch();
  Begin(R"({"taskId":"t1","webPath":")" + WebPicture(400, 300, kPage) + "\"}");
  ASSERT_EQ(1u, browsers_.reads.size());
  EXPECT_TRUE(browsers_.reads[0].query.pixels);
  browsers_.Answer(Reading(640, 300, 1.0, kShellPixels));
  const PictureImage image = Picture(Answered());
  EXPECT_EQ(kShellPixels, At(image, 10, 10));
  EXPECT_EQ(kPage, At(image, 300, 150));
}

// The user leaves the agent's Space while the shell is captured: the
// capture may show the user's Space, so it is not used.
TEST_F(AgentCaptureWindowTest, LeftWhileCapturingTheGroundIsDrawn) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Watch();
  Begin(R"({"taskId":"t1"})");
  Unwatch();
  browsers_.Answer(Reading(640, 300, 1.0, kShellPixels));
  EXPECT_EQ(kGround, At(Picture(Answered()), 10, 10));
}

// Two Phi windows whose shell pages cannot be told apart: in doubt, the
// ground.
TEST_F(AgentCaptureWindowTest, AnAmbiguousShellPageIsNotUsed) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Watch();
  Begin(R"({"taskId":"t1"})");
  ShellPageReading reading = Reading(640, 300, 1.0, kShellPixels);
  reading.ambiguous = true;
  browsers_.Answer(reading);
  EXPECT_EQ(kGround, At(Picture(Answered()), 10, 10));
}

// At twice the scale the picture is in device pixels: the page fills the
// scaled content area.
TEST_F(AgentCaptureWindowTest, AtScaleTwoThePictureIsInDevicePixels) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Begin(R"({"taskId":"t1","webPath":")" + WebPicture(800, 600, kPage) + "\"}");
  browsers_.Answer(Reading(640, 300, 2.0, std::nullopt));
  const PictureImage image = Picture(Answered());
  ASSERT_EQ(1280, image.width);
  ASSERT_EQ(600, image.height);
  EXPECT_EQ(kGround, At(image, 479, 10));
  EXPECT_EQ(kPage, At(image, 480, 10));
  EXPECT_EQ(kPage, At(image, 1279, 599));
}

// In a split the page picture is the active pane's: it goes into that
// pane's part of the content area (the skill's screenshotBrowser: "only the
// active pane's page is filled in").
TEST_F(AgentCaptureWindowTest, InASplitThePageGoesIntoTheActivePane) {
  Start();
  TaskRuns("t1", 300);
  TabsSnapshot split = ThreeTabs();
  for (TabItem& item : split.items) {
    item.active = item.id == split.items[1].id;
  }
  split.items[0].split_id = "sp";
  split.items[1].split_id = "sp";
  split.splits.push_back({"sp", false, {split.items[0].id, split.items[1].id}});
  tabs_.windows[300] = split;
  browsers_.panes[split.items[0].id] = {1000, 50, 196, 300};
  browsers_.panes[split.items[1].id] = {1204, 50, 196, 300};
  ContentArea(240, 0, 400, 300);
  Begin(R"({"taskId":"t1","webPath":")" + WebPicture(196, 300, kPage) + "\"}");
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  const PictureImage image = Picture(Answered());
  EXPECT_EQ(kGround, At(image, 300, 150));
  EXPECT_EQ(kGround, At(image, 443, 150));
  EXPECT_EQ(kPage, At(image, 444, 150));
  EXPECT_EQ(kPage, At(image, 639, 299));
}

// A page picture that cannot be read gives the picture without the page, no
// error (Mac :42, Windows phi_window_capture.cc:89-92).
TEST_F(AgentCaptureWindowTest, AnUnreadablePagePictureIsLeftOut) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  std::ofstream(root_ + "/bad.png") << "not a png";
  Begin(R"({"taskId":"t1","webPath":")" + root_ + "/bad.png\"}");
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  const PictureImage image = Picture(Answered());
  EXPECT_EQ(kGround, At(image, 300, 150));
  Begin(R"({"taskId":"t1","webPath":"relative.png"})");
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  EXPECT_TRUE(Answered().ok);
}

// --- The failures ------------------------------------------------------------

// No shell page found: capture_failed (Mac :43-45; a reason the closed table
// folds into internal, Windows phi_verb_registry.cc:89).
TEST_F(AgentCaptureWindowTest, NoShellPageIsACaptureFailure) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Begin(R"({"taskId":"t1"})");
  browsers_.Answer(ShellPageReading());
  const AgentVerbResult result = Answered();
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(AgentErrorCode::kInternal, result.code);
  EXPECT_EQ("capture_failed", result.reason);
}

// A reading that never comes: capture_failed after the timeout, the reading
// is called off, and a late one changes nothing.
TEST_F(AgentCaptureWindowTest, AReadingThatNeverComesTimesOut) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Begin(R"({"taskId":"t1"})");
  now_ms_ += AgentSpacesUi::kCaptureTimeoutMs - 1;
  host_.RunTasks();
  EXPECT_FALSE(answer_.has_value());
  now_ms_ += 1;
  const AgentVerbResult result = Answered();
  EXPECT_EQ("capture_failed", result.reason);
  EXPECT_EQ(std::vector<uint64_t>{browsers_.reads[0].request},
            browsers_.cancelled);
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  host_.RunTasks();
}

// The task's window has no content area yet: the picture is still made,
// without the page (Mac draws no webImage without a panel, :197).
TEST_F(AgentCaptureWindowTest, NoContentAreaGivesNoPage) {
  Start();
  TaskRuns("t1", 300);
  Begin(R"({"taskId":"t1","webPath":")" + WebPicture(4, 4, kPage) + "\"}");
  ASSERT_EQ(1u, browsers_.reads.size());
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  const PictureImage image = Picture(Answered());
  EXPECT_EQ(kGround, At(image, 300, 150));
}

// The answer is the file's path, in the 0700 directory, mode 0600.
TEST_F(AgentCaptureWindowTest, TheFileIsPrivate) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  Begin(R"({"taskId":"t1"})");
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  const AgentVerbResult result = Answered();
  ASSERT_TRUE(result.ok);
  const std::string path =
      result.fields_json.substr(9, result.fields_json.size() - 11);
  struct stat st = {};
  ASSERT_EQ(0, stat(path.c_str(), &st));
  EXPECT_EQ(0600u, st.st_mode & 07777);
  ASSERT_EQ(0, stat(browsers_.directory.c_str(), &st));
  EXPECT_EQ(0700u, st.st_mode & 07777);
}

// Without a directory to write into: capture_failed.
TEST_F(AgentCaptureWindowTest, NoDirectoryIsACaptureFailure) {
  Start();
  TaskRuns("t1", 300);
  ContentArea(240, 0, 400, 300);
  browsers_.directory = "";
  Begin(R"({"taskId":"t1"})");
  browsers_.Answer(Reading(640, 300, 1.0, std::nullopt));
  EXPECT_EQ("capture_failed", Answered().reason);
}

}  // namespace
}  // namespace phi_client
