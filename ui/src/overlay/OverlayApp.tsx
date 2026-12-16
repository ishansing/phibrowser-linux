// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useCallback, useEffect, useRef, useState } from 'react';
import type {
  MenuEntry,
  OpenDialogMessage,
  OpenEditorMessage,
  OpenDownloadsPanelMessage,
  OpenExtensionsPanelMessage,
  OpenAgentPillMessage,
  OpenHandoffCardMessage,
  OpenFogMessage,
  OpenGroupOverviewMessage,
  OpenIconPickerPanelMessage,
  OpenInputMessage,
  OpenMenuMessage,
  OpenNoticeMessage,
  OpenThemePickerPanelMessage,
  OpenSpaceCardMessage,
  OpenSpaceChooserMessage,
  OpenTabSearchMessage,
  OpenFeedbackMessage,
  OpenToastsMessage,
  OverlayBridge,
} from '../bridge';
import { PageIconShell } from '../app/page-icon-src';
import { ForcedDark, useForcedDarkDocument } from '../shared/forced-dark';
import { Dialog } from './Dialog';
import { Editor } from './Editor';
import { FeedbackForm } from './FeedbackForm';
import { Downloads } from './Downloads';
import { ExtensionsMenu } from './ExtensionsMenu';
import { AgentPill } from './AgentPill';
import { HandoffCard } from './HandoffCard';
import { Fog } from './Fog';
import { GroupOverview } from './GroupOverview';
import { useAgentCursor } from './useAgentCursor';
import { IconPicker } from './IconPicker';
import { InputPanel } from './InputPanel';
import { Menu } from './Menu';
import { Notice } from './Notice';
import { ThemePicker } from './ThemePicker';
import { SpaceCard } from './SpaceCard';
import { SpaceChooser } from './SpaceChooser';
import { TabSearch } from './TabSearch';
import { Toasts } from './Toasts';

interface OverlayAppProps {
  readonly bridge: OverlayBridge;
}

type Modal =
  | OpenMenuMessage
  | OpenDialogMessage
  | OpenInputMessage
  | OpenDownloadsPanelMessage
  | OpenExtensionsPanelMessage
  | OpenIconPickerPanelMessage
  | OpenThemePickerPanelMessage
  | OpenSpaceChooserMessage
  | OpenTabSearchMessage
  | OpenFeedbackMessage
  | OpenEditorMessage;

function findEntry(entries: readonly MenuEntry[], id: string): MenuEntry | undefined {
  for (const entry of entries) {
    if (entry.separator) continue;
    if (entry.id === id) return entry;
    const inner = findEntry(entry.items, id);
    if (inner) return inner;
  }
  return undefined;
}

function copyToClipboard(text: string): void {
  if (text === '') return;
  try {
    navigator.clipboard.writeText(text).catch(() => {
      // Refused: the item's answer still goes.
    });
  } catch {
    // No clipboard here.
  }
}

/**
 * This page's size, and a way to read it again now. The `resize` event is not
 * a promise about when: the window grows when the client shows the overlay
 * and the event can come after the client's `open` is read, so a menu that
 * is placed from the last event is placed for the old size. `refresh` reads
 * the size the window has at this moment.
 */
function useViewport() {
  const [size, setSize] = useState({ width: window.innerWidth, height: window.innerHeight });
  const refresh = useCallback(() => {
    setSize({ width: window.innerWidth, height: window.innerHeight });
  }, []);
  useEffect(() => {
    const update = () => {
      setSize({ width: window.innerWidth, height: window.innerHeight });
    };
    // The window may have changed size since the first render.
    update();
    window.addEventListener('resize', update);
    return () => {
      window.removeEventListener('resize', update);
    };
  }, []);
  return [size, refresh] as const;
}

/**
 * The extensions popup's shadow margin on each axis, left plus right and top
 * plus bottom (the client's OverlayManager::kPopupMargin, 30/22/30/38).
 */
const POPUP_MARGIN = { width: 60, height: 60 };

/**
 * A menu over the extensions popup. The client grows the
 * overlay from the popup's box to the client area as it opens it, and the
 * open message can come before the page has that size: placed then, the menu
 * is squeezed into the popup's box (real binary). So it shows only once the
 * window is larger than the popup with its margin, and is placed again when
 * the window's size changes (it only grows: a resize of the Phi window ends
 * it at the client).
 */
