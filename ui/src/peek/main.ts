// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { swallowContextMenu } from '../context-menu';
import { applyDocument } from '../shared/i18n/format';
import { createPageBridge } from '../bridge/page-bridge';
import { encodePeekMessage, parsePeekLayout } from '../bridge/peek-protocol';
import { installBackdrop } from './backdrop';
import { t } from './i18n';
import './peek.css';

applyDocument(t('linux.peek.documentTitle'));

// The page runs in chrome://phi-shell/peek.html, a page panel over the
// content area under a Peek card (Linux shell interface rules 58, 59), and
// talks to client/peek. A right press beside the card closes the Peek and
// opens no menu.
swallowContextMenu();
installBackdrop(createPageBridge(parsePeekLayout, encodePeekMessage, 'phi-peek'), document);
