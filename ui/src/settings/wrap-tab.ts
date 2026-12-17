// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/** Whether Tab can stop on this control: of a radio group, the ticked button. */
function isStop(control: HTMLInputElement | HTMLButtonElement | HTMLTextAreaElement): boolean {
  if (control.disabled) return false;
  if (!(control instanceof HTMLInputElement) || control.type !== 'radio') return true;
  return control.checked;
}

/**
 * Keeps Tab and Shift+Tab inside a modal dialog: they wrap at its two ends,
 * and between those the browser moves the keyboard as it does.
 */
export function wrapTab(event: KeyboardEvent, dialog: HTMLElement | null): void {
  if (event.key !== 'Tab' || event.ctrlKey || event.altKey || event.metaKey) return;
  const stops = [
    ...(dialog?.querySelectorAll<HTMLInputElement | HTMLButtonElement | HTMLTextAreaElement>(
      'input, textarea, button',
    ) ?? []),
  ].filter(isStop);
  const first = stops[0];
  const last = stops.at(-1);
  if (!first || !last) return;
  const active = document.activeElement;
  // From anything but a stop (the dialog itself, nothing of it, a button just
  // disabled) the next is an end.
  const onStop = stops.some((stop) => stop === active);
  if (onStop && active !== (event.shiftKey ? first : last)) return;
  event.preventDefault();
  (event.shiftKey ? last : first).focus();
}
