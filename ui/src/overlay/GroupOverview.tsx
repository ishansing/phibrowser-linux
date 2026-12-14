// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { Fragment, useCallback, useEffect, useRef, useState } from 'react';
import type { CSSProperties, FocusEvent } from 'react';
import { TAB_GROUP_COLOURS, TAB_GROUP_COLOUR_NAMES } from '../bridge';
import type { OpenGroupOverviewMessage, OverviewCard, TabGroupColour } from '../bridge';
import { ChevronDownIcon, CloseIcon, GlobeIcon, PlusIcon } from '../app/icons';
import { t } from './i18n';
import { overviewLayout } from './overview-layout';
import './group-overview.css';

/** A card's text: the title, the url when it has none (GroupOverviewView.swift:373). */
function cardTitle(card: OverviewCard): string {
  return card.title === '' ? card.url : card.title;
}

/** The site's icon, 16 square (14 in a split card, :522-532); a globe while the tab has none (:405-416). */
function CardIcon({ card, size = 16 }: { readonly card: OverviewCard; readonly size?: number }) {
  return card.favicon > 0 ? (
    <img
      className="overview-icon"
      src={`/favicon/${String(card.tab)}/${String(card.favicon)}.png`}
      width={size}
      height={size}
      alt=""
    />
  ) : (
    <GlobeIcon size={size} className="overview-globe" />
  );
}

/**
 * The 16:10 preview (:194-212, :541-548): the page's picture (Chromium's cached thumbnail)
 * scaled to fill and cut; without one, or when it cannot be loaded, the placeholder: the icon and
 * the title on the group's colour at 12 percent.
 */
function CardPreview({ card }: { readonly card: OverviewCard }) {
  const [failed, setFailed] = useState(0);
  const picture = card.picture > 0 && failed !== card.picture;
  return (
    <span className="overview-preview" data-picture={picture ? 'true' : 'false'} aria-hidden="true">
      {picture ? (
        <img
          className="overview-picture"
          src={`/thumbnail/${String(card.tab)}/${String(card.picture)}.png`}
          alt=""
          onError={() => {
            setFailed(card.picture);
          }}
        />
      ) : (
        <>
          <CardIcon card={card} />
          <span className="overview-preview-title">{cardTitle(card)}</span>
        </>
      )}
    </span>
  );
}

/**
 * The grid's items (:113-133): the client marks the panes of a split that is one item with its id,
 * and the neighbouring cards of one id are one; every other card is an item of its own.
 */
function overviewItems(cards: readonly OverviewCard[]): [OverviewCard, ...OverviewCard[]][] {
  const items: [OverviewCard, ...OverviewCard[]][] = [];
  for (const card of cards) {
    const last = items.at(-1);
    if (card.split !== '' && last?.[0].split === card.split) last.push(card);
    else items.push([card]);
  }
  return items;
}

/** Under this pane width a split card's footer drops the titles (:432-434). */
const TITLED_PANE_WIDTH = 90;

interface SplitCardProps {
  readonly panes: readonly OverviewCard[];
  readonly cardWidth: number;
  readonly onSelect: (tab: number) => void;
  readonly onCloseTab: (tab: number) => void;
}

/**
 * A split as one card (:419-520): the panes' previews side by side in the 16:10 area, equal
 * widths, a 1 px separator, whatever the split's own direction; under it a part per pane with the
 * icon, the title and a close button of that pane's tab. A press on a pane's picture or part selects
 * that tab. The picture's button repeats the part's, so only the part's is reached by the keyboard
 * and named. No part is marked as the current one: Mac's cards mark none (:716-740).
 */
function SplitCard({ panes, cardWidth, onSelect, onCloseTab }: SplitCardProps) {
  const titled = (cardWidth - (panes.length - 1)) / panes.length >= TITLED_PANE_WIDTH;
  return (
    <div
      className="overview-card overview-split"
      data-testid="overview-card"
      style={{ width: cardWidth }}
    >
      <div className="overview-split-previews">
        {panes.map((pane, index) => (
          <Fragment key={pane.tab}>
            {index > 0 && <span className="overview-split-separator" aria-hidden="true" />}
            <button
              type="button"
              className="overview-pane"
              tabIndex={-1}
              aria-hidden="true"
              onMouseDown={(event) => {
                event.preventDefault();
              }}
              onClick={() => {
                onSelect(pane.tab);
              }}
            >
              <CardPreview card={pane} />
            </button>
          </Fragment>
        ))}
      </div>
      <div className="overview-split-footer">
        {panes.map((pane, index) => (
          <Fragment key={pane.tab}>
            {index > 0 && <span className="overview-split-separator" aria-hidden="true" />}
            <div className="overview-part">
              <button
                type="button"
                className="overview-part-main"
                aria-label={cardTitle(pane)}
                onClick={() => {
                  onSelect(pane.tab);
                }}
              >
                <CardIcon card={pane} size={14} />
                {titled && <span className="overview-part-title">{cardTitle(pane)}</span>}
              </button>
              <button
                type="button"
                className="overview-part-close"
                aria-label={t(
                  'browser.tabGroupOverview.splitCard.closePaneButtonAccessibilityLabel',
                )}
                onClick={() => {
                  onCloseTab(pane.tab);
                }}
              >
                <CloseIcon />
              </button>
            </div>
          </Fragment>
        ))}
      </div>
    </div>
  );
}

