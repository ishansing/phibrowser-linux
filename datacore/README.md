# datacore: the host side of phi-data-core

The code a native client needs to talk to phi-data-core (the data core, a
Rust library with a C interface, `phi_core.h`) that does not depend on the
client: the host message codec now; the runtime adapter, the read model and
the sync host layer later. It touches no thread, network, file or key store
of its own; a platform gives those through interfaces.

The directory is written to be shared by every desktop client. It is kept
here while it changes with every step and moves, as a whole and unchanged,
into the shared core (`phi-client-core`, a directory of the same name) when
another client adopts it.

## The include rule

Code under `datacore/` includes only:

- standard C++ headers (`<vector>`, `<string_view>`: no directory, no
  extension);
- its own files, from the repository root (`"datacore/codec/wire.h"`),
  generated ones included;
- the data core's `phi_core.h`.

Nothing in this directory names linux, in a path or in a line. <!-- the include rule -->
`tools/check_datacore_includes.py` enforces both, as the item
`datacore-includes` of `build-client.py --check-fast`.

## The codec (`codec/`)

`tools/gen_host_codec.py` reads the pinned `include/phi_host.proto` of the
data core (the client's lock names it and checks its digest) and writes C++
structs with `Encode` / `Decode` for every message and enum of it:
`host_v1.h` and `host_v1.cc`, and for the tests a table of the data core's
reference cases (`host_v1_corpus.{h,cc}`). It has its own parser of the
proto3 subset the schema uses and fails on anything else. The output is
written at build time into the build directory, never committed, and
rewritten only when it changes.

`codec/wire.{h,cc}` hold the wire primitives, written by hand after the data
core's own codec (`crates/phi-runtime/src/host/wire.rs`): the same limits
and the same refusals (an unknown field or enum value, a wire type the schema
does not use, a value out of range, invalid UTF-8, a nesting deeper than 16,
a message over 16 MiB), and the same byte form when encoding.

Run `python3 datacore/tools/gen_host_codec_test.py` for the generator's
tests; the C++ tests are the client's `datacore_codec_unittest.cc`.

## The runtime (`runtime/`)

The runtime adapter kernel: `Mount` opens one account through a `CoreApi`
(the data core's C calls, one method each, with the messages as bytes;
`phi_core_api.cc` is the real one and the only file here that includes
`phi_core.h`, `fake_core_api.cc` a scripted one for the unit tests only),
and `PumpOnce` takes one event at a time and hands it to an `EventSink`
(`events.h`) or, for an effect, to the platform's handler of its family
(`effects.h`), answering an effect nobody handles with the refusing form
of the schema. It starts no thread, takes no lock (one atomic flag keeps
`PumpOnce` and `JoinClose` apart: a try, never a wait), reads no clock, file or
random source, and names no time of its own: the platform gives the
thread that pumps and every wait and deadline. `tools/check_datacore_includes.py`
refuses a thread, lock, clock, random, file or stream header or name here.
The unit tests are `client/test/datacore_runtime_unittest.cc` (the fake)
and `data_core_runtime_unittest.cc` (one account on the real core).

## The read model (`model/`)

The host's cache of what the data core reads, family by family (PROFILES,
SPACES, PINS, BOOKMARKS, RULES, SETTINGS: `phi_host.proto` Family). Each
family has a view file (`*_view.{h,cc}`): an immutable view in the core's
own terms (owners are `OwnerKey`, never a client's words) built from the
family's snapshot by `FromSnapshot`, which also settles what the proto
leaves to the host (a Pin pair's order, a bookmark tree as a pre-order, a
rule's index in its group). `read_model.{h,cc}` reads every family once
(`Begin`), again when the core's `Changed` names it, in rounds without a
timer: changes during a round make one more round, a round's views are
installed together and its listener hears once which differ. It is held to
the runtime's rule: no thread, lock, clock or file; the host gives the
submit function and calls it on one thread. The unit tests are the client's
`datacore_model_unittest.cc`.

## The sync host layer (`sync/`)

What the data core's sync asks of the host, kept apart from the platform.
`ports.h` names what a platform gives: a `SyncSequence` (tasks run one
at a time, in their order, never inside `Post`), an `HttpPort` that sends one request of the core to the sync host
with the account's token and its own time limits, a `StreamPort` that opens
and closes the invalidation stream's connection, and optional `SyncNotes`
for the log. `SyncRouter` is the mount's `Handlers.sync` and wraps the
host's `EventSink`: it answers the `http` effect through the port, exactly
once and never after the mount closed (a late answer is dropped), runs the
invalidation stream through `StreamPump` (`stream_pump.{h,cc}`: one
connection at most, its head answered once, its body submitted in parts of
at most 65,536 bytes one at a time, its end after the last part was taken,
the connection closed when a part is not taken, when the core closes the
stream and when the mount closes), hands the device-key and cleanup
effects to a delegate or declines them as the runtime does, and forwards
every event unchanged. It is held to the runtime's rule: no thread, lock,
clock or file; the state it keeps is touched only in tasks of the
platform's sequence, so the pump thread, the platform's I/O threads and
the host's close never meet in it. The unit tests are the client's
`datacore_sync_unittest.cc` and `datacore_sync_stream_unittest.cc`.

Secrets. The device private key crosses only through the core's secret
calls (`CoreApi::CompleteEffectSecret`, `TakeSecret`, `SubmitSecret`;
`EffectReply::AnswerSecret`, `Mount::SubmitSecret` and `TakeSecret`),
never in a message, an event, a log line or a `std::string`, and on the
host side only in a `SecretBytes` (`sync/secret.h`): move-only, its bytes
overwritten with zeros before they are freed. `KeyEffects`
(`key_effects.{h,cc}`, the router's delegate) answers `read_device_key`
and `create_device_key` from the platform's `DeviceKeyVault`: the key
when found, `device_key_missing` only when the store was read and holds
no key of 32 bytes, and nothing while the store cannot be read (the
effect waits for `RetryHeld()`, an input of the platform; no timer). The
kernel computes and generates no key: the platform does (its X25519
helper). The unit tests are the client's `datacore_sync_keys_unittest.cc`.

The sync models are pure models on the host's thread, driven like the read
model: the host gives the submit function and hands in the core's events
and every Completed. `sync_state.{h,cc}`
(`SyncStateModel`, one per mount) asks for the unlock (`UnlockSync`) at the
mount, after a finished setup, after a sign-in and once after a new token
that follows a refusal, asks for rounds (`RequestSync`) for the foreground
and for Sync Now, and keeps the view the Sync pages show: the unlock's state
and the sync report as enums, and what the pages offer. A submission the
core's mailbox refused (BUSY) is sent again at the next Completed; nothing
is retried on a timer (the core retries the unlock itself). It is held to
the runtime's rule: no thread, lock, clock or file. The reference is Mac's
data-core host (phibrowser-mac `integration/phi-data-core`). The unit tests
are the client's `datacore_sync_state_unittest.cc`.

`setup_flow.{h,cc}` (`SetupFlow`, one per opened setup) is the setup
wizard's state machine without pages or words: where the setup stands
(`InspectSetup`), new account keys with their recovery code and its
confirmation, the join of an account by its recovery code or by another
device's approval, the registration of this device and the pairing when
the account holds nothing to choose, and Cancel. It keeps one work of the
core in flight and runs the steps that follow one another without a page
as one chain. The recovery code is a secret: the code of new keys is taken
from the core right after its answer and lives only while its page shows
(overwritten, then dropped, when the page changes and when the flow ends);
a code the user types goes through the injected secret submission and is
not kept; no log line or view field carries one. The read of a request
that waits for approval is the input `Tick()`, which the waiting page
drives; the flow has no timer. When the account holds data, the pairing
pages (Profiles, Spaces, "Review and finish") show the rows of
`pairing_draft.{h,cc}` (`PairingDraft`), which the core evaluates at every
choice (`EvaluatePairing`, one at a time) and which Finish confirms
unchanged. The reference is Mac's data-core host
(`DataCoreSyncSetup.swift`). The unit tests are the client's
`datacore_setup_flow_unittest.cc` and `datacore_pairing_draft_unittest.cc`.
With a `ReplaceContext` the flow also offers "Use your account's data"
(the host's duties, then the replace record, then `ReplaceLocalData`), and
`replace_work.{h,cc}` holds the record's rules and the resume of a replace
at a mount (Mac `DataCoreReplace.swift`; tests
`datacore_setup_replace_unittest.cc`, `datacore_replace_work_unittest.cc`).

`pane_work.{h,cc}` (`PaneWork`, one per opened Sync pane of a mount that
may sync) is the pane's work with the key service: the account's device
list (`ListAccountDevices`), the requests of other devices that wait for
this device's approval (`ListJoinRequests`, only while sync is ready) and
the user's Approve / Deny on them, each decision followed by a read of the
requests and of the devices. It keeps one work of the core in flight and
the others in order, and asks for no read that already waits. A
submission the core did not take, or a failed answer, shows as the
failure and is not sent again. The pane's 3 s read is the input `Tick()`,
which the platform side drives while the pane shows; the model has no
timer. The reference is Mac's data-core host (`DataCoreSyncCleanup.swift`
`DataCoreDevicePaneWork`, `DataCoreSyncPaneView.swift`). The unit tests
are the client's `datacore_pane_work_unittest.cc`.
A cleanup of this device takes the work's turn with
`Hold()`: the reads asked before it go first, none goes while it is held,
and `Release()` after its outcome reads the devices once; the view's
`exclusive_running` holds from the hold until that read answered (Mac's
serial `work.run`, `DataCoreSyncCleanup.swift:425-434`). The cleanup
model (`cleanup_work.{h,cc}`) gives the record's pending work as
`pending_mode()` and tells a record listener when it changed.

## Upgrading the pinned core (store fixtures)

A local store must open in place with every later data core.
`client/test/data/datacore-store-<revision>/` holds the store files a
guest account had after the core of `<revision>` wrote it
through the client, and a manifest of what was read from it;
`client/test/data_core_upgrade_unittest.cc` opens each such fixture with
the linked core and checks every entry of its manifest, before and after
one more write and a reopen. The fixture's README says how it is made.

The rule: a pin bump (`datacore.lock`) adds no fixture by itself; it must
pass the upgrade test on every fixture that exists, and a fixture is
never edited or regenerated to make it pass (a failure is data that the
newer core loses: the bump stops). A fixture is added for each core
version that ships in a release package with the data core as default.