function MenuOverPopup(props: Parameters<typeof Menu>[0]) {
  const { viewport } = props;
  // The popup is on the page already (it renders before this); read at each
  // render, which a change of the viewport brings.
  const box = document.querySelector('.extensions-menu')?.getBoundingClientRect();
  const grown =
    !box ||
    viewport.width > box.width + POPUP_MARGIN.width + 1 ||
    viewport.height > box.height + POPUP_MARGIN.height + 1;
  if (!grown) return null;
  return <Menu key={`${String(viewport.width)}x${String(viewport.height)}`} {...props} />;
}

/**
 * The overlay page: what the client asks to be shown over the web content,
 * one modal item (a menu or a dialog), notices and the downloads toasts, and the answers it sends
 * back (protocol/README.md, "Overlay"). The client owns what is open; the page
 * draws it, reports what the user did and forgets the item when it answered.
 * Each answer is sent once: the item is gone from the page the moment it is
 * sent.
 */
export function OverlayApp({ bridge }: OverlayAppProps) {
  const [modal, setModal] = useState<Modal | null>(null);
  // A menu over the extensions popup; shown only while the
  // popup it names is the modal item.
  const [over, setOver] = useState<OpenMenuMessage | null>(null);
  const [notices, setNotices] = useState<readonly OpenNoticeMessage[]>([]);
  const [toasts, setToasts] = useState<OpenToastsMessage | null>(null);
  const [fog, setFog] = useState<OpenFogMessage | null>(null);
  const [pill, setPill] = useState<OpenAgentPillMessage | null>(null);
  const [card, setCard] = useState<OpenHandoffCardMessage | null>(null);
  const [overview, setOverview] = useState<OpenGroupOverviewMessage | null>(null);
  const [spaceCard, setSpaceCard] = useState<OpenSpaceCardMessage | null>(null);
  // The card shown now, for the close that names it.
  const spaceCardId = useRef(0);
  const agent = useAgentCursor();
  const [origin, setOrigin] = useState({ x: 0, y: 0 });
  const [shell, setShell] = useState(0);
  const [incognito, setIncognito] = useState(false);
  useForcedDarkDocument(incognito);
  const [viewport, refreshViewport] = useViewport();

  useEffect(() => {
    const off = bridge.subscribe((message) => {
      switch (message.type) {
        case 'open_menu':
          refreshViewport();
          if (message.over === undefined) {
            setOver(null);
            setModal(message);
          } else {
            setOver(message);
          }
          break;
        case 'open_dialog':
        case 'open_input':
        case 'open_downloads_panel':
        case 'open_extensions_panel':
        case 'open_icon_picker_panel':
        case 'open_theme_picker_panel':
        case 'open_space_chooser':
        case 'open_tab_search':
        case 'open_feedback':
        case 'open_editor':
          // Placed for the size the window has now (see useViewport).
          refreshViewport();
          setOver(null);
          setModal(message);
          break;
        case 'open_notice':
          setNotices((all) => [...all.filter((n) => n.id !== message.id), message]);
          break;
        case 'open_toasts':
          // The same id again is new rows of the same toasts.
          setToasts(message);
          break;
        case 'open_fog':
          // The same id again is the fog moved or recoloured.
          setFog(message);
          agent.actions.fogOpened(message.id);
          break;
        case 'agent_cursor':
          agent.actions.cursorMoved(message.x, message.y);
          break;
        case 'agent_effect':
          agent.actions.effectPlayed(message);
          break;
        case 'open_agent_pill':
          // The same id again is the pill changed in place.
          setPill(message);
          break;
        case 'open_handoff_card':
          // The same id again is the card's text changed in place.
          setCard(message);
          break;
        case 'open_space_card':
          spaceCardId.current = message.id;
          setSpaceCard(message);
          break;
        case 'open_group_overview':
          // The same id again is the overview's cards or place changed.
          setOverview(message);
          break;
        case 'close':
          setModal((current) => (current?.id === message.id ? null : current));
          setOver((current) =>
            current?.id === message.id || current?.over === message.id ? null : current,
          );
          setNotices((all) => all.filter((n) => n.id !== message.id));
          setToasts((current) => (current?.id === message.id ? null : current));
          setFog((current) => (current?.id === message.id ? null : current));
          agent.actions.fogClosed(message.id);
          setPill((current) => (current?.id === message.id ? null : current));
          setCard((current) => (current?.id === message.id ? null : current));
          setOverview((current) => (current?.id === message.id ? null : current));
          if (spaceCardId.current === message.id) {
            spaceCardId.current = 0;
            setSpaceCard(null);
            // The client keeps the overlay shown until a picture without the card is drawn:
            // hidden earlier, it would show the card again for a frame when next shown. The
            // first callback runs before the frame without it, the second after it.
            const id = message.id;
            requestAnimationFrame(() => {
              requestAnimationFrame(() => {
                bridge.send({ type: 'space_card_gone', id });
              });
            });
          }
          break;
        case 'layout':
          setOrigin({ x: message.x, y: message.y });
          break;
        case 'shell':
          setShell(message.shell);
          setIncognito(message.mode === 'incognito' || message.space === 'incognito');
          break;
        case 'omnibox_results':
        case 'downloads_rows':
        case 'tab_search_closed':
        case 'extensions_list':
        case 'extensions_site':
        case 'feedback_state':
        case 'feedback_attachments':
          // The input panel, the popups and the feedback form listen for
          // these themselves.
          break;
      }
    });
    // Ready only now that this listens: the client's first message comes
    // right after it and a render alone would not have subscribed yet.
    bridge.ready();
    return off;
  }, [bridge, refreshViewport, agent.actions]);

  // A menu closes when its Phi window is resized: the overlay page covers the
  // client area, so its own size is the window's. Only a real change counts
  // (an event of the same size is not one). The downloads popup's window is
  // its box: the client closes it.
  const menuId = modal?.type === 'open_menu' ? modal.id : 0;
  useEffect(() => {
    if (menuId === 0) return;
    let width = window.innerWidth;
    let height = window.innerHeight;
    const onResize = () => {
      if (window.innerWidth === width && window.innerHeight === height) return;
      width = window.innerWidth;
      height = window.innerHeight;
      setModal(null);
      bridge.send({ type: 'dismiss', id: menuId, reason: 'resize' });
    };
    window.addEventListener('resize', onResize);
    return () => {
      window.removeEventListener('resize', onResize);
    };
  }, [bridge, menuId]);

  const overMenu =
    over !== null && modal?.type === 'open_extensions_panel' && modal.id === over.over
      ? over
      : null;
  const first = notices[0];
  // The items with their own box: a press on the fog around them closes them.
  const boxed =
    modal !== null &&
    modal.type !== 'open_menu' &&
    modal.type !== 'open_dialog' &&
    modal.type !== 'open_feedback' &&
    modal.type !== 'open_editor'
      ? modal
      : null;
  const overviewId = overview?.id ?? 0;
  const closeOverview = useCallback(() => {
    bridge.send({ type: 'button', id: overviewId, button: 'close' });
  }, [bridge, overviewId]);
  return (
    <ForcedDark.Provider value={incognito}>
      <PageIconShell.Provider value={shell}>
        {overview ? (
          // Under the fog and every other item (protocol/README.md, "Overlay").
          <GroupOverview
            key={overview.id}
            overview={overview}
            origin={origin}
            covered={modal !== null}
            onSelect={(tab) => {
              bridge.send({ type: 'overview_card', id: overview.id, action: 'select', tab });
            }}
            onCloseTab={(tab) => {
              bridge.send({ type: 'overview_card', id: overview.id, action: 'close', tab });
            }}
            onClose={closeOverview}
            onNewTab={() => {
              bridge.send({ type: 'button', id: overview.id, button: 'new_tab' });
            }}
            onTitle={(action, text) => {
              bridge.send({ type: 'overview_title', id: overview.id, action, text });
            }}
            onColor={(value) => {
              bridge.send({ type: 'overview_color', id: overview.id, value });
            }}
            {...(boxed
              ? {
                  onOutsidePress: () => {
                    setModal(null);
                    bridge.send({ type: 'dismiss', id: boxed.id, reason: 'outside' });
                  },
                }
              : {})}
          />
        ) : null}
        {fog ? (
          <Fog
            key={fog.id}
            fog={fog}
            origin={origin}
            cursor={agent.cursor}
            effects={agent.effects}
            onEffectDone={agent.actions.effectDone}
            {...(boxed
              ? {
                  onOutsidePress: () => {
                    setModal(null);
                    bridge.send({ type: 'dismiss', id: boxed.id, reason: 'outside' });
                  },
                }
              : {})}
          />
        ) : null}
        {pill ? (
          <AgentPill
            key={pill.id}
            pill={pill}
            origin={origin}
            onButton={(button) => {
              bridge.send({ type: 'button', id: pill.id, button });
            }}
            onBox={(box) => {
              bridge.send({ type: 'pill_box', id: pill.id, ...box });
            }}
          />
        ) : null}
        {card ? (
          <HandoffCard
            key={card.id}
            card={card}
            origin={origin}
            onButton={(button) => {
              bridge.send({ type: 'button', id: card.id, button });
            }}
            onBox={(box) => {
              bridge.send({ type: 'pill_box', id: card.id, ...box });
            }}
          />
        ) : null}
        {first ? (
          <div
            className="notice-stack"
            style={{ left: first.x - origin.x, top: first.y - origin.y }}
          >
            {notices.map((notice) => (
              <Notice
                key={notice.id}
                notice={notice}
                onClose={(reason) => {
                  setNotices((all) => all.filter((n) => n.id !== notice.id));
                  bridge.send({ type: 'notice_closed', id: notice.id, reason });
                }}
              />
            ))}
          </div>
        ) : null}
        {toasts ? (
          <Toasts
            key={toasts.id}
            toasts={toasts}
            origin={origin}
            onRanOut={(download) => {
              bridge.send({ type: 'toast_closed', id: toasts.id, download, reason: 'timeout' });
            }}
            onDismiss={(download) => {
              bridge.send({ type: 'toast_closed', id: toasts.id, download, reason: 'dismiss' });
            }}
            onAction={(download, action) => {
              bridge.send({ type: 'download_action', id: toasts.id, download, action });
            }}
          />
        ) : null}
        {modal?.type === 'open_menu' ? (
          <Menu
            key={modal.id}
            menu={modal}
            origin={origin}
            viewport={viewport}
            onChoose={(item) => {
              // Copy Link: in this click, which is the user gesture the
              // clipboard needs; the answer goes whether or not it worked.
              copyToClipboard(findEntry(modal.items, item)?.copy ?? '');
              setModal(null);
              bridge.send({ type: 'choose', id: modal.id, item });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
          />
        ) : null}
        {modal?.type === 'open_input' ? (
          <InputPanel
            key={modal.id}
            panel={modal}
            origin={origin}
            bridge={bridge}
            onSubmit={(text, pick) => {
              setModal(null);
              bridge.send(
                pick
                  ? {
                      type: 'button',
                      id: modal.id,
                      button: 'submit',
                      text,
                      ...('line' in pick
                        ? { line: pick.line, ...(pick.switchTab ? { switch_tab: true } : {}) }
                        : { keyword: pick.keyword, ...(pick.site ? { site: true } : {}) }),
                    }
                  : { type: 'button', id: modal.id, button: 'submit', text },
              );
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
          />
        ) : null}
        {modal?.type === 'open_downloads_panel' ? (
          <Downloads
            key={modal.id}
            panel={modal}
            origin={origin}
            bridge={bridge}
            onAction={(download, action) => {
              bridge.send({ type: 'download_action', id: modal.id, download, action });
            }}
            onPage={() => {
              setModal(null);
              bridge.send({ type: 'button', id: modal.id, button: 'page' });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
          />
        ) : null}
        {modal?.type === 'open_extensions_panel' ? (
          <ExtensionsMenu
            key={modal.id}
            panel={modal}
            covered={overMenu !== null}
            origin={origin}
            bridge={bridge}
            onPin={(extension, pinned) => {
              bridge.send({ type: 'extension_pin', id: modal.id, extension, pinned });
            }}
            onManage={() => {
              setModal(null);
              bridge.send({ type: 'button', id: modal.id, button: 'manage' });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
            onSiteSettings={(x, y) => {
              // The client opens the menu in the popup's place.
              bridge.send({ type: 'site_settings', id: modal.id, x, y });
            }}
            onSiteCertificate={() => {
              // The client closes the popup, then the viewer opens.
              bridge.send({ type: 'site_certificate', id: modal.id });
            }}
            onSiteContentBlocking={() => {
              // The popup stays; the client sends the row's new state.
              bridge.send({ type: 'site_content_blocking', id: modal.id });
            }}
            onPress={(extension, x, y, left) => {
              // The client closes the popup when the press wants that.
              bridge.send({
                type: left ? 'extension_action' : 'extension_context',
                id: modal.id,
                extension,
                x,
                y,
              });
            }}
          />
        ) : null}
        {overMenu ? (
          // Over the popup, which stays (Mac ExtensionList.swift:664-667).
          // Not closed by a resize: the overlay grows to hold it, and the
          // client ends both when the Phi window changes size.
          <MenuOverPopup
            key={overMenu.id}
            menu={overMenu}
            origin={origin}
            viewport={viewport}
            onChoose={(item) => {
              setOver(null);
              bridge.send({ type: 'choose', id: overMenu.id, item });
            }}
            onDismiss={(reason, point) => {
              setOver(null);
              // The backdrop covers the popup too: a press away from the
              // popup's box is a press on the web page below, which ends the
              // popup with the menu ("page"); a press on the box ends the menu only ("outside").
              const box = document.querySelector('.extensions-menu')?.getBoundingClientRect();
              const away =
                reason === 'outside' &&
                point !== undefined &&
                box !== undefined &&
                (point.x < box.left ||
                  point.x > box.right ||
                  point.y < box.top ||
                  point.y > box.bottom);
              bridge.send({ type: 'dismiss', id: overMenu.id, reason: away ? 'page' : reason });
            }}
          />
        ) : null}
        {modal?.type === 'open_icon_picker_panel' ? (
          <IconPicker
            key={modal.id}
            picker={modal}
            origin={origin}
            onChoose={(icon) => {
              setModal(null);
              bridge.send({ type: 'choose', id: modal.id, item: icon });
            }}
            onReset={() => {
              setModal(null);
              bridge.send({ type: 'button', id: modal.id, button: 'reset' });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
          />
        ) : null}
        {modal?.type === 'open_theme_picker_panel' ? (
          <ThemePicker
            key={modal.id}
            picker={modal}
            origin={origin}
            onChoose={(theme) => {
              setModal(null);
              bridge.send({ type: 'choose', id: modal.id, item: theme });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
          />
        ) : null}
        {modal?.type === 'open_space_chooser' ? (
          <SpaceChooser
            key={modal.id}
            chooser={modal}
            onChoose={(item) => {
              setModal(null);
              bridge.send({ type: 'choose', id: modal.id, item });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
          />
        ) : null}
        {modal?.type === 'open_tab_search' ? (
          <TabSearch
            key={modal.id}
            search={modal}
            bridge={bridge}
            viewport={viewport}
            onRun={(item) => {
              // The client closes it when the row's action worked (Mac :243-251).
              bridge.send({ type: 'choose', id: modal.id, item });
            }}
            onCloseRow={(item) => {
              // The client closes the tab and answers; the panel stays.
              bridge.send({ type: 'tab_search_close', id: modal.id, item });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
            onBox={(box) => {
              // Its input region, reported as the pill's and the card's are.
              bridge.send({ type: 'pill_box', id: modal.id, ...box });
            }}
          />
        ) : null}
        {modal?.type === 'open_feedback' ? (
          <FeedbackForm
            key={modal.id}
            form={modal}
            bridge={bridge}
            onMessage={(action, text, url, extra) => {
              bridge.send({ type: 'feedback', id: modal.id, action, text, url, ...extra });
            }}
            onDismiss={() => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason: 'escape' });
            }}
          />
        ) : null}
        {modal?.type === 'open_editor' ? (
          <Editor
            key={modal.id}
            editor={modal}
            onSave={(panes, folder, newFolder) => {
              setModal(null);
              bridge.send(
                folder === undefined
                  ? { type: 'button', id: modal.id, button: 'save', panes }
                  : newFolder === undefined
                    ? { type: 'button', id: modal.id, button: 'save', panes, folder }
                    : {
                        type: 'button',
                        id: modal.id,
                        button: 'save',
                        panes,
                        folder,
                        new_folder: newFolder,
                      },
              );
            }}
            onDismiss={() => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason: 'escape' });
            }}
          />
        ) : null}
        {modal?.type === 'open_dialog' ? (
          <Dialog
            key={modal.id}
            dialog={modal}
            onButton={(button, text, checked) => {
              setModal(null);
              bridge.send({
                type: 'button',
                id: modal.id,
                button,
                ...(text === undefined ? {} : { text }),
                ...(checked === undefined ? {} : { checked }),
              });
            }}
            onDismiss={(reason) => {
              setModal(null);
              bridge.send({ type: 'dismiss', id: modal.id, reason });
            }}
          />
        ) : null}
        {/* Above the toasts and the notices, as Mac's floating panel is. */}
        {spaceCard ? <SpaceCard key={spaceCard.id} card={spaceCard} origin={origin} /> : null}
      </PageIconShell.Provider>
    </ForcedDark.Provider>
  );
}
