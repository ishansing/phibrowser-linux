// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The synced settings' mirror on fakes: a
// fake preference file (fake_access.h), a fake store with scripted
// registers and answers, a fake poster. The contract: Mac's mirror on the
// data-core branch (phibrowser-mac 84ad0715,
// Sources/DataCore/DataCoreSyncedSettings.swift, "MAC" below) and a Linux
// choice, the held rule.

#include "client/synced_settings.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/access_controller.h"
#include "client/layout_mode.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// The registers of a store whose seven values are the preference file's
// defaults (access_controller.h; layout "balanced", layout_mode.h).
SyncedRegisters Defaults() {
  return {
      {SyncedSetting::kOpenNewTabPageOnCmdT, SyncedValue(true)},
      {SyncedSetting::kAlwaysShowUrlPath, SyncedValue(false)},
      {SyncedSetting::kSuppressCloseIncognitoSpaceWarning, SyncedValue(false)},
      {SyncedSetting::kLayoutMode, SyncedValue(std::string("balanced"))},
      {SyncedSetting::kAutoPictureInPictureMode,
       SyncedValue(std::string("normal"))},
      {SyncedSetting::kAppearance, SyncedValue(int64_t{0})},
      {SyncedSetting::kNewTabsAtTop, SyncedValue(false)},
  };
}

class FakeStore final : public SyncedSettingsStore {
 public:
  std::optional<SyncedRegisters> Registers() const override {
    return registers;
  }
  SyncedEditAnswer Edit(SyncedSetting key, const SyncedValue& value) override {
    edits.emplace_back(key, value);
    if (during_edit) {
      std::exchange(during_edit, nullptr)();
    }
    if (answer == SyncedEditAnswer::kTaken && registers) {
      (*registers)[key] = value;
    }
    return answer;
  }
  void SetListener(std::function<void()> listener) override {
    listener_ = std::move(listener);
  }
  // The store's settings changed: its notice.
  void Notify() {
    if (listener_) {
      listener_();
    }
  }

  std::optional<SyncedRegisters> registers;
  SyncedEditAnswer answer = SyncedEditAnswer::kTaken;
  std::vector<std::pair<SyncedSetting, SyncedValue>> edits;
  // Run once inside the next edit, before it answers.
  std::function<void()> during_edit;

 private:
  std::function<void()> listener_;
};

class SyncedSettingsTest : public testing::Test {
 protected:
  SyncedSettingsTest()
      : mirror_(
            prefs_,
            [this] { ++applied_; },
            [this](std::function<void()> task) {
              posted_.push_back(std::move(task));
              return true;
            }) {}

  // Runs the posted tasks, those they post included.
  void RunPosted() {
    while (!posted_.empty()) {
      std::function<void()> task = std::move(posted_.front());
      posted_.pop_front();
      task();
    }
  }

  FakePreferences prefs_;
  int applied_ = 0;
  std::deque<std::function<void()>> posted_;
  SyncedSettingsMirror mirror_;
};

// MAC changes :91-101 (first delivery: every key whose cache differs).
TEST_F(SyncedSettingsTest, TheFirstDeliveryWritesTheStoresValues) {
  prefs_.SetIntSetting(kUserAppearanceChoice, 1);
  FakeStore store;
  store.registers = Defaults();
  (*store.registers)[SyncedSetting::kAppearance] = SyncedValue(int64_t{2});
  mirror_.Follow(&store);
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 2);
  EXPECT_EQ(applied_, 1);
}

// A delivery that matches the file writes nothing.
TEST_F(SyncedSettingsTest, AFirstDeliveryEqualToTheFileWritesNothing) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  RunPosted();
  EXPECT_TRUE(prefs_.log.empty());
  EXPECT_EQ(applied_, 0);
  EXPECT_TRUE(store.edits.empty());
}

// Nothing is read before the registers are: the file keeps what it shows
// (MAC follow :205-210, deliver needs a snapshot).
TEST_F(SyncedSettingsTest, AStoreNotReadYetChangesNothing) {
  prefs_.SetIntSetting(kUserAppearanceChoice, 1);
  prefs_.log.clear();
  FakeStore store;
  mirror_.Follow(&store);
  mirror_.RequestSend();
  RunPosted();
  EXPECT_TRUE(prefs_.log.empty());
  EXPECT_TRUE(store.edits.empty());
}

