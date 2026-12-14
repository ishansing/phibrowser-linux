// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import {
  Fragment,
  useEffect,
  type RefObject,
  useId,
  useRef,
  useState,
  useSyncExternalStore,
  type SyntheticEvent,
  type ReactNode,
} from 'react';
import brand from './assets/brand.png';
import { CloseIcon } from '../app/icons';
import { LayoutPicture } from '../shared/LayoutPicture';
import {
  PRIVACY_URL,
  TERMS_URL,
  type LayoutChoice,
  type OnboardingHost,
  type OnboardingState,
} from './host';
import { checkNickname, nicknameProblemText } from './nickname';
import { DESIGN_HEIGHT, DESIGN_WIDTH, useStageLayout, type StageLayout } from './scale';
import { t, tParts } from './i18n';

interface LinkProps {
  readonly host: OnboardingHost;
  readonly url: string;
  readonly children: ReactNode;
}

/** A link of the consent text: the client opens it (Windows OnboardingOpenLink). */
function Link({ host, url, children }: LinkProps) {
  return (
    <a
      href={url}
      className="link"
      onClick={(event) => {
        event.preventDefault();
        host.openLink(url);
      }}
      onAuxClick={(event) => {
        // The middle button would open the link in the page's own window.
        event.preventDefault();
        if (event.button === 1) host.openLink(url);
      }}
    >
      {children}
    </a>
  );
}

/**
 * Mac's keys of an onboarding page: Enter
 * presses the primary button (ImportFromOtherBrowserViewController.swift
 * :1522), Escape the footer's left button (:1418). Only without modifiers,
 * not on a repeat and not while an input method composes; a button that is
 * off ignores its key (GradientBorderButton.swift:252-266: the click on a
 * disabled button does nothing). A focused link or button takes its own
 * Enter, as the browser does.
 */
function usePageKeys(
  enterButton: RefObject<HTMLButtonElement | null>,
  escapeButton?: RefObject<HTMLButtonElement | null>,
) {
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.defaultPrevented || event.repeat || event.isComposing) return;
      if (event.altKey || event.ctrlKey || event.metaKey || event.shiftKey) return;
      let target: RefObject<HTMLButtonElement | null> | undefined;
      if (event.key === 'Enter') {
        const focused = event.target instanceof Element ? event.target : null;
        if (focused?.closest('a, button')) return;
        target = enterButton;
      } else if (event.key === 'Escape') {
        target = escapeButton;
      }
      const button = target?.current;
      if (!button) return;
      event.preventDefault();
      button.click();
    };
    window.addEventListener('keydown', onKey);
    return () => {
      window.removeEventListener('keydown', onKey);
    };
  }, [enterButton, escapeButton]);
}

// The product's name, not a text to translate (as ui/src/about/AboutApp.tsx).
const APP_NAME = 'Phi';

interface ConsentProps {
  readonly host: OnboardingHost;
  readonly legalChecked: boolean;
  readonly onLegal: (checked: boolean) => void;
  readonly metricsChecked: boolean;
  readonly onMetrics: (checked: boolean) => void;
  readonly metricsLabel: string;
  /** Guest page: Terms then Privacy; last page: Privacy then Terms (Mac). */
  readonly termsFirst: boolean;
}

/** The two consent rows: the legal one is required, the metrics one is not. */
function Consent(props: ConsentProps) {
  const { host, termsFirst } = props;
  // Each page has its own sentence and link words in Mac's catalog; the
  // sentence puts the links where its language wants them (guest page:
  // GuestPrivacyConfirmationViewController.swift:18-32, last page:
  // NextStepViewController.swift:210-225).
  const privacy = (
    <Link host={host} url={PRIVACY_URL}>
      {termsFirst ? t('oobe.guestPrivacy.privacyPolicyLink') : t('oobe.nextSteps.privacyLink')}
    </Link>
  );
  const terms = (
    <Link host={host} url={TERMS_URL}>
      {termsFirst ? t('oobe.guestPrivacy.termsOfServiceLink') : t('oobe.nextSteps.termsLink')}
    </Link>
  );
  const sentence = termsFirst
    ? 'oobe.guestPrivacy.legalAgreement'
    : 'oobe.nextSteps.legalAgreement';
  return (
    <div className="consent">
      <label className="check">
        <input
          type="checkbox"
          checked={props.legalChecked}
          onChange={(event) => {
            props.onLegal(event.currentTarget.checked);
          }}
        />
        <span>
          {tParts(sentence, [privacy, terms]).map((part, index) => (
            <Fragment key={index}>{part}</Fragment>
          ))}
        </span>
      </label>
      <label className="check">
        <input
          type="checkbox"
          checked={props.metricsChecked}
          onChange={(event) => {
            props.onMetrics(event.currentTarget.checked);
          }}
        />
        <span>{props.metricsLabel}</span>
      </label>
    </div>
  );
}

