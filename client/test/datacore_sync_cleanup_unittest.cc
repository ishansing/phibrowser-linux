// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The cleanup effects of the sync host layer: quiesce_sync,
// sync_artifacts and device_key_rotation, answered by KeyEffects (with its
// CleanupEffects) on a real runtime::Mount over a FakeCoreApi, with a fake
// sequence, cleanup record and rotation vault. The contract is the data
// core's phi_host.proto (DC = the lock's source, include/phi_host.proto:
// QuiesceSync, SyncArtifacts, DeviceKeyRotation and their answers) and
// phi_core.h (take_secret); the answers are Mac's data-core branch
// (phibrowser-mac origin/integration/phi-data-core 84ad0715,
// Sources/DataCore/DataCoreSyncCleanup.swift, DataCoreCleanupEffects) and
// the Swift binding's answer helpers (DC
// bindings/swift/Sources/PhiDataCore/AccountSession.swift). Every key here
// is a fake value.

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"
#include "datacore/runtime/fake_core_api.h"
#include "datacore/runtime/mount.h"
#include "datacore/sync/key_effects.h"
#include "datacore/sync/ports.h"
#include "datacore/sync/secret.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {
namespace {

using host_v1::DeviceKeyRotationResult;
using host_v1::DeviceKeyRotationStep;
using host_v1::Effect;
using host_v1::EffectCompletion;
using host_v1::EffectToken;
using host_v1::Encode;
using host_v1::Event;
using host_v1::SyncArtifact;
using host_v1::SyncArtifactsStep;
using runtime::CoreStatus;
using runtime::FakeCoreApi;
using runtime::Mount;
using Key = std::array<uint8_t, 32>;

constexpr uint64_t kHandle = 7;  // FakeCoreApi's default handle.
constexpr char kReference[] = "ref-1";
constexpr int64_t kEpoch = 4;
constexpr uint64_t kTicket = 21;

// A fake key (private or public): 32 bytes counting from |first|.
Key FakeKey(uint8_t first) {
  Key key{};
  for (size_t i = 0; i < key.size(); ++i) {
    key[i] = static_cast<uint8_t>(first + i);
  }
  return key;
}

std::string AsString(const Key& key) {
  return std::string(key.begin(), key.end());
}

// |key| as lowercase hexadecimal characters (phi_core.h, "Secrets": the
// handed-over device key).
std::string Hex(const Key& key) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string hex;
  for (const uint8_t byte : key) {
    hex.push_back(kDigits[byte >> 4]);
    hex.push_back(kDigits[byte & 0xf]);
  }
  return hex;
}

// What SecretBytes' test seam saw: the storage of every holder right
// before it was freed.
std::vector<std::vector<uint8_t>>& Freed() {
  static std::vector<std::vector<uint8_t>> freed;
  return freed;
}

void RecordFreed(std::span<const uint8_t> storage) {
  Freed().emplace_back(storage.begin(), storage.end());
}

bool AllZero(const std::vector<uint8_t>& bytes) {
  for (const uint8_t byte : bytes) {
    if (byte != 0) {
      return false;
    }
  }
  return true;
}

EffectToken Token(uint64_t serial) {
  EffectToken token;
  token.mount = 3;
  token.serial = serial;
  return token;
}

Effect Quiesce(uint64_t serial,
               std::string reference = kReference,
               int64_t epoch = kEpoch) {
  Effect effect;
  effect.token = Token(serial);
  auto& member = effect.kind.emplace<Effect::kQuiesceSync>();
  member.reference = std::move(reference);
  member.enrollment_epoch = epoch;
  return effect;
}

Effect Artifacts(uint64_t serial,
                 SyncArtifactsStep step,
                 const std::vector<SyncArtifact>& listed,
                 std::string reference = kReference,
                 int64_t epoch = kEpoch) {
  Effect effect;
  effect.token = Token(serial);
  auto& member = effect.kind.emplace<Effect::kSyncArtifacts>();
  member.step = step;
  member.reference = std::move(reference);
  member.enrollment_epoch = epoch;
  member.retired_revision = 9;
  member.manifest_version = 1;
  for (const SyncArtifact artifact : listed) {
    member.artifacts.push_back({artifact});
  }
  return effect;
}

// Two of the version-1 allowlist and the last, in an order of the test.
std::vector<SyncArtifact> SomeArtifacts() {
  return {SyncArtifact::kResolvedKeys, SyncArtifact::kEnrollment,
          SyncArtifact::kLegacyMarker};
}

Effect Rotation(uint64_t serial,
                DeviceKeyRotationStep step,
                const Key& expected_old,
                const Key& candidate) {
  Effect effect;
  effect.token = Token(serial);
  auto& member = effect.kind.emplace<Effect::kDeviceKeyRotation>();
  member.step = step;
  member.reference = kReference;
  member.expected_old = AsString(expected_old);
  member.candidate = AsString(candidate);
  member.handover_ticket = kTicket;
  return effect;
}

