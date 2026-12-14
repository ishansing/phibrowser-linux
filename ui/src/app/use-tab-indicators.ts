// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useSyncExternalStore } from 'react';
import { type ClientStore, DEFAULT_TAB_INDICATORS, type TabIndicatorsState } from '../bridge';

/**
 * The two Advanced switches the sidebar follows: the
 * client's `tab_indicators` slice, Mac's defaults until it has sent one.
 */
export function useTabIndicators(client: ClientStore): TabIndicatorsState {
  return useSyncExternalStore(
    client.subscribe,
    () => client.getState().tab_indicators ?? DEFAULT_TAB_INDICATORS,
  );
}