// MAC changes :95-97: later only a key whose core value moved; a value
// the user changed here and that is not sent yet is not overwritten.
TEST_F(SyncedSettingsTest, ALaterDeliveryWritesOnlyWhatMoved) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  // The user's change, not sent yet (the fake file has no hook).
  prefs_.SetSetting(kNewTabsAtTop, true);
  (*store.registers)[SyncedSetting::kAppearance] = SyncedValue(int64_t{2});
  store.answer = SyncedEditAnswer::kRefused;  // No send changes the test.
  store.Notify();
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 2);
  EXPECT_TRUE(prefs_.Setting(kNewTabsAtTop));
  EXPECT_EQ(applied_, 1);
}

// The write hook: a write of a synced key that changes the file asks,
// a write that changes nothing and a write of another key do not (MAC
// DataCoreSettings.swift:128-139 watches the places).
TEST(SyncedWritesTest, OnlyAChangedSyncedKeyIsReported) {
  auto owned = std::make_unique<FakePreferences>();
  FakePreferences* file = owned.get();
  int writes = 0;
  std::unique_ptr<GlobalPreferences> watched =
      WatchSyncedWrites(std::move(owned), [&writes] { ++writes; });
  watched->SetSetting(kNewTabsAtTop, true);
  EXPECT_EQ(writes, 1);
  EXPECT_TRUE(file->Setting(kNewTabsAtTop));
  watched->SetSetting(kNewTabsAtTop, true);
  EXPECT_EQ(writes, 1);
  watched->SetSetting(kPeekViewEnabled, false);
  EXPECT_EQ(writes, 1);
  EXPECT_FALSE(file->Setting(kPeekViewEnabled));
  watched->SetIntSetting(kUserAppearanceChoice, 2);
  watched->SetStringSetting(kLayoutMode, "performance");
  watched->SetSetting(kAlwaysShowUrlPath, true);
  watched->SetSetting(kSuppressCloseIncognitoSpaceWarning, true);
  watched->SetSetting(kOpenNewTabPageOnCmdT, false);
  EXPECT_EQ(writes, 6);
  watched->SetStringSetting(kAutoPictureInPictureMode, "off");
  EXPECT_EQ(writes, 7);
  watched->SetStringSetting(kAutoPictureInPictureMode, "off");
  EXPECT_EQ(writes, 7);
  watched->SetStringSetting(kPeekPanelSize, "large");
  EXPECT_EQ(writes, 7);
  EXPECT_EQ(watched->IntSetting(kUserAppearanceChoice), 2);
}

// Two writes before the task ran: one task, one edit with the last
// value.
TEST_F(SyncedSettingsTest, TwoWritesBeforeTheTaskSendOneEdit) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  RunPosted();
  prefs_.SetIntSetting(kUserAppearanceChoice, 1);
  mirror_.RequestSend();
  prefs_.SetIntSetting(kUserAppearanceChoice, 2);
  mirror_.RequestSend();
  EXPECT_EQ(posted_.size(), 1u);
  EXPECT_TRUE(store.edits.empty());
  RunPosted();
  ASSERT_EQ(store.edits.size(), 1u);
  EXPECT_EQ(store.edits[0].first, SyncedSetting::kAppearance);
  EXPECT_EQ(store.edits[0].second, SyncedValue(int64_t{2}));
}

// The echo guard (MAC answered :254-255): the delivery of a taken
// value writes nothing and sends nothing.
TEST_F(SyncedSettingsTest, TheDeliveryOfATakenEditWritesNothing) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  prefs_.SetSetting(kNewTabsAtTop, true);
  mirror_.RequestSend();
  RunPosted();
  ASSERT_EQ(store.edits.size(), 1u);
  prefs_.log.clear();
  store.Notify();
  RunPosted();
  EXPECT_TRUE(prefs_.log.empty());
  EXPECT_EQ(applied_, 0);
  EXPECT_EQ(store.edits.size(), 1u);
}

// A refused edit puts the store's value back (MAC :256-258), once told.
TEST_F(SyncedSettingsTest, ARefusedEditPutsTheStoresValueBack) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  store.answer = SyncedEditAnswer::kRefused;
  prefs_.SetIntSetting(kUserAppearanceChoice, 2);
  prefs_.SetSetting(kNewTabsAtTop, true);
  mirror_.RequestSend();
  RunPosted();
  EXPECT_EQ(store.edits.size(), 2u);
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 0);
  EXPECT_FALSE(prefs_.Setting(kNewTabsAtTop));
  EXPECT_EQ(applied_, 1);
}

// The mount ended before the answer: nothing changes (MAC :250-252).
TEST_F(SyncedSettingsTest, AnEditWithoutAnAnswerChangesNothing) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  store.answer = SyncedEditAnswer::kNoAnswer;
  prefs_.SetIntSetting(kUserAppearanceChoice, 2);
  mirror_.RequestSend();
  RunPosted();
  EXPECT_EQ(store.edits.size(), 1u);
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 2);
  EXPECT_EQ(applied_, 0);
}

