// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/history_page.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/history_page_json.h"
#include "client/json_write.h"

namespace phi_client {

namespace {

// The framework's history status (phi_framework_api.h, OnHistoryReply).
constexpr int kStatusOk = 0;
constexpr int kStatusInvalidProfile = 1;
constexpr int kStatusInvalidQuery = 2;
constexpr int kStatusUnavailable = 6;

// The members every message of the channel starts with.
base::DictValue Envelope(const char* type) {
  return base::DictValue()
      .Set("v", kHistoryPageProtocolVersion)
      .Set("type", type);
}

char Lower(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool IsSchemeChar(char c, bool first) {
  const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
  return letter || (!first && ((c >= '0' && c <= '9') || c == '+' || c == '-' ||
                               c == '.'));
}

}  // namespace

bool HistoryUrlIsSafe(std::string_view url) {
  // The scheme: a letter, then letters, digits, "+", "-" or ".".
  const size_t colon = url.find(':');
  if (colon == std::string_view::npos || colon == 0) {
    return false;
  }
  std::string scheme;
  for (size_t i = 0; i < colon; ++i) {
    if (!IsSchemeChar(url[i], i == 0)) {
      return false;
    }
    scheme += Lower(url[i]);
  }
  if (scheme == "file") {
    return true;
  }
  if (scheme != "http" && scheme != "https") {
    return false;
  }
  // The host: the authority after "//", less any user info and port.
  std::string_view rest = url.substr(colon + 1);
  if (rest.substr(0, 2) != "//") {
    return false;
  }
  std::string_view authority = rest.substr(2);
  authority = authority.substr(0, authority.find_first_of("/?#"));
  const size_t at = authority.rfind('@');
  if (at != std::string_view::npos) {
    authority.remove_prefix(at + 1);
  }
  const std::string_view host =
      !authority.empty() && authority.front() == '['
          ? authority.substr(0, authority.find(']') + 1)
          : authority.substr(0, authority.find(':'));
  return !host.empty();
}

HistoryPages::HistoryPages(HistoryBackend* backend) : backend_(backend) {}

HistoryPages::~HistoryPages() {
  for (const auto& [request, pending] : pending_) {
    backend_->CancelHistoryRequest(pending.profile_id, request);
  }
}

void HistoryPages::AddPage(PageId page,
                           const std::string& profile_id,
                           bool incognito,
                           Post post,
                           Confirm confirm,
                           Opener opener) {
  CancelRequestsOf(page);
  pages_[page] = Page{profile_id, incognito, std::move(post),
                      std::move(confirm), std::move(opener)};
}

void HistoryPages::OnDeleteConfirmed(PageId page,
                                     int64_t page_request,
                                     bool confirmed) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  it->second.post(WriteJson(Envelope("history_confirmed")
                                .Set("id", JsonNumber(page_request))
                                .Set("confirmed", confirmed)));
}

void HistoryPages::RemovePage(PageId page) {
  CancelRequestsOf(page);
  pages_.erase(page);
}

void HistoryPages::SetPageProfile(PageId page,
                                  const std::string& profile_id,
                                  bool incognito) {
  const auto it = pages_.find(page);
  if (it == pages_.end() || (it->second.profile_id == profile_id &&
                             it->second.incognito == incognito)) {
    return;
  }
  CancelRequestsOf(page);
  it->second.profile_id = profile_id;
  it->second.incognito = incognito;
  it->second.post(WriteJson(Envelope("history_profile")));
}

void HistoryPages::OnPageReady(PageId page) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  // A reloaded page forgets what it asked: so does the client.
  CancelRequestsOf(page);
  it->second.post(WriteJson(Envelope("history_profile")));
}

void HistoryPages::OnIconsReady(PageId page) {
  const auto it = pages_.find(page);
  if (it == pages_.end() || it->second.incognito) {
    return;
  }
  it->second.post(
      WriteJson(Envelope("history_icons").Set("panel", JsonNumber(page))));
}

void HistoryPages::OnPageMessage(PageId page, std::string_view json) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  std::optional<HistoryPageRequest> request = ParseHistoryPageRequest(json);
  if (!request) {
    return;
  }
  const Page& target = it->second;
  if (request->kind == "openHere" || request->kind == "openTabs" ||
      request->kind == "openWindow") {
    Open(page, *request);
    return;
  }
  if (request->kind == "confirm") {
    // An Incognito window's page deletes nothing: no question either.
    if (target.incognito || !target.confirm) {
      OnDeleteConfirmed(page, request->id, false);
      return;
    }
    // A copy: the question may answer at once and remove the page.
    const Confirm confirm = target.confirm;
    confirm(request->count, request->id);
    return;
  }
  if (target.incognito) {
    Reply(target, request->id, kStatusInvalidProfile, "", false);
    return;
  }
  if (request->kind == "delete" || request->kind == "existing") {
    const std::string ids = HistoryVisitIdsJson(request->ids);
    const int64_t id =
        request->kind == "delete"
            ? backend_->DeleteHistoryVisits(target.profile_id, ids)
            : backend_->ExistingHistoryVisits(target.profile_id, ids);
    Started(page, target, request->id, id);
    return;
  }
  if (request->kind == "clear") {
    Started(page, target, request->id,
            backend_->ClearHistoryData(target.profile_id, request->period,
                                       request->include_site_data),
            /*clear=*/true);
    return;
  }
  std::string host;
  if (!request->host.empty()) {
    // Mac ChromiumHistoryProvider.swift:147-151: the framework's exact host,
    // or the query is not run.
    host = backend_->NormalizeHistoryHost(request->host);
    if (host.empty()) {
      Reply(target, request->id, kStatusInvalidQuery, "", true);
      return;
    }
  }
  Started(page, target, request->id,
          backend_->QueryHistory(target.profile_id,
                                 HistoryQueryJson(*request, host)));
}

