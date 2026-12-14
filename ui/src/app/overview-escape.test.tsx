// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { render } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { ClientStore } from '../bridge';
import { useOverviewEscape } from './overview-escape';
import { makeClient } from './test-helpers';

// Mac: while a group's overview shows, a key monitor of the whole window takes
// Escape before the first responder, closes the overview and swallows the key
// (GroupOverviewViewController.swift:35-38, :83-92), so a sidebar field that
// has the keyboard is not cancelled by it.

function Probe({ client }: { readonly client: ClientStore }) {
  useOverviewEscape(client);
  return <input data-testid="field" />;
}

function setup() {
  const utils = makeClient();
  const view = render(<Probe client={utils.client} />);
  const field = view.getByTestId('field');
  // What the field's own handler (bubbling, as React's) saw.
  const seen: string[] = [];
  field.addEventListener('keydown', (event) => {
    seen.push(event.key);
  });
  const key = (init: KeyboardEventInit) => {
    const event = new KeyboardEvent('keydown', { bubbles: true, cancelable: true, ...init });
    field.dispatchEvent(event);
    return event;
  };
  const closes = () => utils.bridge.sent.filter((m) => m.type === 'group_overview_close').length;
  return { ...utils, seen, key, closes };
}

describe('Escape while a group overview shows', () => {
  it('closes the overview and does not reach the field', () => {
    const { emit, key, seen, closes } = setup();
    emit({ tabs: { items: [], overview: 'g1' } });
    const event = key({ key: 'Escape' });
    expect(closes()).toBe(1);
    expect(event.defaultPrevented).toBe(true);
    expect(seen).toEqual([]);
  });

  it('leaves other keys and a chord with Escape to the field', () => {
    const { emit, key, seen, closes } = setup();
    emit({ tabs: { items: [], overview: 'g1' } });
    key({ key: 'a' });
    key({ key: 'Enter' });
    key({ key: 'Escape', ctrlKey: true });
    key({ key: 'Escape', isComposing: true });
    expect(closes()).toBe(0);
    expect(seen).toEqual(['a', 'Enter', 'Escape', 'Escape']);
  });

  it("is the field's own Escape without an overview", () => {
    const { emit, key, seen, closes } = setup();
    emit({ tabs: { items: [] } });
    const event = key({ key: 'Escape' });
    expect(closes()).toBe(0);
    expect(event.defaultPrevented).toBe(false);
    expect(seen).toEqual(['Escape']);
  });
});
