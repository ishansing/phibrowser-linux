// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useContext } from 'react';
import { ForcedDark } from '../shared/forced-dark';
import dark from './assets/phi-default-favicon-dark.png';
import light from './assets/phi-default-favicon-light.png';

/**
 * Phi's default icon (Mac asset side-tab/phi-default-favicon, `.phiDefaultFavicon`,
 * a light and a dark picture; copied from phibrowser-mac, Apache-2.0 like the
 * rest of that repository): what an internal page shows where
 * another page shows its favicon. `className` is the place's own class.
 */
export function PhiDefaultIcon({
  size,
  className,
}: {
  readonly size: number;
  readonly className?: string;
}) {
  const forced = useContext(ForcedDark);
  return (
    <picture className={className ? `phi-default-icon ${className}` : 'phi-default-icon'}>
      <source media={forced ? 'all' : '(prefers-color-scheme: dark)'} srcSet={dark} />
      <img src={light} width={size} height={size} alt="" draggable={false} />
    </picture>
  );
}
