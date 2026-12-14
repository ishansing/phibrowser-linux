// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TAB_MODEL_H_
#define CLIENT_TAB_MODEL_H_

#include <cstdint>
#include <map>
#include <string>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"

namespace phi_client {

// The tab list of the window the shell presents, with the favicon revision of
// each tab. A revision is an integer that changes when the tab's favicon
// pixels do (hash of the BGRA bytes, TabItem::favicon), 0 while the framework
// has none; the page asks for the PNG by `/favicon/<id>/<revision>.png`. The
// pixels are read only when needed, so a title change does not touch them:
// kFaviconReady and kBulk (and a first Load) read every tab's favicon, any
// other reason only the tabs that are new, whose url changed or that have
// none yet.
class TabModel {
 public:
  // `backend` outlives the model; null means no tabs at all.
  void SetBackend(TabBackend* backend) { backend_ = backend; }

  // Whether the window presents an Incognito Space: its new tab pages are
  // then named as Mac names them (NameIncognitoNewTabs). Set before the Load
  // or Apply it applies to.
  void SetIncognitoSpace(bool incognito_space) {
    incognito_space_ = incognito_space;
  }
  // Whether the window shows an off-the-record Browser (an incognito Phi
  // window or an Incognito Space): its downloads tabs keep Chromium's title
  // (NameDownloadsTabs). Set before the Load or Apply it applies to.
  void SetOffTheRecord(bool off_the_record) {
    off_the_record_ = off_the_record;
  }

  // The window the state is of, 0 for none.
  int64_t window() const { return window_; }
  const TabsSnapshot& state() const { return state_; }

  // No window, no tabs, no favicon pixels memory (the revisions go on).
  void Clear();
  // Makes `window` (> 0) the window of the model and reads its state with the
  // backend's Snapshot (an unknown window or no backend: an empty list).
  // Window 0 is Clear.
  void Load(int64_t window);
  // `snapshot` is the new state of `window` (a copy of what
  // OnWindowChanged delivered). A different window than the model's starts
  // over as in Load. The backend may call back into the model while favicons
  // are read; the newer call then wins and this one changes nothing.
  void Apply(int64_t window,
             TabsSnapshot snapshot,
             phi_framework::WindowChangeReason reason);
  // A page colour change of `window` (WindowChangeReason::kPageColor,
  // "nothing structural"): the nav's colour becomes `page_color`
  // (ActivePageColor), nothing else is read. Another window: nothing.
  void SetPageColor(int64_t window, const std::string& page_color);

 private:
  struct Favicon {
    std::string url;    // The page url the pixels were read for.
    uint64_t hash = 0;  // Of the pixels and their size.
    bool present = false;
    uint32_t counter = 0;  // Bumped per change; never reused for a tab.
  };

  TabBackend* backend_ = nullptr;
  int64_t window_ = 0;
  bool incognito_space_ = false;
  bool off_the_record_ = false;
  TabsSnapshot state_;
  std::map<int32_t, Favicon> favicons_;
  // The highest revision given to a tab whose memory was dropped (another
  // window presented, Clear). Revisions are names of cached images in the
  // page, so a tab never counts from 1 again.
  std::map<int32_t, uint32_t> retired_;
  uint64_t generation_ = 0;

  void RetireFavicons();
};

}  // namespace phi_client

#endif  // CLIENT_TAB_MODEL_H_