FakeCoreApi::Call Completion(uint64_t serial, runtime::EffectResult result) {
  EffectCompletion completion;
  completion.token = Token(serial);
  completion.result = std::move(result);
  return {"CompleteEffect", kHandle, Encode(completion), 0};
}

// The kernel's declined form of |effect| (the "cannot" answers: not
// quiesced, unavailable, UNAVAILABLE; Swift syncNotQuiesced,
// syncArtifactsUnavailable, deviceKeyRotationUnavailable).
FakeCoreApi::Call Declined(const Effect& effect) {
  return {"CompleteEffect", kHandle, Encode(runtime::Declined(effect)), 0};
}

// SyncArtifactsState of |effect| (Swift syncArtifactsState: the four
// fields echoed).
FakeCoreApi::Call ArtifactsState(const Effect& effect,
                                 const std::vector<SyncArtifact>& removed,
                                 bool barrier_intact,
                                 bool receipt) {
  const host_v1::SyncArtifacts& ask =
      std::get<Effect::kSyncArtifacts>(effect.kind);
  runtime::EffectResult result;
  auto& state = result.emplace<EffectCompletion::kSyncArtifacts>();
  state.available = true;
  state.reference = ask.reference;
  state.enrollment_epoch = ask.enrollment_epoch;
  state.retired_revision = ask.retired_revision;
  state.manifest_version = ask.manifest_version;
  state.barrier_intact = barrier_intact;
  state.receipt = receipt;
  for (const SyncArtifact artifact : removed) {
    state.removed.push_back({artifact});
  }
  return Completion(effect.token ? effect.token->serial : 0, std::move(result));
}

// DeviceKeyRotationState of |effect| (Swift deviceKeyRotationState).
FakeCoreApi::Call RotationState(const Effect& effect,
                                const std::optional<Key>& current,
                                const std::optional<Key>& candidate,
                                bool old_retired) {
  const host_v1::DeviceKeyRotation& ask =
      std::get<Effect::kDeviceKeyRotation>(effect.kind);
  runtime::EffectResult result;
  auto& state = result.emplace<EffectCompletion::kDeviceKeyRotation>();
  if (current) {
    state.has_current = true;
    state.current = AsString(*current);
  }
  if (candidate) {
    state.result = DeviceKeyRotationResult::kPresent;
    state.reference = ask.reference;
    state.expected_old = ask.expected_old;
    state.candidate = AsString(*candidate);
    state.old_retired = old_retired;
  } else {
    state.result = DeviceKeyRotationResult::kAbsent;
  }
  return Completion(effect.token ? effect.token->serial : 0, std::move(result));
}

template <size_t I, class Member>
Event MakeEvent(Member member) {
  Event event;
  event.kind.emplace<I>(std::move(member));
  return event;
}

host_v1::OpenRequest Request() {
  host_v1::OpenRequest request;
  request.backend_identity = "backend";
  request.account_storage_id = "account";
  request.control_directory = "/accounts/a";
  request.data_file = "data.sqlite";
  return request;
}

// A sequence the test drains by hand; it can refuse every Post.
class FakeSequence final : public SyncSequence {
 public:
  bool Post(std::function<void()> task) override {
    if (refuse) {
      return false;
    }
    tasks_.push_back(std::move(task));
    return true;
  }
  void RunUntilIdle() {
    while (!tasks_.empty()) {
      std::function<void()> task = std::move(tasks_.front());
      tasks_.pop_front();
      task();
    }
  }

  bool refuse = false;

 private:
  std::deque<std::function<void()>> tasks_;
};

// A vault for the device-key reads, which these tests never make.
class UnusedVault final : public DeviceKeyVault {
 public:
  void Read(bool /*create*/, std::function<void(KeyRead)> /*done*/) override {
    ++reads;
  }
  int reads = 0;
};

// What the fakes did, in order, with the core's answers counted at each
// step: "update", "read", "quiesce", "rotation", "stage", "activate",
// "retire".
struct Log {
  std::vector<std::string> steps;
  std::vector<size_t> answers_before;  // CompleteEffect calls at each step.
};

// A record in memory. Answers inside the call unless |hold| is set; then
// each answer waits in |later|. |readable| false: Read answers nullopt and
// Update false; |fail_update|: Update answers false.
class FakeRecord final : public CleanupRecordStore {
 public:
  FakeRecord(Log* log, std::function<size_t()> answers)
      : log_(log), answers_(std::move(answers)) {}

