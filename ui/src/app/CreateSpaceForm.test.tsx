// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The create form.
import { act, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, beforeAll, describe, expect, it, vi } from 'vitest';
import { CreateSpaceForm } from './CreateSpaceForm';
import { loadEmojiCatalog } from './emoji-catalog';
import { newDraft, type CreateDraft } from './create-draft';
import { PHI_ICONS } from './phi-icons.generated';
import { t } from './i18n';
import { THEMES } from './themes';
import { makeClient } from './test-helpers';
import type { ProfileItem, ShellState, SpaceItem } from '../bridge';

const DRAFT: CreateDraft = { icon: 'phi:phi-icon-cake', theme: 'mint' };

const PROFILES: readonly ProfileItem[] = [
  { id: 'Default', name: 'Your Phi' },
  { id: 'Profile 1', name: 'Work' },
];

function space(id: string, profileId: string): SpaceItem {
  return {
    id,
    name: `Space ${id}`,
    color: '#000000',
    icon: 'phi:phi-icon-mail',
    theme: '',
    profile: '',
    profile_id: profileId,
  };
}

/** The window shows `current`; a is of Default, w of Profile 1, i of none offered. */
function spacesState(current = 'a', profiles = PROFILES): ShellState {
  return {
    spaces: {
      items: [space('a', 'Default'), space('w', 'Profile 1'), space('i', 'Default::incognito')],
      current,
      profiles,
    },
  };
}

function setup(draft: CreateDraft = DRAFT, state: ShellState = spacesState()) {
  const utils = makeClient();
  utils.emit(state);
  const onChange = vi.fn();
  const onClose = vi.fn();
  const view = render(
    <CreateSpaceForm client={utils.client} draft={draft} onChange={onChange} onClose={onClose} />,
  );
  return { ...utils, onChange, onClose, view };
}

function mockScheme(dark: boolean) {
  vi.stubGlobal(
    'matchMedia',
    vi
      .fn()
      .mockReturnValue({ matches: dark, addEventListener: vi.fn(), removeEventListener: vi.fn() }),
  );
}

afterEach(() => {
  vi.unstubAllGlobals();
});

describe('what the form shows, top to bottom', () => {
  it('has the title, the subtitle, the name field and the two buttons, in Mac\u2019s words', () => {
    setup();
    expect(screen.getByRole('heading', { name: 'Create a Space' })).not.toBeNull();
    expect(screen.getByText('Each space has its own independent bookmarks')).not.toBeNull();
    const name = screen.getByRole('textbox', { name: 'Space name' });
    expect(name.getAttribute('placeholder')).toBe('Space name');
    expect(screen.getByRole('button', { name: 'Create Space' })).not.toBeNull();
    expect(screen.getByRole('button', { name: 'Cancel' })).not.toBeNull();
    // The order on the page.
    const order = [
      screen.getByRole('heading', { name: 'Create a Space' }),
      name,
      screen.getByText('Profile'),
      screen.getByRole('textbox', { name: 'Search icons' }),
      screen.getByRole('group', { name: 'Color' }),
      screen.getByRole('button', { name: 'Create Space' }),
      screen.getByRole('button', { name: 'Cancel' }),
    ];
    for (let i = 1; i < order.length; i += 1) {
      expect(
        order[i - 1]!.compareDocumentPosition(order[i]!) & Node.DOCUMENT_POSITION_FOLLOWING,
      ).toBe(Node.DOCUMENT_POSITION_FOLLOWING);
    }
  });

  it('puts the keyboard in the name field when it opens', () => {
    setup();
    expect(document.activeElement).toBe(screen.getByRole('textbox', { name: 'Space name' }));
  });

  it('takes all its words from the catalogs', () => {
    expect(t('sidebar.createSpace.title')).toBe('Create a Space');
    expect(t('sidebar.createSpace.subtitle')).toBe('Each space has its own independent bookmarks');
    expect(t('sidebar.createSpace.nameField.placeholder')).toBe('Space name');
    expect(t('sidebar.createSpace.createButton')).toBe('Create Space');
    expect(t('sidebar.createSpace.cancelButton')).toBe('Cancel');
    expect(t('sidebar.createSpace.colorPicker.label')).toBe('Color');
    expect(t('sidebar.spacesStrip.addSpaceButtonTooltip')).toBe('New Space');
    expect(t('common.iconPicker.iconsSearchPlaceholder')).toBe('Search icons');
    expect(t('common.iconPicker.searchEmptyMessage')).toBe('No results');
  });
});

