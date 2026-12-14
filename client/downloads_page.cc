// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/downloads_page.h"

#include <sys/stat.h>

#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "client/default_browser.h"
#include "client/downloads_page_json.h"

namespace phi_client {

bool PathExists(const std::string& path) {
  struct stat info{};
  return stat(path.c_str(), &info) == 0;
}

DownloadsPages::DownloadsPages(ProfileDownloadsBackend* backend,
                               OffUiThread off_ui,
                               FileCheck exists)
    : backend_(backend),
      off_ui_(std::move(off_ui)),
      exists_(std::move(exists)) {}

DownloadsPages::~DownloadsPages() {
  *alive_ = false;
}

void DownloadsPages::AddPage(PageId page, bool off_the_record, Post post) {
  RemovePage(page);
  pages_[page] = Page{off_the_record, false, ++generations_, std::move(post)};
}

void DownloadsPages::RemovePage(PageId page) {
  pages_.erase(page);
  for (auto it = pending_.begin(); it != pending_.end();) {
    it = it->second.page == page ? pending_.erase(it) : std::next(it);
  }
}

void DownloadsPages::OnPageReady(PageId page) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  // A reloaded page forgets what it asked: so does the client. There is no
  // cancel call (rule 60): the answers are dropped when they come.
  it->second.ready = true;
  // One counter for all pages: a page id used again never meets the
  // answers of the page that had it before.
  it->second.generation = ++generations_;
  PostProfiles(it->second);
}

void DownloadsPages::OnPageMessage(PageId page, std::string_view json) {
  const auto it = pages_.find(page);
  if (it == pages_.end()) {
    return;
  }
  std::optional<DownloadsPageMessage> message = ParseDownloadsPageMessage(json);
  if (!message) {
    return;
  }
  Page& target = it->second;
  if (message->type == DownloadsPageMessage::Type::kAction) {
    if (!target.off_the_record) {
      backend_->Act(message->profile_id, message->guid, message->action);
    }
    return;
  }
  Pending asked{page, target.generation, message->request,
                std::move(message->profile_ids)};
  const int64_t id = target.off_the_record
                         ? 0
                         : backend_->Query(ProfileIdsJson(asked.profile_ids));
  if (id <= 0) {
    // Nothing will answer: loading ends with every asked profile failed.
    Answer(asked, DownloadsReplyMessage(asked.page_request, "", "", {},
                                        asked.profile_ids));
    return;
  }
  pending_[id] = std::move(asked);
}

void DownloadsPages::OnProfilesChanged() {
  const std::string message = DownloadsProfilesMessage(backend_->Profiles());
  for (const Post& post : ReadyPosts()) {
    post(message);
  }
}

void DownloadsPages::OnProfileDownloadsReply(int64_t request_id,
                                             const char* items_json,
                                             const char* failed_json) {
  const auto it = pending_.find(request_id);
  if (it == pending_.end()) {
    return;
  }
  Pending asked = std::move(it->second);
  pending_.erase(it);
  std::string items = items_json ? items_json : "";
  std::string failed = failed_json ? failed_json : "";
  std::vector<std::string> paths = CompletedFilePaths(items);
  auto missing = std::make_shared<std::set<std::string>>();
  std::function<void()> work = [paths = std::move(paths), missing,
                                exists = exists_] {
    for (const std::string& path : paths) {
      if (!exists(path)) {
        missing->insert(path);
      }
    }
  };
  std::function<void()> done =
      [this, alive = std::weak_ptr<bool>(alive_), asked = std::move(asked),
       items = std::move(items), failed = std::move(failed), missing] {
        const std::shared_ptr<bool> still = alive.lock();
        if (!still || !*still) {
          return;
        }
        Answer(asked, DownloadsReplyMessage(asked.page_request, items, failed,
                                            *missing, asked.profile_ids));
      };
  off_ui_(std::move(work), std::move(done));
}

void DownloadsPages::OnProfileDownloadEvent(const char* profile_id,
                                            const char* guid,
                                            int32_t event,
                                            const char* item_json) {
  if (!profile_id || !guid) {
    return;
  }
  const std::optional<std::string> message = DownloadsEventMessage(
      profile_id, guid, event, item_json ? item_json : "");
  if (!message) {
    return;
  }
  for (const Post& post : ReadyPosts()) {
    post(*message);
  }
}

void DownloadsPages::PostProfiles(const Page& page) {
  if (page.off_the_record) {
    return;
  }
  page.post(DownloadsProfilesMessage(backend_->Profiles()));
}

void DownloadsPages::Answer(const Pending& asked, const std::string& message) {
  const auto it = pages_.find(asked.page);
  if (it == pages_.end() || it->second.generation != asked.generation) {
    return;
  }
  it->second.post(message);
}

std::vector<DownloadsPages::Post> DownloadsPages::ReadyPosts() const {
  // A page's post may remove pages (a host that closes on it): copy first.
  std::vector<Post> posts;
  for (const auto& [id, page] : pages_) {
    if (page.ready && !page.off_the_record) {
      posts.push_back(page.post);
    }
  }
  return posts;
}

}  // namespace phi_client
