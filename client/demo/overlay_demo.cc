// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/demo/overlay_demo.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/json_write.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/tab_archive_state.h"

namespace phi_client {

namespace {

constexpr uint32_t kMods = phi_framework::kShellKeyCtrl |
                           phi_framework::kShellKeyAlt |
                           phi_framework::kShellKeyShift;
constexpr int32_t kKeys[] = {'M', 'R', 'B', 'C', 'L', 'S', 'D',
                             'F', 'N', 'T', 'O', 'E', 'H'};

bool g_reader_extension_silent = false;
// What the H chord adds: 13 hours a press.
constexpr int64_t kAutoArchiveAheadStepMs = int64_t{13} * 60 * 60 * 1000;
int64_t g_auto_archive_ahead_ms = 0;

const char* ReasonName(DismissReason reason) {
  switch (reason) {
    case DismissReason::kOutsideClick:
      return "outside";
    case DismissReason::kResize:
      return "resize";
    case DismissReason::kEscape:
      return "escape";
    case DismissReason::kDeactivated:
      return "deactivated";
    case DismissReason::kSpaceSwitch:
      return "space-switch";
    case DismissReason::kKey:
      return "key";
    case DismissReason::kWindowClosing:
      return "window-closing";
    case DismissReason::kReplaced:
      return "replaced";
    case DismissReason::kPageReloaded:
      return "page-reloaded";
    case DismissReason::kTimeout:
      return "timeout";
    case DismissReason::kCloseButton:
      return "close-button";
    case DismissReason::kClosed:
      return "closed";
    case DismissReason::kTabChanged:
      return "tab-changed";
  }
  return "?";
}

OverlayCallback Report(const char* what, phi_framework::ShellId shell) {
  return [what, shell](const OverlayResult& result) {
    switch (result.kind) {
      case OverlayResult::Kind::kChosen:
        std::fprintf(stderr, "[PhiDemo] shell=%lld %s chosen=%s\n",
                     static_cast<long long>(shell), what, result.id.c_str());
        break;
      case OverlayResult::Kind::kButton:
        std::fprintf(stderr, "[PhiDemo] shell=%lld %s button=%s text=%s\n",
                     static_cast<long long>(shell), what, result.id.c_str(),
                     result.text.c_str());
        break;
      case OverlayResult::Kind::kDismissed:
        std::fprintf(stderr, "[PhiDemo] shell=%lld %s dismissed=%s\n",
                     static_cast<long long>(shell), what,
                     ReasonName(result.reason));
        break;
    }
  };
}

MenuItem Item(const std::string& id,
              const std::string& label,
              const std::string& shortcut = "",
              bool enabled = true,
              bool checked = false) {
  MenuItem item;
  item.id = id;
  item.label = label;
  item.shortcut = shortcut;
  item.enabled = enabled;
  item.checked = checked;
  return item;
}

MenuSpec SampleMenu() {
  MenuItem separator;
  separator.separator = true;
  MenuSpec menu;
  menu.items = {Item("pin", "Pin"),
                Item("duplicate", "Duplicate"),
                Item("copy", "Copy Link", "Ctrl+Shift+C"),
                separator,
                Item("others", "Close Other Tabs", "", false),
                Item("below", "Close Tabs Below", "", true, true),
                Item("close", "Close", "Ctrl+W")};
  return menu;
}

MenuSpec LongMenu() {
  MenuSpec menu;
  for (int i = 1; i <= 40; ++i) {
    menu.items.push_back(
        Item("item" + std::to_string(i), "Item " + std::to_string(i)));
  }
  return menu;
}

MenuSpec SubmenuMenu() {
  MenuItem move = Item("move", "Move to Space");
  move.submenu = {Item("move:work", "Work"), Item("move:home", "Home"),
                  Item("move:off", "Play", "", false),
                  Item("move:last", "Last")};
  MenuSpec menu;
  menu.items = {Item("pin", "Pin"), move, Item("close", "Close")};
  return menu;
}

DialogSpec DeleteDialog() {
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = "Cancel";
  DialogButton del;
  del.id = "delete";
  del.label = "Delete";
  del.is_default = true;
  del.destructive = true;
  DialogSpec dialog;
  dialog.title = "Delete Space?";
  dialog.body = "This cannot be undone.";
  dialog.buttons = {cancel, del};
  return dialog;
}

DialogSpec FieldDialog() {
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = "Cancel";
  DialogButton ok;
  ok.id = "ok";
  ok.label = "OK";
  ok.is_default = true;
  DialogSpec dialog;
  dialog.title = "Rename Space";
  dialog.buttons = {cancel, ok};
  dialog.field = DialogField{"Work", true, ""};
  return dialog;
}

}  // namespace

bool DemoReaderExtensionSilent() {
  return g_reader_extension_silent;
}

int64_t DemoAutoArchiveAheadMs() {
  return g_auto_archive_ahead_ms;
}

std::string DemoAutoArchiveStates(const std::string& json) {
  if (g_auto_archive_ahead_ms == 0) {
    return json;
  }
  base::ListValue rows;
  for (const auto& [id, state] : ReadTabArchiveStates(json)) {
    const int64_t elapsed = state.elapsed_ms < 0
                                ? state.elapsed_ms
                                : state.elapsed_ms + g_auto_archive_ahead_ms;
    base::DictValue row;
    row.Set("id", id);
    row.Set("lastActiveElapsedMs", JsonNumber(elapsed));
    row.Set("audible", state.audible);
    row.Set("capturing", state.capturing);
    row.Set("sharing", state.sharing);
    row.Set("fullscreen", state.fullscreen);
    rows.Append(std::move(row));
  }
  return WriteJson(rows);
}

std::vector<phi_framework::PhiShellChord> OverlayDemo::Chords() {
  std::vector<phi_framework::PhiShellChord> chords;
  for (int32_t vk : kKeys) {
    chords.push_back({vk, kMods});
  }
  return chords;
}

void OverlayDemo::OnChord(phi_framework::ShellId shell,
                          int32_t vk,
                          uint32_t modifiers) {
  if (modifiers != kMods) {
    return;
  }
  OverlayManager& overlay = controller_->overlay();
  const OverlayRect area = overlay.ContentArea(shell);
  const int left = area.x + 80;
  const int top = area.y + 60;
  const int right = area.x + area.width - 6;
  const int bottom = area.y + area.height - 6;
  MenuSpec menu;
  switch (vk) {
    case 'M':
      menu = SampleMenu();
      menu.x = left;
      menu.y = top;
      break;
    case 'R':
      menu = SampleMenu();
      menu.x = right;
      menu.y = top;
      break;
    case 'B':
      menu = SampleMenu();
      menu.x = left;
      menu.y = bottom;
      break;
    case 'C':
      menu = SampleMenu();
      menu.x = right;
      menu.y = bottom;
      break;
    case 'L':
      menu = LongMenu();
      menu.x = left;
      menu.y = area.y + 10;
      break;
    case 'S':
      menu = SubmenuMenu();
      menu.x = left;
      menu.y = top;
      break;
    case 'D':
      overlay.OpenDialog(shell, DeleteDialog(), Report("dialog", shell));
      return;
    case 'F':
      overlay.OpenDialog(shell, FieldDialog(), Report("field-dialog", shell));
      return;
    case 'N':
      overlay.ShowNotice(shell, {"A notice that stays.", 0},
                         Report("notice", shell));
      return;
    case 'T':
      overlay.ShowNotice(shell, {"A notice for three seconds.", 3000},
                         Report("notice", shell));
      return;
    case 'O':
      // Sign out (the access state's SignOut): the Account page of the settings
      // window is the product's entry.
      if (sign_out_) {
        std::fprintf(stderr, "[PhiDemo] sign out\n");
        sign_out_();
      }
      return;
    case 'E':
      g_reader_extension_silent = true;
      std::fprintf(stderr, "[PhiDemo] reader extension silent\n");
      return;
    case 'H':
      g_auto_archive_ahead_ms += kAutoArchiveAheadStepMs;
      std::fprintf(stderr, "[PhiDemo] auto archive ahead %lld h\n",
                   static_cast<long long>(g_auto_archive_ahead_ms /
                                          (int64_t{60} * 60 * 1000)));
      if (auto_archive_scan_) {
        auto_archive_scan_();
      }
      return;
    default:
      return;
  }
  overlay.OpenMenu(shell, std::move(menu), Report("menu", shell));
}

}  // namespace phi_client