interface PageProps {
  readonly host: OnboardingHost;
  readonly state: OnboardingState;
}

function LoginPage({ host, state }: PageProps) {
  const signIn = useRef<HTMLButtonElement>(null);
  // Mac LoginViewController.swift:101: "Sign in" takes Enter; nothing Escape.
  usePageKeys(signIn);
  return (
    <section className="page login" aria-labelledby="login-title">
      {/* Mac's wordmark image is the page's title (LoginViewController.swift
          :84-90; its accessible name "Phi"). */}
      <h1 id="login-title">
        <img src={brand} alt="" />
        <span className="sr-only">{APP_NAME}</span>
      </h1>
      {state.sessionMayReturn ? (
        <p className="notice" role="status">
          {t('linux.oobe.sessionMayReturn')}
        </p>
      ) : null}
      <div className="actions">
        <button
          ref={signIn}
          type="button"
          className="primary"
          onClick={() => {
            host.signIn();
          }}
        >
          {t('oobe.login.loginButton')}
        </button>
        {state.guestOffered ? (
          <button
            type="button"
            className="secondary"
            onClick={() => {
              host.enterGuestView();
            }}
          >
            {t('oobe.login.continueAsGuestButton')}
          </button>
        ) : null}
      </div>
    </section>
  );
}

/**
 * Tells the client where the embedded sign-in goes: this area of the window,
 * whenever it is laid out or resized. The sign-in is a Browser of the
 * client's, shown over the page; the page only keeps the room for it.
 */
function useLoginArea(host: OnboardingHost, enabled: boolean, fit: StageLayout) {
  const ref = useRef<HTMLDivElement>(null);
  const last = useRef<{ element: Element; key: string } | undefined>(undefined);
  // The box the browser reports is the one on screen, scaled and moved with
  // the stage; a change of the fit alone does not resize the element, so the
  // area is reported again after each one.
  useEffect(() => {
    const element = ref.current;
    if (!enabled || !element) return undefined;
    const report = () => {
      const box = element.getBoundingClientRect();
      const area = {
        x: Math.max(0, Math.round(box.left)),
        y: Math.max(0, Math.round(box.top)),
        width: Math.max(0, Math.round(box.width)),
        height: Math.max(0, Math.round(box.height)),
      };
      const key = `${String(area.x)},${String(area.y)},${String(area.width)},${String(area.height)}`;
      if (last.current?.element === element && last.current.key === key) return;
      last.current = { element, key };
      host.setLoginArea(area);
    };
    report();
    if (typeof ResizeObserver === 'undefined') return undefined;
    const observer = new ResizeObserver(report);
    observer.observe(element);
    window.addEventListener('resize', report);
    return () => {
      observer.disconnect();
      window.removeEventListener('resize', report);
    };
  }, [host, enabled, fit.scale, fit.x, fit.y]);
  return ref;
}

function SigningInPage({ host, state, fit }: PageProps & { readonly fit: StageLayout }) {
  const area = useLoginArea(host, !state.signInFailed, fit);
  return (
    <section className="page signing" aria-labelledby="signing-title">
      <h1 id="signing-title">{t('linux.oobe.login.progressTitle')}</h1>
      {/* After a failure the room for the sign-in goes; after 90 s of
          waiting it stays, as the sign-in goes on and its page
          may still arrive there (Mac :589-597 leaves the waiting view). */}
      {state.signInFailed ? null : (
        <div className="login-area" ref={area} data-testid="login-area" />
      )}
      {/* Mac LoginViewController.swift:188-214: the hint, and under it the
          way back as an outlined capsule, over the bottom of the room
          (:298-311). No key: Mac's retry button has none, and "Sign in" is
          off while the sign-in runs (:101, :570). */}
      {state.signInFailed || state.signInTimedOut ? (
        <>
          <p className="hint" role="alert">
            {t('oobe.login.failureHintPrefix')}
          </p>
          <button
            type="button"
            className="retry"
            onClick={() => {
              host.cancelSignIn();
            }}
          >
            {t('oobe.login.failureLink')}
          </button>
        </>
      ) : null}
    </section>
  );
}

