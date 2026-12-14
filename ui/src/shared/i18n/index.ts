// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

/**
 * The page texts: a page refers to a key, the English text lives in
 * i18n/en/<area>.json at the repository root (the conventions:
 * i18n/README.md). This module knows no page; each page's i18n.ts imports
 * its catalogs and exports the t / tn that makeI18n returns.
 */

/** One catalog: key -> text, as an i18n/<language>/<area>.json holds it. */
export type Catalog = Readonly<Record<string, string>>;

/** An argument of a {n} placeholder of format() and t(). */
export type Arg = string | number;

let current = 'en';

/** The language the pages show, a BCP 47 tag; 'en' at start. */
export function language(): string {
  return current;
}

/**
 * Sets the language the pages show. The one entry a language setting will
 * call; a language without a catalog shows English.
 */
export function setLanguage(tag: string): void {
  current = tag;
}

const PLACEHOLDER = /\{(\d+)\}/g;

/**
 * |template| with each {n} replaced by args[n] (a number written with
 * String); a position without an argument becomes the empty string.
 */
export function format(template: string, args: readonly Arg[]): string {
  return template.replace(PLACEHOLDER, (_match, n: string) => {
    const arg = args[Number(n)];
    return arg === undefined ? '' : String(arg);
  });
}

/**
 * The pieces of |template| in order, each a piece of text or the argument of
 * a position: for a sentence whose arguments are elements (a link inside a
 * sentence), placed where the language's word order puts them. No empty
 * piece of text; a position without an argument gives no piece.
 */
export function formatParts<T>(template: string, args: readonly T[]): (string | T)[] {
  const parts: (string | T)[] = [];
  let last = 0;
  for (const match of template.matchAll(PLACEHOLDER)) {
    if (match.index > last) parts.push(template.slice(last, match.index));
    const n = Number(match[1]);
    if (n < args.length) parts.push(args[n] as T);
    last = match.index + match[0].length;
  }
  if (last < template.length) parts.push(template.slice(last));
  return parts;
}

/** The bases of |C| that have both a .one and an .other key. */
export type PluralBase<C> = {
  [K in keyof C]: K extends `${infer B}.one` ? (`${B}.other` extends keyof C ? B : never) : never;
}[keyof C];

/** A page's lookup, typed on its English catalog. */
export interface I18n<C extends Catalog> {
  /** The text of |key| in the current language, with its {n} filled. */
  readonly t: (key: keyof C & string, ...args: Arg[]) => string;
  /**
   * The pieces of the text of |key| with |args| at their positions
   * (formatParts): for a sentence whose arguments are elements.
   */
  readonly tParts: <T>(key: keyof C & string, args: readonly T[]) => (string | T)[];
  /**
   * The .one or .other text of |base| by |count| and the current language's
   * plural rules, with its {n} filled. The count is not inserted by itself:
   * a text that shows it gets it as an argument.
   */
  readonly tn: (base: PluralBase<C>, count: number, ...args: Arg[]) => string;
  /**
   * |count| with the thousands separator of the plural rules' language, for
   * a count Mac writes with String.localizedStringWithFormat
   * (HistoryListView.swift:1037, ProfilesSettingsView.swift:344-353). Not for
   * the counts Mac writes with String(format:), which get no separator: a tab
   * group's summary, a new Space's default name, the About year.
   */
  readonly formatCount: (count: number) => string;
}

/**
 * The lookup over |english| (the page's i18n/en catalogs) and the
 * |translations| by language tag. A language without a catalog, and a key
 * a translation lacks, show English.
 */
export function makeI18n<C extends Catalog>(
  english: C,
  translations: Readonly<Record<string, Partial<Record<keyof C, string>>>> = {},
): I18n<C> {
  const lookup = (key: keyof C & string): string => {
    const translated = translations[current]?.[key];
    return translated ?? english[key] ?? key;
  };
  const pluralLanguage = () => (translations[current] ? current : 'en');
  return {
    t: (key, ...args) => format(lookup(key), args),
    tParts: (key, args) => formatParts(lookup(key), args),
    tn: (base, count, ...args) => {
      const category = new Intl.PluralRules(pluralLanguage()).select(count);
      const suffix = category === 'one' ? 'one' : 'other';
      return format(lookup(`${base}.${suffix}` as keyof C & string), args);
    },
    formatCount: (count) => new Intl.NumberFormat(pluralLanguage()).format(count),
  };
}
