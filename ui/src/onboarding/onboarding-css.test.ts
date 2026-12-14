// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The onboarding stylesheet carries Mac's numbers;
// they are read from the file the page ships. The design space is Mac's
// 640x800 window (OnboardingBaseViewController, LoginViewController).
import { describe, expect, it } from 'vitest';
import raw from './onboarding.css?raw';

const css = raw.replace(/\/\*[\s\S]*?\*\//g, '');

/** The declarations of the first rule whose selector is exactly `selector`. */
function rule(selector: string): string {
  const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const match = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`).exec(css);
  if (!match) throw new Error(`no rule for ${selector}`);
  return (match[1] ?? '').replace(/\s+/g, ' ').replace(/\(\s+/g, '(').replace(/\s+\)/g, ')');
}

describe('onboarding.css: the canvas', () => {
  it('is dark whatever the system says, with white text (Mac GuestPrivacyConfirmationViewController.swift:218)', () => {
    expect(css).not.toContain('prefers-color-scheme');
    expect(rule(':root')).toContain('color-scheme: dark');
    expect(rule('html,\nbody')).toContain('color: #fff');
  });

  it('covers the window with the wallpaper and the dot pattern at 8% (Mac :1475-1487, :1567-1584)', () => {
    const ground = rule('.stage-viewport');
    expect(ground).toContain("url('./assets/wallpaper.png')");
    expect(ground).toContain('center / cover');
    const dots = rule('.stage-viewport::before');
    expect(dots).toContain("url('./assets/dot-bg.png')");
    expect(dots).toContain('center / cover');
    expect(dots).toContain('opacity: 0.08');
    // Windows' dot-bg.png is dark dots on white; the pattern is white at 8%
    // of the dots' darkness (phi_onboarding_window.cc PaintDarkGround).
    expect(dots).toContain('filter: invert(1)');
    expect(dots).toContain('mix-blend-mode: screen');
  });

  it('puts the login picture behind the login page and no dots (Windows login-bg.jpg; Mac LoginViewController.swift:247-270)', () => {
    expect(rule('.stage-viewport.login-ground')).toContain("url('./assets/login-bg.jpg')");
    expect(rule('.stage-viewport.login-ground')).toContain('center / cover');
    expect(rule('.stage-viewport.login-ground::before')).toContain('display: none');
  });
});

describe('onboarding.css: the title', () => {
  it('uses the brand face from the page bundle (Mac titleFontName, :1492)', () => {
    const face = rule('@font-face');
    expect(face).toContain("font-family: 'IvyPresto Display'");
    expect(face).toContain("url('./assets/IvyPrestoDisplay-SemiBoldItalic.otf')");
  });

  it('is 46 high, white, centred, 96 from the top, 30 from the sides (Mac :1493-1502, :1586-1589)', () => {
    const title = rule('.page h1');
    expect(title).toContain('font-size: 46px');
    expect(title).toMatch(/font-family: 'IvyPresto Display', /);
    expect(title).toContain('text-align: center');
    expect(rule('.page')).toContain('padding: 96px 30px 0');
  });
});

describe('onboarding.css: the two button looks', () => {
  it('draws the primary button as Mac\u2019s gradient capsule (GradientBorderButton.swift:20-37, :71, :141-181)', () => {
    const capsule = rule('button.primary');
    expect(capsule).toContain('border-radius: 20px');
    expect(capsule).toContain('background: rgb(255 255 255 / 5%)');
    expect(capsule).toContain('font-size: 16px');
    expect(capsule).toContain('font-weight: 500');
    expect(capsule).toContain('height: 40px');
    expect(capsule).toContain('min-width: 120px');
    expect(rule('button.primary:hover:enabled')).toContain('background: rgb(255 255 255 / 12%)');
    const ring = rule('button.primary::before');
    // SwiftUI's AngularGradient starts at three o'clock, clockwise.
    expect(ring).toContain('conic-gradient(from 90deg, #ffcae5, #0af, #9452f9, #ff8ec7, #ffcae5)');
    expect(ring).toContain('padding: 1px');
  });

  it('draws the secondary button as Mac\u2019s text button (LoginViewController.swift:111-130, :334-342)', () => {
    const text = rule('button.secondary');
    expect(text).toContain('background: none');
    expect(text).toContain('font-size: 13px');
    expect(text).toContain('color: rgb(255 255 255 / 65%)');
    expect(rule('button.secondary:hover:enabled')).toContain('color: #fff');
  });

  it('dims a disabled button to half (Mac GuestPrivacyConfirmationViewController.swift:380-385)', () => {
    expect(rule('button:disabled')).toContain('opacity: 0.5');
  });

  it('colours links as Mac (NextStepViewController.swift:64-72)', () => {
    expect(rule(':root')).toContain('--link: #b89aff');
    expect(rule('a.link')).toContain('color: var(--link)');
  });
});

describe('onboarding.css: the login page (Mac LoginViewController.swift:59-81, :284-289)', () => {
  it('puts the wordmark 91 from the top, 20 high, centred', () => {
    expect(rule('.page.login h1')).toContain('top: 91px');
    expect(rule('.page.login h1 img')).toContain('height: 20px');
  });

  it('puts "Sign in" 120x40 with its bottom 12 above the guest entry, whether or not that is shown', () => {
    const signIn = rule('.page.login button.primary');
    expect(signIn).toContain('position: absolute');
    // 800 - 91 (bottom inset) - 22 (guest entry) - 12 (gap) - 40.
    expect(signIn).toContain('top: 635px');
    expect(signIn).toContain('left: 260px');
    expect(signIn).toContain('width: 120px');
    expect(signIn).toContain('height: 40px');
  });

  it('puts the guest entry 22 high with its bottom 91 from the window\u2019s', () => {
    const guest = rule('.page.login button.secondary');
    expect(guest).toContain('position: absolute');
    expect(guest).toContain('bottom: 91px');
    expect(guest).toContain('height: 22px');
  });

  it('puts the Linux notice under the wordmark in white 60% (Choice)', () => {
    const notice = rule('.page.login .notice');
    expect(notice).toContain('top: 127px');
    expect(notice).toContain('color: var(--muted)');
    expect(rule(':root')).toContain('--muted: rgb(255 255 255 / 60%)');
  });
});

// The card, the drawn checkboxes and the
// buttons of the guest page and the last page.
describe('onboarding.css: the card (Mac NextStepViewController.swift:9-14, :118-134)', () => {
  it('is 472 wide, white 10%, radius 14, its divider white 10% and 1 high', () => {
    const card = rule('.page .card');
    expect(card).toContain('width: 472px');
    expect(card).toContain('border-radius: 14px');
    expect(card).toContain('background: rgb(255 255 255 / 10%)');
    const divider = rule('.card-divider');
    expect(divider).toContain('height: 1px');
    expect(divider).toContain('background: rgb(255 255 255 / 10%)');
  });

  it('on the guest page: the title at least 64 high (GuestPrivacyConfirmationViewController.swift:272-276)', () => {
    expect(rule('.page.guest h1')).toContain('min-height: 64px');
  });

  it('on the guest page: 18 under the title, 18 inside, rows 4 apart (GuestPrivacyConfirmationViewController.swift:183-190, :345-365, :153)', () => {
    expect(rule('.page.guest .card')).toContain('margin-top: 18px');
    expect(rule('.page.guest .card-guide')).toContain('padding: 18px');
    expect(rule('.page.guest .card-divider')).toContain('margin: 0 18px');
    const consent = rule('.page.guest .consent');
    expect(consent).toContain('padding: 18px');
    expect(consent).toContain('gap: 4px');
  });

  it('on the last page: the Linux notice stays 20 under the title, the card follows it (Choice)', () => {
    const notice = rule('.page.next-steps .notice');
    expect(notice).toContain('margin-top: 20px');
    expect(notice).toContain('margin-bottom: 0');
    // The column's margin-inline: auto keeps it centred.
    expect(notice).not.toMatch(/(^|[ ;])margin:/);
    expect(notice).toContain('text-align: center');
  });

  it("on the last page: its top where Mac's begins, 17 under the title, 24 inside, the consent 28 under the divider, rows 12 apart (:104-110, :308-339)", () => {
    // Mac's top: 800 - 96 (the buttons' bottom) - 40 (their height) - 24 -
    // 459 (the card) = 181, 17 under the 68-high title (96 + 68).
    expect(rule('.page.next-steps')).toContain('gap: 0');
    const card = rule('.page.next-steps .card');
    expect(card).toContain('margin-top: 17px');
    expect(card).not.toContain('position: absolute');
    expect(card).not.toContain('bottom:');
    expect(rule('.page.next-steps .card-guide')).toContain('padding: 20px 24px');
    expect(rule('.page.next-steps .card-divider')).toContain('margin: 0 24px');
    const consent = rule('.page.next-steps .consent');
    expect(consent).toContain('padding: 28px 24px 20px');
    expect(consent).toContain('gap: 12px');
  });

  it('writes the guest page\u2019s list and the last page\u2019s step in Mac\u2019s sizes', () => {
    // GuestPrivacyConfirmationViewController.swift:114, :120-121, :160-161.
    expect(rule('.page.guest .card-guide h2')).toContain('font-size: 13px');
    expect(rule('.page.guest .card-guide h2')).toContain('color: rgb(255 255 255 / 90%)');
    expect(rule('.page.guest .feature strong')).toContain('font-size: 18px');
    expect(rule('.page.guest .feature span')).toContain('color: rgb(255 255 255 / 85%)');
    // NextStepViewController.swift:515-517.
    const step = rule('.page.next-steps .card-guide');
    expect(step).toContain('font-size: 16px');
    expect(step).toContain('color: rgb(255 255 255 / 90%)');
  });
});

describe('onboarding.css: the checkboxes (Mac OnboardingCheckboxRow, NextStepViewController.swift:596-696)', () => {
  it('draws the box with the check and uncheck images, 18 square, 10 from its text', () => {
    const box = rule('.check input');
    expect(box).toContain('appearance: none');
    expect(box).toContain('width: 18px');
    expect(box).toContain('height: 18px');
    expect(box).toContain("url('./assets/uncheck.png')");
    expect(rule('.check input:checked')).toContain("url('./assets/check.png')");
    expect(rule('.check')).toContain('gap: 10px');
  });

  it('keeps a visible focus ring on the box', () => {
    expect(rule('button:focus-visible,\ninput:focus-visible,\na:focus-visible')).toContain(
      'outline: 2px solid',
    );
  });

  it('writes the guest page\u2019s rows 13 white 60%, the last page\u2019s 15 white 85% (Guest :52, :239; NextStep :237, :617)', () => {
    const guest = rule('.page.guest .check');
    expect(guest).toContain('font-size: 13px');
    expect(guest).toContain('color: rgb(255 255 255 / 60%)');
    expect(guest).toContain('min-height: 26px');
    const last = rule('.page.next-steps .check');
    expect(last).toContain('font-size: 15px');
    expect(last).toContain('color: rgb(255 255 255 / 85%)');
  });
});

describe('onboarding.css: the guest page\u2019s buttons (Mac GuestPrivacyConfirmationViewController.swift:278-298)', () => {
  it('puts "Let\u2019s begin" centred, 96 from the bottom, at least 200 wide and its text 16 from each side', () => {
    const begin = rule('.page.guest button.primary');
    expect(begin).toContain('position: absolute');
    expect(begin).toContain('bottom: 96px');
    expect(begin).toContain('left: 50%');
    expect(begin).toContain('transform: translateX(-50%)');
    expect(begin).toContain('min-width: 200px');
    expect(begin).toContain('max-width: 472px');
    expect(begin).toContain('padding: 0 16px');
  });

  it('puts "Sign in instead" 16 under it: 15 white 70%, at least 222 wide, 28 high', () => {
    const instead = rule('.page.guest button.secondary');
    // 800 - 96 + 16.
    expect(instead).toContain('top: 720px');
    expect(instead).toContain('min-width: 222px');
    expect(instead).toContain('height: 28px');
    expect(instead).toContain('font-size: 15px');
    expect(instead).toContain('color: rgb(255 255 255 / 70%)');
  });
});

describe('onboarding.css: the last page\u2019s footer (Mac ImportFromOtherBrowserViewController.swift:1409-1464)', () => {
  it('puts "Let\'s begin" 200 x 40, its centre 108 right of the middle, 96 from the bottom, 16 regular', () => {
    const begin = rule('.page.next-steps button.primary');
    expect(begin).toContain('bottom: 96px');
    // 320 + 108 - 100.
    expect(begin).toContain('left: 328px');
    expect(begin).toContain('width: 200px');
    expect(begin).toContain('height: 40px');
    expect(begin).toContain('font-weight: 400');
  });

  it('draws Back 200 x 40, its centre 108 left of the middle: white 5%, a white 30% ring, 18 regular', () => {
    const back = rule('.page.next-steps button.back');
    expect(back).toContain('bottom: 96px');
    // 320 - 108 - 100.
    expect(back).toContain('left: 112px');
    expect(back).toContain('width: 200px');
    expect(back).toContain('height: 40px');
    expect(back).toContain('border-radius: 20px');
    expect(back).toContain('border: 1px solid rgb(255 255 255 / 30%)');
    expect(back).toContain('background: rgb(255 255 255 / 5%)');
    expect(back).toContain('font-size: 18px');
    const hover = rule('.page.next-steps button.back:hover:enabled');
    expect(hover).toContain('background: rgb(255 255 255 / 10%)');
    expect(hover).toContain('border-color: rgb(255 255 255 / 50%)');
  });
});

describe('onboarding.css: the nickname page (Mac SetNameViewController.swift)', () => {
  it('puts the field 130 under the title, 398 x 54, centred (:115-120)', () => {
    const form = rule('.page.nickname form');
    expect(form).toContain('width: 398px');
    expect(form).toContain('margin: 130px auto 0');
  });

  it('draws the field black 10%, radius 10, 17 in, 24 white left aligned, no border and no ring (:45-68)', () => {
    const field = rule('.page.nickname .text');
    expect(field).toContain('height: 54px');
    expect(field).toContain('padding: 0 17px');
    expect(field).toContain('border: 0');
    expect(field).toContain('border-radius: 10px');
    expect(field).toContain('background: rgb(0 0 0 / 10%)');
    expect(field).toContain('font-size: 24px');
    expect(field).toContain('text-align: left');
    expect(field).toContain('color: #fff');
    // focusRingType .none: the caret alone shows where the keyboard is.
    expect(field).toContain('caret-color: #fff');
    expect(rule('.page.nickname .text:focus-visible')).toContain('outline: none');
  });

  it('writes the error 12 under the field, centred, 15, in the gradient #9452F9 to #E8C0FF (:71-83, :122-126)', () => {
    const error = rule('.page.nickname .error');
    expect(error).toContain('margin: 12px auto 0');
    expect(error).toContain('width: fit-content');
    expect(error).toContain('font-size: 15px');
    expect(error).toContain('background: linear-gradient(90deg, #9452f9, #e8c0ff)');
    expect(error).toContain('background-clip: text');
    expect(error).toContain('color: transparent');
  });

  it('puts Next 120 x 40, centred, 96 from the bottom (ImportFromOtherBrowserViewController.swift:1591-1596)', () => {
    const next = rule('.page.nickname button.primary');
    expect(next).toContain('bottom: 96px');
    // 320 - 60.
    expect(next).toContain('left: 260px');
    expect(next).toContain('width: 120px');
    expect(next).toContain('height: 40px');
  });

  it('puts the 16 spinner over Next, 15 from its left, centred on its middle line (:128-132)', () => {
    const spinner = rule('.page.nickname .spinner');
    expect(spinner).toContain('position: absolute');
    // 260 + 15.
    expect(spinner).toContain('left: 275px');
    // 96 + (40 - 16) / 2.
    expect(spinner).toContain('bottom: 108px');
    expect(spinner).toContain('width: 16px');
    expect(spinner).toContain('height: 16px');
  });
});

describe('onboarding.css: the signing-in page keeps a band of the window below the sign-in', () => {
  it('has 24 at the bottom as at the sides, so the sign-in page ends 24 above the window edge', () => {
    expect(rule('.page.signing')).toContain('padding: 96px 24px 24px');
  });
});

describe('onboarding.css: the failed sign-in (Mac LoginViewController.swift:188-214, :298-311)', () => {
  it('puts the capsule 385 x 40, centred, 91 from the bottom: white 5%, a white 30% ring, 18 regular', () => {
    const retry = rule('.page.signing button.retry');
    expect(retry).toContain('bottom: 91px');
    // 320 - 192.5.
    expect(retry).toContain('left: 127.5px');
    expect(retry).toContain('width: 385px');
    expect(retry).toContain('height: 40px');
    expect(retry).toContain('border: 1px solid rgb(255 255 255 / 30%)');
    expect(retry).toContain('border-radius: 20px');
    expect(retry).toContain('background: rgb(255 255 255 / 5%)');
    expect(retry).toContain('font-size: 18px');
    expect(retry).toContain('font-weight: 400');
    const hover = rule('.page.signing button.retry:hover:enabled');
    expect(hover).toContain('background: rgb(255 255 255 / 10%)');
    expect(hover).toContain('border-color: rgb(255 255 255 / 50%)');
  });

  it('puts the hint 16 above it, centred, 40 from the sides, 15 white 50%', () => {
    const hint = rule('.page.signing .hint');
    // 91 + 40 + 16.
    expect(hint).toContain('bottom: 147px');
    expect(hint).toContain('right: 40px');
    expect(hint).toContain('left: 40px');
    expect(hint).toContain('text-align: center');
    expect(hint).toContain('font-size: 15px');
    expect(hint).toContain('color: rgb(255 255 255 / 50%)');
  });
});

// The page fills the window (Mac .fullSizeContentView,
// OnboardingWindowController.swift:133-140). The strip where Mac's title bar
// is (AppKit's standard 28) moves the window; the close button has the size
// and glyph of the Phi window's own buttons (ui/src/app/shell.css
// .window-button: a 32 cell, a 28 circle under the pointer).
describe('onboarding.css: the window frame the page draws', () => {
  it('drags the window by a 28 high strip along the top edge, over the whole width', () => {
    const strip = rule('.drag-strip');
    expect(strip).toContain('position: fixed');
    expect(strip).toContain('top: 0');
    expect(strip).toContain('right: 0');
    expect(strip).toContain('left: 0');
    expect(strip).toContain('height: 28px');
    expect(strip).toContain('app-region: drag');
  });

  it('keeps the close button out of the drag area, 32 square with a 28 circle', () => {
    const close = rule('.window-close');
    expect(close).toContain('position: fixed');
    expect(close).toContain('width: 32px');
    expect(close).toContain('height: 32px');
    expect(close).toContain('app-region: no-drag');
    expect(rule('.window-close::before')).toContain('width: 28px');
    expect(rule('.window-close::before')).toContain('height: 28px');
    expect(rule('.window-close::before')).toContain('border-radius: 50%');
  });

  it('puts it in the corner of its side', () => {
    expect(rule(".window-close[data-side='trailing']")).toContain('right: 4px');
    expect(rule(".window-close[data-side='leading']")).toContain('left: 4px');
  });
});

// Mac LayoutSelectionViewController.swift: the container 472 wide,
// 84 from the left, centred vertically (:12-18, :113-121), rows 456 x 116, 8
// apart (:12-14, :28-35), the preview 140 x 81, radius 6, a 1 px white 20%
// border (:262-269), the title 18, the check 18 square (:323-329).
describe('onboarding.css: the layout page', () => {
  it('draws the container 472 wide, 84 from the left, 256 tall in the middle of the 800', () => {
    const box = rule('.page.layout .layout-options');
    expect(box).toContain('left: 84px');
    expect(box).toContain('top: 272px'); // (800 - 256) / 2
    expect(box).toContain('width: 472px');
    expect(box).toContain('padding: 8px');
    expect(box).toContain('gap: 8px');
    expect(box).toContain('border-radius: 14px');
    expect(box).toContain('background: rgb(255 255 255 / 10%)');
  });

  it('draws each row 456 x 116 with the selected one filled', () => {
    const row = rule('.layout-option');
    expect(row).toContain('width: 456px');
    expect(row).toContain('height: 116px');
    expect(row).toContain('font-size: 18px');
    expect(row).toContain('padding: 0 18px');
    expect(rule(".layout-option[aria-checked='true']")).toContain(
      'background: rgb(255 255 255 / 10%)',
    );
  });

  it('draws the preview 140 x 81 with a 1 px white 20% border and the check 18 square', () => {
    const preview = rule('.layout-preview');
    expect(preview).toContain('width: 140px');
    expect(preview).toContain('height: 81px');
    expect(preview).toContain('border: 1px solid rgb(255 255 255 / 20%)');
    expect(preview).toContain('border-radius: 6px');
    expect(preview).toContain('margin-inline-end: 16px');
    const mark = rule('.layout-mark');
    expect(mark).toContain('width: 18px');
    expect(mark).toContain("url('./assets/uncheck.png')");
    expect(rule(".layout-option[aria-checked='true'] .layout-mark")).toContain(
      "url('./assets/check.png')",
    );
  });

  it('puts the footer where the last page has it: 200 x 40, 96 from the bottom, centres 108 either side', () => {
    const next = rule('.page.layout button.primary');
    const back = rule('.page.layout button.back');
    for (const footer of [next, back]) {
      expect(footer).toContain('bottom: 96px');
      expect(footer).toContain('width: 200px');
      expect(footer).toContain('height: 40px');
    }
    expect(next).toContain('left: 328px');
    expect(back).toContain('left: 112px');
  });
});