// The chooser shows once the emoji catalog is in; loaded once here.
// As on a machine that draws every emoji (IconChooser.listed.test.tsx: the
// emoji it does not draw).
beforeAll(async () => {
  await loadEmojiCatalog(() => true);
});

describe('the icon picker', () => {
  it('has the 158 Phi icons, the chosen one marked', () => {
    setup();
    const grid = screen.getByRole('group', { name: 'Icon' });
    const buttons = grid.querySelectorAll('button');
    expect(buttons).toHaveLength(158);
    expect(grid.querySelectorAll('button[aria-pressed="true"]')).toHaveLength(1);
    expect(screen.getByRole('button', { name: 'cake' }).getAttribute('aria-pressed')).toBe('true');
  });

  // The create panel embeds the same two-tab picker
  // (CreateSpacePanel.swift:206-219).
  it('has the tabs Icon and Emoji, on Icon for the Phi icon it starts with', () => {
    setup();
    const tabs = screen.getAllByRole('tab');
    expect(tabs.map((tab) => tab.textContent)).toEqual(['Icon', 'Emoji']);
    expect(tabs[0]!.getAttribute('aria-selected')).toBe('true');
  });

  it('chooses an emoji from the Emoji tab as the draft\u2019s icon', () => {
    const { onChange } = setup();
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'rocket' }));
    expect(onChange).toHaveBeenCalledWith({ icon: 'emoji:1F680', theme: 'mint' });
  });

  it('chooses a skin form from the row an emoji with variants opens', () => {
    const { onChange } = setup();
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'thumbs up' }));
    expect(onChange).not.toHaveBeenCalled();
    fireEvent.click(screen.getByRole('button', { name: 'thumbs up: dark skin tone' }));
    expect(onChange).toHaveBeenCalledWith({ icon: 'emoji:1F44D-1F3FF', theme: 'mint' });
  });

  it('closes only the row of skin forms on Escape, then the form', () => {
    const { onClose } = setup();
    fireEvent.click(screen.getByRole('tab', { name: 'Emoji' }));
    fireEvent.click(screen.getByRole('button', { name: 'thumbs up' }));
    fireEvent.keyDown(screen.getByRole('button', { name: 'thumbs up: dark skin tone' }), {
      key: 'Escape',
    });
    expect(document.querySelector('.emoji-skin-row')).toBeNull();
    expect(onClose).not.toHaveBeenCalled();
    fireEvent.keyDown(screen.getByRole('button', { name: 'thumbs up' }), { key: 'Escape' });
    expect(onClose).toHaveBeenCalledTimes(1);
  });

  it('opens on Emoji with the cell marked when the draft holds an emoji', () => {
    setup({ icon: 'emoji:1F680', theme: 'mint' });
    expect(screen.getByRole('tab', { name: 'Emoji' }).getAttribute('aria-selected')).toBe('true');
    expect(screen.getByRole('button', { name: 'rocket' }).getAttribute('aria-pressed')).toBe(
      'true',
    );
  });

  it('finds a new picture icon and the characters by Mac\u2019s search rule', () => {
    setup();
    const search = screen.getByRole('textbox', { name: 'Search icons' });
    fireEvent.change(search, { target: { value: 'academic cap' } });
    expect(screen.getByRole('button', { name: 'academic-cap' })).not.toBeNull();
    fireEvent.change(search, { target: { value: 'letter-a' } });
    expect(screen.getByRole('group', { name: 'Icon' }).querySelectorAll('button')).toHaveLength(1);
    expect(screen.getByRole('button', { name: 'A' })).not.toBeNull();
  });

  it('chooses an icon by clicking it', () => {
    const { onChange } = setup();
    fireEvent.click(screen.getByRole('button', { name: 'cloud' }));
    expect(onChange).toHaveBeenCalledWith({ icon: 'phi:phi-icon-cloud', theme: 'mint' });
  });

  it('searches by name, letters and symbols included, and says when nothing is found', () => {
    setup();
    const search = screen.getByRole('textbox', { name: 'Search icons' });
    fireEvent.change(search, { target: { value: 'MAIL' } });
    expect(
      screen.getByRole('group', { name: 'Icon' }).querySelectorAll('button').length,
    ).toBeGreaterThanOrEqual(1);
    expect(screen.getByRole('button', { name: 'mail' })).not.toBeNull();
    expect(screen.queryByRole('button', { name: 'cake' })).toBeNull();
    fireEvent.change(search, { target: { value: '?' } });
    expect(screen.getByRole('button', { name: '?' })).not.toBeNull();
    fireEvent.change(search, { target: { value: 'zzzz' } });
    expect(screen.getByText('No results')).not.toBeNull();
    expect(screen.getByRole('group', { name: 'Icon' }).querySelectorAll('button')).toHaveLength(0);
  });
});

