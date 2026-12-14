# Data core store fixture: 580d488

The `dataCore/` directory of a guest account as the data core of
phi-data-core `580d488dd41ceb1126e48f1d0bc0267ff8430832` (0.3.0, ABI 1.64,
data schema 13) wrote it, and `manifest.json`, what the client and the core
read from it right after it was written. `client/test/data_core_upgrade_unittest.cc`
(`DataCoreUpgradeTest.EveryFixtureOpensWithAllItHolds`) opens a copy of it
with the core the client links now and checks that everything in the
manifest is still there, before and after one more bookmark is written and
the store is opened again (a local store must upgrade in place in every
later version).

## What it holds

Written through the client's data-core source (`OpenCoreSpaceSource` with
`PHI_LINUX_DATA_CORE=1`), except the theme and the palette, which the
client does not send to the core (they are the core's `SetSpaceTheme` and
`SetSpacePresentation`, submitted beside the source):

- three Spaces: the default Space, Alpha (profile Default) and Beta
  (profile Work);
- Alpha: the pinned theme `ocean` and a linked palette (hue 0.625,
  saturation 0.5, brightness 0.75, ANALOGOUS);
- bookmarks in folders: Alpha has the folder Reading with a bookmark and
  the nested folder Nested with one, and a top-level bookmark; Beta has
  the folder Tools with one bookmark;
- pinned records written in the Profile scope, then the scope changed to
  Space (which copies them; the Profile rows stay in the store), and one
  record of the Space scope only;
- two URL rules, one for each Space (one with a path prefix and "ask");
- a profile deletion: `Profile 9` was deleted through the core (the
  framework took it), so the store has the completed `delete_profile`
  effect and no row of that profile.

`manifest.json` lists the ids, titles, URLs, the profile rows, the
appearances and the counts. The store holds no key, no secret, no path
and nothing of the machine: the guest account id, a random store UUID and
a wall-clock high-water mark.

## How to regenerate

Only with the core of the revision in the directory's name (a fixture of
another core is a new directory). With `datacore.lock` at that revision:

    python3 build-client.py --test   # builds out/x64/phi_client_tests
    mkdir -p client/test/data/datacore-store-<revision>
    PHI_DATACORE_FIXTURE_OUT=$PWD/client/test/data/datacore-store-<revision> \
      out/x64/phi_client_tests --gtest_also_run_disabled_tests \
      --gtest_filter='DataCoreUpgradeTest.DISABLED_WriteFixture'

then write this README for it. Ids are random: a regenerated fixture has
other ids and another manifest.

## The rule

Every later pin bump adds no fixture by itself: it must pass the upgrade
test on every fixture that exists. A fixture is added for each core
version that ships in a release package with the data core as default. A
fixture is never edited or regenerated to make a newer core pass: a
failure means the newer core loses data, and the bump stops there.
