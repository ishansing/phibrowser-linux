// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The client's half of the extension message channel: every message an
// extension sends is answered
// exactly once, at once; bridge.chunk as Mac reassembles it
// (ExtensionMessageRouter.swift:607-649); and a reader.extract request that
// completes exactly once, with the answer or with silence after 15 s,
// over a fake port whose delayed tasks and clock the test drives.

#include "client/reader_channel.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/access_controller.h"
#include "client/test/fake_access.h"
#include "client/test/json_equal.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr char kOtherExtension[] = "abcdefghijklmnopabcdefghijklmnop";

// RFC 4648 base64 with padding, written out here so that the expected text
// does not come from the code under test.
std::string Base64(const std::string& in) {
  static constexpr char kAlphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const uint32_t n = (uint32_t{static_cast<uint8_t>(in[i])} << 16) |
                       (uint32_t{static_cast<uint8_t>(in[i + 1])} << 8) |
                       uint32_t{static_cast<uint8_t>(in[i + 2])};
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += kAlphabet[(n >> 6) & 63];
    out += kAlphabet[n & 63];
  }
  if (i + 1 == in.size()) {
    const uint32_t n = uint32_t{static_cast<uint8_t>(in[i])} << 16;
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += "==";
  } else if (i + 2 == in.size()) {
    const uint32_t n = (uint32_t{static_cast<uint8_t>(in[i])} << 16) |
                       (uint32_t{static_cast<uint8_t>(in[i + 1])} << 8);
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += kAlphabet[(n >> 6) & 63];
    out += '=';
  }
  return out;
}

// An article as the extension sends it: the fields Mac's WireArticle
// requires (ReaderExtensionBridge.swift:226-239).
std::string Article(const std::string& title,
                    const std::string& html = "<p>x</p>") {
  return R"({"sourceUrl":"http://127.0.0.1/a","title":")" + title +
         R"(","contentHtml":")" + html +
         R"(","rung":"readability","coverage":0.9,"codeBlocks":[]})";
}

// `text` as a JSON object (an empty one, and a failure, when it is none).
base::DictValue ParseObject(const std::string& text) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(text, base::JSON_PARSE_RFC);
  EXPECT_TRUE(dict.has_value()) << text;
  return dict ? std::move(*dict) : base::DictValue();
}

// A string field of `dict` ("<none>" when there is no such string).
std::string StringField(const base::DictValue& dict, const char* key) {
  const std::string* value = dict.FindString(key);
  return value ? *value : "<none>";
}

// What the channel did with one request.
struct Reply {
  std::string request_id;
  bool failed = false;
  std::string text;  // The answer, or the failure's error.
};

class FakePort : public ReaderChannelPort {
 public:
  void Respond(const std::string& request_id,
               const std::string& response_json) override {
    replies.push_back({request_id, false, response_json});
  }
  void Fail(const std::string& request_id, const std::string& error) override {
    replies.push_back({request_id, true, error});
  }
  bool Broadcast(const std::string& type,
                 const std::string& payload_json) override {
    broadcasts.emplace_back(type, payload_json);
    return broadcast_ok;
  }
  bool PostDelayed(int delay_ms, std::function<void()> task) override {
    if (!post_ok) {
      return false;
    }
    delayed.emplace_back(delay_ms, std::move(task));
    return true;
  }
  int64_t NowMs() override { return now_ms; }
  void Log(const std::string& line) override { logs.push_back(line); }

  // Runs every delayed task posted so far, in order.
  void RunDelayed() {
    std::vector<std::pair<int, std::function<void()>>> tasks;
    tasks.swap(delayed);
    for (auto& [delay, task] : tasks) {
      task();
    }
  }

  std::vector<Reply> replies;
  std::vector<std::pair<std::string, std::string>> broadcasts;
  std::vector<std::pair<int, std::function<void()>>> delayed;
  std::vector<std::string> logs;
  bool broadcast_ok = true;
  bool post_ok = true;
  int64_t now_ms = 1000;
};

class ReaderChannelTest : public testing::Test {
 protected:
  // Sends one message and returns what it got (fails the test unless it
  // got exactly one reply, for its own id).
  Reply Send(const std::string& sender,
             const std::string& type,
             const std::string& payload = "{}") {
    const std::string id = "req-" + std::to_string(++count_);
    const size_t before = port_.replies.size();
    channel_->OnMessage(id.c_str(), sender.c_str(), type.c_str(),
                        payload.c_str());
    EXPECT_EQ(port_.replies.size(), before + 1) << type;
    if (port_.replies.size() != before + 1) {
      return {};
    }
    EXPECT_EQ(port_.replies.back().request_id, id) << type;
    return port_.replies.back();
  }

  // One bridge.chunk from `sender`: piece `seq` of `total` of message `id`
  // of `type`, carrying `data` (base64 text as sent).
  Reply Chunk(const std::string& id,
              int seq,
              int total,
              const std::string& type,
              const std::string& data,
              const std::string& sender = kReaderExtensionId) {
    return Send(sender, "bridge.chunk",
                R"({"id":")" + id + R"(","seq":)" + std::to_string(seq) +
                    R"(,"total":)" + std::to_string(total) + R"(,"type":")" +
                    type + R"(","data":")" + data + R"("})");
  }

  // Mirage's reader.extractResult with `payload` (its requestId included).
  Reply Result(const std::string& payload) {
    return Send(kReaderExtensionId, "reader.extractResult", payload);
  }

  FakePort port_;
  std::unique_ptr<ReaderChannel> channel_ =
      std::make_unique<ReaderChannel>(port_);
  int count_ = 0;
};

// The extension's reports are acknowledged with {}
// whoever sends them (Mac ExtensionMessageRouter.swift:189-210; Windows
// phi_reader.cc:214-221 for another sender).
TEST_F(ReaderChannelTest, ReaderReportsAreAnsweredWithAnEmptyObject) {
  for (const char* sender : {kReaderExtensionId, kOtherExtension}) {
    for (const char* type : {"reader.offerable", "reader.state",
                             "reader.setStyle", "reader.extractResult"}) {
      const Reply reply = Send(sender, type, R"({"tabId":3})");
      EXPECT_FALSE(reply.failed) << type << " from " << sender;
      EXPECT_EQ(reply.text, "{}") << type << " from " << sender;
    }
  }
}

