// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// ESLint for the Phi Linux shell page. Type-aware rules on (typescript-eslint
// strict + stylistic), React hooks and compiler rules, accessibility, and a
// few project guardrails for a chrome:// WebUI page: its CSP forbids eval and
// inline script, Trusted Types forbids HTML string sinks, and every byte of
// state and network goes through the client over the bridge.
import js from '@eslint/js';
import { defineConfig } from 'eslint/config';
import prettier from 'eslint-config-prettier';
import jsxA11y from 'eslint-plugin-jsx-a11y';
import reactHooks from 'eslint-plugin-react-hooks';
import reactRefresh from 'eslint-plugin-react-refresh';
import globals from 'globals';
import tseslint from 'typescript-eslint';

const htmlSinks = [
  {
    selector: "JSXAttribute[name.name='dangerouslySetInnerHTML']",
    message: 'Trusted Types forbids HTML strings. Build the DOM with JSX.',
  },
  {
    selector:
      'AssignmentExpression > MemberExpression.left[property.name=/^(innerHTML|outerHTML)$/]',
    message: 'Trusted Types forbids HTML strings. Build the DOM with JSX.',
  },
  {
    selector: "CallExpression[callee.property.name='insertAdjacentHTML']",
    message: 'Trusted Types forbids HTML strings. Build the DOM with JSX.',
  },
  {
    // document.write only: other objects have a write() too (streams,
    // clipboard). A Document under another name is caught by
    // @typescript-eslint/no-deprecated.
    selector:
      'CallExpression[callee.property.name=/^(write|writeln)$/]:matches([callee.object.name="document"], [callee.object.property.name="document"])',
    message: 'Trusted Types forbids HTML strings. Build the DOM with JSX.',
  },
];

// chrome.* and window.phiShell are the two ends of the bridge: member
// access (chrome.send, window.chrome, window['phiShell']) and destructuring
// (const { phiShell } = window).
const bridgeOnly = {
  selector: [
    "MemberExpression[object.name='chrome']",
    'MemberExpression[property.name=/^(chrome|phiShell)$/]',
    'MemberExpression[property.value=/^(chrome|phiShell)$/]',
    'ObjectPattern > Property[key.name=/^(chrome|phiShell)$/]',
    'ObjectPattern > Property[key.value=/^(chrome|phiShell)$/]',
  ].join(', '),
  message: 'Only src/bridge talks to chrome.* and window.phiShell; import the bridge instead.',
};

// The page directories whose texts come from the catalogs (i18n/README.md):
// no text written in their code. Each page that is converted adds its
// directory here.
const i18nDirs = [
  'src/app',
  'src/about',
  'src/downloads',
  'src/history',
  'src/onboarding',
  'src/overlay',
  'src/peek',
  'src/settings',
];

// Text a reader sees, written as a literal: JSX text with a letter, and a
// string or template literal with a letter shown as a JSX child or given to
// an attribute a reader or a screen reader gets, directly or as an operand
// of ??, ||, && or ? : (two levels deep). A literal inside a call, such as
// the key given to t(), is not shown.
const textAttribute = 'JSXAttribute[name.name=/^(aria-label|title|placeholder|alt)$/]';
const textLiterals = [
  'Literal[value=/[A-Za-z]/]',
  'TemplateLiteral:has(TemplateElement[value.raw=/[A-Za-z]/])',
];
const choice = ':matches(LogicalExpression, ConditionalExpression)';
const shownAt = [
  ':matches(JSXElement, JSXFragment) > JSXExpressionContainer',
  `${textAttribute} > JSXExpressionContainer`,
].flatMap((at) => [at, `${at} > ${choice}`, `${at} > ${choice} > ${choice}`]);
const literalText = {
  selector: [
    'JSXText[value=/[A-Za-z]/]',
    `${textAttribute} > Literal[value=/[A-Za-z]/]`,
    ...shownAt.flatMap((at) => textLiterals.map((literal) => `${at} > ${literal}`)),
  ].join(', '),
  message: "Page texts live in the catalogs: use t() of the page's i18n.ts (i18n/README.md).",
};

export default defineConfig(
  {
    ignores: [
      'dist',
      'node_modules',
      'coverage',
      'src/app/phi-icons.generated.ts',
      'src/app/emoji-catalog.generated.ts',
    ],
  },
  js.configs.recommended,
  tseslint.configs.strictTypeChecked,
  tseslint.configs.stylisticTypeChecked,
  {
    languageOptions: {
      parserOptions: {
        projectService: true,
        tsconfigRootDir: import.meta.dirname,
      },
    },
  },
  // Config files are plain JS over untyped plugins: lint them without types.
  { files: ['**/*.js'], extends: [tseslint.configs.disableTypeChecked] },
  {
    files: ['src/**/*.{ts,tsx}'],
    languageOptions: { globals: globals.browser },
    plugins: { 'react-refresh': reactRefresh },
    extends: [reactHooks.configs.flat['recommended-latest'], jsxA11y.flatConfigs.strict],
    rules: {
      'react-refresh/only-export-components': ['error', { allowConstantExport: true }],
      'no-eval': 'error',
      'no-new-func': 'error',
      'no-restricted-syntax': ['error', ...htmlSinks, bridgeOnly],
      'no-restricted-globals': [
        'error',
        ...['fetch', 'XMLHttpRequest', 'WebSocket', 'EventSource'].map((name) => ({
          name,
          message: 'The shell page has no network of its own; ask the client over the bridge.',
        })),
        ...['localStorage', 'sessionStorage', 'indexedDB'].map((name) => ({
          name,
          message: 'State lives in the client; read and change it over the bridge.',
        })),
      ],
      '@typescript-eslint/switch-exhaustiveness-check': 'error',
      '@typescript-eslint/consistent-type-imports': 'error',
      eqeqeq: ['error', 'always'],
    },
  },
  {
    files: i18nDirs.map((dir) => `${dir}/**/*.{ts,tsx}`),
    ignores: ['**/*.test.{ts,tsx}'],
    rules: { 'no-restricted-syntax': ['error', ...htmlSinks, bridgeOnly, literalText] },
  },
  {
    files: ['src/bridge/**/*.ts'],
    rules: { 'no-restricted-syntax': ['error', ...htmlSinks] },
  },
  {
    files: ['**/*.test.{ts,tsx}'],
    rules: { '@typescript-eslint/no-non-null-assertion': 'off' },
  },
  prettier,
);
