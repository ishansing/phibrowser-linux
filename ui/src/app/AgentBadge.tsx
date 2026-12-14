// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The agent badge a row shows while an agent drives its tab.
 * Mac SideTabCornerBadgeView (SideTabView.swift:913-972) plays the Lottie
 * `agent` (Resources/LottieFiles/agent.json, f616b194): in a 40 by 40 frame
 * one four-pointed star centred at (24, 20), tips (+-16, 0) and (0, +-20),
 * inner corners (+-4.322, +-5.402); its opacity goes 100 -> 0 -> 100 over
 * frames 0, 9, 19 and holds to frame 30, at 30 frames a second, looping
 * (the keyframes in shell.css). Recoloured to the bookmark folder icon's
 * stroke (the stylesheet's --space-badge). Hidden from assistive technology
 * and not hit, as Mac's (TabContentView.swift:242-243).
 */
export function AgentBadge() {
  return (
    <svg className="agent-badge" viewBox="0 0 40 40" aria-hidden="true" focusable="false">
      <path d="M28.322 14.598 24 0l-4.322 14.598L8 20l11.678 5.402L24 40l4.322-14.598L40 20Z" />
    </svg>
  );
}