// Reader View: Mirage's reader.state goes on to the
// listener after the extension has its answer (Mac RB:117 checks the
// sender first); anyone else's, and the other reports, do not.
TEST_F(ReaderChannelTest, MiragesStateReportGoesOnAfterItsAnswer) {
  std::vector<std::string> heard;
  size_t replies_when_heard = 0;
  channel_->SetStateListener([&](const std::string& payload) {
    heard.push_back(payload);
    replies_when_heard = port_.replies.size();
  });
  Send(kOtherExtension, "reader.state", R"({"tabId":3,"active":true})");
  Send(kReaderExtensionId, "reader.offerable", R"({"tabId":3})");
  EXPECT_TRUE(heard.empty());
  const Reply reply =
      Send(kReaderExtensionId, "reader.state", R"({"tabId":3,"active":true})");
  EXPECT_EQ(reply.text, "{}");
  ASSERT_EQ(heard.size(), 1u);
  EXPECT_EQ(heard[0], R"({"tabId":3,"active":true})");
  EXPECT_EQ(replies_when_heard, port_.replies.size());
}

// Reader View's button: Mirage's reader.offerable goes on
// to its listener after the extension has its answer (Mac
// ReaderExtensionBridge.swift:94 checks the sender first); anyone else's,
// and the other reports, do not.
TEST_F(ReaderChannelTest, MiragesOfferableReportGoesOnAfterItsAnswer) {
  std::vector<std::string> heard;
  size_t replies_when_heard = 0;
  channel_->SetOfferableListener([&](const std::string& payload) {
    heard.push_back(payload);
    replies_when_heard = port_.replies.size();
  });
  Send(kOtherExtension, "reader.offerable", R"({"tabId":3,"offerable":true})");
  Send(kReaderExtensionId, "reader.state", R"({"tabId":3,"active":true})");
  EXPECT_TRUE(heard.empty());
  const Reply reply = Send(kReaderExtensionId, "reader.offerable",
                           R"({"tabId":3,"offerable":true})");
  EXPECT_EQ(reply.text, "{}");
  ASSERT_EQ(heard.size(), 1u);
  EXPECT_EQ(heard[0], R"({"tabId":3,"offerable":true})");
  EXPECT_EQ(replies_when_heard, port_.replies.size());
}

// The listener may end the channel (it reaches the whole client).
TEST_F(ReaderChannelTest, TheStateListenerMayEndTheChannel) {
  channel_->SetStateListener([this](const std::string&) { channel_.reset(); });
  channel_->OnMessage("r1", kReaderExtensionId, "reader.state",
                      R"({"tabId":3,"active":false})");
  EXPECT_EQ(channel_, nullptr);
  EXPECT_EQ(port_.replies.size(), 1u);
}

// While the feature is off, as Mac (SaveForLaterService.swift:236-249) and
// Windows (phi_folio.cc:641-656) answer: getArmed says off, which also
// keeps the extension from adding its "save highlight" menu item.
TEST_F(ReaderChannelTest, SaveForLaterAnswersAsWhileFolioIsOff) {
  EXPECT_EQ(Send(kReaderExtensionId, "saveForLater.getArmed").text,
            R"({"armed":false,"enabled":false})");
  EXPECT_EQ(Send(kReaderExtensionId, "saveForLater.saveResult").text,
            R"({"accepted":false})");
  EXPECT_EQ(Send(kReaderExtensionId, "saveForLater.videoArticles").text,
            R"({"available":false})");
  for (const char* type : {"saveForLater.trigger", "saveForLater.toast",
                           "saveForLater.somethingNew"}) {
    const Reply reply = Send(kReaderExtensionId, type);
    EXPECT_FALSE(reply.failed) << type;
    EXPECT_EQ(reply.text, R"({"error":"unavailable"})") << type;
  }
}

// Another sender: a reader type is answered {} and dropped (above); Save
// for Later's refusals as Mac gives them to any sender
// (SaveForLaterService.swift:236-240, :1170-1174; Windows phi_folio.cc:
// 637-655); any
// other type fails at once.
TEST_F(ReaderChannelTest, SaveForLaterFromAnotherSenderGetsItsRefusals) {
  EXPECT_EQ(Send(kOtherExtension, "saveForLater.getArmed").text,
            R"({"armed":false,"enabled":false})");
  EXPECT_EQ(Send(kOtherExtension, "saveForLater.saveResult").text,
            R"({"accepted":false})");
  const Reply other = Send(kOtherExtension, "saveForLater.trigger");
  EXPECT_FALSE(other.failed);
  EXPECT_EQ(other.text, R"({"error":"unavailable"})");
}

TEST_F(ReaderChannelTest, OtherTypesFromAnotherSenderFail) {
  for (const char* type : {"getWindowTheme", "sidecar.chat.profiles"}) {
    const Reply reply = Send(kOtherExtension, type);
    EXPECT_TRUE(reply.failed) << type;
    EXPECT_EQ(reply.text, "Unhandled message type") << type;
  }
}

// Mac has no answer for getWindowTheme on Linux's side (its theme comes
// from CommonMessageRouter.swift:21-23, which Linux has no source for) and
// leaves an unknown type unanswered; the interface requires an answer, so
// both fail at once as on Windows (phi_coordinator.cc:2729-2735).
TEST_F(ReaderChannelTest, GetWindowThemeAndUnknownTypesFail) {
  for (const char* type : {"getWindowTheme", "notification", "", "reader."}) {
    const Reply reply = Send(kReaderExtensionId, type);
    EXPECT_TRUE(reply.failed) << type;
    EXPECT_EQ(reply.text, "Unhandled message type") << type;
  }
}

// RequestArticle: the request goes out as Mac sends it
// (ReaderExtensionBridge.swift:262-276): the owning window, the tab, a
// request id of the client's own, settle as asked, no markdown.
TEST_F(ReaderChannelTest, TheRequestIsBroadcastAsMacSendsIt) {
  const std::string id =
      channel_->RequestArticle(42, 7, true, [](const ReaderExtraction&) {});
  const std::string other =
      channel_->RequestArticle(43, 0, false, [](const ReaderExtraction&) {});
  ASSERT_EQ(port_.broadcasts.size(), 2u);
  EXPECT_FALSE(id.empty());
  EXPECT_NE(id, other);
  EXPECT_EQ(port_.broadcasts[0].first, "reader.extract");
  EXPECT_TRUE(JsonEq(R"({"windowId":7,"tabId":42,"requestId":")" + id +
                         R"(","settle":true,"includeMarkdown":false})",
                     port_.broadcasts[0].second));
  // No window named: no windowId (Mac :262-269).
  EXPECT_TRUE(JsonEq(R"({"tabId":43,"requestId":")" + other +
                         R"(","settle":false,"includeMarkdown":false})",
                     port_.broadcasts[1].second));
}

