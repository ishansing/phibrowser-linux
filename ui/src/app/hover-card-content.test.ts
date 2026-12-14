// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What the Space hover card says, as Mac's SpaceHoverCard has it
// (SpacesStripView.swift:2709-2712 showsProfile; Shortcuts+Custom.swift:607
// keycapTokens; Mac f616b194).
import { describe, expect, it } from 'vitest';
import { shortcutTokens, showsProfile } from './hover-card-content';
import type { SpaceItem } from '../bridge';

const space = (over: Partial<SpaceItem> = {}): SpaceItem => ({
  id: 's',
  name: 'S',
  color: '#112233',
  icon: 'phi:phi-icon-mail',
  theme: '',
  profile: 'Person 1',
  profile_id: 'Default',
  ...over,
});

describe('showsProfile', () => {
  it('hides the profile when the user has one profile and the Space is bound to it', () => {
    expect(showsProfile(space(), [{ id: 'Default', name: 'Person 1' }])).toBe(false);
  });

  it('shows it with two profiles, also for the first', () => {
    const two = [
      { id: 'Default', name: 'Person 1' },
      { id: 'Profile 2', name: 'Work' },
    ];
    expect(showsProfile(space(), two)).toBe(true);
    expect(showsProfile(space({ profile: 'Work', profile_id: 'Profile 2' }), two)).toBe(true);
  });

  it('shows it for a Space bound to another profile than the only one listed', () => {
    expect(
      showsProfile(space({ profile: 'Work', profile_id: 'Profile 2' }), [
        { id: 'Default', name: 'Person 1' },
      ]),
    ).toBe(true);
  });

  it('shows it while the profile list has not come yet', () => {
    expect(showsProfile(space(), [])).toBe(true);
  });

  it('shows nothing for a Space the client has no profile name for (Incognito, unlisted)', () => {
    expect(showsProfile(space({ profile: '' }), [])).toBe(false);
    expect(
      showsProfile(space({ profile: '' }), [
        { id: 'A', name: 'a' },
        { id: 'B', name: 'b' },
      ]),
    ).toBe(false);
  });
});

describe('shortcutTokens', () => {
  it('is Ctrl and the digit, one token each, for the first nine Spaces', () => {
    expect(shortcutTokens(0)).toEqual(['Ctrl', '1']);
    expect(shortcutTokens(8)).toEqual(['Ctrl', '9']);
  });

  it('is empty from the tenth Space on', () => {
    expect(shortcutTokens(9)).toEqual([]);
    expect(shortcutTokens(40)).toEqual([]);
  });
});
