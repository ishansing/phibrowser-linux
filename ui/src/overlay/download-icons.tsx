// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The downloads popup's line icons (a small set of Phi's own, drawn
// here, by file category; the buttons approximate Mac's symbols). Drawn with
// JSX, no asset files.

import type { DownloadButtonId, FileCategory } from './downloads';

function Svg({
  size,
  view = 16,
  children,
}: {
  readonly size: number;
  readonly view?: number;
  readonly children: React.ReactNode;
}) {
  return (
    <svg
      width={size}
      height={size}
      viewBox={`0 0 ${String(view)} ${String(view)}`}
      fill="none"
      stroke="currentColor"
      strokeWidth="1.5"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
    >
      {children}
    </svg>
  );
}

/** What each category draws inside the page outline. */
const CATEGORY_MARK: Record<FileCategory, React.ReactNode> = {
  document: <path d="M10 15h10M10 19h10M10 23h6" />,
  image: (
    <>
      <circle cx="12" cy="15" r="1.6" />
      <path d="M9 24l5-5 3 3 3-4 3 6z" />
    </>
  ),
  archive: <path d="M15 9v2M15 13v2M15 17v2M13.5 21h3v3h-3z" />,
  video: (
    <>
      <rect x="9.5" y="15" width="11" height="8" rx="1.5" />
      <path d="M14 17.5v3l2.5-1.5z" />
    </>
  ),
  audio: (
    <>
      <path d="M13 23V15l7-1.5v8" />
      <circle cx="11.5" cy="23" r="1.5" />
      <circle cx="18.5" cy="21.5" r="1.5" />
    </>
  ),
  other: null,
};

/** A page with a folded corner and the category's mark (30 x 30, Mac's iconSize). */
export function FileIcon({ category }: { readonly category: FileCategory }) {
  return (
    <span className="download-file-icon" data-category={category}>
      <Svg size={30} view={30}>
        <path d="M8 4h10l6 6v16a1 1 0 0 1-1 1H8a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1z" />
        <path d="M18 4v6h6" />
        {CATEGORY_MARK[category]}
      </Svg>
    </span>
  );
}

const BUTTON_MARK: Record<DownloadButtonId | 'copied', React.ReactNode> = {
  copy: (
    <>
      <path d="M7 9.5l-1.6 1.6a2.3 2.3 0 0 1-3.2-3.2L4.6 5.5a2.3 2.3 0 0 1 3.2 0" />
      <path d="M9 6.5l1.6-1.6a2.3 2.3 0 0 1 3.2 3.2l-2.4 2.4a2.3 2.3 0 0 1-3.2 0" />
    </>
  ),
  copied: <path d="M3.5 8.5l3 3 6-7" />,
  pause: <path d="M6 4v8M10 4v8" />,
  resume: <path d="M5.5 3.5v9l7-4.5z" />,
  cancel: <path d="M4.5 4.5l7 7M11.5 4.5l-7 7" />,
  discard: <path d="M4.5 4.5l7 7M11.5 4.5l-7 7" />,
  remove: <path d="M4.5 4.5l7 7M11.5 4.5l-7 7" />,
  show: <path d="M2 4.5h4l1.5 1.5H14v6.5H2z" />,
  retry: <path d="M12.5 8a4.5 4.5 0 1 1-1.3-3.2M12.5 3v2.5H10" />,
  keep: <path d="M3.5 8.5l3 3 6-7" />,
};

export function ButtonIcon({ id }: { readonly id: DownloadButtonId | 'copied' }) {
  return <Svg size={12}>{BUTTON_MARK[id]}</Svg>;
}

/** Mac's empty state: arrow.down.circle (DownloadsListView.swift:36). */
export function EmptyIcon() {
  return (
    <Svg size={32}>
      <circle cx="8" cy="8" r="6.5" strokeWidth="1" />
      <path d="M8 4.5v6.5M5.3 8.5L8 11.2l2.7-2.7" strokeWidth="1" />
    </Svg>
  );
}

/** The footer's chevron.right. */
export function ChevronRightIcon() {
  return (
    <Svg size={10}>
      <path d="M6 3.5L10.5 8 6 12.5" />
    </Svg>
  );
}

/** exclamationmark.triangle / xmark.shield (DownloadItemRow.swift:212-213). */
export function SafetyIcon({ blocked }: { readonly blocked: boolean }) {
  return blocked ? (
    <Svg size={9}>
      <path d="M8 1.5l5.5 2v4c0 3.3-2.4 5.8-5.5 7-3.1-1.2-5.5-3.7-5.5-7v-4z" />
      <path d="M6 6l4 4M10 6l-4 4" />
    </Svg>
  ) : (
    <Svg size={9}>
      <path d="M8 2l6.5 11.5h-13z" />
      <path d="M8 6.5v3M8 11.5v.2" />
    </Svg>
  );
}