// The extension's answer reaches the request it names, once, and is itself
// acknowledged with {} (Mac ExtensionMessageRouter.swift:207-210,
// ReaderExtensionBridge.swift:318-326).
TEST_F(ReaderChannelTest, TheArticleIsHandedOver) {
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  const Reply reply =
      Result(R"({"requestId":")" + id +
             R"(","ok":true,"ruleHost":"example.test","article":)" +
             Article("T") + "}");
  EXPECT_FALSE(reply.failed);
  EXPECT_EQ(reply.text, "{}");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kArticle);
  EXPECT_EQ(got[0].rule_host, "example.test");
  const base::DictValue fields = ParseObject(got[0].article_json);
  EXPECT_EQ(StringField(fields, "title"), "T");
  EXPECT_EQ(StringField(fields, "contentHtml"), "<p>x</p>");
  EXPECT_EQ(fields.FindDouble("coverage"), 0.9);
}

// An error keeps the extension's word and the answer's other fields (Mac
// ReaderExtensionBridge.swift:288-303; below_coverage_floor's bestCoverage,
// AgentSpaceRouter+Reader.swift:209-215).
TEST_F(ReaderChannelTest, AnErrorKeepsItsWordAndExtraFields) {
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  Result(R"({"requestId":")" + id +
         R"(","ok":false,"error":"below_coverage_floor","bestCoverage":0.08})");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kError);
  EXPECT_EQ(got[0].error, "below_coverage_floor");
  EXPECT_EQ(got[0].extra_json, R"({"bestCoverage":0.08})");
  EXPECT_EQ(got[0].article_json, "");
}

// Mac's default case (ReaderExtensionBridge.swift:288-303): no article (or
// a null one) on an ok answer, or no error word on a failed one, is
// extraction_failed.
TEST_F(ReaderChannelTest, AMissingErrorWordIsExtractionFailed) {
  std::vector<ReaderExtraction> got;
  const auto keep = [&](const ReaderExtraction& r) { got.push_back(r); };
  const std::string a = channel_->RequestArticle(1, 7, true, keep);
  const std::string b = channel_->RequestArticle(2, 7, true, keep);
  const std::string c = channel_->RequestArticle(3, 7, true, keep);
  Result(R"({"requestId":")" + a + R"(","ok":true})");
  Result(R"({"requestId":")" + b + R"(","ok":false})");
  Result(R"({"requestId":")" + c + R"(","ok":true,"article":null})");
  ASSERT_EQ(got.size(), 3u);
  for (const ReaderExtraction& r : got) {
    EXPECT_EQ(r.outcome, ReaderExtraction::Outcome::kError);
    EXPECT_EQ(r.error, "extraction_failed");
  }
}

// The limit starts when the request is broadcast; when it fires
// with no answer, the request completes once as silent.
TEST_F(ReaderChannelTest, SilenceCompletesAfterFifteenSeconds) {
  std::vector<ReaderExtraction> got;
  channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  ASSERT_EQ(port_.delayed.size(), 1u);
  EXPECT_EQ(port_.delayed[0].first, 15000);
  EXPECT_TRUE(got.empty());
  port_.RunDelayed();
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kSilent);
}

// The answer first: one completion; the limit's task, still run later,
// finds nothing (it was not cancelled).
TEST_F(ReaderChannelTest,
       AnAnswerBeforeTheLimitCompletesOnceAndTheLimitDoesNothing) {
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  Result(R"({"requestId":")" + id + R"(","ok":false,"error":"no_target"})");
  ASSERT_EQ(got.size(), 1u);
  ASSERT_EQ(port_.delayed.size(), 1u);
  port_.RunDelayed();
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].error, "no_target");
}

// The answer after the limit: the extension still gets {}, nothing
// completes a second time.
TEST_F(ReaderChannelTest, AnAnswerAfterTheLimitIsAnsweredButDropped) {
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  port_.RunDelayed();
  const Reply reply = Result(R"({"requestId":")" + id +
                             R"(","ok":true,"article":)" + Article("T") + "}");
  EXPECT_FALSE(reply.failed);
  EXPECT_EQ(reply.text, "{}");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kSilent);
}

// The caller went away (its task ended, its window closed): neither the
// answer nor the limit calls it; the extension's answer is still answered.
TEST_F(ReaderChannelTest, AnAbandonedRequestNeverCompletes) {
  int calls = 0;
  const std::string answered = channel_->RequestArticle(
      1, 7, true, [&](const ReaderExtraction&) { ++calls; });
  const std::string silent = channel_->RequestArticle(
      2, 7, true, [&](const ReaderExtraction&) { ++calls; });
  channel_->Abandon(answered);
  channel_->Abandon(silent);
  EXPECT_EQ(Result(R"({"requestId":")" + answered +
                   R"(","ok":false,"error":"no_target"})")
                .text,
            "{}");
  port_.RunDelayed();
  EXPECT_EQ(calls, 0);
}

// A broadcast the framework refuses is the only sure sign that nobody got it:
// silent at once, no limit waited for.
TEST_F(ReaderChannelTest, ARefusedBroadcastIsSilentAtOnce) {
  port_.broadcast_ok = false;
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  EXPECT_EQ(id, "");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kSilent);
  EXPECT_EQ(port_.broadcasts.size(), 1u);
  port_.RunDelayed();
  EXPECT_EQ(got.size(), 1u);
}

// A tab without an id (closed): nothing is broadcast; Mac's word for a tab
// it cannot find (AgentSpaceRouter+Reader.swift:197-203), at once.
TEST_F(ReaderChannelTest, ATabWithoutAnIdCompletesAtOnceWithUnknownTarget) {
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      -1, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  EXPECT_EQ(id, "");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kError);
  EXPECT_EQ(got[0].error, "unknown_target");
  EXPECT_TRUE(port_.broadcasts.empty());
  EXPECT_TRUE(port_.delayed.empty());
}

