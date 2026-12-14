// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FRAMEWORK_DRIVER_H_
#define CLIENT_TEST_FRAMEWORK_DRIVER_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/space_model.h"
#include "client/tab_state.h"
#include "client/test/fake_shell_host.h"

namespace phi_client {

// What the framework knows of a Browser when it creates it. The named calls
// of FrameworkDriver fill it for the usual kinds; a test that needs another
// combination writes it out.
struct Birth {
  int64_t window = 0;
  // The RequestBrowser token the creation is for, 0 for a Browser Chromium
  // makes on its own (shell header rule 28).
  uint64_t token = 0;
  // The announced kind (WindowCreation::kind): the request's kind when there
  // is a token, else kUser for a normal Browser (phi_framework_impl.cc
  // DispatchBrowserWindowCreated).
  phi_framework::WindowKind kind = phi_framework::WindowKind::kUser;
  // The profile's basename; a standalone Incognito window has its parent's.
  const char* profile = "Default";
  // Tab restore: the Space the closed window was registered under.
  const char* restored_space = "";
  // Session restore: the previous session's window id, -1 for its stand-in
  // window (WindowCreation::restored_from).
  int32_t restored_from = 0;
  // A standalone Incognito window (shell header rule 50).
  bool standalone_incognito = false;
  // Off the record but not a standalone Incognito window: a Browser of the
  // Incognito Spaces' session (WindowCreation::incognito; rule 50).
  bool off_the_record = false;
  // Undo Close of a whole Phi window (rule 28, version 24): the id the
  // closed window had, the close (SetWindowClose) its entry was recorded
  // under, and whether it was the member that window presented.
  int32_t restored_closed_window = 0;
  const char* close_id = "";
  bool close_front = false;
};

// Plays the framework's side of a Browser's birth for a controller test, in
// the framework's order:
//
//  1. Ask: from inside Browser::Create, when the Browser's widget is made
//     (BrowserNativeWidgetFactory::Create -> CreateHostedNativeWidget,
//     hosted_browser.cc), OnBrowserCreating and immediately after it
//     OnBrowserNeedsShell (rules 12, 28); the shell that answered records the
//     instance once the answer returns, unless the answer is 0
//     (ShellRegistry::AttachInstance; it also refuses a shell the client
//     closed inside its answer, which no test does yet).
//  2. Announce: still inside Browser::Create, after the window exists, the
//     shared ABI's OnBrowserWindowCreated (browser.cc, Browser::Create).
//
// Tasks the client posted meanwhile run later: the test runs them with
// FakeShellHost::RunTasks where its story has the event loop turn. Neither
// the controller nor the host is hidden: the test keeps using both.
class FrameworkDriver {
 public:
  FrameworkDriver(LinuxShellController* controller, FakeShellHost* host)
      : controller_(controller), host_(host) {}
  FrameworkDriver(const FrameworkDriver&) = delete;
  FrameworkDriver& operator=(const FrameworkDriver&) = delete;

  // Announcements go through `delegate` as a WindowCreation (as the
  // framework calls the client) instead of straight to the controller.
  // `delegate` outlives the driver; null: straight to the controller again.
  void AnnounceThrough(phi_framework::PhiFrameworkDelegate* delegate) {
    delegate_ = delegate;
  }

  // A Space instance the controller asked for with RequestBrowser.
  phi_framework::ShellId RequestedBrowser(int64_t window,
                                          uint64_t token,
                                          const char* profile = "Default") {
    return Create({.window = window,
                   .token = token,
                   .kind = phi_framework::WindowKind::kSpace,
                   .profile = profile});
  }
  // A Browser Chromium makes on its own: the startup Browser, Ctrl+N, a link
  // opened in a new window (kUser, no token).
  phi_framework::ShellId ChromiumBrowser(int64_t window,
                                         const char* profile = "Default") {
    return Create({.window = window, .profile = profile});
  }
  // A closed window tab restore brings back, registered under `space`.
  phi_framework::ShellId TabRestoredBrowser(int64_t window,
                                            const char* space,
                                            const char* profile = "Default") {
    return Create(
        {.window = window, .profile = profile, .restored_space = space});
  }
  // A member of a whole Phi window's close that Undo Close brings back:
  // registered under `space`, recorded under `close_id` (rule 28).
  phi_framework::ShellId UndoCloseMember(int64_t window,
                                         const char* space,
                                         const char* close_id,
                                         bool front,
                                         const char* profile = "Default") {
    return Create({.window = window,
                   .profile = profile,
                   .restored_space = space,
                   .close_id = close_id,
                   .close_front = front});
  }
  // A window session restore re-creates: `restored_from` is the previous
  // session's id, -1 for its stand-in window.
  phi_framework::ShellId SessionRestoredBrowser(
      int64_t window,
      int32_t restored_from,
      const char* profile = "Default") {
    return Create(
        {.window = window, .profile = profile, .restored_from = restored_from});
  }
  // A standalone Incognito window (Ctrl+Shift+N, "Open Link in Incognito
  // Window"): Chromium's own, its profile basename its parent's (rule 50).
  phi_framework::ShellId IncognitoBrowser(int64_t window,
                                          const char* profile = "Default") {
    return Create(
        {.window = window, .profile = profile, .standalone_incognito = true});
  }

