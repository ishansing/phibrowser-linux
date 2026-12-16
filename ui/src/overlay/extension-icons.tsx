// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * Mac's pin (Resources/Assets.xcassets/side-tab/sidebar-pin.imageset,
 * majesticons_pin-line.pdf): the PDF's own two paths on its 10 square.
 */
export function ExtensionPinIcon() {
  return (
    <svg width="10" height="10" viewBox="0 0 10 10" aria-hidden="true" focusable="false">
      <path
        fill="currentColor"
        d="M1 9L3.61 6.39ZM3.61 6.39L5.68 8.45C5.74 8.51 5.82 8.56 5.9 8.58C5.98 8.61 6.07 8.61 6.15 8.6C6.23 8.58 6.31 8.55 6.38 8.49C6.44 8.44 6.5 8.37 6.53 8.29L7.71 5.54C7.74 5.48 7.78 5.42 7.82 5.37C7.87 5.32 7.93 5.29 8 5.26L9.67 4.59C9.75 4.56 9.82 4.51 9.88 4.44C9.93 4.37 9.97 4.3 9.99 4.21C10.01 4.13 10 4.04 9.98 3.96C9.95 3.87 9.91 3.8 9.85 3.74L6.26 0.15C6.2 0.09 6.13 0.05 6.04 0.02C5.96 -0 5.87 -0.01 5.79 0.01C5.7 0.03 5.63 0.07 5.56 0.12C5.49 0.18 5.44 0.25 5.41 0.33L4.74 2C4.71 2.07 4.68 2.13 4.63 2.18C4.58 2.22 4.52 2.26 4.46 2.29L1.71 3.47C1.63 3.5 1.56 3.56 1.51 3.62C1.45 3.69 1.42 3.77 1.4 3.85C1.39 3.93 1.39 4.02 1.42 4.1C1.44 4.18 1.49 4.26 1.55 4.32L3.61 6.39Z"
      />
      <path
        fill="currentColor"
        d="M1.14 7.8C0.84 8.1 0.84 8.57 1.14 8.86C1.43 9.16 1.91 9.16 2.2 8.86L1.67 8.33L1.14 7.8ZM4.28 6.78C4.57 6.49 4.57 6.01 4.28 5.72C3.99 5.43 3.51 5.43 3.22 5.72L3.75 6.25L4.28 6.78ZM1.67 8.33L2.2 8.86L4.28 6.78L3.75 6.25L3.22 5.72L1.14 7.8L1.67 8.33Z"
      />
    </svg>
  );
}

/** The puzzle piece for an extension without an icon (ExtensionList.swift:372-377). */
export function MissingExtensionIcon() {
  return (
    <svg
      className="extension-cell-image"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.5"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M3 5.5h3V4a1.5 1.5 0 0 1 3 0v1.5h3v3h-1.5a1.5 1.5 0 0 0 0 3H12V13H3V11.5h1.5a1.5 1.5 0 0 0 0-3H3z" />
    </svg>
  );
}

/** lock.fill, the status row's secure look (ExtensionList.swift:540-543). Phi's own drawing. */
export function LockIcon() {
  return (
    <svg
      data-icon="lock"
      width="11"
      height="11"
      viewBox="0 0 16 16"
      fill="currentColor"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M4.5 7V5.2a3.5 3.5 0 0 1 7 0V7H12.5A1.5 1.5 0 0 1 14 8.5v5a1.5 1.5 0 0 1-1.5 1.5h-9A1.5 1.5 0 0 1 2 13.5v-5A1.5 1.5 0 0 1 3.5 7zM6 7h4V5.2a2 2 0 0 0-4 0z" />
    </svg>
  );
}

/**
 * checkmark.seal.fill, the certificate row's icon (ExtensionList.swift:482):
 * a scalloped seal with the check cut out (fill-rule evenodd).
 */
export function SealIcon() {
  return (
    <svg
      data-icon="seal"
      width="11"
      height="11"
      viewBox="0 0 16 16"
      fill="currentColor"
      fillRule="evenodd"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M8 .5l1.63 1.41 2.12-.41.7 2.05 2.05.7-.41 2.12L15.5 8l-1.41 1.63.41 2.12-2.05.7-.7 2.05-2.12-.41L8 15.5l-1.63-1.41-2.12.41-.7-2.05-2.05-.7.41-2.12L.5 8l1.41-1.63-.41-2.12 2.05-.7.7-2.05 2.12.41zM4.6 8.2l1-1 1.5 1.5 3.3-3.3 1 1-4.3 4.3z" />
    </svg>
  );
}

/** xmark.circle.fill, the status row's other looks (ExtensionList.swift:540-543). */
export function CrossCircleIcon() {
  return (
    <svg
      data-icon="cross"
      width="11"
      height="11"
      viewBox="0 0 16 16"
      aria-hidden="true"
      focusable="false"
    >
      <circle cx="8" cy="8" r="7" fill="currentColor" />
      <path
        d="M5.4 5.4l5.2 5.2M10.6 5.4l-5.2 5.2"
        fill="none"
        stroke="var(--menu-bg-solid)"
        strokeWidth="1.6"
        strokeLinecap="round"
      />
    </svg>
  );
}

/** gearshape, the Settings row's icon (ExtensionList.swift:564-566). */
export function GearIcon() {
  return (
    <svg
      data-icon="gear"
      width="11"
      height="11"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.5"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <circle cx="8" cy="8" r="2.2" />
      <path d="M8 1.5l1.2 1.7 2-.5.7 2 2 .7-.5 2 1.6 1.2-1.6 1.2.5 2-2 .7-.7 2-2-.5L8 14.5l-1.2-1.7-2 .5-.7-2-2-.7.5-2L1.5 8l1.6-1.2-.5-2 2-.7.7-2 2 .5z" />
    </svg>
  );
}

/**
 * shield.lefthalf.filled, the content blocking row's icon
 * (ExtensionList.swift:599-602): a shield's outline with its left half filled.
 * Phi's own drawing.
 */
export function ShieldIcon() {
  return (
    <svg
      data-icon="shield"
      width="11"
      height="11"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.5"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M8 1.5l5.5 2v4c0 3.4-2.2 5.8-5.5 7-3.3-1.2-5.5-3.6-5.5-7v-4z" />
      <path d="M8 1.5v13c-3.3-1.2-5.5-3.6-5.5-7v-4z" fill="currentColor" />
    </svg>
  );
}

/** checkmark, the content blocking row's tick (ExtensionList.swift:610-613). Phi's own drawing. */
export function CheckmarkIcon() {
  return (
    <svg
      data-icon="checkmark"
      width="11"
      height="11"
      viewBox="0 0 16 16"
      fill="none"
      stroke="currentColor"
      strokeWidth="2"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      <path d="M3 8.5l3.5 3.5L13 4.5" />
    </svg>
  );
}
