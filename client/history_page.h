// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_HISTORY_PAGE_H_
#define CLIENT_HISTORY_PAGE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "client/history_page_json.h"

namespace phi_client {

// The framework's native History calls (phi_framework_api.h, PHI-2287,
// ABI 12) that the History page needs, so that HistoryPages can be tested
// without the framework. UI thread.
class HistoryBackend {
 public:
  virtual ~HistoryBackend() = default;
  // PhiFramework::QueryHistory: a request id (> 0) answered once through
  // HistoryPages::OnHistoryReply; 0 when nothing was started.
  virtual int64_t QueryHistory(const std::string& profile_id,
                               const std::string& query_json) = 0;
  // PhiFramework::CancelHistoryRequest.
  virtual void CancelHistoryRequest(const std::string& profile_id,
                                    int64_t request_id) = 0;
  // PhiFramework::NormalizeHistoryHost: "" when `input` is unusable.
  virtual std::string NormalizeHistoryHost(const std::string& input) = 0;
  // PhiFramework::DeleteHistoryVisits and ExistingHistoryVisits: `ids_json`
  // is a JSON array of at most 500 visit ids. A request id answered as
  // QueryHistory's; 0 when nothing was started.
  virtual int64_t DeleteHistoryVisits(const std::string& profile_id,
                                      const std::string& ids_json) = 0;
  virtual int64_t ExistingHistoryVisits(const std::string& profile_id,
                                        const std::string& ids_json) = 0;
  // PhiFramework::ClearHistoryData: `period` 0 to 4 (last hour to all time),
  // with `include_site_data` also cookies, site data and cached files. A
  // request id answered as QueryHistory's, with an empty payload; 0 when
  // nothing was started.
  virtual int64_t ClearHistoryData(const std::string& profile_id,
                                   int period,
                                   bool include_site_data) = 0;
};

// Whether the History page may open `url` (Mac historyURLIsSafe,
// HistoryTypes.swift:299-302): a file address, or an http or https one with
// a host.
bool HistoryUrlIsSafe(std::string_view url);

// The client's half of the History page (chrome://phi-shell/history.html):
// the data channel between each open page and the framework's
// history of the profile of the window the page belongs to. It does not
// know how a page is hosted (a page panel): the host
// adds a page with an id of its own and a way to post a message to it,
// passes on what the page sends, and removes the page when it is gone.
// The messages are listed in protocol/README.md, "History page".
//
// Mac: the page reads the window's profile (NativeHistoryViewController.
// swift:22-37), follows a profile change (:35-37) and refreshes on
// historyChangedForProfile for that profile only (:38-44). An Incognito
// window never shows the page (WebContentViewController.
// swift:1928-1931); because the framework answers an Incognito window's
// profile id with the regular profile's history (seen in a probe), every
// query of such a page is answered here with status 1 (invalid profile),
// the framework's own status for an off-the-record profile.
class HistoryPages {
 public:
  using PageId = int64_t;
  using Post = std::function<void(const std::string& json)>;
  // Asks the user to confirm deleting `count` visits of the page; the answer
  // comes back through OnDeleteConfirmed with `page_request`. Must answer
  // (false) when it cannot ask.
  using Confirm = std::function<void(int count, int64_t page_request)>;

  // How the host opens a page's visits for the user. Either may be empty:
  // the page then opens nothing that way.
  struct Opener {
    // Loads `url` in the page's own tab (Mac openInCurrentTab,
    // NativeHistoryModel.swift:550-557): no answer.
    std::function<void(const std::string& url)> here;
    // Opens `pages` in new tabs (Mac openTabs, NativeHistoryViewController.
    // swift:114-116): the indices of the pages that opened. May re-enter.
    std::function<std::vector<int>(const std::vector<HistoryOpenPage>& pages)>
        tabs;
    // Opens `urls` in one new window (Mac openURLs(inNewWindow:),
    // NativeHistoryViewController.swift:120-123): no answer.
    std::function<void(const std::vector<std::string>& urls)> window;
  };

  explicit HistoryPages(HistoryBackend* backend);
  HistoryPages(const HistoryPages&) = delete;
  HistoryPages& operator=(const HistoryPages&) = delete;
  ~HistoryPages();

  // A page of a window of `profile_id` (`incognito`: an Incognito window).
  // Replaces a page with the same id. `post` reaches the page until it is
  // removed.
  void AddPage(PageId page,
               const std::string& profile_id,
               bool incognito,
               Post post,
               Confirm confirm = nullptr,
               Opener opener = {});
  // The page is gone: its running requests are cancelled and their replies,
  // and every later message for it, dropped.
  void RemovePage(PageId page);
  // The page's window now shows another profile (or became, or stopped
  // being, an Incognito window). Running requests are cancelled; the page
  // is told to start again (Mac NativeHistoryModel.setProfile,
  // NativeHistoryModel.swift:210-218). Nothing when nothing changed.
  void SetPageProfile(PageId page,
                      const std::string& profile_id,
                      bool incognito);

  // The page said chrome.send('ready') (it may say so again after a
  // reload): it is told its profile, and starts querying.
  void OnPageReady(PageId page);
  // A favicon the page's rows ask for may have arrived, or the page is
  // ready: the page is told `page`, the id that names it in its icon paths
  // (/historyicon/<page>/...), and asks again for the rows still without an
  // icon. Nothing for an Incognito window's page (it lists nothing) or a
  // page it does not hold.
  void OnIconsReady(PageId page);
  // A message the page sent (chrome.send('phi', [json])). What is not one
  // of the page's messages is dropped.
  void OnPageMessage(PageId page, std::string_view json);

  // The user answered the confirmation `page_request` of `page` (Mac
  // NativeHistoryViewController.swift:74-96). Nothing when the page is gone.
  void OnDeleteConfirmed(PageId page, int64_t page_request, bool confirmed);

  // PhiFrameworkDelegate::OnHistoryReply.
  void OnHistoryReply(int64_t request_id, int status, const char* payload);
  // PhiFrameworkDelegate::OnHistoryChanged: told to the pages of that
  // profile, never to an Incognito window's.
  void OnHistoryChanged(const char* profile_id, int change);

  bool HasPage(PageId page) const { return pages_.count(page) != 0; }

 private:
  struct Page {
    std::string profile_id;
    bool incognito = false;
    Post post;
    Confirm confirm;
    Opener opener;
  };
  // A request the framework is answering: for which page and which of the
  // page's own request ids.
  struct Pending {
    PageId page = 0;
    int64_t page_request = 0;
    std::string profile_id;
    // A ClearHistoryData: its answer has no payload.
    bool clear = false;
  };

  void Reply(const Page& page,
             int64_t page_request,
             int status,
             std::string_view payload,
             bool bad_host);
  // The framework's `request_id` for `page_request` of `page` (<= 0: it
  // started nothing, the page is answered unavailable).
  void Started(PageId page,
               const Page& target,
               int64_t page_request,
               int64_t request_id,
               bool clear = false);
  void CancelRequestsOf(PageId page);
  // A history_open_here, history_open_tabs or history_open_window of
  // `page`, checked again here.
  void Open(PageId page, const HistoryPageRequest& request);

  HistoryBackend* const backend_;
  std::map<PageId, Page> pages_;
  std::map<int64_t, Pending> pending_;
};

}  // namespace phi_client

#endif  // CLIENT_HISTORY_PAGE_H_
