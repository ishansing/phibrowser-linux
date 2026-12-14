// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The feedback form (Mac FeedbackView.swift, a
// dialog in the Phi window on Linux).
import { act, fireEvent, render, screen, waitFor } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import { FakeOverlayBridge, type OpenFeedbackMessage } from '../bridge';
import { FeedbackForm, LegalText } from './FeedbackForm';

const FORM: OpenFeedbackMessage = {
  type: 'open_feedback',
  id: 25,
  description: '',
  url: 'http://127.0.0.1:8000/a.html',
  attachments: [],
};

function setup(form: OpenFeedbackMessage = FORM) {
  const bridge = new FakeOverlayBridge();
  const onMessage =
    vi.fn<
      (
        action: string,
        text: string,
        url: string,
        extra?: { attachment?: string; data?: string },
      ) => void
    >();
  const onDismiss = vi.fn<() => void>();
  render(<FeedbackForm form={form} bridge={bridge} onMessage={onMessage} onDismiss={onDismiss} />);
  const box = () => screen.getByRole('textbox', { name: 'Describe the issue in detail' });
  const url = () => screen.getByRole('textbox', { name: 'URL' });
  const send = () => screen.getByRole('button', { name: 'Send' });
  const type = (text: string) => {
    fireEvent.change(box(), { target: { value: text } });
  };
  const state = (submitting: boolean, error = '') => {
    act(() => {
      bridge.emit({ type: 'feedback_state', id: form.id, submitting, error });
    });
  };
  const attachments = (
    rows: OpenFeedbackMessage['attachments'],
    error = '',
    id: number = form.id,
  ) => {
    act(() => {
      bridge.emit({ type: 'feedback_attachments', id, attachments: rows, error });
    });
  };
  return { bridge, onMessage, onDismiss, box, url, send, type, state, attachments };
}

