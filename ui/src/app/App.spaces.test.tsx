// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Spaces in the whole page: the strip in the sidebar, the create form over the
// rest of the sidebar, and the window taking the colours of the Space.
import { act, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { loadEmojiCatalog } from './emoji-catalog';
import { createClientStore, FakeBridge, type ShellState, type SpaceItem } from '../bridge';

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

// The form's icon chooser shows once the emoji catalog is in; loaded once here.
// As on a machine that draws every emoji (IconChooser.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', FakeResizeObserver);
  vi.spyOn(Math, 'random').mockReturnValue(0);
});
afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

const item = (id: string, theme: string): SpaceItem => ({
  id,
  name: `Space ${id}`,
  color: '#000000',
  icon: 'phi:phi-icon-mail',
  theme,
  profile: '',
  profile_id: 'Default',
});
const spaces = (current: string): ShellState => ({
  spaces: { items: [item('a', ''), item('b', 'mint'), item('c', 'coral')], current, profiles: [] },
});

function setup() {
  const bridge = new FakeBridge();
  const client = createClientStore(bridge);
  render(<App client={client} />);
  const emit = (state: ShellState) => {
    act(() => {
      bridge.emit({ type: 'state', state });
    });
  };
  const shell = () => {
    const element = document.querySelector<HTMLElement>('.shell');
    if (!element) throw new Error('no shell');
    return element;
  };
  const sidebarLight = () => shell().style.getPropertyValue('--space-sidebar-light');
  return { bridge, emit, shell, sidebarLight };
}

describe("the hover card takes the window's colours (Mac SpacesStripView.swift:2697-2700)", () => {
  it("sends the current Space's theme colour, light", () => {
    vi.useFakeTimers();
    const { bridge, emit } = setup();
    emit(spaces('c'));
    // A real pointer: the enter, then a move that moved.
    fireEvent.pointerEnter(screen.getByRole('button', { name: 'Space a' }));
    fireEvent.pointerMove(screen.getByRole('button', { name: 'Space a' }), { movementX: 1 });
    act(() => {
      vi.advanceTimersByTime(300);
    });
    vi.useRealTimers();
    expect(bridge.sent.filter((m) => m.type === 'space_card').at(-1)).toMatchObject({
      name: 'Space a',
      accent: '#D95757',
      dark: false,
    });
  });
});

describe('the window takes the theme of the current Space', () => {
  it('shows a Space with no pinned theme in the default, Pure', () => {
    const { emit, sidebarLight } = setup();
    emit(spaces('a'));
    expect(sidebarLight()).toBe('#DADADA');
  });

  it('changes colour when the window switches Space, and back', () => {
    const { emit, sidebarLight, shell } = setup();
    emit(spaces('b'));
    expect(sidebarLight()).toBe('#B5D896');
    expect(shell().style.getPropertyValue('--space-accent-dark')).toBe('#48802A');
    emit(spaces('c'));
    expect(sidebarLight()).not.toBe('#B5D896');
    expect(shell().style.getPropertyValue('--space-sidebar-dark')).toBe('#3B2D2C');
    emit(spaces('b'));
    expect(sidebarLight()).toBe('#B5D896');
  });

  it('has a colour before the client has said anything (Pure)', () => {
    const { sidebarLight } = setup();
    expect(sidebarLight()).toBe('#DADADA');
  });
});

