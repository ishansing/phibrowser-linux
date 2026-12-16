// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/content_blocking.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "client/content_blocking_state.h"
#include "client/json_write.h"

namespace phi_client {

namespace {

void Tell(const std::vector<ContentBlocking::Done>& askers,
          bool ok,
          const std::string& text) {
  for (const ContentBlocking::Done& done : askers) {
    if (done) {
      done(ok, text);
    }
  }
}

}  // namespace

ContentBlocking::ContentBlocking(Post post) : post_(std::move(post)) {}

ContentBlocking::~ContentBlocking() = default;

void ContentBlocking::SetBackend(ContentBlockingBackend* backend) {
  if (backend == backend_) {
    return;
  }
  backend_ = backend;
  pending_.clear();
  // The answers these downloads wait for will not come.
  for (auto& [id, profile] : profiles_) {
    profile.answered.clear();
    for (const auto& [download, lists] : profile.downloads) {
      Refuse({EndDownload(id, download)});
    }
  }
  // A profile without a state is read when it is asked for again.
  std::erase_if(profiles_,
                [](const auto& entry) { return !entry.second.read; });
  for (auto& [id, profile] : profiles_) {
    profile.reading = false;
    profile.again = false;
    profile.waiting.clear();
  }
}

void ContentBlocking::AddObserver(ContentBlockingObserver* observer) {
  observers_.push_back(observer);
}

void ContentBlocking::RemoveObserver(ContentBlockingObserver* observer) {
  std::erase(observers_, observer);
}

const ContentBlockingState* ContentBlocking::State(
    const std::string& profile_id) {
  const auto profile = profiles_.find(profile_id);
  if (profile == profiles_.end()) {
    if (backend_) {
      Read(profile_id);
    }
    return nullptr;
  }
  const std::optional<ContentBlockingState>& state = profile->second.shown;
  return state ? &*state : nullptr;
}

void ContentBlocking::Refresh(const std::string& profile_id, Done done) {
  if (!backend_) {
    Refuse({std::move(done)});
    return;
  }
  profiles_[profile_id].waiting.push_back(std::move(done));
  Read(profile_id);
}

void ContentBlocking::SetCategory(const std::string& profile_id,
                                  ContentBlockingCategory category,
                                  bool enabled,
                                  Done done) {
  Started(profile_id,
          backend_ ? backend_->SetContentBlockingCategory(profile_id, category,
                                                          enabled)
                   : 0,
          std::move(done));
}

void ContentBlocking::SetList(const std::string& profile_id,
                              const std::string& list_id,
                              bool checked,
                              Done done) {
  Started(profile_id,
          backend_
              ? backend_->SetContentBlockingList(profile_id, list_id, checked)
              : 0,
          std::move(done));
}

void ContentBlocking::AddCustomList(const std::string& profile_id,
                                    const std::string& name,
                                    const std::string& url,
                                    const std::string& rules,
                                    Done done) {
  Started(profile_id,
          backend_ ? backend_->AddContentBlockingCustomList(profile_id, name,
                                                            url, rules)
                   : 0,
          std::move(done));
}

void ContentBlocking::RemoveCustomList(const std::string& profile_id,
                                       const std::string& list_id,
                                       Done done) {
  Started(profile_id,
          backend_
              ? backend_->RemoveContentBlockingCustomList(profile_id, list_id)
              : 0,
          std::move(done));
}

void ContentBlocking::DownloadLists(const std::string& profile_id,
                                    const std::vector<std::string>& list_ids,
                                    Done done) {
  base::ListValue ids;
  for (const std::string& id : list_ids) {
    ids.Append(id);
  }
  const int64_t request_id = backend_ ? backend_->DownloadContentBlockingLists(
                                            profile_id, WriteJson(ids))
                                      : 0;
  const auto profile = profiles_.find(profile_id);
  if (profile == profiles_.end() || !profile->second.read) {
    Started(profile_id, request_id, std::move(done));  // Nothing to show it on.
    return;
  }
  const int download = ++last_download_;
  profile->second.downloads[download] = list_ids;
  if (request_id > 0) {
    Started(profile_id, request_id, std::move(done));
    pending_[request_id].downloads = {download};
  } else {
    Refuse({EndDownload(profile_id, download), std::move(done)});
  }
  Show(profile_id);
}

void ContentBlocking::OnReply(int64_t request_id,
                              bool success,
                              const char* payload) {
  const auto found = pending_.find(request_id);
  if (found == pending_.end()) {
    return;
  }
  const Pending pending = std::move(found->second);
  pending_.erase(found);
  std::string text = payload ? payload : "";
  if (!pending.read) {
    std::vector<int>& answered = profiles_[pending.profile_id].answered;
    answered.insert(answered.end(), pending.downloads.begin(),
                    pending.downloads.end());
    Read(pending.profile_id);
    Tell(pending.done, success, text);
    return;
  }
  Profile& profile = profiles_[pending.profile_id];
  profile.reading = false;
  for (const int download : pending.downloads) {
    profile.downloads.erase(download);
  }
  if (success) {
    std::optional<ContentBlockingState> state = ParseContentBlockingState(text);
    success = state.has_value();
    text = success ? "" : kUnreadable;
    if (success) {
      profile.read = std::move(state);
    }
  }
  if (profile.again) {
    Read(pending.profile_id);
  }
  Show(pending.profile_id);
  Tell(pending.done, success, text);
}

void ContentBlocking::OnChanged(const char* profile_id) {
  if (backend_ && profile_id && profiles_.contains(profile_id)) {
    Read(profile_id);
  }
}

void ContentBlocking::Read(const std::string& profile_id) {
  Profile& profile = profiles_[profile_id];
  if (profile.reading) {
    profile.again = true;
    return;
  }
  profile.again = false;
  std::vector<Done> done = std::move(profile.waiting);
  profile.waiting.clear();
  std::vector<int> downloads = std::move(profile.answered);
  profile.answered.clear();
  const int64_t request_id =
      backend_->RequestContentBlockingSettings(profile_id);
  if (request_id <= 0) {
    for (const int download : downloads) {
      done.push_back(EndDownload(profile_id, download));
    }
    Refuse(std::move(done));
    return;
  }
  profile.reading = true;
  pending_[request_id] =
      Pending{profile_id, /*read=*/true, std::move(done), std::move(downloads)};
}

void ContentBlocking::Started(const std::string& profile_id,
                              int64_t request_id,
                              Done done) {
  if (request_id <= 0) {
    Refuse({std::move(done)});
    return;
  }
  pending_[request_id] =
      Pending{profile_id, /*read=*/false, {std::move(done)}, {}};
}

void ContentBlocking::Refuse(std::vector<Done> done) {
  post_([alive = std::weak_ptr<bool>(alive_), done = std::move(done)] {
    if (!alive.expired()) {
      Tell(done, false, kUnavailable);
    }
  });
}

ContentBlocking::Done ContentBlocking::EndDownload(
    const std::string& profile_id,
    int download) {
  return [this, profile_id, download](bool, const std::string&) {
    profiles_[profile_id].downloads.erase(download);
    Show(profile_id);
  };
}

void ContentBlocking::Show(const std::string& profile_id) {
  Profile& profile = profiles_[profile_id];
  std::optional<ContentBlockingState> shown = profile.read;
  if (shown) {
    for (const auto& [download, ids] : profile.downloads) {
      for (ContentBlockingList& list : shown->lists) {
        if (std::ranges::find(ids, list.id) != ids.end()) {
          list.downloading = true;
          list.last_error.clear();
        }
      }
    }
  }
  if (shown != profile.shown) {
    profile.shown = std::move(shown);
    Notify(profile_id);
  }
}

void ContentBlocking::Notify(const std::string& profile_id) {
  // A copy: an observer may remove itself or another one.
  const std::vector<ContentBlockingObserver*> observers = observers_;
  for (ContentBlockingObserver* observer : observers) {
    if (std::ranges::find(observers_, observer) != observers_.end()) {
      observer->OnContentBlockingStateChanged(profile_id);
    }
  }
}

}  // namespace phi_client