/** Mac's card (NextStepViewController.swift:118-134): what the page says, a
 * divider, the consent rows. */
function Card({ guide, consent }: { readonly guide: ReactNode; readonly consent: ReactNode }) {
  return (
    <div className="card">
      <div className="card-guide">{guide}</div>
      <div className="card-divider" aria-hidden="true" />
      {consent}
    </div>
  );
}

function GuestPrivacyPage({ host, state }: PageProps) {
  const [legal, setLegal] = useState(false);
  const [metrics, setMetrics] = useState(state.metricsDefault);
  const begin = useRef<HTMLButtonElement>(null);
  // Mac: "Let's begin" takes Enter; "Sign in instead" is no footer button
  // and takes no key (GuestPrivacyConfirmationViewController.swift:278-289).
  usePageKeys(begin);
  return (
    <section className="page guest" aria-labelledby="guest-title">
      <h1 id="guest-title">{t('oobe.guestPrivacy.title')}</h1>
      <Card
        guide={
          <>
            <h2>{t('oobe.guestPrivacy.availableNow')}</h2>
            <p className="feature">
              <strong>{t('oobe.guestPrivacy.browserTitle')}</strong>
              <span>{t('oobe.guestPrivacy.browserDescription')}</span>
            </p>
          </>
        }
        consent={
          <Consent
            host={host}
            legalChecked={legal}
            onLegal={setLegal}
            metricsChecked={metrics}
            onMetrics={setMetrics}
            metricsLabel={t('oobe.guestPrivacy.metricsConsent')}
            termsFirst
          />
        }
      />
      <button
        ref={begin}
        type="button"
        className="primary"
        disabled={!legal || state.busy}
        onClick={() => {
          host.continueAsGuest(metrics, legal);
        }}
      >
        {t('oobe.guestPrivacy.beginButton')}
      </button>
      {/* Off while the consent is saved (Mac :380-385). */}
      <button
        type="button"
        className="secondary"
        disabled={state.busy}
        onClick={() => {
          host.back();
        }}
      >
        {t('oobe.guestPrivacy.signInInstead')}
      </button>
    </section>
  );
}

/** The keyring did not keep the sign-in: said, not blocking. */
function SaveFailedNotice({ state }: { readonly state: OnboardingState }) {
  if (!state.tokenSaveFailed) return null;
  return (
    <p className="notice" role="status">
      {t('linux.oobe.tokenSaveFailed')}
    </p>
  );
}

function SetNamePage({ host, state }: PageProps) {
  const inputId = useId();
  const errorId = useId();
  const [name, setName] = useState(state.prefilledName);
  const [problem, setProblem] = useState<string | undefined>(undefined);
  const saving = state.nameStatus === 'saving';
  const next = useRef<HTMLButtonElement>(null);
  const field = useRef<HTMLInputElement>(null);
  const failed = state.nameStatus === 'failed';
  // The field is disabled while the save runs and so loses the keyboard; a
  // failed save gives it back (Windows' field is never disabled and keeps it,
  // phi_onboarding_window.cc:2147-2151, :2256-2276; Mac's is only not editable
  // while loading, SetNameViewController.swift:95-108). The text and the caret
  // stay as they were.
  useEffect(() => {
    if (failed) field.current?.focus();
  }, [failed]);
  // Mac: Next is the base's nextButton, which takes Enter
  // (ImportFromOtherBrowserViewController.swift:1522); the page has no footer
  // left button, so Escape does nothing.
  usePageKeys(next);
  const shownProblem = problem ?? (failed ? t('linux.oobe.setName.saveFailed') : undefined);

  function submit(event: SyntheticEvent) {
    event.preventDefault();
    const found = checkNickname(name);
    if (found) {
      setProblem(nicknameProblemText(found));
      return;
    }
    setProblem(undefined);
    host.submitName(name);
  }

  return (
    <section className="page nickname" aria-labelledby="name-title">
      <h1 id="name-title">{t('oobe.setName.title')}</h1>
      <SaveFailedNotice state={state} />
      <form onSubmit={submit} noValidate>
        <label htmlFor={inputId} className="sr-only">
          {t('linux.oobe.setName.fieldLabel')}
        </label>
        <input
          id={inputId}
          ref={field}
          className="text"
          type="text"
          value={name}
          disabled={saving}
          aria-invalid={shownProblem !== undefined}
          aria-describedby={shownProblem === undefined ? undefined : errorId}
          onChange={(event) => {
            setName(event.currentTarget.value);
            setProblem(undefined);
          }}
        />
        <p id={errorId} className="error" role="alert">
          {shownProblem}
        </p>
        <button ref={next} type="submit" className="primary" disabled={saving}>
          {t('oobe.navigation.continueButton')}
        </button>
        {/* Mac's small spinner over the button while the name is saved, a
            view of its own, so not dimmed with the button
            (SetNameViewController.swift:85-92, :128-132). */}
        {saving ? <span className="spinner" aria-hidden="true" /> : null}
      </form>
    </section>
  );
}