  void Read(std::function<void(std::optional<CleanupRecord>)> done) override {
    Step("read");
    std::optional<CleanupRecord> answer;
    if (readable) {
      answer = record;
    }
    Answer([done, answer] { done(answer); });
  }
  void Update(std::function<void(CleanupRecord&)> change,
              std::function<void(bool)> done) override {
    Step("update");
    if (!readable || fail_update) {
      Answer([done] { done(false); });
      return;
    }
    change(record);
    ++writes;
    Answer([done] { done(true); });
  }

  CleanupRecord record;
  bool readable = true;
  bool fail_update = false;
  bool hold = false;
  int writes = 0;
  std::vector<std::function<void()>> later;

 private:
  void Step(const char* name) {
    log_->steps.emplace_back(name);
    log_->answers_before.push_back(answers_());
  }
  void Answer(std::function<void()> answer) {
    if (hold) {
      later.push_back(std::move(answer));
    } else {
      answer();
    }
  }

  Log* log_;
  std::function<size_t()> answers_;
};

// A rotation vault over fake public keys: |view| is what Rotation answers
// (nullopt: unreadable); Stage keeps the first candidate's private key in
// |staged| and the given public key in the view; Activate and Retire
// change the view as a store would. A |fail_*| flag answers false; |hold|
// keeps every answer in |later|.
class FakeRotation final : public DeviceKeyRotationVault {
 public:
  explicit FakeRotation(Log* log) : log_(log) {}

  void Rotation(
      std::string reference,
      std::function<void(std::optional<RotationView>)> done) override {
    Note("rotation", reference);
    const std::optional<RotationView> answer = view;
    Answer([done, answer] { done(answer); });
  }
  void Stage(std::string reference,
             SecretBytes key,
             std::function<void(bool)> done) override {
    Note("stage", reference);
    staged.emplace_back(key.bytes().begin(), key.bytes().end());
    if (fail_stage) {
      Answer([done] { done(false); });
      return;
    }
    if (view && !view->candidate_public) {
      view->candidate_public = staged_public;
    }
    Answer([done] { done(true); });
  }
  void Activate(std::string reference,
                std::function<void(bool)> done) override {
    Note("activate", reference);
    if (fail_activate || !view || !view->candidate_public) {
      Answer([done] { done(false); });
      return;
    }
    view->old_kept = view->current_public.has_value();
    view->current_public = view->candidate_public;
    Answer([done] { done(true); });
  }
  void Retire(std::string reference, std::function<void(bool)> done) override {
    Note("retire", reference);
    if (fail_retire || !view) {
      Answer([done] { done(false); });
      return;
    }
    view->old_kept = false;
    Answer([done] { done(true); });
  }

  std::optional<RotationView> view = RotationView{};
  Key staged_public = FakeKey(0x70);
  std::vector<std::vector<uint8_t>> staged;
  std::vector<std::string> references;
  bool fail_stage = false;
  bool fail_activate = false;
  bool fail_retire = false;
  bool hold = false;
  std::vector<std::function<void()>> later;

 private:
  void Note(const char* name, const std::string& reference) {
    log_->steps.emplace_back(name);
    log_->answers_before.push_back(0);
    references.push_back(reference);
  }
  void Answer(std::function<void()> answer) {
    if (hold) {
      later.push_back(std::move(answer));
    } else {
      answer();
    }
  }

  Log* log_;
};

class RecordingNotes final : public SyncNotes {
 public:
  void OnAnswerRefused(std::string_view kind, CoreStatus status) override {
    refused.emplace_back(std::string(kind), status);
  }
  std::vector<std::pair<std::string, CoreStatus>> refused;
};

// A fake core and a mount opened with KeyEffects (and its cleanup ports) as
// its sync handler.
class CleanupEffectsTest : public testing::Test {
 protected:
  CleanupEffectsTest() {
    Freed().clear();
    SecretBytes::SetFreeObserverForTesting(&RecordFreed);
  }
  ~CleanupEffectsTest() override {
    SecretBytes::SetFreeObserverForTesting(nullptr);
  }

  void SetUp() override {
    KeyEffects::Ports ports{&sequence_, &vault_, &notes_, nullptr};
    ports.record = &record_;
    ports.rotation = &rotation_;
    ports.quiesce = [this] {
      log_.steps.emplace_back("quiesce");
      log_.answers_before.push_back(Answers().size());
    };
    keys_ = std::make_unique<KeyEffects>(std::move(ports));
    Mount::OpenResult opened =
        Mount::Open(api_, Request(), sink_,
                    runtime::Handlers{nullptr, nullptr, keys_.get()});
    ASSERT_EQ(CoreStatus::kOk, opened.status);
    mount_ = std::move(opened.mount);
  }

