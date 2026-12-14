// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_WINDOW_ANSWERS_H_
#define CLIENT_WINDOW_ANSWERS_H_

namespace phi_client {

// The three questions a Phi window's surfaces ask of what it presents (Mac
// BrowserState.swift:631-649, :899-907). Each surface asks the one it means,
// by name: a normal window answers yes to all, a standalone incognito window
// no to all, but the questions are not the same one.
struct WindowAnswers {
  // Whether the window takes part in Spaces: the Space strip, switching
  // Spaces, the Space rows of its menus, the New Space form (Mac
  // participatesInSpaces, BrowserState.swift:643-649).
  bool takes_part_in_spaces = true;
  // Whether what the window shows keeps profile data: the sidebar width in
  // the account, the history rows, Move to Space (Mac isIncognito, inverted,
  // BrowserState.swift:631-636: every data-privacy guard). Mac's pin and
  // bookmark rows ask it too; on Linux they ask shows_pins_and_bookmarks
  // (an agent Space's records would outlive its task).
  bool keeps_profile_data = true;
  // Whether the window shows the profile's pinned tabs and bookmarks (Mac
  // isIsolated, inverted, BrowserState.swift:899-907: off the record, and an
  // agent Space).
  bool shows_pins_and_bookmarks = true;
};

// What a Phi window presents.
enum class Presents {
  // A Space of the store.
  kSpace,
  // The one Browser of a standalone incognito window (shell header rule 50):
  // no Space, nothing kept.
  kIncognitoWindow,
  // An Incognito Space (incognito-space 01a): a Space of the window's strip
  // whose Browsers are off the record.
  kIncognitoSpace,
  // An agent task's Space: in the strip, keeps profile data, but
  // shows no pinned tabs and no bookmarks (Mac BrowserState.swift:899-907
  // isIsolated, not isIncognito).
  kAgentSpace,
};

// The answers for a window presenting `presents`: the one place they are
// decided.
inline WindowAnswers AnswersFor(Presents presents) {
  return {.takes_part_in_spaces = presents != Presents::kIncognitoWindow,
          .keeps_profile_data =
              presents == Presents::kSpace || presents == Presents::kAgentSpace,
          .shows_pins_and_bookmarks = presents == Presents::kSpace};
}

}  // namespace phi_client

#endif  // CLIENT_WINDOW_ANSWERS_H_
