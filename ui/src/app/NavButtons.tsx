// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { RefObject } from 'react';
import type { ClientStore } from '../bridge';
import { MoreButton } from './MoreButton';
import { NavigationButtons } from './NavigationButtons';

/**
 * The head row's buttons in Performance after the sidebar toggle: the app
 * menu button, then back, forward and reload.
 */
export function NavButtons({
  client,
  footerDownloads,
}: {
  readonly client: ClientStore;
  /** The sidebar footer's downloads button, the downloads popup's anchor while it is there. */
  readonly footerDownloads?: RefObject<HTMLButtonElement | null>;
}) {
  return (
    <>
      <MoreButton client={client} footerDownloads={footerDownloads} />
      <NavigationButtons client={client} />
    </>
  );
}