void HistoryPages::Open(PageId page, const HistoryPageRequest& request) {
  const auto it = pages_.find(page);
  // An Incognito window never shows the page (Mac WCVC:1928-1931).
  if (it == pages_.end() || it->second.incognito) {
    return;
  }
  // The page checked these already (Mac NativeHistoryModel.swift:539,
  // :551, :616): a request that fails them is not the page's.
  // :559-572 for a new window.
  const bool here = request.kind == "openHere";
  const bool new_window = request.kind == "openWindow";
  bool safe = here ? HistoryUrlIsSafe(request.url)
                   : request.pages.size() <=
                             static_cast<size_t>(kHistoryMaxOpenPages) &&
                         request.urls.size() <=
                             static_cast<size_t>(kHistoryMaxOpenPages);
  for (const HistoryOpenPage& open : request.pages) {
    safe = safe && HistoryUrlIsSafe(open.url);
  }
  for (const std::string& url : request.urls) {
    safe = safe && HistoryUrlIsSafe(url);
  }
  if (!safe) {
    std::fprintf(stderr,
                 "[PhiClient] History page: an open request was dropped "
                 "(an address it may not open, or more than %d pages)\n",
                 kHistoryMaxOpenPages);
    return;
  }
  // Copies: the host's call may remove the page.
  const Opener opener = it->second.opener;
  if (here) {
    if (opener.here) {
      opener.here(request.url);
    }
    return;
  }
  if (new_window) {
    if (opener.window) {
      opener.window(request.urls);
    }
    return;
  }
  if (!opener.tabs) {
    return;
  }
  const std::vector<int> opened = opener.tabs(request.pages);
  const auto still = pages_.find(page);
  if (still == pages_.end()) {
    return;
  }
  base::ListValue list;
  for (int index : opened) {
    list.Append(index);
  }
  still->second.post(WriteJson(Envelope("history_opened")
                                   .Set("id", JsonNumber(request.id))
                                   .Set("opened", std::move(list))));
}

void HistoryPages::Started(PageId page,
                           const Page& target,
                           int64_t page_request,
                           int64_t request_id,
                           bool clear) {
  if (request_id <= 0) {
    Reply(target, page_request, kStatusUnavailable, "", false);
    return;
  }
  pending_[request_id] = Pending{page, page_request, target.profile_id, clear};
}

void HistoryPages::OnHistoryReply(int64_t request_id,
                                  int status,
                                  const char* payload) {
  const auto pending = pending_.find(request_id);
  if (pending == pending_.end()) {
    return;
  }
  const Pending answered = pending->second;
  pending_.erase(pending);
  const auto page = pages_.find(answered.page);
  if (page == pages_.end()) {
    return;
  }
  std::string_view text = payload ? payload : "";
  // A clear has no payload, also when it worked (ClearHistoryData).
  if (answered.clear) {
    text = "";
  } else if (status == kStatusOk && !IsHistoryPayloadObject(text)) {
    status = kStatusUnavailable;
  }
  Reply(page->second, answered.page_request, status,
        status == kStatusOk ? text : "", false);
}

void HistoryPages::OnHistoryChanged(const char* profile_id, int change) {
  if (!profile_id) {
    return;
  }
  const std::string message =
      WriteJson(Envelope("history_changed").Set("deleted", change == 1));
  // A page's post may remove pages (a host that closes on it): copy first.
  std::vector<Post> posts;
  for (const auto& [id, page] : pages_) {
    if (!page.incognito && page.profile_id == profile_id) {
      posts.push_back(page.post);
    }
  }
  for (const Post& post : posts) {
    post(message);
  }
}

void HistoryPages::Reply(const Page& page,
                         int64_t page_request,
                         int status,
                         std::string_view payload,
                         bool bad_host) {
  // The payload is the framework's text of an object (HistoryPages checked
  // it); it is read and written again, so a whole number loses its ".0".
  base::Value result;
  if (!payload.empty()) {
    if (std::optional<base::Value> read = base::JSONReader::Read(
            payload,
            base::JSON_PARSE_RFC | base::JSON_REPLACE_INVALID_CHARACTERS)) {
      result = std::move(*read);
    }
  }
  base::DictValue message = Envelope("history_reply")
                                .Set("id", JsonNumber(page_request))
                                .Set("status", status)
                                .Set("result", std::move(result));
  if (bad_host) {
    message.Set("reason", "host");
  }
  page.post(WriteJson(message));
}

void HistoryPages::CancelRequestsOf(PageId page) {
  for (auto it = pending_.begin(); it != pending_.end();) {
    if (it->second.page == page) {
      backend_->CancelHistoryRequest(it->second.profile_id, it->first);
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }
}

}  // namespace phi_client
