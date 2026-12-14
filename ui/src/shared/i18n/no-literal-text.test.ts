// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The lint rule of eslint.config.js that keeps texts out of the code of a
// converted page directory (i18n/README.md), linted through the real
// configuration.
import { ESLint } from 'eslint';
import { beforeAll, describe, expect, it } from 'vitest';

// ui/, where eslint.config.js is.
const ui = decodeURI(import.meta.url).replace(/^file:\/\/|src\/shared\/i18n\/[^/]+$/g, '');
const eslint = new ESLint({ cwd: ui, overrideConfigFile: `${ui}eslint.config.js` });

// The type-aware parser takes only files of the TypeScript project, so the
// code is linted under the path of a file that exists; a parse error fails
// the test instead of passing on nothing linted.
async function messages(path: string, code: string): Promise<string[]> {
  const [result] = await eslint.lintText(code, { filePath: path });
  const fatal = (result?.messages ?? []).filter((m) => m.fatal);
  expect(fatal.map((m) => m.message)).toEqual([]);
  return (result?.messages ?? [])
    .filter((m) => m.ruleId === 'no-restricted-syntax')
    .map((m) => m.message);
}

const HEADER = "import { t } from './i18n';\n";

// The first lintText loads the TypeScript project for the type-aware rules,
// which takes several seconds under coverage and a busy host: pay it here,
// not in the first case, whose own 5 s timeout stays.
beforeAll(async () => {
  await messages('src/about/AboutApp.tsx', 'export const A = () => null;\n');
}, 60_000);

describe('literal text in a converted directory', () => {
  const page = 'src/about/AboutApp.tsx';

  it('fails on JSX text with a letter', async () => {
    const found = await messages(page, `export const A = () => <p>Unknown</p>;\n`);
    expect(found).toHaveLength(1);
    expect(found[0]).toContain('t()');
    expect(found[0]).toContain('i18n/README.md');
  });

  it('fails on a string or template literal as a JSX child', async () => {
    expect(await messages(page, "export const A = () => <p>{'Unknown'}</p>;\n")).toHaveLength(1);
    expect(await messages(page, 'export const A = () => <p>{`Unknown`}</p>;\n')).toHaveLength(1);
  });

  it('fails on a literal text chosen by ??, ||, && or ? :', async () => {
    for (const expression of [
      "name ?? 'Phi'",
      "name || 'Phi'",
      "name && 'Phi'",
      "name ? name : 'Phi'",
      "name ? 'A' : t('about.versionLabel')",
    ]) {
      const child = `export const A = ({ name }: { name?: string }) => <p>{${expression}}</p>;\n`;
      expect(await messages(page, HEADER + child), expression).toHaveLength(1);
      const attribute = `export const A = ({ name }: { name?: string }) => <p title={${expression}} />;\n`;
      expect(await messages(page, HEADER + attribute), expression).toHaveLength(1);
    }
  });

  it('passes a literal that only decides which text is shown', async () => {
    const code =
      HEADER +
      "export const A = ({ s }: { s: string }) => <p>{s === 'open' ? t('about.versionLabel') : t('about.chromiumVersionLabel')}</p>;\n";
    expect(await messages(page, code)).toEqual([]);
  });

  it('fails on a literal text given to aria-label, title, placeholder or alt', async () => {
    for (const attribute of ['aria-label', 'title', 'placeholder']) {
      const code = `export const A = () => <input ${attribute}="Name" />;\n`;
      expect(await messages(page, code), attribute).toHaveLength(1);
      const braced = `export const A = () => <input ${attribute}={'Name'} />;\n`;
      expect(await messages(page, braced), attribute).toHaveLength(1);
      const template = `export const A = () => <input ${attribute}={\`Name\`} />;\n`;
      expect(await messages(page, template), attribute).toHaveLength(1);
    }
    expect(
      await messages(page, 'export const A = () => <img src="a.png" alt="A conch" />;\n'),
    ).toHaveLength(1);
  });

  it('passes text that comes from t()', async () => {
    const code =
      HEADER +
      "export const A = () => <p title={t('about.versionLabel')}>{t('about.versionLabel')}</p>;\n";
    expect(await messages(page, code)).toEqual([]);
  });

  it('passes JSX text and attributes without a letter', async () => {
    const code = 'export const A = () => <p aria-hidden="true" title={`${String(1)}`}> - </p>;\n';
    expect(await messages(page, code)).toEqual([]);
  });

  it('passes a decorative image\u2019s empty alt', async () => {
    expect(await messages(page, 'export const A = () => <img src="a.png" alt="" />;\n')).toEqual(
      [],
    );
  });

  it('leaves a test file of the directory alone', async () => {
    expect(
      await messages('src/about/AboutApp.test.tsx', 'export const A = () => <p>Unknown</p>;\n'),
    ).toEqual([]);
  });
});

describe('literal text outside the converted directories', () => {
  it('passes', async () => {
    expect(await messages('src/main.tsx', 'export const A = () => <p>Unknown</p>;\n')).toEqual([]);
  });
});

// The html files hold no text: a page's title is set by its entry through
// applyDocument (ui/src/shared/i18n/format.ts). The product
// name is not a text to translate (i18n/README.md rule 2) and may stay.
describe('the html files', () => {
  const html = import.meta.glob<string>('../../../*.html', {
    query: '?raw',
    import: 'default',
    eager: true,
  });

  it('are all read', () => {
    expect(Object.keys(html).length).toBeGreaterThanOrEqual(8);
  });

  it('hold no title text but the product name', () => {
    const titles = Object.entries(html).map(([path, text]) => [
      path.replace(/^.*\//, ''),
      /<title>([^<]*)<\/title>/.exec(text)?.[1] ?? null,
    ]);
    for (const [file, title] of titles) {
      expect(['', 'Phi'], `${String(file)}: <title>${String(title)}</title>`).toContain(title);
    }
  });
});
