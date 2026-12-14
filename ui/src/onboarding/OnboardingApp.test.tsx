// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The onboarding pages. Expectation sources: the Mac pages under
// Sources/UserInterface/Onboarding (Login/, Welcome/SetName, NextStep/),
// three steps (none of the others) and the layout step.
import { act, cleanup, fireEvent, render, screen, within } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { FakeOnboardingHost } from './fake-host';
import { PRIVACY_URL, TERMS_URL } from './host';
import { OnboardingApp } from './OnboardingApp';
import { t } from './i18n';

function setup(state: ConstructorParameters<typeof FakeOnboardingHost>[0] = {}) {
  const host = new FakeOnboardingHost(state);
  render(<OnboardingApp host={host} />);
  return host;
}

const button = (name: string) => screen.getByRole('button', { name });
/** The page's own buttons: the window's close button is the frame's. */
const inPage = () => within(screen.getByTestId('stage'));
const checkbox = (name: RegExp) => screen.getByRole('checkbox', { name });

describe('the login page (step 1)', () => {
  it('offers the two choices, in Mac\u2019s words', () => {
    setup();
    expect(button('Sign in')).toBeTruthy();
    expect(button('Explore Phi without signing in')).toBeTruthy();
  });

  // Mac LoginViewController.swift:26-30: a
  // guest who opened the login page is not offered the guest mode again.
  it('offers no guest mode to a guest signing in', () => {
    setup({ page: 'login', guestOffered: false });
    expect(button('Sign in')).toBeTruthy();
    expect(screen.queryByRole('button', { name: 'Explore Phi without signing in' })).toBeNull();
  });

  it('asks the client to sign in and changes nothing itself', () => {
    const host = setup();
    fireEvent.click(button('Sign in'));
    expect(host.calls).toEqual(['signIn']);
    expect(screen.queryByText(t('linux.oobe.login.progressTitle'))).toBeNull();
  });

  it('does not start the guest mode by itself: it asks for the privacy page, which the client shows', () => {
    const host = setup();
    fireEvent.click(button('Explore Phi without signing in'));
    expect(host.calls).toEqual(['enterGuestView']);
    expect(screen.queryByRole('heading', { name: 'Before we begin' })).toBeNull();
    act(() => {
      host.set({ page: 'guestPrivacy' });
    });
    expect(screen.getByRole('heading', { name: 'Before we begin' })).toBeTruthy();
  });
});

