// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import { FakeOverlayBridge, type OpenInputMessage } from '../bridge';
import { InputPanel, type Pick } from './InputPanel';

function setup(overrides: Partial<OpenInputMessage> = {}, origin = { x: 0, y: 0 }) {
  const panel: OpenInputMessage = {
    type: 'open_input',
    id: 12,
    text: 'phi://settings',
    placeholder: 'Search or Enter URL',
    x: 270,
    y: 80,
    width: 460,
    keywordSpace: false,
    ...overrides,
  };
  const onSubmit = vi.fn<(text: string, pick?: Pick) => void>();
  const onDismiss = vi.fn<(reason: 'escape' | 'key') => void>();
  const bridge = new FakeOverlayBridge();
  const view = render(
    <InputPanel
      panel={panel}
      origin={origin}
      bridge={bridge}
      onSubmit={onSubmit}
      onDismiss={onDismiss}
    />,
  );
  const field = screen.getByRole<HTMLInputElement>('textbox', { name: 'Address' });
  return { ...view, field, onSubmit, onDismiss, bridge };
}

describe('InputPanel', () => {
  it('shows the text selected, with the keyboard, at its place', () => {
    const { field, container } = setup({}, { x: 10, y: 20 });
    expect(field.value).toBe('phi://settings');
    expect(document.activeElement).toBe(field);
    expect(field.selectionStart).toBe(0);
    expect(field.selectionEnd).toBe('phi://settings'.length);
    const box = container.querySelector<HTMLElement>('.input-panel');
    expect(box?.style.left).toBe('260px');
    expect(box?.style.top).toBe('60px');
    expect(box?.style.width).toBe('460px');
    expect(field.placeholder).toBe('Search or Enter URL');
  });

  it('submits the typed text on Enter', () => {
    const { field, onSubmit } = setup();
    fireEvent.change(field, { target: { value: 'example.com' } });
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('example.com');
  });

  it('does not submit while an input method is composing', () => {
    const { field, onSubmit, onDismiss } = setup();
    fireEvent.keyDown(field, { key: 'Enter', isComposing: true });
    fireEvent.keyDown(field, { key: 'Escape', isComposing: true });
    expect(onSubmit).not.toHaveBeenCalled();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  it('closes on Escape, Ctrl+W and Ctrl+L', () => {
    const { field, onDismiss } = setup();
    fireEvent.keyDown(field, { key: 'Escape' });
    fireEvent.keyDown(field, { key: 'w', ctrlKey: true });
    fireEvent.keyDown(field, { key: 'L', ctrlKey: true });
    expect(onDismiss.mock.calls).toEqual([['escape'], ['key'], ['key']]);
  });

  it('names where the box is in the client area, which the overlay page alone cannot say', () => {
    const { container } = setup({}, { x: 270, y: 80 });
    const box = container.querySelector('.input-panel');
    expect(box?.getAttribute('data-client-x')).toBe('270');
    expect(box?.getAttribute('data-client-y')).toBe('80');
  });

  it('has no backdrop: what is outside the box is the page below, not this page', () => {
    const { container } = setup();
    expect(container.querySelector('.overlay-backdrop')).toBeNull();
  });

  it('folds line breaks and drops a leading javascript: in pasted text', () => {
    const { field } = setup({ text: '' });
    const data = { getData: () => 'javascript:alert(1)\nnext' };
    act(() => {
      fireEvent.paste(field, { clipboardData: data });
    });
    expect(field.value).toBe('alert(1) next');
  });
});

// --- Suggestions -----------------------------------------------------------

function row(over: Record<string, unknown> = {}): Record<string, unknown> {
  return {
    line: 0,
    type: 'history-url',
    contents: 'example.com/a',
    description: 'Page A',
    url: 'http://example.com/a',
    fillIntoEdit: 'example.com/a',
    inline: '',
    isDefault: true,
    deletable: false,
    hasTabMatch: false,
    swap: false,
    ...over,
  };
}

function results(
  bridge: FakeOverlayBridge,
  input: string,
  matches: Record<string, unknown>[],
  id = 12,
) {
  act(() => {
    bridge.emit({ type: 'omnibox_results', id, json: JSON.stringify({ input, matches }) });
  });
}

function type(field: HTMLInputElement, value: string) {
  fireEvent.change(field, { target: { value } });
}

describe('InputPanel box height', () => {
  const hit = (over: Record<string, unknown> = {}) => row(over);
  function listed(count: number) {
    const view = setup({ text: '' });
    type(view.field, 'q');
    view.bridge.sent.length = 0;
    results(
      view.bridge,
      'q',
      Array.from({ length: count }, (_, i) => hit({ line: i, contents: `c${String(i)}` })),
    );
    return view;
  }
  const sizes = (bridge: FakeOverlayBridge) => bridge.sent.filter((m) => m.type === 'input_size');

  it('says nothing while there are no rows: the box is its row', () => {
    const { bridge } = setup({ text: '' });
    expect(sizes(bridge)).toEqual([]);
  });

  it('tells the client how high the box is when the list appears, grows, shrinks and goes', () => {
    const view = listed(2);
    expect(sizes(view.bridge)).toEqual([{ type: 'input_size', id: 12, height: 57 + 94 }]);
    results(view.bridge, 'q', [hit(), hit({ line: 1 }), hit({ line: 2 })]);
    expect(sizes(view.bridge).at(-1)).toEqual({ type: 'input_size', id: 12, height: 57 + 138 });
    type(view.field, '');
    expect(sizes(view.bridge).at(-1)).toEqual({ type: 'input_size', id: 12, height: 57 });
  });

  it('caps the list at five rows', () => {
    const view = listed(7);
    expect(sizes(view.bridge).at(-1)).toEqual({ type: 'input_size', id: 12, height: 57 + 226 });
  });

  it('does not repeat a height it said', () => {
    const view = listed(2);
    results(view.bridge, 'q', [hit({ contents: 'other' }), hit({ line: 1 })]);
    expect(sizes(view.bridge)).toHaveLength(1);
  });
});

describe('InputPanel suggestions: the query', () => {
  it('starts no query for the text it opens with', () => {
    const { bridge } = setup();
    expect(bridge.sent).toEqual([]);
  });

  it('asks for the trimmed text each time the user changes it', () => {
    const { field, bridge } = setup();
    type(field, 'g');
    type(field, ' go ');
    expect(bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'g', prevent_inline: false },
      { type: 'omnibox_query', id: 12, text: 'go', prevent_inline: false },
    ]);
  });

  it('asks to leave out the completion when the user deleted text', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'goo');
    type(field, 'go');
    type(field, 'goo');
    expect(bridge.sent.map((m) => (m.type === 'omnibox_query' ? m.prevent_inline : null))).toEqual([
      false,
      true,
      false,
    ]);
  });

  it('does not ask to leave it out when typing replaces the selected text', () => {
    const { field, bridge } = setup({ text: 'phi://settings' });
    type(field, 'x');
    expect(bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'x', prevent_inline: false },
    ]);
  });

  it('ends the query, once, when the text becomes blank', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'a');
    type(field, '  ');
    type(field, '');
    expect(bridge.sent.map((m) => m.type)).toEqual(['omnibox_query', 'omnibox_stop']);
  });

  it('sends nothing for blank text that never had a query', () => {
    const { field, bridge } = setup();
    type(field, '');
    expect(bridge.sent).toEqual([]);
  });

  it('asks for the text a paste made', () => {
    const { field, bridge } = setup({ text: '' });
    act(() => {
      fireEvent.paste(field, { clipboardData: { getData: () => 'a\nb' } });
    });
    expect(bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'a b', prevent_inline: false },
    ]);
  });
});

