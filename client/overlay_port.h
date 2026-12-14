// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_OVERLAY_PORT_H_
#define CLIENT_OVERLAY_PORT_H_

#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace phi_client {

// A rectangle of a shell's client area, in DIPs.
struct OverlayRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  bool operator==(const OverlayRect&) const = default;
};

// The overlay window's growth around its input rectangle, in DIPs per side
// (rule 45): transparent to input, there for what the page draws outside the
// rectangle (the input panel's shadow).
struct OverlayMargin {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
  bool operator==(const OverlayMargin&) const = default;
};

// What the client asks of a shell's overlay (phi_linux_shell_api.h rules
// 29-33, 52): the part of the host the overlay manager uses, so a unit test can
// stand in for the framework. The real one is HostOverlayPort.
class OverlayPort {
 public:
  virtual ~OverlayPort() = default;
  // Places and shows the overlay in one step (rule 52): the window is `rect`
  // grown by `margin` (rules 30, 45), moved or resized at most once and not
  // at all when they give the window it has; the page takes the pointer only
  // in `regions` (client area DIPs, at most kMaxOverlayRegions). False when
  // the overlay cannot be shown (the shell is dead, its page is not ready,
  // the rectangle is empty).
  virtual bool Show(phi_framework::ShellId shell,
                    const OverlayRect& rect,
                    const OverlayMargin& margin,
                    const std::vector<OverlayRect>& regions,
                    bool focus) = 0;
  virtual void Hide(phi_framework::ShellId shell) = 0;
  virtual bool Post(phi_framework::ShellId shell, const std::string& json) = 0;
};

// OverlayPort over the Linux shell host.
class HostOverlayPort final : public OverlayPort {
 public:
  explicit HostOverlayPort(phi_framework::PhiLinuxShellHost* host)
      : host_(host) {}
  bool Show(phi_framework::ShellId shell,
            const OverlayRect& rect,
            const OverlayMargin& margin,
            const std::vector<OverlayRect>& regions,
            bool focus) override;
  void Hide(phi_framework::ShellId shell) override;
  bool Post(phi_framework::ShellId shell, const std::string& json) override;

 private:
  phi_framework::PhiLinuxShellHost* const host_;
};

}  // namespace phi_client

#endif  // CLIENT_OVERLAY_PORT_H_