// Mac LoginViewController.swift:59-130: the
// wordmark image is the page's title, "Sign in" is the gradient capsule and
// the guest entry a borderless text button below it.
describe('the login page looks as Mac\u2019s', () => {
  it('shows the wordmark image as its heading, still named Phi', () => {
    setup();
    const heading = screen.getByRole('heading', { level: 1 });
    expect(heading.textContent).toBe('Phi');
    const image = heading.querySelector('img');
    expect(image?.getAttribute('src')).toMatch(/brand.*\.png$/);
    expect(image?.getAttribute('alt')).toBe('');
  });

  it('draws "Sign in" as the capsule and the guest entry as a text button, in that order', () => {
    setup();
    const signIn = button('Sign in');
    const guest = button('Explore Phi without signing in');
    expect(signIn.classList.contains('primary')).toBe(true);
    expect(guest.classList.contains('secondary')).toBe(true);
    expect(signIn.compareDocumentPosition(guest) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });

  it('puts the notice of a sign-in that may come back under the wordmark', () => {
    setup({ page: 'login', sessionMayReturn: true });
    const heading = screen.getByRole('heading', { level: 1 });
    const notice = screen.getByRole('status');
    expect(heading.compareDocumentPosition(notice) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(
      notice.compareDocumentPosition(button('Sign in')) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
  });
});

// The login page has its own picture behind it (Windows
// login-bg.jpg, the video's resting frame); every other page the wallpaper
// with the dot pattern (Mac ImportFromOtherBrowserViewController.swift:1475-1487).
describe('the ground behind the page', () => {
  const viewport = () => screen.getByTestId('stage').parentElement;

  it('is the login picture on the login page only', () => {
    setup();
    expect(viewport()?.classList.contains('login-ground')).toBe(true);
    for (const page of ['guestPrivacy', 'signingIn', 'setName', 'layout', 'nextSteps'] as const) {
      cleanup();
      setup({ page });
      expect(viewport()?.classList.contains('login-ground')).toBe(false);
      expect(viewport()?.classList.contains('stage-viewport')).toBe(true);
    }
  });
});

describe('a sign-in the keyring did not keep', () => {
  it('is said on the nickname page and on the last page, and on no other', () => {
    const text = t('linux.oobe.tokenSaveFailed');
    setup({ page: 'setName' });
    expect(screen.queryByText(text)).toBeNull();
    cleanup();
    setup({ page: 'setName', tokenSaveFailed: true });
    expect(screen.getByRole('status').textContent).toBe(text);
    cleanup();
    setup({ page: 'nextSteps', tokenSaveFailed: true });
    expect(screen.getByRole('status').textContent).toBe(text);
    cleanup();
    setup({ page: 'login', tokenSaveFailed: true });
    expect(screen.queryByText(text)).toBeNull();
  });
});

describe('a sign-out that could not remove the saved sign-in', () => {
  it('is said on the login page, in its own words, and on no other', () => {
    const text = t('linux.oobe.sessionMayReturn');
    expect(text).not.toBe(t('linux.oobe.tokenSaveFailed'));
    setup({ page: 'login' });
    expect(screen.queryByText(text)).toBeNull();
    cleanup();
    setup({ page: 'login', sessionMayReturn: true });
    expect(screen.getByRole('status').textContent).toBe(text);
    cleanup();
    setup({ page: 'setName', sessionMayReturn: true });
    expect(screen.queryByText(text)).toBeNull();
  });
});

describe('the signing-in page', () => {
  it('says that the sign-in is going on and offers no way out while it does', () => {
    setup({ page: 'signingIn' });
    expect(screen.getByRole('heading', { name: 'Sign in to continue' })).toBeTruthy();
    expect(inPage().queryByRole('button')).toBeNull();
  });

  it('after a failure offers the way back, which ends the sign-in', () => {
    const host = setup({ page: 'signingIn', signInFailed: true });
    // Mac LoginViewController.swift:188-214: the hint and the capsule are
    // two views, the hint above the capsule.
    const hint = screen.getByRole('alert');
    expect(hint.textContent).toBe('Something went wrong? ');
    const retry = button('Go back and try again');
    expect(hint.contains(retry)).toBe(false);
    expect(hint.compareDocumentPosition(retry) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    fireEvent.click(retry);
    expect(host.calls).toEqual(['cancelSignIn']);
  });

  // Mac LoginViewController.swift
  // :404-409, :589-597: after 90 s of waiting the same hint and button as
  // after a failure, and the waiting state stays: the room for the sign-in
  // is still there and still reported, as the identity page may arrive.
  it('after 90 s of waiting offers the way back and keeps the room for the sign-in', () => {
    const host = setup({ page: 'signingIn', signInTimedOut: true });
    expect(screen.getByRole('heading', { name: 'Sign in to continue' })).toBeTruthy();
    expect(screen.getByRole('alert').textContent).toBe('Something went wrong? ');
    expect(inPage().getAllByRole('button')).toHaveLength(1);
    expect(screen.getByTestId('login-area')).toBeTruthy();
    fireEvent.click(button('Go back and try again'));
    expect(host.calls.filter((call) => !call.startsWith('setLoginArea'))).toEqual(['cancelSignIn']);
  });

  it('drops the way back when the client says the wait is no longer timed out', () => {
    const host = setup({ page: 'signingIn', signInTimedOut: true });
    act(() => {
      host.set({ signInTimedOut: false });
    });
    expect(screen.queryByRole('alert')).toBeNull();
    expect(inPage().queryByRole('button')).toBeNull();
    expect(screen.getByTestId('login-area')).toBeTruthy();
  });

  it('shows one hint and one button when a failure comes on a timed-out wait', () => {
    setup({ page: 'signingIn', signInTimedOut: true, signInFailed: true });
    expect(screen.getAllByRole('alert')).toHaveLength(1);
    expect(inPage().getAllByRole('button')).toHaveLength(1);
    expect(screen.queryByTestId('login-area')).toBeNull();
  });

  it('follows the client to the login page after the way back', () => {
    const host = setup({ page: 'signingIn', signInFailed: true });
    act(() => {
      host.set({ page: 'login', signInFailed: false });
    });
    expect(button('Sign in')).toBeTruthy();
  });
});

describe('the guest privacy page (step 2, guest)', () => {
  function toGuestPage(state: ConstructorParameters<typeof FakeOnboardingHost>[0] = {}) {
    const host = setup({ ...state, page: 'guestPrivacy' });
    return host;
  }

  it('lists what is available and promises nothing that needs an account', () => {
    toGuestPage();
    expect(screen.getByText('Full-fledged browser')).toBeTruthy();
    expect(
      screen.getByText(
        'All browser features, including Tabs, Profiles, Spaces and Developer Tools',
      ),
    ).toBeTruthy();
    // Linux has no sync and no AI yet: the Mac's "requires a Phi account"
    // list is left out.
    expect(screen.queryByText(/Sync/)).toBeNull();
    expect(screen.queryByText(/AI features/)).toBeNull();
    expect(screen.queryByText(/Requires a Phi account/)).toBeNull();
  });

  it('keeps "Let\u2019s begin" off until the legal line is ticked (Windows onboarding-fit rule)', () => {
    const host = toGuestPage();
    const begin = button('Let\u2019s begin') as HTMLButtonElement;
    expect(begin.disabled).toBe(true);
    fireEvent.click(begin);
    expect(host.calls).toEqual([]);
    fireEvent.click(checkbox(/I agree to the/));
    expect(begin.disabled).toBe(false);
    fireEvent.click(checkbox(/I agree to the/));
    expect(begin.disabled).toBe(true);
  });

  it('puts the Terms of Use first, as the Mac\u2019s guest page does', () => {
    toGuestPage();
    expect(checkbox(/I agree to the/).closest('label')?.textContent).toBe(
      'I agree to the Terms of Use and Privacy Policy',
    );
  });

  it('sends the metrics choice with the confirmation: ticked by default', () => {
    const host = toGuestPage();
    fireEvent.click(checkbox(/I agree to the/));
    fireEvent.click(button('Let\u2019s begin'));
    expect(host.calls).toEqual(['continueAsGuest:true:true']);
  });

  it('starts the metrics tick where the client says, and follows the user', () => {
    const host = toGuestPage({ metricsDefault: false });
    const metrics = checkbox(/sharing usage metrics/) as HTMLInputElement;
    expect(metrics.checked).toBe(false);
    fireEvent.click(checkbox(/I agree to the/));
    fireEvent.click(button('Let\u2019s begin'));
    fireEvent.click(metrics);
    fireEvent.click(button('Let\u2019s begin'));
    expect(host.calls).toEqual(['continueAsGuest:false:true', 'continueAsGuest:true:true']);
  });

  it('does not confirm twice while the client is saving', () => {
    const host = toGuestPage();
    fireEvent.click(checkbox(/I agree to the/));
    act(() => {
      host.set({ busy: true });
    });
    expect((button('Let\u2019s begin') as HTMLButtonElement).disabled).toBe(true);
  });

  it('asks the client for the login page for "Sign in instead"', () => {
    const host = toGuestPage();
    fireEvent.click(button('Sign in instead'));
    expect(host.calls).toEqual(['back']);
    act(() => {
      host.set({ page: 'login' });
    });
    expect(button('Sign in')).toBeTruthy();
  });

  it('opens the links through the client, not the page', () => {
    const host = toGuestPage();
    const privacy = screen.getByRole('link', { name: 'Privacy Policy' });
    const terms = screen.getByRole('link', { name: 'Terms of Use' });
    expect(fireEvent.click(privacy)).toBe(false); // Default prevented.
    fireEvent.click(terms);
    expect(host.calls).toEqual([`openLink:${PRIVACY_URL}`, `openLink:${TERMS_URL}`]);
  });
});

describe('links and the middle button', () => {
  it('opens a link through the client for a middle click too, never in the page', () => {
    const host = setup();
    act(() => {
      host.set({ page: 'guestPrivacy' });
    });
    const terms = screen.getByRole('link', { name: 'Terms of Use' });
    expect(
      fireEvent(terms, new MouseEvent('auxclick', { bubbles: true, cancelable: true, button: 1 })),
    ).toBe(false);
    expect(host.calls).toEqual([`openLink:${TERMS_URL}`]);
  });
});

describe('the nickname page (step 2, signed in)', () => {
  const field = () => screen.getByRole<HTMLInputElement>('textbox', { name: 'Your name' });
  const next = () => button('Next') as HTMLButtonElement;

  it('asks the question and starts with the name the client suggests', () => {
    setup({ page: 'setName', prefilledName: 'ann' });
    expect(screen.getByRole('heading', { name: 'What should I call you?' })).toBeTruthy();
    expect(field().value).toBe('ann');
  });

  it('sends the name as typed, not trimmed (Mac sends textField.stringValue)', () => {
    const host = setup({ page: 'setName', prefilledName: 'ann' });
    fireEvent.change(field(), { target: { value: ' Ann B ' } });
    fireEvent.click(next());
    expect(host.calls).toEqual(['submitName: Ann B ']);
  });

  it('refuses an empty name and a name of spaces, with Mac\u2019s words, and asks nothing', () => {
    const host = setup({ page: 'setName', prefilledName: '' });
    fireEvent.click(next());
    expect(screen.getByRole('alert').textContent).toBe('Name cannot be empty');
    fireEvent.change(field(), { target: { value: '   ' } });
    fireEvent.click(next());
    expect(screen.getByRole('alert').textContent).toBe('Name cannot be empty');
    expect(host.calls).toEqual([]);
    expect(field().getAttribute('aria-invalid')).toBe('true');
  });

  it('refuses a name of more than 100 characters and takes one of exactly 100', () => {
    const host = setup({ page: 'setName', prefilledName: '' });
    fireEvent.change(field(), { target: { value: 'a'.repeat(101) } });
    fireEvent.click(next());
    expect(screen.getByRole('alert').textContent).toBe('Name is too long (maximum 100 characters)');
    expect(host.calls).toEqual([]);
    fireEvent.change(field(), { target: { value: 'a'.repeat(100) } });
    expect(screen.getByRole('alert').textContent).toBe('');
    fireEvent.click(next());
    expect(host.calls).toEqual([`submitName:${'a'.repeat(100)}`]);
  });

  it('submits with Enter, as a form does', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    fireEvent.submit(field());
    expect(host.calls).toEqual(['submitName:Ann']);
  });

  it('locks the field and the button while the client saves', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    act(() => {
      host.set({ nameStatus: 'saving' });
    });
    expect(field().disabled).toBe(true);
    expect(next().disabled).toBe(true);
  });

  it('says so when the client could not save, and keeps the typed name', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    fireEvent.change(field(), { target: { value: 'Bea' } });
    act(() => {
      host.set({ nameStatus: 'failed' });
    });
    expect(screen.getByRole('alert').textContent).toBe(
      'Your name could not be saved. Check your connection and try again.',
    );
    expect(field().value).toBe('Bea');
    expect(next().disabled).toBe(false);
  });

  // Windows keeps the field enabled, so it never loses the keyboard
  // (phi_onboarding_window.cc:2147-2151, :2256-2276); Mac's field is only
  // not editable while loading and nothing resigns it. Here the field is
  // disabled while saving, so a failed save gives the keyboard back.
  it('gives the field the keyboard again, with its text and caret, after a failed save', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    fireEvent.change(field(), { target: { value: 'Bea' } });
    field().focus();
    field().setSelectionRange(1, 2);
    act(() => {
      host.set({ nameStatus: 'saving' });
    });
    // A browser drops the keyboard from a field that turns disabled; jsdom
    // does not, so the test does what the browser does.
    field().blur();
    expect(document.activeElement).not.toBe(field());
    act(() => {
      host.set({ nameStatus: 'failed' });
    });
    expect(document.activeElement).toBe(field());
    expect(field().value).toBe('Bea');
    expect([field().selectionStart, field().selectionEnd]).toEqual([1, 2]);
  });

  it('does not focus the field when the save ends by leaving the page', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    act(() => {
      host.set({ nameStatus: 'saving' });
    });
    act(() => {
      host.set({ page: 'nextSteps', nameStatus: 'idle' });
    });
    expect(screen.queryByRole('textbox')).toBeNull();
    expect(document.activeElement).toBe(document.body);
  });
});