  void PumpEffect(const Effect& effect) {
    api_.QueuePoll(
        {CoreStatus::kOk, Encode(MakeEvent<Event::kEffect>(effect))});
    ASSERT_NE(Mount::PumpResult::kFailed, mount_->PumpOnce(0));
  }
  // Pumps |effect| and runs the sequence.
  void Deliver(const Effect& effect) {
    PumpEffect(effect);
    sequence_.RunUntilIdle();
  }
  std::vector<FakeCoreApi::Call> Answers() const {
    return api_.CallsOf("CompleteEffect");
  }
  // Index of |step| in the log; the log's size when absent.
  size_t IndexOf(std::string_view step) const {
    for (size_t i = 0; i < log_.steps.size(); ++i) {
      if (log_.steps[i] == step) {
        return i;
      }
    }
    return log_.steps.size();
  }

  FakeCoreApi api_;
  runtime::EventSink sink_;
  FakeSequence sequence_;
  UnusedVault vault_;
  RecordingNotes notes_;
  Log log_;
  FakeRecord record_{&log_, [this] { return Answers().size(); }};
  FakeRotation rotation_{&log_};
  std::unique_ptr<KeyEffects> keys_;
  std::unique_ptr<Mount> mount_;
};

// ---- quiesce_sync ---------------------------------------------------------

// The barrier is recorded before anything is stopped, then the hook
// runs, then the answer (Mac DataCoreSyncCleanup.swift:175-189; Swift
// syncQuiesced; proto QuiesceSync: "durably stops and fences").
TEST_F(CleanupEffectsTest, QuiesceRecordsTheBarrierThenStopsThenAnswers) {
  const Effect effect = Quiesce(1);
  Deliver(effect);
  EXPECT_EQ((std::vector<std::string>{"update", "quiesce"}), log_.steps);
  EXPECT_EQ((std::vector<size_t>{0, 0}), log_.answers_before);
  EXPECT_EQ((CleanupRecord::Barrier{kReference, kEpoch}),
            record_.record.barrier);
  runtime::EffectResult result;
  auto& quiesced = result.emplace<EffectCompletion::kSyncQuiesced>();
  quiesced.quiesced = true;
  quiesced.reference = kReference;
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{Completion(1, std::move(result))},
            Answers());
  EXPECT_TRUE(notes_.refused.empty());
}

// A barrier not recorded stops nothing and answers not quiesced
// (Mac :176-181; Swift syncNotQuiesced).
TEST_F(CleanupEffectsTest, QuiesceWithoutARecordedBarrierStopsNothing) {
  record_.fail_update = true;
  const Effect effect = Quiesce(1);
  Deliver(effect);
  EXPECT_EQ(std::vector<std::string>{"update"}, log_.steps);
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{Declined(effect)}, Answers());
}

// ---- sync_artifacts ---------------------------------------------------------

// LOOKUP with the barrier: the four fields echoed, the barrier
// intact, every listed artifact removed once in order (Linux holds none),
// no receipt, nothing written (Mac :191-212; Swift
// syncArtifactsState).
TEST_F(CleanupEffectsTest, LookupWithTheBarrierEchoesAndWritesNothing) {
  record_.record.barrier = CleanupRecord::Barrier{kReference, kEpoch};
  const Effect effect =
      Artifacts(1, SyncArtifactsStep::kLookup, SomeArtifacts());
  Deliver(effect);
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{ArtifactsState(
                effect, SomeArtifacts(), /*barrier_intact=*/true,
                /*receipt=*/false)},
            Answers());
  EXPECT_EQ(0, record_.writes);
}

// The removed list holds each artifact once (proto SyncArtifactsState:
// "each once"); a receipt already recorded is reported.
TEST_F(CleanupEffectsTest, LookupListsEachArtifactOnceAndSeesAReceipt) {
  record_.record.barrier = CleanupRecord::Barrier{kReference, kEpoch};
  record_.record.receipts = {"other", kReference};
  const Effect effect =
      Artifacts(1, SyncArtifactsStep::kLookup,
                {SyncArtifact::kMappings, SyncArtifact::kEnrollment,
                 SyncArtifact::kMappings});
  Deliver(effect);
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{ArtifactsState(
                effect, {SyncArtifact::kMappings, SyncArtifact::kEnrollment},
                true, true)},
            Answers());
}

// A barrier of another reference or epoch is not intact.
TEST_F(CleanupEffectsTest, ABarrierOfAnotherReferenceOrEpochIsNotIntact) {
  record_.record.barrier = CleanupRecord::Barrier{"other", kEpoch};
  const Effect first = Artifacts(1, SyncArtifactsStep::kLookup, {});
  Deliver(first);
  record_.record.barrier = CleanupRecord::Barrier{kReference, kEpoch + 1};
  const Effect second = Artifacts(2, SyncArtifactsStep::kLookup, {});
  Deliver(second);
  record_.record.barrier.reset();
  const Effect third = Artifacts(3, SyncArtifactsStep::kLookup, {});
  Deliver(third);
  EXPECT_EQ(
      (std::vector<FakeCoreApi::Call>{ArtifactsState(first, {}, false, false),
                                      ArtifactsState(second, {}, false, false),
                                      ArtifactsState(third, {}, false, false)}),
      Answers());
}

