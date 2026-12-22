// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { Fragment, useEffect, useRef, useState, useSyncExternalStore } from 'react';
import type { BookmarkRowState, ClientStore, TabIndicatorsState } from '../bridge';
import { t } from './i18n';
import { AgentBadge } from './AgentBadge';
import { PhiDefaultIcon } from './PhiDefaultIcon';
import { keepPageKeyboard } from './press-keyboard';
import { usesPhiDefaultIcon } from './phi-default-icon';
import { ChevronIcon, FolderIcon, GlobeIcon, MinusIcon, SpeakerIcon } from './icons';
import { OpenDot } from './OpenDot';
import { useTabIndicators } from './use-tab-indicators';
import { UnloadedRing } from './TabRow';

/**
 * A left mousedown on a control inside the row must not reach the row (it
 * would press it); the other buttons are the row's.
 */
function stopMouseDown(event: React.MouseEvent) {
  if (event.button === 0) event.stopPropagation();
}

interface RenameFieldProps {
  readonly title: string;
  readonly onDone: (text: string | null) => void;
}

/**
 * The inline rename (Mac BookmarkCellView.swift:941-964, 1486-1522): Enter
 * commits, Escape cancels, leaving the field commits; an empty name or the
 * same name changes nothing (the client checks the same rules again).
 */
export function RenameField({ title, onDone }: RenameFieldProps) {
  const input = useRef<HTMLInputElement>(null);
  const finished = useRef(false);
  useEffect(() => {
    input.current?.focus();
    input.current?.select();
  }, []);
  const finish = (commit: boolean) => {
    if (finished.current) return;
    finished.current = true;
    onDone(commit ? (input.current?.value ?? '') : null);
  };
  return (
    <input
      ref={input}
      className="bm-edit"
      aria-label={t('linux.app.bookmarks.nameField')}
      defaultValue={title}
      spellCheck={false}
      onMouseDown={stopMouseDown}
      onContextMenu={(event) => {
        event.stopPropagation();
      }}
      onKeyDown={(event) => {
        if (event.nativeEvent.isComposing) return;
        if (event.key === 'Enter') {
          event.preventDefault();
          finish(true);
        } else if (event.key === 'Escape') {
          event.preventDefault();
          event.stopPropagation();
          finish(false);
        }
      }}
      onBlur={() => {
        finish(true);
      }}
    />
  );
}

function RowIcon({
  row,
  indicators,
}: {
  readonly row: BookmarkRowState;
  readonly indicators: TabIndicatorsState;
}) {
  if (row.folder) return <FolderIcon open={row.expanded} />;
  let art: React.ReactNode;
  if (row.tab > 0 && row.favicon > 0) {
    art = (
      <img
        src={`/favicon/${String(row.tab)}/${String(row.favicon)}.png`}
        alt=""
        className="bm-favicon-art"
        width={14}
        height={14}
      />
    );
  } else if (usesPhiDefaultIcon(row.url)) {
    art = <PhiDefaultIcon size={14} className="bm-favicon-art" />;
  } else if (row.stored > 0) {
    art = (
      <img
        src={`/pinfavicon/${row.guid}/${String(row.stored)}.png`}
        alt=""
        className="bm-favicon-art"
        width={14}
        height={14}
      />
    );
  } else {
    art = <GlobeIcon size={14} className="bm-favicon-art" />;
  }
  return (
    <span className="bm-favicon" aria-hidden="true">
      {art}
      {row.unloaded && indicators.unloaded ? <UnloadedRing /> : null}
      {indicators.open && row.tab > 0 && !row.active ? <OpenDot /> : null}
    </span>
  );
}

/**
 * A split bookmark's other panes (Mac BookmarkCellView.swift
 * :1278-1301, :1482-1504): one icon each after the row's own, in slot order,
 * from its icon by URL, else the Phi default icon or the globe. While the
 * split is open (:676-719, :1286-1299) the second pane's icon is its
 * tab's favicon and is followed by that tab's mute button; the third and
 * fourth keep their icons by URL.
 */
