# Phi Linux shell page

The outer UI of Phi on Linux, served as `chrome://phi-shell/` by `libphi_client.so`. React, TypeScript and Vite.

This directory holds the page's sources (`index.html`, `src/`) and toolchain (the package and lock file and the TypeScript, ESLint, Prettier, Stylelint, Vite and Vitest configuration). `src/bridge/` is the only code that talks to the WebUI channel (`protocol.ts` is the page's half of the protocol described in `../protocol/README.md`, tested against `../protocol/fixtures/`); `src/app/` is the layout. The milestone 1 page is on the branch `backup/m1-2026-11-20`, for reference only. Tests are `src/**/*.test.{ts,tsx}` (`vitest.setup.ts` unmounts after each test).

```
npm ci
npm run dev        # the page in a plain browser
npm run check      # typecheck, lint, CSS lint, format, tests: must be green before a commit
npm run test:coverage  # tests with coverage; report in coverage/; src/bridge below 90% of lines or 85% of branches fails
npm run build      # dist/, embedded into libphi_client.so
npm run preview    # the production build under the WebUI content security policy
```