describe('the last page (step 3)', () => {
  it('is only the consent and a way on: no assistant, import or fine-print steps', () => {
    setup({ page: 'nextSteps' });
    expect(screen.getByRole('heading', { name: 'Next steps' })).toBeTruthy();
    expect(screen.getByText('Enjoy using Phi Browser \u{1F389}')).toBeTruthy();
    expect(screen.queryByText(/AI assistant/)).toBeNull();
    expect(screen.queryByText(/Import data/)).toBeNull();
    expect(screen.queryByText(/fine print/)).toBeNull();
  });

  it('puts the Privacy Policy first, as the Mac\u2019s last page does', () => {
    setup({ page: 'nextSteps' });
    expect(checkbox(/I agree to the/).closest('label')?.textContent).toBe(
      'I agree to the Privacy Policy and Terms of Use',
    );
  });

  it('finishes only after the legal line is ticked, with the metrics choice', () => {
    const host = setup({ page: 'nextSteps', metricsDefault: false });
    const begin = button("Let's begin") as HTMLButtonElement;
    expect(begin.disabled).toBe(true);
    fireEvent.click(checkbox(/I agree to the/));
    fireEvent.click(checkbox(/sharing usage metrics/));
    fireEvent.click(begin);
    expect(host.calls).toEqual(['finish:true']);
  });

  it('goes back to the nickname through the client', () => {
    const host = setup({ page: 'nextSteps' });
    fireEvent.click(button('Back'));
    expect(host.calls).toEqual(['back']);
  });
});

