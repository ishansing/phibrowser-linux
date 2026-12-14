// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_READER_IMAGE_INLINER_H_
#define CLIENT_READER_IMAGE_INLINER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "client/curl_http_client.h"
#include "client/http_client.h"

namespace phi_client {

// The limits of a saved article's images: Mac's (ReaderImageInliner.swift:
// 25-30). One image at most 3 MB and 10 seconds
// from its own start; 24 MB of data URLs in all.
inline constexpr size_t kReaderImageMaxBytes = size_t{3} * 1024 * 1024;
inline constexpr size_t kReaderImagesMaxTotalBytes = size_t{24} * 1024 * 1024;
inline constexpr int kReaderImageLimitMs = 10 * 1000;

// The distinct image addresses of `html` worth fetching, in document order
// (Mac imageSources, ReaderImageInliner.swift:87-104): the value of the
// last src="..." of each <img ...> tag (case-insensitive, double quotes
// only), when it starts with http:// or https:// (case-insensitive). A
// relative address, a data: URL, srcset and <picture> sources are left
// alone.
std::vector<std::string> ReaderImageSources(std::string_view html);

// Whether `url` is requested at all: Mac's check before the request
// (ReaderImageInliner.swift:63-66: the scheme http or https as written)
// and the client's HTTP rule (IsUrlAllowed: https anywhere, http only to
// this machine; the one difference from Mac).
bool ReaderImageMayBeRequested(const std::string& url);

// The data URL for one answer, nullopt when the image keeps its address
// (Mac dataURI, ReaderImageInliner.swift:70-82): no answer, a status
// outside 200-299, an empty body or one over kReaderImageMaxBytes, a type
// that is not image/... ("application/octet-stream" when there is none).
// The type is the Content-Type without its parameters, in lower case.
std::optional<std::string> ReaderImageDataUrl(const HttpResponse& response);

// `html` with every src="<address>" of `data_urls` replaced by
// src="<data URL>", wherever it stands (Mac inlineImages,
// ReaderImageInliner.swift:54-58).
std::string ReplaceReaderImageSources(
    const std::string& html,
    const std::map<std::string, std::string>& data_urls);

// Where the images come from: the client's HTTP client in the product
// (CurlHttpClient::SendCancelable / Cancel), a fake in the tests. UI
// thread. `done` is called at most once, on the UI thread, maybe before
// Fetch returns, maybe after Cancel. Fetch returns 0 when nothing was
// started (then `done` is not called).
class ReaderImageFetcher {
 public:
  virtual ~ReaderImageFetcher() = default;
  virtual uint64_t Fetch(const std::string& url,
                         std::function<void(HttpResponse)> done) = 0;
  virtual void Cancel(uint64_t id) = 0;
};

// The client's HTTP client for the images: the one rule of IsUrlAllowed,
// redirects to https only, no cookies (curl_http_client.h), with Mac's
// limits per image: a body over kReaderImageMaxBytes is given up as
// soon as its announced length or its bytes pass it, and a request ends
// after kReaderImageLimitMs.
CurlHttpOptions ReaderImageHttpOptions();

// ReaderImageFetcher over a CurlHttpClient: a plain GET, no header.
class CurlReaderImageFetcher final : public ReaderImageFetcher {
 public:
  // `http` outlives this object.
  explicit CurlReaderImageFetcher(CurlHttpClient* http) : http_(http) {}
  uint64_t Fetch(const std::string& url,
                 std::function<void(HttpResponse)> done) override;
  void Cancel(uint64_t id) override;

 private:
  CurlHttpClient* http_;
};

// Inlines the images of one document, one at a time in
// document order (Mac ReaderImageInliner.swift:45-52), within a deadline
// for the whole answer (110 seconds from the
// request's arrival, given by the caller). An image that cannot be had in
// its 10 seconds, or before the deadline, keeps its address; at the
// deadline what is inlined so far stays and the answer goes out as a
// normal one. No clock or task runner of its own: the caller says what time
// it is (`clock`) and calls Advance at NextDeadline. UI thread.
class ReaderImageInliner {
 public:
  using Done = std::function<void(std::string html)>;

  // `fetcher` outlives this object. `wanted` is asked before each request:
  // false ends the work as Stop does (the task's page is gone). `done` is
  // called exactly once, maybe from inside Start, Advance, Stop or a
  // fetcher's answer, unless this object is destroyed first; it may destroy
  // this object.
  ReaderImageInliner(ReaderImageFetcher& fetcher,
                     std::string html,
                     int64_t deadline_ms,
                     std::function<int64_t()> clock,
                     std::function<bool()> wanted,
                     Done done);
  // Cancels the request under way; `done` is not called.
  ~ReaderImageInliner();
  ReaderImageInliner(const ReaderImageInliner&) = delete;
  ReaderImageInliner& operator=(const ReaderImageInliner&) = delete;

  void Start();
  // The image under way past its 10 seconds is given up (the next one gets
  // its own); past the deadline everything is.
  void Advance();
  // Ends now with what is inlined so far.
  void Stop();
  // When Advance is due next; nullopt once done.
  std::optional<int64_t> NextDeadline() const;

 private:
  void Pump();
  void OnFetched(uint64_t id, const HttpResponse& response);
  // Puts the answer for `url` in, unless it came at or after its limit.
  void Take(const std::string& url, const HttpResponse& response);
  void CancelCurrent();
  void Finish();

  ReaderImageFetcher& fetcher_;
  std::string html_;
  int64_t deadline_ms_;
  std::function<int64_t()> clock_;
  std::function<bool()> wanted_;
  Done done_;
  std::vector<std::string> sources_;
  size_t next_ = 0;
  size_t used_ = 0;
  std::map<std::string, std::string> data_urls_;
  // The request under way (0: none), when it started, and whether Pump is
  // on the stack (an answer given inside Fetch is taken by that Pump).
  uint64_t current_ = 0;
  std::string current_url_;
  int64_t current_started_ms_ = 0;
  bool pumping_ = false;
  bool finished_ = false;
  // Answers that come after this object is gone find it expired.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_READER_IMAGE_INLINER_H_