/**
 * Mac's options of the layout page, in its order (LayoutSelectionViewController
 * .swift:104), without Comfortable.
 */
const LAYOUT_OPTIONS: readonly { readonly mode: LayoutChoice; readonly label: string }[] = [
  { mode: 'balanced', label: t('oobe.layoutSelection.balancedOption') },
  { mode: 'performance', label: t('oobe.layoutSelection.performanceOption') },
];

interface LayoutPageProps extends PageProps {
  /** What is selected: page state of the window, not read from the client (Mac :10). */
  readonly selected: LayoutChoice;
  readonly onSelect: (layout: LayoutChoice) => void;
}

/**
 * The layout step (Mac LayoutSelectionViewController.swift): a
 * tap only selects, Next hands the choice to the client, Back stores
 * nothing. Up and Down select the adjacent option with wrap, from the
 * focused option else the selected one (:157-179); Space on a focused
 * option selects (:219-222). No option has the focus on arrival, so Enter
 * presses Next at once.
 */
function LayoutPage({ host, state, selected, onSelect }: LayoutPageProps) {
  const next = useRef<HTMLButtonElement>(null);
  const back = useRef<HTMLButtonElement>(null);
  const group = useRef<HTMLDivElement>(null);
  usePageKeys(next, back);
  const { busy } = state;
  useEffect(() => {
    const onKey = (event: KeyboardEvent) => {
      if (event.defaultPrevented || event.isComposing || busy) return;
      if (event.altKey || event.ctrlKey || event.metaKey || event.shiftKey) return;
      if (event.key !== 'ArrowDown' && event.key !== 'ArrowUp') return;
      const focused = event.target instanceof Element ? event.target.closest('[role=radio]') : null;
      const options = [...(group.current?.querySelectorAll('[role=radio]') ?? [])];
      const from = focused ? options.indexOf(focused) : -1;
      const base = from >= 0 ? from : LAYOUT_OPTIONS.findIndex((o) => o.mode === selected);
      const step = event.key === 'ArrowDown' ? 1 : -1;
      const target = LAYOUT_OPTIONS[(base + step + LAYOUT_OPTIONS.length) % LAYOUT_OPTIONS.length];
      if (!target) return;
      event.preventDefault();
      onSelect(target.mode);
    };
    window.addEventListener('keydown', onKey);
    return () => {
      window.removeEventListener('keydown', onKey);
    };
  }, [busy, selected, onSelect]);
  return (
    <section className="page layout" aria-labelledby="layout-title">
      <h1 id="layout-title">{t('oobe.layoutSelection.title')}</h1>
      <div ref={group} className="layout-options" role="radiogroup" aria-labelledby="layout-title">
        {LAYOUT_OPTIONS.map(({ mode, label }) => (
          <button
            key={mode}
            type="button"
            role="radio"
            aria-checked={selected === mode}
            className="layout-option"
            onClick={() => {
              onSelect(mode);
            }}
            onKeyDown={(event) => {
              if (event.key === ' ' && !busy) {
                event.preventDefault();
                onSelect(mode);
              }
            }}
          >
            <span className="layout-name">{label}</span>
            <LayoutPicture mode={mode} className="layout-preview" />
            <span className="layout-mark" aria-hidden="true" />
          </button>
        ))}
      </div>
      {/* Tab walks the options, Next, Back (Mac :142-155): the DOM order. */}
      <button
        ref={next}
        type="button"
        className="primary"
        disabled={busy}
        onClick={() => {
          host.chooseLayout(selected);
        }}
      >
        {t('oobe.navigation.continueButton')}
      </button>
      <button
        ref={back}
        type="button"
        className="back"
        disabled={busy}
        onClick={() => {
          host.back();
        }}
      >
        {t('oobe.navigation.backButton')}
      </button>
    </section>
  );
}

