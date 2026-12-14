// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useContext, useEffect, useState } from 'react';
import { GlobeIcon } from './icons';
import { PhiDefaultIcon } from './PhiDefaultIcon';
import { usesPhiDefaultIcon } from './phi-default-icon';
import { PageIconShell, pageIconSrc } from './page-icon-src';

/**
 * Waits before asking the client for a page icon again (ms). The client asks
 * the framework for the icon on the first request and the framework fetches
 * it in the background without a signal the page sees (a page without an
 * icon never gets one), so the page retries a few times and then keeps the
 * globe. A Linux mechanism: neither Mac nor Windows shows icons this way.
 */
const RETRY_DELAYS_MS = [300, 1000, 2500] as const;

interface PageIconProps {
  /** The page whose favicon is shown; "" shows the globe. */
  readonly url: string;
  readonly size: number;
  readonly className?: string | undefined;
}

function PageIconOf({ url, size, className = '' }: PageIconProps) {
  const [attempt, setAttempt] = useState(0);
  const [loaded, setLoaded] = useState(false);
  const [failedAt, setFailedAt] = useState<number | null>(null);
  const shell = useContext(PageIconShell);
  useEffect(() => {
    if (failedAt === null || failedAt >= RETRY_DELAYS_MS.length) return undefined;
    const timer = setTimeout(() => {
      setFailedAt(null);
      setAttempt(failedAt + 1);
    }, RETRY_DELAYS_MS[failedAt]);
    return () => {
      clearTimeout(timer);
    };
  }, [failedAt]);
  return (
    <>
      {loaded ? null : <GlobeIcon size={size} className={className} />}
      <img
        src={pageIconSrc(url, attempt, shell)}
        width={size}
        height={size}
        className={className}
        alt=""
        draggable={false}
        style={loaded ? undefined : { display: 'none' }}
        onLoad={() => {
          setLoaded(true);
        }}
        onError={() => {
          setFailedAt(attempt);
        }}
      />
    </>
  );
}

/**
 * The favicon of a page URL, the globe while there is none (and for good
 * when the framework has none). For rows that name a page and not a tab.
 */
export function PageIcon(props: PageIconProps) {
  if (usesPhiDefaultIcon(props.url)) {
    return <PhiDefaultIcon size={props.size} className={props.className ?? ''} />;
  }
  if (props.url === '') return <GlobeIcon size={props.size} className={props.className ?? ''} />;
  return <PageIconOf key={props.url} {...props} />;
}
