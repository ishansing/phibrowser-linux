// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import {
  parseExtensionItems,
  type ExtensionItem,
  type OpenExtensionsPanelMessage,
  type OverlayBridge,
} from '../bridge';
import { badgeColour } from '../shared/extension-colour';
import { ChevronRightIcon } from './download-icons';
import {
  CheckmarkIcon,
  CrossCircleIcon,
  ExtensionPinIcon,
  GearIcon,
  LockIcon,
  SealIcon,
  ShieldIcon,
  MissingExtensionIcon,
} from './extension-icons';
import { t } from './i18n';
import { certificateText, siteStatusText } from './site-text';
import './extensions-menu.css';

/** One cell (Mac ExtensionList.swift:342-418): the extension and its pin toggle. */
function Cell({
  item,
  origin,
  onPin,
  onPress,
}: {
  readonly item: ExtensionItem;
  readonly origin: { readonly x: number; readonly y: number };
  readonly onPin: (extension: string, pinned: boolean) => void;
  readonly onPress: (extension: string, x: number, y: number, left: boolean) => void;
}) {
  // The pointer in the client area: this page's point and its origin there.
  const at = (event: React.MouseEvent) => ({
    x: Math.max(0, Math.round(event.clientX + origin.x)),
    y: Math.max(0, Math.round(event.clientY + origin.y)),
  });
  const pinLabel = item.pinned
    ? t('extensions.popover.unpinButtonTooltip')
    : t('extensions.popover.pinButtonTooltip');
  return (
    <div className="extension-cell" role="listitem">
      {/* A click runs the action, a right press opens its menu, both at the
          client's word (Mac ExtensionList.swift:240-277). */}
      <button
        type="button"
        className="extension-cell-face"
        aria-label={item.name}
        title={item.name}
        data-grayscale={item.grayscale}
        onClick={(event) => {
          const point = at(event);
          onPress(item.id, point.x, point.y, true);
        }}
        onContextMenu={(event) => {
          event.preventDefault();
          const point = at(event);
          onPress(item.id, point.x, point.y, false);
        }}
      >
        <span className="extension-cell-icon">
          {item.icon === '' ? (
            <MissingExtensionIcon />
          ) : (
            <img className="extension-cell-image" src={item.icon} alt="" />
          )}
          {item.badge_text !== '' && (
            <span
              className="extension-cell-badge"
              style={{
                backgroundColor: badgeColour(item.badge_background),
                color: badgeColour(item.badge_text_color),
              }}
            >
              {item.badge_text}
            </span>
          )}
        </span>
      </button>
      <button
        type="button"
        className="extension-pin"
        aria-label={pinLabel}
        title={pinLabel}
        data-pinned={item.pinned}
        onClick={() => {
          onPin(item.id, !item.pinned);
        }}
      >
        <ExtensionPinIcon />
      </button>
    </div>
  );
}

interface ExtensionsMenuProps {
  readonly panel: OpenExtensionsPanelMessage;
  /** Where this page's top left is in the client area. */
  readonly origin: { readonly x: number; readonly y: number };
  readonly bridge: OverlayBridge;
  readonly onPin: (extension: string, pinned: boolean) => void;
  readonly onManage: () => void;
  readonly onDismiss: (reason: 'escape') => void;
  /** A cell's click (`left`) or right press, the pointer in the client area. */
  readonly onPress: (extension: string, x: number, y: number, left: boolean) => void;
  /** The Settings row of the Website section; where its menu opens, in the client area. */
  readonly onSiteSettings: (x: number, y: number) => void;
  /** The certificate row of the Website section. */
  readonly onSiteCertificate: () => void;
  /** The content blocking row of the Website section. */
  readonly onSiteContentBlocking: () => void;
  /**
   * The Settings row's menu lies over the popup: Escape is the
   * menu's; when it ends the keyboard comes back here (Mac's popover stays
   * the key window under its NSMenu).
   */
  readonly covered?: boolean;
}

/**
 * The extensions popup (Mac ExtensionList.swift:85-170):
 * every extension of the current Space's profile in four columns with a pin
 * toggle each, and Manage Extensions. As the downloads popup, the client
 * places it and shows the overlay in its box only. A pin toggle changes
 * nothing here: the new list comes from the client when the framework reports
 * the change. The "Website" section (Mac ExtensionList.swift:136-165) is
 * the page's connection state, the certificate row when the page has a
 * certificate (Mac :146-158; the client opens the viewer), "Content blocking
 * on this site" when the client names it (Mac :160-164; the client flips it
 * and sends the new state) and a Settings row, whose menu the client opens.
 */