describe('InputPanel suggestions: the rows', () => {
  it('shows the rows of a result set for the current text', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'exa');
    results(bridge, 'exa', [row(), row({ line: 1, contents: 'chrome://version', swap: false })]);
    const options = screen.getAllByRole('option');
    expect(options).toHaveLength(2);
    expect(options[0]?.textContent).toContain('example.com/a');
    expect(options[0]?.textContent).toContain('- Page A');
    expect(options[1]?.textContent).toContain('phi://version');
  });

  it('drops a result set for text that is no longer the text', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'exa');
    type(field, 'exam');
    results(bridge, 'exa', [row()]);
    expect(screen.queryAllByRole('option')).toHaveLength(0);
    results(bridge, 'exam', [row()]);
    expect(screen.getAllByRole('option')).toHaveLength(1);
  });

  it('empties the list for blank text, and an empty set after a stop leaves it empty', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'exa');
    results(bridge, 'exa', [row()]);
    type(field, '');
    expect(screen.queryAllByRole('option')).toHaveLength(0);
    results(bridge, 'exa', [row()]);
    results(bridge, '', []);
    expect(screen.queryAllByRole('option')).toHaveLength(0);
  });

  it('does not redraw a set it shows already', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'exa');
    results(bridge, 'exa', [row()]);
    const first = screen.getByRole('option');
    results(bridge, 'exa', [row()]);
    expect(screen.getByRole('option')).toBe(first);
  });

  it('ignores a set for another panel and text it cannot read', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'exa');
    results(bridge, 'exa', [row()], 99);
    act(() => {
      bridge.emit({ type: 'omnibox_results', id: 12, json: 'not json' });
    });
    expect(screen.queryAllByRole('option')).toHaveLength(0);
  });

  it('leaves out the pedals and the empty rows', () => {
    const { field, bridge } = setup({ text: '' });
    type(field, 'exa');
    results(bridge, 'exa', [
      row({ type: 'pedal' }),
      row({ line: 1, contents: '', description: '' }),
    ]);
    expect(screen.queryAllByRole('option')).toHaveLength(0);
  });
});

