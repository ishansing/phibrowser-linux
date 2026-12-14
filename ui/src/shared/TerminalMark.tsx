// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * Mac's mark for an agent without brand art (the SF Symbol "terminal", AgentSpaceManager.swift
 * :210-215, DeveloperSettingsView.swift:722-725), drawn here: a prompt and a cursor line in a
 * rounded frame. The place it is drawn in gives it its size and its stroke.
 */
export function TerminalMark() {
  return (
    <svg className="terminal-mark" viewBox="0 0 14 14" aria-hidden="true">
      <rect x="1" y="2" width="12" height="10" rx="2" />
      <path d="m3.8 5.2 2 1.8-2 1.8M7.2 9h3" />
    </svg>
  );
}