describe('the feedback form', () => {
  // SpaceSessionController+Actions.swift:739 (the title), FeedbackView.swift:
  // 150, :181, :186 (the headings and the URL row).
  it("has Mac's title, sections and the address in the URL row", () => {
    const { box, url } = setup();
    expect(screen.getByRole('dialog', { name: 'Send Feedback to Phi' })).toBeTruthy();
    expect(screen.getByText('Additional info (optional)')).toBeTruthy();
    expect(box()).toBeTruthy();
    expect((url() as HTMLInputElement).value).toBe('http://127.0.0.1:8000/a.html');
    expect(screen.getByRole('button', { name: 'Close' })).toBeTruthy();
  });

  it('starts with the keyboard in the description and the kept text', () => {
    const { box } = setup({ ...FORM, description: 'Kept' });
    expect(document.activeElement).toBe(box());
    expect((box() as HTMLTextAreaElement).value).toBe('Kept');
  });

  // FeedbackOutbox.swift:24-26: Send needs text that is not only white space.
  it('enables Send only for text that is not white space', () => {
    const { send, type } = setup();
    expect((send() as HTMLButtonElement).disabled).toBe(true);
    type(' \n\t ');
    expect((send() as HTMLButtonElement).disabled).toBe(true);
    type('It froze');
    expect((send() as HTMLButtonElement).disabled).toBe(false);
  });

  it('tells the client each change of the text, and Send with the URL row', () => {
    const { onMessage, send, type, url } = setup();
    type('It froze');
    fireEvent.change(url(), { target: { value: 'http://edited.test/' } });
    fireEvent.click(send());
    expect(onMessage.mock.calls).toEqual([
      ['draft', 'It froze', ''],
      ['send', 'It froze', 'http://edited.test/'],
    ]);
  });

  // FeedbackView.swift:13, :164-175: cut at 4096; from 3000 a counter, yellow,
  // red at the limit.
  it('counts from 3000 and cuts at 4096', () => {
    const { box, type } = setup();
    type('a'.repeat(2999));
    expect(screen.queryByText(/\/4096$/)).toBeNull();
    type('a'.repeat(3000));
    const counter = screen.getByText('3000/4096');
    expect(counter.getAttribute('data-level')).toBe('warn');
    type('a'.repeat(5000));
    expect((box() as HTMLTextAreaElement).value.length).toBe(4096);
    expect(screen.getByText('4096/4096').getAttribute('data-level')).toBe('limit');
  });

  // FeedbackView.swift:97-100: while submitting the whole form takes no input.
  it('takes no input while submitting', () => {
    const { box, send, type, state, onMessage, onDismiss } = setup();
    type('It froze');
    state(true);
    expect((box() as HTMLTextAreaElement).disabled).toBe(true);
    expect((send() as HTMLButtonElement).disabled).toBe(true);
    fireEvent.keyDown(screen.getByRole('dialog'), { key: 'Escape' });
    expect(onDismiss).not.toHaveBeenCalled();
    state(false);
    expect((send() as HTMLButtonElement).disabled).toBe(false);
    expect(onMessage.mock.calls.filter((call) => call[0] === 'send')).toEqual([]);
  });

  // FeedbackView.swift:116-130: "Could Not Save Feedback", the error, OK.
  it("shows a failed save's error until OK", () => {
    const { state, box } = setup({ ...FORM, description: 'Kept' });
    state(false, 'No account is available for feedback submission.');
    const alert = screen.getByRole('alertdialog', { name: 'Could Not Save Feedback' });
    expect(alert.textContent).toContain('No account is available for feedback submission.');
    fireEvent.click(screen.getByRole('button', { name: 'OK' }));
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect((box() as HTMLTextAreaElement).value).toBe('Kept');
  });

  it('closes the alert, not the form, on Escape', () => {
    const { state, onDismiss } = setup();
    state(false, 'Failed.');
    fireEvent.keyDown(screen.getByRole('button', { name: 'OK' }), { key: 'Escape' });
    expect(screen.queryByRole('alertdialog')).toBeNull();
    expect(onDismiss).not.toHaveBeenCalled();
  });

  // Choice: Escape and the close button close it.
  it('closes on Escape and on its close button', () => {
    const { box, onDismiss } = setup();
    fireEvent.keyDown(box(), { key: 'Escape' });
    fireEvent.click(screen.getByRole('button', { name: 'Close' }));
    expect(onDismiss).toHaveBeenCalledTimes(2);
  });

  it('keeps Return in the description as a new line', () => {
    const { box, onMessage } = setup();
    const event = fireEvent.keyDown(box(), { key: 'Enter' });
    expect(event).toBe(true);
    expect(onMessage).not.toHaveBeenCalled();
  });

  // FeedbackView.swift:36-47, FeedbackViewController.swift:17-25.
  it('has the legal text with its two links', () => {
    const { onMessage } = setup();
    expect(
      screen.getByText(/Some account and system information may be sent to Phinomenon\./),
    ).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Privacy Policy' }));
    fireEvent.click(screen.getByRole('button', { name: 'Terms of Service' }));
    expect(onMessage.mock.calls).toEqual([
      ['privacy', '', 'http://127.0.0.1:8000/a.html'],
      ['terms', '', 'http://127.0.0.1:8000/a.html'],
    ]);
  });

  // Mac FeedbackView.swift:39,44 (`if let range`): a link word the sentence
  // does not hold gives no link for that word, and the sentence stays whole.
  describe('LegalText with a sentence that lacks a link word', () => {
    const show = (text: string) => {
      const onLink = vi.fn<(link: 'privacy' | 'terms') => void>();
      const { container } = render(
        <LegalText text={text} privacy="Privacy Policy" terms="Terms of Service" onLink={onLink} />,
      );
      return { onLink, shown: container.textContent };
    };

    it('links only the word it holds (no Terms of Service)', () => {
      const { onLink, shown } = show('Data may be sent, see our Privacy Policy and the rest.');
      expect(shown).toBe('Data may be sent, see our Privacy Policy and the rest.');
      expect(screen.queryByRole('button', { name: 'Terms of Service' })).toBeNull();
      fireEvent.click(screen.getByRole('button', { name: 'Privacy Policy' }));
      expect(onLink).toHaveBeenCalledWith('privacy');
    });

    it('links only the word it holds (no Privacy Policy)', () => {
      const { onLink, shown } = show('Data may be sent, see our Terms of Service and the rest.');
      expect(shown).toBe('Data may be sent, see our Terms of Service and the rest.');
      expect(screen.queryByRole('button', { name: 'Privacy Policy' })).toBeNull();
      fireEvent.click(screen.getByRole('button', { name: 'Terms of Service' }));
      expect(onLink).toHaveBeenCalledWith('terms');
    });

    it('shows the whole sentence with no link when it holds neither', () => {
      const { shown } = show('Data may be sent to us.');
      expect(shown).toBe('Data may be sent to us.');
      expect(screen.queryAllByRole('button')).toEqual([]);
    });

    it('ignores an empty link word and a word that overlaps an earlier link', () => {
      const onLink = vi.fn<(link: 'privacy' | 'terms') => void>();
      const { container } = render(
        <LegalText
          text="See Privacy Policy now."
          privacy="Privacy Policy"
          terms=""
          onLink={onLink}
        />,
      );
      expect(container.textContent).toBe('See Privacy Policy now.');
      expect(screen.getAllByRole('button')).toHaveLength(1);
      render(
        <LegalText
          text="See Privacy Policy now."
          privacy="Privacy Policy"
          terms="Policy"
          onLink={onLink}
        />,
      );
      expect(screen.getAllByRole('button', { name: 'Privacy Policy' })).toHaveLength(2);
      expect(screen.queryByRole('button', { name: 'Policy' })).toBeNull();
    });

    it('links both words in either order', () => {
      const { shown } = show('First Terms of Service, then Privacy Policy.');
      expect(shown).toBe('First Terms of Service, then Privacy Policy.');
      expect(screen.getAllByRole('button').map((b) => b.textContent)).toEqual([
        'Terms of Service',
        'Privacy Policy',
      ]);
    });
  });

  it("ignores another form's state", () => {
    const { bridge, send, type } = setup();
    type('x');
    act(() => {
      bridge.emit({ type: 'feedback_state', id: 99, submitting: true, error: '' });
    });
    expect((send() as HTMLButtonElement).disabled).toBe(false);
  });
});