// Several requests at once, two for the same tab: each has its own id and
// its own limit; answers reach only their own request.
TEST_F(ReaderChannelTest, SeveralRequestsForOneTabEachHaveTheirOwnIdAndLimit) {
  std::vector<std::pair<char, ReaderExtraction>> got;
  const std::string a = channel_->RequestArticle(
      42, 7, true,
      [&](const ReaderExtraction& r) { got.emplace_back('a', r); });
  const std::string b = channel_->RequestArticle(
      42, 7, true,
      [&](const ReaderExtraction& r) { got.emplace_back('b', r); });
  const std::string c = channel_->RequestArticle(
      9, 7, true, [&](const ReaderExtraction& r) { got.emplace_back('c', r); });
  EXPECT_NE(a, b);
  EXPECT_NE(b, c);
  EXPECT_EQ(port_.delayed.size(), 3u);
  Result(R"({"requestId":")" + b + R"(","ok":true,"article":)" + Article("B") +
         "}");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].first, 'b');
  port_.RunDelayed();
  ASSERT_EQ(got.size(), 3u);
  EXPECT_EQ(got[1].first, 'a');
  EXPECT_EQ(got[1].second.outcome, ReaderExtraction::Outcome::kSilent);
  EXPECT_EQ(got[2].first, 'c');
  EXPECT_EQ(got[2].second.outcome, ReaderExtraction::Outcome::kSilent);
}

// The browser quitting: the channel goes with requests outstanding. No
// completion runs, then or when a limit's task runs afterwards (under
// --sanitize a task that touched the channel would be a use after free).
TEST_F(ReaderChannelTest, NothingCompletesAfterTheChannelIsGone) {
  int calls = 0;
  channel_->RequestArticle(1, 7, true,
                           [&](const ReaderExtraction&) { ++calls; });
  channel_.reset();
  EXPECT_EQ(calls, 0);
  port_.RunDelayed();
  EXPECT_EQ(calls, 0);
}

// A completion may start another request, or drop one: the table stays
// whole.
TEST_F(ReaderChannelTest, ACompletionMayStartAnotherRequest) {
  std::vector<std::string> order;
  std::string first;
  std::string second;
  const std::string other = channel_->RequestArticle(
      5, 7, true, [&](const ReaderExtraction&) { order.push_back("other"); });
  first = channel_->RequestArticle(4, 7, true, [&](const ReaderExtraction&) {
    order.push_back("first");
    channel_->Abandon(first);  // Already done: nothing to drop.
    channel_->Abandon(other);
    second = channel_->RequestArticle(4, 7, true, [&](const ReaderExtraction&) {
      order.push_back("second");
    });
  });
  Result(R"({"requestId":")" + first + R"(","ok":false,"error":"x"})");
  EXPECT_FALSE(second.empty());
  Result(R"({"requestId":")" + second + R"(","ok":false,"error":"x"})");
  port_.RunDelayed();
  EXPECT_EQ(order, (std::vector<std::string>{"first", "second"}));
}

// Answers that reach no request: one with an id nobody waits for, one that
// does not decode as Mac's ExtractResult (no string requestId or no bool
// ok, ReaderExtensionBridge.swift:216-223), one from another sender. Each
// is answered {} and completes nothing.
TEST_F(ReaderChannelTest, AnswersThatReachNoRequestAreAnsweredAndDropped) {
  int calls = 0;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction&) { ++calls; });
  const std::string good = R"(","ok":false,"error":"no_target"})";
  for (const std::string& payload :
       {std::string(R"({"requestId":"phi-extract-99)") + good,
        std::string(R"({"requestId":)") + "7" + R"(,"ok":false})",
        R"({"requestId":")" + id + R"(","ok":"no"})",
        R"({"requestId":")" + id + R"("})", std::string("not json"),
        std::string()}) {
    EXPECT_EQ(Result(payload).text, "{}") << payload;
  }
  EXPECT_EQ(Send(kOtherExtension, "reader.extractResult",
                 R"({"requestId":")" + id + good)
                .text,
            "{}");
  EXPECT_EQ(calls, 0);
  Result(R"({"requestId":")" + id + good);
  EXPECT_EQ(calls, 1);
}

// A message sent in pieces (Mac ExtensionMessageRouter.swift:607-649): each
// piece but the last is answered {"ok":true}; the last is answered as the
// whole message, dispatched as its own type, and here completes the
// request it names.
TEST_F(ReaderChannelTest, PiecesInOrderAreDispatchedAsTheirType) {
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  const std::string whole = R"({"requestId":")" + id +
                            R"(","ok":true,"article":)" +
                            Article("Long", "<p>abcdefghijkl</p>") + "}";
  const size_t third = whole.size() / 3;
  const std::string parts[] = {whole.substr(0, third),
                               whole.substr(third, third),
                               whole.substr(2 * third)};
  EXPECT_EQ(Chunk("m1", 0, 3, "reader.extractResult", Base64(parts[0])).text,
            R"({"ok":true})");
  EXPECT_EQ(Chunk("m1", 1, 3, "reader.extractResult", Base64(parts[1])).text,
            R"({"ok":true})");
  EXPECT_TRUE(got.empty());
  const Reply last =
      Chunk("m1", 2, 3, "reader.extractResult", Base64(parts[2]));
  EXPECT_FALSE(last.failed);
  EXPECT_EQ(last.text, "{}");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kArticle);
  EXPECT_EQ(StringField(ParseObject(got[0].article_json), "contentHtml"),
            "<p>abcdefghijkl</p>");
}

