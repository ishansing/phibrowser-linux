// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_DEMO_OVERLAY_DEMO_H_
#define CLIENT_DEMO_OVERLAY_DEMO_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "client/linux_shell_controller.h"

namespace phi_client {

// A way to open a sample menu, dialog and notice from the keyboard, for the
// real-binary checks of the overlay components: they have no product user yet.
// It is NOT part of the shipped library: client/demo/ is compiled only by
// `build-client.py --overlay-demo` into
// out/<arch>-overlay-demo/libphi_client.so, which the checks name with
// --phi-client. Ctrl+Alt+Shift with:
//   M  a menu in the content area
//   R  the same at the right edge, B at the bottom edge, C at the corner
//   L  a menu of 40 items (scrolls in a small Phi window)
//   S  a menu with a submenu
//   D  a delete-Space style dialog (Enter = Delete), F a dialog with a field
//   N  a notice that stays, T a notice that ends after 3 seconds
//   O  sign out (the access state's SignOut), for the onboarding window's
//      check; the settings window's Account page is the product's entry
//   E  the Reader extension is silent from then on: the client's
//      reader.extract is not broadcast, and the request waits out its limit
//      (agent-read-article's Distiller step: no product
//      condition makes the extension silent for a task's page)
//   H  Auto Archive sees 13 hours more than real time from then on (each
//      press adds 13 hours): its wall clock and each tab's time since its
//      last use are that much later / longer, and a scan is asked for 30 s
//      later (the auto-archive scenario: 13 idle hours, no real wait)
// Every answer is written to stderr as one `[PhiDemo] ...` line.
class OverlayDemo final : public LinuxShellController::ExtraShortcuts {
 public:
  explicit OverlayDemo(LinuxShellController* controller)
      : controller_(controller) {}
  std::vector<phi_framework::PhiShellChord> Chords() override;
  void OnChord(phi_framework::ShellId shell,
               int32_t vk,
               uint32_t modifiers) override;
  // What the O chord does.
  void SetSignOut(std::function<void()> sign_out) {
    sign_out_ = std::move(sign_out);
  }
  // What the H chord asks for after the shift (Auto Archive's ScanSoon).
  void SetAutoArchiveScan(std::function<void()> scan) {
    auto_archive_scan_ = std::move(scan);
  }

 private:
  LinuxShellController* const controller_;
  std::function<void()> sign_out_;
  std::function<void()> auto_archive_scan_;
};

// Whether the E chord was pressed (ClientDelegate's reader link reads it,
// in the demo library only).
bool DemoReaderExtensionSilent();

// What the H chord added to Auto Archive's view of time, in ms (0 before),
// and PhiFramework::TabArchiveStateJson's rows with each known time since
// the last use that much longer (ClientDelegate's archive link reads both,
// in the demo library only).
int64_t DemoAutoArchiveAheadMs();
std::string DemoAutoArchiveStates(const std::string& json);

}  // namespace phi_client

#endif  // CLIENT_DEMO_OVERLAY_DEMO_H_
