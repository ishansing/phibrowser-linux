// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.readerArticle and
// agentSpace.readerDocument read a page of the caller's own task through the
// Reader extension (Mac AgentSpaceRouter+Reader.swift:30-224, below "R";
// ReaderExtensionBridge.swift:257-304, below "B").

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/agent_spaces_ui.h"
#include "client/agent_task_host.h"
#include "client/agent_verbs.h"
#include "client/client_delegate.h"
#include "client/http_client.h"
#include "client/profile_list.h"
#include "client/reader_channel.h"
#include "client/reader_document.h"
#include "client/reader_image_inliner.h"
#include "client/tab_state.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/incognito_space_fixture.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using incognito_space_test::IncognitoSpaceTest;
using phi_framework::WindowKind;

constexpr char kCapA[] = "capability-a";
constexpr char kCapB[] = "capability-b";

// The framework's part the agent tasks use: grants every request, knows the
// targets of `targets`, and keeps every article request for the test to
// complete when it likes (the Reader channel, client/reader_channel.h).
class ReadingBrowsers : public AgentBrowsers {
 public:
  struct Request {
    int64_t tab = 0;
    int64_t window = 0;
    std::string id;
    std::function<void(const ReaderExtraction&)> done;
  };

  uint64_t RequestAgentBrowser(const std::string&) override {
    return next_token++;
  }
  std::vector<ProfileInfo> Profiles() override {
    return {{"Default", "Your Phi", true}};
  }
  std::vector<std::string> DisallowedProfiles() override { return {}; }
  void CloseBrowser(int64_t) override {}
  int32_t TabOfTarget(const std::string& target_id) override {
    auto it = targets.find(target_id);
    return it == targets.end() ? -1 : it->second;
  }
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
  std::string RequestArticle(
      int64_t tab,
      int64_t window,
      std::function<void(const ReaderExtraction&)> done) override {
    if (answer_at_once) {
      done(*answer_at_once);
      return "";
    }
    const std::string id = "req-" + std::to_string(requests.size() + 1);
    requests.push_back({tab, window, id, std::move(done)});
    return id;
  }
  void AbandonArticle(const std::string& id) override {
    abandoned.push_back(id);
  }
  // The framework's extractions, kept for the test to answer
  // (AgentTaskHost::OnReaderArticleExtracted).
  struct Extraction {
    int64_t window = 0;
    std::string target;
    int request_id = 0;
  };
  bool StartReaderExtraction(int64_t window,
                             const std::string& target_id,
                             int request_id) override {
    extractions.push_back({window, target_id, request_id});
    if (answer_inside) {
      answer_inside(request_id);
    }
    return start_ok;
  }

  uint64_t next_token = 7000;
  std::map<std::string, int32_t> targets;
  std::vector<Request> requests;
  std::vector<std::string> abandoned;
  // When set, RequestArticle completes before it returns (as the channel
  // does for a tab without an id or a refused broadcast).
  std::optional<ReaderExtraction> answer_at_once;
  std::vector<Extraction> extractions;
  // StartReaderExtraction's answer, and what it does before it returns.
  bool start_ok = true;
  std::function<void(int request_id)> answer_inside;

  // The images' downloads, kept for the test to answer.
  struct Images final : ReaderImageFetcher {
    struct Fetching {
      uint64_t id = 0;
      std::string url;
      std::function<void(HttpResponse)> done;
    };
    uint64_t Fetch(const std::string& url,
                   std::function<void(HttpResponse)> done) override {
      fetches.push_back({next_id, url, std::move(done)});
      return next_id++;
    }
    void Cancel(uint64_t id) override { cancelled.push_back(id); }
    uint64_t next_id = 1;
    std::vector<Fetching> fetches;
    std::vector<uint64_t> cancelled;
  };
  ReaderImageFetcher* ImageFetcher() override { return &images; }
  Images images;
};

// The extension's article object (Mac WireArticle, B:226-240): every field
// it sends, the optional ones too.
constexpr char kFullArticle[] =
    R"({"sourceUrl":"http://127.0.0.1:8000/a.html","title":"Local Article",)"
    R"("byline":"A. Writer","siteName":"Local Site","lang":"en",)"
    R"("contentHtml":"<p>caf\u00e9 one</p>","rung":"readability",)"
    R"("coverage":0.5,"codeBlocks":["x = 1","y = 2"],"textLength":8,)"
    R"("extractedAt":"2026-12-04T00:00:00Z","dir":null})";

ReaderExtraction Article(const std::string& article_json,
                         const std::string& rule_host = "") {
  ReaderExtraction result;
  result.outcome = ReaderExtraction::Outcome::kArticle;
  result.article_json = article_json;
  result.rule_host = rule_host;
  return result;
}

ReaderExtraction Silence() {
  ReaderExtraction result;
  result.outcome = ReaderExtraction::Outcome::kSilent;
  return result;
}

ReaderExtraction Error(const std::string& word,
                       const std::string& extra_json = "{}") {
  ReaderExtraction result;
  result.outcome = ReaderExtraction::Outcome::kError;
  result.error = word;
  result.extra_json = extra_json;
  return result;
}

class AgentReaderTest : public IncognitoSpaceTest {
 protected:
  AgentReaderTest() {
    controller_.SetAgentBrowsers(&browsers_);
    controller_.SetClock([this] { return now_ms_; });
  }
  // browsers_ goes before the base's controller, whose destructor abandons
  // what is still out.
  ~AgentReaderTest() override { controller_.SetAgentBrowsers(nullptr); }

  static AgentPrincipal Principal(const char* capability) {
    AgentPrincipal principal;
    principal.protocol = 2;
    principal.capability_id = capability;
    principal.capabilities = kAgentSpaceCapability;
    return principal;
  }
  // Sends a verb as the channel runs it on the UI thread; its answers are
  // collected in `answers` (each request's own list).
  std::shared_ptr<std::vector<AgentVerbResult>> Send(
      const char* type,
      const std::string& payload,
      const char* capability = kCapA) {
    auto answers = std::make_shared<std::vector<AgentVerbResult>>();
    controller_.agent_tasks()->RunAgentVerb(
        Principal(capability), type, payload,
        [answers](const AgentVerbResult& result) {
          answers->push_back(result);
        });
    host_.RunTasks();
    return answers;
  }
  // A verb that must be answered at once, and its one answer.
  AgentVerbResult Run(const char* type,
                      const std::string& payload,
                      const char* capability = kCapA) {
    const auto answers = Send(type, payload, capability);
    EXPECT_EQ(1u, answers->size()) << type << " " << payload;
    return answers->empty() ? AgentVerbResult() : answers->front();
  }
  // A task `id` of `capability` whose Browser `window` came, with the tabs
  // window*10+1 (active) and window*10+2, the DevTools targets
  // "page-<tab>".
  void TaskRuns(const char* id,
                int64_t window,
                const char* capability = kCapA) {
    controller_.agent_tasks()->RunAgentVerb(
        Principal(capability), "agentSpace.create",
        std::string(R"({"taskId":")") + id + "\"}",
        [](const AgentVerbResult&) {});
    TabsSnapshot snapshot;
    for (int32_t n = 1; n <= 2; ++n) {
      TabItem tab;
      tab.id = static_cast<int32_t>(window * 10 + n);
      tab.active = n == 1;
      snapshot.items.push_back(tab);
      browsers_.targets["page-" + std::to_string(tab.id)] = tab.id;
    }
    tabs_.windows[window] = snapshot;
    framework_.Create({.window = window,
                       .token = browsers_.next_token - 1,
                       .kind = WindowKind::kAgent});
    host_.RunTasks();
  }

