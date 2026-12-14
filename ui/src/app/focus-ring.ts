// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect, type RefObject } from 'react';

/** What Tab visits: a native control or anything with a tabindex, unless disabled or taken out of the order. */
const TABBABLE = ':is(button, input, [tabindex]):not([disabled]):not([tabindex="-1"])';

/**
 * While `active`, Tab and Shift+Tab move only among the tabbable controls of
 * `roots`, in the order of the roots, wrapping at the ends; a Tab that starts
 * outside them (a click left the focus on a navigation button) enters at the
 * first or last one. The create-Space form uses it so that the keyboard stays
 * in the Space strip and the form while the form covers the rest.
 */
export function useFocusRing(
  active: boolean,
  roots: readonly RefObject<HTMLElement | null>[],
): void {
  useEffect(() => {
    if (!active) return;
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key !== 'Tab' || event.ctrlKey || event.altKey || event.metaKey) return;
      const controls = roots.flatMap((root) =>
        Array.from(root.current?.querySelectorAll<HTMLElement>(TABBABLE) ?? []),
      );
      const first = controls[0];
      const last = controls.at(-1);
      if (!first || !last) return;
      const at = controls.indexOf(document.activeElement as HTMLElement);
      const target =
        at === -1
          ? event.shiftKey
            ? last
            : first
          : event.shiftKey
            ? at === 0
              ? last
              : null
            : at === controls.length - 1
              ? first
              : null;
      if (!target) return; // Inside the ring: the browser moves the focus.
      event.preventDefault();
      target.focus();
    };
    document.addEventListener('keydown', onKeyDown, true);
    return () => {
      document.removeEventListener('keydown', onKeyDown, true);
    };
  }, [active, roots]);
}
