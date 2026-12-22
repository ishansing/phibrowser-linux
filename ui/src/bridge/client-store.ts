// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { Bridge } from './bridge';
import type {
  BookmarkEditMessage,
  CopyUrlMessage,
  FocusAddressBarMessage,
  OpenDownloadsMessage,
  OpenCreateFormMessage,
  OpenIconPickerMessage,
  OpenPinIconPickerMessage,
  OpenThemePickerMessage,
  PageMessage,
  AddressPanelStateMessage,
  AddressPanelClosedByPressMessage,
  ExtensionsPopupMessage,
  OverlayOpenMessage,
  PointerZoneMessage,
  SiteMenuOpenMessage,
  IconPickerStateMessage,
  PinIconPickerStateMessage,
  ShellState,
  SpaceCreateResultMessage,
  SpaceProfileMessage,
  OpenProfileDialogMessage,
} from './protocol';

/** What the client tells the page once, outside the state. */
export type ClientEvent =
  | FocusAddressBarMessage
  | CopyUrlMessage
  | OpenDownloadsMessage
  | AddressPanelStateMessage
  | AddressPanelClosedByPressMessage
  | IconPickerStateMessage
  | PinIconPickerStateMessage
  | ExtensionsPopupMessage
  | OverlayOpenMessage
  | PointerZoneMessage
  | SiteMenuOpenMessage
  | SpaceCreateResultMessage
  | OpenIconPickerMessage
  | OpenThemePickerMessage
  | OpenCreateFormMessage
  | OpenPinIconPickerMessage
  | BookmarkEditMessage
  | SpaceProfileMessage
  | OpenProfileDialogMessage;

/** What components see of the bridge: the kept state, and a way to ask. */
export interface ClientStore {
  /** The latest of each slice; a new object whenever one changed. */
  getState: () => ShellState;
  subscribe: (listener: () => void) => () => void;
  /** Events (not state): each message is delivered to every listener once. */
  subscribeEvents: (listener: (event: ClientEvent) => void) => () => void;
  /** Intent out. The state changes only when the client's snapshot comes back. */
  send: (message: PageMessage) => void;
}

export function createClientStore(bridge: Bridge): ClientStore {
  let state: ShellState = {};
  const listeners = new Set<() => void>();
  const eventListeners = new Set<(event: ClientEvent) => void>();
  bridge.subscribe((message) => {
    if (message.type !== 'state') {
      for (const listener of eventListeners) listener(message);
      return;
    }
    state = { ...state, ...message.state };
    for (const listener of listeners) listener();
  });
  return {
    getState: () => state,
    subscribe(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
    subscribeEvents(listener) {
      eventListeners.add(listener);
      return () => eventListeners.delete(listener);
    },
    send: (message) => {
      bridge.send(message);
    },
  };
}