describe('the create form in the sidebar', () => {
  it('opens from the + button, over the sidebar, with the strip left as it is', () => {
    const { emit } = setup();
    emit(spaces('a'));
    expect(screen.queryByRole('heading', { name: 'Create a Space' })).toBeNull();
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    const form = screen.getByRole('form', { name: 'Create a Space' });
    expect(form.closest('.sidebar')).not.toBeNull();
    // The strip is still there, with the dashed placeholder after the current Space.
    expect(screen.getByRole('button', { name: 'Space a' })).not.toBeNull();
    expect(document.querySelector('.space-item.creating')).not.toBeNull();
  });

  it('starts from a random icon and a theme that is not the current Space\u2019s', () => {
    const { emit, bridge } = setup();
    emit(spaces('b')); // Mint.
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(
      bridge.sent.filter(
        (message) => message.type !== 'island_colors' && message.type !== 'split_style',
      ),
    ).toMatchObject([
      { type: 'space_create', icon: 'phi:phi-icon-mail', theme: 'pure' }, // random() = 0: the first that is not mint.
    ]);
  });

  it('previews the chosen theme on the whole window, and gives it back on Cancel', () => {
    const { emit, sidebarLight } = setup();
    emit(spaces('b')); // Mint.
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    expect(sidebarLight()).toBe('#DADADA'); // The draft: Pure.
    fireEvent.click(screen.getByRole('button', { name: 'Coral' }));
    expect(sidebarLight()).not.toBe('#DADADA');
    fireEvent.keyDown(screen.getByRole('textbox', { name: 'Space name' }), { key: 'Escape' });
    expect(screen.queryByRole('heading', { name: 'Create a Space' })).toBeNull();
    expect(sidebarLight()).toBe('#B5D896');
  });

  it('shows the placeholder with the icon being chosen', () => {
    const { emit } = setup();
    emit(spaces('a'));
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    const before = document.querySelector('.space-item.creating')?.innerHTML;
    fireEvent.click(screen.getByRole('button', { name: 'cloud' }));
    const after = document.querySelector('.space-item.creating')?.innerHTML;
    expect(after).not.toBe(before);
    expect(after).toContain('<svg');
  });

  // Mac mirrors every pick on the placeholder
  // (CreateSpacePanel.swift:108-110, SpacesStripView.swift:1244-1266).
  it('shows an emoji picked in the form on the placeholder at once', () => {
    const { emit } = setup();
    emit(spaces('a'));
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'rocket' }));
    const placeholder = document.querySelector('.space-item.creating')!;
    expect(placeholder.textContent).toBe('\u{1F680}');
    expect(placeholder.querySelector('svg')).toBeNull();
  });

  it('sends the emoji picked in the form as the new Space\u2019s icon', () => {
    const { emit, bridge } = setup();
    emit(spaces('a'));
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'rocket' }));
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(bridge.sent).toContainEqual(
      expect.objectContaining({ type: 'space_create', icon: 'emoji:1F680' }),
    );
  });

  it('closes when the client says the Space was made, and the colours stay the new Space\u2019s', () => {
    const { emit, bridge, sidebarLight } = setup();
    emit(spaces('a'));
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    // The client switches this window to the new Space, then answers.
    emit({
      spaces: {
        items: [item('a', ''), item('n', 'mint'), item('b', 'mint'), item('c', 'coral')],
        current: 'n',
        profiles: [],
      },
    });
    act(() => {
      bridge.emit({ type: 'space_create_result', ok: true });
    });
    expect(screen.queryByRole('heading', { name: 'Create a Space' })).toBeNull();
    expect(sidebarLight()).toBe('#B5D896');
    expect(screen.getByRole('button', { name: 'Space n' }).getAttribute('aria-pressed')).toBe(
      'true',
    );
  });

  it('keeps its listeners while state messages arrive (they are not torn down and set up again)', () => {
    const { bridge, emit } = setup();
    emit(spaces('a'));
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    const addListenerSpy = vi.spyOn(document, 'addEventListener');
    emit(spaces('a'));
    emit({ ...spaces('a'), tabs: { items: [] } });
    emit({ tabs: { items: [] } });
    expect(addListenerSpy.mock.calls.filter(([type]) => type === 'keydown')).toEqual([]);
    // The form still answers the client afterwards.
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    act(() => {
      bridge.emit({ type: 'space_create_result', ok: true });
    });
    expect(screen.queryByRole('form', { name: 'Create a Space' })).toBeNull();
    addListenerSpy.mockRestore();
  });

  it('does not open a second form while one is open', () => {
    const { emit } = setup();
    emit(spaces('a'));
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    fireEvent.click(screen.getByRole('button', { name: 'New Space' }));
    expect(screen.getAllByRole('heading', { name: 'Create a Space' })).toHaveLength(1);
  });
});
