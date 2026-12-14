// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// A saved article carries its images inside
// the file. Mac's rules (phibrowser-mac f616b194, Sources/Networking/
// ReaderImageInliner.swift, below "RII"), the client's HTTP rule for what is
// requested, and the limits: 10 s per image, 24 MB in all,
// the deadline of the whole answer. The clock and the
// downloads are the test's.

#include "client/reader_image_inliner.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/http_client.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// --- Which images (RII:87-104) ----------------------------------------------

// RII:88-89: <img[^>]+src="([^"]+)", case-insensitive, double quotes only.
TEST(ReaderImageSourcesTest, TheSrcOfEachImgTagInDocumentOrder) {
  EXPECT_EQ(
      (std::vector<std::string>{"https://a.test/1.png", "http://127.0.0.1/2"}),
      ReaderImageSources(R"(<p>x</p><img alt="a" src="https://a.test/1.png">)"
                         R"(<IMG SRC="http://127.0.0.1/2" width="3">)"
                         R"(<img src='https://a.test/single.png'>)"
                         R"(<p src="https://a.test/not-an-img.png"></p>)"));
}

// RII:88-89: [^>]+ is greedy: the last src=" of the tag is the one.
TEST(ReaderImageSourcesTest, TheLastSrcOfATagIsTaken) {
  EXPECT_EQ((std::vector<std::string>{"https://a.test/real.png"}),
            ReaderImageSources(R"(<img data-src="https://a.test/lazy.png" )"
                               R"(src="https://a.test/real.png">)"));
}

// RII:98-99: only http:// and https:// (any case); a relative address is not
// resolved, a data: URL and an empty value are left alone.
TEST(ReaderImageSourcesTest, OnlyAbsoluteHttpAddresses) {
  EXPECT_EQ((std::vector<std::string>{"HTTPS://a.test/up.png"}),
            ReaderImageSources(R"(<img src="/rel.png"><img src="rel2.png">)"
                               R"(<img src="data:image/png;base64,AAAA">)"
                               R"(<img src=""><img src="//a.test/proto.png">)"
                               R"(<img src="HTTPS://a.test/up.png">)"
                               R"(<img srcset="https://a.test/set.png 2x">)"));
}

// RII:94, :100-101: each address once, at its first place.
TEST(ReaderImageSourcesTest, EachAddressOnce) {
  EXPECT_EQ((std::vector<std::string>{"https://a.test/1.png",
                                      "https://a.test/2.png"}),
            ReaderImageSources(R"(<img src="https://a.test/1.png">)"
                               R"(<img src="https://a.test/2.png">)"
                               R"(<img src="https://a.test/1.png">)"));
}

// --- What is requested (RII:63-66) -----------------------------------------

TEST(ReaderImageMayBeRequestedTest, HttpsAnywhereHttpOnlyToThisMachine) {
  EXPECT_TRUE(ReaderImageMayBeRequested("https://a.test/1.png"));
  EXPECT_TRUE(ReaderImageMayBeRequested("http://127.0.0.1:8000/1.png"));
  EXPECT_TRUE(ReaderImageMayBeRequested("http://localhost/1.png"));
  // The one difference from Mac, a plain-http image elsewhere.
  EXPECT_FALSE(ReaderImageMayBeRequested("http://a.test/1.png"));
  // The client's rule: no credentials in the address.
  EXPECT_FALSE(ReaderImageMayBeRequested("https://u:p@a.test/1.png"));
  // RII:64: the scheme as written, http or https.
  EXPECT_FALSE(ReaderImageMayBeRequested("HTTPS://a.test/1.png"));
}

// --- One answer (RII:70-82) ------------------------------------------------

HttpResponse Answer(int status,
                    std::string body,
                    std::string type = "image/png") {
  HttpResponse response;
  response.transport_ok = true;
  response.status = status;
  response.body = std::move(body);
  response.content_type = std::move(type);
  return response;
}

TEST(ReaderImageDataUrlTest, AnImageBecomesABase64DataUrl) {
  // RII:82; "abc" is YWJj, "ab" YWI= (padded).
  EXPECT_EQ("data:image/png;base64,YWJj",
            ReaderImageDataUrl(Answer(200, "abc")));
  EXPECT_EQ("data:image/gif;base64,YWI=",
            ReaderImageDataUrl(Answer(206, "ab", "Image/GIF; charset=x")));
  // Bytes that base64url would spell with - and _.
  EXPECT_EQ("data:image/png;base64,+/8=",
            ReaderImageDataUrl(Answer(200, std::string("\xfb\xff", 2))));
}

TEST(ReaderImageDataUrlTest, WhatKeepsItsAddress) {
  HttpResponse none;  // RII:70-72: no answer.
  EXPECT_EQ(std::nullopt, ReaderImageDataUrl(none));
  // RII:73-76: a status outside 200-299.
  EXPECT_EQ(std::nullopt, ReaderImageDataUrl(Answer(199, "abc")));
  EXPECT_EQ(std::nullopt, ReaderImageDataUrl(Answer(300, "abc")));
  EXPECT_EQ(std::nullopt, ReaderImageDataUrl(Answer(404, "abc")));
  // RII:77-79: empty.
  EXPECT_EQ(std::nullopt, ReaderImageDataUrl(Answer(200, "")));
  // RII:80-81: not image/..., and none at all (application/octet-stream).
  EXPECT_EQ(std::nullopt, ReaderImageDataUrl(Answer(200, "abc", "text/html")));
  EXPECT_EQ(std::nullopt, ReaderImageDataUrl(Answer(200, "abc", "")));
}

// RII:25, :77: at most 3 MB, the limit itself allowed.
TEST(ReaderImageDataUrlTest, ThreeMegabytesAtMost) {
  EXPECT_NE(std::nullopt, ReaderImageDataUrl(Answer(
                              200, std::string(kReaderImageMaxBytes, 'x'))));
  EXPECT_EQ(std::nullopt,
            ReaderImageDataUrl(
                Answer(200, std::string(kReaderImageMaxBytes + 1, 'x'))));
}

// --- The replacement (RII:54-58) -------------------------------------------

// Every src="<address>", wherever it stands (a data-src too); the src="
// itself as Mac writes it, in lower case.
TEST(ReplaceReaderImageSourcesTest, EverySrcOfTheAddress) {
  const std::map<std::string, std::string> urls = {
      {"https://a.test/1.png", "data:image/png;base64,AA=="}};
  EXPECT_EQ(
      R"(<img src="data:image/png;base64,AA=="><source src="data:image/png;base64,AA==">)"
      R"(<img data-src="data:image/png;base64,AA==" SRC="https://a.test/1.png">)"
      R"(<img src="https://a.test/1.png2">)",
      ReplaceReaderImageSources(
          R"(<img src="https://a.test/1.png"><source src="https://a.test/1.png">)"
          R"(<img data-src="https://a.test/1.png" SRC="https://a.test/1.png">)"
          R"(<img src="https://a.test/1.png2">)",
          urls));
}

// --- The inliner ------------------------------------------------------------

// Keeps each request for the test to answer, or answers it inside Fetch.
class FakeFetcher : public ReaderImageFetcher {
 public:
  struct Request {
    uint64_t id = 0;
    std::string url;
    std::function<void(HttpResponse)> done;
  };
  uint64_t Fetch(const std::string& url,
                 std::function<void(HttpResponse)> done) override {
    if (refuse) {
      return 0;
    }
    const uint64_t id = next_id++;
    if (answer_inside) {
      done(*answer_inside);
    } else {
      requests.push_back({id, url, std::move(done)});
    }
    urls.push_back(url);
    return id;
  }
  void Cancel(uint64_t id) override { cancelled.push_back(id); }

  uint64_t next_id = 1;
  bool refuse = false;
  std::optional<HttpResponse> answer_inside;
  std::vector<Request> requests;
  std::vector<std::string> urls;
  std::vector<uint64_t> cancelled;
};

constexpr int64_t kT0 = 1'000'000;
constexpr int64_t kDeadline = kT0 + 110'000;

class ReaderImageInlinerTest : public testing::Test {
 protected:
  void Make(const std::string& html, int64_t deadline = kDeadline) {
    inliner_ = std::make_unique<ReaderImageInliner>(
        fetcher_, html, deadline, [this] { return now_; },
        [this] { return wanted_; },
        [this](std::string out) { results_.push_back(std::move(out)); });
  }
  // Answers request `index` with `body` (an image/png).
  void Give(size_t index, const std::string& body) {
    ASSERT_LT(index, fetcher_.requests.size());
    fetcher_.requests[index].done(Answer(200, body));
  }
  void At(int64_t ms) {
    now_ = ms;
    inliner_->Advance();
  }

  FakeFetcher fetcher_;
  int64_t now_ = kT0;
  bool wanted_ = true;
  std::vector<std::string> results_;
  std::unique_ptr<ReaderImageInliner> inliner_;
};

constexpr char kTwo[] =
    R"(<img src="https://a.test/1.png"><img src="https://a.test/2.png">)";

// RII:45-52: one at a time, in document order; each answer is put in.
TEST_F(ReaderImageInlinerTest, OneImageAtATimeEachPutIn) {
  Make(kTwo);
  inliner_->Start();
  ASSERT_EQ(1u, fetcher_.requests.size());
  EXPECT_EQ("https://a.test/1.png", fetcher_.requests[0].url);
  Give(0, "abc");
  ASSERT_EQ(2u, fetcher_.requests.size());
  EXPECT_EQ("https://a.test/2.png", fetcher_.requests[1].url);
  EXPECT_TRUE(results_.empty());
  Give(1, "ab");
  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(R"(<img src="data:image/png;base64,YWJj">)"
            R"(<img src="data:image/png;base64,YWI=">)",
            results_[0]);
  EXPECT_EQ(std::nullopt, inliner_->NextDeadline());
}

// RII:49, :70-79: an image that fails keeps its address; the next goes on.
TEST_F(ReaderImageInlinerTest, AFailedImageKeepsItsAddress) {
  Make(kTwo);
  inliner_->Start();
  ASSERT_EQ(1u, fetcher_.requests.size());
  fetcher_.requests[0].done(Answer(404, "abc"));
  Give(1, "abc");
  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(R"(<img src="https://a.test/1.png">)"
            R"(<img src="data:image/png;base64,YWJj">)",
            results_[0]);
}

// RII:41: nothing to fetch: the document as it was, at once.
TEST_F(ReaderImageInlinerTest, NoImagesIsTheDocumentAtOnce) {
  Make("<p>none</p><img src=\"/rel.png\">");
  inliner_->Start();
  EXPECT_TRUE(fetcher_.urls.empty());
  EXPECT_EQ((std::vector<std::string>{"<p>none</p><img src=\"/rel.png\">"}),
            results_);
}

// A plain-http image on another machine is never requested and keeps
// its address; a fetcher that starts nothing is a failure.
TEST_F(ReaderImageInlinerTest, WhatTheRuleRefusesIsNeverRequested) {
  Make(R"(<img src="http://a.test/far.png"><img src="https://a.test/1.png">)");
  fetcher_.refuse = true;
  inliner_->Start();
  EXPECT_TRUE(fetcher_.urls.empty());
  EXPECT_EQ(
      (std::vector<std::string>{
          R"(<img src="http://a.test/far.png"><img src="https://a.test/1.png">)"}),
      results_);
}

// An answer given inside Fetch is taken once, and the next goes on.
TEST_F(ReaderImageInlinerTest, AnAnswerFromInsideTheFetchIsTakenOnce) {
  fetcher_.answer_inside = Answer(200, "abc");
  Make(kTwo);
  inliner_->Start();
  EXPECT_EQ(2u, fetcher_.urls.size());
  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(R"(<img src="data:image/png;base64,YWJj">)"
            R"(<img src="data:image/png;base64,YWJj">)",
            results_[0]);
}

// 10 s per image from its own start: at 9999 ms it is put in.
TEST_F(ReaderImageInlinerTest, AnImageAt9999MsIsPutIn) {
  Make(kTwo);
  inliner_->Start();
  EXPECT_EQ(kT0 + 10'000, inliner_->NextDeadline());
  At(kT0 + 9'999);
  Give(0, "abc");
  EXPECT_TRUE(fetcher_.cancelled.empty());
  EXPECT_EQ(2u, fetcher_.requests.size());
  Give(1, "abc");
  EXPECT_EQ(std::string::npos, results_.at(0).find("https://"));
}

// At 10000 ms it is cancelled and keeps its address; the next image gets
// its own 10 seconds; a late answer of the first changes nothing.
TEST_F(ReaderImageInlinerTest, AnImageAt10000MsKeepsItsAddress) {
  Make(kTwo);
  inliner_->Start();
  At(kT0 + 10'000);
  EXPECT_EQ((std::vector<uint64_t>{1}), fetcher_.cancelled);
  ASSERT_EQ(2u, fetcher_.requests.size());
  EXPECT_EQ(kT0 + 20'000, inliner_->NextDeadline());
  Give(0, "late");
  EXPECT_EQ(2u, fetcher_.requests.size());
  At(kT0 + 19'999);
  Give(1, "abc");
  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(R"(<img src="https://a.test/1.png">)"
            R"(<img src="data:image/png;base64,YWJj">)",
            results_[0]);
}

// An answer that comes at 10000 ms before the clock was looked at is over
// the limit too.
TEST_F(ReaderImageInlinerTest, AnAnswerAtTheLimitIsTooLate) {
  Make(kTwo);
  inliner_->Start();
  now_ = kT0 + 10'000;
  Give(0, "abc");
  Give(1, "abc");
  EXPECT_EQ(R"(<img src="https://a.test/1.png">)"
            R"(<img src="data:image/png;base64,YWJj">)",
            results_.at(0));
}

// The whole answer's deadline. An answer at 109999 ms is put in, and
// the deadline ends the next one: what is inlined stays, the rest keeps its
// address, the answer goes out once; the request under way is cancelled
// and its late answer changes nothing.
TEST_F(ReaderImageInlinerTest, TheDeadlineAt109999And110000Ms) {
  Make(kTwo, kT0 + 15'000);
  inliner_->Start();
  At(kT0 + 9'999);
  Give(0, "abc");  // Image 2 starts at 9999: its own limit is past the end.
  EXPECT_EQ(kT0 + 15'000, inliner_->NextDeadline());
  At(kT0 + 14'999);
  EXPECT_TRUE(results_.empty());
  At(kT0 + 15'000);
  EXPECT_EQ((std::vector<uint64_t>{2}), fetcher_.cancelled);
  ASSERT_EQ(1u, results_.size());
  EXPECT_EQ(R"(<img src="data:image/png;base64,YWJj">)"
            R"(<img src="https://a.test/2.png">)",
            results_[0]);
  Give(1, "late");
  EXPECT_EQ(1u, results_.size());
  EXPECT_EQ(std::nullopt, inliner_->NextDeadline());
}

// The same edge for an answer: at the deadline it is not taken.
TEST_F(ReaderImageInlinerTest, AnAnswerAtTheDeadlineIsNotTaken) {
  Make(kTwo, kT0 + 5'000);
  inliner_->Start();
  now_ = kT0 + 4'999;
  Give(0, "abc");
  now_ = kT0 + 5'000;
  Give(1, "abc");
  EXPECT_EQ(
      (std::vector<std::string>{R"(<img src="data:image/png;base64,YWJj">)"
                                R"(<img src="https://a.test/2.png">)"}),
      results_);
}

// A request that spent its time before the images (the extension, the
// Distiller's queue) has only the rest: past the deadline nothing is asked.
TEST_F(ReaderImageInlinerTest, NoTimeLeftAsksForNothing) {
  now_ = kDeadline;
  Make(kTwo);
  inliner_->Start();
  EXPECT_TRUE(fetcher_.urls.empty());
  EXPECT_EQ((std::vector<std::string>{kTwo}), results_);
}

// RII:48, :50: the total counts the data URLs; once it reaches 24 MB the
// rest are not requested. A 3 MB image is a data URL of 4 MB and some: five
// leave room, the sixth fills it, the seventh is never asked for.
TEST_F(ReaderImageInlinerTest, TwentyFourMegabytesInAllThenNothingIsAsked) {
  std::string html;
  for (int i = 1; i <= 7; ++i) {
    html += "<img src=\"https://a.test/" + std::to_string(i) + ".png\">";
  }
  Make(html);
  inliner_->Start();
  const std::string image(kReaderImageMaxBytes, 'x');
  for (size_t i = 0; i < 6; ++i) {
    Give(i, image);
  }
  EXPECT_EQ(6u, fetcher_.urls.size());
  ASSERT_EQ(1u, results_.size());
  EXPECT_NE(std::string::npos,
            results_[0].find("<img src=\"https://a.test/7.png\">"));
  EXPECT_EQ(std::string::npos,
            results_[0].find("<img src=\"https://a.test/6.png\">"));
}

// The task's page went away: nothing more is asked, the answer goes out
// with what is inlined.
TEST_F(ReaderImageInlinerTest, APageThatWentAwayAsksForNothingMore) {
  Make(kTwo);
  inliner_->Start();
  wanted_ = false;
  Give(0, "abc");
  EXPECT_EQ(1u, fetcher_.urls.size());
  EXPECT_EQ(
      (std::vector<std::string>{R"(<img src="data:image/png;base64,YWJj">)"
                                R"(<img src="https://a.test/2.png">)"}),
      results_);
}

// Stop: the request under way is cancelled and the answer goes out now;
// later calls do nothing.
TEST_F(ReaderImageInlinerTest, StopEndsNowOnce) {
  Make(kTwo);
  inliner_->Start();
  inliner_->Stop();
  EXPECT_EQ((std::vector<uint64_t>{1}), fetcher_.cancelled);
  EXPECT_EQ((std::vector<std::string>{kTwo}), results_);
  inliner_->Stop();
  At(kDeadline);
  Give(0, "late");
  EXPECT_EQ(1u, results_.size());
  EXPECT_EQ(1u, fetcher_.urls.size());
}

// Destroyed with a request under way (the browser quits): it is cancelled,
// nothing is answered, and an answer that comes later touches nothing.
TEST_F(ReaderImageInlinerTest, DestroyedWithARequestUnderWay) {
  Make(kTwo);
  inliner_->Start();
  inliner_.reset();
  EXPECT_EQ((std::vector<uint64_t>{1}), fetcher_.cancelled);
  Give(0, "late");
  EXPECT_TRUE(results_.empty());
}

// `done` may destroy the inliner (its caller forgets it there).
TEST_F(ReaderImageInlinerTest, DoneMayDestroyTheInliner) {
  inliner_ = std::make_unique<ReaderImageInliner>(
      fetcher_, kTwo, kDeadline, [this] { return now_; }, [] { return true; },
      [this](std::string out) {
        results_.push_back(std::move(out));
        inliner_.reset();
      });
  inliner_->Start();
  Give(0, "abc");
  Give(1, "abc");
  EXPECT_EQ(1u, results_.size());
  EXPECT_EQ(nullptr, inliner_);
}

// Two documents at once: each its own clock and its own 24 MB.
TEST_F(ReaderImageInlinerTest, TwoDocumentsEachTheirOwnLimits) {
  std::vector<std::string> other;
  ReaderImageInliner second(
      fetcher_, R"(<img src="https://b.test/1.png">)", kT0 + 50'000,
      [this] { return now_; }, [] { return true; },
      [&other](std::string out) { other.push_back(std::move(out)); });
  Make(kTwo, kT0 + 20'000);
  inliner_->Start();
  now_ = kT0 + 5'000;
  second.Start();
  EXPECT_EQ(kT0 + 10'000, inliner_->NextDeadline());
  EXPECT_EQ(kT0 + 15'000, second.NextDeadline());
  At(kT0 + 10'000);
  second.Advance();
  EXPECT_TRUE(other.empty());
  fetcher_.requests[1].done(Answer(200, "abc"));  // The second's image.
  ASSERT_EQ(1u, other.size());
  EXPECT_EQ(R"(<img src="data:image/png;base64,YWJj">)", other[0]);
}

}  // namespace
}  // namespace phi_client