// REMOVE with the barrier writes the receipt before the answer,
// once (Mac :201-203).
TEST_F(CleanupEffectsTest, RemoveWritesTheReceiptOnceBeforeTheAnswer) {
  record_.record.barrier = CleanupRecord::Barrier{kReference, kEpoch};
  const Effect first =
      Artifacts(1, SyncArtifactsStep::kRemove, SomeArtifacts());
  Deliver(first);
  ASSERT_LT(IndexOf("update"), log_.steps.size());
  EXPECT_EQ(0u, log_.answers_before[IndexOf("update")]);
  EXPECT_EQ(std::vector<std::string>{kReference}, record_.record.receipts);
  const Effect second =
      Artifacts(2, SyncArtifactsStep::kRemove, SomeArtifacts());
  Deliver(second);
  EXPECT_EQ(std::vector<std::string>{kReference}, record_.record.receipts);
  EXPECT_EQ((std::vector<FakeCoreApi::Call>{
                ArtifactsState(first, SomeArtifacts(), true, true),
                ArtifactsState(second, SomeArtifacts(), true, true)}),
            Answers());
}

// REMOVE without the barrier: unavailable, nothing written
// (Mac :200).
TEST_F(CleanupEffectsTest, RemoveWithoutTheBarrierIsUnavailable) {
  record_.record.barrier = CleanupRecord::Barrier{"other", kEpoch};
  const Effect effect =
      Artifacts(1, SyncArtifactsStep::kRemove, SomeArtifacts());
  Deliver(effect);
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{Declined(effect)}, Answers());
  // The record was read and nothing written.
  EXPECT_EQ(std::vector<std::string>{"read"}, log_.steps);
  EXPECT_EQ(0, record_.writes);
  EXPECT_TRUE(record_.record.receipts.empty());
}

// REMOVE whose receipt cannot be written: unavailable (Mac :209-211).
TEST_F(CleanupEffectsTest, RemoveWhoseReceiptIsNotWrittenIsUnavailable) {
  record_.record.barrier = CleanupRecord::Barrier{kReference, kEpoch};
  record_.fail_update = true;
  const Effect effect =
      Artifacts(1, SyncArtifactsStep::kRemove, SomeArtifacts());
  Deliver(effect);
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{Declined(effect)}, Answers());
}

// A value outside the version-1 allowlist (Swift
// requestedSyncArtifacts) or an unreadable record: unavailable. (A value
// above 11 never reaches a handler: the codec refuses an enum value its
// enum lacks, see the next test.)
TEST_F(CleanupEffectsTest, AnUnknownArtifactOrAnUnreadableRecordIsUnavailable) {
  record_.record.barrier = CleanupRecord::Barrier{kReference, kEpoch};
  const Effect zero =
      Artifacts(1, SyncArtifactsStep::kRemove,
                {SyncArtifact::kEnrollment, SyncArtifact::kUnspecified});
  Deliver(zero);
  EXPECT_TRUE(log_.steps.empty());  // Refused before the record is read.
  record_.readable = false;
  const Effect unreadable =
      Artifacts(3, SyncArtifactsStep::kLookup, SomeArtifacts());
  Deliver(unreadable);
  EXPECT_EQ(std::vector<std::string>{"read"}, log_.steps);
  EXPECT_EQ(
      (std::vector<FakeCoreApi::Call>{Declined(zero), Declined(unreadable)}),
      Answers());
}

// Why the allowlist test sends no value 12: an effect holding an artifact value
// that the enum lacks does not decode, so no handler sees it.
TEST(CleanupCodecTest, AnArtifactValueAboveTheAllowlistDoesNotDecode) {
  Effect effect = Artifacts(1, SyncArtifactsStep::kLookup, {});
  std::get<Effect::kSyncArtifacts>(effect.kind)
      .artifacts.push_back({static_cast<SyncArtifact>(12)});
  EXPECT_FALSE(host_v1::Decode<Effect>(Encode(effect)).has_value());
  std::get<Effect::kSyncArtifacts>(effect.kind).artifacts.back().artifact =
      SyncArtifact::kLegacyMarker;
  EXPECT_TRUE(host_v1::Decode<Effect>(Encode(effect)).has_value());
}

// ---- device_key_rotation ----------------------------------------------------