// Mac's checks on a piece (ExtensionMessageRouter.swift:607-614): every
// field there with its type, 1 <= total <= 64, 0 <= seq < total, the base64
// text at most 1 MiB, valid base64. A piece that fails one is answered
// {"error":"invalid"} (an answer, not a failure: the extension gives up on
// a string error, as measured).
TEST_F(ReaderChannelTest, APieceOutsideMacsBoundsIsInvalid) {
  const std::string ok = Base64("{}");
  const std::string invalid = R"({"error":"invalid"})";
  EXPECT_EQ(Chunk("b", 0, 0, "reader.state", ok).text, invalid);
  EXPECT_EQ(Chunk("b", 0, 65, "reader.state", ok).text, invalid);
  EXPECT_EQ(Chunk("b", -1, 2, "reader.state", ok).text, invalid);
  EXPECT_EQ(Chunk("b", 2, 2, "reader.state", ok).text, invalid);
  EXPECT_EQ(Chunk("b", 0, 2, "reader.state", "e30").text, invalid);
  EXPECT_EQ(Chunk("b", 0, 2, "reader.state", "e3 0=").text, invalid);
  // 1 MiB of base64 text is the most; one character more is too much.
  EXPECT_EQ(
      Chunk("big", 0, 2, "reader.state", std::string(size_t{1024} * 1024, 'A'))
          .text,
      R"({"ok":true})");
  EXPECT_EQ(
      Chunk("b", 0, 2, "reader.state", std::string(1024 * 1024 + 4, 'A')).text,
      invalid);
  EXPECT_EQ(Send(kReaderExtensionId, "bridge.chunk",
                 R"({"id":"b","seq":0,"total":1,"type":"reader.state"})")
                .text,
            invalid);
  EXPECT_EQ(Send(kReaderExtensionId, "bridge.chunk",
                 R"({"id":"b","seq":"0","total":1,"type":"reader.state",)"
                 R"("data":"e30="})")
                .text,
            invalid);
  EXPECT_EQ(Send(kReaderExtensionId, "bridge.chunk", "[]").text, invalid);
  // 64 pieces is still within bounds.
  EXPECT_EQ(Chunk("c", 63, 64, "reader.state", ok).text, R"({"ok":true})");
}

// A piece whose message id is already being assembled with another type or
// another number of pieces ends that assembly (Mac :623-626): it is answered
// invalid, and the pieces taken so far are gone.
TEST_F(ReaderChannelTest, ATypeOrTotalThatChangesEndsTheAssembly) {
  const std::string invalid = R"({"error":"invalid"})";
  EXPECT_EQ(Chunk("t", 0, 2, "reader.state", Base64("{")).text,
            R"({"ok":true})");
  EXPECT_EQ(Chunk("t", 1, 2, "reader.offerable", Base64("}")).text, invalid);
  // Had the first piece been kept, this one would complete the message.
  EXPECT_EQ(Chunk("t", 1, 2, "reader.state", Base64("}")).text,
            R"({"ok":true})");

  EXPECT_EQ(Chunk("n", 0, 2, "reader.state", Base64("{")).text,
            R"({"ok":true})");
  EXPECT_EQ(Chunk("n", 1, 3, "reader.state", Base64("}")).text, invalid);
  EXPECT_EQ(Chunk("n", 1, 2, "reader.state", Base64("}")).text,
            R"({"ok":true})");
}

// Mac :615-619: a half-assembled message left alone for 60 s is
// dropped when the next piece (of any message) arrives; there is no timer.
// Whether an assembly is still there shows in its last piece: answered as
// the whole message ({} for reader.state) or taken as a new one's first.
TEST_F(ReaderChannelTest,
       AnAssemblyIdleForSixtySecondsIsDroppedAtTheNextPiece) {
  const std::string taken = R"({"ok":true})";
  // 59.999 s after its last piece it is still there.
  EXPECT_EQ(Chunk("a", 0, 2, "reader.state", Base64("{")).text, taken);
  port_.now_ms += 59999;
  EXPECT_EQ(Chunk("x", 0, 2, "reader.state", Base64("{")).text, taken);
  EXPECT_EQ(Chunk("a", 1, 2, "reader.state", Base64("}")).text, "{}");
  // Each piece renews it: 100 s in all, never 60 s idle.
  EXPECT_EQ(Chunk("b", 0, 3, "reader.state", Base64("{")).text, taken);
  port_.now_ms += 50000;
  EXPECT_EQ(Chunk("b", 1, 3, "reader.state", Base64("")).text, taken);
  port_.now_ms += 50000;
  EXPECT_EQ(Chunk("b", 2, 3, "reader.state", Base64("}")).text, "{}");
  // 60 s idle: the next piece of another message drops it ("x" too).
  EXPECT_EQ(Chunk("c", 0, 2, "reader.state", Base64("{")).text, taken);
  port_.now_ms += 60000;
  EXPECT_EQ(Chunk("y", 0, 2, "reader.state", Base64("{")).text, taken);
  EXPECT_EQ(Chunk("c", 1, 2, "reader.state", Base64("}")).text, taken);
  EXPECT_EQ(Chunk("x", 1, 2, "reader.state", Base64("}")).text, taken);
  EXPECT_TRUE(port_.delayed.empty());
}

// The assembled bytes must be UTF-8 (Mac :636-638, String(data:encoding:)),
// else the last piece is answered invalid and nothing is dispatched.
TEST_F(ReaderChannelTest, AnAssemblyThatIsNoUtf8IsInvalid) {
  int calls = 0;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction&) { ++calls; });
  const std::string whole = R"({"requestId":")" + id + R"(","ok":false})";
  EXPECT_EQ(
      Chunk("u", 0, 2, "reader.extractResult", Base64(whole.substr(0, 10)))
          .text,
      R"({"ok":true})");
  EXPECT_EQ(Chunk("u", 1, 2, "reader.extractResult",
                  Base64(whole.substr(10) + "\xff"))
                .text,
            R"({"error":"invalid"})");
  // An overlong encoding and a lone surrogate are no UTF-8 either.
  for (const char* bad :
       {"\xc0\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe4\xb8"}) {
    EXPECT_EQ(Chunk("v", 0, 1, "reader.state", Base64(bad)).text,
              R"({"error":"invalid"})");
  }
  EXPECT_EQ(Chunk("w", 0, 1, "reader.state",
                  Base64("\xc3\xa9\xe4\xb8\xad"
                         "\xf0\x9f\x98\x80"))
                .text,
            "{}");
  EXPECT_EQ(calls, 0);
}