interface GroupEditorProps {
  readonly color: TabGroupColour;
  readonly text: string;
  readonly onText: (text: string) => void;
  readonly onCommit: () => void;
  readonly onColor: (color: TabGroupColour) => void;
  /** The keyboard leaves one of the editor's controls. */
  readonly onBlur: (event: FocusEvent) => void;
}

/**
 * The header's editor (:603-684): a field 228 by 34 with a border in the group's colour, under it
 * the nine colours as round buttons, the group's one marked. Enter commits and the editor stays
 * (:627); a colour applies at once.
 */
function GroupEditor({ color, text, onText, onCommit, onColor, onBlur }: GroupEditorProps) {
  const field = useRef<HTMLInputElement>(null);
  useEffect(() => {
    field.current?.focus();
    field.current?.select();
  }, []);
  return (
    <>
      <input
        ref={field}
        type="text"
        className="overview-name"
        aria-label={t('browser.tabGroupOverview.nameField.placeholder')}
        placeholder={t('browser.tabGroupOverview.nameField.placeholder')}
        spellCheck={false}
        value={text}
        onBlur={onBlur}
        onChange={(event) => {
          onText(event.target.value);
        }}
        onKeyDown={(event) => {
          if (event.key !== 'Enter' || event.nativeEvent.isComposing) return;
          event.preventDefault();
          onCommit();
        }}
      />
      <div className="overview-colors">
        {TAB_GROUP_COLOURS.map((one) => (
          <button
            key={one}
            type="button"
            className="overview-color"
            data-color={one}
            aria-label={TAB_GROUP_COLOUR_NAMES[one]}
            aria-pressed={one === color}
            onBlur={onBlur}
            // The keyboard stays in the field.
            onPointerDown={(event) => {
              event.preventDefault();
            }}
            onClick={() => {
              onColor(one);
            }}
          />
        ))}
      </div>
    </>
  );
}

interface GroupOverviewProps {
  readonly overview: OpenGroupOverviewMessage;
  /** This page's own top left in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  readonly onSelect: (tab: number) => void;
  readonly onCloseTab: (tab: number) => void;
  readonly onClose: () => void;
  /** The "New Tab" card's press. */
  readonly onNewTab: () => void;
  /** The editor's title: as typed (`draft`), or on Enter and as the editor closes (`commit`). */
  readonly onTitle: (action: 'draft' | 'commit', text: string) => void;
  readonly onColor: (color: TabGroupColour) => void;
  /**
   * An item is open above it (a menu, a dialog, the input panel, a popup): Escape is that item's,
   * and a press on the overview closes a boxed item instead of acting (the overlay covers the
   * page here, as over the fog).
   */
  readonly covered?: boolean;
  readonly onOutsidePress?: () => void;
}

/**
 * The group overview (Mac GroupOverviewView.swift:260-405): over the content area
 * on the window's background, the header 52 high (the colour dot, the title in 16 semibold on one
 * line, the close button "Close Group Overview"), under it a grid of cards that scrolls: a 16:10
 * preview over a strip 44 high with the site's icon, the title in 13 medium and the close button
 * "Close Tab". The preview is the page's picture, or the placeholder Mac draws without a thumbnail
 * (CardPreview). A card's press selects its tab; Escape closes as the header's button does
 * (GroupOverviewViewController.swift:49-91). The dot, the title and a chevron are one button that
 * opens the editor (:326-356); a "New Tab" card ends the grid (:298-302, :564-600). A split that is
 * one item is one card (SplitCard). The editor closes on Escape (alone: Mac's popover has its own),
 * on a press outside it and when the keyboard leaves it (the page lost it, an item opened above),
 * and commits as it goes (:644-649). The client owns what happens: this only reports.
 */
