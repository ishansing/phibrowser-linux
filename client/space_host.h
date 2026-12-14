// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SPACE_HOST_H_
#define CLIENT_SPACE_HOST_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/bookmark_store.h"
#include "client/pin_store.h"
#include "client/session_restore/restore_record.h"
#include "client/space_model.h"
#include "client/url_rule_store.h"

namespace phi_client {

class SyncedSettingsStore;  // client/synced_settings.h

// Why the account's local store did not open (for the store-open
// notices).
enum class StoreOpenFailure {
  kNone,      // It opened (or this source has no store).
  kNewerApp,  // The store was updated by a newer Phi (Mac
              // LocalStore.swift:136).
  kOther,     // Any other failure.
  // The data core could not open the account's data: a mount that is
  // unavailable or ended before ready, or a first read that failed (Mac
  // DataCoreSyncReport.swift `mountFailed`).
  kAccountDataUnavailable,
  // The data core may not take the account's data: no account directory,
  // or a mount request that cannot be made or that the core refuses
  // (Mac DataCoreSyncReport.swift `refused`, set where the
  // admission refuses, AccountDataCore.swift:574-584).
  kAccountDataRefused,
};

// Which parts of a source's store changed under the shell: a
// store that can change without the shell
// writing (the data core: another device, an agent) says so after the
// change is readable through the source.
struct StoreChange {
  bool spaces = false;
  bool pins = false;
  bool bookmarks = false;
  bool rules = false;
};

// What became of a profile deletion a store was asked to make
// (SpaceSource::DeleteProfile).
enum class ProfileDeletion {
  // The store holds nothing of the profile: the caller deletes the native
  // profile itself, as with the client core's store.
  kNotHandled,
  // The native profile and the store's rows of it are deleted.
  kDeleted,
  // A Space of the profile is live in the store: nothing changed.
  kInUse,
  // Refused or not finished: the caller reports a failure.
  kFailed,
};

// Whether the shell still holds a Space (SpaceSourceObserver::Holds).
enum class SpaceHold {
  kNone,     // No Phi window shows it and none of its windows is parked.
  kHeld,     // A Phi window shows it, or one of its windows is parked.
  kUnknown,  // The observer cannot tell.
};

// Told when a source's store changed (SpaceSource::SetObserver). Called on
// the UI thread, never from inside a call into the source.
class SpaceSourceObserver {
 public:
  virtual void OnStoreChanged(const StoreChange& change) = 0;
  // Whether the shell still holds `space_id` (the
  // data core's hide_space asks it inside DeleteSpace). A query only:
  // it selects, closes and posts nothing, so the source may call it from
  // inside a call into the source, unlike OnStoreChanged. A Browser of the
  // Space that the shell already asked to close does not hold it (its
  // close runs from a later task, phi_linux_shell_api.h rule 35).
  virtual SpaceHold Holds(const std::string& /*space_id*/) const {
    return SpaceHold::kUnknown;
  }
  // The source's store ended without the client asking (the data core:
  // an end that is not "closed by the host", datacore/runtime/mount.cc
  // Mount::End); the last views stay, read-only. Unlike
  // OnStoreChanged it may come from inside a call into the source (a
  // write's wait): the observer only records and posts; it never calls the
  // source or destroys it from here.
  virtual void OnStoreEnded() {}