describe('the pages are views of the client\u2019s state', () => {
  it('moves from the login page to the signing-in page when the client says so', () => {
    const host = setup();
    act(() => {
      host.set({ page: 'signingIn' });
    });
    expect(screen.getByRole('heading', { name: 'Sign in to continue' })).toBeTruthy();
    act(() => {
      host.set({ page: 'setName', prefilledName: 'Ann' });
    });
    expect(screen.getByRole('heading', { name: 'What should I call you?' })).toBeTruthy();
  });

  it('stops listening when it goes away', () => {
    const host = new FakeOnboardingHost();
    const view = render(<OnboardingApp host={host} />);
    view.unmount();
    expect(() => {
      host.set({ page: 'setName' });
    }).not.toThrow();
  });
});

describe('the signing-in page keeps the room for the embedded sign-in', () => {
  function withObserver(box: { left: number; top: number; width: number; height: number }) {
    const callbacks: (() => void)[] = [];
    class FakeObserver {
      constructor(callback: () => void) {
        callbacks.push(callback);
      }
      observe = vi.fn();
      disconnect = vi.fn();
    }
    vi.stubGlobal('ResizeObserver', FakeObserver);
    vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(() => ({
      ...box,
      right: 0,
      bottom: 0,
      x: 0,
      y: 0,
      toJSON: () => ({}),
    }));
    return callbacks;
  }

  it('reports the area when it is laid out, and again only when it changes', () => {
    const box = { left: 10, top: 80, width: 620, height: 700 };
    const callbacks = withObserver(box);
    const host = setup({ page: 'signingIn' });
    expect(host.calls).toEqual(['setLoginArea:10,80,620,700']);
    for (const callback of callbacks) callback();
    expect(host.calls).toHaveLength(1);
    box.height = 650;
    for (const callback of callbacks) callback();
    expect(host.calls).toEqual(['setLoginArea:10,80,620,700', 'setLoginArea:10,80,620,650']);
    vi.unstubAllGlobals();
  });

  it('reports whole non-negative pixels', () => {
    withObserver({ left: -3.4, top: 80.6, width: 100.4, height: 10.5 });
    const host = setup({ page: 'signingIn' });
    expect(host.calls).toEqual(['setLoginArea:0,81,100,11']);
    vi.unstubAllGlobals();
  });

  it('keeps its room, reported once, while the timed-out hint shows', () => {
    withObserver({ left: 0, top: 96, width: 640, height: 704 });
    const host = setup({ page: 'signingIn' });
    act(() => {
      host.set({ signInTimedOut: true });
    });
    expect(screen.getByTestId('login-area')).toBeTruthy();
    expect(host.calls).toEqual(['setLoginArea:0,96,640,704']);
    vi.unstubAllGlobals();
  });

  it('keeps no room, and reports none, once the sign-in failed', () => {
    withObserver({ left: 0, top: 0, width: 1, height: 1 });
    const host = setup({ page: 'signingIn', signInFailed: true });
    expect(host.calls).toEqual([]);
    expect(screen.queryByTestId('login-area')).toBeNull();
    vi.unstubAllGlobals();
  });
});

