// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useState } from 'react';
import { COPIED_MS } from './downloads';

/**
 * Whether Copy Link's tick shows (DownloadItemRow.swift:479-486), for a row of the popup and a
 * toast alike: `copy` shows it, and it goes after COPIED_MS. The sidebar's address row
 * uses it too: the same 1 s on Mac (SideAddressBar.swift:28-42, triggeredRevertDelay).
 */
export function useCopied(): { readonly copied: boolean; readonly copy: () => void } {
  const [copied, setCopied] = useState(false);
  useEffect(() => {
    if (!copied) return;
    const timer = window.setTimeout(() => {
      setCopied(false);
    }, COPIED_MS);
    return () => {
      window.clearTimeout(timer);
    };
  }, [copied]);
  return {
    copied,
    copy: () => {
      setCopied(true);
    },
  };
}
