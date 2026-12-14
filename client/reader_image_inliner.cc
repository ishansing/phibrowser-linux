// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/reader_image_inliner.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "client/curl_http_client.h"
#include "client/http_client.h"

namespace phi_client {

namespace {

char Lower(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool StartsWithNoCase(std::string_view text,
                      size_t at,
                      std::string_view prefix) {
  if (text.size() - std::min(at, text.size()) < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (Lower(text[at + i]) != prefix[i]) {
      return false;
    }
  }
  return true;
}

}  // namespace

std::vector<std::string> ReaderImageSources(std::string_view html) {
  // Mac's expression <img[^>]+src="([^"]+)" (case-insensitive), matched
  // from left to right without overlap: at each "<img", the LAST src=" that
  // starts before the tag's first ">" (and after at least one character)
  // and is followed by a value and its closing quote.
  std::vector<std::string> sources;
  std::set<std::string> seen;
  size_t from = 0;
  while (true) {
    size_t tag = std::string_view::npos;
    for (size_t at = from; at + 4 <= html.size(); ++at) {
      if (StartsWithNoCase(html, at, "<img")) {
        tag = at;
        break;
      }
    }
    if (tag == std::string_view::npos) {
      break;
    }
    const size_t body = tag + 4;
    const size_t close = std::min(html.find('>', body), html.size());
    std::optional<std::string_view> value;
    size_t end = 0;
    for (size_t at = close; at > body;) {
      --at;
      if (at == body || !StartsWithNoCase(html, at, "src=\"")) {
        continue;
      }
      const size_t start = at + 5;
      const size_t quote = html.find('"', start);
      if (quote == std::string_view::npos || quote == start) {
        continue;
      }
      value = html.substr(start, quote - start);
      end = quote + 1;
      break;
    }
    if (!value) {
      from = tag + 1;
      continue;
    }
    from = end;
    const std::string source(*value);
    if ((StartsWithNoCase(source, 0, "http://") ||
         StartsWithNoCase(source, 0, "https://")) &&
        seen.insert(source).second) {
      sources.push_back(source);
    }
  }
  return sources;
}

bool ReaderImageMayBeRequested(const std::string& url) {
  const bool scheme =
      url.compare(0, 7, "http://") == 0 || url.compare(0, 8, "https://") == 0;
  return scheme && IsUrlAllowed(url);
}

std::optional<std::string> ReaderImageDataUrl(const HttpResponse& response) {
  if (!response.transport_ok || response.status < 200 ||
      response.status > 299 || response.body.empty() ||
      response.body.size() > kReaderImageMaxBytes) {
    return std::nullopt;
  }
  std::string type =
      response.content_type.substr(0, response.content_type.find(';'));
  while (!type.empty() && (type.back() == ' ' || type.back() == '\t')) {
    type.pop_back();
  }
  for (char& c : type) {
    c = Lower(c);
  }
  if (type.empty()) {
    type = "application/octet-stream";
  }
  if (type.compare(0, 6, "image/") != 0) {
    return std::nullopt;
  }
  return "data:" + type + ";base64," + base::Base64Encode(response.body);
}

std::string ReplaceReaderImageSources(
    const std::string& html,
    const std::map<std::string, std::string>& data_urls) {
  if (data_urls.empty()) {
    return html;
  }
  std::string out;
  out.reserve(html.size());
  size_t from = 0;
  while (true) {
    const size_t at = html.find("src=\"", from);
    if (at == std::string::npos) {
      break;
    }
    const size_t start = at + 5;
    const size_t quote = html.find('"', start);
    if (quote == std::string::npos) {
      break;
    }
    const auto found = data_urls.find(html.substr(start, quote - start));
    if (found == data_urls.end()) {
      out.append(html, from, start - from);
      from = start;
      continue;
    }
    out.append(html, from, start - from);
    out += found->second;
    out += '"';
    from = quote + 1;
  }
  out.append(html, from, std::string::npos);
  return out;
}

CurlHttpOptions ReaderImageHttpOptions() {
  CurlHttpOptions options;
  options.max_response_bytes = kReaderImageMaxBytes;
  options.total_timeout_ms = kReaderImageLimitMs;
  options.connect_timeout_ms = kReaderImageLimitMs;
  return options;
}

uint64_t CurlReaderImageFetcher::Fetch(const std::string& url,
                                       std::function<void(HttpResponse)> done) {
  HttpRequest request;
  request.method = "GET";
  request.url = url;
  return http_->SendCancelable(request, std::move(done));
}

void CurlReaderImageFetcher::Cancel(uint64_t id) {
  http_->Cancel(id);
}

ReaderImageInliner::ReaderImageInliner(ReaderImageFetcher& fetcher,
                                       std::string html,
                                       int64_t deadline_ms,
                                       std::function<int64_t()> clock,
                                       std::function<bool()> wanted,
                                       Done done)
    : fetcher_(fetcher),
      html_(std::move(html)),
      deadline_ms_(deadline_ms),
      clock_(std::move(clock)),
      wanted_(std::move(wanted)),
      done_(std::move(done)) {}

ReaderImageInliner::~ReaderImageInliner() {
  CancelCurrent();
}

void ReaderImageInliner::Start() {
  sources_ = ReaderImageSources(html_);
  Pump();
}

void ReaderImageInliner::Advance() {
  if (finished_) {
    return;
  }
  const int64_t now = clock_();
  if (now >= deadline_ms_) {
    Stop();
    return;
  }
  if (current_ != 0 && now >= current_started_ms_ + kReaderImageLimitMs) {
    // This image keeps its address; the next gets its own 10 seconds.
    CancelCurrent();
    Pump();
  }
}

void ReaderImageInliner::Stop() {
  if (finished_) {
    return;
  }
  CancelCurrent();
  Finish();
}

std::optional<int64_t> ReaderImageInliner::NextDeadline() const {
  if (finished_) {
    return std::nullopt;
  }
  if (current_ == 0) {
    return deadline_ms_;
  }
  return std::min(deadline_ms_, current_started_ms_ + kReaderImageLimitMs);
}

void ReaderImageInliner::Pump() {
  if (pumping_ || finished_) {
    return;
  }
  pumping_ = true;
  while (current_ == 0) {
    if (next_ >= sources_.size() || used_ >= kReaderImagesMaxTotalBytes ||
        clock_() >= deadline_ms_ || !wanted_()) {
      pumping_ = false;
      Finish();
      return;
    }
    const std::string& url = sources_[next_++];
    if (!ReaderImageMayBeRequested(url)) {
      continue;
    }
    // The id is known only when Fetch returns: an answer given inside it
    // waits in `inside` and is taken below.
    auto inside = std::make_shared<std::optional<HttpResponse>>();
    std::weak_ptr<bool> alive = alive_;
    auto id = std::make_shared<uint64_t>(0);
    current_started_ms_ = clock_();
    const uint64_t started =
        fetcher_.Fetch(url, [this, alive, inside, id](HttpResponse response) {
          if (alive.expired()) {
            return;
          }
          if (*id == 0) {
            *inside = std::move(response);
            return;
          }
          OnFetched(*id, response);
        });
    if (started == 0) {
      continue;
    }
    *id = started;
    const std::optional<HttpResponse> answer = std::move(*inside);
    if (answer) {
      Take(url, *answer);
      continue;
    }
    current_ = started;
    current_url_ = url;
  }
  pumping_ = false;
}

void ReaderImageInliner::Take(const std::string& url,
                              const HttpResponse& response) {
  const int64_t now = clock_();
  if (now >= deadline_ms_ || now >= current_started_ms_ + kReaderImageLimitMs) {
    return;
  }
  std::optional<std::string> data_url = ReaderImageDataUrl(response);
  if (!data_url) {
    return;
  }
  used_ += data_url->size();
  data_urls_[url] = std::move(*data_url);
}

void ReaderImageInliner::OnFetched(uint64_t id, const HttpResponse& response) {
  if (finished_ || id != current_) {
    return;
  }
  current_ = 0;
  Take(current_url_, response);
  Pump();
}

void ReaderImageInliner::CancelCurrent() {
  if (current_ != 0) {
    const uint64_t id = current_;
    current_ = 0;
    fetcher_.Cancel(id);
  }
}

void ReaderImageInliner::Finish() {
  finished_ = true;
  Done done = std::move(done_);
  std::string html = ReplaceReaderImageSources(html_, data_urls_);
  // Last: `done` may destroy this object.
  done(std::move(html));
}

}  // namespace phi_client
