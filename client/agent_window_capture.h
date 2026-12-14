// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_WINDOW_CAPTURE_H_
#define CLIENT_AGENT_WINDOW_CAPTURE_H_

#include <sys/types.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/agent_channel.h"
#include "client/window_picture.h"

namespace phi_client {

// agentSpace.captureWindow: reading the shell page of a Phi
// window over a DevTools session of the client's own, and the work done off
// the UI thread.

// The shell page's ground colours (ui/src/app/shell.css --bg): light, dark.
inline constexpr PictureColor kShellGroundLight{0xf3, 0xf3, 0xf5};
inline constexpr PictureColor kShellGroundDark{0x2a, 0x2a, 0x2d};

// What is asked of the shell page of a Phi window: the content area the
// client knows for that window (DIPs: the page's own content_rect), by which
// its page is told from another window's; the agent's Space, which the page
// must show as current for its pixels to be taken; and whether they are
// wanted.
struct ShellPageQuery {
  PictureRect content;
  std::string space_id;
  bool pixels = false;
};

// What was read. `found`: exactly one page, or several that cannot be told
// apart (`ambiguous`: their sizes agree, so the size is known). `png` only
// when pixels were asked and the one page found shows `space_id`, and every
// other page could be measured (in doubt, no pixels).
struct ShellPageReading {
  bool found = false;
  bool ambiguous = false;
  int css_width = 0;
  int css_height = 0;
  double scale = 1.0;
  bool dark = false;
  std::string png;
};

// The DevTools targets of the Phi windows' shell pages, from the discovery
// document. OFF the UI thread only (phi_framework_api.h, the transport's
// DevToolsDiscoveryJson: "Must NOT be called on the UI thread").
std::vector<std::string> DiscoverShellPages(AgentDevTools& devtools);

// One reading of a Phi window's shell page. UI thread. Start opens a session
// on each of `targets` (DiscoverShellPages), measures each (read only), keeps
// the pages whose content area is the query's, and when exactly one is left,
// shows the query's Space, every page answered and pixels are wanted,
// captures it. `done` is called once, unless Cancel came first;
// every session is closed by then. The object may be destroyed only after
// that (`finished()`).
class ShellPageReader : public phi_framework::PhiDevToolsClient {
 public:
  ShellPageReader(AgentDevTools& devtools,
                  std::vector<std::string> targets,
                  ShellPageQuery query,
                  std::function<void(const ShellPageReading&)> done);
  ~ShellPageReader() override;
  ShellPageReader(const ShellPageReader&) = delete;
  ShellPageReader& operator=(const ShellPageReader&) = delete;

  void Start();
  void Cancel();
  bool finished() const { return finished_; }

  // PhiDevToolsClient.
  void OnDevToolsMessage(uint64_t session_id,
                         const char* json,
                         size_t length) override;
  void OnDevToolsSessionClosed(uint64_t session_id) override;

 private:
  struct Page {
    uint64_t session = 0;
    bool answered = false;
    bool measured = false;
    bool matches = false;
    int css_width = 0;
    int css_height = 0;
    double scale = 1.0;
    bool dark = false;
    std::string space_id;
  };
  void Measured();
  void Finish(const ShellPageReading& reading);

  AgentDevTools& devtools_;
  std::vector<std::string> targets_;
  const ShellPageQuery query_;
  std::function<void(const ShellPageReading&)> done_;
  std::vector<Page> pages_;
  uint64_t capturing_ = 0;  // The session asked for pixels; 0 for none.
  ShellPageReading reading_;
  bool finished_ = false;
};

// The work of one capture off the UI thread: the canvas (the shell page's
// pixels, or its ground), the page picture read from `web_path` into
// `page` (DIPs), the PNG written into `directory`.
struct WindowCaptureJob {
  std::string shell_png;  // Empty: the ground.
  int css_width = 0;
  int css_height = 0;
  double scale = 1.0;
  PictureColor ground = kShellGroundLight;
  PictureRect page;  // DIPs; empty: no page.
  std::string web_path;
  std::string directory;
  uid_t owner = 0;
};

// The written file's path; nullopt when nothing could be written (no
// canvas, too large, no directory): capture_failed.
std::optional<std::string> RunWindowCapture(const WindowCaptureJob& job);

}  // namespace phi_client

#endif  // CLIENT_AGENT_WINDOW_CAPTURE_H_