describe('the colour row', () => {
  it('has the 8 built-in themes as swatches in Mac\u2019s order, the chosen one pressed', () => {
    setup();
    const swatches = screen.getByRole('group', { name: 'Color' }).querySelectorAll('button');
    expect([...swatches].map((swatch) => swatch.getAttribute('aria-label'))).toEqual(
      THEMES.map((theme) => theme.name),
    );
    expect([...swatches].map((swatch) => swatch.getAttribute('aria-pressed'))).toEqual(
      THEMES.map((theme) => String(theme.id === 'mint')),
    );
  });

  it('chooses a theme by clicking its swatch', () => {
    const { onChange } = setup();
    fireEvent.click(screen.getByRole('button', { name: 'Coral' }));
    expect(onChange).toHaveBeenCalledWith({ icon: 'phi:phi-icon-cake', theme: 'coral' });
  });

  it('paints the Create button in the chosen theme\u2019s colour', () => {
    setup();
    const style = screen.getByRole('button', { name: 'Create Space' }).getAttribute('style') ?? '';
    expect(style).toContain('--space-accent-light: #73BD4B');
    expect(style).toContain('--space-accent-dark: #48802A');
  });
});

describe('a new draft (random, the theme not the current Space\u2019s)', () => {
  it('takes a Phi icon at random from the set', () => {
    expect(newDraft('pure', () => 0).icon).toBe('phi:phi-icon-mail');
    expect(newDraft('pure', () => 0.999999).icon).toBe(
      `phi:phi-icon-${PHI_ICONS[PHI_ICONS.length - 1]!.id}`,
    );
  });

  it('takes a built-in theme at random, never the current one', () => {
    const picked = new Set<string>();
    for (let step = 0; step < 100; step += 1) {
      picked.add(newDraft('mint', () => step / 100).theme);
    }
    expect(picked.has('mint')).toBe(false);
    expect(picked.size).toBe(7);
    expect(newDraft('', () => 0).theme).toBe('mint'); // No pin = Pure: not Pure.
  });
});