// The attachments (Mac FeedbackView.swift:198-205,
// :263-360, :438-488; FeedbackOutbox.swift:52-102).
describe("the feedback form's attachments", () => {
  const NOTES = { id: '1', name: 'notes.txt', image: false, show: true };
  const SHOT = { id: '2', name: 'shot.png', image: true, show: true };
  const PASTED = { id: '3', name: 'image-1.png', image: true, show: false };

  // FeedbackView.swift:263-285: the row, its hint and "+ Choose Files".
  it('has the row "Attach files" with its hint and Choose Files', () => {
    const { onMessage } = setup();
    expect(screen.getByText('Attach files')).toBeTruthy();
    expect(screen.getByText('Or paste an image')).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Choose Files' }));
    expect(onMessage.mock.calls).toEqual([['choose', '', '']]);
    expect(screen.queryByRole('list', { name: 'Attachments' })).toBeNull();
  });

  // FeedbackView.swift:287-300, :322-360: a row each, the picture or the
  // document icon, the name, the magnifier only for a file there is
  // ("Show in Folder", the downloads popup's words), the remove button.
  it('lists the rows with their buttons', () => {
    const { onMessage, attachments } = setup({ ...FORM, attachments: [NOTES] });
    attachments([NOTES, SHOT, PASTED]);
    const rows = screen.getAllByRole('listitem');
    expect(rows.map((row) => row.getAttribute('data-kind'))).toEqual(['file', 'image', 'image']);
    expect(rows.map((row) => row.getAttribute('title'))).toEqual([
      'notes.txt',
      'shot.png',
      'image-1.png',
    ]);
    const shows = screen.getAllByRole('button', { name: 'Show in Folder' });
    expect(shows).toHaveLength(2);
    expect(shows[0]!.getAttribute('title')).toBe('Show in Folder');
    const removes = screen.getAllByRole('button', { name: 'Remove attachment' });
    expect(removes).toHaveLength(3);
    fireEvent.click(shows[1]!);
    fireEvent.click(removes[2]!);
    expect(onMessage.mock.calls).toEqual([
      ['show', '', '', { attachment: '2' }],
      ['remove', '', '', { attachment: '3' }],
    ]);
  });

  it('starts with the kept attachments and ignores another form', () => {
    const { attachments } = setup({ ...FORM, attachments: [NOTES] });
    expect(screen.getAllByRole('listitem')).toHaveLength(1);
    attachments([], '', 99);
    expect(screen.getAllByRole('listitem')).toHaveLength(1);
  });

  // FeedbackView.swift:131-145: "Could Not Add Attachment", the text, OK.
  it('shows the files that could not be added until OK', () => {
    const { attachments } = setup();
    attachments([NOTES], 'big.bin: big.bin is larger than 10 MB.');
    const alert = screen.getByRole('alertdialog', { name: 'Could Not Add Attachment' });
    expect(alert.textContent).toContain('big.bin: big.bin is larger than 10 MB.');
    expect(screen.getAllByRole('listitem')).toHaveLength(1);
    fireEvent.click(screen.getByRole('button', { name: 'OK' }));
    expect(screen.queryByRole('alertdialog')).toBeNull();
  });

  // FeedbackView.swift:97-100: nothing is chosen or removed while submitting.
  it('takes no attachment input while submitting', () => {
    const { state } = setup({ ...FORM, attachments: [NOTES] });
    state(true);
    expect(screen.getByRole<HTMLButtonElement>('button', { name: 'Choose Files' }).disabled).toBe(
      true,
    );
    expect(
      screen.getByRole<HTMLButtonElement>('button', { name: 'Remove attachment' }).disabled,
    ).toBe(true);
  });

  function paste(items: { kind: string; type: string; file?: File }[]) {
    return fireEvent.paste(document.activeElement ?? document.body, {
      clipboardData: {
        items: items.map((item) => ({
          kind: item.kind,
          type: item.type,
          getAsFile: () => item.file ?? null,
        })),
      },
    });
  }

  // FeedbackView.swift:471-488: with an image on the clipboard the paste
  // adds it and goes no further; its PNG goes to the client in base64.
  it('sends a pasted image to the client and keeps the key', async () => {
    const { onMessage } = setup();
    const png = new File([new Uint8Array([0x89, 0x50, 0x4e, 0x47])], 'image.png', {
      type: 'image/png',
    });
    const event = paste([
      { kind: 'string', type: 'text/html' },
      { kind: 'file', type: 'image/png', file: png },
    ]);
    expect(event).toBe(false);
    await waitFor(() => {
      expect(onMessage.mock.calls).toEqual([['paste', '', '', { data: 'iVBORw==' }]]);
    });
  });

  // Choice: over 10 MB nothing is sent; the client
  // names it in the alert.
  it('sends no image over 10 MB, only that there was one', () => {
    const { onMessage } = setup();
    const big = new File([new Uint8Array(10 * 1024 * 1024 + 1)], 'image.png', {
      type: 'image/png',
    });
    expect(paste([{ kind: 'file', type: 'image/png', file: big }])).toBe(false);
    expect(onMessage.mock.calls).toEqual([['paste_too_large', '', '']]);
  });

  // Without an image the paste is the field's as before.
  it('leaves a paste of text to the focused field', () => {
    const { onMessage } = setup();
    expect(paste([{ kind: 'string', type: 'text/plain' }])).toBe(true);
    expect(onMessage).not.toHaveBeenCalled();
  });

  // FeedbackView.swift:131-145: the alert is modal; a paste under it adds
  // nothing.
  it('pastes nothing while an alert is up', async () => {
    const { onMessage, attachments } = setup();
    attachments([], 'big.bin: big.bin is larger than 10 MB.');
    const png = new File([new Uint8Array([1])], 'image.png', { type: 'image/png' });
    expect(paste([{ kind: 'file', type: 'image/png', file: png }])).toBe(false);
    // The image's read is not synchronous: give it time to answer.
    await new Promise((resolve) => setTimeout(resolve, 50));
    expect(onMessage).not.toHaveBeenCalled();
  });

  // FeedbackView.swift:331-332 (cut in the middle): the cut keeps every
  // character whole, also one outside the BMP.
  it('cuts a long name between characters', () => {
    const name = 'a\u{1F600}'.repeat(10) + '.png';
    setup({ ...FORM, attachments: [{ id: '1', name, image: true, show: true }] });
    const row = screen.getByTitle(name);
    const head = row.querySelector('.feedback-name-head')?.textContent ?? '';
    const tail = row.querySelector('.feedback-name-tail')?.textContent ?? '';
    expect(head + tail).toBe(name);
    expect(Array.from(tail)).toHaveLength(10);
    expect(head.isWellFormed() && tail.isWellFormed()).toBe(true);
  });

  it('pastes nothing while submitting', () => {
    const { onMessage, state } = setup();
    state(true);
    const png = new File([new Uint8Array([1])], 'image.png', { type: 'image/png' });
    expect(paste([{ kind: 'file', type: 'image/png', file: png }])).toBe(false);
    expect(onMessage).not.toHaveBeenCalled();
  });
});