function PaneIcons({
  client,
  row,
  indicators,
}: {
  readonly client: ClientStore;
  readonly row: BookmarkRowState;
  readonly indicators: TabIndicatorsState;
}) {
  return (row.panes ?? []).map((pane, index) => {
    const live = index === 0 ? pane.live : undefined;
    let art: React.ReactNode;
    if (live && live.favicon > 0) {
      art = (
        <img
          src={`/favicon/${String(live.tab)}/${String(live.favicon)}.png`}
          alt=""
          className="bm-favicon-art"
          width={14}
          height={14}
        />
      );
    } else if (usesPhiDefaultIcon(pane.url)) {
      art = <PhiDefaultIcon size={14} className="bm-favicon-art" />;
    } else if (pane.stored > 0) {
      art = (
        <img
          src={`/pinfavicon/${row.guid}~${String(index + 1)}/${String(pane.stored)}.png`}
          alt=""
          className="bm-favicon-art"
          width={14}
          height={14}
        />
      );
    } else {
      art = <GlobeIcon size={14} className="bm-favicon-art" />;
    }
    return (
      <Fragment key={index}>
        <span className="bm-favicon" aria-hidden="true">
          {art}
          {live?.unloaded && indicators.unloaded ? <UnloadedRing /> : null}
        </span>
        {live && (live.audible || live.muted) ? (
          <MuteButton client={client} tab={live.tab} muted={live.muted} />
        ) : null}
      </Fragment>
    );
  });
}

/** An open tab's mute button on a bookmark row. */
function MuteButton({
  client,
  tab,
  muted,
}: {
  readonly client: ClientStore;
  readonly tab: number;
  readonly muted: boolean;
}) {
  return (
    <button
      type="button"
      className="bm-mute"
      aria-label={t(muted ? 'linux.app.tabRow.unmuteButton' : 'linux.app.tabRow.muteButton')}
      aria-pressed={muted}
      onMouseDown={stopMouseDown}
      onClick={() => {
        client.send({ type: 'tab_set_muted', id: tab, muted: !muted });
      }}
    >
      <SpeakerIcon muted={muted} />
    </button>
  );
}

/**
 * A pane's name on a split bookmark's row (Mac BookmarkCellView.swift:858-866):
 * its saved title, else its host without a leading "www.", else nothing.
 */
function paneName(title: string, url: string): string {
  if (title !== '') return title;
  let host = '';
  try {
    host = new URL(url).hostname;
  } catch {
    return '';
  }
  return host.startsWith('www.') && host.length > 4 ? host.slice(4) : host;
}

/**
 * The text of a row: its saved title (or URL); for a split, every pane's name
 * that is not empty, joined by " \u2022 " (Mac BookmarkCellView.swift:786-828).
 */
function rowText(row: BookmarkRowState): string {
  const primary = row.title || row.url;
  const others = (row.panes ?? []).map((pane) => paneName(pane.title, pane.url));
  return [primary, ...others].filter((name) => name !== '').join(' \u2022 ');
}

interface RowProps {
  readonly client: ClientStore;
  readonly row: BookmarkRowState;
  readonly indicators: TabIndicatorsState;
  readonly editing: boolean;
  readonly onEdited: (text: string | null) => void;
}

function Row({ client, row, indicators, editing, onEdited }: RowProps) {
  const press = () => {
    client.send({ type: 'bm_click', guid: row.guid });
  };
  const open = row.tab > 0;
  return (
    <div
      className="bm-row"
      role="treeitem"
      aria-label={rowText(row)}
      aria-level={row.level}
      aria-expanded={row.folder ? row.expanded : undefined}
      aria-selected={open ? row.active : undefined}
      tabIndex={0}
      style={{ '--bm-level': row.level } as React.CSSProperties}
      data-folder={row.folder ? 'true' : undefined}
      data-open={open ? 'true' : undefined}
      data-closed={!row.folder && !open ? 'true' : undefined}
      data-unloaded={row.unloaded && indicators.unloaded ? 'true' : undefined}
      data-dot-unloaded={
        (row.unloaded || row.panes?.[0]?.live?.unloaded) && indicators.unloaded ? 'true' : undefined
      }
      // The outline acts on mouse down, like the tab rows.
      onMouseDown={(event) => {
        if (editing) return;
        keepPageKeyboard(client, event);
        if (event.button === 0) {
          press();
        } else if (event.button === 1) {
          event.preventDefault();
        }
      }}
      onContextMenu={(event) => {
        event.preventDefault();
        event.stopPropagation();
        if (editing) return;
        client.send({
          type: 'bm_menu',
          guid: row.guid,
          x: Math.max(0, Math.round(event.clientX)),
          y: Math.max(0, Math.round(event.clientY)),
        });
      }}
      onKeyDown={(event) => {
        if (editing || event.target !== event.currentTarget) return;
        if (event.key === 'Enter' || event.key === ' ') {
          event.preventDefault();
          press();
        }
      }}
    >
      <RowIcon row={row} indicators={indicators} />
      {open && (row.audible || row.muted) ? (
        <MuteButton client={client} tab={row.tab} muted={row.muted} />
      ) : null}
      <PaneIcons client={client} row={row} indicators={indicators} />
      {editing ? (
        <RenameField title={row.title} onDone={onEdited} />
      ) : (
        <span className="bm-title">
          <span className="bm-title-text">{rowText(row)}</span>
        </span>
      )}
      {open && !editing ? (
        <button
          type="button"
          className="bm-close"
          aria-label={t('linux.app.tabRow.closeButton')}
          onMouseDown={stopMouseDown}
          onClick={() => {
            // An open split: every pane (Mac closeBookmark,
            // BrowserState+Bookmark.swift:409-424).
            client.send({ type: 'tab_close', id: row.tab });
            for (const pane of row.panes ?? []) {
              if (pane.live) client.send({ type: 'tab_close', id: pane.live.tab });
            }
          }}
        >
          <MinusIcon />
        </button>
      ) : null}
      {/* The row's tab or, for an open split bookmark, any pane's
          (Mac BookmarkCellView.swift:1338-1352; never on a folder). */}
      {!row.folder && (row.agent || row.panes?.some((pane) => pane.live?.agent)) ? (
        <AgentBadge />
      ) : null}
    </div>
  );
}

