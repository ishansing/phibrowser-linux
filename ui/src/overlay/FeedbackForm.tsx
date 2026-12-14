// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  useEffect,
  useId,
  useLayoutEffect,
  useRef,
  useState,
  type KeyboardEvent,
  type ReactNode,
} from 'react';
import { CloseIcon, MagnifierIcon, PlusIcon } from '../app/icons';
import { revealNearestIn } from '../settings/reveal';
import type {
  FeedbackAttachmentRow,
  FeedbackFormAction,
  OpenFeedbackMessage,
  OverlayBridge,
} from '../bridge';
import { t } from './i18n';
import './feedback-form.css';

/** Mac FeedbackView.swift:14 and :170: the cut and where the counter starts. */
const MAX_LENGTH = 4096;
const COUNTER_FROM = 3000;

/**
 * The most a pasted image may have on its way to the client (Mac's limit for
 * a chosen file, FeedbackOutbox.swift:212).
 */
const MAX_PASTED_BYTES = 10 * 1024 * 1024;
/** How much of a name's end stays when it is cut in the middle (FeedbackView.swift:332). */
const NAME_TAIL = 10;

// A name as its head, which the row shortens, and its last NAME_TAIL
// characters, which stay; cut between code points, never inside one.
function splitName(name: string): [string, string] {
  const chars = Array.from(name);
  if (chars.length <= NAME_TAIL) return ['', name];
  return [chars.slice(0, -NAME_TAIL).join(''), chars.slice(-NAME_TAIL).join('')];
}

/** The PNG of a pasted image in base64, without the data URL's head. */
function readBase64(file: File): Promise<string> {
  return new Promise((resolve, reject) => {
    const reader = new FileReader();
    reader.onload = () => {
      const url = typeof reader.result === 'string' ? reader.result : '';
      resolve(url.slice(url.indexOf(',') + 1));
    };
    reader.onerror = () => {
      reject(new Error('the pasted image could not be read'));
    };
    reader.readAsDataURL(file);
  });
}

/** A picture (Mac's SF Symbol "photo") or a document ("doc"), drawn here (FeedbackView.swift:327). */
function AttachmentIcon({ image }: { readonly image: boolean }) {
  return (
    <svg
      className="feedback-attachment-icon"
      width="16"
      height="16"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.2"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      {image ? (
        <>
          <rect x="1.5" y="3" width="13" height="10" rx="1.5" />
          <circle cx="5.5" cy="6.5" r="1.2" />
          <path d="M2 12l4-3.5 3 2.5 2-1.5 3.5 3" />
        </>
      ) : (
        <path d="M4 1.5h5l3.5 3.5v9.5h-8.5zM9 1.5V5h3.5" />
      )}
    </svg>
  );
}

/** Characters as the user sees them, near enough: code points (Mac counts Swift Characters). */
function lengthOf(text: string): number {
  return Array.from(text).length;
}

/** The first `max` code points of `text`. */
function cut(text: string, max: number): string {
  return lengthOf(text) <= max ? text : Array.from(text).slice(0, max).join('');
}

interface LegalTextProps {
  readonly text?: string;
  readonly privacy?: string;
  readonly terms?: string;
  readonly onLink: (link: 'privacy' | 'terms') => void;
}

/**
 * The legal sentence around its two links (Mac FeedbackView.swift:36-47): each
 * link word is looked up in the sentence by its text (`string.range(of:)`); a
 * word the sentence does not hold gets no link, and the sentence stays whole
 * (`if let range`, :39 and :44).
 */