export function GroupOverview({
  overview,
  origin,
  onSelect,
  onCloseTab,
  onClose,
  onNewTab,
  onTitle,
  onColor,
  covered = false,
  onOutsidePress,
}: GroupOverviewProps) {
  // The open editor's text, for the group it was opened on; another group's overview has none.
  const [edit, setEdit] = useState<{ group: string; text: string } | null>(null);
  // Forgotten, not hidden: its group shown again starts closed (the client has the draft).
  if (edit !== null && edit.group !== overview.group) setEdit(null);
  const text = edit?.group === overview.group ? edit.text : null;
  const editor = useRef<HTMLDivElement>(null);
  // The press that closed the editor also swallows its click.
  const swallowClick = useRef(false);
  const closeEditor = useCallback(() => {
    if (text === null) return;
    setEdit(null);
    onTitle('commit', text);
  }, [text, onTitle]);
  useEffect(() => {
    if (covered) return;
    const onKey = (event: KeyboardEvent) => {
      if (event.key !== 'Escape' || event.ctrlKey || event.altKey || event.metaKey) return;
      // An item above took it: the page may have drawn without that item, and set this listener,
      // while the same key press is still on its way here.
      if (event.defaultPrevented || event.isComposing) return;
      event.preventDefault();
      if (text === null) onClose();
      else closeEditor();
    };
    window.addEventListener('keydown', onKey);
    return () => {
      window.removeEventListener('keydown', onKey);
    };
  }, [covered, text, closeEditor, onClose]);
  const { columns, cardWidth } = overviewLayout(overview.width);
  const style: CSSProperties = {
    left: overview.x - origin.x,
    top: overview.y - origin.y,
    width: overview.width,
    height: overview.height,
  };
  return (
    <div
      className="group-overview"
      data-testid="group-overview"
      data-color={overview.color}
      data-client-x={overview.x}
      data-client-y={overview.y}
      style={style}
      onPointerDownCapture={(event) => {
        swallowClick.current = false;
        if (onOutsidePress) {
          event.preventDefault();
          event.stopPropagation();
          onOutsidePress();
        } else if (text !== null && !editor.current?.contains(event.target as Node)) {
          event.preventDefault();
          event.stopPropagation();
          swallowClick.current = true;
          closeEditor();
        } else if (text !== null && !(event.target instanceof HTMLInputElement)) {
          // The editor's own ground and colours: the keyboard stays in the field.
          event.preventDefault();
        }
      }}
      onClickCapture={(event) => {
        if (!swallowClick.current) return;
        swallowClick.current = false;
        event.preventDefault();
        event.stopPropagation();
      }}
    >
      <div className="overview-header" data-testid="overview-header">
        <h1 className="overview-title">
          <button
            type="button"
            className="overview-edit"
            aria-haspopup="dialog"
            aria-expanded={text !== null}
            onClick={() => {
              setEdit({ group: overview.group, text: overview.name });
            }}
          >
            <span className="overview-dot" aria-hidden="true" />
            <span className="overview-title-text">{overview.title}</span>
            <ChevronDownIcon className="overview-chevron" />
          </button>
        </h1>
        <button
          type="button"
          className="overview-close"
          aria-label={t('browser.tabGroupOverview.closeButton.accessibilityLabel')}
          onClick={onClose}
        >
          <CloseIcon />
        </button>
      </div>
      {text === null ? null : (
        <div className="overview-editor" data-testid="overview-editor" ref={editor}>
          <GroupEditor
            color={overview.color}
            text={text}
            onText={(next) => {
              setEdit({ group: overview.group, text: next });
              onTitle('draft', next);
            }}
            onCommit={() => {
              onTitle('commit', text);
            }}
            onColor={onColor}
            // The keyboard gone from the editor: the page lost it (a press in the sidebar) or an
            // item opened above took it.
            onBlur={(event) => {
              if (!editor.current?.contains(event.relatedTarget)) closeEditor();
            }}
          />
        </div>
      )}
      <div className="overview-scroll">
        <div
          className="overview-grid"
          data-testid="overview-grid"
          style={{ gridTemplateColumns: `repeat(${String(columns)}, ${String(cardWidth)}px)` }}
        >
          {overviewItems(overview.cards).map((panes) => {
            const [card] = panes;
            if (panes.length > 1) {
              return (
                <SplitCard
                  key={card.tab}
                  panes={panes}
                  cardWidth={cardWidth}
                  onSelect={onSelect}
                  onCloseTab={onCloseTab}
                />
              );
            }
            return (
              <div
                key={card.tab}
                className="overview-card"
                data-testid="overview-card"
                style={{ width: cardWidth }}
              >
                <button
                  type="button"
                  className="overview-card-main"
                  aria-label={cardTitle(card)}
                  onClick={() => {
                    onSelect(card.tab);
                  }}
                >
                  <CardPreview card={card} />
                  <span className="overview-footer">
                    <CardIcon card={card} />
                    <span className="overview-card-title">{cardTitle(card)}</span>
                  </span>
                </button>
                <button
                  type="button"
                  className="overview-card-close"
                  aria-label={t('browser.tabGroupOverview.tabCard.closeButtonAccessibilityLabel')}
                  onClick={() => {
                    onCloseTab(card.tab);
                  }}
                >
                  <CloseIcon />
                </button>
              </div>
            );
          })}
          <div
            className="overview-card overview-new"
            data-testid="overview-new-card"
            style={{ width: cardWidth }}
          >
            <button type="button" className="overview-card-main" onClick={onNewTab}>
              <span className="overview-new-preview" aria-hidden="true">
                <PlusIcon />
              </span>
              <span className="overview-new-title">
                {t('browser.tabGroupOverview.newTabCardTitle')}
              </span>
            </button>
          </div>
        </div>
      </div>
    </div>
  );
}
