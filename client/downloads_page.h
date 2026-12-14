// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DOWNLOADS_PAGE_H_
#define CLIENT_DOWNLOADS_PAGE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "client/default_browser.h"

namespace phi_client {

// One profile as the downloads page lists it in its filter.
struct DownloadsProfile {
  std::string id;    // the on-disk basename
  std::string name;  // the display name
};

// What the downloads page needs of the browser, so that DownloadsPages can be
// tested without it: the downloads of regular profiles by id (the Linux
// shell interface's rule 60) and the profile list. UI thread.
class ProfileDownloadsBackend {
 public:
  virtual ~ProfileDownloadsBackend() = default;
  // Starts reading the downloads of the profiles named by `profile_ids_json`
  // (a JSON array of strings). A request id (> 0) answered once through
  // DownloadsPages::OnProfileDownloadsReply; 0 when nothing was started.
  virtual int64_t Query(const std::string& profile_ids_json) = 0;
  // Performs `verb` on the download `guid` of `profile_id`; false when it
  // was refused. What changes comes back as events.
  virtual bool Act(const std::string& profile_id,
                   const std::string& guid,
                   const std::string& verb) = 0;
  // Every profile the user can pick, in the list's order.
  virtual std::vector<DownloadsProfile> Profiles() = 0;
};

// Whether a file is at `path`. Blocks: called off the UI thread.
using FileCheck = std::function<bool(const std::string& path)>;

// The real check: stat(2) finds something at `path` (Mac FileManager.
// fileExists(atPath:), DownloadsManager.swift:435).
bool PathExists(const std::string& path);

// The client's half of the downloads page (chrome://phi-shell/downloads.html):
// the data channel between each open page and the downloads of the regular
// profiles, as Mac's All Downloads list (AllDownloadsListView.swift) with its
// aggregate DownloadsManager (DownloadsManager(profileIds:),
// DownloadsManager.swift:273-290). It does not know how a page is hosted:
// the host adds a page with an id of its own and a way to post a message to
// it, passes on what the page sends, and removes the page when it is gone.
// The messages are listed in protocol/README.md, "Downloads page".
//
// The page keeps the list; the client forwards the page's queries, answers
// each to the page that asked with the page's own request number, passes
// every download event to every page (the page keeps those of the profiles
// it shows, DownloadsManager.swift:279-280), and checks the shape of an
// action before it reaches the backend.
//
// After each answer the files of the completed downloads that claim they can
// be shown in a folder are checked on disk, off the UI thread, and a missing
// one is answered as neither showable nor openable (Mac
// checkCompletedFilesExistence, DownloadsManager.swift:423-446).
//
// A page of an off-the-record Browser never shows this list: such a page is
// told no profiles, its queries are answered with every asked id failed and
// reach no backend, its actions are dropped and it gets no events.
class DownloadsPages {
 public:
  using PageId = int64_t;
  using Post = std::function<void(const std::string& json)>;

  // `off_ui` runs the file checks; `exists` is the check it runs.
  DownloadsPages(ProfileDownloadsBackend* backend,
                 OffUiThread off_ui,
                 FileCheck exists);
  DownloadsPages(const DownloadsPages&) = delete;
  DownloadsPages& operator=(const DownloadsPages&) = delete;
  ~DownloadsPages();

  // A page of a Browser (`off_the_record`: an off-the-record one). Replaces
  // a page with the same id. `post` reaches the page until it is removed.
  void AddPage(PageId page, bool off_the_record, Post post);
  // The page is gone: its answers and every later message for it are
  // dropped.
  void RemovePage(PageId page);

  // The page said chrome.send('ready') (it may say so again after a
  // reload): what it asked before is forgotten, and it is told the profiles
  // as they are now (Mac reads them on appear, AllDownloadsListView.swift:
  // 93, :186-189).
  void OnPageReady(PageId page);
  // A message the page sent (chrome.send('phi', [json])). What is not one
  // of the page's messages is dropped.
  void OnPageMessage(PageId page, std::string_view json);

  // The profile list changed: every page that said ready is told the
  // profiles again (AllDownloadsListView.swift:94-102).
  void OnProfilesChanged();
  // PhiLinuxShellDelegate::OnProfileDownloadsReply.
  void OnProfileDownloadsReply(int64_t request_id,
                               const char* items_json,
                               const char* failed_profile_ids_json);
  // PhiLinuxShellDelegate::OnProfileDownloadEvent.
  void OnProfileDownloadEvent(const char* profile_id,
                              const char* guid,
                              int32_t event,
                              const char* item_json);

  bool HasPage(PageId page) const { return pages_.count(page) != 0; }

 private:
  struct Page {
    bool off_the_record = false;
    bool ready = false;
    // New at every ready: answers to what was asked before are dropped.
    int64_t generation = 0;
    Post post;
  };
  // A query the backend is answering: for which page and which of the
  // page's own request numbers.
  struct Pending {
    PageId page = 0;
    int64_t generation = 0;
    int64_t page_request = 0;
    std::vector<std::string> profile_ids;
  };

  void PostProfiles(const Page& page);
  // Posts `message` to `page` when it is still the page that asked.
  void Answer(const Pending& asked, const std::string& message);
  std::vector<Post> ReadyPosts() const;

  ProfileDownloadsBackend* const backend_;
  const OffUiThread off_ui_;
  const FileCheck exists_;
  std::map<PageId, Page> pages_;
  std::map<int64_t, Pending> pending_;
  int64_t generations_ = 0;
  // Tells a file check that comes back late whether this object is still
  // there.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_DOWNLOADS_PAGE_H_
