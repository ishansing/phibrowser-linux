// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_WINDOW_FULLSCREEN_H_
#define CLIENT_WINDOW_FULLSCREEN_H_

#include <cstdint>

namespace phi_client {

// Who owns the fullscreen of one Phi window, and so what to do with the window
// when Chromium's fullscreen state of a Space instance changes. Mac's rules
// (SpaceManager.swift:11319-11322, :11405-11529): a presented
// instance's request for the state the window is not in is followed, and when
// that enters fullscreen the instance owns it (the user's own F11 is nobody's);
// a background owner's exit also takes the window out (:11513), and any other
// background exit is ignored. A request for fullscreen from the background is
// released. What this means for a window the user made fullscreen: a page that
// ends inside it changes nothing (Chromium asks for nothing), but a presented
// instance that does ask to leave fullscreen (press-and-hold Esc) is followed,
// as Mac does (:11520-11529): the user's fullscreen can be left that way. Pure:
// the caller does what the answers say.
class WindowFullscreen {
 public:
  enum class Action { kNone, kEnter, kExit };
  struct Decision {
    // What to do with the window.
    Action shell = Action::kNone;
    // The instance asked for fullscreen from the background: end it (Mac
    // pushShellFullscreenToChromium(false), SpaceManager.swift:11516-11523).
    bool release_instance = false;
  };

  // Chromium's fullscreen state of instance `window_id` is now `fullscreen`
  // (the shared ABI's OnHostedWindowFullscreen). `presented`: the instance is
  // the one its window shows.
  Decision OnInstanceRequest(int64_t window_id,
                             bool presented,
                             bool fullscreen);
  // The user's toggle (F11): the state to ask the window for.
  Action OnUserToggle();
  // What the framework reports of the window (kShellFrameFullscreen).
  void OnShellReported(bool fullscreen);
  // The instance's Browser is gone.
  void OnInstanceGone(int64_t window_id);

  // The window is fullscreen or on its way there.
  bool fullscreen() const { return target_; }

 private:
  bool target_ = false;
  // A request is made and the window has not said it is in that state yet:
  // a report of the other state is the old one.
  bool pending_ = false;
  // The instance whose page's request put the window into fullscreen; 0 for
  // none (the user's, or a window manager's).
  int64_t owner_ = 0;
};

}  // namespace phi_client

#endif  // CLIENT_WINDOW_FULLSCREEN_H_