// "comfortable" is kept in the file and shown as Balanced; it is not
// answered with "balanced" (MAC SyncableSettings.swift:148-151).
TEST_F(SyncedSettingsTest, ComfortableIsKeptAndReadAsBalanced) {
  FakeStore store;
  store.registers = Defaults();
  (*store.registers)[SyncedSetting::kLayoutMode] =
      SyncedValue(std::string("comfortable"));
  mirror_.Follow(&store);
  RunPosted();
  EXPECT_EQ(prefs_.StringSetting(kLayoutMode), "comfortable");
  EXPECT_EQ(ReadLayoutMode(prefs_), LayoutMode::kBalanced);
  EXPECT_TRUE(store.edits.empty());
}

// Another device's "parked" (Mac AutoPictureInPictureMode,
// PhiPreferences.swift:56-59; the write guard takes it,
// SyncableSettings.swift:165-166) arrives, is kept and is not answered; a
// press of the switch replaces it.
TEST_F(SyncedSettingsTest, ParkedIsKeptUntilTheUserChangesIt) {
  FakeStore store;
  store.registers = Defaults();
  (*store.registers)[SyncedSetting::kAutoPictureInPictureMode] =
      SyncedValue(std::string("parked"));
  mirror_.Follow(&store);
  RunPosted();
  EXPECT_EQ(prefs_.StringSetting(kAutoPictureInPictureMode), "parked");
  EXPECT_EQ(applied_, 1);
  EXPECT_TRUE(store.edits.empty());
  prefs_.SetStringSetting(kAutoPictureInPictureMode, "off");
  mirror_.RequestSend();
  RunPosted();
  ASSERT_EQ(store.edits.size(), 1u);
  EXPECT_EQ(store.edits[0].first, SyncedSetting::kAutoPictureInPictureMode);
  EXPECT_EQ(store.edits[0].second, SyncedValue(std::string("off")));
}

// A held picture-in-picture value behaves as the other held keys.
TEST_F(SyncedSettingsTest, AHeldPictureInPictureIsSentOnlyAfterAChange) {
  FakeStore store;
  store.registers = Defaults();
  (*store.registers)[SyncedSetting::kAutoPictureInPictureMode] = std::nullopt;
  mirror_.Follow(&store);
  RunPosted();
  EXPECT_TRUE(prefs_.log.empty());
  EXPECT_TRUE(store.edits.empty());
  prefs_.SetStringSetting(kAutoPictureInPictureMode, "off");
  mirror_.RequestSend();
  RunPosted();
  ASSERT_EQ(store.edits.size(), 1u);
  EXPECT_EQ(store.edits[0].second, SyncedValue(std::string("off")));
}

// A missing layoutMode stays missing.
TEST_F(SyncedSettingsTest, AMissingLayoutStaysMissingUnderBalanced) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  RunPosted();
  EXPECT_EQ(prefs_.strings.count(kLayoutMode.name), 0u);
}

// A value outside the key's set is not written (MAC write guards).
TEST(SyncedSettingReadTest, TheWriterKeepsOutValuesTheKeyDoesNotTake) {
  FakePreferences prefs;
  EXPECT_FALSE(WriteSyncedSetting(prefs, SyncedSetting::kLayoutMode,
                                  SyncedValue(std::string("sideways"))));
  EXPECT_FALSE(WriteSyncedSetting(prefs, SyncedSetting::kAppearance,
                                  SyncedValue(int64_t{3})));
  EXPECT_FALSE(WriteSyncedSetting(prefs,
                                  SyncedSetting::kAutoPictureInPictureMode,
                                  SyncedValue(std::string("sometimes"))));
  EXPECT_FALSE(WriteSyncedSetting(
      prefs, SyncedSetting::kAutoPictureInPictureMode, SyncedValue(true)));
  EXPECT_FALSE(WriteSyncedSetting(prefs, SyncedSetting::kNewTabsAtTop,
                                  SyncedValue(int64_t{1})));
  EXPECT_TRUE(prefs.log.empty());
  EXPECT_TRUE(WriteSyncedSetting(prefs, SyncedSetting::kLayoutMode,
                                 SyncedValue(std::string("performance"))));
  EXPECT_TRUE(WriteSyncedSetting(prefs, SyncedSetting::kAppearance,
                                 SyncedValue(int64_t{2})));
  EXPECT_TRUE(WriteSyncedSetting(prefs, SyncedSetting::kAlwaysShowUrlPath,
                                 SyncedValue(true)));
  EXPECT_EQ(prefs.StringSetting(kLayoutMode), "performance");
  EXPECT_EQ(prefs.IntSetting(kUserAppearanceChoice), 2);
  EXPECT_TRUE(prefs.Setting(kAlwaysShowUrlPath));
  for (const char* mode : {"off", "normal", "parked"}) {
    EXPECT_TRUE(WriteSyncedSetting(prefs,
                                   SyncedSetting::kAutoPictureInPictureMode,
                                   SyncedValue(std::string(mode))));
    EXPECT_EQ(prefs.StringSetting(kAutoPictureInPictureMode), mode);
  }
}

