// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The device key of the sync host layer: SecretBytes and
// KeyEffects, on a real runtime::Mount over a FakeCoreApi, with a fake
// vault, sequence, notes and listener. The contract is the data core's
// phi_host.proto (DC = the lock's source, include/phi_host.proto:
// read_device_key, create_device_key, EffectCompletion.device_key_missing)
// and phi_core.h (complete_effect_secret, "Secrets"); the answers are Mac's
// data-core branch (phibrowser-mac origin/integration/phi-data-core
// 84ad0715, Sources/DataCore/DataCoreDeviceKey.swift); holding the effect
// while the key store is unreadable is Linux's own rule. Every
// key here is a fake value.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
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

using host_v1::Effect;
using host_v1::EffectCompletion;
using host_v1::EffectToken;
using host_v1::Encode;
using host_v1::Event;
using runtime::CoreStatus;
using runtime::FakeCoreApi;
using runtime::Mount;
using SecretCall = FakeCoreApi::SecretCall;
using Status = KeyRead::Status;

static_assert(!std::is_copy_constructible_v<SecretBytes>);
static_assert(!std::is_copy_assignable_v<SecretBytes>);
static_assert(std::is_nothrow_move_constructible_v<SecretBytes>);

constexpr uint64_t kHandle = 7;  // FakeCoreApi's default handle.

// Fake key bytes: |size| bytes counting from |first|.
std::vector<uint8_t> FakeKey(size_t size, uint8_t first = 1) {
  std::vector<uint8_t> key(size);
  for (size_t i = 0; i < size; ++i) {
    key[i] = static_cast<uint8_t>(first + i);
  }
  return key;
}