describe('creating', () => {
  it('sends what was typed with the icon, the theme and the overlay colour (light)', () => {
    mockScheme(false);
    const { bridge } = setup();
    const name = screen.getByRole('textbox', { name: 'Space name' });
    fireEvent.change(name, { target: { value: '  Work  ' } });
    fireEvent.keyDown(name, { key: 'Enter' });
    expect(bridge.sent).toEqual([
      {
        type: 'space_create',
        name: '  Work  ',
        icon: 'phi:phi-icon-cake',
        theme: 'mint',
        color: '#8AE25A',
        profile: 'Default',
      },
    ]);
  });

  it('sends the dark overlay colour when the window is dark', () => {
    mockScheme(true);
    const { bridge } = setup();
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(bridge.sent).toMatchObject([{ type: 'space_create', color: '#1B380B' }]);
  });

  it('is always possible: an empty name is sent as it is, the client names the Space', () => {
    const { bridge } = setup();
    const button = screen.getByRole<HTMLButtonElement>('button', { name: 'Create Space' });
    expect(button.disabled).toBe(false);
    fireEvent.click(button);
    expect(bridge.sent).toMatchObject([{ type: 'space_create', name: '' }]);
  });

  it('asks once, however often Enter or the button is pressed meanwhile', () => {
    const { bridge } = setup();
    const name = screen.getByRole('textbox', { name: 'Space name' });
    fireEvent.keyDown(name, { key: 'Enter' });
    fireEvent.keyDown(name, { key: 'Enter' });
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(bridge.sent).toHaveLength(1);
  });

  it('does not take Enter that ends an input method composition', () => {
    const { bridge } = setup();
    fireEvent.keyDown(screen.getByRole('textbox', { name: 'Space name' }), {
      key: 'Enter',
      isComposing: true,
    });
    expect(bridge.sent).toEqual([]);
  });

  it('closes when the client says it was made', () => {
    const { bridge, onClose } = setup();
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(onClose).not.toHaveBeenCalled(); // Not before the answer.
    act(() => {
      bridge.emit({ type: 'space_create_result', ok: true });
    });
    expect(onClose).toHaveBeenCalledTimes(1);
  });
});

describe('a store that refuses', () => {
  it('says so, stays open with what was typed, and can be tried again', () => {
    const { bridge, onClose } = setup();
    const name = screen.getByRole<HTMLInputElement>('textbox', { name: 'Space name' });
    fireEvent.change(name, { target: { value: 'Work' } });
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    act(() => {
      bridge.emit({ type: 'space_create_result', ok: false });
    });
    expect(screen.getByRole('alert').textContent).toBe('Could not create the Space.');
    expect(onClose).not.toHaveBeenCalled();
    expect(name.value).toBe('Work');
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(bridge.sent).toHaveLength(2);
    expect(screen.queryByRole('alert')).toBeNull(); // Asking again clears it.
  });

  it('ignores an answer it did not ask for', () => {
    const { bridge, onClose } = setup();
    act(() => {
      bridge.emit({ type: 'space_create_result', ok: true });
    });
    expect(onClose).not.toHaveBeenCalled();
  });
});

describe('leaving without creating', () => {
  it('closes on Escape, in the name field or elsewhere in the form, and writes nothing', () => {
    const { bridge, onClose } = setup();
    fireEvent.keyDown(screen.getByRole('textbox', { name: 'Space name' }), { key: 'Escape' });
    fireEvent.keyDown(screen.getByRole('button', { name: 'cloud' }), { key: 'Escape' });
    expect(onClose).toHaveBeenCalledTimes(2);
    expect(bridge.sent).toEqual([]);
  });

  it('does not take Escape that cancels an input method composition (the draft stays)', () => {
    const { onClose } = setup();
    const field = screen.getByRole('textbox', { name: 'Space name' });
    // keydown of the Escape that ends a composition: isComposing is true.
    const kept = fireEvent.keyDown(field, { key: 'Escape', isComposing: true });
    expect(onClose).not.toHaveBeenCalled();
    expect(kept).toBe(true); // Not prevented either: the input method owns it.
    fireEvent.keyDown(field, { key: 'Escape', isComposing: false });
    expect(onClose).toHaveBeenCalledTimes(1);
  });

  it('closes on Escape too when the keyboard is outside the form (a press on the strip left it there)', () => {
    const { bridge, onClose } = setup();
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(onClose).toHaveBeenCalledTimes(1);
    expect(bridge.sent).toEqual([]);
  });

  it('closes on Escape even when another field handles the key first (the address field under the form)', () => {
    const { onClose } = setup();
    const other = document.createElement('input');
    other.addEventListener('keydown', (event) => {
      event.preventDefault();
      event.stopPropagation();
    });
    document.body.append(other);
    fireEvent.keyDown(other, { key: 'Escape' });
    other.remove();
    expect(onClose).toHaveBeenCalledTimes(1);
  });

  it('stops listening for Escape when the form is gone', () => {
    const { onClose, view } = setup();
    view.unmount();
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(onClose).not.toHaveBeenCalled();
  });

  it('closes on Cancel and writes nothing', () => {
    const { bridge, onClose } = setup();
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    expect(onClose).toHaveBeenCalledTimes(1);
    expect(bridge.sent).toEqual([]);
  });
});