// The assembled message is judged as its own type with the last piece's
// sender and answered under the last piece's request id (Mac :640-648): an
// unknown type fails the last piece; a reader result from another sender
// is answered {} and completes nothing; the pieces themselves are not
// checked for their sender.
TEST_F(ReaderChannelTest, TheAssembledMessageIsJudgedAsItsTypeAndSender) {
  int calls = 0;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction&) { ++calls; });
  const Reply unknown = Chunk("k", 0, 1, "getWindowTheme", Base64("{}"));
  EXPECT_TRUE(unknown.failed);
  EXPECT_EQ(unknown.text, "Unhandled message type");
  const std::string whole = R"({"requestId":")" + id + R"(","ok":false})";
  const Reply foreign =
      Chunk("f", 0, 1, "reader.extractResult", Base64(whole), kOtherExtension);
  EXPECT_FALSE(foreign.failed);
  EXPECT_EQ(foreign.text, "{}");
  EXPECT_EQ(calls, 0);
  EXPECT_EQ(Chunk("g", 0, 1, "saveForLater.getArmed", Base64("{}")).text,
            R"({"armed":false,"enabled":false})");
}

// Pieces may come in any order; the message is whole only with every piece,
// and a missing one leaves it unanswered as a message (each piece is still
// answered).
TEST_F(ReaderChannelTest, PiecesOutOfOrderAndAMissingPiece) {
  EXPECT_EQ(Chunk("o", 2, 3, "reader.state", Base64("}")).text,
            R"({"ok":true})");
  EXPECT_EQ(Chunk("o", 0, 3, "reader.state", Base64("{")).text,
            R"({"ok":true})");
  EXPECT_EQ(Chunk("o", 1, 3, "reader.state", Base64("")).text, "{}");
  EXPECT_EQ(Chunk("m", 0, 3, "getWindowTheme", Base64("{")).text,
            R"({"ok":true})");
  EXPECT_EQ(Chunk("m", 2, 3, "getWindowTheme", Base64("}")).text,
            R"({"ok":true})");
  // The same piece again is taken again (Mac overwrites it).
  EXPECT_EQ(Chunk("m", 2, 3, "getWindowTheme", Base64("}")).text,
            R"({"ok":true})");
}

// The log: the browser's log file goes
// out with a feedback report and is 5 MB a file, while reader.offerable and
// getWindowTheme come with every page; so one line for the FIRST message of
// each type after a start, with its type and verdict only (no payload, no
// URL, no tab id), and none for later ones.
TEST_F(ReaderChannelTest, OnlyTheFirstMessageOfEachTypeIsLogged) {
  Send(kReaderExtensionId, "reader.offerable",
       R"({"tabId":3,"url":"http://127.0.0.1/secret-path"})");
  Send(kReaderExtensionId, "reader.offerable", R"({"tabId":4})");
  Send(kReaderExtensionId, "getWindowTheme", R"({"windowId":9})");
  Send(kReaderExtensionId, "getWindowTheme", R"({"windowId":9})");
  Send(kReaderExtensionId, "saveForLater.getArmed");
  EXPECT_EQ(port_.logs,
            (std::vector<std::string>{
                "Extension message reader.offerable: answered",
                "Extension message getWindowTheme: failed",
                "Extension message saveForLater.getArmed: answered"}));
}

// A type is the sender's text: logged with anything but printable ASCII
// replaced, cut at 64 characters, and at most 32 types in a run.
TEST_F(ReaderChannelTest, TheLoggedTypeIsTamedAndBounded) {
  Send(kOtherExtension, std::string("a\nb\x01"
                                    "c") +
                            std::string(100, 'x'));
  ASSERT_EQ(port_.logs.size(), 1u);
  EXPECT_EQ(port_.logs[0],
            "Extension message a?b?c" + std::string(59, 'x') + ": failed");
  for (int i = 0; i < 40; ++i) {
    Send(kOtherExtension, "type." + std::to_string(i));
  }
  EXPECT_EQ(port_.logs.size(), 32u);
}

// Mac decodes the whole answer as ExtractResult, its article as WireArticle
// (ReaderExtensionBridge.swift:216-239): an article without a required
// field, or a field of another type, fails the decoding and the answer is
// dropped (handleExtractResult :318-326); the request then waits for its
// limit. The extension still gets {}.
TEST_F(ReaderChannelTest, AnAnswerThatIsNotMacsShapeIsDropped) {
  int calls = 0;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction&) { ++calls; });
  const std::string head = R"({"requestId":")" + id + R"(","ok":true,)";
  const std::string fields =
      R"("sourceUrl":"u","contentHtml":"h","rung":"r","coverage":1,)"
      R"("codeBlocks":[])";
  for (const std::string& rest :
       {std::string(R"("article":"text"})"),
        R"("article":{)" + fields + "}}",  // No title.
        R"("article":{"title":"T",)" + fields + R"(,"byline":5}})",
        std::string(R"("article":{"title":"T","sourceUrl":"u",)"
                    R"("contentHtml":"h","rung":"r","coverage":"high",)"
                    R"("codeBlocks":[]}})"),
        std::string(R"("article":{"title":"T","sourceUrl":"u",)"
                    R"("contentHtml":"h","rung":"r","coverage":1,)"
                    R"("codeBlocks":[3]}})"),
        R"("ruleHost":7,"article":{"title":"T",)" + fields + "}}",
        std::string(R"("error":false})"),
        std::string(R"("bestCoverage":"x"})")}) {
    EXPECT_EQ(Result(head + rest).text, "{}") << rest;
  }
  EXPECT_EQ(calls, 0);
  // Optional fields may be null or absent (Swift's optionals).
  Result(head + R"("ruleHost":null,"article":{"title":"T",)" + fields +
         R"(,"byline":null,"lang":"en"}})");
  EXPECT_EQ(calls, 1);
}

// The extension is answered, and the line logged, before the request's
// caller hears of it: the caller may end everything, the channel included
// (the browser quitting), and nothing of the channel runs after it.
TEST_F(ReaderChannelTest, TheExtensionIsAnsweredBeforeTheCallerHearsOfIt) {
  std::vector<std::string> seen;
  const std::string id =
      channel_->RequestArticle(42, 7, true, [&](const ReaderExtraction&) {
        seen.push_back(port_.replies.empty() ? "" : port_.replies.back().text);
        seen.push_back(std::to_string(port_.logs.size()));
        channel_.reset();
      });
  channel_->OnMessage(
      "last", kReaderExtensionId, "reader.extractResult",
      (R"({"requestId":")" + id + R"(","ok":false,"error":"no_target"})")
          .c_str());
  EXPECT_EQ(seen, (std::vector<std::string>{"{}", "1"}));
  EXPECT_EQ(port_.replies.size(), 1u);
}

