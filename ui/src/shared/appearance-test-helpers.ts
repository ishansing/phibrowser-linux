// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// What a stylesheet of the page gives an element, for a system that is light
// or dark. jsdom computes neither custom properties through var() nor
// light-dark(), so tests of the two looks resolve the sheet's text here. It
// knows what these sheets use: plain rules in document order (a later one
// wins), `@media (prefers-color-scheme: dark)`, `color-scheme`, var() and
// light-dark(). Specificity is not computed: a rule that must win comes later.

export type Appearance = 'light' | 'dark';

interface Rule {
  readonly selectors: string;
  readonly declarations: ReadonlyMap<string, string>;
  /** Inside `@media (prefers-color-scheme: dark)`. */
  readonly systemDark: boolean;
}

/** The end of the block opened just before `from`. */
function blockEnd(css: string, from: number): number {
  let depth = 1;
  for (let at = from; at < css.length; at += 1) {
    if (css[at] === '{') depth += 1;
    if (css[at] === '}') depth -= 1;
    if (depth === 0) return at;
  }
  throw new Error('an unclosed block');
}

function declarationsOf(body: string): Map<string, string> {
  const found = new Map<string, string>();
  for (const part of body.split(';')) {
    const colon = part.indexOf(':');
    if (colon < 0) continue;
    found.set(
      part.slice(0, colon).trim(),
      part
        .slice(colon + 1)
        .trim()
        .replace(/\s+/g, ' '),
    );
  }
  return found;
}

function parseRules(css: string, systemDark = false): Rule[] {
  const rules: Rule[] = [];
  let at = 0;
  for (;;) {
    const open = css.indexOf('{', at);
    if (open < 0) return rules;
    const head = css.slice(at, open).trim();
    const end = blockEnd(css, open + 1);
    const body = css.slice(open + 1, end);
    if (head.startsWith('@media')) {
      // Other media queries (motion) say nothing about colours.
      if (head.includes('prefers-color-scheme: dark')) rules.push(...parseRules(body, true));
    } else if (!head.startsWith('@')) {
      rules.push({ selectors: head, declarations: declarationsOf(body), systemDark });
    }
    at = end + 1;
  }
}

function matches(element: Element, selectors: string): boolean {
  try {
    return element.matches(selectors);
  } catch {
    // A pseudo element jsdom does not know matches no element.
    return false;
  }
}

/** The declared value of `property` on `element` itself, the last rule's. */
function declared(
  rules: readonly Rule[],
  element: Element,
  property: string,
  system: Appearance,
): string | undefined {
  let value: string | undefined;
  for (const rule of rules) {
    if (rule.systemDark && system !== 'dark') continue;
    if (!matches(element, rule.selectors)) continue;
    value = rule.declarations.get(property) ?? value;
  }
  return value;
}

/** `declared`, or what the element inherits: an inline custom property wins over the sheet. */
function inherited(
  rules: readonly Rule[],
  element: Element,
  property: string,
  system: Appearance,
): string | undefined {
  for (let node: Element | null = element; node; node = node.parentElement) {
    const inline = (node as HTMLElement).style.getPropertyValue(property);
    const value = inline !== '' ? inline : declared(rules, node, property, system);
    if (value !== undefined) return value;
  }
  return undefined;
}

/** The arguments of the function call whose "(" is just before `from`, split at the top level. */
function callArguments(text: string, from: number): { args: string[]; end: number } {
  const args: string[] = [];
  let depth = 0;
  let start = from;
  for (let at = from; at < text.length; at += 1) {
    const char = text[at];
    if (char === '(') depth += 1;
    else if (char === ',' && depth === 0) {
      args.push(text.slice(start, at).trim());
      start = at + 1;
    } else if (char === ')') {
      if (depth === 0) {
        args.push(text.slice(start, at).trim());
        return { args, end: at + 1 };
      }
      depth -= 1;
    }
  }
  throw new Error(`an unclosed call in ${text}`);
}

function replaceCalls(
  value: string,
  name: string,
  replacement: (args: string[]) => string,
): string {
  let result = value;
  for (;;) {
    const at = result.indexOf(`${name}(`);
    if (at < 0) return result;
    const { args, end } = callArguments(result, at + name.length + 1);
    result = result.slice(0, at) + replacement(args) + result.slice(end);
  }
}

/** The appearance `element` is drawn in: its `color-scheme`, or the system's. */
export function usedAppearance(css: string, element: Element, system: Appearance): Appearance {
  const scheme = inherited(parseRules(stripComments(css)), element, 'color-scheme', system);
  if (scheme === 'dark' || scheme === 'light') return scheme;
  return scheme === 'light dark' ? system : 'light';
}

function stripComments(css: string): string {
  return css.replace(/\/\*[\s\S]*?\*\//g, '');
}

/**
 * The value `property` (a custom property or one declared by a rule matching
 * `element`) comes to: var() followed, light-dark() picked by the element's
 * appearance.
 */
export function styleValue(
  css: string,
  element: Element,
  property: string,
  system: Appearance,
): string {
  const rules = parseRules(stripComments(css));
  const appearance = usedAppearance(css, element, system);
  const expand = (value: string): string =>
    replaceCalls(value, 'var', ([name = '', ...fallback]) => {
      const found = inherited(rules, element, name, system);
      if (found !== undefined) return expand(found);
      return expand(fallback.join(', '));
    });
  const raw = property.startsWith('--')
    ? inherited(rules, element, property, system)
    : declared(rules, element, property, system);
  if (raw === undefined) throw new Error(`no ${property} on ${element.tagName}`);
  return replaceCalls(expand(raw), 'light-dark', ([light = '', dark = '']) =>
    appearance === 'light' ? light : dark,
  );
}

/** The custom properties the sheet declares on `:root`, in order, each once. */
export function rootTokens(css: string): string[] {
  const names = parseRules(stripComments(css))
    .filter((rule) => rule.selectors === ':root')
    .flatMap((rule) => [...rule.declarations.keys()])
    .filter((name) => name.startsWith('--'));
  return [...new Set(names)];
}