  // Runs the posted tasks, round by round (FakeShellHost::RunTasks runs one
  // round and ignores delays; the readings' clock looks at now_ms_).
  void Rounds(int rounds = 4) {
    for (int i = 0; i < rounds; ++i) {
      host_.RunTasks();
    }
  }
  // The framework answers extraction `index` with `json`, then the tasks
  // run that free its place.
  void Distil(size_t index, const std::string& json) {
    ASSERT_LT(index, browsers_.extractions.size());
    controller_.agent_tasks()->OnReaderArticleExtracted(
        browsers_.extractions[index].request_id, json);
    Rounds();
  }
  // The clock moves by `ms`, and the tasks run.
  void Later(int64_t ms) {
    now_ms_ += ms;
    Rounds();
  }

  ReadingBrowsers browsers_;
  int64_t now_ms_ = 10'000'000;
};

// The framework's article (OnReaderArticleExtracted, phi_framework_api.h:
// 607-613): htmlLength is its byte count (16; "caf\u00e9" is 5 bytes).
constexpr char kDistilled[] =
    R"({"ok":true,"title":"Distilled","sourceURL":)"
    R"("http://127.0.0.1:8000/a.html","contentHTML":"<p>caf\u00e9 two</p>",)"
    R"("htmlLength":16,"pageCount":1})";

// `text` as the JSON writer writes it inside a string ("<" as \u003C;
// JSON string escaping itself is checked by the writer's own tests).
std::string Escaped(const std::string& text) {
  std::string out;
  for (const char c : text) {
    if (c == '<') {
      out += "\\u003C";
    } else if (c == '"') {
      out += "\\\"";
    } else if (c == '\n') {
      out += "\\n";
    } else {
      out += c;
    }
  }
  return out;
}

// --- The request -------------------------------------------------------------

// R:154-159 finds the target among the tabs of the task's own window; B:263-271
// addresses the window that owns the tab. Nothing is answered before the
// extension is.
TEST_F(AgentReaderTest, AnOwnPageIsAskedForWithTheTasksWindow) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle",
                            R"({"taskId":"t1","targetId":"page-3002"})");
  ASSERT_EQ(1u, browsers_.requests.size());
  EXPECT_EQ(3002, browsers_.requests[0].tab);
  EXPECT_EQ(300, browsers_.requests[0].window);
  EXPECT_TRUE(answers->empty());
}

// --- The payload, the task and the target
// -------------------------------------

// R:31-34 (invalid() = invalid_payload, AgentSpaceRouter.swift:617): an object
// with a string taskId, else nothing is asked.
TEST_F(AgentReaderTest, APayloadWithoutATaskIdIsInvalid) {
  Start();
  TaskRuns("t1", 300);
  for (const char* type :
       {"agentSpace.readerArticle", "agentSpace.readerDocument"}) {
    for (const char* payload :
         {"", "[]", "{}", R"({"taskId":7})", R"({"targetId":"page-3001"})"}) {
      const AgentVerbResult result = Run(type, payload);
      EXPECT_FALSE(result.ok) << type << " " << payload;
      EXPECT_EQ(AgentErrorCode::kInvalidPayload, result.code)
          << type << " " << payload;
    }
  }
  EXPECT_TRUE(browsers_.requests.empty());
}

// R:40-43 (callerMayControl): another driver's task and an unknown one are
// the same unknown_task; R:139-144: so is a task whose window is not there
// yet.
TEST_F(AgentReaderTest, AnotherCapabilitysTaskOrOneWithoutABrowserIsUnknown) {
  Start();
  TaskRuns("t1", 300);
  controller_.agent_tasks()->RunAgentVerb(Principal(kCapA), "agentSpace.create",
                                          R"({"taskId":"t-waiting"})",
                                          [](const AgentVerbResult&) {});
  host_.RunTasks();
  for (const char* type :
       {"agentSpace.readerArticle", "agentSpace.readerDocument"}) {
    EXPECT_EQ(
        AgentErrorCode::kUnknownTask,
        Run(type, R"({"taskId":"t1","targetId":"page-3001"})", kCapB).code);
    EXPECT_EQ(AgentErrorCode::kUnknownTask,
              Run(type, R"({"taskId":"t-none"})").code);
    EXPECT_EQ(AgentErrorCode::kUnknownTask,
              Run(type, R"({"taskId":"t-waiting"})").code);
  }
  EXPECT_TRUE(browsers_.requests.empty());
}

// R:154-159: the target is looked for among the tabs of the task's OWN
// window. A page of the caller's other task, of another driver's task, of
// the user's Browser (window 100's tab 2), or no page at all answers
// unknown_target (R:197-203; a reason the closed table folds into
// invalid_payload, Windows phi_verb_registry.cc:70) and nothing is read:
// the framework would read any page of the process.
TEST_F(AgentReaderTest, OnlyAPageOfTheTasksOwnBrowserIsRead) {
  Start();
  TaskRuns("t1", 300);
  TaskRuns("t2", 400);
  TaskRuns("t-other", 500, kCapB);
  browsers_.targets["page-user"] = 2;
  for (const char* type :
       {"agentSpace.readerArticle", "agentSpace.readerDocument"}) {
    for (const char* target :
         {"page-4001", "page-5001", "page-user", "page-gone"}) {
      const AgentVerbResult result = Run(
          type, std::string(R"({"taskId":"t1","targetId":")") + target + "\"}");
      EXPECT_FALSE(result.ok) << type << " " << target;
      EXPECT_EQ(AgentErrorCode::kInvalidPayload, result.code) << target;
      EXPECT_EQ("unknown_target", result.reason) << target;
    }
  }
  EXPECT_TRUE(browsers_.requests.empty());
}

// R:146-151: without a targetId (or with "", or one that is not a string,
// R:35) the active tab of the task's window is read.
TEST_F(AgentReaderTest, WithoutATargetTheActiveTabIsRead) {
  Start();
  TaskRuns("t1", 300);
  for (const char* payload :
       {R"({"taskId":"t1"})", R"({"taskId":"t1","targetId":""})",
        R"({"taskId":"t1","targetId":5})"}) {
    Send("agentSpace.readerArticle", payload);
  }
  ASSERT_EQ(3u, browsers_.requests.size());
  for (const ReadingBrowsers::Request& request : browsers_.requests) {
    EXPECT_EQ(3001, request.tab);
    EXPECT_EQ(300, request.window);
  }
}

// R:40-41 touchKeepAlive: false: reading does not prolong the task's life.
TEST_F(AgentReaderTest, ReadingDoesNotKeepTheTaskAlive) {
  Start();
  TaskRuns("t1", 300);
  const auto remaining = [this] {
    const std::string listed = Run("agentSpace.list", "{}").fields_json;
    const size_t at = listed.find("\"keepAliveRemainingSeconds\":");
    EXPECT_NE(std::string::npos, at) << listed;
    return listed.substr(at, listed.find_first_of(",}", at) - at);
  };
  const std::string before = remaining();
  now_ms_ += 5000;
  const std::string later = remaining();
  ASSERT_NE(before, later);
  Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Article(kFullArticle));
  EXPECT_EQ(later, remaining());
}

// --- The answer --------------------------------------------------------------

// R:164-195: ok, title, sourceURL, rung, coverage, isComplete (true on the
// extension's path), htmlLength (the markup's character count, not its
// bytes: "caf\u00e9" is 4), codeBlockCount, byline, siteName, lang when the
// extension gave them, and contentHTML (includeHTML defaults to true, R:36).
// The extension's textLength, extractedAt and dir are not passed on.
TEST_F(AgentReaderTest, TheArticleAnswersMacsFields) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle",
                            R"({"taskId":"t1","targetId":"page-3001"})");
  ASSERT_EQ(1u, browsers_.requests.size());
  browsers_.requests[0].done(Article(kFullArticle));
  ASSERT_EQ(1u, answers->size());
  const AgentVerbResult& result = answers->front();
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(
      R"({"byline":"A. Writer","codeBlockCount":2,)"
      // The writer escapes "<" (base/json/string_escape.cc).
      "\"contentHTML\":\"\\u003Cp>caf\xC3\xA9 one\\u003C/p>\","
      R"("coverage":0.5,"htmlLength":15,"isComplete":true,"lang":"en",)"
      R"("rung":"readability","siteName":"Local Site",)"
      R"("sourceURL":"http://127.0.0.1:8000/a.html","title":"Local Article"})",
      result.fields_json);
}

