// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_PIN_SCOPE_TEXTS_H_
#define CLIENT_PIN_SCOPE_TEXTS_H_

#include "client/pin_store.h"

namespace phi_client::pin_scope_texts {

// The catalog keys (i18n/en/client.json) of the bodies of the Delete Space
// and Change Profile confirmations for the pinned tab scope the store has
// when one opens (Mac SyncedDeletionConfirmation.swift:45, :54-71;
// AppController+Menu.swift:2838-2854). Read each with i18n::T.
struct PinScopeBodies {
  const char* delete_space;
  const char* change_profile;
};

inline PinScopeBodies BodiesFor(PinnedTabScope scope) {
  switch (scope) {
    case PinnedTabScope::kSpace:
      return {"settings.spaces.deleteConfirmation.spaceScopedMessage",
              "app.changeSpaceProfileConfirmation.spaceScopedMessage"};
    case PinnedTabScope::kApp:
      return {"settings.spaces.deleteConfirmation.message",
              "app.changeSpaceProfileConfirmation.appScopedMessage"};
    case PinnedTabScope::kProfile:
      break;
  }
  return {"settings.spaces.deleteConfirmation.message",
          "app.changeSpaceProfileConfirmation.profileScopedMessage"};
}

}  // namespace phi_client::pin_scope_texts

#endif  // CLIENT_PIN_SCOPE_TEXTS_H_
