// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  useEffect,
  useId,
  useLayoutEffect,
  useRef,
  useState,
  type CSSProperties,
  type KeyboardEvent,
} from 'react';
import { isAgentImage } from '../bridge/agent-images';
import { AgentMark } from '../shared/AgentMark';
import { TerminalMark } from '../shared/TerminalMark';
import type { SkillTarget } from './host';
import { t } from './i18n';

/** What a menu item says: Mac's "<name>  <folder>" and a trailing "  check mark" when installed (:713-723). */
function itemLabel(target: SkillTarget): string {
  return `${target.name}  ${target.folder}${target.installed ? '  \u2713' : ''}`;
}

/** Room left above and below the menu inside the window. */
const MARGIN = 8;

/**
 * "Install the phi-browser skill" (Mac DeveloperSettingsView.swift
 * :691-743): the title, the description and the "Add skill to..." menu.
 * The menu is the page's own, not a `<select>`: picking a ticked item again
 * reinstalls (a select would not report it), the button keeps its words, and
 * the list has a separator and ticks. Enter or Space opens it, the arrows
 * move, Enter picks, Escape closes it and gives the focus back.
 */
export function SkillInstallRow({
  targets,
  onInstall,
}: {
  readonly targets: readonly SkillTarget[];
  /** A target's id, or "all". */
  readonly onInstall: (which: string) => void;
}) {
  const [open, setOpen] = useState(false);
  const [active, setActive] = useState(0);
  const [place, setPlace] = useState<CSSProperties>({});
  const button = useRef<HTMLButtonElement>(null);
  const menu = useRef<HTMLDivElement>(null);
  const itemRefs = useRef<(HTMLButtonElement | null)[]>([]);
  const menuId = useId();
  const keys = ['all', ...targets.map((target) => target.id)];

  const close = () => {
    setOpen(false);
    button.current?.focus();
  };
  const pick = (which: string) => {
    close();
    onInstall(which);
  };

  // Under the button, right edges aligned; moved up when it would leave the
  // window (the pane scrolls, the menu does not).
  useLayoutEffect(() => {
    if (!open || !button.current || !menu.current) return;
    const anchor = button.current.getBoundingClientRect();
    const height = menu.current.offsetHeight;
    const below = anchor.bottom + 4;
    const top =
      below + height + MARGIN <= window.innerHeight
        ? below
        : Math.max(MARGIN, window.innerHeight - height - MARGIN);
    setPlace({ top, right: Math.max(MARGIN, window.innerWidth - anchor.right) });
  }, [open]);

  useEffect(() => {
    if (open) itemRefs.current[active]?.focus();
  }, [open, active]);

  // Escape is caught before the window's own, which closes the window; a
  // press outside closes the menu without a pick.
  useEffect(() => {
    if (!open) return;
    const onKey = (event: globalThis.KeyboardEvent) => {
      if (event.key !== 'Escape') return;
      event.preventDefault();
      close();
    };
    const onPress = (event: MouseEvent) => {
      const target = event.target as Node;
      if (!menu.current?.contains(target) && !button.current?.contains(target)) {
        setOpen(false);
      }
    };
    document.addEventListener('keydown', onKey, true);
    document.addEventListener('mousedown', onPress, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
      document.removeEventListener('mousedown', onPress, true);
    };
  }, [open]);

  const onMenuKey = (event: KeyboardEvent) => {
    if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
      event.preventDefault();
      const step = event.key === 'ArrowDown' ? 1 : keys.length - 1;
      setActive((active + step) % keys.length);
    } else if (event.key === 'Enter') {
      event.preventDefault(); // No second pick from the button's own click.
      const key = keys[active];
      if (key === undefined) close();
      else pick(key);
    } else if (event.key === 'Tab') {
      setOpen(false);
    }
  };

  return (
    <div className="row row-top skill-row">
      <div className="toggle-text">
        <span className="row-title">{t('settings.developer.skillInstall.sectionTitle')}</span>
        <span className="hint">{t('settings.developer.skillInstall.description')}</span>
      </div>
      <button
        ref={button}
        type="button"
        className="button skill-menu-button"
        aria-haspopup="menu"
        aria-expanded={open}
        aria-controls={open ? menuId : undefined}
        onClick={() => {
          if (open) {
            setOpen(false);
            return;
          }
          setActive(0);
          setOpen(true);
        }}
      >
        {t('settings.developer.skillInstall.targetMenuButton')}
      </button>
      {open && (
        <div
          ref={menu}
          id={menuId}
          role="menu"
          tabIndex={-1}
          className="skill-menu"
          style={place}
          onKeyDown={onMenuKey}
        >
          {keys.map((key, index) => {
            const target = targets[index - 1];
            const item = (
              <button
                key={key}
                ref={(element) => {
                  itemRefs.current[index] = element;
                }}
                type="button"
                role="menuitem"
                tabIndex={index === active ? 0 : -1}
                className="skill-menu-item"
                onClick={() => {
                  pick(key);
                }}
              >
                {target &&
                  (isAgentImage(target.image) ? (
                    <AgentMark image={target.image} />
                  ) : (
                    <TerminalMark />
                  ))}
                {target ? itemLabel(target) : t('settings.developer.skillInstall.allAgentsAction')}
              </button>
            );
            return index === 0
              ? [item, <div key="separator" role="separator" className="skill-menu-separator" />]
              : item;
          })}
        </div>
      )}
    </div>
  );
}

/**
 * "Replace the existing skill?" (Mac confirmSkillOverwrite, :850-864), drawn
 * as the page's other questions are: Replace is Mac's primary button and so
 * the default one (it takes the focus); Escape and Cancel answer Cancel.
 */
export function ConfirmSkillReplace({
  path,
  onAnswer,
}: {
  readonly path: string;
  readonly onAnswer: (replace: boolean) => void;
}) {
  const titleId = useId();
  const messageId = useId();
  const replace = useRef<HTMLButtonElement>(null);
  useEffect(() => replace.current?.focus(), []);
  useEffect(() => {
    const onKey = (event: globalThis.KeyboardEvent) => {
      if (event.key !== 'Escape') return;
      event.preventDefault();
      onAnswer(false);
    };
    document.addEventListener('keydown', onKey, true);
    return () => {
      document.removeEventListener('keydown', onKey, true);
    };
  }, [onAnswer]);
  return (
    <div className="scrim">
      <div
        className="dialog"
        role="alertdialog"
        aria-modal="true"
        aria-labelledby={titleId}
        aria-describedby={messageId}
      >
        <h2 id={titleId} className="dialog-title">
          {t('settings.developer.skillInstall.overwriteConfirmation.title')}
        </h2>
        <p id={messageId} className="dialog-message">
          {t('settings.developer.skillInstall.overwriteConfirmation.message', path)}
        </p>
        <div className="dialog-buttons">
          <button
            type="button"
            className="button"
            onClick={() => {
              onAnswer(false);
            }}
          >
            {t('settings.developer.skillInstall.overwriteConfirmation.cancelButton')}
          </button>
          <button
            type="button"
            ref={replace}
            className="button"
            onClick={() => {
              onAnswer(true);
            }}
          >
            {t('settings.developer.skillInstall.overwriteConfirmation.replaceButton')}
          </button>
        </div>
      </div>
    </div>
  );
}