// LOOKUP answers what the store holds (Swift
// deviceKeyRotationState; Mac :255-267).
TEST_F(CleanupEffectsTest, LookupAnswersWhatTheStoreHolds) {
  const Key old_key = FakeKey(0x10);
  const Key candidate = FakeKey(0x70);
  std::vector<FakeCoreApi::Call> expected;
  uint64_t serial = 0;
  auto lookup = [&](std::optional<Key> current, std::optional<Key> staged,
                    bool old_kept, bool old_retired) {
    rotation_.view = RotationView{current, staged, old_kept};
    const Effect effect =
        Rotation(++serial, DeviceKeyRotationStep::kLookup, old_key, candidate);
    Deliver(effect);
    expected.push_back(RotationState(effect, rotation_.view->current_public,
                                     rotation_.view->candidate_public,
                                     old_retired));
  };
  lookup(std::nullopt, std::nullopt, false, false);
  lookup(old_key, std::nullopt, false, false);
  lookup(old_key, candidate, false, false);
  lookup(candidate, candidate, true, false);
  lookup(candidate, candidate, false, true);
  lookup(std::nullopt, candidate, false, false);
  EXPECT_EQ(expected, Answers());
  EXPECT_EQ(std::vector<std::string>(6, kReference), rotation_.references);
}

// STAGE takes the key with the handover ticket, decodes the 64
// lowercase hexadecimal characters and stages the 32 bytes (Mac :220-229,
// :274-293; Swift takeDeviceKey; phi_core.h take_secret).
TEST_F(CleanupEffectsTest, StageKeepsTheDecodedKeyAndWipesIt) {
  const Key old_key = FakeKey(0x10);
  const Key private_key = FakeKey(0xa0);
  rotation_.view = RotationView{old_key, std::nullopt, false};
  api_.QueueSecret(kTicket, Hex(private_key));
  const Effect effect =
      Rotation(1, DeviceKeyRotationStep::kStage, old_key, Key{});
  Deliver(effect);
  ASSERT_EQ(1u, rotation_.staged.size());
  EXPECT_EQ(std::vector<uint8_t>(private_key.begin(), private_key.end()),
            rotation_.staged[0]);
  EXPECT_EQ((std::vector<std::string>{"stage", "rotation"}), log_.steps);
  // The core's buffer was freed (phi_core_secret_buffer_free_v1 wipes it).
  std::vector<std::string> secret_calls;
  for (const auto& call : api_.secret_calls()) {
    secret_calls.push_back(call.name);
    EXPECT_EQ(kTicket, call.ticket);
  }
  EXPECT_EQ((std::vector<std::string>{"TakeSecret", "FreeSecret"}),
            secret_calls);
  // Every holder of the decoded key was wiped before it was freed.
  ASSERT_FALSE(Freed().empty());
  for (const auto& freed : Freed()) {
    EXPECT_TRUE(AllZero(freed));
  }
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{RotationState(
                effect, old_key, rotation_.staged_public, false)},
            Answers());
}

// STAGE with a bad form or nothing waiting: UNAVAILABLE, nothing staged.
TEST_F(CleanupEffectsTest, StageOfABadFormOrOfNothingIsUnavailable) {
  const Key key = FakeKey(0xa0);
  std::string upper = Hex(key);
  upper[0] = 'A';
  std::string non_hex = Hex(key);
  non_hex[63] = 'g';
  const std::vector<std::string> bad = {upper, Hex(key).substr(0, 63),
                                        Hex(key) + "0", non_hex};
  std::vector<FakeCoreApi::Call> expected;
  uint64_t serial = 0;
  for (const std::string& secret : bad) {
    api_.QueueSecret(kTicket, secret);
    const Effect effect =
        Rotation(++serial, DeviceKeyRotationStep::kStage, Key{}, Key{});
    Deliver(effect);
    expected.push_back(Declined(effect));
  }
  const Effect nothing =
      Rotation(++serial, DeviceKeyRotationStep::kStage, Key{}, Key{});
  Deliver(nothing);
  expected.push_back(Declined(nothing));
  EXPECT_EQ(expected, Answers());
  // Each effect took its secret once; nothing reached the store.
  size_t takes = 0;
  for (const auto& call : api_.secret_calls()) {
    takes += call.name == "TakeSecret" ? 1 : 0;
  }
  EXPECT_EQ(bad.size() + 1, takes);
  EXPECT_TRUE(log_.steps.empty());
  EXPECT_TRUE(rotation_.staged.empty());
  for (const auto& freed : Freed()) {
    EXPECT_TRUE(AllZero(freed));
  }
}

// STAGE that the store does not keep, or a take the core refuses:
// UNAVAILABLE.
TEST_F(CleanupEffectsTest, AStageNotKeptOrARefusedTakeIsUnavailable) {
  rotation_.fail_stage = true;
  api_.QueueSecret(kTicket, Hex(FakeKey(0xa0)));
  const Effect first = Rotation(1, DeviceKeyRotationStep::kStage, Key{}, Key{});
  Deliver(first);
  rotation_.fail_stage = false;
  api_.SetStatus("TakeSecret", CoreStatus::kUnknownEffect);
  const Effect second =
      Rotation(2, DeviceKeyRotationStep::kStage, Key{}, Key{});
  Deliver(second);
  EXPECT_EQ((std::vector<FakeCoreApi::Call>{Declined(first), Declined(second)}),
            Answers());
  EXPECT_EQ(1u, rotation_.staged.size());  // Only the first was offered.
}