describe('InputPanel suggestions: how a row looks', () => {
  function shown(matches: Record<string, unknown>[]) {
    const view = setup({ text: '' });
    type(view.field, 'q');
    results(view.bridge, 'q', matches);
    return view;
  }

  it('draws a magnifier for a search row, a globe for the rest, the page icon for a history row', () => {
    const { container } = shown([
      row({ line: 0, type: 'search-what-you-typed', contents: 'q', description: '' }),
      row({ line: 1, type: 'url-what-you-typed', contents: 'q.com', description: '' }),
      row({ line: 2, type: 'history-url', swap: true }),
    ]);
    const icons = [...container.querySelectorAll('.omni-icon')].map((e) =>
      e.getAttribute('data-icon'),
    );
    expect(icons).toEqual(['search', 'globe', 'history']);
    const img = container.querySelector('.omni-row:nth-child(3) img');
    expect(img?.getAttribute('src')).toBe(
      `/pageicon/0/0/${encodeURIComponent('http://example.com/a')}.png`,
    );
    expect(container.querySelectorAll('.omni-row:nth-child(-n+2) img')).toHaveLength(0);
  });

  it('puts " - " and the subtitle after the title, swapped when the row says so', () => {
    const { container } = shown([row({ swap: true })]);
    expect(container.querySelector('.omni-title')?.textContent).toBe('Page A');
    expect(container.querySelector('.omni-subtitle')?.textContent).toBe(' - example.com/a');
  });

  it('draws no subtitle for a row without one', () => {
    const { container } = shown([row({ description: '' })]);
    expect(container.querySelector('.omni-subtitle')).toBeNull();
  });

  it('says how to switch to the open tab, only on a row whose page is open', () => {
    const { container } = shown([row({ line: 0, hasTabMatch: true }), row({ line: 1 })]);
    const hints = [...container.querySelectorAll('.omni-row')].map(
      (r) => r.querySelector('.omni-hint')?.textContent ?? null,
    );
    expect(hints).toEqual(['Hold Ctrl to switch \u2192', null]);
  });

  it('marks the picked row', () => {
    const { container } = shown([row({ line: 0 }), row({ line: 1, isDefault: false })]);
    const picked = [...container.querySelectorAll('.omni-row')].map((r) =>
      r.getAttribute('aria-selected'),
    );
    expect(picked).toEqual(['true', 'false']);
  });

  it('sizes the list to its rows: 44 a row, five at most, the rest scroll', () => {
    const many = Array.from({ length: 7 }, (_, i) => row({ line: i, contents: `c${String(i)}` }));
    const view = shown(many.slice(0, 2));
    const list = () => view.container.querySelector<HTMLElement>('.omni-list');
    expect(list()?.style.height).toBe('94px');
    results(view.bridge, 'q', many);
    expect(list()?.style.height).toBe('226px');
    results(view.bridge, 'q', many.slice(0, 1));
    expect(list()?.style.height).toBe('50px');
  });
});