function NextStepsPage({ host, state }: PageProps) {
  const [legal, setLegal] = useState(false);
  const [metrics, setMetrics] = useState(state.metricsDefault);
  const begin = useRef<HTMLButtonElement>(null);
  const back = useRef<HTMLButtonElement>(null);
  usePageKeys(begin, back);
  return (
    <section className="page next-steps" aria-labelledby="next-title">
      <h1 id="next-title">{t('oobe.nextSteps.title')}</h1>
      <SaveFailedNotice state={state} />
      <Card
        guide={t('oobe.nextSteps.enjoyPhi')}
        consent={
          <Consent
            host={host}
            legalChecked={legal}
            onLegal={setLegal}
            metricsChecked={metrics}
            onMetrics={setMetrics}
            metricsLabel={t('oobe.nextSteps.metricsConsent')}
            termsFirst={false}
          />
        }
      />
      {/* Off while the consent is saved, so Escape does not press it either
          (Mac NextStepViewController.swift:352-358). */}
      <button
        ref={back}
        type="button"
        className="back"
        disabled={state.busy}
        onClick={() => {
          host.back();
        }}
      >
        {t('oobe.navigation.backButton')}
      </button>
      <button
        ref={begin}
        type="button"
        className="primary"
        disabled={!legal || state.busy}
        onClick={() => {
          host.finish(metrics);
        }}
      >
        {t('oobe.nextSteps.beginButton')}
      </button>
    </section>
  );
}

/**
 * The onboarding window's page: sign in, name, layout,
 * last page; no animation, no password-manager step. The
 * client says which page is up; the guest privacy page is the login step's own second view, which the client
 * puts the page on.
 */
export function OnboardingApp({ host }: { readonly host: OnboardingHost }) {
  const state = useSyncExternalStore(host.subscribe, host.getState);
  const fit = useStageLayout();
  // Kept here, not in the page: the page is gone while the last page shows, and
  // Back returns to the choice made (Mac keeps its lazy view controller).
  const [layout, setLayout] = useState<LayoutChoice>('balanced');
  return (
    <div className={state.page === 'login' ? 'stage-viewport login-ground' : 'stage-viewport'}>
      <div
        className="stage"
        data-testid="stage"
        style={{
          width: `${String(DESIGN_WIDTH)}px`,
          height: `${String(DESIGN_HEIGHT)}px`,
          transform: `translate(${String(fit.x)}px, ${String(fit.y)}px) scale(${String(fit.scale)})`,
        }}
      >
        <Page host={host} state={state} fit={fit} layout={layout} onLayout={setLayout} />
      </div>
      <WindowFrame host={host} state={state} />
    </div>
  );
}

/**
 * What the page draws of the window's frame.
 * Mac's window has no title bar of its own: the page fills it, the window's
 * buttons stand over its top corner and the strip where the title bar would
 * be moves it (OnboardingWindowController.swift:133-140). Here: that strip
 * as the drag area and one close button, the Phi window's (WindowButtons),
 * on the side the desktop's layout puts close. Outside the scaled design box,
 * so both keep their size at every scale, as Mac's title bar does. None with
 * the system's frame.
 */
function WindowFrame({ host, state }: PageProps) {
  if (state.closeButton === 'none') return null;
  return (
    <>
      <div className="drag-strip" data-testid="drag-strip" />
      <button
        type="button"
        className="window-close"
        data-side={state.closeButton}
        aria-label={t('linux.oobe.window.closeButton')}
        onClick={() => {
          host.close();
        }}
      >
        <CloseIcon />
      </button>
    </>
  );
}

function Page({
  host,
  state,
  fit,
  layout,
  onLayout,
}: PageProps & {
  readonly fit: StageLayout;
  readonly layout: LayoutChoice;
  readonly onLayout: (layout: LayoutChoice) => void;
}) {
  switch (state.page) {
    case 'login':
      return <LoginPage host={host} state={state} />;
    case 'guestPrivacy':
      return <GuestPrivacyPage host={host} state={state} />;
    case 'signingIn':
      return <SigningInPage host={host} state={state} fit={fit} />;
    case 'setName':
      return <SetNamePage host={host} state={state} />;
    case 'layout':
      return <LayoutPage host={host} state={state} selected={layout} onSelect={onLayout} />;
    case 'nextSteps':
      return <NextStepsPage host={host} state={state} />;
  }
}