// A limit that cannot be posted (no task runner yet) would leave the request
// waiting for ever: it completes as silent at once and keeps no entry.
TEST_F(ReaderChannelTest, ALimitThatCannotBePostedIsSilentAtOnce) {
  port_.post_ok = false;
  std::vector<ReaderExtraction> got;
  const std::string id = channel_->RequestArticle(
      42, 7, true, [&](const ReaderExtraction& r) { got.push_back(r); });
  EXPECT_EQ(id, "");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].outcome, ReaderExtraction::Outcome::kSilent);
  EXPECT_EQ(port_.broadcasts.size(), 1u);
  Result(R"({"requestId":"phi-extract-1","ok":false,"error":"no_target"})");
  EXPECT_EQ(got.size(), 1u);
}

// Reader View: the reader's style, kept in the client's
// preferences under Mac's keys (PhiPreferences.swift:775, :795-801) and
// answered, stored and broadcast as Mac's ReaderExtensionBridge does
// (:149-185). Expected values are Mac's, written out here.
class ReaderStyleTest : public ReaderChannelTest {
 protected:
  void SetUp() override {
    channel_->SetStylePreferences([this] { return &prefs_; });
  }

  // Mirage's reader.getStyle answer as an object.
  base::DictValue GetStyle() {
    const Reply reply = Send(kReaderExtensionId, "reader.getStyle");
    EXPECT_FALSE(reply.failed);
    return ParseObject(reply.text);
  }

  FakePreferences prefs_;
};

// A whole WireStyle (ReaderExtensionBridge.swift:46-55) with `font_size`
// and `theme` as given and the other axes off their defaults.
std::string Wire(const std::string& font_size = "23",
                 const std::string& theme = "sepia") {
  return R"({"fontSize":)" + font_size + R"(,"width":"wide","theme":")" +
         theme +
         R"(","typeface":"mono","lineHeight":"loose",)"
         R"("letterSpacing":"wider","showsImages":false,)"
         R"("highlightsLinks":false})";
}

// The defaults: ReaderStyle.swift:33-42, ReaderDocumentBuilder.swift:28.
void ExpectDefaults(const base::DictValue& style) {
  EXPECT_EQ(style.FindInt("fontSize"), 19);
  EXPECT_EQ(StringField(style, "width"), "normal");
  EXPECT_EQ(StringField(style, "theme"), "matchBrowser");
  EXPECT_EQ(StringField(style, "typeface"), "serif");
  EXPECT_EQ(StringField(style, "lineHeight"), "normal");
  EXPECT_EQ(StringField(style, "letterSpacing"), "normal");
  EXPECT_EQ(style.FindBool("showsImages"), true);
  EXPECT_EQ(style.FindBool("highlightsLinks"), true);
  EXPECT_EQ(style.size(), 8u);
}

TEST_F(ReaderStyleTest, NothingStoredAnswersMacsDefaults) {
  ExpectDefaults(GetStyle());
}

// Before the preferences are open (no account yet) the defaults too.
TEST_F(ReaderChannelTest, WithoutPreferencesGetStyleAnswersTheDefaults) {
  const Reply reply = Send(kReaderExtensionId, "reader.getStyle");
  ExpectDefaults(ParseObject(reply.text));
}

TEST_F(ReaderStyleTest, EveryAxisIsStoredUnderMacsKeyAndReadBack) {
  const Reply reply = Send(kReaderExtensionId, "reader.setStyle", Wire());
  EXPECT_FALSE(reply.failed);
  EXPECT_EQ(reply.text, "{}");
  EXPECT_EQ(prefs_.ints["PhiReaderFontSize"], 23);
  EXPECT_EQ(prefs_.strings["PhiReaderWidth"], "wide");
  EXPECT_EQ(prefs_.strings["PhiReaderTheme"], "sepia");
  EXPECT_EQ(prefs_.strings["PhiReaderTypeface"], "mono");
  EXPECT_EQ(prefs_.strings["PhiReaderLineHeight"], "loose");
  EXPECT_EQ(prefs_.strings["PhiReaderLetterSpacing"], "wider");
  EXPECT_FALSE(prefs_.Setting(BoolSettingKey{"PhiReaderShowsImages", true}));
  EXPECT_FALSE(
      prefs_.Setting(BoolSettingKey{"PhiReaderHighlightsLinks", true}));
  const base::DictValue style = GetStyle();
  EXPECT_EQ(style.FindInt("fontSize"), 23);
  EXPECT_EQ(StringField(style, "width"), "wide");
  EXPECT_EQ(StringField(style, "theme"), "sepia");
  EXPECT_EQ(StringField(style, "typeface"), "mono");
  EXPECT_EQ(StringField(style, "lineHeight"), "loose");
  EXPECT_EQ(StringField(style, "letterSpacing"), "wider");
  EXPECT_EQ(style.FindBool("showsImages"), false);
  EXPECT_EQ(style.FindBool("highlightsLinks"), false);
}

// Every raw value of every enum is known (ReaderStyle.swift:63-64, :84-85,
// :99-100, :125-126, :141-142).
TEST_F(ReaderStyleTest, EveryValueMacKnowsIsKept) {
  const std::vector<std::pair<std::string, std::vector<std::string>>> axes = {
      {"width", {"narrow", "normal", "wide", "full"}},
      {"theme",
       {"matchBrowser", "light", "sepia", "yellow", "blue", "dark", "dim",
        "contrast"}},
      {"typeface", {"serif", "sans", "book", "rounded", "mono"}},
      {"lineHeight", {"tight", "normal", "relaxed", "loose"}},
      {"letterSpacing", {"normal", "wide", "wider"}}};
  for (const auto& [axis, values] : axes) {
    for (const std::string& value : values) {
      // Wire()'s value of `axis` is replaced by `value`.
      std::string text = Wire();
      const std::string field = "\"" + axis + "\":\"";
      const size_t at = text.find(field) + field.size();
      text.replace(at, text.find('"', at) - at, value);
      Send(kReaderExtensionId, "reader.setStyle", text);
      EXPECT_EQ(StringField(GetStyle(), axis.c_str()), value) << axis;
    }
  }
}