describe('InputPanel suggestions: keys', () => {
  function listed(matches?: Record<string, unknown>[], text = 'q') {
    const view = setup({ text: '' });
    type(view.field, text);
    results(
      view.bridge,
      text,
      matches ?? [
        row({ line: 0, fillIntoEdit: 'first.com' }),
        row({ line: 1, isDefault: false, fillIntoEdit: 'second.com', hasTabMatch: true }),
        row({ line: 2, isDefault: false, fillIntoEdit: 'third.com' }),
      ],
    );
    return view;
  }
  const picked = (container: HTMLElement) =>
    [...container.querySelectorAll('.omni-row')].map((r) => r.getAttribute('aria-selected'));

  it('Down and Up move the pick and wrap', () => {
    const { field, container } = listed();
    expect(picked(container)).toEqual(['true', 'false', 'false']);
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(picked(container)).toEqual(['false', 'true', 'false']);
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(picked(container)).toEqual(['true', 'false', 'false']);
    fireEvent.keyDown(field, { key: 'ArrowUp' });
    expect(picked(container)).toEqual(['false', 'false', 'true']);
  });

  it('shows the fill text of the picked row, and the typed text for the default row', () => {
    const { field } = listed();
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(field.value).toBe('second.com');
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(field.value).toBe('third.com');
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(field.value).toBe('q');
  });

  it('keeps an arrowed pick when newer results arrive', () => {
    const { field, container, bridge } = listed();
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    results(bridge, 'q', [
      row({ line: 0, contents: 'x.com' }),
      row({ line: 1, isDefault: false, fillIntoEdit: 'moved.com' }),
    ]);
    expect(picked(container)).toEqual(['false', 'true']);
    expect(field.value).toBe('moved.com');
  });

  it('does not move the pick or stop the key when there are no rows', () => {
    const { field } = setup({ text: '' });
    expect(fireEvent.keyDown(field, { key: 'ArrowDown' })).toBe(true); // Not prevented.
    expect(screen.queryAllByRole('option')).toHaveLength(0);
  });

  it('Enter with a pick submits its line; the typed text goes along', () => {
    const { field, onSubmit } = listed();
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('second.com', {
      line: 1,
      switchTab: false,
    });
  });

  it('Enter on the default row submits that row too', () => {
    const { field, onSubmit } = listed();
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('q', { line: 0, switchTab: false });
  });

  it('Enter without a pick submits the text as before', () => {
    const { field, onSubmit } = listed([row({ isDefault: false })]);
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('q');
  });

  it('Enter before the rows answer the text submits the text, not a row of an older set', () => {
    const { field, onSubmit } = listed();
    type(field, 'qu');
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('qu');
  });

  it('Ctrl+Enter on a row whose page is open switches to it', () => {
    const { field, onSubmit } = listed();
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    fireEvent.keyDown(field, { key: 'Enter', ctrlKey: true });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('second.com', { line: 1, switchTab: true });
  });

  it('Ctrl+Enter on any other row is Enter', () => {
    const { field, onSubmit } = listed();
    fireEvent.keyDown(field, { key: 'Enter', ctrlKey: true });
    expect(onSubmit).toHaveBeenLastCalledWith('q', { line: 0, switchTab: false });
  });

  it('Shift and Alt with Enter change nothing', () => {
    const { field, onSubmit } = listed();
    fireEvent.keyDown(field, { key: 'Enter', shiftKey: true, altKey: true });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('q', { line: 0, switchTab: false });
  });

  it('does not move or submit while an input method is composing', () => {
    const { field, onSubmit, container } = listed();
    fireEvent.keyDown(field, { key: 'ArrowDown', isComposing: true });
    fireEvent.keyDown(field, { key: 'Enter', isComposing: true });
    expect(picked(container)).toEqual(['true', 'false', 'false']);
    expect(onSubmit).not.toHaveBeenCalled();
  });
});

