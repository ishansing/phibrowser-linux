// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { CaptionButtonName, ClientStore, FrameState } from '../bridge';
import { t } from './i18n';
import { CloseIcon, MaximizeIcon, MinimizeIcon, RestoreIcon } from './icons';

interface WindowButtonProps {
  readonly client: ClientStore;
  readonly name: CaptionButtonName;
  readonly maximized: boolean;
}

function WindowButton({ client, name, maximized }: WindowButtonProps) {
  // A maximized window shows Restore where the layout names maximize.
  const restore = name === 'maximize' && maximized;
  const label = t(
    name === 'close'
      ? 'linux.app.windowButtons.close'
      : name === 'minimize'
        ? 'linux.app.windowButtons.minimize'
        : restore
          ? 'linux.app.windowButtons.restore'
          : 'linux.app.windowButtons.maximize',
  );
  const type =
    name === 'close'
      ? 'window_close'
      : name === 'minimize'
        ? 'window_minimize'
        : restore
          ? 'window_restore'
          : 'window_maximize';
  return (
    <button
      type="button"
      className="window-button"
      aria-label={label}
      onClick={() => {
        client.send({ type });
      }}
    >
      {name === 'close' ? (
        <CloseIcon />
      ) : name === 'minimize' ? (
        <MinimizeIcon />
      ) : restore ? (
        <RestoreIcon />
      ) : (
        <MaximizeIcon />
      )}
    </button>
  );
}

interface WindowButtonsProps {
  readonly client: ClientStore;
  readonly frame: FrameState;
  readonly side: 'leading' | 'trailing';
}

/**
 * The window buttons of one side of the desktop's layout, in its order.
 * They are drawn by the page because the window has no system title
 * bar; a fullscreen window has none.
 */
export function WindowButtons({ client, frame, side }: WindowButtonsProps) {
  const names = frame[side];
  if (frame.system || frame.fullscreen || names.length === 0) return null;
  return (
    <div className="window-buttons" data-side={side} data-active={frame.active ? 'true' : 'false'}>
      {names.map((name) => (
        <WindowButton key={name} client={client} name={name} maximized={frame.maximized} />
      ))}
    </div>
  );
}
