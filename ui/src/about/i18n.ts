// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The About page's texts (i18n/README.md).
import about from '../../../i18n/en/about.json';
import { makeI18n } from '../shared/i18n';

export const { t, tn, tParts } = makeI18n(about);