describe('InputPanel suggestions: the mouse', () => {
  function listed() {
    const view = setup({ text: '' });
    type(view.field, 'q');
    results(view.bridge, 'q', [
      row({ line: 0, deletable: false }),
      row({ line: 1, isDefault: false, deletable: true, hasTabMatch: true }),
    ]);
    return view;
  }
  const rows = (container: HTMLElement) => [...container.querySelectorAll('.omni-row')];

  it('a click on a row opens that row', () => {
    const { container, onSubmit } = listed();
    fireEvent.click(rows(container)[1]!);
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('example.com/a', {
      line: 1,
      switchTab: false,
    });
  });

  it('a click with Ctrl held counts as Ctrl+Enter, on a row whose page is open', () => {
    const { container, onSubmit } = listed();
    fireEvent.click(rows(container)[1]!, { ctrlKey: true });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('example.com/a', { line: 1, switchTab: true });
  });

  it('a press on a row keeps the keyboard in the input', () => {
    const { container, field } = listed();
    const notPrevented = fireEvent.mouseDown(rows(container)[0]!);
    expect(notPrevented).toBe(false);
    expect(document.activeElement).toBe(field);
  });

  it('a deletable row has a delete button and a row that is not deletable has none', () => {
    const { container } = listed();
    expect(rows(container)[0]!.querySelector('.omni-delete')).toBeNull();
    expect(rows(container)[1]!.querySelector('.omni-delete')).not.toBeNull();
  });

  it('the delete button asks to remove the row and does not open it', () => {
    const { container, bridge, onSubmit } = listed();
    bridge.sent.length = 0;
    fireEvent.click(rows(container)[1]!.querySelector('.omni-delete')!);
    expect(bridge.sent).toEqual([{ type: 'omnibox_delete', id: 12, line: 1 }]);
    expect(onSubmit).not.toHaveBeenCalled();
  });
});

