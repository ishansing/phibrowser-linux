// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { act, fireEvent, render } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { PageIcon } from './PageIcon';
import { pageIconSrc } from './page-icon-src';

const URL_A = 'https://a.example/p?q=1#f';
const ENCODED_A = 'https%3A%2F%2Fa.example%2Fp%3Fq%3D1%23f';

beforeEach(() => {
  vi.useFakeTimers();
});
afterEach(() => {
  vi.useRealTimers();
});

describe('pageIconSrc', () => {
  it('names the client resource: the window, the attempt, then the percent-encoded URL', () => {
    expect(pageIconSrc(URL_A, 0, 3)).toBe(`/pageicon/3/0/${ENCODED_A}.png`);
    expect(pageIconSrc(URL_A, 2, 3)).toBe(`/pageicon/3/2/${ENCODED_A}.png`);
    expect(pageIconSrc(URL_A, 1, 0)).toBe(`/pageicon/0/1/${ENCODED_A}.png`);
  });
});

describe('PageIcon', () => {
  it('shows the Phi default icon for an internal page and asks the client for nothing', () => {
    const { container } = render(<PageIcon url="chrome://newtab/" size={16} />);
    expect(container.querySelector('picture.phi-default-icon')).not.toBeNull();
    expect(container.querySelector('img[src^="/pageicon/"]')).toBeNull();
    expect(container.querySelector('.favicon-globe')).toBeNull();
  });

  it('shows the globe until the image has loaded, then the image', () => {
    const { container } = render(<PageIcon url={URL_A} size={16} />);
    const img = container.querySelector('img')!;
    expect(img.getAttribute('src')).toBe(pageIconSrc(URL_A, 0, 0));
    expect(container.querySelector('.favicon-globe')).not.toBeNull();
    fireEvent.load(img);
    expect(container.querySelector('.favicon-globe')).toBeNull();
    expect(container.querySelector('img')?.getAttribute('src')).toBe(pageIconSrc(URL_A, 0, 0));
  });

  it('asks again under a new name when the icon was not there yet', () => {
    const { container } = render(<PageIcon url={URL_A} size={16} />);
    fireEvent.error(container.querySelector('img')!);
    expect(container.querySelector('img')?.getAttribute('src')).toBe(pageIconSrc(URL_A, 0, 0));
    act(() => {
      vi.advanceTimersByTime(300);
    });
    expect(container.querySelector('img')?.getAttribute('src')).toBe(pageIconSrc(URL_A, 1, 0));
    expect(container.querySelector('.favicon-globe')).not.toBeNull();
    fireEvent.load(container.querySelector('img')!);
    expect(container.querySelector('.favicon-globe')).toBeNull();
  });

  it('gives up after three retries and keeps the globe', () => {
    const { container } = render(<PageIcon url={URL_A} size={16} />);
    for (const wait of [300, 1000, 2500]) {
      fireEvent.error(container.querySelector('img')!);
      act(() => {
        vi.advanceTimersByTime(wait);
      });
    }
    expect(container.querySelector('img')?.getAttribute('src')).toBe(pageIconSrc(URL_A, 3, 0));
    fireEvent.error(container.querySelector('img')!);
    act(() => {
      vi.advanceTimersByTime(60000);
    });
    expect(container.querySelector('img')?.getAttribute('src')).toBe(pageIconSrc(URL_A, 3, 0));
    expect(container.querySelector('.favicon-globe')).not.toBeNull();
  });

  it('starts over for another URL and shows only the globe for no URL', () => {
    const { container, rerender } = render(<PageIcon url={URL_A} size={16} />);
    fireEvent.error(container.querySelector('img')!);
    act(() => {
      vi.advanceTimersByTime(300);
    });
    rerender(<PageIcon url="https://b.example/" size={16} />);
    expect(container.querySelector('img')?.getAttribute('src')).toBe(
      pageIconSrc('https://b.example/', 0, 0),
    );
    rerender(<PageIcon url="" size={16} />);
    expect(container.querySelector('img')).toBeNull();
    expect(container.querySelector('.favicon-globe')).not.toBeNull();
  });

  it('does not touch state after it is gone', () => {
    const { container, unmount } = render(<PageIcon url={URL_A} size={16} />);
    fireEvent.error(container.querySelector('img')!);
    unmount();
    expect(vi.getTimerCount()).toBe(0);
  });
});
