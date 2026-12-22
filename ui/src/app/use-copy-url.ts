// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { useEffect } from 'react';
import type { ClientStore } from '../bridge';
import { copyToClipboard } from './clipboard';

/**
 * The Copy URL shortcut (Mac PHI_COPY_URL, CommandDispatcher.swift:306-310): the client posts the address of
 * the page in front and this page writes it, whatever the layout and
 * wherever the keyboard was. The client sends no empty text; the parse drops
 * one that is.
 */
export function useCopyUrl(client: ClientStore): void {
  useEffect(
    () =>
      client.subscribeEvents((event) => {
        if (event.type === 'copy_url') copyToClipboard(event.text);
      }),
    [client],
  );
}
