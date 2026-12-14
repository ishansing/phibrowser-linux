// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, useRef, type KeyboardEvent, type ReactNode } from 'react';

/**
 * A sheet over the History page, as Mac's sheets over the window
 * (NativeHistoryView.swift:114-120): the first control takes the keyboard,
 * which stays inside while it is open; Escape is the cancel button and
 * Return alone the default one (`.cancelAction`, `.defaultAction`); the
 * page's own keys do not run. While `canSubmit` is false, Return does
 * nothing, as a disabled default button.
 */
export function Sheet({
  labelledBy,
  canSubmit = true,
  onSubmit,
  onCancel,
  children,
}: {
  readonly labelledBy: string;
  readonly canSubmit?: boolean;
  readonly onSubmit: () => void;
  readonly onCancel: () => void;
  readonly children: ReactNode;
}) {
  const box = useRef<HTMLFormElement>(null);

  useEffect(() => {
    box.current?.querySelector<HTMLElement>('select, input, button')?.focus();
  }, []);

  const onKeyDown = (event: KeyboardEvent) => {
    // The page's own keys (its Escape order, Ctrl+A, Ctrl+F) do not run.
    event.stopPropagation();
    if (event.nativeEvent.isComposing) return;
    if (event.key === 'Escape') {
      onCancel();
    } else if (event.key === 'Enter') {
      // The default button takes Return alone, and the repeat of the Return
      // that opened the sheet does nothing.
      const modified = event.ctrlKey || event.altKey || event.metaKey || event.shiftKey;
      if (!modified && !event.repeat && canSubmit) onSubmit();
    } else if (event.key === 'Tab') {
      const stops = [
        ...(box.current?.querySelectorAll<HTMLElement>('select, input, button') ?? []),
      ].filter((stop) => !(stop as HTMLButtonElement).disabled);
      const index = stops.findIndex((stop) => stop === document.activeElement);
      const next = index < 0 ? 0 : index + (event.shiftKey ? -1 : 1);
      stops[(next + stops.length) % stops.length]?.focus();
    } else if (!(event.ctrlKey && (event.key === 'a' || event.key === 'f'))) {
      return;
    }
    event.preventDefault();
  };

  return (
    // The backdrop only keeps a press from taking the keyboard out.
    // eslint-disable-next-line jsx-a11y/no-static-element-interactions
    <div
      className="sheet-backdrop"
      onMouseDown={(event) => {
        if (event.target === event.currentTarget) event.preventDefault();
      }}
    >
      {/* eslint-disable-next-line jsx-a11y/no-noninteractive-element-interactions */}
      <form
        ref={box}
        className="sheet"
        role="dialog"
        aria-modal="true"
        aria-labelledby={labelledBy}
        tabIndex={-1}
        onKeyDown={onKeyDown}
        onSubmit={(event) => {
          event.preventDefault();
          if (canSubmit) onSubmit();
        }}
      >
        {children}
      </form>
    </div>
  );
}
