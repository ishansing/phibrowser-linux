// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A guard: a name without a rule in agent-mark.css would paint a
// filled square, which no render test sees (jsdom draws nothing).
import { describe, expect, it } from 'vitest';
import { AGENT_IMAGES } from '../bridge/agent-images';
import css from './agent-mark.css?raw';

describe('agent-mark.css', () => {
  it('has the 1x, 2x and 3x files of every image name', () => {
    for (const name of AGENT_IMAGES) {
      expect(css).toContain(`.agent-mark[data-agent-image='${name}']`);
      for (const file of [`${name}.png`, `${name}@2x.png`, `${name}@3x.png`]) {
        expect(css).toContain(`url('./assets/agents/${file}')`);
      }
    }
  });
});
