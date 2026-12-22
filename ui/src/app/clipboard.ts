// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/** Writes `text` to the clipboard; a refusal or a missing clipboard is ignored. */
export function copyToClipboard(text: string): void {
  try {
    navigator.clipboard.writeText(text).catch(() => {
      // Refused: nothing else to do.
    });
  } catch {
    // No clipboard here.
  }
}
