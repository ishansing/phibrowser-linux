// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { cleanup } from '@testing-library/react';
import { afterEach } from 'vitest';

// Testing Library unmounts after each test by itself only when Vitest runs
// with globals, which this project does not; without this, one test's DOM
// leaks into the next and role queries find duplicates.
afterEach(() => {
  cleanup();
});

// jsdom has no layout and no scrollIntoView; a component that scrolls a row
// into view needs the method to exist (a test that cares replaces it).
Element.prototype.scrollIntoView = () => undefined;
