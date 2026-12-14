// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_OVERLAY_PORT_H_
#define CLIENT_TEST_FAKE_OVERLAY_PORT_H_

#include <string>
#include <vector>

#include "client/overlay_port.h"

namespace phi_client {

// Records what the overlay manager asked; Show answers `show_result`.
class FakeOverlayPort : public OverlayPort {
 public:
  bool Show(phi_framework::ShellId shell,
            const OverlayRect& rect,
            const OverlayMargin& margin,
            const std::vector<OverlayRect>& regions,
            bool focus) override {
    shows.push_back({shell, rect, focus, margin, regions});
    return show_result;
  }
  void Hide(phi_framework::ShellId shell) override {
    hides.push_back(shell);
    hide_at.push_back(shows.size());
  }
  bool Post(phi_framework::ShellId shell, const std::string& json) override {
    posts.push_back({shell, json});
    return post_result;
  }

  // One showing call (rule 52): the window's rectangle and margin, the
  // regions where the page takes the pointer, the focus.
  struct ShowCall {
    phi_framework::ShellId shell;
    OverlayRect rect;
    bool focus;
    OverlayMargin margin;
    std::vector<OverlayRect> regions;
  };
  struct PostCall {
    phi_framework::ShellId shell;
    std::string json;
  };
  bool show_result = true;
  bool post_result = true;
  std::vector<ShowCall> shows;
  std::vector<phi_framework::ShellId> hides;
  // For each hide, how many shows came before it: where it falls among them.
  std::vector<size_t> hide_at;
  std::vector<PostCall> posts;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_OVERLAY_PORT_H_