describe('InputPanel suggestions: inline completion', () => {
  const alpha = (over: Record<string, unknown> = {}) =>
    row({
      line: 0,
      contents: 'example.com/alpha.html',
      fillIntoEdit: 'example.com/alpha.html',
      inline: 'pha.html',
      ...over,
    });
  function completed(text = 'example.com/al', matches = [alpha()]) {
    const view = setup({ text: '' });
    type(view.field, text);
    results(view.bridge, text, matches);
    return view;
  }

  it('appends the completion to what was typed and selects it', () => {
    const { field } = completed();
    expect(field.value).toBe('example.com/alpha.html');
    expect(field.selectionStart).toBe('example.com/al'.length);
    expect(field.selectionEnd).toBe('example.com/alpha.html'.length);
  });

  it('is typed over: the next character replaces the selection and asks again', () => {
    const { field, bridge } = completed();
    bridge.sent.length = 0;
    type(field, 'example.com/alp');
    expect(field.value).toBe('example.com/alp');
    expect(bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'example.com/alp', prevent_inline: false },
    ]);
  });

  it('is suppressed for the next query when the user deletes it', () => {
    const { field, bridge } = completed();
    bridge.sent.length = 0;
    type(field, 'example.com/al'); // Backspace over the selected completion.
    expect(bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'example.com/al', prevent_inline: true },
    ]);
    results(bridge, 'example.com/al', [alpha()]);
    expect(field.value).toBe('example.com/al');
  });

  it('is not mistaken for a selection of the user when it is deleted', () => {
    const view = setup({ text: '' });
    type(view.field, 'example.com/al');
    // The field reported a selection of the user's before the rows came.
    view.field.setSelectionRange(0, 3);
    fireEvent.select(view.field);
    results(view.bridge, 'example.com/al', [alpha()]);
    view.bridge.sent.length = 0;
    type(view.field, 'example.com/al');
    expect(view.bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'example.com/al', prevent_inline: true },
    ]);
  });

  it('is accepted by Right and End, which make it the typed text', () => {
    for (const key of ['ArrowRight', 'End']) {
      const { field, bridge, unmount } = completed();
      fireEvent.keyDown(field, { key });
      bridge.sent.length = 0;
      type(field, 'example.com/alpha.htm'); // One character deleted from the accepted text.
      expect(bridge.sent).toEqual([
        { type: 'omnibox_query', id: 12, text: 'example.com/alpha.htm', prevent_inline: true },
      ]);
      unmount();
    }
  });

  it('is not appended twice when the text already is the completion', () => {
    const { field } = completed('example.com/alpha.html', [alpha({ inline: 'x' })]);
    expect(field.value).toBe('example.com/alpha.html');
  });

  it('is left out for a row that may not be the default, and for a stale text', () => {
    const { field } = completed('example.com/al', [alpha({ isDefault: false })]);
    expect(field.value).toBe('example.com/al');
  });

  it('is not applied while an input method is composing', () => {
    const view = setup({ text: '' });
    fireEvent.input(view.field, { target: { value: 'example.com/al' }, isComposing: true });
    results(view.bridge, 'example.com/al', [alpha()]);
    expect(view.field.value).toBe('example.com/al');
  });

  it('goes away when newer rows have none', () => {
    const { field, bridge } = completed();
    results(bridge, 'example.com/al', [alpha({ inline: '' })]);
    expect(field.value).toBe('example.com/al');
  });

  it('is not part of what Enter submits as the typed text of a plain submit', () => {
    const { field, onSubmit } = completed();
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('example.com/alpha.html', {
      line: 0,
      switchTab: false,
    });
  });
});

