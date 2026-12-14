// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_SYNC_SETUP_SOURCE_H_
#define CLIENT_STORE_SYNC_SETUP_SOURCE_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// One opened setup of sync on this device, as the settings side sees it
// standard types only, so that code outside client/store/ never sees the
// kernel's headers (data_core_host.h's rule). The values are the words of the
// settings protocol (protocol/README.md "Settings window", member
// "sync.setup"); the page has the texts.

namespace phi_client {

// The rows of the pairing pages: the flow's draft as the page shows it (Mac
// DataCoreSetupView.swift:555-786, "VIEW"). Ids and names as the core gave
// them.
//
// A value of a Space's field in "What changes": `kind` "text" or "icon"
// with |text|, "percent" with |percent|, "default" (VIEW:805-814: a value
// the core left out shows as the default too).
struct SyncPairingValue {
  std::string kind = "default";
  std::string text;
  int64_t percent = 0;

  bool operator==(const SyncPairingValue&) const = default;
};
struct SyncPairingChange {
  // "name", "icon", "color", "theme", "opacity_light", "opacity_dark".
  std::string field;
  SyncPairingValue local;
  SyncPairingValue account;

  bool operator==(const SyncPairingChange&) const = default;
};
// What a chosen Space of the account overwrites on this device's Space.
struct SyncPairingOverwrite {
  std::string space;
  std::string name;
  std::vector<SyncPairingChange> changes;

  bool operator==(const SyncPairingOverwrite&) const = default;
};
// A Profile of this device (VIEW:639-655).
struct SyncPairingProfile {
  std::string id;
  std::string name;
  // Its menu is disabled: the review or the evaluation fixed it.
  bool fixed = false;
  // The row's choice: the account Profile it stands for, or a new Profile
  // of the account; neither: none chosen (the menu reads "Register as
  // new", VIEW:645).
  std::string selection;
  bool register_new = false;
  // The account Profiles it may stand for (the last evaluation's).
  std::vector<std::string> options;

  bool operator==(const SyncPairingProfile&) const = default;
};
// A Profile of the account; no |name| when this device cannot read it.
struct SyncPairingAccountProfile {
  std::string id;
  std::optional<std::string> name;

  bool operator==(const SyncPairingAccountProfile&) const = default;
};
// An account Profile that no Profile of this device stands for by its own
// row (VIEW:657-683).
struct SyncPairingAccountRow {
  std::string account_profile;
  // "none" (not on this device), "create" or "adopt" with |adopted_by|.
  std::string choice = "none";
  std::string adopted_by;
  bool creatable = false;
  // The Profiles of this device that may adopt it.
  std::vector<std::string> adopters;

  bool operator==(const SyncPairingAccountRow&) const = default;
};
// A Space of this device (VIEW:730-753).
struct SyncPairingSpace {
  std::string id;
  std::string name;
  // The row's choice: an account Space, or a new Space; neither: none
  // chosen ("Choose...").
  std::string account_space;
  bool add_as_new = false;
  std::vector<std::string> options;

  bool operator==(const SyncPairingSpace&) const = default;
};
struct SyncPairingAccountSpace {
  std::string id;
  std::string name;

  bool operator==(const SyncPairingAccountSpace&) const = default;
};
struct SyncPairingRows {
  // The account's entities this device could not read (VIEW:569).
  uint64_t skipped = 0;
  std::vector<SyncPairingProfile> profiles;
  std::vector<SyncPairingAccountProfile> account_profiles;
  std::vector<SyncPairingAccountRow> account_rows;
  std::vector<SyncPairingSpace> spaces;
  std::vector<SyncPairingAccountSpace> account_spaces;
  std::vector<SyncPairingOverwrite> overwrites;
  uint64_t unassigned_account_spaces = 0;
  // The choices are a plan: Finish may be pressed (VIEW:590).
  bool complete = false;