export function LegalText({
  text = t('feedback.form.privacyNotice'),
  privacy = t('linux.feedback.form.privacyPolicyLink'),
  terms = t('linux.feedback.form.termsOfServiceLink'),
  onLink,
}: LegalTextProps) {
  const links = (
    [
      { link: 'privacy', word: privacy },
      { link: 'terms', word: terms },
    ] as const
  )
    .map((one) => ({ ...one, at: text.indexOf(one.word) }))
    .filter((one) => one.at >= 0 && one.word !== '')
    .sort((a, b) => a.at - b.at);
  const parts: ReactNode[] = [];
  let from = 0;
  for (const { link, word, at } of links) {
    if (at < from) continue;
    parts.push(text.slice(from, at));
    parts.push(
      <button
        key={link}
        type="button"
        className="feedback-link"
        onClick={() => {
          onLink(link);
        }}
      >
        {word}
      </button>,
    );
    from = at + word.length;
  }
  parts.push(text.slice(from));
  return <p className="feedback-legal">{parts}</p>;
}

interface FeedbackFormProps {
  readonly form: OpenFeedbackMessage;
  /** For the client's feedback_state of this form. */
  readonly bridge: OverlayBridge;
  /**
   * A draft, Send, a link, or an attachment's business (the row it is about, a pasted
   * image's PNG); the form stays open (the client closes it).
   */
  readonly onMessage: (
    action: FeedbackFormAction,
    text: string,
    url: string,
    extra?: { readonly attachment?: string; readonly data?: string },
  ) => void;
  /** Escape or the close button. */
  readonly onDismiss: () => void;
}

/**
 * The feedback form: Mac's FeedbackView.swift in a dialog centred over
 * the scrim, modal for its Phi window (a press on the scrim does nothing), 520 wide and at
 * most 580 high (SpaceSessionController+Actions.swift:730-739), the content scrolling over a Send
 * row that stays (FeedbackView.swift:70-93, :234-261). The keyboard starts in the description;
 * Return is a new line there. While the client says it is submitting nothing takes input
 * (:97-100); its error shows Mac's alert (:116-130) and the form keeps its text.
 */