describe('InputPanel keyword search', () => {
  const wyt = row({ line: 0, type: 'url-what-you-typed', contents: 'bing.com', description: '' });
  const engine = row({
    line: 1,
    type: 'search-other-engine',
    contents: '<Type search term>',
    description: 'Microsoft Bing Search',
    url: '',
    fillIntoEdit: 'bing.com ',
    keyword: 'bing.com',
    engine: 'Microsoft Bing',
    isDefault: false,
    swap: false,
  });
  function offered(keywordSpace = false) {
    const view = setup({ text: '', keywordSpace });
    type(view.field, 'bing.com');
    results(view.bridge, 'bing.com', [wyt, engine]);
    return view;
  }
  const hint = (c: HTMLElement) => c.querySelector('.omni-keyword-hint')?.textContent ?? null;
  const chip = (c: HTMLElement) => c.querySelector<HTMLElement>('.omni-chip');

  it('hints at Tab for the engine of the keyword row', () => {
    const { container } = offered();
    expect(hint(container)).toBe('Tab to search Microsoft Bing');
  });

  it('hints at Tab or Space when the setting allows Space and the keyword row is picked', () => {
    const { container, field } = offered(true);
    expect(hint(container)).toBe('Tab to search Microsoft Bing');
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(hint(container)).toBe('Tab or Space to search Microsoft Bing');
  });

  it('shows no hint for text that has no keyword row', () => {
    const view = setup({ text: '' });
    type(view.field, 'bing.com');
    results(view.bridge, 'bing.com', [wyt]);
    expect(hint(view.container)).toBeNull();
  });

  it('leaves out the inline completion while a hint shows', () => {
    const view = setup({ text: '' });
    type(view.field, 'bing.com');
    results(view.bridge, 'bing.com', [{ ...wyt, inline: '/x' }, engine]);
    expect(view.field.value).toBe('bing.com');
  });

  it('Tab turns the input into a chip, empties the list and the text, and ends the query', () => {
    const { container, field, bridge } = offered();
    bridge.sent.length = 0;
    const notPrevented = fireEvent.keyDown(field, { key: 'Tab' });
    expect(notPrevented).toBe(false);
    expect(chip(container)?.textContent).toBe('Microsoft Bing');
    expect(field.value).toBe('');
    expect(field.placeholder).toBe('Search\u2026');
    expect(container.querySelectorAll('.omni-row')).toHaveLength(0);
    expect(hint(container)).toBeNull();
    // The list is gone: the box is its row again.
    expect(bridge.sent).toEqual([
      { type: 'omnibox_stop', id: 12 },
      { type: 'input_size', id: 12, height: 57 },
    ]);
  });

  it('Tab does nothing when there is no keyword row', () => {
    const view = setup({ text: '' });
    type(view.field, 'bing.com');
    results(view.bridge, 'bing.com', [wyt]);
    expect(fireEvent.keyDown(view.field, { key: 'Tab' })).toBe(true);
    expect(chip(view.container)).toBeNull();
  });

  it('Space chooses the engine only when the setting allows it, with the keyword row picked', () => {
    const { container, field } = offered(true);
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(fireEvent.keyDown(field, { key: ' ' })).toBe(false);
    expect(chip(container)?.textContent).toBe('Microsoft Bing');
  });

  it('Space is a plain space when the setting does not allow it', () => {
    const { container, field } = offered(false);
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(fireEvent.keyDown(field, { key: ' ' })).toBe(true);
    expect(chip(container)).toBeNull();
  });

  it('colours the chip by the keyword', () => {
    const view = setup({ text: '' });
    type(view.field, 'youtube.com');
    results(view.bridge, 'youtube.com', [
      { ...engine, keyword: 'youtube.com', engine: 'YouTube', fillIntoEdit: 'youtube.com ' },
    ]);
    fireEvent.keyDown(view.field, { key: 'Tab' });
    expect(chip(view.container)?.style.background).toBe('rgb(255, 0, 0)');
  });

  it('typing in the chip asks for no suggestions; Enter submits the search terms with the keyword', () => {
    const { field, bridge, onSubmit } = offered();
    fireEvent.keyDown(field, { key: 'Tab' });
    bridge.sent.length = 0;
    type(field, 'phi browser');
    expect(bridge.sent).toEqual([]);
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('phi browser', { keyword: 'bing.com' });
  });

  it('Enter in the chip with blank text does nothing', () => {
    const { field, onSubmit } = offered();
    fireEvent.keyDown(field, { key: 'Tab' });
    fireEvent.keyDown(field, { key: 'Enter' });
    type(field, '  ');
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).not.toHaveBeenCalled();
  });

  it('Backspace on the empty input leaves the chip and puts the keyword back', () => {
    const { field, container, bridge } = offered();
    fireEvent.keyDown(field, { key: 'Tab' });
    bridge.sent.length = 0;
    expect(fireEvent.keyDown(field, { key: 'Backspace' })).toBe(false);
    expect(chip(container)).toBeNull();
    expect(field.value).toBe('bing.com');
    expect(bridge.sent).toEqual([
      { type: 'omnibox_query', id: 12, text: 'bing.com', prevent_inline: false },
    ]);
  });

  it('selects the restored keyword, so that the next letter replaces it (Mac selectToEnd)', () => {
    const { field } = offered();
    fireEvent.keyDown(field, { key: 'Tab' });
    fireEvent.keyDown(field, { key: 'Backspace' });
    expect(field.selectionStart).toBe(0);
    expect(field.selectionEnd).toBe('bing.com'.length);
  });

  it('Backspace on a chip with text is an ordinary Backspace', () => {
    const { field, container } = offered();
    fireEvent.keyDown(field, { key: 'Tab' });
    type(field, 'a');
    expect(fireEvent.keyDown(field, { key: 'Backspace' })).toBe(true);
    expect(chip(container)).not.toBeNull();
  });

  it('Enter on the engine row, without a chip, opens the engine site', () => {
    const { field, onSubmit } = offered();
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    fireEvent.keyDown(field, { key: 'Enter' });
    expect(onSubmit).toHaveBeenCalledExactlyOnceWith('bing.com', {
      keyword: 'bing.com',
      site: true,
    });
  });
});