std::string AsString(const std::vector<uint8_t>& bytes) {
  return std::string(bytes.begin(), bytes.end());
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

template <size_t I, class Member>
Event MakeEvent(Member member) {
  Event event;
  event.kind.emplace<I>(std::move(member));
  return event;
}

EffectToken Token(uint64_t serial) {
  EffectToken token;
  token.mount = 3;
  token.serial = serial;
  return token;
}

Effect ReadKeyEffect(uint64_t serial) {
  Effect effect;
  effect.token = Token(serial);
  effect.kind.emplace<Effect::kReadDeviceKey>();
  return effect;
}

Effect CreateKeyEffect(uint64_t serial) {
  Effect effect;
  effect.token = Token(serial);
  effect.kind.emplace<Effect::kCreateDeviceKey>();
  return effect;
}

host_v1::OpenRequest Request() {
  host_v1::OpenRequest request;
  request.backend_identity = "backend";
  request.account_storage_id = "account";
  request.control_directory = "/accounts/a";
  request.data_file = "data.sqlite";
  return request;
}

// The secret answer the core must receive for the effect of |serial|.
SecretCall KeyAnswer(uint64_t serial, const std::vector<uint8_t>& key) {
  SecretCall call;
  call.name = "CompleteEffectSecret";
  call.handle = kHandle;
  call.mount = 3;
  call.serial = serial;
  call.bytes = AsString(key);
  return call;
}

// device_key_missing for the effect of |serial| (phi_host.proto,
// EffectCompletion.device_key_missing).
FakeCoreApi::Call Missing(uint64_t serial) {
  EffectCompletion completion;
  completion.token = Token(serial);
  completion.result.emplace<EffectCompletion::kDeviceKeyMissing>();
  return {"CompleteEffect", kHandle, Encode(completion), 0};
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

// A vault that records each Read and keeps its |done|; with |inside| set it
// answers inside Read with a copy of it.
class FakeVault final : public DeviceKeyVault {
 public:
  struct Asked {
    bool create = false;
    std::function<void(KeyRead)> done;
  };
  void Read(bool create, std::function<void(KeyRead)> done) override {
    asked.push_back({create, done});
    if (inside) {
      done(Answer(inside->first, inside->second));
    }
  }

  // A KeyRead of |status| holding |key|.
  static KeyRead Answer(Status status, const std::vector<uint8_t>& key = {}) {
    KeyRead read;
    read.status = status;
    read.key = SecretBytes(key);
    return read;
  }
  // Answers request |index|.
  void Give(size_t index, Status status, const std::vector<uint8_t>& key = {}) {
    ASSERT_LT(index, asked.size());
    asked[index].done(Answer(status, key));
  }

  std::vector<Asked> asked;
  std::optional<std::pair<Status, std::vector<uint8_t>>> inside;
};

class RecordingNotes final : public SyncNotes {
 public:
  void OnAnswerRefused(std::string_view kind, CoreStatus status) override {
    refused.emplace_back(std::string(kind), status);
  }
  std::vector<std::pair<std::string, CoreStatus>> refused;
};

class RecordingListener final : public KeyStoreListener {
 public:
  void OnKeyStoreUnreadable(bool unreadable) override {
    told.push_back(unreadable);
  }
  std::vector<bool> told;
};

// A fake core and a mount opened with KeyEffects as its sync handler.
class KeyEffectsTest : public testing::Test {
 protected:
  KeyEffectsTest() {
    Freed().clear();
    SecretBytes::SetFreeObserverForTesting(&RecordFreed);
  }
  ~KeyEffectsTest() override {
    SecretBytes::SetFreeObserverForTesting(nullptr);
  }

  void SetUp() override {
    keys_ = std::make_unique<KeyEffects>(
        KeyEffects::Ports{&sequence_, &vault_, &notes_, &listener_});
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
  void Give(size_t index, Status status, const std::vector<uint8_t>& key = {}) {
    vault_.Give(index, status, key);
    sequence_.RunUntilIdle();
  }

  FakeCoreApi api_;
  runtime::EventSink sink_;
  FakeSequence sequence_;
  FakeVault vault_;
  RecordingNotes notes_;
  RecordingListener listener_;
  std::unique_ptr<KeyEffects> keys_;
  std::unique_ptr<Mount> mount_;
};

// ---- SecretBytes -----------------------------------------------------------

TEST(SecretBytesTest, HoldsACopyAndWipesItsStorageBeforeFreeingIt) {
  Freed().clear();
  SecretBytes::SetFreeObserverForTesting(&RecordFreed);
  const std::vector<uint8_t> key = FakeKey(32);
  {
    SecretBytes secret(key);
    ASSERT_EQ(32u, secret.size());
    EXPECT_EQ(key, std::vector<uint8_t>(secret.bytes().begin(),
                                        secret.bytes().end()));
  }
  SecretBytes::SetFreeObserverForTesting(nullptr);
  ASSERT_EQ(1u, Freed().size());
  EXPECT_EQ(32u, Freed()[0].size());
  EXPECT_TRUE(AllZero(Freed()[0]));
}

TEST(SecretBytesTest, WipeEmptiesItAndAMoveLeavesNothingBehind) {
  Freed().clear();
  SecretBytes::SetFreeObserverForTesting(&RecordFreed);
  SecretBytes first(FakeKey(32));
  SecretBytes second(std::move(first));
  EXPECT_TRUE(first.empty());  // NOLINT(bugprone-use-after-move): the rule.
  EXPECT_EQ(32u, second.size());
  EXPECT_TRUE(Freed().empty());  // Moved, not copied: nothing was freed.

  SecretBytes third(FakeKey(16, 9));
  third = std::move(second);  // Wipes what |third| held first.
  ASSERT_EQ(1u, Freed().size());
  EXPECT_EQ(16u, Freed()[0].size());
  EXPECT_EQ(32u, third.size());

  third.Wipe();
  EXPECT_TRUE(third.empty());
  SecretBytes::SetFreeObserverForTesting(nullptr);
  ASSERT_EQ(2u, Freed().size());
  EXPECT_TRUE(AllZero(Freed()[0]));
  EXPECT_TRUE(AllZero(Freed()[1]));
}

// ---- read_device_key and create_device_key ------------------------------

// A found key goes to the core only through the secret call, under
// the effect's token (Mac DataCoreDeviceKey.swift:65-66; phi_core.h,
// complete_effect_secret).
TEST_F(KeyEffectsTest, AFoundKeyIsAnsweredThroughTheSecretCallOnly) {
  Deliver(ReadKeyEffect(1));
  ASSERT_EQ(1u, vault_.asked.size());
  EXPECT_TRUE(api_.secret_calls().empty());
  const std::vector<uint8_t> key = FakeKey(32);
  Give(0, Status::kFound, key);
  EXPECT_EQ(std::vector<SecretCall>{KeyAnswer(1, key)}, api_.secret_calls());
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_TRUE(notes_.refused.empty());
  EXPECT_TRUE(listener_.told.empty());
}

// create_device_key reads with create, read_device_key without
// (Mac DataCoreDeviceKey.swift:39-47).
TEST_F(KeyEffectsTest, CreateAsksTheVaultToCreateAndReadDoesNot) {
  Deliver(CreateKeyEffect(1));
  Give(0, Status::kFound, FakeKey(32));
  Deliver(ReadKeyEffect(2));
  ASSERT_EQ(2u, vault_.asked.size());
  EXPECT_TRUE(vault_.asked[0].create);
  EXPECT_FALSE(vault_.asked[1].create);
}

// A readable store without a key: device_key_missing, for read and
// for create (Mac DataCoreDeviceKey.swift:48-53; phi_host.proto,
// create_device_key: "device_key_missing says that no key could be kept").
TEST_F(KeyEffectsTest, AnAbsentKeyIsAnsweredMissingForReadAndCreate) {
  Deliver(ReadKeyEffect(1));
  Give(0, Status::kAbsent);
  Deliver(CreateKeyEffect(2));
  Give(1, Status::kAbsent);
  EXPECT_EQ((std::vector<FakeCoreApi::Call>{Missing(1), Missing(2)}),
            api_.CallsOf("CompleteEffect"));
  EXPECT_TRUE(api_.secret_calls().empty());
}

// A stored key that is not 32 bytes is answered missing (Mac
// DataCoreDeviceKey.swift:56-63).
TEST_F(KeyEffectsTest, AKeyOfAnotherSizeIsAnsweredMissing) {
  Deliver(ReadKeyEffect(1));
  Give(0, Status::kFound, FakeKey(31));
  Deliver(CreateKeyEffect(2));
  Give(1, Status::kFound, FakeKey(33));
  EXPECT_EQ((std::vector<FakeCoreApi::Call>{Missing(1), Missing(2)}),
            api_.CallsOf("CompleteEffect"));
  EXPECT_TRUE(api_.secret_calls().empty());
}

// While the store is unreadable nothing is answered: the effect is
// held, the listener told once; RetryHeld asks the vault again for every
// held effect, and when none is held any more the listener hears so.
TEST_F(KeyEffectsTest, AnUnreadableStoreHoldsTheEffectsUntilRetryHeld) {
  Deliver(ReadKeyEffect(1));
  Give(0, Status::kUnreadable);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_TRUE(api_.secret_calls().empty());
  EXPECT_EQ(std::vector<bool>{true}, listener_.told);

  Deliver(ReadKeyEffect(2));
  ASSERT_EQ(2u, vault_.asked.size());
  Give(1, Status::kUnreadable);
  EXPECT_EQ(std::vector<bool>{true}, listener_.told);
  EXPECT_TRUE(api_.secret_calls().empty());
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());

  keys_->RetryHeld();
  sequence_.RunUntilIdle();
  ASSERT_EQ(3u, vault_.asked.size());
  const std::vector<uint8_t> key = FakeKey(32);
  Give(2, Status::kFound, key);
  EXPECT_EQ((std::vector<bool>{true}), listener_.told);  // One still held.
  ASSERT_EQ(4u, vault_.asked.size());
  Give(3, Status::kFound, key);
  EXPECT_EQ((std::vector<SecretCall>{KeyAnswer(1, key), KeyAnswer(2, key)}),
            api_.secret_calls());
  EXPECT_EQ((std::vector<bool>{true, false}), listener_.told);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

// An unreadable store is never asked to create again by the
// kernel on its own: the held create waits for RetryHeld.
TEST_F(KeyEffectsTest, AHeldCreateAsksNothingMoreUntilRetryHeld) {
  Deliver(CreateKeyEffect(1));
  Give(0, Status::kUnreadable);
  sequence_.RunUntilIdle();
  EXPECT_EQ(1u, vault_.asked.size());
  keys_->RetryHeld();
  sequence_.RunUntilIdle();
  ASSERT_EQ(2u, vault_.asked.size());
  EXPECT_TRUE(vault_.asked[1].create);
  Give(1, Status::kAbsent);
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{Missing(1)},
            api_.CallsOf("CompleteEffect"));
  EXPECT_EQ((std::vector<bool>{true, false}), listener_.told);
}

// When the sequence takes no task the effect is not answered at
// all: a missing answer could make the core enable a new key (the data
// core's author); the effect dies with the mount.
TEST_F(KeyEffectsTest, ARefusedPostAnswersNothing) {
  sequence_.refuse = true;
  Deliver(ReadKeyEffect(1));
  Deliver(CreateKeyEffect(2));
  EXPECT_TRUE(vault_.asked.empty());
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
  EXPECT_TRUE(api_.secret_calls().empty());
}

// A vault that calls back twice gets one answer; one that calls
// back inside Read gets the right one (the DeviceKeyVault contract,
// ports.h: |done| "may be called from any thread, inside Read, late, more
// than once, or never"; phi_core.h: each effect is answered exactly once).
TEST_F(KeyEffectsTest, ATwiceCalledDoneAnswersOnceAndAnInsideOneWorks) {
  Deliver(ReadKeyEffect(1));
  const std::vector<uint8_t> key = FakeKey(32);
  vault_.Give(0, Status::kFound, key);
  vault_.Give(0, Status::kAbsent);
  sequence_.RunUntilIdle();
  EXPECT_EQ(std::vector<SecretCall>{KeyAnswer(1, key)}, api_.secret_calls());
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());

  vault_.inside = std::make_pair(Status::kAbsent, std::vector<uint8_t>());
  Deliver(ReadKeyEffect(2));
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{Missing(2)},
            api_.CallsOf("CompleteEffect"));
}