  bool operator==(const SyncPairingRows&) const = default;
};

// The offer of "Use your account's data" (Mac DataCoreReplaceOffer,
// REPL:116-140): the counts of the core's plan as the confirmation shows them
// (folders and holds_data are not shown).
struct SyncReplaceOffer {
  struct Items {
    uint64_t bookmarks = 0;
    uint64_t pins = 0;
    uint64_t rules = 0;
    bool operator==(const Items&) const = default;
  };
  // False: the account's default Space cannot be used (DEFAULT_UNAVAILABLE),
  // the confirmation shows no Replace.
  bool replaceable = false;
  uint64_t device_profiles = 0;
  uint64_t device_spaces = 0;
  uint64_t device_bookmarks = 0;
  uint64_t device_pins = 0;
  uint64_t device_rules = 0;
  uint64_t account_profiles = 0;
  uint64_t account_spaces = 0;
  // Nullopt when the core does not know them.
  std::optional<Items> account_items;
  // The names of the Profiles the replace removes, in the plan's order (the
  // native id when the review has no name).
  std::vector<std::string> removed_profiles;

  bool operator==(const SyncReplaceOffer&) const = default;
};

struct SyncSetupSnapshot {
  // "checking", "introduction", "recovery_code", "confirm_code", "working",
  // "done", "cancelled", "problem"; the words of the other pages
  // ("join_method", "join_code", "waiting_for_approval", "approval_denied",
  // "approval_expired", "pairing", "method", "confirm_replace", "replacing",
  // "replace_retry", "replace_refused", "start_over_explanation",
  // "start_over_signing_in", "start_over_waiting", "start_over_ready",
  // "start_over_ended"); and "closed": the setup closed (never sent: the owner
  // drops the source).
  std::string page = "checking";
  // "confirm_code", "join_code": the code typed last opened nothing.
  bool wrong_code = false;
  // "confirm_code": the core still holds the code of new keys.
  bool can_show_again = false;
  // With "problem" only: "not_signed_in", "unavailable", "device_key_missing",
  // "device_key_changed", "busy", "too_many_pending", "not_joinable",
  // "profiles_unavailable", "profile_unresolved", "failed"; starting over's
  // "start_over_not_sent", "stale_sign_in", "start_over_not_finished",
  // "start_over_not_cancelled".
  std::string problem;
  // With "cancelled" only: the service keeps this device in its list.
  bool device_stays = false;
  // With "waiting_for_approval" only: the code the user compares on the
  // approving device, as the core gave it (no secret), and when the request
  // stops waiting, in milliseconds since 1970 (0: not known). The code also
  // with "start_over_waiting" (empty after the service's TOO_EARLY until the
  // next read) and "start_over_ready".
  std::string verification_code;
  int64_t expires_ms = 0;
  // The page reads its request at every Tick() (the waiting page).
  bool polls = false;
  // With "pairing" only: the step ("profiles", "spaces", "review"), the note
  // ("incomplete", "refused", "reviewed_again", "profile_not_created"; empty:
  // none), whether the core evaluates a choice, and the rows.
  std::string step;
  std::string note;
  bool evaluating = false;
  std::optional<SyncPairingRows> pairing;
  // With "method" and "confirm_replace" only: the offer.
  std::optional<SyncReplaceOffer> offer;
  // With "confirm_replace" only: the plan changed since it was shown.
  bool plan_changed = false;
  // With "replace_refused" only: "not_current", "importing",
  // "agent_running", "default_space", "windows_stayed", "unknown",
  // "history", "pending_work", "imported_data", "profile_not_deletable".
  std::string refusal;
  // Starting sync over. With "join_method" only: the third choice is offered.
  bool offers_start_over = false;
  // With "start_over_explanation" only: "sign_in_failed", "wrong_account"
  // after a sign-in that did not go through; empty: none.
  std::string start_over_note;
  // In milliseconds since 1970, the service's: with "start_over_waiting",
  // from when the data may be deleted; with "start_over_ended"
  // "request_exists", the other request's date (0: none named).
  int64_t execute_after_ms = 0;
  // With "start_over_ended" only: "devices_active", "blocked",
  // "request_exists", "denied", "expired".
  std::string start_over_end;
  // With "start_over_ended" "devices_active" or "blocked": when a device of
  // the account was last active (0: not said).
  int64_t last_active_ms = 0;