  // A Browser Chromium makes on its own in the Incognito Spaces' session ("Open
  // Link in New Window" on one of its pages): no token, kUser, announced off
  // the record with its parent's basename (phi_framework_impl.cc:5872-5880).
  phi_framework::ShellId IncognitoSpaceBrowser(int64_t window) {
    return Create({.window = window, .off_the_record = true});
  }
  // The whole birth of any Browser: Ask, then Announce. Returns the client's
  // answer.
  phi_framework::ShellId Create(const Birth& birth) {
    const phi_framework::ShellId shell = Ask(birth);
    Announce(birth);
    return shell;
  }

 private:
  // Step 1.
  phi_framework::ShellId Ask(const Birth& birth) {
    controller_->OnBrowserCreating(
        birth.window, birth.token, birth.restored_space, birth.restored_from,
        birth.standalone_incognito, birth.restored_closed_window,
        birth.close_id, birth.close_front, birth.profile);
    const phi_framework::ShellId shell =
        controller_->OnBrowserNeedsShell(birth.window);
    if (shell != 0) {
      host_->Attach(birth.window, shell);
    }
    return shell;
  }
  // Step 2.
  void Announce(const Birth& birth) {
    if (!delegate_) {
      controller_->OnBrowserWindowCreated(
          birth.window, birth.kind, birth.token, birth.profile,
          birth.standalone_incognito || birth.off_the_record);
      return;
    }
    phi_framework::WindowCreation creation;
    creation.window = phi_framework::WindowId{birth.window};
    creation.kind = birth.kind;
    creation.profile_id = birth.profile;
    creation.incognito = birth.standalone_incognito || birth.off_the_record;
    creation.restored_from = birth.restored_from;
    creation.restored_space_id = birth.restored_space;
    creation.restored_closed_window_id = birth.restored_closed_window;
    creation.window_close_id = birth.close_id;
    creation.is_window_close_front = birth.close_front;
    creation.request_token = phi_framework::RequestToken(birth.token);
    delegate_->OnBrowserWindowCreated(creation);
  }