// A held register is never written and is sent only
// after the user changed the key on this device.
TEST_F(SyncedSettingsTest, AHeldKeyIsSentOnlyAfterTheUserChangedIt) {
  prefs_.SetIntSetting(kUserAppearanceChoice, 1);
  prefs_.log.clear();
  FakeStore store;
  store.registers = Defaults();
  (*store.registers)[SyncedSetting::kAppearance] = std::nullopt;
  mirror_.Follow(&store);
  RunPosted();
  store.Notify();
  RunPosted();
  EXPECT_TRUE(prefs_.log.empty());
  EXPECT_TRUE(store.edits.empty());
  prefs_.SetIntSetting(kUserAppearanceChoice, 2);
  mirror_.RequestSend();
  RunPosted();
  ASSERT_EQ(store.edits.size(), 1u);
  EXPECT_EQ(store.edits[0].second, SyncedValue(int64_t{2}));
}

// Another store: what the first delivered is forgotten, the new one's
// first delivery applies, a notice of the first changes nothing (MAC follow
// :205-210; docs/phi-data-core.md "The settings of the followed mount
// only").
TEST_F(SyncedSettingsTest, OnlyTheFollowedStoreCounts) {
  FakeStore first;
  first.registers = Defaults();
  mirror_.Follow(&first);
  FakeStore second;
  second.registers = Defaults();
  (*second.registers)[SyncedSetting::kAppearance] = SyncedValue(int64_t{2});
  mirror_.Follow(&second);
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 2);
  (*first.registers)[SyncedSetting::kAppearance] = SyncedValue(int64_t{1});
  first.Notify();
  RunPosted();
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 2);
  EXPECT_TRUE(first.edits.empty());
  EXPECT_TRUE(second.edits.empty());
}

// The answer of an edit sent to a store the mirror no longer follows
// counts for nothing in the next store's registers (the mount ended).
TEST_F(SyncedSettingsTest, AnAnswerOfTheOldStoreIsNotTheNextStores) {
  FakeStore first;
  first.registers = Defaults();
  mirror_.Follow(&first);
  FakeStore second;
  second.registers = Defaults();
  first.during_edit = [&] { mirror_.Follow(&second); };
  prefs_.SetSetting(kAlwaysShowUrlPath, true);
  mirror_.RequestSend();
  RunPosted();
  ASSERT_EQ(first.edits.size(), 1u);
  EXPECT_FALSE(prefs_.Setting(kAlwaysShowUrlPath));
  prefs_.SetSetting(kAlwaysShowUrlPath, true);
  mirror_.RequestSend();
  RunPosted();
  ASSERT_EQ(second.edits.size(), 1u);
  EXPECT_EQ(second.edits[0].first, SyncedSetting::kAlwaysShowUrlPath);
  EXPECT_EQ(second.edits[0].second, SyncedValue(true));
}

// The first delivery of the next store replaces a value the user
// changed before it (MAC: "the first delivery replaces it").
TEST_F(SyncedSettingsTest, TheNextStoresFirstDeliveryReplacesTheFile) {
  FakeStore first;
  first.registers = Defaults();
  mirror_.Follow(&first);
  prefs_.SetSetting(kAlwaysShowUrlPath, true);
  FakeStore second;
  second.registers = Defaults();
  mirror_.Follow(&second);
  RunPosted();
  EXPECT_FALSE(prefs_.Setting(kAlwaysShowUrlPath));
  EXPECT_TRUE(second.edits.empty());
}

// No store (the old store, a placeholder): nothing is sent, the file
// keeps its writes.
TEST_F(SyncedSettingsTest, WithoutAStoreTheFileKeepsItsWrites) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  mirror_.Follow(nullptr);
  prefs_.SetIntSetting(kUserAppearanceChoice, 2);
  mirror_.RequestSend();
  RunPosted();
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 2);
  EXPECT_TRUE(store.edits.empty());
}