describe('the page is drawn as a whole at the design size, scaled to the viewport', () => {
  function resizeTo(width: number, height: number) {
    Object.defineProperty(window, 'innerWidth', { value: width, configurable: true });
    Object.defineProperty(window, 'innerHeight', { value: height, configurable: true });
    act(() => {
      window.dispatchEvent(new Event('resize'));
    });
  }
  const stage = () => screen.getByTestId('stage');
  afterEach(() => {
    resizeTo(1024, 768);
  });

  it('lays the page out at 640x800 and scales it to a small viewport', () => {
    resizeTo(640, 660);
    setup({ page: 'setName' });
    expect(stage().style.width).toBe('640px');
    expect(stage().style.height).toBe('800px');
    expect(stage().style.transform).toBe('translate(56px) scale(0.825)');
  });

  it('does not change at 640x800', () => {
    resizeTo(640, 800);
    setup();
    expect(stage().style.transform).toBe('translate(0px) scale(1)');
  });

  it('follows a viewport that changes after the first paint', () => {
    resizeTo(640, 800);
    setup();
    expect(stage().style.transform).toBe('translate(0px) scale(1)');
    resizeTo(500, 400);
    expect(stage().style.transform).toBe('translate(90px) scale(0.5)');
    resizeTo(640, 800);
    expect(stage().style.transform).toBe('translate(0px) scale(1)');
  });

  it('reports the sign-in area again when only the scale changed', () => {
    // The box a real browser reports follows the transform; a ResizeObserver
    // does not fire for it (the layout size is the same), so the page reports
    // after each change of the fit itself.
    const box = { left: 20, top: 100, width: 600, height: 650 };
    vi.stubGlobal(
      'ResizeObserver',
      class {
        observe = vi.fn();
        disconnect = vi.fn();
      },
    );
    vi.spyOn(HTMLElement.prototype, 'getBoundingClientRect').mockImplementation(() => ({
      ...box,
      right: 0,
      bottom: 0,
      x: 0,
      y: 0,
      toJSON: () => ({}),
    }));
    resizeTo(640, 800);
    const host = setup({ page: 'signingIn' });
    expect(host.calls).toEqual(['setLoginArea:20,100,600,650']);
    box.left = 10;
    box.top = 50;
    box.width = 300;
    box.height = 325;
    resizeTo(320, 400);
    expect(host.calls).toEqual(['setLoginArea:20,100,600,650', 'setLoginArea:10,50,300,325']);
    vi.unstubAllGlobals();
    vi.restoreAllMocks();
  });
});