// --- The icon at the left of the input row ----------------------------------
// Mac OmniBoxViewController.swift:57-64 (a magnifier at the start),
// :440-443 (the selected row's icon, a magnifier with no row selected),
// :392-394 (a magnifier in keyword search).

describe('InputPanel icon at the left of the input row', () => {
  const lead = (c: HTMLElement) => c.querySelector('.input-panel-icon');
  const kind = (c: HTMLElement) => lead(c)?.getAttribute('data-icon');
  const wyt = row({ line: 0, type: 'url-what-you-typed', contents: 'q.com', description: '' });
  const hist = row({ line: 1, type: 'history-url', swap: true, isDefault: false });

  it('is a magnifier with an empty input and no row', () => {
    const { container } = setup({ text: '' });
    expect(kind(container)).toBe('search');
  });

  it('is the icon of the selected row, and follows the arrow keys', () => {
    const { container, field, bridge } = setup({ text: '' });
    type(field, 'q');
    results(bridge, 'q', [wyt, hist]);
    expect(kind(container)).toBe('globe');
    fireEvent.keyDown(field, { key: 'ArrowDown' });
    expect(kind(container)).toBe('history');
    expect(lead(container)?.querySelector('img')?.getAttribute('src')).toBe(
      `/pageicon/0/0/${encodeURIComponent('http://example.com/a')}.png`,
    );
  });

  it('is a magnifier when the selected row is a search', () => {
    const { container, field, bridge } = setup({ text: '' });
    type(field, 'q');
    results(bridge, 'q', [
      row({ line: 0, type: 'search-what-you-typed', contents: 'q', description: '' }),
    ]);
    expect(kind(container)).toBe('search');
  });

  it('is a magnifier in keyword search mode, whatever rows there were', () => {
    const { container, field, bridge } = setup({ text: '' });
    type(field, 'bing.com');
    results(bridge, 'bing.com', [
      row({ line: 0, type: 'url-what-you-typed', contents: 'bing.com', description: '' }),
      row({
        line: 1,
        type: 'search-other-engine',
        contents: '<Type search term>',
        description: 'Microsoft Bing Search',
        url: '',
        fillIntoEdit: 'bing.com ',
        keyword: 'bing.com',
        engine: 'Microsoft Bing',
        isDefault: false,
        swap: false,
      }),
    ]);
    expect(kind(container)).toBe('globe');
    fireEvent.keyDown(field, { key: 'Tab' });
    expect(container.querySelector('.omni-chip')).not.toBeNull();
    expect(kind(container)).toBe('search');
  });
});

describe('InputPanel keeps the keyboard', () => {
  it('does not take the focus from the input on a press on its own border', () => {
    const { container, field } = setup();
    const box = container.querySelector<HTMLElement>('.input-panel')!;
    // fireEvent returns false when the press was default-prevented.
    expect(fireEvent.mouseDown(box)).toBe(false);
    expect(document.activeElement).toBe(field);
  });

  it('lets a press on the input itself through (the caret is placed by it)', () => {
    const { field } = setup();
    expect(fireEvent.mouseDown(field)).toBe(true);
  });
});