export function FeedbackForm({ form, bridge, onMessage, onDismiss }: FeedbackFormProps) {
  const titleId = useId();
  const descriptionId = useId();
  const urlId = useId();
  const panelRef = useRef<HTMLDivElement | null>(null);
  const boxRef = useRef<HTMLTextAreaElement | null>(null);
  const okRef = useRef<HTMLButtonElement | null>(null);
  const [text, setText] = useState(() => cut(form.description, MAX_LENGTH));
  const [url, setUrl] = useState(form.url);
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState('');
  const [attachments, setAttachments] = useState<readonly FeedbackAttachmentRow[]>(
    form.attachments,
  );
  const [addError, setAddError] = useState('');
  const listRef = useRef<HTMLUListElement | null>(null);
  const scrollRef = useRef<HTMLFieldSetElement | null>(null);

  useEffect(
    () =>
      bridge.subscribe((message) => {
        if (message.type === 'feedback_state' && message.id === form.id) {
          setSubmitting(message.submitting);
          setError(message.error);
        } else if (message.type === 'feedback_attachments' && message.id === form.id) {
          setAttachments(message.attachments);
          setAddError(message.error);
        }
      }),
    [bridge, form.id],
  );

  // FeedbackView.swift:93-95, :302-311: a new count shows the last row.
  useEffect(() => {
    const last = listRef.current?.lastElementChild;
    if (last && scrollRef.current) revealNearestIn(scrollRef.current, last);
  }, [attachments.length]);

  // FeedbackView.swift:471-488: a paste with an image on the clipboard adds the image and goes no
  // further; without one it is the focused field's. While submitting the image is not taken
  // (FeedbackOutbox.swift:85), nor under an alert, which is modal (FeedbackView.swift:131-145).
  const alerting = error !== '' || addError !== '';
  useEffect(() => {
    const onPaste = (event: ClipboardEvent) => {
      const items = Array.from(event.clipboardData?.items ?? []);
      const item = items.find((one) => one.kind === 'file' && one.type === 'image/png');
      const file = item?.getAsFile();
      if (!file) return;
      event.preventDefault();
      if (submitting || alerting) return;
      if (file.size > MAX_PASTED_BYTES) {
        onMessage('paste_too_large', '', '');
        return;
      }
      readBase64(file).then(
        (data) => {
          onMessage('paste', '', '', { data });
        },
        () => {
          // Nothing is added (Mac logs a failed encoding, :86-89).
        },
      );
    };
    document.addEventListener('paste', onPaste);
    return () => {
      document.removeEventListener('paste', onPaste);
    };
  }, [onMessage, submitting, alerting]);

  // The keyboard goes into the description once, at the opening.
  useLayoutEffect(() => {
    boxRef.current?.focus();
  }, []);

  // The alert's OK takes the keyboard; closed, the description has it again.
  useLayoutEffect(() => {
    if (error !== '' || addError !== '') okRef.current?.focus();
  }, [error, addError]);

  const length = lengthOf(text);
  const canSend = !submitting && text.trim() !== '';

  const alert = error !== '' ? error : addError;
  const closeAlert = () => {
    setError('');
    setAddError('');
    boxRef.current?.focus();
  };

  const onKeyDown = (event: KeyboardEvent<HTMLDivElement>) => {
    if (event.nativeEvent.isComposing) return;
    if (event.key === 'Escape') {
      event.preventDefault();
      event.stopPropagation();
      if (alert !== '') closeAlert();
      else if (!submitting) onDismiss();
    } else if (event.key === 'Tab') {
      const scope = alert !== '' ? '.feedback-alert' : '.feedback-form';
      const controls = Array.from(
        panelRef.current?.querySelectorAll<HTMLElement>(
          `${scope} textarea:not(:disabled), ${scope} input:not(:disabled), ${scope} button:not(:disabled)`,
        ) ?? [],
      );
      const first = controls[0];
      const last = controls.at(-1);
      if (!first || !last) return;
      if (event.shiftKey && document.activeElement === first) {
        event.preventDefault();
        last.focus();
      } else if (!event.shiftKey && document.activeElement === last) {
        event.preventDefault();
        first.focus();
      }
    }
  };

  return (
    <div
      className="dialog-scrim"
      role="presentation"
      onKeyDown={onKeyDown}
      onPointerDown={(event) => {
        // Modal, as the dialogs: a press on the scrim or the text does nothing
        // and the keyboard stays.
        if (
          !(event.target instanceof Element) ||
          !event.target.closest('input, textarea, button, label')
        ) {
          event.preventDefault();
        }
      }}
    >
      <div
        ref={panelRef}
        className="feedback-form"
        role="dialog"
        aria-modal="true"
        aria-labelledby={titleId}
      >
        <div className="feedback-head">
          <h2 id={titleId} className="feedback-title">
            {t('app.feedback.windowTitle')}
          </h2>
          <button
            type="button"
            className="feedback-close"
            aria-label={t('linux.feedback.form.closeButton')}
            title={t('linux.feedback.form.closeButton')}
            disabled={submitting}
            onClick={onDismiss}
          >
            <svg width="12" height="12" viewBox="0 0 12 12" aria-hidden="true" focusable="false">
              <path d="M2 2l8 8M10 2l-8 8" stroke="currentColor" strokeWidth="1.5" />
            </svg>
          </button>
        </div>
        <fieldset
          ref={scrollRef}
          className="feedback-scroll"
          disabled={submitting}
          inert={alert !== ''}
        >
          <label className="feedback-heading" htmlFor={descriptionId}>
            {t('feedback.form.descriptionSection.title')}
          </label>
          <textarea
            ref={boxRef}
            id={descriptionId}
            className="feedback-description"
            value={text}
            disabled={submitting}
            onChange={(event) => {
              const next = cut(event.target.value, MAX_LENGTH);
              setText(next);
              onMessage('draft', next, '');
            }}
          />
          {length >= COUNTER_FROM ? (
            <div
              className="feedback-counter"
              data-level={length >= MAX_LENGTH ? 'limit' : 'warn'}
            >{`${String(length)}/${String(MAX_LENGTH)}`}</div>
          ) : null}
          <h3 className="feedback-heading">{t('feedback.form.additionalInfoSection.title')}</h3>
          <div className="feedback-box">
            <div className="feedback-row">
              <label className="feedback-url-label" htmlFor={urlId}>
                {t('feedback.form.urlField.label')}
              </label>
              <input
                id={urlId}
                className="feedback-url"
                type="text"
                value={url}
                disabled={submitting}
                onChange={(event) => {
                  setUrl(event.target.value);
                }}
              />
            </div>
            <hr className="feedback-divider" />
            <div className="feedback-row">
              <div className="feedback-attach-text">
                <span>{t('feedback.form.attachmentsSection.title')}</span>
                <span className="feedback-hint">
                  {t('feedback.form.attachmentsSection.pasteImageHint')}
                </span>
              </div>
              <button
                type="button"
                className="feedback-choose"
                disabled={submitting}
                onClick={() => {
                  onMessage('choose', '', '');
                }}
              >
                <PlusIcon />
                {t('feedback.form.attachmentsSection.chooseFilesButton')}
              </button>
            </div>
            {attachments.length > 0 ? (
              <>
                <hr className="feedback-divider" />
                <ul
                  ref={listRef}
                  className="feedback-attachments"
                  aria-label={t('linux.feedback.form.attachmentsList')}
                >
                  {attachments.map((row) => (
                    <li
                      key={row.id}
                      className="feedback-attachment"
                      data-kind={row.image ? 'image' : 'file'}
                      title={row.name}
                    >
                      <AttachmentIcon image={row.image} />
                      <span className="feedback-attachment-name">
                        <span className="feedback-name-head">{splitName(row.name)[0]}</span>
                        <span className="feedback-name-tail">{splitName(row.name)[1]}</span>
                      </span>
                      {row.show ? (
                        <button
                          type="button"
                          className="feedback-attachment-button"
                          aria-label={t('linux.feedback.form.attachment.showInFolderTooltip')}
                          title={t('linux.feedback.form.attachment.showInFolderTooltip')}
                          onClick={() => {
                            onMessage('show', '', '', { attachment: row.id });
                          }}
                        >
                          <MagnifierIcon size={14} />
                        </button>
                      ) : null}
                      <button
                        type="button"
                        className="feedback-attachment-button"
                        aria-label={t('feedback.form.attachment.removeTooltip')}
                        title={t('feedback.form.attachment.removeTooltip')}
                        disabled={submitting}
                        onClick={() => {
                          onMessage('remove', '', '', { attachment: row.id });
                        }}
                      >
                        <CloseIcon />
                      </button>
                    </li>
                  ))}
                </ul>
              </>
            ) : null}
          </div>
          <LegalText
            onLink={(link) => {
              onMessage(link, '', url);
            }}
          />
        </fieldset>
        <div className="feedback-footer">
          <button
            type="button"
            className="dialog-button"
            data-kind="primary"
            disabled={!canSend || alert !== ''}
            onClick={() => {
              if (canSend) onMessage('send', text, url);
            }}
          >
            {t('feedback.form.sendButton')}
          </button>
        </div>
        {alert !== '' ? (
          <div className="feedback-alert-scrim">
            <div
              className="feedback-alert dialog"
              role="alertdialog"
              aria-modal="true"
              aria-labelledby={`${titleId}-alert`}
            >
              <h2 id={`${titleId}-alert`} className="dialog-title">
                {error !== ''
                  ? t('feedback.form.localSaveFailure.title')
                  : t('feedback.form.attachmentFailure.title')}
              </h2>
              <p className="dialog-body">{alert}</p>
              <div className="dialog-actions">
                <button
                  ref={okRef}
                  type="button"
                  className="dialog-button"
                  data-kind="primary"
                  onClick={closeAlert}
                >
                  {error !== ''
                    ? t('feedback.form.localSaveFailure.dismissButton')
                    : t('feedback.form.attachmentFailure.dismissButton')}
                </button>
              </div>
            </div>
          </div>
        ) : null}
      </div>
    </div>
  );
}