// The guest page and the last page as Mac's:
// a card (NextStepViewController.swift:118-134) holding what the page says,
// a divider and the two consent rows (OnboardingCheckboxRow, :596-696), the
// buttons outside it (GuestPrivacyConfirmationViewController.swift:278-298;
// ImportFromOtherBrowserViewController.swift:1409-1464).
describe('the guest page and the last page are laid out as Mac\u2019s', () => {
  const card = () => document.querySelector('.card');

  it('puts the guest page\u2019s list, a divider and the consent in one card', () => {
    setup({ page: 'guestPrivacy' });
    const parts = [...(card()?.children ?? [])].map((part) => part.className);
    expect(parts).toEqual(['card-guide', 'card-divider', 'consent']);
    expect(card()?.querySelector('.card-guide')?.textContent).toContain('Full-fledged browser');
    expect(card()?.contains(checkbox(/I agree to the/))).toBe(true);
    expect(card()?.contains(button('Let\u2019s begin'))).toBe(false);
  });

  it('draws "Let\u2019s begin" as the capsule above "Sign in instead", a text button', () => {
    setup({ page: 'guestPrivacy' });
    const begin = button('Let\u2019s begin');
    const instead = button('Sign in instead');
    expect(begin.classList.contains('primary')).toBe(true);
    expect(instead.classList.contains('secondary')).toBe(true);
    expect(begin.compareDocumentPosition(instead) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });

  it('puts the last page\u2019s step, a divider and the consent in one card', () => {
    setup({ page: 'nextSteps' });
    const parts = [...(card()?.children ?? [])].map((part) => part.className);
    expect(parts).toEqual(['card-guide', 'card-divider', 'consent']);
    expect(card()?.querySelector('.card-guide')?.textContent).toBe(t('oobe.nextSteps.enjoyPhi'));
  });

  it('draws Back as Mac\u2019s outlined capsule left of the "Let\'s begin" capsule', () => {
    setup({ page: 'nextSteps' });
    const back = button('Back');
    const begin = button("Let's begin");
    expect(back.classList.contains('back')).toBe(true);
    expect(begin.classList.contains('primary')).toBe(true);
    expect(card()?.contains(back)).toBe(false);
    expect(back.compareDocumentPosition(begin) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
  });

  it('puts the Linux notice of an unsaved sign-in under the title, before the card (Choice)', () => {
    setup({ page: 'nextSteps', tokenSaveFailed: true });
    const notice = screen.getByRole('status');
    const title = screen.getByRole('heading', { level: 1 });
    expect(title.compareDocumentPosition(notice) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(
      notice.compareDocumentPosition(card() as Node) & Node.DOCUMENT_POSITION_FOLLOWING,
    ).toBeTruthy();
  });

  it('keeps the drawn checkboxes real ones: named, focusable, their state readable', () => {
    for (const page of ['guestPrivacy', 'nextSteps'] as const) {
      cleanup();
      setup({ page, metricsDefault: true });
      const legal = checkbox(/I agree to the/) as HTMLInputElement;
      const metrics = checkbox(/sharing usage metrics/) as HTMLInputElement;
      for (const box of [legal, metrics]) {
        expect(box.type).toBe('checkbox');
        expect(box.tabIndex).toBe(0);
        expect(box.hidden).toBe(false);
        box.focus();
        expect(document.activeElement).toBe(box);
      }
      expect(legal.checked).toBe(false);
      expect(metrics.checked).toBe(true);
    }
  });
});

// Mac: the primary button takes Enter
// (ImportFromOtherBrowserViewController.swift:1522, LoginViewController.swift
// :101), the footer's left button Escape (:1418), only without modifiers, not
// on a repeat, not while an input method composes, and not when the button
// is off (GradientBorderButton.swift:252-266). A focused link or button takes
// its own Enter.
describe('Enter and Escape', () => {
  const press = (key: string, init: KeyboardEventInit = {}, target: Element = document.body) =>
    fireEvent.keyDown(target, { key, ...init });

  it('on the guest page: Enter does nothing until the legal line is ticked, then begins', () => {
    const host = setup({ page: 'guestPrivacy' });
    press('Enter');
    expect(host.calls).toEqual([]);
    fireEvent.click(checkbox(/I agree to the/));
    press('Enter');
    expect(host.calls).toEqual(['continueAsGuest:true:true']);
  });

  it('on the guest page: Escape does nothing (Mac\u2019s page has no footer left button)', () => {
    const host = setup({ page: 'guestPrivacy' });
    press('Escape');
    expect(host.calls).toEqual([]);
  });

  it('on the last page: Escape goes back, Enter finishes once the legal line is ticked', () => {
    const host = setup({ page: 'nextSteps', metricsDefault: false });
    press('Enter');
    expect(host.calls).toEqual([]);
    press('Escape');
    expect(host.calls).toEqual(['back']);
    fireEvent.click(checkbox(/I agree to the/));
    press('Enter', {}, checkbox(/I agree to the/));
    expect(host.calls).toEqual(['back', 'finish:false']);
  });

  it('on the login page: Enter signs in, Escape does nothing', () => {
    const host = setup({ page: 'login' });
    press('Escape');
    press('Enter');
    expect(host.calls).toEqual(['signIn']);
  });

  it('leaves Enter to a focused link or button, and ignores modifiers, repeats and composition', () => {
    const host = setup({ page: 'nextSteps' });
    fireEvent.click(checkbox(/I agree to the/));
    press('Enter', {}, screen.getByRole('link', { name: 'Terms of Use' }));
    press('Enter', {}, button('Back'));
    press('Enter', { shiftKey: true });
    press('Enter', { ctrlKey: true });
    press('Escape', { altKey: true });
    press('Enter', { repeat: true });
    press('Enter', { isComposing: true });
    expect(host.calls).toEqual([]);
  });

  it('stops listening when the page changes', () => {
    const host = setup({ page: 'nextSteps' });
    act(() => {
      host.set({ page: 'setName' });
    });
    press('Escape');
    expect(host.calls).toEqual([]);
  });
});

// Mac Onboarding/LayoutSelection/LayoutSelectionViewController.
// swift: title (:77-79), options Balanced and Performance (:104), Balanced
// selected whatever is stored (:10), a tap only selects (:124-129), Next
// stores and moves on (:133-136), Back stores nothing; Up/Down select the
// adjacent option with wrap (:157-179), Space selects a focused option
// (:219-222), each option a radio button named by its title (:313-315).
// Comfortable is not built on Linux.
describe('the layout page', () => {
  const radios = () => screen.getAllByRole<HTMLButtonElement>('radio');
  const radio = (name: string) => screen.getByRole<HTMLButtonElement>('radio', { name });
  const checked = () =>
    radios()
      .filter((r) => r.getAttribute('aria-checked') === 'true')
      .map((r) => r.textContent);
  const press = (key: string, init: KeyboardEventInit = {}, target: Element = document.body) =>
    fireEvent.keyDown(target, { key, ...init });

  it('shows the title and two options, Balanced then Performance, Balanced checked', () => {
    setup({ page: 'layout' });
    expect(screen.getByRole('heading', { name: 'Layout selection' })).toBeTruthy();
    expect(screen.getByRole('radiogroup')).toBeTruthy();
    expect(radios().map((r) => r.textContent)).toEqual(['Balanced', 'Performance']);
    expect(checked()).toEqual(['Balanced']);
    expect(screen.queryByRole('radio', { name: 'Comfortable' })).toBeNull();
    expect(button('Back')).toBeTruthy();
    expect(button('Next')).toBeTruthy();
  });

  it('draws a preview in each option', () => {
    setup({ page: 'layout' });
    for (const r of radios()) expect(r.querySelector('svg')).toBeTruthy();
  });

  it('only selects on a click: nothing is sent until Next', () => {
    const host = setup({ page: 'layout' });
    fireEvent.click(radio('Performance'));
    expect(checked()).toEqual(['Performance']);
    expect(host.calls).toEqual([]);
    fireEvent.click(button('Next'));
    expect(host.calls).toEqual(['chooseLayout:performance']);
  });

  it('sends Balanced for Next when nothing was pressed', () => {
    const host = setup({ page: 'layout' });
    fireEvent.click(button('Next'));
    expect(host.calls).toEqual(['chooseLayout:balanced']);
  });

  it('Back sends back and stores nothing; the selection survives the return', () => {
    const host = setup({ page: 'layout' });
    fireEvent.click(radio('Performance'));
    fireEvent.click(button('Back'));
    expect(host.calls).toEqual(['back']);
    act(() => {
      host.set({ page: 'setName' });
    });
    act(() => {
      host.set({ page: 'layout' });
    });
    expect(checked()).toEqual(['Performance']);
  });

  it('keeps the selection when the last page brings the user back', () => {
    const host = setup({ page: 'layout' });
    fireEvent.click(radio('Performance'));
    fireEvent.click(button('Next'));
    act(() => {
      host.set({ page: 'nextSteps' });
    });
    act(() => {
      host.set({ page: 'layout' });
    });
    expect(checked()).toEqual(['Performance']);
  });

  it('Down and Up select the adjacent option and wrap', () => {
    const host = setup({ page: 'layout' });
    press('ArrowDown');
    expect(checked()).toEqual(['Performance']);
    press('ArrowDown');
    expect(checked()).toEqual(['Balanced']);
    press('ArrowUp');
    expect(checked()).toEqual(['Performance']);
    press('ArrowUp');
    expect(checked()).toEqual(['Balanced']);
    expect(host.calls).toEqual([]);
  });

  it('moves from the focused option when one has the focus', () => {
    setup({ page: 'layout' });
    radio('Performance').focus();
    press('ArrowUp', {}, radio('Performance'));
    expect(checked()).toEqual(['Balanced']);
    press('ArrowDown', {}, radio('Performance'));
    expect(checked()).toEqual(['Balanced']);
  });

  it('Space selects the focused option; focus and Tab select nothing', () => {
    setup({ page: 'layout' });
    radio('Performance').focus();
    expect(checked()).toEqual(['Balanced']);
    press('Tab', {}, radio('Performance'));
    expect(checked()).toEqual(['Balanced']);
    press(' ', {}, radio('Performance'));
    expect(checked()).toEqual(['Performance']);
  });

  it('takes no initial focus, so Enter presses Next at once', () => {
    const host = setup({ page: 'layout' });
    expect(radios().includes(document.activeElement as HTMLButtonElement)).toBe(false);
    press('Enter');
    expect(host.calls).toEqual(['chooseLayout:balanced']);
  });

  it('Enter presses Next with the chosen option, Escape presses Back', () => {
    const host = setup({ page: 'layout' });
    press('ArrowDown');
    press('Enter');
    press('Escape');
    expect(host.calls).toEqual(['chooseLayout:performance', 'back']);
  });

  it('the options are tab stops in the order options, Next, Back (Mac :142-155)', () => {
    setup({ page: 'layout' });
    const order = [...radios(), button('Next'), button('Back')];
    for (const control of order) expect(control.tabIndex).toBe(0);
    const positions = order.map((el) => el);
    for (let i = 1; i < positions.length; i++) {
      expect(
        positions[i - 1]!.compareDocumentPosition(positions[i]!) & Node.DOCUMENT_POSITION_FOLLOWING,
      ).toBeTruthy();
    }
  });

  it('is off while the client is busy: buttons, keys and arrows', () => {
    const host = setup({ page: 'layout', busy: true });
    expect((button('Next') as HTMLButtonElement).disabled).toBe(true);
    expect((button('Back') as HTMLButtonElement).disabled).toBe(true);
    press('Enter');
    press('Escape');
    press('ArrowDown');
    expect(checked()).toEqual(['Balanced']);
    expect(host.calls).toEqual([]);
  });

  it('the keys do not reach the page after it changes', () => {
    const host = setup({ page: 'layout' });
    act(() => {
      host.set({ page: 'setName' });
    });
    press('ArrowDown');
    press('Escape');
    expect(host.calls).toEqual([]);
  });
});

// Mac Welcome/SetNameViewController.swift and
// Login/LoginViewController.swift:188-214.
describe('the nickname page and the signing-in page are laid out as Mac\u2019s', () => {
  const field = () => screen.getByRole<HTMLInputElement>('textbox', { name: 'Your name' });
  const next = () => button('Next') as HTMLButtonElement;

  it('has Next as its only button, the gradient capsule, after the field and its error', () => {
    setup({ page: 'setName', prefilledName: '' });
    expect(inPage().getAllByRole('button')).toEqual([next()]);
    expect(next().classList.contains('primary')).toBe(true);
    fireEvent.click(next());
    const error = screen.getByRole('alert');
    // :122-126: the error is under the field.
    expect(field().compareDocumentPosition(error) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(error.compareDocumentPosition(next()) & Node.DOCUMENT_POSITION_FOLLOWING).toBeTruthy();
    expect(error.classList.contains('error')).toBe(true);
  });

  // Mac's indicator is a view of its own over Next (:128-132), so it is not
  // dimmed with the button that saving switches off.
  it('shows the small spinner over Next, not in it, only while the client saves (:85-92, :128-132)', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    const spinner = () => document.querySelector('.page.nickname .spinner');
    expect(spinner()).toBeNull();
    act(() => {
      host.set({ nameStatus: 'saving' });
    });
    expect(spinner()).not.toBeNull();
    expect(spinner()?.getAttribute('aria-hidden')).toBe('true');
    expect(next().contains(spinner())).toBe(false);
    expect(next().textContent).toBe('Next');
    act(() => {
      host.set({ nameStatus: 'idle' });
    });
    expect(spinner()).toBeNull();
  });

  it('draws the failed sign-in\u2019s way back as Mac\u2019s outlined capsule, not a link', () => {
    setup({ page: 'signingIn', signInFailed: true });
    const retry = button('Go back and try again');
    expect(retry.classList.contains('retry')).toBe(true);
    expect(retry.classList.contains('linkbutton')).toBe(false);
  });
});

describe('Enter and Escape on the nickname page and the signing-in page', () => {
  const press = (key: string, init: KeyboardEventInit = {}, target: Element = document.body) =>
    fireEvent.keyDown(target, { key, ...init });
  const field = () => screen.getByRole<HTMLInputElement>('textbox', { name: 'Your name' });

  it('on the nickname page: Enter presses Next, Escape does nothing (no footer left button)', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    press('Escape');
    expect(host.calls).toEqual([]);
    press('Enter');
    expect(host.calls).toEqual(['submitName:Ann']);
  });

  it('on the nickname page: Enter in the field sends the name once', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann' });
    press('Enter', {}, field());
    expect(host.calls).toEqual(['submitName:Ann']);
  });

  it('on the nickname page: Enter does nothing while the client saves', () => {
    const host = setup({ page: 'setName', prefilledName: 'Ann', nameStatus: 'saving' });
    press('Enter');
    expect(host.calls).toEqual([]);
  });

  // Mac: the waiting view's only key was "Sign in" (LoginViewController.swift
  // :101), off from the waiting phase on (:570); the retry capsule has no
  // key (:198-214).
  it('on the signing-in page: Enter and Escape do nothing, waiting or failed', () => {
    const host = setup({ page: 'signingIn' });
    press('Enter');
    press('Escape');
    act(() => {
      host.set({ signInFailed: true });
    });
    press('Enter');
    press('Escape');
    expect(host.calls.filter((call) => !call.startsWith('setLoginArea'))).toEqual([]);
  });
});

// Mac GuestPrivacyConfirmationViewController.swift:380-385 and
// NextStepViewController.swift:352-358: while the consent is being saved the
// left button is off too.
describe('while the client saves the consent', () => {
  it('the guest page\u2019s "Sign in instead" is off', () => {
    const host = setup({ page: 'guestPrivacy', busy: true });
    const instead = button('Sign in instead') as HTMLButtonElement;
    expect(instead.disabled).toBe(true);
    fireEvent.click(instead);
    expect(host.calls).toEqual([]);
    act(() => {
      host.set({ busy: false });
    });
    expect(instead.disabled).toBe(false);
  });

  it('the last page\u2019s Back is off and Escape does not press it', () => {
    const host = setup({ page: 'nextSteps', busy: true });
    expect((button('Back') as HTMLButtonElement).disabled).toBe(true);
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(host.calls).toEqual([]);
    act(() => {
      host.set({ busy: false });
    });
    fireEvent.keyDown(document.body, { key: 'Escape' });
    expect(host.calls).toEqual(['back']);
  });
});

// Mac's window has no title bar of its own: the
// page fills it and the window's buttons stand over the page's top corner
// (OnboardingWindowController.swift:133-140, .fullSizeContentView with a
// transparent, hidden title bar). Linux keeps one close button, which the
// page draws, and the strip where Mac's title bar is moves the window.
describe('the window frame the page draws', () => {
  const pages = ['login', 'guestPrivacy', 'signingIn', 'setName', 'layout', 'nextSteps'] as const;

  it('has one close button on every page, the user\u2019s close', () => {
    for (const page of pages) {
      const host = setup({ page });
      const close = screen.getAllByRole('button', { name: 'Close' });
      expect(close).toHaveLength(1);
      fireEvent.click(close[0]!);
      // The signing-in page reports its area first (useLoginArea).
      expect(host.calls.filter((call) => !call.startsWith('setLoginArea'))).toEqual(['close']);
      cleanup();
    }
  });

  it('stays on while the client is busy', () => {
    setup({ page: 'nextSteps', busy: true });
    expect((button('Close') as HTMLButtonElement).disabled).toBe(false);
  });

  it('puts it where the desktop\u2019s layout puts close, the right when it is not known', () => {
    setup();
    expect(button('Close').closest('[data-side]')?.getAttribute('data-side')).toBe('trailing');
    cleanup();
    setup({ closeButton: 'leading' });
    expect(button('Close').closest('[data-side]')?.getAttribute('data-side')).toBe('leading');
  });

  it('is outside the scaled design box, so it keeps its size at every scale', () => {
    setup();
    expect(button('Close').closest('[data-testid=stage]')).toBeNull();
    expect(screen.getByTestId('drag-strip').closest('[data-testid=stage]')).toBeNull();
  });

  it('declares the strip along the top edge as the drag area', () => {
    setup();
    expect(screen.getByTestId('drag-strip')).toBeTruthy();
  });

  it('draws neither with the system\u2019s frame, whose own button closes the window', () => {
    setup({ closeButton: 'none' });
    expect(screen.queryByRole('button', { name: 'Close' })).toBeNull();
    expect(screen.queryByTestId('drag-strip')).toBeNull();
  });

  it('takes Enter on the focused button, as the page\u2019s other buttons do', () => {
    const host = setup({ page: 'guestPrivacy' });
    const close = button('Close');
    close.focus();
    expect(document.activeElement).toBe(close);
    // A focused button takes its own Enter: the page's Enter (the primary
    // button) leaves it alone.
    const enter = new KeyboardEvent('keydown', { key: 'Enter', bubbles: true, cancelable: true });
    close.dispatchEvent(enter);
    expect(enter.defaultPrevented).toBe(false);
    expect(host.calls).toEqual([]);
  });
});
