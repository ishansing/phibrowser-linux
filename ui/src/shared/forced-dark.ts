// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// An incognito Phi window, and a window whose current Space is an Incognito
// Space, have Phi's own UI dark whatever the system says (Mac
// BrowserThemeContext.swift:41-50). The mark keeps the
// name it had for the window's mode. The pages' sheets hold each colour as a
// light-dark() pair and force the dark one for a document marked here
// (shell.css, overlay.css); what a sheet cannot reach (a <picture>'s media
// query) asks the context.

import { createContext, useLayoutEffect } from 'react';

export const ForcedDark = createContext(false);

/** Marks the document of a page that is forced dark, before it is painted. */
export function useForcedDarkDocument(forced: boolean): void {
  useLayoutEffect(() => {
    if (!forced) return;
    const root = document.documentElement;
    root.dataset['windowMode'] = 'incognito';
    return () => {
      delete root.dataset['windowMode'];
    };
  }, [forced]);
}