// handleSetStyle stores an enum axis only when Mac knows its raw value
// (ReaderExtensionBridge.swift:164-178); the rest of the style is stored.
TEST_F(ReaderStyleTest, AnUnknownValueLeavesThatAxisAsItWas) {
  Send(kReaderExtensionId, "reader.setStyle", Wire("23", "dark"));
  Send(kReaderExtensionId, "reader.setStyle", Wire("25", "purple"));
  const base::DictValue style = GetStyle();
  EXPECT_EQ(StringField(style, "theme"), "dark");
  EXPECT_EQ(style.FindInt("fontSize"), 25);
}

// A stored value Mac does not know reads as the default
// (PhiPreferences.swift:863-867; :779-786 for a size of 0, which is also
// what Mac reads when the size is not a number).
TEST_F(ReaderStyleTest, AStoredValueThatIsNotKnownReadsAsTheDefault) {
  prefs_.strings["PhiReaderWidth"] = "huge";
  prefs_.strings["PhiReaderTheme"] = "Sepia";
  prefs_.strings["PhiReaderTypeface"] = "";
  prefs_.strings["PhiReaderLineHeight"] = "1.65";
  prefs_.strings["PhiReaderLetterSpacing"] = "narrow";
  prefs_.ints["PhiReaderFontSize"] = 0;
  ExpectDefaults(GetStyle());
}

// The size is stored as sent and read clamped to [15, 39]
// (PhiPreferences.swift:780-791; ReaderDocumentBuilder.swift:25-27).
TEST_F(ReaderStyleTest, TheFontSizeIsStoredAsSentAndReadWithinItsRange) {
  const std::vector<std::pair<int, int>> cases = {
      {15, 15}, {39, 39}, {14, 15}, {40, 39}, {100, 39}, {-3, 15}, {20, 20}};
  for (const auto& [sent, read] : cases) {
    Send(kReaderExtensionId, "reader.setStyle", Wire(std::to_string(sent)));
    EXPECT_EQ(prefs_.ints["PhiReaderFontSize"], sent);
    EXPECT_EQ(GetStyle().FindInt("fontSize"), read) << sent;
  }
}

// Mac decodes the payload as a WireStyle (ReaderExtensionBridge.swift:161,
// :340-343): every field there with its type, or nothing is stored and
// nothing is broadcast. A whole number written with a fraction is an Int
// to Mac's JSONDecoder; 20.5 is not.
TEST_F(ReaderStyleTest, APayloadThatIsNotAWireStyleChangesNothing) {
  Send(kReaderExtensionId, "reader.setStyle", Wire("23", "dark"));
  port_.broadcasts.clear();
  for (const std::string& bad :
       {std::string("not json"), std::string("[]"), std::string("{}"),
        Wire("20.5"), Wire("\"25\""), Wire("true"),
        std::string(R"({"fontSize":25,"width":"wide","theme":"light",)"
                    R"("typeface":"mono","lineHeight":"loose",)"
                    R"("letterSpacing":"wider","showsImages":false})"),
        std::string(R"({"fontSize":25,"width":"wide","theme":"light",)"
                    R"("typeface":"mono","lineHeight":"loose",)"
                    R"("letterSpacing":"wider","showsImages":0,)"
                    R"("highlightsLinks":false})"),
        std::string(R"({"fontSize":25,"width":3,"theme":"light",)"
                    R"("typeface":"mono","lineHeight":"loose",)"
                    R"("letterSpacing":"wider","showsImages":false,)"
                    R"("highlightsLinks":false})")}) {
    const Reply reply = Send(kReaderExtensionId, "reader.setStyle", bad);
    EXPECT_EQ(reply.text, "{}") << bad;
    const base::DictValue style = GetStyle();
    EXPECT_EQ(style.FindInt("fontSize"), 23) << bad;
    EXPECT_EQ(StringField(style, "theme"), "dark") << bad;
  }
  EXPECT_TRUE(port_.broadcasts.empty());
  Send(kReaderExtensionId, "reader.setStyle", Wire("27.0"));
  EXPECT_EQ(GetStyle().FindInt("fontSize"), 27);
}

// Only Mirage's style messages count (ReaderExtensionBridge.swift:152,
// :160): anyone else's getStyle is {} and its setStyle stores nothing.
TEST_F(ReaderStyleTest, AnotherSenderNeitherReadsNorWritesTheStyle) {
  const Reply get = Send(kOtherExtension, "reader.getStyle");
  EXPECT_FALSE(get.failed);
  EXPECT_EQ(get.text, "{}");
  const Reply set = Send(kOtherExtension, "reader.setStyle", Wire());
  EXPECT_EQ(set.text, "{}");
  EXPECT_TRUE(prefs_.ints.empty());
  EXPECT_TRUE(prefs_.strings.empty());
  EXPECT_TRUE(prefs_.settings.empty());
  EXPECT_TRUE(port_.broadcasts.empty());
  ExpectDefaults(GetStyle());
}

// The stored style goes to every reader page as reader.styleChanged
// (ReaderExtensionBridge.swift:181-184), read back as getStyle reads it.
TEST_F(ReaderStyleTest, AStoredStyleIsBroadcastAsItReadsBack) {
  Send(kReaderExtensionId, "reader.setStyle", Wire("41", "purple"));
  ASSERT_EQ(port_.broadcasts.size(), 1u);
  EXPECT_EQ(port_.broadcasts[0].first, "reader.styleChanged");
  const base::DictValue sent = ParseObject(port_.broadcasts[0].second);
  EXPECT_EQ(sent.FindInt("fontSize"), 39);
  EXPECT_EQ(StringField(sent, "theme"), "matchBrowser");
  EXPECT_EQ(StringField(sent, "width"), "wide");
  EXPECT_EQ(StringField(sent, "typeface"), "mono");
  EXPECT_EQ(StringField(sent, "lineHeight"), "loose");
  EXPECT_EQ(StringField(sent, "letterSpacing"), "wider");
  EXPECT_EQ(sent.FindBool("showsImages"), false);
  EXPECT_EQ(sent.FindBool("highlightsLinks"), false);
  EXPECT_EQ(sent.size(), 8u);
}

// Without preferences a setStyle is answered and dropped: there is nowhere
// to keep it (a Linux choice).
TEST_F(ReaderChannelTest, WithoutPreferencesSetStyleIsDropped) {
  const Reply reply = Send(kReaderExtensionId, "reader.setStyle", Wire());
  EXPECT_EQ(reply.text, "{}");
  EXPECT_TRUE(port_.broadcasts.empty());
}

}  // namespace
}  // namespace phi_client
