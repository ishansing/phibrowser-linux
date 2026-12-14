// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SYNC_PANE_H_
#define CLIENT_SYNC_PANE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/shell_json.h"
#include "client/store/sync_pane_source.h"
#include "client/store/sync_setup_source.h"

namespace phi_client {

// What the Sync pane asks of the client (part of SettingsActions). UI thread.
class SyncPaneActions {
 public:
  virtual ~SyncPaneActions() = default;
  // A signed-in user (else a guest).
  virtual bool SignedIn() const = 0;
  // Whether this process offers sync at all (sync_gate.h
  // SyncOfferedInThisBuild, decided at start): without it
  // there is no Sync pane.
  virtual bool SyncOffered() const = 0;
  // The pane's work on the signed-in account's mount; null for the guest,
  // while the mount has no sync host, and when sync is not offered.
  virtual std::unique_ptr<SyncPaneSource> OpenSyncPane() = 0;
  // The guest's "Sign in" (the profile menu's).
  virtual void RequestSignIn() = 0;
};

// The Sync pane of one settings window: the
// pane's source while the page shows the pane, its 3 s tick, the keyring
// check, the state's "sync" member and the checks of the pane's intents.
// UI thread.
//
// The tick (Mac DataCoreSyncPaneView.swift:158-166, a read every 3 s while
// the pane shows): one delayed task at a time,
// posted again by each run, while a source is open; a task of an earlier
// chain, or one that runs after the pane is gone, does nothing.
class SyncPane {
 public:
  // Mac DataCoreSyncPaneView.swift:158-166 (Task.sleep 3 s).
  static constexpr int32_t kTickMs = 3000;
  // The waiting page's read of its request: Mac
  // FLOW:422-432, :441 (approvalInterval, 3 s), :640-662 (sleep
  // first, then read, while the page polls); Core: proto:315-316.
  static constexpr int32_t kApprovalTickMs = 3000;

  // |changed| is told when the state the page shows changed.
  SyncPane(phi_framework::PhiLinuxShellHost* host,
           std::function<void()> changed);
  SyncPane(const SyncPane&) = delete;
  SyncPane& operator=(const SyncPane&) = delete;
  ~SyncPane();

  void SetActions(SyncPaneActions* actions) { actions_ = actions; }

  // The page's intents (each nothing while sync is not offered).
  // The pane mounted, or the window came to the front while it shows.
  void Show();
  // The pane unmounted.
  void Hide();
  void SyncNow();
  void SetUp();
  void SignIn();
  void KeyRetry();
  // The cleanup of this device (Mac
  // DataCoreSyncPaneView.swift:275-293): each confirmed on the page;
  // nothing while one runs or a setup is open, for the guest and without a
  // source. Retry only while the record holds a pending work.
  void Cleanup(SyncCleanupAction action);
  void CleanupRetry();
  // The user's decision on another device's request to join (Mac
  // DataCoreSyncPaneView.swift:193-202,
  // :672-674): only while the source lists |request_id| and its decision
  // does not run, and not while a setup is open. Approve
  // carries the code the page's row showed.
  void RequestApprove(std::string_view request_id,
                      std::string_view verification_code);
  void RequestDeny(std::string_view request_id);
  // The answer to another device's request to start sync over (Mac
  // DataCoreSyncPaneView.swift:
  // 226-241, :789-805). Approve and Decline: not while an answer runs or a
  // setup is open, for the guest and without a source. Approve
  // carries the id and the code the code step showed, and acts only for
  // the request the source showed last (also after a read
  // dropped it); Decline only for the request the source shows now.
  // AnswerSeen only with an answer.
  void StartOverApprove(std::string_view join_request_id,
                        std::string_view verification_code);
  void StartOverDecline(std::string_view join_request_id);
  void StartOverAnswerSeen();
  // "Open Account Page": only while the answer is "declined";
  // dismisses it and answers true, then the caller opens the page (Mac
  // :794-798, the answer cleared first).
  bool StartOverOpenAccountPage();