// R:183-190: byline, siteName and lang only when the extension gave them
// (null is none, B:229-231); rule when the extension named the site rule it
// used (its ruleHost). Never pageCount: only Mac's accessibility path sets
// it.
TEST_F(AgentReaderTest, OptionalFieldsAppearOnlyWhenTheExtensionGaveThem) {
  Start();
  TaskRuns("t1", 300);
  const auto answers =
      Send("agentSpace.readerArticle",
           R"({"taskId":"t1","targetId":"page-3001","includeHTML":true})");
  browsers_.requests[0].done(
      Article(R"({"sourceUrl":"http://127.0.0.1:8000/b.html","title":"B",)"
              R"("byline":null,"contentHtml":"<p>b</p>","rung":"rule",)"
              R"("coverage":1,"codeBlocks":[]})",
              "docs.example"));
  ASSERT_EQ(1u, answers->size());
  ASSERT_TRUE(answers->front().ok);
  EXPECT_EQ(R"({"codeBlockCount":0,"contentHTML":"\u003Cp>b\u003C/p>",)"
            R"("coverage":1.0,"htmlLength":8,"isComplete":true,)"
            R"("rule":"docs.example","rung":"rule",)"
            R"("sourceURL":"http://127.0.0.1:8000/b.html","title":"B"})",
            answers->front().fields_json);
}

// R:191-193: includeHTML false leaves the markup out; its length stays.
TEST_F(AgentReaderTest, IncludeHtmlFalseLeavesTheMarkupOut) {
  Start();
  TaskRuns("t1", 300);
  const auto answers =
      Send("agentSpace.readerArticle",
           R"({"taskId":"t1","targetId":"page-3001","includeHTML":false})");
  browsers_.requests[0].done(Article(kFullArticle));
  ASSERT_EQ(1u, answers->size());
  ASSERT_TRUE(answers->front().ok);
  EXPECT_EQ(std::string::npos,
            answers->front().fields_json.find("contentHTML"));
  EXPECT_NE(std::string::npos,
            answers->front().fields_json.find("\"htmlLength\":15"));
}

// R:204-221 with B:289-304: the extension's word is the answer's, whatever
// it is (no second try). The closed table has none of them: internal
// with the word as the reason (Windows PhiErrorCodeForReason,
// phi_verb_registry.cc:174-190), which the skill reads as `error`
// (cdp.mjs:749-754).
TEST_F(AgentReaderTest, AnExtensionErrorKeepsItsWord) {
  Start();
  TaskRuns("t1", 300);
  for (const char* word :
       {"no_article_detected", "no_target", "source_not_supported",
        "reply_undeliverable", "extraction_failed"}) {
    browsers_.requests.clear();
    const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
    ASSERT_EQ(1u, browsers_.requests.size());
    browsers_.requests[0].done(Error(word, R"({"stray":1})"));
    ASSERT_EQ(1u, answers->size()) << word;
    EXPECT_FALSE(answers->front().ok);
    EXPECT_EQ(AgentErrorCode::kInternal, answers->front().code) << word;
    EXPECT_EQ(word, answers->front().reason);
    // Mac's ExtractResult decodes no other field (B:216-224).
    EXPECT_EQ("{}", answers->front().fields_json) << word;
  }
}

// R:206-212: below_coverage_floor carries the best rung's coverage, 0 when
// the extension sent none (B:292-294).
TEST_F(AgentReaderTest, BelowCoverageFloorCarriesBestCoverage) {
  Start();
  TaskRuns("t1", 300);
  const auto with = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(
      Error("below_coverage_floor", R"({"bestCoverage":0.08})"));
  ASSERT_EQ(1u, with->size());
  EXPECT_EQ("below_coverage_floor", with->front().reason);
  EXPECT_EQ(R"({"bestCoverage":0.08})", with->front().fields_json);

  const auto without = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[1].done(Error("below_coverage_floor"));
  ASSERT_EQ(1u, without->size());
  EXPECT_EQ(R"({"bestCoverage":0.0})", without->front().fields_json);
}

// The channel's own unknown_target (a tab with no id, Mac R:197-203) is the
// one the target check answers.
TEST_F(AgentReaderTest, ATabWithoutAnIdIsAnUnknownTarget) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Error("unknown_target"));
  ASSERT_EQ(1u, answers->size());
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, answers->front().code);
  EXPECT_EQ("unknown_target", answers->front().reason);
}

// Silence (no answer within the channel's limit, or a refused
// broadcast) is the one outcome that falls back: the same page is handed to
// the framework's Distiller (StartReaderExtraction with the task's window
// and the target; none: its active tab, as Windows asks,
// phi_verbs_lifecycle.cc:777-783). Nothing is answered before it answers.
TEST_F(AgentReaderTest, SilenceAsksTheDistillerForTheSamePage) {
  Start();
  TaskRuns("t1", 300);
  for (const char* type :
       {"agentSpace.readerArticle", "agentSpace.readerDocument"}) {
    browsers_.requests.clear();
    browsers_.extractions.clear();
    const auto with_target =
        Send(type, R"({"taskId":"t1","targetId":"page-3002"})");
    const auto without = Send(type, R"({"taskId":"t1"})");
    ASSERT_EQ(2u, browsers_.requests.size());
    browsers_.requests[0].done(Silence());
    Rounds();
    ASSERT_EQ(1u, browsers_.extractions.size()) << type;
    EXPECT_EQ(300, browsers_.extractions[0].window);
    EXPECT_EQ("page-3002", browsers_.extractions[0].target);
    Distil(0, kDistilled);
    browsers_.requests[1].done(Silence());
    Rounds();
    ASSERT_EQ(2u, browsers_.extractions.size()) << type;
    EXPECT_EQ(300, browsers_.extractions[1].window);
    EXPECT_EQ("", browsers_.extractions[1].target);
    EXPECT_TRUE(without->empty());
    Distil(1, kDistilled);
    EXPECT_EQ(1u, with_target->size());
    EXPECT_EQ(1u, without->size());
  }
}

// An article the answer cannot be made of (the channel checks its shape, so
// this is a guard) is Mac's default word, extraction_failed (R:219-220).
TEST_F(AgentReaderTest, AnUnreadableArticleIsExtractionFailed) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Article(R"({"title":"no body"})"));
  ASSERT_EQ(1u, answers->size());
  EXPECT_EQ(AgentErrorCode::kInternal, answers->front().code);
  EXPECT_EQ("extraction_failed", answers->front().reason);
}

// R:111-120: readerDocument answers ok, title, sourceURL, rung, isComplete,
// suggestedFileName (E:82-84) and the document (Mac's builder:
// reader_document_unittest.cc; with inlineImages false its images keep
// their origin URLs); nothing of readerArticle's other
// fields.
TEST_F(AgentReaderTest, TheDocumentAnswersMacsFields) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument",
                            R"({"taskId":"t1","targetId":"page-3002",)"
                            R"("inlineImages":false,"includeHTML":false})");
  ASSERT_EQ(1u, browsers_.requests.size());
  EXPECT_EQ(3002, browsers_.requests[0].tab);
  browsers_.requests[0].done(Article(
      R"({"sourceUrl":"http://127.0.0.1:8000/d.html","title":"A/B: <C>",)"
      R"("siteName":"Site","contentHtml":"<p>d</p><img src=\"http://)"
      R"(127.0.0.1:8000/i.png\">","rung":"structural","coverage":0.3,)"
      R"("codeBlocks":[]})",
      "rule.example"));
  ASSERT_EQ(1u, answers->size());
  ASSERT_TRUE(answers->front().ok);
  ReaderDocumentArticle article;
  article.title = "A/B: <C>";
  article.site_name = "Site";
  article.content_html = "<p>d</p><img src=\"http://127.0.0.1:8000/i.png\">";
  // The document as the writer escapes it ("<" as \u003C; JSON string
  // escaping is checked by the writer's own tests).
  std::string document;
  for (const char c : ReaderArticleDocument(article)) {
    if (c == '<') {
      document += "\\u003C";
    } else if (c == '"') {
      document += "\\\"";
    } else if (c == '\n') {
      document += "\\n";
    } else {
      document += c;
    }
  }
  EXPECT_EQ(R"({"document":")" + document +
                R"(","isComplete":true,"rung":"structural",)"
                R"("sourceURL":"http://127.0.0.1:8000/d.html",)"
                R"("suggestedFileName":"A B C.html","title":"A/B: \u003CC>"})",
            answers->front().fields_json);
}