// Multiple profiles: Mac CreateSpacePanel.swift:236-250 (the row: "Profile",
// the pill at the right), :252-262 (the menu), :404-410 (the first value),
// :416-423 (New Profile...: the dialog; the new id is chosen when it comes).
describe('the Profile row', () => {
  const pill = () => screen.getByRole('button', { name: /^Profile: / });

  it('shows the profile of the Space the form was opened from', () => {
    setup(DRAFT, spacesState('w'));
    expect(screen.getByText('Profile')).not.toBeNull();
    expect(pill().textContent).toContain('Work');
    expect(pill().getAttribute('aria-label')).toBe('Profile: Work');
    expect(pill().getAttribute('aria-haspopup')).toBe('menu');
  });

  it('takes the first offered profile when that Space\u2019s is not offered', () => {
    const { bridge } = setup(DRAFT, spacesState('i', [PROFILES[1]!, PROFILES[0]!]));
    expect(pill().textContent).toContain('Work');
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(bridge.sent).toMatchObject([{ type: 'space_create', profile: 'Profile 1' }]);
  });

  it('asks the client for its menu under the pill', () => {
    const { bridge } = setup();
    vi.spyOn(pill(), 'getBoundingClientRect').mockReturnValue(
      DOMRect.fromRect({ x: 150.4, y: 80, width: 70, height: 20 }),
    );
    fireEvent.click(pill());
    expect(bridge.sent).toEqual([{ type: 'space_profile_menu', x: 150, y: 102 }]);
  });

  it('takes the profile the menu chose, and creates the Space in it', () => {
    const { bridge } = setup();
    act(() => {
      bridge.emit({ type: 'space_profile', profile: 'Profile 1' });
    });
    expect(pill().getAttribute('aria-label')).toBe('Profile: Work');
    fireEvent.click(screen.getByRole('button', { name: 'Create Space' }));
    expect(bridge.sent).toMatchObject([{ type: 'space_create', profile: 'Profile 1' }]);
  });

  // Mac sets the first value once, when the panel appears (onAppear,
  // CreateSpacePanel.swift:86): a later list does not move the choice.
  it('keeps its first value when the list changes while it is open', () => {
    const { emit } = setup();
    emit(spacesState('a', [PROFILES[1]!, PROFILES[0]!]));
    expect(pill().getAttribute('aria-label')).toBe('Profile: Your Phi');
    emit(spacesState('a', [PROFILES[1]!]));
    // Gone from the list: nothing is shown in its place, and Create sends it
    // (the client refuses it).
    expect(document.querySelector('.profile-pill')?.getAttribute('aria-label')).toBe('Profile: ');
  });

  it('follows a renamed profile', () => {
    const { emit } = setup();
    emit(spacesState('a', [{ id: 'Default', name: 'Personal' }, PROFILES[1]!]));
    expect(pill().getAttribute('aria-label')).toBe('Profile: Personal');
  });

  it('opens the New Profile dialog when the client says so, over the form', () => {
    const { bridge, onClose } = setup();
    act(() => {
      bridge.emit({ type: 'open_profile_dialog' });
    });
    const dialog = screen.getByRole('dialog', { name: 'New Profile' });
    expect(dialog.textContent).toContain(
      'Enter a name for the new profile. Each profile has its own cookies, history, and extensions.',
    );
    const field = screen.getByRole('textbox', { name: 'Profile name' });
    expect(document.activeElement).toBe(field);
    const create = screen.getByRole<HTMLButtonElement>('button', { name: 'Create' });
    // The name rule of the Profiles pane: another profile's name is refused.
    fireEvent.change(field, { target: { value: ' work ' } });
    expect(create.disabled).toBe(true);
    expect(dialog.textContent).toContain('A profile with this name already exists.');
    fireEvent.change(field, { target: { value: '  Home ' } });
    expect(create.disabled).toBe(false);
    fireEvent.click(create);
    expect(bridge.sent).toEqual([{ type: 'space_profile_create', text: 'Home' }]);
    expect(screen.queryByRole('dialog')).toBeNull();
    // The form stays, its choice unchanged until the client names the new one.
    expect(onClose).not.toHaveBeenCalled();
    expect(pill().getAttribute('aria-label')).toBe('Profile: Your Phi');
    act(() => {
      bridge.emit({
        type: 'state',
        state: spacesState('a', [...PROFILES, { id: 'Profile 2', name: 'Home' }]),
      });
      bridge.emit({ type: 'space_profile', profile: 'Profile 2' });
    });
    expect(pill().getAttribute('aria-label')).toBe('Profile: Home');
  });

  it('closes only the dialog on Escape, and Cancel leaves the choice', () => {
    const { bridge, onClose } = setup();
    act(() => {
      bridge.emit({ type: 'open_profile_dialog' });
    });
    fireEvent.keyDown(screen.getByRole('textbox', { name: 'Profile name' }), { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(onClose).not.toHaveBeenCalled();
    act(() => {
      bridge.emit({ type: 'open_profile_dialog' });
    });
    fireEvent.click(
      within(screen.getByRole('dialog', { name: 'New Profile' })).getByRole('button', {
        name: 'Cancel',
      }),
    );
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(onClose).not.toHaveBeenCalled();
    expect(bridge.sent).toEqual([]);
    expect(pill().getAttribute('aria-label')).toBe('Profile: Your Phi');
    // Escape with no dialog still closes the form.
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(onClose).toHaveBeenCalledTimes(1);
  });

  // Mac: the name field is first responder and
  // the New Profile prompt is a modal alert (CreateSpacePanel.swift:106,
  // :418-424), after which the field is still first responder (inferred from
  // AppKit): the dialog closing, either way, leaves the keyboard in the name.
  it.each([
    ['Cancel', 'Cancel'],
    ['Create', 'Create'],
  ])('puts the keyboard back in the name field when the dialog closes by %s', (_, label) => {
    const { bridge } = setup();
    const name = screen.getByRole<HTMLInputElement>('textbox', { name: 'Space name' });
    fireEvent.change(name, { target: { value: 'Workshop' } });
    name.setSelectionRange(2, 5);
    act(() => {
      bridge.emit({ type: 'open_profile_dialog' });
    });
    const dialog = screen.getByRole('dialog', { name: 'New Profile' });
    expect(document.activeElement).not.toBe(name);
    if (label === 'Create') {
      fireEvent.change(screen.getByRole('textbox', { name: 'Profile name' }), {
        target: { value: 'Home' },
      });
    }
    fireEvent.click(within(dialog).getByRole('button', { name: label }));
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(document.activeElement).toBe(name);
    expect([name.value, name.selectionStart, name.selectionEnd]).toEqual(['Workshop', 2, 5]);
  });

  it('puts the keyboard back in the name field when Escape closes the dialog', () => {
    const { bridge } = setup();
    act(() => {
      bridge.emit({ type: 'open_profile_dialog' });
    });
    fireEvent.keyDown(screen.getByRole('textbox', { name: 'Profile name' }), { key: 'Escape' });
    expect(screen.queryByRole('dialog')).toBeNull();
    expect(document.activeElement).toBe(screen.getByRole('textbox', { name: 'Space name' }));
  });

  it('has the row\u2019s word in the catalogs', () => {
    expect(t('sidebar.createSpace.profilePicker.label')).toBe('Profile');
  });
});