// One vault call at a time: the second effect's read starts only
// after the first one's answer.
TEST_F(KeyEffectsTest, TheVaultIsAskedOneEffectAtATimeInOrder) {
  Deliver(ReadKeyEffect(1));
  Deliver(CreateKeyEffect(2));
  ASSERT_EQ(1u, vault_.asked.size());
  Give(0, Status::kAbsent);
  ASSERT_EQ(2u, vault_.asked.size());
  EXPECT_TRUE(vault_.asked[1].create);
  const std::vector<uint8_t> key = FakeKey(32);
  Give(1, Status::kFound, key);
  EXPECT_EQ(std::vector<FakeCoreApi::Call>{Missing(1)},
            api_.CallsOf("CompleteEffect"));
  EXPECT_EQ(std::vector<SecretCall>{KeyAnswer(2, key)}, api_.secret_calls());
}

// After Close nothing reaches the core: a late answer is dropped,
// the held effects are forgotten, and RetryHeld asks nothing.
TEST_F(KeyEffectsTest, AfterCloseNothingIsAnsweredOrAskedAgain) {
  Deliver(ReadKeyEffect(1));
  Give(0, Status::kUnreadable);
  Deliver(ReadKeyEffect(2));
  keys_->Close();
  keys_->Close();  // Idempotent.
  sequence_.RunUntilIdle();
  Give(1, Status::kFound, FakeKey(32));
  keys_->RetryHeld();
  sequence_.RunUntilIdle();
  EXPECT_EQ(2u, vault_.asked.size());
  Deliver(ReadKeyEffect(3));
  EXPECT_EQ(2u, vault_.asked.size());
  EXPECT_TRUE(api_.secret_calls().empty());
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

// The declined forms too: after Close nothing reaches the core (the class
// comment of key_effects.h; the effect died with the mount, phi_host.proto
// Effect).
TEST_F(KeyEffectsTest, AfterCloseTheOtherEffectsAreNotAnsweredEither) {
  keys_->Close();
  Effect effect;
  effect.token = Token(1);
  effect.kind.emplace<Effect::kQuiesceSync>();
  Deliver(effect);
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

TEST_F(KeyEffectsTest, AnAnswerAfterKeyEffectsWasDestroyedDoesNothing) {
  Deliver(ReadKeyEffect(1));
  mount_.reset();
  keys_.reset();
  sequence_.RunUntilIdle();
  Give(0, Status::kFound, FakeKey(32));
  EXPECT_TRUE(api_.secret_calls().empty());
  EXPECT_TRUE(api_.CallsOf("CompleteEffect").empty());
}

// The holder of the key is wiped once the key was answered, and
// a key that came too late is wiped as well (phi_core.h, "the host wipes
// its own copy after the call"; Mac DataCoreDeviceKey.swift:36-38).
TEST_F(KeyEffectsTest, TheKeysHolderIsWipedAfterTheAnswerAndAfterADrop) {
  Deliver(ReadKeyEffect(1));
  Give(0, Status::kFound, FakeKey(32));
  ASSERT_EQ(1u, api_.secret_calls().size());
  ASSERT_FALSE(Freed().empty());
  for (const std::vector<uint8_t>& storage : Freed()) {
    EXPECT_TRUE(AllZero(storage));
  }
  const size_t freed = Freed().size();

  Deliver(ReadKeyEffect(2));
  keys_->Close();
  sequence_.RunUntilIdle();
  Give(1, Status::kFound, FakeKey(32, 40));
  EXPECT_GT(Freed().size(), freed);
  for (const std::vector<uint8_t>& storage : Freed()) {
    EXPECT_EQ(32u, storage.size());
    EXPECT_TRUE(AllZero(storage));
  }
  EXPECT_EQ(1u, api_.secret_calls().size());
}

// A secret answer the core refuses is told to the notes once,
// with the kind and the status, and not sent again.
TEST_F(KeyEffectsTest, ARefusedSecretAnswerIsNotedOnceAndNotRetried) {
  api_.SetStatus("CompleteEffectSecret", CoreStatus::kUnknownEffect);
  Deliver(ReadKeyEffect(1));
  Give(0, Status::kFound, FakeKey(32));
  EXPECT_EQ(1u, api_.secret_calls().size());
  EXPECT_EQ((std::vector<std::pair<std::string, CoreStatus>>{
                {"read_device_key", CoreStatus::kUnknownEffect}}),
            notes_.refused);

  api_.SetStatus("CompleteEffect", CoreStatus::kInvalidHandle);
  Deliver(CreateKeyEffect(2));
  Give(1, Status::kAbsent);
  EXPECT_EQ(1u, api_.CallsOf("CompleteEffect").size());
  EXPECT_EQ((std::vector<std::pair<std::string, CoreStatus>>{
                {"read_device_key", CoreStatus::kUnknownEffect},
                {"create_device_key", CoreStatus::kInvalidHandle}}),
            notes_.refused);
}

// Every other sync effect gets the kernel's declined form
// (runtime::Declined, Swift Effect.declined()) at once on the pump
// thread.
TEST_F(KeyEffectsTest, TheOtherSyncEffectsAreDeclinedAsTheKernelDeclines) {
  std::vector<Effect> effects;
  auto add = [&effects](auto emplace) {
    Effect effect;
    effect.token = Token(effects.size() + 1);
    emplace(effect);
    effects.push_back(effect);
  };
  add([](Effect& e) { e.kind.emplace<Effect::kHttp>().path = "/v1"; });
  add([](Effect& e) { e.kind.emplace<Effect::kOpenInvalidationStream>(); });
  add([](Effect& e) { e.kind.emplace<Effect::kQuiesceSync>(); });
  add([](Effect& e) { e.kind.emplace<Effect::kSyncArtifacts>(); });
  add([](Effect& e) { e.kind.emplace<Effect::kDeviceKeyRotation>(); });
  add([](Effect& e) { e.kind.emplace<Effect::kDeviceKeyRemoval>(); });
  add([](Effect& e) { e.kind.emplace<Effect::kRemoveAccountData>(); });
  std::vector<FakeCoreApi::Call> expected;
  for (const Effect& effect : effects) {
    PumpEffect(effect);
    expected.push_back(
        {"CompleteEffect", kHandle, Encode(runtime::Declined(effect)), 0});
  }
  EXPECT_EQ(expected, api_.CallsOf("CompleteEffect"));
  EXPECT_TRUE(vault_.asked.empty());
}

TEST_F(KeyEffectsTest, ARefusedDeclineIsNotedOnTheSequence) {
  api_.SetStatus("CompleteEffect", CoreStatus::kUnknownEffect);
  Effect effect;
  effect.token = Token(1);
  effect.kind.emplace<Effect::kQuiesceSync>();
  PumpEffect(effect);
  EXPECT_TRUE(notes_.refused.empty());
  sequence_.RunUntilIdle();
  EXPECT_EQ((std::vector<std::pair<std::string, CoreStatus>>{
                {"quiesce_sync", CoreStatus::kUnknownEffect}}),
            notes_.refused);
}

}  // namespace
}  // namespace phi_datacore::sync