  bool operator==(const SyncSetupSnapshot&) const = default;
};

// UI thread only. Destroying it destroys the setup, and with it a recovery
// code that a page held (Mac DataCoreSyncPaneView.swift:149-156).
class SyncSetupSource {
 public:
  virtual ~SyncSetupSource() = default;

  virtual SyncSetupSnapshot Snapshot() const = 0;
  // The code of new keys while the page is "recovery_code"; empty
  // otherwise. Valid until the next call into the source.
  virtual std::string_view RecoveryCode() const = 0;

  // The setup's inputs (datacore/sync/setup_flow.h); each acts only on the
  // pages the flow names. Start once, after the callbacks are set.
  virtual void Start() = 0;
  virtual void Begin() = 0;
  virtual void CodeSaved() = 0;
  virtual void ShowCodeAgain() = 0;
  // The code is passed on and not kept.
  virtual void Confirm(std::string_view code) = 0;
  virtual void Retry() = 0;
  virtual void Cancel() = 0;
  // The join of a device to an account that has keys.
  virtual void ChooseRecoveryCode() = 0;
  virtual void RequestApproval() = 0;
  virtual void UseRecoveryCode() = 0;
  // The code is passed on and not kept.
  virtual void Join(std::string_view code) = 0;
  // One read of the waiting request while Snapshot().polls; the owner's
  // 3 s timer calls it.
  virtual void Tick() = 0;
  // The pairing pages (setup_flow.h). The ids are not checked here: the caller
  // passes those of Snapshot().pairing.
  //
  // A Profile of this device stands for |account_profile| ("" : it becomes
  // a new Profile of the account).
  virtual void ChooseProfile(const std::string& local,
                             const std::string& account_profile) = 0;
  // A Profile of the account: |choice| "none", "create" or "adopt" (by
  // |adopted_by|).
  virtual void ChooseAccountProfile(const std::string& account,
                                    std::string_view choice,
                                    const std::string& adopted_by) = 0;
  // A Space of this device takes |account_space| ("": a new Space).
  virtual void ChooseSpace(const std::string& local,
                           const std::string& account_space) = 0;
  virtual void PairingContinue() = 0;
  virtual void PairingBack() = 0;
  virtual void FinishPairing() = 0;
  // "Use your account's data" (setup_flow.h).
  virtual void ChooseMerge() = 0;
  virtual void ChooseAccountData() = 0;
  virtual void BackToMethod() = 0;
  virtual void ConfirmReplace() = 0;
  virtual void RetryReplace() = 0;
  // Starting sync over (setup_flow.h): the method page's third choice, Back,
  // "Start over again", the explanation's Continue (the fresh sign-in, then the
  // request), the sign-in's Cancel, "Cancel request" and the ready page's
  // Continue (the deletion).
  virtual void ShowStartOver() = 0;
  virtual void LeaveStartOver() = 0;
  virtual void StartOverAgain() = 0;
  virtual void ContinueStartOver() = 0;
  virtual void CancelStartOverSignIn() = 0;
  virtual void CancelStartOverRequest() = 0;
  virtual void FinishStartOver() = 0;

  // Told once per change of Snapshot(); it may destroy the source.
  virtual void SetListener(std::function<void()> changed) = 0;
  // Told once when the mount ended (the setup is gone, nothing acts
  // afterwards); it may destroy the source.
  virtual void SetEnded(std::function<void()> ended) = 0;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_SYNC_SETUP_SOURCE_H_