// --- Every request is answered exactly once
// ------------------------------------

// The channel completes a tab without an id or a refused broadcast before
// RequestArticle returns: one answer, and nothing left to abandon.
TEST_F(AgentReaderTest, AnAnswerGivenAtOnceIsGivenOnce) {
  Start();
  TaskRuns("t1", 300);
  browsers_.answer_at_once = Error("unknown_target");
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  Rounds();
  ASSERT_EQ(1u, answers->size());
  EXPECT_EQ("unknown_target", answers->front().reason);
  EXPECT_TRUE(browsers_.extractions.empty());
}

// A refused broadcast is silence at once (reader_channel.h): it falls back,
// and is still answered once.
TEST_F(AgentReaderTest, SilenceAtOnceFallsBackAndIsAnsweredOnce) {
  Start();
  TaskRuns("t1", 300);
  browsers_.answer_at_once = Silence();
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  Rounds();
  ASSERT_EQ(1u, browsers_.extractions.size());
  Distil(0, kDistilled);
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(answers->front().ok);
}

// Mac's reading goes on when the task ends or its Space closes: the Task
// that answers is not cancelled (R:45-63), the extension answers (a closed
// tab: no_target) or its limit does. One answer each, never
// a second one.
TEST_F(AgentReaderTest, TheAnswerStillComesAfterTheTaskEnded) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  EXPECT_TRUE(Run("agentSpace.complete", R"({"taskId":"t1"})").ok);
  EXPECT_TRUE(answers->empty());
  ASSERT_EQ(1u, browsers_.requests.size());
  browsers_.requests[0].done(Article(kFullArticle));
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(answers->front().ok);
  EXPECT_TRUE(browsers_.abandoned.empty());
}

TEST_F(AgentReaderTest, TheAnswerStillComesAfterTheBrowserClosed) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_TRUE(answers->empty());
  ASSERT_EQ(1u, browsers_.requests.size());
  browsers_.requests[0].done(Error("no_target"));
  ASSERT_EQ(1u, answers->size());
  EXPECT_EQ("no_target", answers->front().reason);
  EXPECT_TRUE(browsers_.abandoned.empty());
}

// Control changing hands while the extension works (the agent hands the
// task to the user and takes it over again) does not touch the reading
// (R:45-63: nothing of the reading watches who holds control).
TEST_F(AgentReaderTest, TheAnswerStillComesAfterAHandoffAndTakeover) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  const auto handoff =
      Send("agentSpace.handoff", R"({"taskId":"t1","message":"look"})");
  const auto takeover = Send("agentSpace.takeover", R"({"taskId":"t1"})");
  ASSERT_EQ(1u, handoff->size());
  EXPECT_TRUE(handoff->front().ok) << handoff->front().reason;
  ASSERT_EQ(1u, takeover->size());
  EXPECT_TRUE(takeover->front().ok) << takeover->front().reason;
  EXPECT_TRUE(answers->empty());
  ASSERT_EQ(1u, browsers_.requests.size());
  browsers_.requests[0].done(Article(kFullArticle));
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(answers->front().ok);
  EXPECT_TRUE(browsers_.abandoned.empty());
}

// The target navigates or closes while the extension works: Linux keeps
// nothing per target, so whatever the extension answers (the new page's
// article, or no_target for a closed tab) is the one answer.
TEST_F(AgentReaderTest, TheAnswerStillComesAfterTheTargetClosedOrNavigated) {
  Start();
  TaskRuns("t1", 300);
  const auto closed = Send("agentSpace.readerArticle",
                           R"({"taskId":"t1","targetId":"page-3002"})");
  const auto navigated = Send("agentSpace.readerArticle",
                              R"({"taskId":"t1","targetId":"page-3001"})");
  tabs_.windows[300].items.pop_back();
  browsers_.targets.erase("page-3002");
  ASSERT_EQ(2u, browsers_.requests.size());
  browsers_.requests[0].done(Error("no_target"));
  browsers_.requests[1].done(Article(kFullArticle));
  ASSERT_EQ(1u, closed->size());
  EXPECT_EQ("no_target", closed->front().reason);
  ASSERT_EQ(1u, navigated->size());
  EXPECT_TRUE(navigated->front().ok);
}

// B:262, :278-288: every extraction has its own request id and its own
// wait, so two readings of one page are two requests, each answered with
// its own result, in whatever order they come.
TEST_F(AgentReaderTest, TwoRequestsForOneTargetAreAnsweredEach) {
  Start();
  TaskRuns("t1", 300);
  const auto first = Send("agentSpace.readerArticle",
                          R"({"taskId":"t1","targetId":"page-3001"})");
  const auto second = Send("agentSpace.readerArticle",
                           R"({"taskId":"t1","targetId":"page-3001"})");
  ASSERT_EQ(2u, browsers_.requests.size());
  EXPECT_NE(browsers_.requests[0].id, browsers_.requests[1].id);
  browsers_.requests[1].done(Error("no_article_detected"));
  EXPECT_TRUE(first->empty());
  ASSERT_EQ(1u, second->size());
  browsers_.requests[0].done(Article(kFullArticle));
  ASSERT_EQ(1u, first->size());
  EXPECT_TRUE(first->front().ok);
  EXPECT_EQ("no_article_detected", second->front().reason);
}

// --- The Distiller when the extension is silent ---------------------------

// Windows phi_surface_coordinator.cc:180-219 (where Mac has no
// Distiller path): title, sourceURL, rung "distiller", isComplete, the
// framework's pageCount, htmlLength in characters as Mac counts (15; the
// framework's 16 is bytes) and contentHTML; nothing the Distiller does not
// know (coverage, codeBlockCount, byline, siteName, lang, rule).
TEST_F(AgentReaderTest, TheDistillersArticleAnswersItsOwnFields) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  const auto bare = Send("agentSpace.readerArticle",
                         R"({"taskId":"t1","includeHTML":false})");
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  Rounds();
  Distil(0, kDistilled);
  Distil(1, R"({"ok":true,"title":"P","sourceURL":"http://127.0.0.1:8000/p",)"
            R"("contentHTML":"<p>p</p>","htmlLength":8,"pageCount":3})");
  ASSERT_EQ(1u, answers->size());
  ASSERT_TRUE(answers->front().ok) << answers->front().reason;
  EXPECT_EQ(
      "{\"contentHTML\":\"\\u003Cp>caf\xC3\xA9 two\\u003C/p>\","
      R"("htmlLength":15,"isComplete":true,"pageCount":1,)"
      R"("rung":"distiller","sourceURL":"http://127.0.0.1:8000/a.html",)"
      R"("title":"Distilled"})",
      answers->front().fields_json);
  ASSERT_EQ(1u, bare->size());
  ASSERT_TRUE(bare->front().ok);
  EXPECT_EQ(R"({"htmlLength":8,"isComplete":true,"pageCount":3,)"
            R"("rung":"distiller","sourceURL":"http://127.0.0.1:8000/p",)"
            R"("title":"P"})",
            bare->front().fields_json);
}

