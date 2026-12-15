# Data core store fixture: 823f8e2

The `dataCore/` directory of a guest account as the data core of
phi-data-core `823f8e2a0913a0deb2afed8c601719638108fa81` (0.5.0, ABI 1.66,
data schema 13) wrote it, and `manifest.json`, what the client and the core
read from it right after it was written. How the test uses it, and the rule
that a fixture is never edited or regenerated to make a newer core pass, are
in `../datacore-store-580d488/README.md` and `datacore/README.md`.

## What it holds

What `datacore-store-580d488` holds, and two things more:

- Alpha's palette also has the Mac's versioned encoding (`mac_json`), which
  the core keeps beside the compact fields since ABI 1.65;
- a split bookmark of four panes, stacked (`panes` and `layout` in the
  manifest), at the top level of Alpha.

The palette and the theme are written with the core's own commands beside
the client's source (the client writes no palette). The store holds no key,
no secret, no path and nothing of the machine: the guest account id, random
ids and wall-clock times.

## How to regenerate

As `../datacore-store-580d488/README.md` says, with `datacore.lock` at this
revision and this directory's name. Ids are random: a regenerated fixture
has other ids and another manifest.
