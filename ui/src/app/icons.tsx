// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Small stroke icons, drawn with JSX (no asset files, no HTML strings). They
// are approximations of Mac's SF Symbols, not copies.

interface IconProps {
  readonly size: number;
  readonly className?: string;
  readonly children: React.ReactNode;
}

function Icon({ size, className, children }: IconProps) {
  return (
    <svg
      className={className}
      width={size}
      height={size}
      viewBox="0 0 16 16"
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

export function CloseIcon() {
  return (
    <Icon size={11}>
      <path d="M3 3l10 10M13 3L3 13" />
    </Icon>
  );
}

/**
 * The Peek's Close button (Mac's system symbol xmark at 13 pt semibold,
 * PeekPanelController.swift:1062-1070, :1125-1138; drawn here, no Apple
 * asset).
 */
export function PeekCloseIcon() {
  return (
    <Icon size={16}>
      <path d="M3.5 3.5l9 9M12.5 3.5l-9 9" />
    </Icon>
  );
}

/**
 * The Peek's Open as Tab button: two arrows out to the top left and the
 * bottom right corners (Mac's system symbol arrow.up.left.and.arrow.down.right
 * at 13 pt semibold, PeekPanelController.swift:1071-1088; drawn here, no
 * Apple asset).
 */
export function OpenAsTabIcon() {
  return (
    <Icon size={16}>
      <path d="M7 7L3 3M3 7V3h4M9 9l4 4M13 9v4H9" />
    </Icon>
  );
}

/**
 * The Peek's Open as Split View button: a rounded rectangle split down the
 * middle (Mac's system symbol rectangle.split.2x1 at 13 pt semibold,
 * PeekPanelController.swift:1089-1097; drawn here, no Apple asset).
 */
export function OpenAsSplitIcon() {
  return (
    <Icon size={16}>
      <rect x="2" y="3" width="12" height="10" rx="2" />
      <path d="M8 3v10" />
    </Icon>
  );
}

/**
 * A split pane's close button while Alt is held: an arrow out of the pane
 * towards the window edge the sidebar sits on, the left (Mac's system symbol
 * arrow.down.left, SidebarCellViews.swift:1197-1200; drawn here, no Apple
 * asset).
 */
export function RemoveFromSplitIcon() {
  return (
    <Icon size={11}>
      <path d="M13 3L4 12M4 6v6h6" />
    </Icon>
  );
}

/**
 * The profile button's placeholder: a person cut out of a filled circle
 * (Mac's system symbol person.crop.circle.fill, ProfileButton.swift:84; drawn here, no Apple asset).
 */
export function ProfileIcon() {
  return (
    <svg width={24} height={24} viewBox="0 0 24 24" aria-hidden="true" focusable="false">
      <path
        fill="currentColor"
        fillRule="evenodd"
        d={
          'M12 0a12 12 0 1 1 0 24a12 12 0 1 1 0-24z' +
          'M12 5a4 4 0 1 1 0 8a4 4 0 1 1 0-8z' +
          'M12 14.5c3.6 0 6.5 1.9 7.5 4.6c-1.8 1.9-4.5 3.1-7.5 3.1s-5.7-1.2-7.5-3.1c1-2.7 3.9-4.6 7.5-4.6z'
        }
      />
    </svg>
  );
}

/** A rounded rectangle as path data: its corner (x, y), size and corner radius. */
function roundedRect(x: number, y: number, w: number, h: number, r: number): string {
  const a = `a${String(r)} ${String(r)} 0 0 1`;
  return (
    `M${String(x + r)} ${String(y)}h${String(w - 2 * r)}${a} ${String(r)} ${String(r)}` +
    `v${String(h - 2 * r)}${a} -${String(r)} ${String(r)}` +
    `h-${String(w - 2 * r)}${a} -${String(r)} -${String(r)}` +
    `v-${String(h - 2 * r)}${a} ${String(r)} -${String(r)}z`
  );
}

/**
 * The profile label's glyph on the Space hover card: Mac's settingProfileIcon (Mac's repository,
 * Resources/Assets.xcassets/Settings/setting-profile-icon.imageset, a 32-point vector PDF rendered
 * as a template, so it takes the label's colour): an ID card, an 18 x 15 outline, a head and
 * three bars. Redrawn from the PDF's outlines (its 1.5-point strokes are filled shapes there).
 * SpacesStripView.swift:2764 draws it in a 16-point box; the scale and the offset are in
 * shell.css (.space-card-glyph).
 */
const PROFILE_CARD_GLYPH = [
  roundedRect(7, 8, 18, 15, 2), // the card's outline, 1.5 thick inside:
  roundedRect(8.5, 9.5, 15, 12, 0.5), // its hole
  roundedRect(11, 11.5, 5, 5, 2), // the head's outline:
  roundedRect(12.5, 13, 2, 2, 0.5), // its hole
  roundedRect(11, 18, 10, 2, 1), // the long bar
  roundedRect(17, 14.5, 4, 2, 1), // the two short bars
  roundedRect(17, 11.5, 4, 2, 1),
].join('');

export function ProfileCardGlyph() {
  return (
    <svg
      className="space-card-glyph"
      width={16}
      height={16}
      viewBox="0 0 32 32"
      aria-hidden="true"
      focusable="false"
    >
      <path fill="currentColor" fillRule="evenodd" d={PROFILE_CARD_GLYPH} />
    </svg>
  );
}

/**
 * The footer's feedback button: a bug outline, Linux's own drawing (Mac's
 * is an asset of its own, SidebarBottomBar.swift:405).
 */
export function BugIcon() {
  return (
    <Icon size={16}>
      <path d="M5.5 6.5a2.5 2.5 0 0 1 5 0v3.5a2.5 2.5 0 0 1-5 0z" />
      <path d="M6.5 4.5l-1-1.5M9.5 4.5l1-1.5" />
      <path d="M5.5 8h-3M10.5 8h3M5.5 6l-2-1.5M10.5 6l2-1.5M5.5 10.5l-2 1.5M10.5 10.5l2 1.5" />
    </Icon>
  );
}

export function PlusIcon() {
  return (
    <Icon size={16}>
      <path d="M8 3v10M3 8h10" />
    </Icon>
  );
}

export function SpeakerIcon({ muted }: { readonly muted: boolean }) {
  return (
    <Icon size={14}>
      <path d="M2 6h2.5L8 3v10L4.5 10H2z" />
      {muted ? <path d="M10.5 6l3.5 4M14 6l-3.5 4" /> : <path d="M10.5 5.5a3.5 3.5 0 010 5" />}
    </Icon>
  );
}

export function BackIcon() {
  return (
    <Icon size={16}>
      <path d="M10 3L5 8l5 5" />
    </Icon>
  );
}

export function ForwardIcon() {
  return (
    <Icon size={16}>
      <path d="M6 3l5 5-5 5" />
    </Icon>
  );
}

export function ReloadIcon() {
  return (
    <Icon size={16}>
      <path d="M13 8a5 5 0 11-1.5-3.5M13 2.5v3h-3" />
    </Icon>
  );
}

/**
 * Mac's "link" symbol, 12 square (SideAddressBar.swift:28-31), drawn by eye:
 * two chain links on the diagonal. Each is one open stroke whose gap is where
 * it passes under the other; the second is the first turned half a turn.
 */
export function LinkIcon() {
  return (
    <Icon size={12}>
      <path d="M12.84 8.18L14.01 7.01A3.55 3.55 0 0 0 8.99 1.99L6.3 4.68A3.55 3.55 0 0 0 7.2 10.35" />
      <path d="M3.16 7.82L1.99 8.99A3.55 3.55 0 0 0 7.01 14.01L9.7 11.32A3.55 3.55 0 0 0 8.8 5.65" />
    </Icon>
  );
}

/**
 * Mac's "doc.plaintext" symbol, 12 square (SideAddressBar.swift:83-88), drawn
 * by eye: a page with a folded corner and three lines of text.
 */
export function ReaderIcon() {
  return (
    <Icon size={12}>
      <path d="M9.5 1.75H4.25a1 1 0 0 0-1 1v10.5a1 1 0 0 0 1 1h7.5a1 1 0 0 0 1-1V5z" />
      <path d="M9.5 1.75V5h3.25" />
      <path d="M5.5 8h5M5.5 10.25h5M5.5 12.5h3" />
    </Icon>
  );
}

/**
 * Mac's "puzzlepiece.extension" symbol: an extension without an icon
 * (ExtensionManager.swift:567-570), 16 square in the extension's button.
 */
export function PuzzleIcon() {
  return (
    <Icon size={16} className="extension-icon">
      <path d="M3 5.5h3V4a1.5 1.5 0 0 1 3 0v1.5h3v3h-1.5a1.5 1.5 0 0 0 0 3H12V13H3V11.5h1.5a1.5 1.5 0 0 0 0-3H3z" />
    </Icon>
  );
}

/** The tick Copy Link shows after a press (Mac's "checkmark"). */
export function CheckIcon() {
  return (
    <Icon size={12}>
      <path d="M3 8.5l3.2 3.2L13 4.8" />
    </Icon>
  );
}

/** The app menu button's three lines (a hamburger); Mac has no such button. */
export function MenuIcon() {
  return (
    <Icon size={16}>
      <line x1="3" y1="4" x2="13" y2="4" />
      <line x1="3" y1="8" x2="13" y2="8" />
      <line x1="3" y1="12" x2="13" y2="12" />
    </Icon>
  );
}

export function StopIcon() {
  return (
    <Icon size={16}>
      <path d="M4 4l8 8M12 4l-8 8" />
    </Icon>
  );
}

/** The minus of an open bookmark row's close button (Mac minus, 7ec6e1b7). */
export function MinusIcon() {
  return (
    <Icon size={11}>
      <path d="M3 8h10" />
    </Icon>
  );
}

/** The 10-point chevron down beside the overview header's title. */
export function ChevronDownIcon({ className }: { readonly className?: string }) {
  return (
    <Icon size={10} {...(className === undefined ? {} : { className })}>
      <path d="M3 6l5 5 5-5" />
    </Icon>
  );
}

/** The chevron of the section header; it turns down while the section is open. */
export function ChevronIcon() {
  return (
    <Icon size={10}>
      <path d="M6 3l5 5-5 5" />
    </Icon>
  );
}

/** A folder row's static icon, one for open and one for closed. */
export function FolderIcon({ open }: { readonly open: boolean }) {
  return (
    <svg
      width="20"
      height="20"
      viewBox="0 0 20 20"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.3"
      strokeLinejoin="round"
      aria-hidden="true"
      focusable="false"
      data-folder-icon={open ? 'open' : 'closed'}
    >
      {open ? (
        <>
          <path d="M2.5 6V5a1 1 0 011-1h4l1.5 2h6.5a1 1 0 011 1v1.5" />
          <path d="M2 8.5h15.2a.8.8 0 01.78.98l-1.2 5.7a1 1 0 01-.98.8H4.2a1 1 0 01-.98-.8L2 8.5z" />
        </>
      ) : (
        <path d="M2.5 5a1 1 0 011-1h4l1.5 2h7.5a1 1 0 011 1v7.5a1 1 0 01-1 1h-13a1 1 0 01-1-1V5z" />
      )}
    </svg>
  );
}

/** The window buttons' glyphs: Chromium's own are vector marks of this shape. */
export function MinimizeIcon() {
  return (
    <Icon size={12}>
      <path d="M3 8h10" />
    </Icon>
  );
}

export function MaximizeIcon() {
  return (
    <Icon size={12}>
      <rect x="3" y="3" width="10" height="10" rx="1" />
    </Icon>
  );
}

export function RestoreIcon() {
  return (
    <Icon size={12}>
      <rect x="2.5" y="5.5" width="8" height="8" rx="1" />
      <path d="M5.5 5.5V3.5a1 1 0 0 1 1-1h6a1 1 0 0 1 1 1v6a1 1 0 0 1-1 1h-2" />
    </Icon>
  );
}

/**
 * What a row draws while the page has no favicon: Mac's SF Symbol "globe"
 * in the secondary colour (FaviconProvider.swift:12-21, :151-162). The symbol
 * has no Linux equivalent, so this is the closest plain shape: a circle, a
 * meridian ellipse and the equator. `className` adds the place's own class.
 */
export function GlobeIcon({
  size,
  className,
}: {
  readonly size: number;
  readonly className?: string;
}) {
  return (
    <svg
      className={className ? `favicon-globe ${className}` : 'favicon-globe'}
      width={size}
      height={size}
      viewBox="0 0 18 18"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.2"
      aria-hidden="true"
      focusable="false"
    >
      <circle cx="9" cy="9" r="7" />
      <ellipse cx="9" cy="9" rx="3" ry="7" />
      <path d="M2 9h14" />
    </svg>
  );
}

/** A search row's icon: Mac's SF Symbol "magnifyingglass" (OmniBoxModels.swift:117-134), as a plain shape. */
export function MagnifierIcon({
  size,
  className,
}: {
  readonly size: number;
  readonly className?: string;
}) {
  return (
    <svg
      className={className}
      width={size}
      height={size}
      viewBox="0 0 18 18"
      fill="none"
      stroke="currentColor"
      strokeWidth="1.4"
      strokeLinecap="round"
      aria-hidden="true"
      focusable="false"
    >
      <circle cx="7.5" cy="7.5" r="5" />
      <path d="M11.5 11.5L15.5 15.5" />
    </svg>
  );
}

/**
 * Two sliders: the resting frame (152) of Mac's button animation,
 * Resources/LottieFiles/extension-button.json, which has no player here. The
 * shapes' own coordinates on its 48 square canvas (each layer's position plus
 * the group's offset 13, 14): rings of radius 4 outside and 2 inside, bars 12
 * by 2. Drawn 24 square as Mac draws the animation (SideAddressBar.swift:794,
 * :814-832).
 */
export function ExtensionsIcon() {
  return (
    <svg width="24" height="24" viewBox="0 0 48 48" aria-hidden="true" focusable="false">
      <g fill="none" stroke="currentColor" strokeWidth="2">
        <circle cx="17" cy="18" r="3" />
        <circle cx="31" cy="30" r="3" />
      </g>
      <g fill="currentColor">
        <rect x="23" y="17" width="12" height="2" />
        <rect x="13" y="29" width="12" height="2" />
      </g>
    </svg>
  );
}

/**
 * The Balanced header's Extensions button's image (Mac HeaderExtensionsView.swift:283-284, the
 * image resource `extensionIcon`: Resources/Assets.xcassets/web-content/extension-icon.imageset,
 * "Frame 817.pdf" for the light appearance, "Frame 816.pdf" for the dark one, the same outline in
 * black and in white): a puzzle piece, the one filled path of the PDF's content stream (a 16 square
 * page, the stream's offset 0.5, -0.224365, the y axis turned), in the text colour. Drawn 14
 * square (HeaderExtensionLayout.iconSize, HeaderTrailing.tsx). The bar's menu button and
 * Performance's Extensions button draw the sliders (ExtensionsIcon).
 */
export function HeaderExtensionsIcon() {
  return (
    <svg width="14" height="14" viewBox="0 0 16 16" aria-hidden="true" focusable="false">
      <path
        fill="currentColor"
        d="M13.13 7.16L13.13 7.76L13.14 7.76L13.13 7.16ZM11.85 3.13L11.85 2.53L11.85 3.13ZM8.51 1.71L8.08 2.13L8.51 1.71ZM7.09 1.01L7.16 0.42L7.15 0.41L7.09 1.01ZM1.41 3.13L1.41 2.53L1.41 3.13ZM0.50 4.01L-0.10 4.01L0.50 4.01ZM1.78 7.60L1.78 8.20L1.78 8.20L1.79 8.20L1.78 7.60ZM3.23 8.79L3.82 8.73L3.82 8.71L3.82 8.70L3.23 8.79ZM2.87 9.80L2.44 9.39L2.43 9.39L2.87 9.80ZM1.86 10.24L1.86 10.84L1.87 10.84L1.86 10.24ZM0.50 14.12L-0.10 14.12L0.50 14.12ZM13.22 11.56L13.22 10.96L13.22 10.96L13.22 11.56ZM15.49 9.14L16.08 9.07L16.08 9.07L16.08 9.06L15.49 9.14ZM8.88 2.23L8.35 2.51L8.88 2.23ZM12.76 6.80L13.36 6.80L13.36 4.01L12.76 4.01L12.16 4.01L12.16 6.80L12.76 6.80ZM12.76 4.01L13.36 4.01C13.36 3.61 13.20 3.24 12.91 2.96L12.50 3.39L12.08 3.82C12.14 3.88 12.16 3.95 12.16 4.01L12.76 4.01ZM12.50 3.39L12.91 2.96C12.63 2.69 12.25 2.53 11.85 2.53L11.85 3.13L11.85 3.73C11.94 3.73 12.02 3.77 12.08 3.82L12.50 3.39ZM11.85 3.13L11.85 2.53L10.08 2.53L10.08 3.13L10.08 3.73L11.85 3.73L11.85 3.13ZM8.88 2.23L9.41 1.95C9.29 1.71 9.13 1.49 8.94 1.30L8.51 1.71L8.08 2.13C8.19 2.24 8.28 2.37 8.35 2.51L8.88 2.23ZM8.51 1.71L8.94 1.30C8.47 0.81 7.84 0.50 7.16 0.42L7.09 1.01L7.02 1.61C7.43 1.66 7.80 1.84 8.08 2.13L8.51 1.71ZM7.09 1.01L7.15 0.41C6.76 0.38 6.37 0.42 5.99 0.53L6.17 1.10L6.34 1.68C6.57 1.61 6.80 1.59 7.03 1.61L7.09 1.01ZM6.17 1.10L5.99 0.53C5.62 0.65 5.27 0.84 4.97 1.09L5.36 1.54L5.75 2C5.92 1.86 6.12 1.75 6.34 1.68L6.17 1.10ZM5.36 1.54L4.97 1.09C4.68 1.34 4.43 1.65 4.26 2L4.80 2.26L5.34 2.52C5.44 2.33 5.58 2.15 5.75 2L5.36 1.54ZM3.68 3.13L3.68 2.53L1.41 2.53L1.41 3.13L1.41 3.73L3.68 3.73L3.68 3.13ZM1.41 3.13L1.41 2.53C1.01 2.53 0.63 2.69 0.35 2.96L0.77 3.39L1.18 3.82C1.24 3.77 1.32 3.73 1.41 3.73L1.41 3.13ZM0.77 3.39L0.35 2.96C0.06 3.24 -0.10 3.61 -0.10 4.01L0.50 4.01L1.10 4.01C1.10 3.95 1.13 3.88 1.18 3.82L0.77 3.39ZM0.50 4.01L-0.10 4.01L-0.10 6.60L0.50 6.60L1.10 6.60L1.10 4.01L0.50 4.01ZM1.50 7.60L1.50 8.20L1.78 8.20L1.78 7.60L1.78 7L1.50 7L1.50 7.60ZM1.78 7.60L1.79 8.20C2 8.20 2.20 8.27 2.35 8.39L2.73 7.93L3.11 7.46C2.73 7.15 2.25 6.99 1.76 7L1.78 7.60ZM2.73 7.93L2.35 8.39C2.51 8.52 2.60 8.69 2.63 8.87L3.23 8.79L3.82 8.70C3.75 8.21 3.49 7.77 3.11 7.46L2.73 7.93ZM3.23 8.79L2.63 8.84C2.64 8.94 2.63 9.04 2.59 9.13L3.16 9.33L3.73 9.53C3.82 9.27 3.85 9 3.82 8.73L3.23 8.79ZM3.16 9.33L2.59 9.13C2.56 9.23 2.51 9.31 2.44 9.39L2.87 9.80L3.31 10.21C3.49 10.02 3.64 9.78 3.73 9.53L3.16 9.33ZM2.87 9.80L2.43 9.39C2.36 9.47 2.27 9.53 2.18 9.57L2.41 10.12L2.65 10.67C2.90 10.57 3.13 10.41 3.31 10.21L2.87 9.80ZM2.41 10.12L2.18 9.57C2.08 9.62 1.97 9.64 1.86 9.64L1.86 10.24L1.87 10.84C2.14 10.84 2.41 10.78 2.65 10.67L2.41 10.12ZM1.86 10.24L1.86 9.64L1.50 9.64L1.50 10.24L1.50 10.84L1.86 10.84L1.86 10.24ZM0.50 11.24L-0.10 11.24L-0.10 14.12L0.50 14.12L1.10 14.12L1.10 11.24L0.50 11.24ZM0.50 14.12L-0.10 14.12C-0.10 14.52 0.06 14.90 0.35 15.17L0.77 14.74L1.18 14.31C1.13 14.26 1.10 14.19 1.10 14.12L0.50 14.12ZM0.77 14.74L0.35 15.17C0.63 15.45 1.01 15.60 1.41 15.60L1.41 15L1.41 14.40C1.32 14.40 1.24 14.37 1.18 14.31L0.77 14.74ZM1.41 15L1.41 15.60L11.85 15.60L11.85 15L11.85 14.40L1.41 14.40L1.41 15ZM11.85 15L11.85 15.60C12.25 15.60 12.63 15.45 12.91 15.17L12.50 14.74L12.08 14.31C12.02 14.37 11.94 14.40 11.85 14.40L11.85 15ZM12.50 14.74L12.91 15.17C13.20 14.90 13.36 14.52 13.36 14.12L12.76 14.12L12.16 14.12C12.16 14.19 12.14 14.26 12.08 14.31L12.50 14.74ZM12.76 14.12L13.36 14.12L13.36 12.01L12.76 12.01L12.16 12.01L12.16 14.12L12.76 14.12ZM13.22 11.56L13.21 12.16C13.61 12.16 14.01 12.08 14.38 11.93L14.14 11.37L13.91 10.82C13.69 10.91 13.46 10.96 13.22 10.96L13.22 11.56ZM14.14 11.37L14.38 11.93C14.75 11.77 15.08 11.54 15.35 11.25L14.91 10.84L14.47 10.43C14.32 10.59 14.12 10.73 13.91 10.82L14.14 11.37ZM14.91 10.84L15.35 11.25C15.62 10.96 15.83 10.62 15.95 10.24L15.39 10.05L14.82 9.85C14.75 10.07 14.63 10.26 14.47 10.43L14.91 10.84ZM15.39 10.05L15.95 10.24C16.08 9.87 16.13 9.47 16.08 9.07L15.49 9.14L14.89 9.20C14.91 9.42 14.89 9.64 14.82 9.85L15.39 10.05ZM15.49 9.14L16.08 9.06C15.99 8.35 15.63 7.71 15.08 7.26L14.70 7.72L14.31 8.18C14.64 8.45 14.84 8.82 14.89 9.22L15.49 9.14ZM14.70 7.72L15.08 7.26C14.54 6.80 13.84 6.55 13.12 6.56L13.13 7.16L13.14 7.76C13.57 7.76 13.99 7.91 14.31 8.18L14.70 7.72ZM12.76 12.01L13.36 12.01C13.36 12.09 13.30 12.16 13.22 12.16L13.22 11.56L13.22 10.96C12.64 10.96 12.16 11.43 12.16 12.01L12.76 12.01ZM13.13 7.16L13.13 6.56C13.26 6.56 13.36 6.67 13.36 6.80L12.76 6.80L12.16 6.80C12.16 7.33 12.60 7.76 13.13 7.76L13.13 7.16ZM1.50 10.24L1.50 9.64C0.62 9.64 -0.10 10.36 -0.10 11.24L0.50 11.24L1.10 11.24C1.10 11.02 1.28 10.84 1.50 10.84L1.50 10.24ZM0.50 6.60L-0.10 6.60C-0.10 7.49 0.62 8.20 1.50 8.20L1.50 7.60L1.50 7C1.28 7 1.10 6.82 1.10 6.60L0.50 6.60ZM10.08 3.13L10.08 2.53C9.89 2.53 9.63 2.36 9.41 1.95L8.88 2.23L8.35 2.51C8.63 3.04 9.20 3.73 10.08 3.73L10.08 3.13ZM4.80 2.26L4.26 2C4.08 2.38 3.84 2.53 3.68 2.53L3.68 3.13L3.68 3.73C4.54 3.73 5.09 3.05 5.34 2.52L4.80 2.26Z"
      />
    </svg>
  );
}

/**
 * The sidebar footer's downloads button: an arrow down into a tray (Linux's own drawing). The arrow
 * moves once (shell.css) for each new `play` number while `playing`.
 */
export function DownloadsIcon({
  play,
  playing,
  onPlayed,
}: {
  readonly play: number;
  readonly playing: boolean;
  readonly onPlayed: () => void;
}) {
  return (
    <Icon size={16}>
      {/* A new element per play, so a play during one starts again. */}
      <g
        key={play}
        className={playing ? 'download-arrow download-arrow-play' : 'download-arrow'}
        onAnimationEnd={onPlayed}
      >
        <path d="M8 2.5v7M5 6.5l3 3 3-3" />
      </g>
      <path d="M3 10.5v2h10v-2" />
    </Icon>
  );
}

/**
 * The sidebar toggle: traced from Mac's asset
 * Resources/Assets.xcassets/side-tab/left-sidebar-toggle.imageset (a 24
 * square: a rounded frame of 1.2 inside 3..21 x 5.5..18.5, a divider at x 9
 * and three short lines left of it), the same in the head row and the web
 * header (Mac SidebarHeaderView.swift:157-166).
 */
export function SidebarToggleIcon() {
  return (
    <svg
      width={24}
      height={24}
      viewBox="0 0 24 24"
      fill="currentColor"
      aria-hidden="true"
      focusable="false"
    >
      <rect
        x="3.6"
        y="6.1"
        width="16.8"
        height="11.8"
        rx="2.4"
        fill="none"
        stroke="currentColor"
        strokeWidth="1.2"
      />
      <rect x="8.4" y="5.75" width="1.2" height="12.5" />
      <rect x="5" y="8.5" width="2.5" height="1" />
      <rect x="5" y="11" width="2.5" height="1" />
      <rect x="5" y="13.5" width="2.5" height="1" />
    </svg>
  );
}