 protected:
  ~SpaceSourceObserver() = default;
};

// Where the Space list and the last active Space live (the account's local
// store and defaults). The real one is
// core_space_source.h; a unit test's is a fake.
class SpaceSource {
 public:
  virtual ~SpaceSource() = default;
  // The Spaces in list order. Never empty: a store that is not usable gives a
  // single built-in default Space (as Windows does when the store did not
  // open).
  virtual std::vector<SpaceInfo> LoadSpaces() = 0;
  // The Space the user last switched to, "" when none was recorded.
  virtual std::string LastActiveSpace() = 0;
  virtual void SaveLastActiveSpace(const std::string& space_id) = 0;
  // Makes a Space as `space` says (name, colour, icon, theme and the profile
  // its Browsers will be created in; `space.id` is ignored) and puts it right
  // after `after_space_id` in the list (Mac afterSpaceId, appended when that
  // Space is not in the list). Returns the new id, "" when the store refuses
  // (it is not open): nothing is then changed.
  virtual std::string CreateSpace(const SpaceInfo& space,
                                  const std::string& after_space_id) = 0;
  // Writes a Space's name or icon (Mac LocalStore.updateSpace, whose
  // updatedDate moves). False when the store refuses; nothing changes then.
  // `name` / `icon` nullopt: left as they are.
  virtual bool UpdateSpace(const std::string& space_id,
                           const std::optional<std::string>& name,
                           const std::optional<std::string>& icon) = 0;
  // Pins `theme` (a built-in theme id) to the Space: in the data core with
  // the colour it resolves to (Mac SpaceManager.swift:7377-7396), in the old
  // store in the account defaults (spaceThemeIds). False when it could not be
  // kept.
  virtual bool SetSpaceTheme(const std::string& space_id,
                             const std::string& theme) = 0;
  // Deletes the Space with everything of its own (Mac deleteSpaceCascade):
  // the rows, and its theme id in the defaults. `new_default_space` non-empty
  // hands the default role to it in the same write (Mac SpaceManager.swift:
  // 6578-6590). False when the store refuses; nothing changes then.
  // Before the call the caller has taken every Phi window off the Space,
  // asked its Browsers to close and dropped its parked windows (the
  // controller's DeleteSpace, in Mac's order, SpaceManager.swift:6785-6793):
  // the data core's source asks the observer (Holds) whether any is left
  // and deletes only when none is. The data core
  // hands the default role over itself and ignores `new_default_space`.
  virtual bool DeleteSpace(const std::string& space_id,
                           const std::string& new_default_space) = 0;
  // Binds the Space to `profile_id` (Mac LocalStore.changeSpaceProfile,
  // LocalStore+Space.swift:204-260; the core's ChangeSpaceProfile): its
  // bookmarks and folders move with it, pinned tabs kept per profile stay.
  // False when the store refuses (the default Space, an unknown Space, the
  // same profile, the store not open); nothing changes then.
  virtual bool ChangeSpaceProfile(const std::string& space_id,
                                  const std::string& profile_id) = 0;
  // The Space the default role was last handed to ("" when never): the
  // account's defaultSpaceId (Mac SpaceManager.currentDefaultSpaceId).
  virtual std::string DefaultSpace() = 0;
  // The sidebar width the account last kept (Mac AccountUserDefaults
  // lastKnownSidebarWidth), 0 when none was stored. Not clamped.
  virtual int32_t LastSidebarWidth() { return 0; }
  // Keeps `width` for the account; zero or a negative number is not written
  // (Mac AccountUserDefaults.swift:395-399).
  virtual void SaveSidebarWidth(int32_t /*width*/) {}
  // The session restore record (Mac AccountUserDefaults slotsRestoreSnapshot,
  // AccountUserDefaults.swift:343-353): one entry per Phi window, read when
  // the account's first window opens. Empty when none was kept.
  virtual session_restore::RestoreRecord LoadRestoreRecord() { return {}; }
  // Replaces the record; false when it could not be kept (nothing changes).
  virtual bool SaveRestoreRecord(
      const session_restore::RestoreRecord& /*record*/) {
    return false;
  }
  // The pinned records of the same store (null when this source has none).
  // Owned by the source.
  virtual PinStore* Pins() { return nullptr; }
  // The bookmark trees and their expanded states of the same store (null
  // when this source has none). Owned by the source.
  virtual BookmarkStore* Bookmarks() { return nullptr; }
  // The Space URL rules of the same store (null when this source has none).
  // Owned by the source.
  virtual UrlRuleStore* UrlRules() { return nullptr; }
  // The synced settings of the same store, which the
  // preference file mirrors (synced_settings.h); null when this source has
  // none (the client core's store keeps no settings). Owned by the source.
  virtual SyncedSettingsStore* Settings() { return nullptr; }
  // The one observer told of changes to the store that the shell did not
  // write; null stops telling. The source does not own it: the observer
  // stays alive until it is replaced or cleared (the controller clears it
  // when it is given another source). A source whose store changes only
  // through its own calls never calls it (the default).
  virtual void SetObserver(SpaceSourceObserver* /*observer*/) {}
  // Why the store did not open; kNone when it did. Fixed at construction.
  virtual StoreOpenFailure OpenFailure() const {
    return StoreOpenFailure::kNone;
  }
  // The framework's profile list may have changed (a profile created,
  // deleted or loaded): a store that keeps profile rows follows it now
  // (the data core's FollowNativeProfiles). UI
  // thread, never from inside a call into the source. The client core's
  // store keeps no such rows (the default does nothing).
  virtual void FollowNativeProfiles() {}
  // The user deletes `profile_id`, which no Space of the shell uses
  // (checked by the caller): a store that keeps profile rows deletes
  // the native profile and its rows itself (the data core's
  // DeleteLocalProfile and its delete_profile effect). UI thread, never
  // from inside a call into the source. The client core's store answers
  // kNotHandled (the default): the caller deletes natively, then
  // PinStore::ForgetProfile.
  virtual ProfileDeletion DeleteProfile(const std::string& /*profile_id*/) {
    return ProfileDeletion::kNotHandled;
  }
};

// A parked window a whole Phi window's close takes along (PhiFramework::
// WindowCloseGhost; Mac windowCloseGhosts(for:), SpaceManager.swift:
// 4676-4685).
struct WindowCloseGhost {
  int64_t window_id = 0;  // Its previous-session id, as the framework parks it.
  std::string space;      // The Space it is parked for.
  std::string profile;    // That Space's profile (directory basename).
};

// What the client asks of the browser to give a Space an instance: the part
// of the shared ABI it uses, so a unit test can stand in for the framework.
class InstanceHost {
 public:
  virtual ~InstanceHost() = default;
  // PhiFramework::RequestBrowser for a kSpace Browser in the profile
  // `profile_id` (the Space's, never a default).
  // The announcement comes later with the returned token. 0: the
  // request could not be started (unknown profile).
  virtual uint64_t RequestSpaceBrowser(const char* profile_id) = 0;
  // PhiFramework::RequestBrowser for an Incognito Space's Browser: kSpace,
  // off the record, in the one session all Incognito Spaces share
  // (phi_framework_api.h CreateRequest::incognito). 0: refused.
  virtual uint64_t RequestIncognitoSpaceBrowser() = 0;
  // PhiFramework::SetWindowSpace, once per Browser.
  virtual void SetWindowSpace(int64_t window_id, const char* space_id) = 0;
  // PhiFramework::SetSpaceRoutingTable: replaces the framework's Space URL
  // routing table (url_routing_table.h makes the JSON).
  virtual void SetSpaceRoutingTable(const char* json) = 0;
  // PhiFramework::SetSpaceMenu: replaces the Space list of the page context
  // menu's "Open Link in Space" (space_menu.h makes the JSON).
  virtual void SetSpaceMenu(const char* json) = 0;
  // PhiFramework::MaterializeGhostWindow: rebuilds a parked window of the
  // last session; 0 rebuilt (or started, its profile loading), 1 refused for
  // now, 2 no such ghost. The Browser may arrive before this returns.
  virtual int MaterializeGhostWindow(const char* /*profile_id*/,
                                     int /*window_id*/) {
    return 1;
  }
  // PhiFramework::DropGhostWindow: discards a parked window; false when its
  // profile is not loaded or no such window is parked.
  virtual bool DropGhostWindow(const char* /*profile_id*/, int /*window_id*/) {
    return false;
  }
  // PhiFramework::SetWindowClose: the user closes a whole Phi window whose
  // Space instances are `members`, `front` the presented one (0 for none),
  // taking its parked windows `ghosts` along; an empty `close_id` takes the
  // record back for `members` and `ghosts`.
  virtual void SetWindowClose(const std::string& /*close_id*/,
                              const std::vector<int64_t>& /*members*/,
                              int64_t /*front*/,
                              const std::vector<WindowCloseGhost>& /*ghosts*/) {
  }
  // PhiFramework::MarkWindowRecordsNothingOnClose: closing `window_id` after
  // this puts nothing on the recently-closed list.
  virtual void MarkWindowRecordsNothingOnClose(int64_t /*window_id*/) {}
};

// InstanceHost over the framework given to OnFrameworkReady. Does nothing
// (token 0) while there is none.
class FrameworkInstanceHost final : public InstanceHost {
 public:
  void set_framework(phi_framework::PhiFramework* framework) {
    framework_ = framework;
  }
  uint64_t RequestSpaceBrowser(const char* profile_id) override;
  uint64_t RequestIncognitoSpaceBrowser() override;
  void SetWindowSpace(int64_t window_id, const char* space_id) override;
  void SetSpaceRoutingTable(const char* json) override;
  void SetSpaceMenu(const char* json) override;
  int MaterializeGhostWindow(const char* profile_id, int window_id) override;
  bool DropGhostWindow(const char* profile_id, int window_id) override;
  void SetWindowClose(const std::string& close_id,
                      const std::vector<int64_t>& members,
                      int64_t front,
                      const std::vector<WindowCloseGhost>& ghosts) override;
  void MarkWindowRecordsNothingOnClose(int64_t window_id) override;

 private:
  phi_framework::PhiFramework* framework_ = nullptr;
};

}  // namespace phi_client

#endif  // CLIENT_SPACE_HOST_H_