// The framework's OnReaderArticleExtracted reaches the reading through the
// client's delegate (phi_framework_api.h:607-613); a null text is the
// framework's "no article", and without a shell the call is harmless.
TEST_F(AgentReaderTest,
       TheFrameworksCallbackReachesTheReadingsThroughTheDelegate) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  const auto other = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  Rounds();
  ClientDelegate delegate;
  delegate.SetShell(&controller_);
  ASSERT_EQ(1u, browsers_.extractions.size());
  delegate.OnReaderArticleExtracted(browsers_.extractions[0].request_id,
                                    kDistilled);
  Rounds();
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(answers->front().ok) << answers->front().reason;
  ASSERT_EQ(2u, browsers_.extractions.size());
  delegate.OnReaderArticleExtracted(browsers_.extractions[1].request_id,
                                    nullptr);
  Rounds();
  ASSERT_EQ(1u, other->size());
  EXPECT_FALSE(other->front().ok);
  EXPECT_EQ("no_article_detected", other->front().reason);
  ClientDelegate without_shell;
  without_shell.OnReaderArticleExtracted(1, kDistilled);
}

// readerDocument from the Distiller: Mac's fields (R:111-120) with rung
// "distiller", and the document the reader's builder makes of the title and the
// Distiller's markup (no byline, site or language: it gives none).
TEST_F(AgentReaderTest, TheDistillersDocumentAnswersMacsFields) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  Rounds();
  Distil(0, kDistilled);
  ASSERT_EQ(1u, answers->size());
  ASSERT_TRUE(answers->front().ok) << answers->front().reason;
  ReaderDocumentArticle article;
  article.title = "Distilled";
  article.content_html = "<p>caf\xC3\xA9 two</p>";
  EXPECT_EQ(R"({"document":")" + Escaped(ReaderArticleDocument(article)) +
                R"(","isComplete":true,"rung":"distiller",)"
                R"("sourceURL":"http://127.0.0.1:8000/a.html",)"
                R"("suggestedFileName":"Distilled.html","title":"Distilled"})",
            answers->front().fields_json);
}

// The Distiller's {"ok":false,"error":...} keeps its word, in the form the
// extension's words have (internal with the word as the reason); an answer
// without a word, or one that is no JSON object, is no_article_detected as
// Windows reads it (phi_surface_coordinator.cc:176-180).
TEST_F(AgentReaderTest, TheDistillersWordIsTheAnswer) {
  Start();
  TaskRuns("t1", 300);
  const std::vector<std::pair<std::string, std::string>> cases = {
      {R"({"ok":false,"error":"no_article_detected"})", "no_article_detected"},
      {R"({"ok":false,"error":"other_word"})", "other_word"},
      {R"({"ok":false})", "no_article_detected"},
      {"not json", "no_article_detected"},
      {"[]", "no_article_detected"},
  };
  for (const auto& [json, word] : cases) {
    browsers_.requests.clear();
    browsers_.extractions.clear();
    const auto answers =
        Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
    browsers_.requests[0].done(Silence());
    Rounds();
    Distil(0, json);
    ASSERT_EQ(1u, answers->size()) << json;
    EXPECT_FALSE(answers->front().ok);
    EXPECT_EQ(AgentErrorCode::kInternal, answers->front().code) << json;
    EXPECT_EQ(word, answers->front().reason) << json;
  }
}

// StartReaderExtraction false (the framework found no such tab): Windows'
// unknown_target (phi_verbs_lifecycle.cc:780-782), the form of the target
// check (invalid_payload).
TEST_F(AgentReaderTest, ATabTheFrameworkDoesNotFindIsAnUnknownTarget) {
  Start();
  TaskRuns("t1", 300);
  browsers_.start_ok = false;
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  Rounds();
  ASSERT_EQ(1u, browsers_.extractions.size());
  ASSERT_EQ(1u, answers->size());
  EXPECT_EQ(AgentErrorCode::kInvalidPayload, answers->front().code);
  EXPECT_EQ("unknown_target", answers->front().reason);
}

// The framework reads the active tab when the target is gone
// (phi_framework_impl.cc:2911-2916): so when the reading's turn comes the
// page is looked for again. A target closed, the active tab changed (no
// targetId given), or the Browser gone: unknown_target, nothing is read.
TEST_F(AgentReaderTest, APageGoneBeforeItsTurnIsNotReadInItsPlace) {
  Start();
  TaskRuns("t1", 300);
  const auto closed = Send("agentSpace.readerArticle",
                           R"({"taskId":"t1","targetId":"page-3002"})");
  const auto active = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  tabs_.windows[300].items.pop_back();  // page-3002 closes.
  tabs_.windows[300].items[0].active = false;
  TabItem other;
  other.id = 3009;
  other.active = true;
  tabs_.windows[300].items.push_back(other);
  Rounds(8);
  EXPECT_TRUE(browsers_.extractions.empty());
  ASSERT_EQ(1u, closed->size());
  EXPECT_EQ("unknown_target", closed->front().reason);
  ASSERT_EQ(1u, active->size());
  EXPECT_EQ("unknown_target", active->front().reason);

  const auto gone = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[2].done(Silence());
  tabs_.windows.erase(300);
  Rounds();
  EXPECT_TRUE(browsers_.extractions.empty());
  ASSERT_EQ(1u, gone->size());
  EXPECT_EQ("unknown_target", gone->front().reason);
}

// One extraction under way in the whole client (two tasks of two
// drivers here); the next starts only after the framework answered and two
// tasks have run (distiller_queue.h).
TEST_F(AgentReaderTest, OneExtractionAtATimeForEveryTask) {
  Start();
  TaskRuns("t1", 300);
  TaskRuns("t2", 400, kCapB);
  const auto first = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  const auto second =
      Send("agentSpace.readerArticle", R"({"taskId":"t2"})", kCapB);
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  Rounds(8);
  ASSERT_EQ(1u, browsers_.extractions.size());
  EXPECT_EQ(300, browsers_.extractions[0].window);
  controller_.agent_tasks()->OnReaderArticleExtracted(
      browsers_.extractions[0].request_id, kDistilled);
  EXPECT_EQ(1u, first->size());
  host_.RunTasks();
  EXPECT_EQ(1u, browsers_.extractions.size());  // Before the deletion.
  host_.RunTasks();
  ASSERT_EQ(2u, browsers_.extractions.size());
  EXPECT_EQ(400, browsers_.extractions[1].window);
  EXPECT_NE(browsers_.extractions[0].request_id,
            browsers_.extractions[1].request_id);
  Distil(1, R"({"ok":false,"error":"no_article_detected"})");
  ASSERT_EQ(1u, second->size());
  EXPECT_EQ("no_article_detected", second->front().reason);
}

// Two readings of one target (they could get each other's
// article at once): two extractions one after the other, each its own
// answer.
TEST_F(AgentReaderTest, TwoFallbacksForOneTargetAreTwoExtractions) {
  Start();
  TaskRuns("t1", 300);
  const auto first = Send("agentSpace.readerArticle",
                          R"({"taskId":"t1","targetId":"page-3001"})");
  const auto second = Send("agentSpace.readerArticle",
                           R"({"taskId":"t1","targetId":"page-3001"})");
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  Rounds();
  ASSERT_EQ(1u, browsers_.extractions.size());
  Distil(0, kDistilled);
  ASSERT_EQ(2u, browsers_.extractions.size());
  Distil(1, R"({"ok":false,"error":"no_article_detected"})");
  ASSERT_EQ(1u, first->size());
  EXPECT_TRUE(first->front().ok);
  ASSERT_EQ(1u, second->size());
  EXPECT_EQ("no_article_detected", second->front().reason);
}

