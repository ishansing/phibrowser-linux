// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/downloads_ui.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/download_indicator.h"
#include "client/downloads_model.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"

namespace phi_client {

namespace {

// The least gap between the popup and the client area's edge (the page's
// placeMenu margin, ui/src/overlay/place.ts EDGE_MARGIN).
constexpr int kEdge = 8;

}  // namespace

DownloadsUi::DownloadsUi(ShellFeatureHost& host) : host_(host) {}

DownloadsUi::WindowDownloads* DownloadsUi::Find(phi_framework::ShellId shell) {
  if (!host_.HasWindow(shell)) {
    return nullptr;
  }
  return &windows_[shell];
}

void DownloadsUi::ForgetWindow(phi_framework::ShellId shell) {
  windows_.erase(shell);
}

std::vector<DownloadRow> DownloadsUi::ReadRows(int64_t presented) {
  if (!source_ || presented == 0) {
    return {};
  }
  return ReadDownloads(*source_, presented);
}

void DownloadsUi::AskForDownloads(phi_framework::ShellId shell) {
  if (!Find(shell)) {
    return;
  }
  host_.PostToShellPage(shell, MakeOpenDownloadsMessage());
}

void DownloadsUi::OpenDownloads(phi_framework::ShellId shell,
                                const PageAction& anchor) {
  WindowDownloads* state = Find(shell);
  if (!state || host_.Overlay().DownloadsOpen(shell)) {
    return;
  }
  const OverlayRect box = {anchor.x, anchor.y, anchor.width, anchor.height};
  if (anchor.footer) {
    state->footer = box;
  } else {
    host_.SetMoreButton(shell, box);
  }
  state->at_footer = anchor.footer;
  state->pressed_more = false;
  state->more_toggle = false;
  state->pressed_footer = false;
  state->footer_toggle = false;
  // Its left edge on the button's (Windows phi_downloads_popover.cc,
  // kAbove), 2 from it, and kept kEdge inside the client area, as the page
  // placed it while the popup covered the client area (place.ts
  // EDGE_MARGIN).
  DownloadsPanelSpec panel;
  panel.x =
      std::max(kEdge, std::min(anchor.x, anchor.view_width - kEdge -
                                             OverlayManager::kDownloadsWidth));
  if (anchor.footer) {
    // Above the footer's button (Mac SidebarBottomBar.swift:360-364,
    // preferredEdge .maxY), Mac's 317 high whatever its rows (:307), so its
    // bottom edge stays on the button while rows come and go, or the room
    // above when that is less (the list scrolls inside).
    const int bottom = anchor.y - 2;
    panel.max_height = std::max(
        0, std::min(OverlayManager::kDownloadsMaxHeight, bottom - kEdge));
    panel.y = bottom - panel.max_height;
    panel.fill = true;
  } else {
    // Under the "..." button; the room below is the most it may be high.
    panel.y = std::max(kEdge, anchor.y + anchor.height + 2);
    panel.max_height = std::max(0, anchor.view_height - kEdge - panel.y);
  }
  // Mac reads the list each time the popup appears
  // (DownloadsListView.swift:29-31).
  panel.rows_json = DownloadRowsJson(ReadRows(host_.PresentedBrowser(shell)));
  host_.Overlay().OpenDownloads(
      shell, std::move(panel),
      [this, shell](const OverlayResult& result) {
        OnDownloadsResult(shell, result);
      },
      {[this](phi_framework::ShellId on_shell, uint32_t download,
              const std::string& action) {
        OnDownloadAction(on_shell, download, action);
      }});
}

void DownloadsUi::OnFooterButton(phi_framework::ShellId shell,
                                 const PageAction& anchor) {
  WindowDownloads* state = Find(shell);
  if (!state) {
    return;
  }
  if (state->footer_toggle) {
    state->footer_toggle = false;
    return;  // The click that closed the popup (Mac's button toggles).
  }
  PageAction at = anchor;
  at.footer = true;
  OpenDownloads(shell, at);
}

void DownloadsUi::NotePress(phi_framework::ShellId shell,
                            int32_t x,
                            int32_t y) {
  WindowDownloads* state = Find(shell);
  if (!state) {
    return;
  }
  const auto inside = [x, y](const OverlayRect& box) {
    return x >= box.x && x < box.x + box.width && y >= box.y &&
           y < box.y + box.height;
  };
  // Only the button the popup hangs from toggles it; a press on the other
  // is that button's own (Mac's .transient popover: the closing press
  // reaches what is below).
  const bool open = host_.Overlay().DownloadsOpen(shell);
  state->pressed_more =
      open && !state->at_footer && inside(host_.MoreButton(shell));
  state->pressed_footer = open && state->at_footer && inside(state->footer);
}

void DownloadsUi::OnMorePress(phi_framework::ShellId shell, bool left) {
  WindowDownloads* state = Find(shell);
  if (!state) {
    return;
  }
  // The framework's report of a press comes before the page's (rule 43:
  // from a later task; the page answers after it got the press), so this is
  // the same press when `pressed_more` is set. A right or middle press
  // clicks nothing, so it arms nothing (a click from the keyboard, which
  // has no press, then opens the menu).
  state->more_toggle = state->pressed_more && left;
  state->pressed_more = false;
}

void DownloadsUi::OnFooterPress(phi_framework::ShellId shell, bool left) {
  WindowDownloads* state = Find(shell);
  if (!state) {
    return;
  }
  // As OnMorePress.
  state->footer_toggle = state->pressed_footer && left;
  state->pressed_footer = false;
}

bool DownloadsUi::TakeMoreToggle(phi_framework::ShellId shell) {
  WindowDownloads* state = Find(shell);
  if (!state || !state->more_toggle) {
    return false;
  }
  state->more_toggle = false;
  return true;
}

void DownloadsUi::OnDownloadsResult(phi_framework::ShellId shell,
                                    const OverlayResult& result) {
  const int64_t presented = host_.PresentedBrowser(shell);
  if (!Find(shell) || result.kind != OverlayResult::Kind::kButton ||
      result.id != "page" || presented == 0) {
    return;
  }
  // The downloads page, as the menu rows show it. Linux differs: Mac's
  // footer opens its Library's downloads section (SidebarBottomBar.swift:
  // 346-352), which Linux does not build.
  host_.ShowDownloads(shell, presented);
}

void DownloadsUi::OnDownloadAction(phi_framework::ShellId shell,
                                   uint32_t download,
                                   const std::string& action) {
  if (!Find(shell)) {
    return;
  }
  ActOnDownload(shell, download, action, ActionAllowed);
}

bool DownloadsUi::ActOnDownload(phi_framework::ShellId shell,
                                uint32_t download,
                                const std::string& action,
                                bool (*allowed)(const DownloadRow&,
                                                const std::string&)) {
  if (!source_) {
    return false;
  }
  // Checked against the row as it is now: it may have changed state since
  // the page drew it.
  for (const DownloadRow& row : ReadRows(host_.PresentedBrowser(shell))) {
    if (row.id == download) {
      if (!allowed(row, action)) {
        return false;
      }
      // Asked again: the read may have re-entered (ADR 0001).
      source_->Act(host_.PresentedBrowser(shell), download,
                   FrameworkVerb(action).c_str());
      return true;
    }
  }
  return false;
}

void DownloadsUi::OnToastAction(phi_framework::ShellId shell,
                                uint32_t download,
                                const std::string& action) {
  WindowDownloads* state = Find(shell);
  if (!state || !state->living.Has(download)) {
    return;
  }
  const bool done = ActOnDownload(shell, download, action, ToastActionAllowed);
  state = Find(shell);
  // Cancelling and discarding take the toast with them
  // (LivingDownloadsListView.swift:195-198,211-214).
  if (done && state && (action == "cancel" || action == "discard") &&
      state->living.Dismiss(download)) {
    PostToasts(shell, *state);
  }
}

void DownloadsUi::OnBrowserPresented(phi_framework::ShellId shell) {
  const int64_t presented = host_.PresentedBrowser(shell);
  if (!Find(shell) || !source_ || presented == 0) {
    return;
  }
  const std::vector<DownloadRow> rows = ReadRows(presented);
  WindowDownloads* state = Find(shell);
  if (!state) {
    return;
  }
  // The Phi window has just appeared: what is there is not new.
  if (!state->living.started()) {
    state->living.Start(rows);
  }
  UpdateIndicator(shell, presented, rows);
}

void DownloadsUi::OnNothingPresented(phi_framework::ShellId shell) {
  WindowDownloads* state = Find(shell);
  if (state && state->indicator.Hide()) {
    host_.SendStateSlice(shell, StateSlices::kDownloadIndicator);
  }
}

void DownloadsUi::UpdateIndicator(phi_framework::ShellId shell,
                                  int64_t browser,
                                  const std::vector<DownloadRow>& rows) {
  WindowDownloads* state = Find(shell);
  if (state && host_.PresentedBrowser(shell) == browser &&
      state->indicator.Update(host_.PresentedSpace(shell).profile_id, rows,
                              host_.UnixNowMs())) {
    host_.SendStateSlice(shell, StateSlices::kDownloadIndicator);
  }
}

std::optional<DownloadIndicatorView> DownloadsUi::Indicator(
    phi_framework::ShellId shell) const {
  const auto it = windows_.find(shell);
  if (it == windows_.end() || !it->second.indicator.started()) {
    return std::nullopt;
  }
  return it->second.indicator.view();
}

void DownloadsUi::OnToastClosed(phi_framework::ShellId shell,
                                uint32_t download) {
  WindowDownloads* state = Find(shell);
  if (!state || !state->living.Dismiss(download)) {
    return;
  }
  // The toast goes; the download itself stays.
  PostToasts(shell, *state);
}

void DownloadsUi::PostToasts(phi_framework::ShellId shell,
                             const WindowDownloads& state) {
  host_.Overlay().SetToasts(
      shell, DownloadRowsJson(state.living.toasts()),
      {.on_closed =
           [this](phi_framework::ShellId on_shell, uint32_t download) {
             OnToastClosed(on_shell, download);
           },
       .on_action =
           [this](phi_framework::ShellId on_shell, uint32_t download,
                  const std::string& action) {
             OnToastAction(on_shell, download, action);
           }});
}

void DownloadsUi::OnDownloadsChanged(phi_framework::ShellId shell) {
  WindowDownloads* state = Find(shell);
  const int64_t presented = host_.PresentedBrowser(shell);
  if (!state || !source_ || presented == 0) {
    return;
  }
  // Every change is read: a new download is found only so (Implementation
  // Decision 2). One read serves the toasts and an open popup.
  const std::vector<DownloadRow> rows = ReadRows(presented);
  state = Find(shell);
  if (!state) {
    return;
  }
  if (state->living.Update(rows, host_.UnixNowMs())) {
    PostToasts(shell, *state);
  }
  if (host_.Overlay().DownloadsOpen(shell)) {
    host_.Overlay().PostDownloadsRows(shell, DownloadRowsJson(rows));
  }
  UpdateIndicator(shell, presented, rows);
}

}  // namespace phi_client