  LinuxShellController* controller_;
  FakeShellHost* host_;
  phi_framework::PhiFrameworkDelegate* delegate_ = nullptr;
};

// --- Samples the controller tests share -------------------------------------

// The resource lookup of a controller whose page has no files.
inline bool NoResource(std::string_view, std::string_view*) {
  return false;
}

// A Space of `profile`, named "Name <id>".
inline SpaceInfo Space(const char* id, const char* profile = "Default") {
  SpaceInfo info;
  info.id = id;
  info.name = std::string("Name ") + id;
  info.color = "#112233";
  info.profile_id = profile;
  return info;
}

// The same with an icon and a theme, as the Space strip and the menus show
// them.
inline SpaceInfo StyledSpace(const char* id, const char* profile = "Default") {
  SpaceInfo info = Space(id, profile);
  info.icon = "phi:phi-icon-mail";
  info.theme = "mint";
  return info;
}

// Tabs 1-3 titled T1-T3 at https://t<id>/ (tab 2 at `url2`), tab 1 active.
inline TabsSnapshot ThreeTabs(const char* url2 = "https://two/") {
  TabsSnapshot snapshot;
  for (int32_t id = 1; id <= 3; ++id) {
    TabItem tab;
    tab.id = id;
    tab.title = "T" + std::to_string(id);
    tab.url = id == 2 ? url2 : "https://t" + std::to_string(id) + "/";
    tab.active = id == 1;
    snapshot.items.push_back(tab);
  }
  return snapshot;
}

// A WindowSnapshotView over `snapshot`'s strings, as the framework hands one
// to OnWindowChanged (alive for the call only).
class ViewOf {
 public:
  ViewOf(int64_t window, const TabsSnapshot& snapshot) : snapshot_(snapshot) {
    for (const TabItem& item : snapshot_.items) {
      phi_framework::TabSnapshotView tab;
      tab.id = phi_framework::TabId(item.id);
      tab.title = item.title.c_str();
      tab.url = item.url.c_str();
      tab.visible_url = item.visible_url.c_str();
      tab.tag = item.tag.c_str();
      tab.active = item.active;
      tab.loading = item.loading;
      tab.unloaded = item.unloaded;
      tab.audible = item.audible;
      tab.audio_muted = item.muted;
      tab.group_id = item.group_id.c_str();
      tab.split_id = item.split_id.c_str();
      tabs_.push_back(tab);
    }
    for (const TabGroup& group : snapshot_.groups) {
      phi_framework::GroupSnapshotView g;
      g.id = group.id.c_str();
      g.title = group.title.c_str();
      g.color = group.color;
      g.collapsed = group.collapsed;
      groups_.push_back(g);
    }
    for (const TabSplit& split : snapshot_.splits) {
      std::vector<phi_framework::TabId> panes;
      panes.reserve(split.tabs.size());
      for (int32_t pane : split.tabs) {
        panes.emplace_back(pane);
      }
      split_tabs_.push_back(std::move(panes));
    }
    for (size_t i = 0; i < snapshot_.splits.size(); ++i) {
      phi_framework::SplitSnapshotView s;
      s.id = snapshot_.splits[i].id.c_str();
      s.layout = snapshot_.splits[i].horizontal
                     ? phi_framework::SplitLayout::kHorizontal
                     : phi_framework::SplitLayout::kVertical;
      s.tabs = split_tabs_[i].data();
      s.tab_count = split_tabs_[i].size();
      splits_.push_back(s);
    }
    view.window = phi_framework::WindowId{window};
    view.splits = splits_.data();
    view.split_count = splits_.size();
    view.tabs = tabs_.data();
    view.tab_count = tabs_.size();
    view.groups = groups_.data();
    view.group_count = groups_.size();
    view.nav.url = snapshot_.nav.url.c_str();
    view.nav.title = snapshot_.nav.title.c_str();
    view.nav.can_go_back = snapshot_.nav.can_go_back;
    view.nav.can_go_forward = snapshot_.nav.can_go_forward;
    view.nav.loading = snapshot_.nav.loading;
  }
  ViewOf(const ViewOf&) = delete;
  ViewOf& operator=(const ViewOf&) = delete;

  // Marks tab `id` as the Reader View page of `origin` (TabSnapshotView::
  // surface kReader, origin), as the framework's snapshot marks it
  // (phi_framework_impl.cc:986-991).
  void MarkReader(int32_t id, int32_t origin) {
    for (phi_framework::TabSnapshotView& tab : tabs_) {
      if (tab.id.value == id) {
        tab.surface = phi_framework::TabSurface::kReader;
        tab.origin = phi_framework::TabId(origin);
      }
    }
  }

  // Gives tab `id` the page colour `argb` (TabSnapshotView::has_page_color,
  // page_color_argb), as the framework's snapshot carries it.
  void SetPageColor(int32_t id, uint32_t argb) {
    for (phi_framework::TabSnapshotView& tab : tabs_) {
      if (tab.id.value == id) {
        tab.has_page_color = true;
        tab.page_color_argb = argb;
      }
    }
  }

  phi_framework::WindowSnapshotView view;

 private:
  TabsSnapshot snapshot_;
  std::vector<phi_framework::TabSnapshotView> tabs_;
  std::vector<phi_framework::GroupSnapshotView> groups_;
  std::vector<std::vector<phi_framework::TabId>> split_tabs_;
  std::vector<phi_framework::SplitSnapshotView> splits_;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FRAMEWORK_DRIVER_H_