// The reader the capture uses.
TEST(SyncedSettingReadTest, TheReaderGivesTheStoresValues) {
  FakePreferences prefs;
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kOpenNewTabPageOnCmdT),
            SyncedValue(true));
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kNewTabsAtTop),
            SyncedValue(false));
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kAppearance),
            SyncedValue(int64_t{0}));
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kLayoutMode),
            SyncedValue(std::string("balanced")));
  // Mac loadAutoPictureInPictureMode (PhiPreferences.swift:315-323).
  const auto picture = [&prefs] {
    return ReadSyncedSetting(prefs, SyncedSetting::kAutoPictureInPictureMode);
  };
  EXPECT_EQ(picture(), SyncedValue(std::string("normal")));
  prefs.SetStringSetting(kAutoPictureInPictureMode, "sometimes");
  EXPECT_EQ(picture(), SyncedValue(std::string("normal")));
  for (const char* mode : {"off", "parked", "normal"}) {
    prefs.SetStringSetting(kAutoPictureInPictureMode, mode);
    EXPECT_EQ(picture(), SyncedValue(std::string(mode)));
  }
  prefs.SetStringSetting(kLayoutMode, "comfortable");
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kLayoutMode),
            SyncedValue(std::string("comfortable")));
  prefs.SetStringSetting(kLayoutMode, "sideways");
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kLayoutMode),
            SyncedValue(std::string("balanced")));
  prefs.SetStringSetting(kLayoutMode, "performance");
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kLayoutMode),
            SyncedValue(std::string("performance")));
  prefs.SetIntSetting(kUserAppearanceChoice, 2);
  prefs.SetSetting(kSuppressCloseIncognitoSpaceWarning, true);
  prefs.SetSetting(kAlwaysShowUrlPath, true);
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kAppearance),
            SyncedValue(int64_t{2}));
  EXPECT_EQ(ReadSyncedSetting(
                prefs, SyncedSetting::kSuppressCloseIncognitoSpaceWarning),
            SyncedValue(true));
  EXPECT_EQ(ReadSyncedSetting(prefs, SyncedSetting::kAlwaysShowUrlPath),
            SyncedValue(true));
}

// The held rule. MAC changes :95-96: a register new within the mount (the
// first rows came after the first delivery) keeps the file's value, which
// is then sent.
TEST_F(SyncedSettingsTest, ARegisterNewWithinTheMountKeepsTheFilesValue) {
  prefs_.SetIntSetting(kUserAppearanceChoice, 1);
  FakeStore store;
  store.registers = SyncedRegisters();
  mirror_.Follow(&store);
  store.registers = Defaults();
  store.Notify();
  EXPECT_EQ(prefs_.IntSetting(kUserAppearanceChoice), 1);
  EXPECT_EQ(applied_, 0);
  RunPosted();
  ASSERT_EQ(store.edits.size(), 1u);
  EXPECT_EQ(store.edits[0].first, SyncedSetting::kAppearance);
  EXPECT_EQ(store.edits[0].second, SyncedValue(int64_t{1}));
}

// The held rule. MAC deliver :221: a delivery sends what still differs right
// after its writes.
TEST_F(SyncedSettingsTest, ADeliverySendsWhatStillDiffers) {
  FakeStore store;
  store.registers = Defaults();
  mirror_.Follow(&store);
  RunPosted();
  // A change of the file the hook did not see (no RequestSend).
  prefs_.SetSetting(kAlwaysShowUrlPath, true);
  store.Notify();
  RunPosted();
  ASSERT_EQ(store.edits.size(), 1u);
  EXPECT_EQ(store.edits[0].first, SyncedSetting::kAlwaysShowUrlPath);
  EXPECT_EQ(store.edits[0].second, SyncedValue(true));
}

// A posted task of a mirror that is gone does nothing.
TEST(SyncedSettingsLifetimeTest, APostedSendOutlivesNoMirror) {
  FakePreferences prefs;
  std::deque<std::function<void()>> posted;
  FakeStore store;
  store.registers = Defaults();
  {
    SyncedSettingsMirror mirror(
        prefs, [] {},
        [&posted](std::function<void()> task) {
          posted.push_back(std::move(task));
          return true;
        });
    mirror.Follow(&store);
    prefs.SetIntSetting(kUserAppearanceChoice, 2);
    mirror.RequestSend();
  }
  ASSERT_FALSE(posted.empty());
  for (auto& task : posted) {
    task();
  }
  EXPECT_TRUE(store.edits.empty());
}

}  // namespace
}  // namespace phi_client
