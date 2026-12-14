// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// While the create-Space form is open, the sidebar
// area it covers does not respond to the keyboard: Tab stays in the Space
// strip and the form, Ctrl+L does nothing, Escape closes the form; the
// navigation row above the form stays usable.
import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { createClientStore, FakeBridge, type ShellState } from '../bridge';

class FakeResizeObserver {
  observe(): void {
    // Not needed here.
  }
  unobserve(): void {
    // As above.
  }
  disconnect(): void {
    // As above.
  }
}

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
});
afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const STATE: ShellState = {
  spaces: {
    items: [
      {
        id: 'a',
        name: 'Alpha',
        color: '#000000',
        icon: 'phi:phi-icon-mail',
        theme: '',
        profile: '',
        profile_id: 'Default',
      },
      {
        id: 'b',
        name: 'Beta',
        color: '#000000',
        icon: 'phi:phi-icon-mail',
        theme: '',
        profile: '',
        profile_id: 'Default',
      },
    ],
    current: 'a',
    profiles: [],
  },
  nav: {
    url: 'https://example.com/',
    copy_url: 'https://example.com/',
    title: '',
    not_secure: '',
    can_go_back: true,
    can_go_forward: false,
    loading: false,
    reader: false,
  },
  tabs: { items: [] },
  pinned: {
    items: [
      {
        guid: 'g',
        title: 'Pinned',
        url: 'https://p.example/',
        icon: '',
        tab: 0,
        active: false,
        unloaded: false,
        favicon: 0,
        stored: 0,
      },
    ],
  },
};

function setup() {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  render(<App client={client} />);
  act(() => {
    bridge.emit({ type: 'state', state: STATE });
  });
  return { bridge };
}

function openForm() {
  fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
}
const covered = () => [
  screen.getByRole('group', { name: 'Address bar' }),
  screen.getByRole('region', { name: 'Pinned tabs' }),
  screen.getByRole('region', { name: 'Tabs' }),
];

describe('the covered area while the create form is open', () => {
  it('is inert: the address bar, the pinned tabs and the tab list', () => {
    setup();
    for (const region of covered()) expect(region.hasAttribute('inert')).toBe(false);
    openForm();
    for (const region of covered()) expect(region.hasAttribute('inert')).toBe(true);
  });

  it('is usable again when the form closes', () => {
    setup();
    openForm();
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(screen.queryByRole('form', { name: 'Create a Space' })).toBeNull();
    for (const region of covered()) expect(region.hasAttribute('inert')).toBe(false);
  });

  it('leaves the navigation row and the Space strip as they were', () => {
    setup();
    openForm();
    expect(screen.getByRole('group', { name: 'Navigation' }).hasAttribute('inert')).toBe(false);
    expect(screen.getByRole('group', { name: 'Spaces' }).hasAttribute('inert')).toBe(false);
  });

  it('asks for no panel on Ctrl+L from the client, nor on a click', () => {
    const { bridge } = setup();
    openForm();
    act(() => {
      bridge.emit({ type: 'focus_address_bar' });
    });
    fireEvent.click(screen.getByRole('button', { name: 'Address' }));
    expect(bridge.sent.filter((m) => m.type === 'address_panel')).toEqual([]);
  });

  it('asks for no panel for a Ctrl+L the page gets itself, and leaves the key to the browser', () => {
    const { bridge } = setup();
    openForm();
    expect(fireEvent.keyDown(document, { key: 'l', ctrlKey: true })).toBe(true);
    expect(bridge.sent.filter((m) => m.type === 'address_panel')).toEqual([]);
  });

  it('works again after the form closes', () => {
    const { bridge } = setup();
    openForm();
    fireEvent.keyDown(document.body, { key: 'Escape' });
    act(() => {
      bridge.emit({ type: 'focus_address_bar' });
    });
    expect(bridge.sent.filter((m) => m.type === 'address_panel')).toHaveLength(1);
  });
});

describe('Tab while the create form is open', () => {
  const ring = () => {
    const tabbable = ':is(button, input, [tabindex]):not([disabled]):not([tabindex="-1"])';
    const within = (root: Element) => Array.from(root.querySelectorAll<HTMLElement>(tabbable));
    return [
      ...within(screen.getByRole('group', { name: 'Spaces' })),
      ...within(document.querySelector('.create-space')!),
    ];
  };

  it('goes from the last control of the form to the first one of the strip', () => {
    setup();
    openForm();
    const controls = ring();
    const last = controls.at(-1)!;
    last.focus();
    fireEvent.keyDown(last, { key: 'Tab' });
    expect(document.activeElement).toBe(controls[0]);
  });

  it('goes from the first control of the strip to the last one of the form on Shift+Tab', () => {
    setup();
    openForm();
    const controls = ring();
    controls[0]!.focus();
    fireEvent.keyDown(controls[0]!, { key: 'Tab', shiftKey: true });
    expect(document.activeElement).toBe(controls.at(-1));
  });

  it('brings a key from a navigation button into the ring', () => {
    setup();
    openForm();
    const back = screen.getByRole('button', { name: /back/i });
    back.focus();
    fireEvent.keyDown(back, { key: 'Tab' });
    expect(document.activeElement).toBe(ring()[0]);
  });

  it('leaves Tab alone inside the ring (the browser moves it)', () => {
    setup();
    openForm();
    const controls = ring();
    controls[1]!.focus();
    const event = new KeyboardEvent('keydown', { key: 'Tab', bubbles: true, cancelable: true });
    controls[1]!.dispatchEvent(event);
    expect(event.defaultPrevented).toBe(false);
  });

  it('does not touch Tab when the form is closed', () => {
    setup();
    const back = screen.getByRole('button', { name: /back/i });
    back.focus();
    const event = new KeyboardEvent('keydown', { key: 'Tab', bubbles: true, cancelable: true });
    back.dispatchEvent(event);
    expect(event.defaultPrevented).toBe(false);
  });
});

// Ctrl+digit switched the Space under the
// open form; the keyboard went to the new Space's web page, so Escape no
// longer reached the form. Mac's code does not say what a Space shortcut does
// while the form is open (CommandDispatcher.swift:366-375 has no creation
// guard; the strip click and the swipe have one); Linux closes the form when
// the window leaves the Space it was opened on (a choice).
describe('a Space switch from the keyboard while the create form is open', () => {
  it('closes the form, so no form is left without a way to close it', () => {
    const { bridge } = setup();
    openForm();
    expect(screen.queryByRole('form', { name: 'Create a Space' })).not.toBeNull();
    act(() => {
      bridge.emit({ type: 'state', state: { spaces: { ...STATE.spaces!, current: 'b' } } });
    });
    expect(screen.queryByRole('form', { name: 'Create a Space' })).toBeNull();
    for (const region of covered()) expect(region.hasAttribute('inert')).toBe(false);
  });

  it('keeps the form while a state message does not change the current Space', () => {
    const { bridge } = setup();
    openForm();
    act(() => {
      bridge.emit({ type: 'state', state: { nav: { ...STATE.nav!, loading: true } } });
    });
    expect(screen.queryByRole('form', { name: 'Create a Space' })).not.toBeNull();
  });
});