// ACTIVATE (Mac :230-248; proto DeviceKeyRotation: "A host that
// holds any other key does not activate").
TEST_F(CleanupEffectsTest, ActivateNeedsTheCandidateAndTheExpectedOldKey) {
  const Key old_key = FakeKey(0x10);
  const Key candidate = FakeKey(0x70);
  const Key stranger = FakeKey(0x40);

  // The staged candidate is not the effect's.
  rotation_.view = RotationView{old_key, stranger, false};
  const Effect wrong_candidate =
      Rotation(1, DeviceKeyRotationStep::kActivate, old_key, candidate);
  Deliver(wrong_candidate);
  // No candidate staged at all.
  rotation_.view = RotationView{old_key, std::nullopt, false};
  const Effect no_candidate =
      Rotation(2, DeviceKeyRotationStep::kActivate, old_key, candidate);
  Deliver(no_candidate);
  // Another active key.
  rotation_.view = RotationView{stranger, candidate, false};
  const Effect other_active =
      Rotation(3, DeviceKeyRotationStep::kActivate, old_key, candidate);
  Deliver(other_active);
  EXPECT_EQ(IndexOf("activate"), log_.steps.size());

  // Already active: nothing to do, PRESENT.
  rotation_.view = RotationView{candidate, candidate, true};
  const Effect already =
      Rotation(4, DeviceKeyRotationStep::kActivate, old_key, candidate);
  Deliver(already);
  EXPECT_EQ(IndexOf("activate"), log_.steps.size());

  // The expected old key: activated, the old one kept.
  rotation_.view = RotationView{old_key, candidate, false};
  const Effect expected_old =
      Rotation(5, DeviceKeyRotationStep::kActivate, old_key, candidate);
  Deliver(expected_old);
  ASSERT_LT(IndexOf("activate"), log_.steps.size());

  // No active key at all: activated, nothing kept, retired at once.
  rotation_.view = RotationView{std::nullopt, candidate, false};
  const Effect none =
      Rotation(6, DeviceKeyRotationStep::kActivate, old_key, candidate);
  Deliver(none);

  EXPECT_EQ((std::vector<FakeCoreApi::Call>{
                Declined(wrong_candidate), Declined(no_candidate),
                Declined(other_active),
                RotationState(already, candidate, candidate, false),
                RotationState(expected_old, candidate, candidate, false),
                RotationState(none, candidate, candidate, true)}),
            Answers());
}

// RETIRE needs the candidate active (Mac :249-253).
TEST_F(CleanupEffectsTest, RetireNeedsTheCandidateActive) {
  const Key old_key = FakeKey(0x10);
  const Key candidate = FakeKey(0x70);
  rotation_.view = RotationView{old_key, candidate, false};
  const Effect not_active =
      Rotation(1, DeviceKeyRotationStep::kRetire, old_key, candidate);
  Deliver(not_active);
  rotation_.view = RotationView{std::nullopt, candidate, false};
  const Effect none_active =
      Rotation(2, DeviceKeyRotationStep::kRetire, old_key, candidate);
  Deliver(none_active);
  EXPECT_EQ(IndexOf("retire"), log_.steps.size());

  rotation_.view = RotationView{candidate, candidate, true};
  const Effect active =
      Rotation(3, DeviceKeyRotationStep::kRetire, old_key, candidate);
  Deliver(active);
  ASSERT_LT(IndexOf("retire"), log_.steps.size());
  EXPECT_EQ((std::vector<FakeCoreApi::Call>{
                Declined(not_active), Declined(none_active),
                RotationState(active, candidate, candidate, true)}),
            Answers());
}

// A store that cannot be read or changed: UNAVAILABLE (Mac
// :268-271); so is a step the host does not know.
TEST_F(CleanupEffectsTest, AFailingStoreOrAnUnknownStepIsUnavailable) {
  const Key old_key = FakeKey(0x10);
  const Key candidate = FakeKey(0x70);
  std::vector<FakeCoreApi::Call> expected;
  uint64_t serial = 0;
  auto send = [&](DeviceKeyRotationStep step) {
    const Effect effect = Rotation(++serial, step, old_key, candidate);
    Deliver(effect);
    expected.push_back(Declined(effect));
  };
  rotation_.view.reset();
  send(DeviceKeyRotationStep::kLookup);
  send(DeviceKeyRotationStep::kActivate);
  send(DeviceKeyRotationStep::kRetire);
  rotation_.view = RotationView{old_key, candidate, false};
  rotation_.fail_activate = true;
  send(DeviceKeyRotationStep::kActivate);
  rotation_.view = RotationView{candidate, candidate, true};
  rotation_.fail_retire = true;
  send(DeviceKeyRotationStep::kRetire);
  send(DeviceKeyRotationStep::kUnspecified);
  EXPECT_EQ(expected, Answers());
  // The store was asked each time but for the unknown step.
  EXPECT_EQ(
      (std::vector<std::string>{"rotation", "rotation", "rotation", "rotation",
                                "activate", "rotation", "retire"}),
      log_.steps);
}