  // The setup of sync on this device: the
  // layer's buttons. Each acts only on the setup's pages that offer it (Mac
  // DataCoreSetupView.swift:27-49, :118-283); nothing without a setup.
  void SetupBegin();
  void SetupCodeSaved();
  void SetupShowAgain();
  // |code| is wiped when this returns, whether it was taken or not.
  void SetupConfirm(std::string* code);
  void SetupRetry();
  void SetupCancel();
  void SetupDone();
  // The pairing pages: a row's menu,
  // Continue, Back and Finish. A choice acts only when its ids are those of
  // the page's rows and its target one the row offers (Mac
  // DataCoreSetupView.swift:639-753); "" stands for "Register as new" and
  // "Add as new"; |choice| is "none", "create" or "adopt".
  void SetupChooseProfile(const std::string& profile,
                          const std::string& account_profile);
  void SetupChooseAccountProfile(const std::string& account_profile,
                                 const std::string& choice,
                                 const std::string& adopted_by);
  void SetupChooseSpace(const std::string& space,
                        const std::string& account_space);
  void SetupPairingContinue();
  void SetupPairingBack();
  void SetupFinish();
  // "Use your account's data": the method
  // page's two cards, Back on the confirmation and the refusal, Replace on
  // a confirmation that can replace, Try again on the replace's retry page
  // (Mac DataCoreSyncSetup.swift:1011-1056).
  void SetupMerge();
  void SetupUseAccount();
  void SetupBackToMethod();
  void SetupReplace();
  void SetupReplaceRetry();
  // The join of this device: the method
  // page's and the denied / expired pages' two buttons, the waiting page's
  // "Use a recovery code" and the join page's Submit.
  void SetupRequestApproval();
  void SetupChooseCode();
  void SetupUseCode();
  // |code| is wiped when this returns, whether it was taken or not.
  void SetupJoin(std::string* code);
  // Starting sync over:
  // the method page's third choice (only with it offered), Back on the
  // explanation and on the ends but "expired", "Start over again" on
  // "expired", the explanation's Continue, the sign-in's Cancel, "Cancel
  // request" on the waiting and ready pages, the ready page's Continue (the
  // deletion). Each acts only on its page (Mac DataCoreSetupView.swift:
  // 66-205).
  void SetupStartOver();
  void SetupStartOverBack();
  void SetupStartOverAgain();
  void SetupStartOverContinue();
  void SetupStartOverSignInCancel();
  void SetupStartOverCancelRequest();
  void SetupStartOverFinish();
  // A setup is open: the settings window refuses the user's close.
  // A closed setup whose drop is still posted is not open.
  bool SetupOpen() const;

  // The window closed: as Hide, without telling of a change.
  void Forget();
  // The account's mount (and with it its sync host) was replaced: a shown
  // pane drops its source and opens the new one (Mac bind() again on
  // .mainAccountChanged, DataCoreSyncPaneView.swift:97-101).
  void HostChanged();

  // The "sync" member; nullopt while sync is not offered.
  std::optional<SettingsSync> View() const;

 private:
  struct TickTask;
  struct SetupDrop;
  struct ApprovalTick;
  static void RunTick(void* context);
  static void RunApprovalTick(void* context);

  bool Offered() const;
  // Opens the source when a signed-in account's mount has one, starts the
  // tick and asks the keyring.
  void Open();
  // Drops the source and stops the tick and the keyring's answer.
  void Close();
  void CheckKeyStore();
  // A cleanup may be asked for now (the checks of Cleanup).
  bool CleanupAllowed() const;
  // A decision on |request_id| may be asked for now.
  bool DecisionAllowed(std::string_view request_id) const;
  // An answer to the request to start sync over may be sent now: the
  // checks of StartOverApprove and StartOverDecline.
  bool StartOverAnswerAllowed() const;
  // Keeps the id of the source's request to start sync over.
  void NoteStartOver();
  void PostTick();
  void Changed();
  // The setup's current page, "" without one.
  std::string SetupPage() const;
  // The method, denied or expired page shows.
  bool SetupAsksHowToJoin() const;
  // The setup's snapshot while it shows the pairing page with its rows.
  std::optional<SyncSetupSnapshot> PairingPage() const;
  void DropSetup();
  static void RunDropSetup(void* context);
  // The waiting page's read: started when the
  // setup's page turns to polling, stopped when it stops or the setup goes.
  void FollowApprovalPoll();
  void StopApprovalPoll();
  void PostApprovalTick();

  phi_framework::PhiLinuxShellHost* const host_;
  const std::function<void()> changed_;
  SyncPaneActions* actions_ = nullptr;
  bool shown_ = false;
  std::unique_ptr<SyncPaneSource> source_;
  // The join row id of the last request to start sync over the source
  // showed; "" for none since it opened.
  std::string shown_start_over_;
  // The open setup: declared after the pane's source, so
  // destroyed before it; its destruction may tell the pane's source of a
  // change (sync_host.h SyncSetupHandle).
  std::unique_ptr<SyncSetupSource> setup_;
  // The current setup; a posted drop of an earlier one does nothing.
  int setup_generation_ = 0;
  // While the window goes: changes are not told.
  bool quiet_ = false;
  // The waiting page's read runs (Mac FLOW:427 approvalPolling); its current
  // chain (a task of another does nothing, Mac :428 approvalGeneration).
  bool approval_polling_ = false;
  int approval_generation_ = 0;
  // The current tick chain; a task of another does nothing.
  int generation_ = 0;
  // The keyring's last answer since the source opened; the current check.
  std::optional<bool> keyring_usable_;
  int check_generation_ = 0;
  // Held by the posted tasks and the keyring's answer as a weak reference.
  std::shared_ptr<SyncPane*> self_;
};

}  // namespace phi_client

#endif  // CLIENT_SYNC_PANE_H_