// 10 s for the extraction from its own start: timeout (Windows' word,
// phi_control_dispatcher.cc:585-610), and the next waits until the
// framework has answered; the late article goes nowhere.
TEST_F(AgentReaderTest, AnExtractionOverItsLimitIsATimeoutAndKeepsThePlace) {
  Start();
  TaskRuns("t1", 300);
  const auto first = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  const auto second = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  Rounds();
  ASSERT_EQ(1u, browsers_.extractions.size());
  Later(9'999);
  EXPECT_TRUE(first->empty());
  Later(1);
  ASSERT_EQ(1u, first->size());
  EXPECT_EQ(AgentErrorCode::kTimeout, first->front().code);
  EXPECT_EQ(1u, browsers_.extractions.size());
  Distil(0, kDistilled);  // Late.
  EXPECT_EQ(1u, first->size());
  ASSERT_EQ(2u, browsers_.extractions.size());
  Distil(1, kDistilled);
  ASSERT_EQ(1u, second->size());
  EXPECT_TRUE(second->front().ok);
}

// 40 s for the whole reading from its arrival, wherever it is: with
// the extension (its request abandoned), waiting for its turn (it leaves the
// queue and never starts), or under way (the place stays taken). Timeout,
// once.
TEST_F(AgentReaderTest, TheWholeReadingIsATimeoutAfterFortySeconds) {
  Start();
  TaskRuns("t1", 300);
  const auto extension = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  Later(40'000);
  ASSERT_EQ(1u, extension->size());
  EXPECT_EQ(AgentErrorCode::kTimeout, extension->front().code);
  EXPECT_EQ(std::vector<std::string>{"req-1"}, browsers_.abandoned);

  const auto under_way = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  Later(30'000);
  const auto waiting = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[1].done(Silence());  // After 30 s.
  Rounds();
  ASSERT_EQ(1u, browsers_.extractions.size());
  Later(5'000);
  browsers_.requests[2].done(Silence());
  Rounds();
  Later(5'000);  // under_way: 40 s since it came, 5 s under way.
  ASSERT_EQ(1u, under_way->size());
  EXPECT_EQ(AgentErrorCode::kTimeout, under_way->front().code);
  EXPECT_TRUE(waiting->empty());
  Later(30'000);  // waiting: 40 s since it came, never started.
  ASSERT_EQ(1u, waiting->size());
  EXPECT_EQ(AgentErrorCode::kTimeout, waiting->front().code);
  Distil(0, kDistilled);
  Rounds(8);
  EXPECT_EQ(1u, browsers_.extractions.size());
  EXPECT_EQ(1u, under_way->size());
  EXPECT_EQ(1u, waiting->size());
  EXPECT_EQ(1u, extension->size());
  browsers_.requests[0].done(Article(kFullArticle));  // Abandoned: ignored.
  EXPECT_EQ(1u, extension->size());
}

// A callback the client did not ask for (an unknown or repeated id) answers
// nothing; nothing else in the client starts extractions.
TEST_F(AgentReaderTest, AnUnknownExtractionIdAnswersNothing) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  Rounds();
  const int id = browsers_.extractions[0].request_id;
  controller_.agent_tasks()->OnReaderArticleExtracted(id + 1, kDistilled);
  controller_.agent_tasks()->OnReaderArticleExtracted(0, kDistilled);
  EXPECT_TRUE(answers->empty());
  Distil(0, kDistilled);
  Distil(0, kDistilled);
  EXPECT_EQ(1u, answers->size());
}

// The framework answers before StartReaderExtraction returns (a page it
// cannot distil): one answer.
TEST_F(AgentReaderTest, ADistillerAnswerGivenAtOnceIsGivenOnce) {
  Start();
  TaskRuns("t1", 300);
  browsers_.answer_inside = [this](int request_id) {
    controller_.agent_tasks()->OnReaderArticleExtracted(
        request_id, R"({"ok":false,"error":"no_article_detected"})");
  };
  const auto answers = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  Rounds();
  ASSERT_EQ(1u, answers->size());
  EXPECT_EQ("no_article_detected", answers->front().reason);
}

// The rule for the new states: the task ending, control changing
// hands, the target navigating while the reading waits for its turn or is
// under way do not cancel it; the one answer is what the framework says
// (a page gone under the extraction: no_article_detected,
// phi_framework_impl.cc PrimaryPageChanged / WebContentsDestroyed).
TEST_F(AgentReaderTest, TheDistillersAnswerStillComesAfterTheTaskChanged) {
  Start();
  TaskRuns("t1", 300);
  const auto under_way = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  const auto waiting = Send("agentSpace.readerArticle",
                            R"({"taskId":"t1","targetId":"page-3002"})");
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  Rounds();
  ASSERT_EQ(1u, browsers_.extractions.size());
  EXPECT_TRUE(Send("agentSpace.handoff", R"({"taskId":"t1","message":"look"})")
                  ->front()
                  .ok);
  EXPECT_TRUE(Send("agentSpace.takeover", R"({"taskId":"t1"})")->front().ok);
  EXPECT_TRUE(Run("agentSpace.complete", R"({"taskId":"t1"})").ok);
  EXPECT_TRUE(under_way->empty());
  EXPECT_TRUE(waiting->empty());
  // The Browser is still there in this fake; the page stays a tab of it.
  Distil(0, R"({"ok":false,"error":"no_article_detected"})");
  ASSERT_EQ(1u, under_way->size());
  EXPECT_EQ("no_article_detected", under_way->front().reason);
  ASSERT_EQ(2u, browsers_.extractions.size());
  EXPECT_EQ("page-3002", browsers_.extractions[1].target);
  Distil(1, kDistilled);
  ASSERT_EQ(1u, waiting->size());
  EXPECT_TRUE(waiting->front().ok);
}

// --- The document's images -----------------------------------------------

// An article with two images on this machine and one relative image.
constexpr char kImageArticle[] =
    R"({"sourceUrl":"http://127.0.0.1:8000/d.html","title":"Pictures",)"
    R"("contentHtml":"<img src=\"http://127.0.0.1:8000/1.png\">)"
    R"(<img src=\"http://127.0.0.1:8000/2.png\"><img src=\"/r.png\">",)"
    R"("rung":"readability","coverage":0.5,"codeBlocks":[]})";

HttpResponse Png(const std::string& body) {
  HttpResponse response;
  response.transport_ok = true;
  response.status = 200;
  response.body = body;
  response.content_type = "image/png";
  return response;
}

// The document in an answer's fields, as the writer escapes it.
bool DocumentHas(const AgentVerbResult& result, const std::string& text) {
  return result.fields_json.find(Escaped(text)) != std::string::npos;
}

// Mac R:88, :106-110 (ReaderExportService.swift:76-77): inlineImages
// defaults to true; the document is answered once its images are in.
TEST_F(AgentReaderTest, TheDocumentsImagesArePutInBeforeItIsAnswered) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Article(kImageArticle));
  Rounds();
  EXPECT_TRUE(answers->empty());
  auto& fetches = browsers_.images.fetches;
  ASSERT_EQ(1u, fetches.size());
  EXPECT_EQ("http://127.0.0.1:8000/1.png", fetches[0].url);
  fetches[0].done(Png("abc"));
  ASSERT_EQ(2u, fetches.size());
  fetches[1].done(Png("ab"));
  ASSERT_EQ(1u, answers->size());
  ASSERT_TRUE(answers->front().ok);
  EXPECT_TRUE(DocumentHas(answers->front(),
                          R"(<img src="data:image/png;base64,YWJj">)"
                          R"(<img src="data:image/png;base64,YWI=">)"
                          R"(<img src="/r.png">)"));
  EXPECT_NE(std::string::npos, answers->front().fields_json.find(
                                   R"("suggestedFileName":"Pictures.html")"));
}

// R:88: false leaves the images as origin URLs, answered at once as before;
// a value that is not a bool is true; readerArticle never fetches.
TEST_F(AgentReaderTest, InlineImagesFalseKeepsTheAddresses) {
  Start();
  TaskRuns("t1", 300);
  const auto off = Send("agentSpace.readerDocument",
                        R"({"taskId":"t1","inlineImages":false})");
  browsers_.requests[0].done(Article(kImageArticle));
  ASSERT_EQ(1u, off->size());
  EXPECT_TRUE(
      DocumentHas(off->front(), R"(<img src="http://127.0.0.1:8000/1.png">)"));
  const auto article = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  browsers_.requests[1].done(Article(kImageArticle));
  ASSERT_EQ(1u, article->size());
  EXPECT_TRUE(browsers_.images.fetches.empty());
  const auto odd = Send("agentSpace.readerDocument",
                        R"({"taskId":"t1","inlineImages":"no"})");
  browsers_.requests[2].done(Article(kImageArticle));
  EXPECT_TRUE(odd->empty());
  EXPECT_EQ(1u, browsers_.images.fetches.size());
}

// The whole answer within 110 s of its arrival (the extension's wait
// counts): at 109999 ms nothing is answered, at 110000 ms the image under
// way is cancelled, what is in stays and the rest keeps its address; the
// late answer changes nothing.
TEST_F(AgentReaderTest, TheDocumentIsAnsweredAt110SecondsWithWhatItHas) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  Later(41'000);  // Past readerArticle's 40 s: the document still waits.
  EXPECT_TRUE(answers->empty());
  Later(59'000);
  browsers_.requests[0].done(Article(kImageArticle));  // At 100 s.
  Rounds();
  auto& fetches = browsers_.images.fetches;
  ASSERT_EQ(1u, fetches.size());
  Later(9'000);
  fetches[0].done(Png("abc"));  // At 109 s, in time.
  ASSERT_EQ(2u, fetches.size());
  Later(999);
  EXPECT_TRUE(answers->empty());
  Later(1);
  ASSERT_EQ(1u, answers->size());
  ASSERT_TRUE(answers->front().ok);
  EXPECT_TRUE(DocumentHas(answers->front(),
                          R"(<img src="data:image/png;base64,YWJj">)"
                          R"(<img src="http://127.0.0.1:8000/2.png">)"));
  EXPECT_EQ(std::vector<uint64_t>{2}, browsers_.images.cancelled);
  fetches[1].done(Png("late"));
  Rounds();
  EXPECT_EQ(1u, answers->size());
}

// The task's Browser closes during the downloads (the task ended): they are
// cancelled and the document is answered with what it has.
TEST_F(AgentReaderTest, TheBrowserClosingStopsTheDownloads) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Article(kImageArticle));
  ASSERT_EQ(1u, browsers_.images.fetches.size());
  controller_.OnBrowserWindowClosing(300);
  host_.RunTasks();
  EXPECT_EQ(std::vector<uint64_t>{1}, browsers_.images.cancelled);
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(DocumentHas(answers->front(),
                          R"(<img src="http://127.0.0.1:8000/1.png">)"));
  browsers_.images.fetches[0].done(Png("late"));
  EXPECT_EQ(1u, answers->size());
  EXPECT_EQ(1u, browsers_.images.fetches.size());
}

// The page that was read closes: nothing more is fetched.
TEST_F(AgentReaderTest, ThePageClosingFetchesNothingMore) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Article(kImageArticle));
  ASSERT_EQ(1u, browsers_.images.fetches.size());
  tabs_.windows[300].items.erase(tabs_.windows[300].items.begin());  // 3001.
  browsers_.images.fetches[0].done(Png("abc"));
  EXPECT_EQ(1u, browsers_.images.fetches.size());
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(DocumentHas(answers->front(),
                          R"(<img src="data:image/png;base64,YWJj">)"
                          R"(<img src="http://127.0.0.1:8000/2.png">)"));
}

// Two documents at once: each its own clock (and its own budget, the
// inliner's own: reader_image_inliner_unittest.cc).
TEST_F(AgentReaderTest, TwoDocumentsEachHaveTheirOwnLimit) {
  Start();
  TaskRuns("t1", 300);
  const auto first = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  Later(5'000);
  const auto second = Send("agentSpace.readerDocument",
                           R"({"taskId":"t1","targetId":"page-3002"})");
  Later(100'000);  // 105 s for the first, 100 s for the second.
  browsers_.requests[0].done(Article(kImageArticle));
  browsers_.requests[1].done(Article(kImageArticle));
  Rounds();
  ASSERT_EQ(2u, browsers_.images.fetches.size());
  Later(5'000);  // The first's 110 s.
  ASSERT_EQ(1u, first->size());
  EXPECT_TRUE(second->empty());
  EXPECT_EQ(std::vector<uint64_t>{1}, browsers_.images.cancelled);
  browsers_.images.fetches[1].done(Png("abc"));  // The second's, in time.
  ASSERT_EQ(3u, browsers_.images.fetches.size());
  browsers_.images.fetches[2].done(Png("abc"));
  ASSERT_EQ(1u, second->size());
  EXPECT_TRUE(DocumentHas(second->front(),
                          R"(<img src="data:image/png;base64,YWJj">)"
                          R"(<img src="data:image/png;base64,YWJj">)"));
}

// The Distiller's document gets its images too.
TEST_F(AgentReaderTest, TheDistillersDocumentGetsItsImages) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  Rounds();
  Distil(0, R"({"ok":true,"title":"D","sourceURL":"http://127.0.0.1:8000/a",)"
            R"("contentHTML":"<img src=\"http://127.0.0.1:8000/1.png\">"})");
  ASSERT_EQ(1u, browsers_.images.fetches.size());
  browsers_.images.fetches[0].done(Png("abc"));
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(DocumentHas(answers->front(),
                          R"(<img src="data:image/png;base64,YWJj">)"));
  EXPECT_NE(std::string::npos,
            answers->front().fields_json.find(R"("rung":"distiller")"));
}

// A document that spent most of its 110 s waiting (the extension's silence,
// the Distiller's queue behind another reading) has only the rest for its
// images.
TEST_F(AgentReaderTest, TimeInTheDistillersQueueCountsAgainstTheImages) {
  Start();
  TaskRuns("t1", 300);
  const auto ahead = Send("agentSpace.readerArticle", R"({"taskId":"t1"})");
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Silence());
  browsers_.requests[1].done(Silence());
  Rounds();
  ASSERT_EQ(1u, browsers_.extractions.size());  // The document waits.
  // The first is over its limits long before the framework answers it; the
  // place stays taken until then (distiller_queue.h), at 100 s.
  Later(100'000);
  EXPECT_TRUE(answers->empty());
  Distil(0, kDistilled);
  ASSERT_EQ(2u, browsers_.extractions.size());
  Later(5'000);  // The document's extraction answers at 105 s.
  Distil(1, R"({"ok":true,"title":"D","sourceURL":"http://127.0.0.1:8000/a",)"
            R"("contentHTML":"<img src=\"http://127.0.0.1:8000/1.png\">"})");
  ASSERT_EQ(1u, browsers_.images.fetches.size());
  Later(4'999);
  EXPECT_TRUE(answers->empty());
  Later(1);  // 110 s since it came, 5 s into the image's 10.
  ASSERT_EQ(1u, answers->size());
  EXPECT_TRUE(DocumentHas(answers->front(),
                          R"(<img src="http://127.0.0.1:8000/1.png">)"));
  EXPECT_EQ(std::vector<uint64_t>{1}, browsers_.images.cancelled);
  EXPECT_EQ(1u, ahead->size());
}

// The browser quits: no answer is owed, and the agent tasks go before the
// channel may answer: each reading still out is abandoned, so its callback
// never reaches the gone tasks (reader_channel.h, Abandon).
TEST(AgentReaderQuitTest, QuittingAbandonsWhatIsOut) {
  FakeOverlayPort port;
  FakeFeatureHost host(&port);
  host.agent_host_shell = 10;  // A normal Phi window is open.
  ReadingBrowsers browsers;
  auto ui = std::make_unique<AgentSpacesUi>(host);
  ui->set_browsers(&browsers);
  AgentPrincipal principal;
  principal.capability_id = kCapA;
  principal.capabilities = kAgentSpaceCapability;
  ui->RunAgentVerb(principal, "agentSpace.create", R"({"taskId":"t1"})",
                   [](const AgentVerbResult&) {});
  TabsSnapshot snapshot;
  TabItem tab;
  tab.id = 3001;
  tab.active = true;
  snapshot.items.push_back(tab);
  host.tabs.windows[300] = snapshot;
  ui->OnBrowserHosted(browsers.next_token - 1, 300, true);
  ui->OnBrowserCreated(300);
  int answered = 0;
  const auto count = [&answered](const AgentVerbResult&) { ++answered; };
  ui->RunAgentVerb(principal, "agentSpace.readerArticle", R"({"taskId":"t1"})",
                   count);
  ui->RunAgentVerb(principal, "agentSpace.readerDocument", R"({"taskId":"t1"})",
                   count);
  // One of them answered already: nothing to abandon for it.
  ASSERT_EQ(2u, browsers.requests.size());
  browsers.requests[0].done(Error("no_target"));
  EXPECT_EQ(1, answered);
  ui.reset();
  EXPECT_EQ(std::vector<std::string>{"req-2"}, browsers.abandoned);
  EXPECT_EQ(1, answered);
}

// Readings waiting for the Distiller and under way when the
// tasks go away: no answer is owed and none is given, and nothing is left
// with the extension (the queue goes with the tasks).
TEST(AgentReaderQuitTest, QuittingWithDistillerReadingsAnswersNothing) {
  FakeOverlayPort port;
  FakeFeatureHost host(&port);
  host.agent_host_shell = 10;
  ReadingBrowsers browsers;
  auto ui = std::make_unique<AgentSpacesUi>(host);
  ui->set_browsers(&browsers);
  AgentPrincipal principal;
  principal.capability_id = kCapA;
  principal.capabilities = kAgentSpaceCapability;
  ui->RunAgentVerb(principal, "agentSpace.create", R"({"taskId":"t1"})",
                   [](const AgentVerbResult&) {});
  TabsSnapshot snapshot;
  TabItem tab;
  tab.id = 3001;
  tab.active = true;
  snapshot.items.push_back(tab);
  host.tabs.windows[300] = snapshot;
  ui->OnBrowserHosted(browsers.next_token - 1, 300, true);
  ui->OnBrowserCreated(300);
  int answered = 0;
  const auto count = [&answered](const AgentVerbResult&) { ++answered; };
  for (int i = 0; i < 2; ++i) {
    ui->RunAgentVerb(principal, "agentSpace.readerArticle",
                     R"({"taskId":"t1"})", count);
  }
  ASSERT_EQ(2u, browsers.requests.size());
  browsers.requests[0].done(Silence());
  browsers.requests[1].done(Silence());
  // The tasks without a delay, a few rounds (FakeFeatureHost::RunTasks
  // would run the readings' clock, which posts itself again, for ever).
  for (int round = 0; round < 4; ++round) {
    std::vector<FakeFeatureHost::Task> now;
    std::vector<FakeFeatureHost::Task> later;
    for (const FakeFeatureHost::Task& task : host.tasks) {
      (task.delay_ms == 0 ? now : later).push_back(task);
    }
    host.tasks = later;
    for (const FakeFeatureHost::Task& task : now) {
      task.run(task.context);
    }
  }
  ASSERT_EQ(1u, browsers.extractions.size());
  ui.reset();
  EXPECT_EQ(0, answered);
  EXPECT_TRUE(browsers.abandoned.empty());  // Nothing left with the extension.
}

// The browser quits during the downloads: they are cancelled,
// nothing is answered, and a download that completes afterwards touches
// nothing.
TEST(AgentReaderQuitTest, QuittingDuringTheDownloadsAnswersNothing) {
  FakeOverlayPort port;
  FakeFeatureHost host(&port);
  host.agent_host_shell = 10;
  ReadingBrowsers browsers;
  auto ui = std::make_unique<AgentSpacesUi>(host);
  ui->set_browsers(&browsers);
  AgentPrincipal principal;
  principal.capability_id = kCapA;
  principal.capabilities = kAgentSpaceCapability;
  ui->RunAgentVerb(principal, "agentSpace.create", R"({"taskId":"t1"})",
                   [](const AgentVerbResult&) {});
  TabsSnapshot snapshot;
  TabItem tab;
  tab.id = 3001;
  tab.active = true;
  snapshot.items.push_back(tab);
  host.tabs.windows[300] = snapshot;
  ui->OnBrowserHosted(browsers.next_token - 1, 300, true);
  ui->OnBrowserCreated(300);
  int answered = 0;
  ui->RunAgentVerb(principal, "agentSpace.readerDocument", R"({"taskId":"t1"})",
                   [&answered](const AgentVerbResult&) { ++answered; });
  ASSERT_EQ(1u, browsers.requests.size());
  browsers.requests[0].done(Article(kImageArticle));
  ASSERT_EQ(1u, browsers.images.fetches.size());
  ui.reset();
  EXPECT_EQ(std::vector<uint64_t>{1}, browsers.images.cancelled);
  browsers.images.fetches[0].done(Png("late"));
  EXPECT_EQ(0, answered);
}

// The browsers are taken away (the controller goes before them): the
// images fetched through them are cancelled there, and nothing is answered.
TEST_F(AgentReaderTest, TakingTheBrowsersAwayCancelsTheirDownloads) {
  Start();
  TaskRuns("t1", 300);
  const auto answers = Send("agentSpace.readerDocument", R"({"taskId":"t1"})");
  browsers_.requests[0].done(Article(kImageArticle));
  ASSERT_EQ(1u, browsers_.images.fetches.size());
  controller_.SetAgentBrowsers(nullptr);
  EXPECT_EQ(std::vector<uint64_t>{1}, browsers_.images.cancelled);
  browsers_.images.fetches[0].done(Png("late"));
  EXPECT_TRUE(answers->empty());
}

// --- The real one
// -------------------------------------------------------------

// What the Reader channel asks of the framework: the broadcasts, and the
// limits it posts (run by hand).
class RecordingReaderPort final : public ReaderChannelPort {
 public:
  void Respond(const std::string&, const std::string&) override {}
  void Fail(const std::string&, const std::string&) override {}
  bool Broadcast(const std::string& type,
                 const std::string& payload_json) override {
    broadcasts.push_back(type + " " + payload_json);
    return true;
  }
  bool PostDelayed(int, std::function<void()> task) override {
    limits.push_back(std::move(task));
    return true;
  }
  int64_t NowMs() override { return 0; }
  void Log(const std::string&) override {}
  std::vector<std::string> broadcasts;
  std::vector<std::function<void()>> limits;
};

// FrameworkAgentBrowsers asks the Reader channel it is given, with settle
// on (Mac's agent path, ReaderExtractionService.swift:94, :120) and the
// task's window (B:263-271); without a channel, silence at once.
TEST(AgentReaderWiringTest, TheFrameworksBrowsersAskTheReaderChannel) {
  FrameworkAgentBrowsers browsers;
  int silent = 0;
  EXPECT_EQ("", browsers.RequestArticle(
                    3001, 300, [&silent](const ReaderExtraction& r) {
                      silent += r.outcome == ReaderExtraction::Outcome::kSilent;
                    }));
  EXPECT_EQ(1, silent);

  RecordingReaderPort port;
  ReaderChannel channel(port);
  browsers.set_reader(&channel);
  std::vector<ReaderExtraction> results;
  const std::string id = browsers.RequestArticle(
      3001, 300,
      [&results](const ReaderExtraction& r) { results.push_back(r); });
  ASSERT_FALSE(id.empty());
  ASSERT_EQ(1u, port.broadcasts.size());
  constexpr std::string_view kPrefix = "reader.extract ";
  ASSERT_TRUE(port.broadcasts[0].starts_with(kPrefix));
  EXPECT_TRUE(JsonEq(std::string(R"({"windowId":300,"tabId":3001,)") +
                         R"("requestId":")" + id +
                         R"(","settle":true,"includeMarkdown":false})",
                     port.broadcasts[0].substr(kPrefix.size())));
  // Abandoned: its limit passes and nothing is called.
  browsers.AbandonArticle(id);
  ASSERT_EQ(1u, port.limits.size());
  port.limits[0]();
  EXPECT_TRUE(results.empty());
  browsers.set_reader(nullptr);
}

}  // namespace
}  // namespace phi_client