// ---- the rest ---------------------------------------------------------------

// device_key_removal and remove_account_data stay declined, also with the
// cleanup ports.
TEST_F(CleanupEffectsTest, RemovalAndAccountDataRemovalStayDeclined) {
  Effect removal;
  removal.token = Token(1);
  removal.kind.emplace<Effect::kDeviceKeyRemoval>().reference = kReference;
  Effect account;
  account.token = Token(2);
  account.kind.emplace<Effect::kRemoveAccountData>().reference = kReference;
  Deliver(removal);
  Deliver(account);
  EXPECT_EQ(
      (std::vector<FakeCoreApi::Call>{Declined(removal), Declined(account)}),
      Answers());
  EXPECT_TRUE(log_.steps.empty());
}

// Close() while a record or vault call is out: the late answer is
// dropped, nothing reaches the core, the hook does not run.
TEST_F(CleanupEffectsTest, AfterCloseALateAnswerReachesNothing) {
  record_.hold = true;
  rotation_.hold = true;
  record_.record.barrier = CleanupRecord::Barrier{kReference, kEpoch};
  Deliver(Quiesce(1));
  Deliver(Artifacts(2, SyncArtifactsStep::kRemove, SomeArtifacts()));
  Deliver(Rotation(3, DeviceKeyRotationStep::kLookup, Key{}, Key{}));
  ASSERT_EQ(3u, record_.later.size() + rotation_.later.size());
  keys_->Close();
  for (auto& answer : record_.later) {
    answer();
  }
  for (auto& answer : rotation_.later) {
    answer();
  }
  sequence_.RunUntilIdle();
  EXPECT_TRUE(Answers().empty());
  EXPECT_EQ(IndexOf("quiesce"), log_.steps.size());
}

// The same after KeyEffects was destroyed (ASan in --check).
TEST_F(CleanupEffectsTest, AnAnswerAfterDestructionDoesNothing) {
  rotation_.hold = true;
  Deliver(Rotation(1, DeviceKeyRotationStep::kLookup, Key{}, Key{}));
  ASSERT_EQ(1u, rotation_.later.size());
  mount_.reset();
  keys_.reset();
  rotation_.later[0]();
  sequence_.RunUntilIdle();
  EXPECT_TRUE(Answers().empty());
}

// A port that answers twice: the effect is answered once.
TEST_F(CleanupEffectsTest, ACallbackCalledTwiceAnswersOnce) {
  rotation_.hold = true;
  const Effect effect =
      Rotation(1, DeviceKeyRotationStep::kLookup, Key{}, Key{});
  Deliver(effect);
  ASSERT_EQ(1u, rotation_.later.size());
  rotation_.later[0]();
  rotation_.later[0]();
  sequence_.RunUntilIdle();
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{RotationState(effect, std::nullopt,
                                                         std::nullopt, false)},
            Answers());
}

// A refused Post answers nothing and asks no port (the effect dies with
// the mount).
TEST_F(CleanupEffectsTest, ARefusedPostAsksAndAnswersNothing) {
  sequence_.refuse = true;
  Deliver(Quiesce(1));
  Deliver(Artifacts(2, SyncArtifactsStep::kLookup, SomeArtifacts()));
  Deliver(Rotation(3, DeviceKeyRotationStep::kLookup, Key{}, Key{}));
  EXPECT_TRUE(Answers().empty());
  EXPECT_TRUE(log_.steps.empty());
}

// An answer the core refuses is noted once with the kind and the status.
TEST_F(CleanupEffectsTest, ARefusedAnswerIsNotedOnce) {
  api_.SetStatus("CompleteEffect", CoreStatus::kUnknownEffect);
  Deliver(Quiesce(1));
  Deliver(Rotation(2, DeviceKeyRotationStep::kLookup, Key{}, Key{}));
  EXPECT_EQ((std::vector<std::pair<std::string, CoreStatus>>{
                {"quiesce_sync", CoreStatus::kUnknownEffect},
                {"device_key_rotation", CoreStatus::kUnknownEffect}}),
            notes_.refused);
}

}  // namespace
}  // namespace phi_datacore::sync
