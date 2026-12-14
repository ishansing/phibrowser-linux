// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Stylelint for the Phi Linux shell page: the standard config, which reports
// unknown properties and values that do not match a property's grammar.
// `app-region` is Chromium's own property (the window's drag band); stylelint
// knows its name but not its values, so its grammar is given here as Blink
// parses it (css_parser_fast_paths.cc), and a misspelled value is reported.
export default {
  extends: ['stylelint-config-standard'],
  languageOptions: {
    syntax: { properties: { 'app-region': 'drag | no-drag | none' } },
  },
};
