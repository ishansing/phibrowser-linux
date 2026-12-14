// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The group overview (Mac GroupOverviewView.swift,
// GroupOverviewViewController.swift): where it sits, its header, the grid's
// columns, a card's parts, the placeholder preview, the presses and Escape.

import { fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import type { OpenGroupOverviewMessage } from '../bridge';
import { GroupOverview } from './GroupOverview';
import { overviewLayout } from './overview-layout';

const OVERVIEW: OpenGroupOverviewMessage = {
  type: 'open_group_overview',
  id: 41,
  x: 260,
  y: 40,
  width: 740,
  height: 560,
  group: 'g1',
  name: 'Work',
  title: 'Work',
  color: 'blue',
  cards: [
    { tab: 1, title: 'First page', url: 'http://127.0.0.1/a', favicon: 7, picture: 0, split: '' },
    { tab: 2, title: '', url: 'http://127.0.0.1/b', favicon: 0, picture: 5, split: '' },
  ],
};

function show(handlers: Partial<Parameters<typeof GroupOverview>[0]> = {}) {
  const onSelect = vi.fn();
  const onCloseTab = vi.fn();
  const onClose = vi.fn();
  const onNewTab = vi.fn();
  const onTitle = vi.fn();
  const onColor = vi.fn();
  const view = render(
    <GroupOverview
      overview={OVERVIEW}
      origin={{ x: 260, y: 40 }}
      onSelect={onSelect}
      onCloseTab={onCloseTab}
      onClose={onClose}
      onNewTab={onNewTab}
      onTitle={onTitle}
      onColor={onColor}
      {...handlers}
    />,
  );
  const update = (next: Partial<Parameters<typeof GroupOverview>[0]>) => {
    view.rerender(
      <GroupOverview
        overview={OVERVIEW}
        origin={{ x: 260, y: 40 }}
        onSelect={onSelect}
        onCloseTab={onCloseTab}
        onClose={onClose}
        onNewTab={onNewTab}
        onTitle={onTitle}
        onColor={onColor}
        {...next}
      />,
    );
  };
  return { onSelect, onCloseTab, onClose, onNewTab, onTitle, onColor, update };
}

const cards = () => screen.getAllByTestId('overview-card');

/** Tab 1, then the split of tabs 2 (left, with a picture) and 3 (right, untitled). */
const SPLIT: OpenGroupOverviewMessage = {
  ...OVERVIEW,
  cards: [
    { tab: 1, title: 'Plain', url: 'http://127.0.0.1/a', favicon: 0, picture: 0, split: '' },
    { tab: 2, title: 'Left', url: 'http://127.0.0.1/b', favicon: 7, picture: 5, split: 's1' },
    { tab: 3, title: '', url: 'http://127.0.0.1/c', favicon: 0, picture: 0, split: 's1' },
  ],
};
const parts = () => [...cards()[1]!.querySelectorAll<HTMLElement>('.overview-part')];

// Mac GroupOverviewView.swift:419-520 (GroupOverviewSplitCard).
describe('GroupOverview split card', () => {
  it('draws the panes of one split as one card, a picture and a footer part each', () => {
    show({ overview: SPLIT });
    expect(cards()).toHaveLength(2);
    const split = cards()[1]!;
    const previews = [...split.querySelectorAll('.overview-preview')];
    expect(previews.map((one) => one.getAttribute('data-picture'))).toEqual(['true', 'false']);
    expect(previews[0]!.querySelector('img')!.getAttribute('src')).toBe('/thumbnail/2/5.png');
    expect(split.querySelectorAll('.overview-split-separator')).toHaveLength(2);
    expect(parts().map((one) => one.querySelector('.overview-part-title')!.textContent)).toEqual([
      'Left',
      'http://127.0.0.1/c',
    ]);
    expect(parts()[0]!.querySelector('img.overview-icon')!.getAttribute('width')).toBe('14');
  });

  it("names each part by its tab's title and has a Close Tab button each", () => {
    show({ overview: SPLIT });
    const split = within(cards()[1]!);
    expect(split.getAllByRole('button').map((one) => one.getAttribute('aria-label'))).toEqual([
      'Left',
      'Close Tab',
      'http://127.0.0.1/c',
      'Close Tab',
    ]);
  });

  it("selects a pane's tab from its picture or its footer part", () => {
    const { onSelect, onCloseTab } = show({ overview: SPLIT });
    const pictures = [...cards()[1]!.querySelectorAll('.overview-pane')];
    fireEvent.click(pictures[0]!);
    fireEvent.click(pictures[1]!);
    fireEvent.click(within(cards()[1]!).getByRole('button', { name: 'Left' }));
    fireEvent.click(within(cards()[1]!).getByRole('button', { name: 'http://127.0.0.1/c' }));
    expect(onSelect.mock.calls).toEqual([[2], [3], [2], [3]]);
    expect(onCloseTab).not.toHaveBeenCalled();
  });

  // The picture's button is hidden from assistive tools: a press must not leave the focus on it.
  it("keeps the focus off a pane's picture", () => {
    show({ overview: SPLIT });
    expect(fireEvent.mouseDown(cards()[1]!.querySelector('.overview-pane')!)).toBe(false);
  });

  it('keeps the New Tab card last after a split card', () => {
    show({ overview: SPLIT });
    const grid = screen.getByTestId('overview-grid');
    expect(grid.lastElementChild).toBe(screen.getByTestId('overview-new-card'));
    expect(grid.children).toHaveLength(3);
  });

  it("closes that pane's tab only from its close button", () => {
    const { onSelect, onCloseTab } = show({ overview: SPLIT });
    for (const button of within(cards()[1]!).getAllByRole('button', { name: 'Close Tab' })) {
      fireEvent.click(button);
    }
    expect(onCloseTab.mock.calls).toEqual([[2], [3]]);
    expect(onSelect).not.toHaveBeenCalled();
  });

  // :432-476: a pane narrower than 90 keeps the icon and the close button only.
  it('drops the titles when a pane is narrower than 90', () => {
    const pane = (tab: number) => ({ ...SPLIT.cards[1]!, tab });
    show({ overview: { ...SPLIT, width: 270, cards: [pane(2), pane(3), pane(4)] } });
    const card = cards()[0]!;
    expect(card.querySelectorAll('.overview-part')).toHaveLength(3);
    expect(card.querySelector('.overview-part-title')).toBeNull();
    expect(within(card).getAllByRole('button', { name: 'Left' })).toHaveLength(3);
  });

  it('keeps two splits that stand next to each other apart', () => {
    const pane = (tab: number, split: string) => ({ ...SPLIT.cards[1]!, tab, split });
    show({
      overview: { ...SPLIT, cards: [pane(1, 's1'), pane(2, 's1'), pane(3, 's2'), pane(4, 's2')] },
    });
    expect(cards()).toHaveLength(2);
  });
});

describe('GroupOverview', () => {
  it('covers the content area, placed from the page origin', () => {
    render(
      <GroupOverview
        overview={OVERVIEW}
        origin={{ x: 0, y: 0 }}
        onSelect={vi.fn()}
        onCloseTab={vi.fn()}
        onClose={vi.fn()}
        onNewTab={vi.fn()}
        onTitle={vi.fn()}
        onColor={vi.fn()}
      />,
    );
    const root = screen.getByTestId('group-overview');
    expect(root.style.left).toBe('260px');
    expect(root.style.top).toBe('40px');
    expect(root.style.width).toBe('740px');
    expect(root.style.height).toBe('560px');
    // Where it is in the client area, for a reader of the page (the scenarios' clicks).
    expect(root.getAttribute('data-client-x')).toBe('260');
    expect(root.getAttribute('data-client-y')).toBe('40');
  });

  // :323-357: the colour dot, the title, the close button "Close Group Overview".
  it('has the header with the group colour, the title and the close button', () => {
    show();
    const header = screen.getByTestId('overview-header');
    expect(header.querySelector('.overview-dot')).not.toBeNull();
    expect(screen.getByTestId('group-overview').getAttribute('data-color')).toBe('blue');
    expect(within(header).getByRole('heading').textContent).toBe('Work');
    expect(within(header).getByRole('button', { name: 'Close Group Overview' })).toBeTruthy();
  });

  // :312-322: as many columns of 220 to 320 as fit, 18 between, 24 at the sides.
  it('lays the grid out by the content area width', () => {
    expect(overviewLayout(740)).toEqual({ columns: 2, cardWidth: 320 });
    expect(overviewLayout(1000)).toEqual({ columns: 4, cardWidth: 224 });
    expect(overviewLayout(300)).toEqual({ columns: 1, cardWidth: 252 });
    expect(overviewLayout(200)).toEqual({ columns: 1, cardWidth: 220 });
  });

  it('gives the grid the columns and the card width', () => {
    show();
    const grid = screen.getByTestId('overview-grid');
    expect(grid.style.gridTemplateColumns).toBe('repeat(2, 320px)');
    expect(cards()[0]!.style.width).toBe('320px');
  });

  // :360-416: the icon, the title (the url when empty), the close button "Close Tab".
  it('draws one card per member with its icon, title and close button', () => {
    show();
    expect(cards()).toHaveLength(2);
    const [first, second] = cards();
    const footer = (card: HTMLElement) => card.querySelector('.overview-footer')!;
    expect(footer(first!).querySelector('.overview-card-title')!.textContent).toBe('First page');
    expect(footer(first!).querySelector('img')!.getAttribute('src')).toBe('/favicon/1/7.png');
    expect(footer(second!).querySelector('.overview-card-title')!.textContent).toBe(
      'http://127.0.0.1/b',
    );
    expect(footer(second!).querySelector('img')).toBeNull();
    expect(footer(second!).querySelector('.overview-globe')).not.toBeNull();
    expect(within(first!).getByRole('button', { name: 'Close Tab' })).toBeTruthy();
  });

  // :194-212, :541-545: no thumbnail yet: the icon and the title on the group colour at 12%.
  it('draws the placeholder preview with the icon and the title', () => {
    show();
    const preview = cards()[0]!.querySelector('.overview-preview')!;
    expect(preview.querySelector('.overview-preview-title')!.textContent).toBe('First page');
    expect(preview.querySelector('img')!.getAttribute('src')).toBe('/favicon/1/7.png');
  });

  // Mac :194-203, :541-548: a member with Chromium's cached thumbnail shows it in the preview,
  // filling the 16:10 area and cut; the placeholder stays only without one.
  it('draws the page picture in the preview when the card has one', () => {
    show();
    const preview = cards()[1]!.querySelector('.overview-preview')!;
    const picture = preview.querySelector('img.overview-picture')!;
    expect(picture.getAttribute('src')).toBe('/thumbnail/2/5.png');
    expect(preview.querySelector('.overview-preview-title')).toBeNull();
    expect(cards()[0]!.querySelector('.overview-picture')).toBeNull();
  });

  // A picture that cannot be loaded (the member left between the message and the request)
  // falls back to the placeholder.
  it('falls back to the placeholder when the picture cannot be loaded', () => {
    show();
    fireEvent.error(cards()[1]!.querySelector('img.overview-picture')!);
    const preview = cards()[1]!.querySelector('.overview-preview')!;
    expect(preview.querySelector('.overview-picture')).toBeNull();
    expect(preview.querySelector('.overview-preview-title')!.textContent).toBe(
      'http://127.0.0.1/b',
    );
  });

  // GroupOverviewViewController.swift:52-60.
  it('selects a card on its press and closes its tab from its close button', () => {
    const { onSelect, onCloseTab } = show();
    fireEvent.click(within(cards()[1]!).getByRole('button', { name: 'http://127.0.0.1/b' }));
    expect(onSelect).toHaveBeenCalledWith(2);
    fireEvent.click(within(cards()[0]!).getByRole('button', { name: 'Close Tab' }));
    expect(onCloseTab).toHaveBeenCalledWith(1);
    expect(onSelect).toHaveBeenCalledTimes(1);
  });

  // :64-66 and :79-91.
  it('closes from the header button and on Escape', () => {
    const { onClose } = show();
    fireEvent.click(screen.getByRole('button', { name: 'Close Group Overview' }));
    expect(onClose).toHaveBeenCalledTimes(1);
    fireEvent.keyDown(window, { key: 'Escape' });
    expect(onClose).toHaveBeenCalledTimes(2);
  });

  it('leaves Escape to an item open above it', () => {
    const { onClose } = show({ covered: true });
    fireEvent.keyDown(window, { key: 'Escape' });
    expect(onClose).not.toHaveBeenCalled();
  });

  // Mac :326-356 and :603-650: the dot, the title and a chevron are one button that opens the
  // editor; the field starts with the group's own title.
  const headerButton = () => screen.getByRole('button', { name: 'Work' });
  const field = () => screen.getByRole<HTMLInputElement>('textbox');
  const noField = () => screen.queryByRole('textbox');

  it('opens the editor from the header button', () => {
    show();
    expect(noField()).toBeNull();
    expect(headerButton().querySelector('.overview-dot')).not.toBeNull();
    expect(headerButton().querySelector('.overview-chevron')).not.toBeNull();
    fireEvent.click(headerButton());
    expect(field().value).toBe('Work');
    expect(field().placeholder).toBe('Name group');
    expect(field().getAttribute('aria-label')).toBe('Name group');
    expect(document.activeElement).toBe(field());
  });

  it('starts the field empty for a group without a title', () => {
    show({ overview: { ...OVERVIEW, name: '', title: 'Blue' } });
    fireEvent.click(screen.getByRole('button', { name: 'Blue' }));
    expect(field().value).toBe('');
  });

  // :627 (.onSubmit): Enter commits and the editor stays.
  it('sends the draft as it is typed and commits it on Enter', () => {
    const { onTitle, onClose } = show();
    fireEvent.click(headerButton());
    fireEvent.change(field(), { target: { value: 'Reading' } });
    expect(onTitle).toHaveBeenLastCalledWith('draft', 'Reading');
    fireEvent.keyDown(field(), { key: 'Enter' });
    expect(onTitle).toHaveBeenLastCalledWith('commit', 'Reading');
    expect(field()).toBeTruthy();
    expect(onClose).not.toHaveBeenCalled();
  });

  it('leaves the Enter of an input method to it', () => {
    const { onTitle } = show();
    fireEvent.click(headerButton());
    fireEvent.keyDown(field(), { key: 'Enter', isComposing: true });
    expect(onTitle).not.toHaveBeenCalled();
  });

  // The popover takes its own Escape (the overview's monitor is the main window's only,
  // GroupOverviewViewController.swift:79-91) and commits as it goes (:644-649).
  it('closes only the editor on Escape, committing', () => {
    const { onTitle, onClose } = show();
    fireEvent.click(headerButton());
    fireEvent.change(field(), { target: { value: 'Reading' } });
    fireEvent.keyDown(field(), { key: 'Escape' });
    expect(noField()).toBeNull();
    expect(onTitle).toHaveBeenLastCalledWith('commit', 'Reading');
    expect(onClose).not.toHaveBeenCalled();
    fireEvent.keyDown(window, { key: 'Escape' });
    expect(onClose).toHaveBeenCalledTimes(1);
  });

  it('closes and commits on a press outside, which reaches nothing else', () => {
    const { onTitle, onSelect } = show();
    fireEvent.click(headerButton());
    const card = within(cards()[0]!).getByRole('button', { name: 'First page' });
    fireEvent.pointerDown(card);
    fireEvent.click(card);
    expect(noField()).toBeNull();
    expect(onTitle).toHaveBeenLastCalledWith('commit', 'Work');
    expect(onSelect).not.toHaveBeenCalled();
    fireEvent.pointerDown(card);
    fireEvent.click(card);
    expect(onSelect).toHaveBeenCalledWith(1);
  });

  // The page losing the keyboard, or an item above taking it, blurs the field.
  it('closes and commits when the keyboard leaves the editor, not within it', () => {
    const { onTitle } = show();
    fireEvent.click(headerButton());
    fireEvent.blur(field(), { relatedTarget: screen.getByRole('button', { name: 'Red' }) });
    expect(field()).toBeTruthy();
    expect(onTitle).not.toHaveBeenCalled();
    fireEvent.blur(field());
    expect(noField()).toBeNull();
    expect(onTitle).toHaveBeenCalledExactlyOnceWith('commit', 'Work');
  });

  it('closes the editor when another group is shown', () => {
    const { update } = show();
    fireEvent.click(headerButton());
    update({ overview: { ...OVERVIEW, group: 'g2' } });
    expect(noField()).toBeNull();
  });

  // :652-684: the nine colours, each named, the chosen one marked; a press applies at once and
  // the editor stays; nothing is drawn before the next snapshot.
  it('offers the nine colours and reports a press', () => {
    const { onColor } = show();
    fireEvent.click(headerButton());
    const names = ['Grey', 'Blue', 'Red', 'Yellow', 'Green', 'Pink', 'Purple', 'Cyan', 'Orange'];
    const swatches = names.map((name) => screen.getByRole('button', { name }));
    expect(swatches.map((swatch) => swatch.getAttribute('aria-pressed'))).toEqual(
      names.map((name) => String(name === 'Blue')),
    );
    fireEvent.pointerDown(swatches[2]!);
    fireEvent.click(swatches[2]!);
    expect(onColor).toHaveBeenCalledWith('red');
    expect(field()).toBeTruthy();
    expect(swatches[1]!.getAttribute('aria-pressed')).toBe('true');
  });

  // :298-302, :564-600: the last card of the grid.
  it('ends the grid with the "New Tab" card', () => {
    const { onNewTab } = show();
    const grid = screen.getByTestId('overview-grid');
    const last = screen.getByTestId('overview-new-card');
    expect(grid.lastElementChild).toBe(last);
    expect(last.textContent).toBe('New Tab');
    expect(last.style.width).toBe('320px');
    fireEvent.click(within(last).getByRole('button', { name: 'New Tab' }));
    expect(onNewTab).toHaveBeenCalledTimes(1);
  });

  // Only a press outside closes: the padding and the gaps between the colours are the editor.
  it("keeps the keyboard in the field on a press on the editor's own ground", () => {
    const { onTitle } = show();
    fireEvent.click(headerButton());
    const editor = screen.getByTestId('overview-editor');
    // A prevented pointerdown moves no focus.
    expect(fireEvent.pointerDown(editor)).toBe(false);
    expect(fireEvent.pointerDown(editor.querySelector('.overview-colors')!)).toBe(false);
    expect(fireEvent.pointerDown(field())).toBe(true);
    expect(onTitle).not.toHaveBeenCalled();
  });

  it('does not bring the editor back when its group is shown again', () => {
    const { update } = show();
    fireEvent.click(headerButton());
    update({ overview: { ...OVERVIEW, group: 'g2' } });
    update({});
    expect(noField()).toBeNull();
  });

  it('leaves the Escape of an input method to it', () => {
    const { onTitle, onClose } = show();
    fireEvent.click(headerButton());
    fireEvent.keyDown(field(), { key: 'Escape', isComposing: true });
    expect(field()).toBeTruthy();
    expect(onTitle).not.toHaveBeenCalled();
    expect(onClose).not.toHaveBeenCalled();
  });
});
