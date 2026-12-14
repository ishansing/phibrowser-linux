// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The brand images the client names: Mac's image sets without `agent-phi` and
 * `agent-generic`, which are not drawn on Linux (AgentSpaceManager.swift:123-203,
 * DeveloperSettingsView.swift:634-678; ui/src/shared/assets/agents/README.md).
 */
export const AGENT_IMAGES = [
  'agent-antigravity',
  'agent-claude',
  'agent-codebuddy',
  'agent-copilot',
  'agent-cursor',
  'agent-grok',
  'agent-grokbot',
  'agent-hermes',
  'agent-openai',
  'agent-openclaw',
  'agent-opencode',
  'agent-pi',
  'agent-qwen',
] as const;

export type AgentImage = (typeof AGENT_IMAGES)[number];

export function isAgentImage(value: unknown): value is AgentImage {
  return (AGENT_IMAGES as readonly unknown[]).includes(value);
}
