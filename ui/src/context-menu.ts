// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Chromium's own context menu never shows on Phi's pages: the
// menus are the client's, and Mac's settings, About and onboarding windows
// are native ones with no web context menu (phibrowser-mac
// Sources/UserInterface/Preferences/General/GeneralSettingView.swift:38,
// AboutWindow/AboutView.swift:9, Onboarding/Login/LoginViewController.swift:13).
// Every page installs this at its entry, the overlay too. The keyboard's
// Menu key and Shift+F10 arrive as the same event. The listener sits on the
// document, so an element's own menu handler runs first; what nothing
// claimed is swallowed here. Returns what removes it.
export function swallowContextMenu(): () => void {
  const swallow = (event: MouseEvent) => {
    event.preventDefault();
  };
  document.addEventListener('contextmenu', swallow);
  return () => {
    document.removeEventListener('contextmenu', swallow);
  };
}