export function ExtensionsMenu({
  panel,
  origin,
  bridge,
  onPin,
  onManage,
  onDismiss,
  onPress,
  onSiteSettings,
  onSiteCertificate,
  onSiteContentBlocking,
  covered = false,
}: ExtensionsMenuProps) {
  const [items, setItems] = useState(() => parseExtensionItems(panel.json));
  const [site, setSite] = useState(panel.site);
  const [certificate, setCertificate] = useState(panel.certificate);
  const [contentBlocking, setContentBlocking] = useState(panel.contentBlocking);
  const certificateLabel = certificateText(certificate);
  const box = useRef<HTMLDivElement>(null);

  useEffect(
    () =>
      bridge.subscribe((message) => {
        if (message.type === 'extensions_list' && message.id === panel.id) {
          setItems(parseExtensionItems(message.json));
        }
        if (message.type === 'extensions_site' && message.id === panel.id) {
          setSite(message.site);
          setCertificate(message.certificate);
          setContentBlocking(message.contentBlocking);
        }
      }),
    [bridge, panel.id],
  );

  // The keyboard, once, before the first paint.
  useLayoutEffect(() => {
    box.current?.focus();
  }, []);

  // The keyboard back from the menu over the popup.
  const wasCovered = useRef(covered);
  useEffect(() => {
    if (wasCovered.current && !covered) box.current?.focus();
    wasCovered.current = covered;
  }, [covered]);

  useEffect(() => {
    if (covered) return;
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key === 'Escape') {
        event.preventDefault();
        onDismiss('escape');
      }
    };
    document.addEventListener('keydown', onKeyDown);
    return () => {
      document.removeEventListener('keydown', onKeyDown);
    };
  }, [onDismiss, covered]);

  return (
    // Only Chromium's own context menu is kept away.
    // eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions
    <div
      ref={box}
      role="dialog"
      aria-modal="true"
      aria-label={t('extensions.popover.browserExtensionsSectionTitle')}
      tabIndex={-1}
      className="extensions-menu"
      data-covered={covered}
      data-client-x={panel.x}
      data-client-y={panel.y}
      style={{
        left: panel.x - origin.x,
        top: panel.y - origin.y,
        maxHeight: panel.maxHeight,
      }}
      onContextMenu={(event) => {
        event.preventDefault();
      }}
    >
      <div className="extensions-title">
        {t('extensions.popover.browserExtensionsSectionTitle')}
      </div>
      {items.length === 0 ? (
        <div className="extensions-empty">{t('extensions.popover.emptyMessage')}</div>
      ) : (
        <div className="extensions-grid" role="list">
          {items.map((item) => (
            <Cell key={item.id} item={item} origin={origin} onPin={onPin} onPress={onPress} />
          ))}
        </div>
      )}
      <div className="extensions-settings">
        <div className="extensions-title">{t('extensions.popover.settingsSectionTitle')}</div>
        <button type="button" className="extensions-manage" onClick={onManage}>
          <span>{t('extensions.list.manageExtensionsButton')}</span>
          <ChevronRightIcon />
        </button>
      </div>
      {siteStatusText(site) !== '' && (
        <div className="extensions-site">
          <div className="extensions-title">{t('extensions.popover.siteSecuritySectionTitle')}</div>
          <div className="extensions-site-status" data-secure={site === 'secure'}>
            <span className="extensions-site-icon">
              {site === 'secure' ? <LockIcon /> : <CrossCircleIcon />}
            </span>
            <span>{siteStatusText(site)}</span>
          </div>
          {certificateLabel !== '' && (
            <button
              type="button"
              className="extensions-site-certificate"
              data-valid={certificate === 'valid'}
              title={t('extensions.popover.showCertificateTooltip')}
              onClick={onSiteCertificate}
            >
              <span className="extensions-site-icon">
                <SealIcon />
              </span>
              <span className="extensions-site-label">{certificateLabel}</span>
              <ChevronRightIcon />
            </button>
          )}
          {contentBlocking !== '' && (
            <button
              type="button"
              className="extensions-site-blocking"
              aria-pressed={contentBlocking === 'on'}
              onClick={onSiteContentBlocking}
            >
              <span className="extensions-site-icon">
                <ShieldIcon />
              </span>
              <span className="extensions-site-label">
                {t('browser.addressBarMenu.contentBlocking.toggle')}
              </span>
              {contentBlocking === 'on' && <CheckmarkIcon />}
            </button>
          )}
          <button
            type="button"
            className="extensions-site-settings"
            onClick={(event) => {
              // Mac's menu opens 4 right of the row's right edge, 2 below its
              // top (ExtensionList.swift:632-635), here in the client area.
              const box = event.currentTarget.getBoundingClientRect();
              onSiteSettings(
                Math.round(box.right + 4 + origin.x),
                Math.round(box.top + 2 + origin.y),
              );
            }}
          >
            <span className="extensions-site-icon">
              <GearIcon />
            </span>
            <span className="extensions-site-label">
              {t('extensions.popover.siteSettingsTitle')}
            </span>
            <ChevronRightIcon />
          </button>
        </div>
      )}
    </div>
  );
}