/**
 * The Space's bookmark section at the head of the tab list (Mac
 * TabListViewController.swift:925-938, SpaceRootCellView.swift,
 * BookmarkCellView.swift): a header row with the Space's name (no plus, a
 * press folds or unfolds the section), then the tree. Nothing at all while
 * the Space has no bookmark or folder.
 */
export function BookmarkSection({ client }: { readonly client: ClientStore }) {
  const state = useSyncExternalStore(client.subscribe, () => client.getState().bookmarks);
  const indicators = useTabIndicators(client);
  // The row in inline rename. `seen` is whether it has been listed yet: a
  // new folder's event can come before its row, and an edit whose row went
  // away is over.
  const [edit, setEdit] = useState<{ guid: string; seen: boolean; space: string } | null>(null);
  const space = useSyncExternalStore(
    client.subscribe,
    () => client.getState().spaces?.current ?? '',
  );
  const items = state?.items;
  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type === 'bookmark_edit') {
          setEdit({
            guid: event.guid,
            seen: false,
            space: client.getState().spaces?.current ?? '',
          });
        }
      }),
    [client],
  );
  // Adjusted while rendering (the row's arrival and its removal end the wait).
  if (edit && edit.space !== space) {
    // Another Space: what was asked on the one left is not asked here.
    setEdit(null);
  } else if (edit) {
    const listed = items?.some((row) => row.guid === edit.guid) ?? false;
    if (listed && !edit.seen) setEdit({ guid: edit.guid, seen: true, space: edit.space });
    else if (!listed && edit.seen) setEdit(null);
  }

  if (!state?.shown) return null;
  const toggle = () => {
    client.send({ type: 'bm_root_toggle' });
  };
  return (
    <section className="bookmarks" aria-label={t('linux.app.bookmarks.regionName')}>
      <div
        className="bm-header"
        role="button"
        tabIndex={0}
        aria-expanded={state.expanded}
        onMouseDown={(event) => {
          if (event.button === 0) toggle();
        }}
        onKeyDown={(event) => {
          if (event.key === 'Enter' || event.key === ' ') {
            event.preventDefault();
            toggle();
          }
        }}
      >
        <span className="bm-chevron" data-open={state.expanded ? 'true' : undefined}>
          <ChevronIcon />
        </span>
        <span className="bm-header-title">{state.title}</span>
      </div>
      {state.expanded ? (
        <div className="bm-rows" role="tree" aria-label={t('linux.app.bookmarks.regionName')}>
          {state.items.map((row) => (
            <Row
              key={row.guid}
              client={client}
              row={row}
              indicators={indicators}
              editing={edit?.guid === row.guid}
              onEdited={(text) => {
                setEdit(null);
                const name = text?.trim() ?? '';
                if (name !== '' && name !== row.title) {
                  client.send({ type: 'bm_rename', guid: row.guid, text: name });
                }
                // The group overview takes back the keyboard it let the field have.
                client.send({ type: 'bm_edit_end' });
              }}
            />
          ))}
        </div>
      ) : null}
    </section>
  );
}
