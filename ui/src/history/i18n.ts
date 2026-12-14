// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The History page's texts (i18n/README.md).
import history from '../../../i18n/en/history.json';
import { makeI18n } from '../shared/i18n';

export const { t, tn, tParts, formatCount } = makeI18n(history);
