// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_PANE_WORK_H_
#define DATACORE_SYNC_PANE_WORK_H_

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/sync_state.h"

// The Sync pane's work with the key service: the account's device list, the
// requests of other devices that wait for this device's approval, and the
// user's decisions on them. It follows the reference host of the data core
// (Mac's data-core branch, MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715: Sources/DataCore/
// DataCoreSyncCleanup.swift DataCoreDevicePaneWork, "WORK" below, and
// Sources/UserInterface/Preferences/Devices/DataCoreSyncPaneView.swift
// DataCoreSyncPaneModel, "PANE").
//
// One model per opened pane of one mount that may sync; the host destroys
// it when the pane closes or the mount ends.
//
// One work of the core in flight at a time (the core answers a second one BUSY,
// WORK:388-399); the others wait in order (WORK:425-434). A work of the owner's
// (a cleanup) takes a turn in that order through Hold and gives it back with
// Release. A read that is already waiting is not asked for again (a choice of
// this port); a tick also adds no requests read while one runs, the core's
// notice does (that read was sent before the notice; MACDC PANE:179-185,
// WORK:425-434). The two reads that follow a decision are always queued.
//
// No timer: the pane's 3 s read of the waiting requests is the input
// Tick(), which the platform side drives while the pane shows. No thread,
// lock or clock.
//
// The view holds enums and the core's structs only: the words are the
// pages'. No log line carries a device name, a request id, a verification
// code, a platform or the store.

namespace phi_datacore::sync {

namespace host_v1 = phi_datacore::host_v1;

// What the pane shows of the account's devices (WORK:381-386).
enum class DeviceListing {
  kLoading,
  kListed,
  kNotSignedIn,
  kUnavailable,
};

// The note under the request rows after a decision, one value per text of
// MACDC PANE:510-538 (kFailed: the shared "request failed" text).
enum class DecisionNote {
  kNone,
  kExpired,
  kChanged,
  kNotReady,
  kNotEnrolled,
  kNotSignedIn,
  kFailed,
};

// What the last answer to another device's request to start sync over says,
// until the user closes its message (MACDC WORK:515-535
// DataCoreStartOverAnswer; PANE:789-805).
enum class StartOverAnswer {
  kNone,
  // That device joins instead; nothing is deleted.
  kApproved,
  // Declined: the user is warned that someone may have access.
  kDeclined,
  // The answer did not go through or the request no longer waits; the text
  // is start_over_answer_note's.
  kFailed,
};

struct PaneView {
  DeviceListing listing = DeviceListing::kLoading;
  // With kListed only: the devices in the service's order, revoked ones
  // included (phi_host.proto AccountDevices).
  std::vector<host_v1::AccountDevice> devices;
  // The requests that wait for this device's approval.
  std::vector<host_v1::PendingJoinRequest> requests;
  // Another device's request to start sync over, as the last read had it.
  std::optional<host_v1::StartOverRequest> start_over;
  // The request ids whose decision has not finished, in press order: their
  // rows take no press.
  std::vector<std::string> busy_requests;
  DecisionNote note = DecisionNote::kNone;
  // A cleanup of this mount holds the pane's turn (Hold), or its devices
  // read after the Release has not answered yet (MACDC PANE:278-285).
  bool exclusive_running = false;
  // An answer to the start-over request runs: from the press until its
  // decision and the two reads after it answered (MACDC PANE:245-252).
  bool answering_start_over = false;
  StartOverAnswer start_over_answer = StartOverAnswer::kNone;
  // With kFailed only: which text it shows (MACDC PANE:858-873).
  DecisionNote start_over_answer_note = DecisionNote::kNone;

  bool operator==(const PaneView&) const = default;
};

class PaneWork {
 public:
  using Submitted = SyncStateModel::Submitted;
  using SubmitStatus = SyncStateModel::SubmitStatus;
  // The mount's Submit, as SyncStateModel's: it never hands a Completed to
  // the model before it returns.
  using Submit = SyncStateModel::Submit;
  // Told once per change of view(), never from inside another call of the
  // listener. It may destroy the model.
  using Listener = SyncStateModel::Listener;
  // One line for the host's log: the work and its outcome only.
  using Log = SyncStateModel::Log;

  // |store| is the mount's (MountReady.store).
  PaneWork(std::string store, Submit submit, Log log);
  PaneWork(const PaneWork&) = delete;
  PaneWork& operator=(const PaneWork&) = delete;
  ~PaneWork();

  void SetListener(Listener listener);

  // Every input but OnSyncView, OnCompleted and OnEnded does nothing before
  // Open().

  // Once, when the pane opens: the devices, then the waiting requests.
  void Open();
  // The mount's sync view (SyncStateModel::view()), on each change and once
  // before Open().
  void OnSyncView(const SyncView& view);
  // The pane's 3 s read: devices owed by a BUSY answer, then the waiting
  // requests, unless a requests read already waits or runs. Nothing while
  // the setup is open.
  void Tick();
  // The core's start_over_notice: a requests read, sent after the works
  // before it. It merges only with a requests read that waits unsent, not
  // with one that runs. Nothing while the setup is open: the notice is the
  // setup's.
  void OnStartOverNotice();
  // The setup sheet opened (true) or closed (false); closing reads the
  // devices.
  void SetSetupOpen(bool open);
  // A setup paired this device: the devices again.
  void OnSetupPaired();
  // The user approved |request_id| after comparing |verification_code|, the
  // code its row showed. Nothing while the id's decision runs.
  void Approve(std::string_view request_id, std::string_view verification_code);
  // The user denied |request_id|. Nothing while the id's decision runs.
  void Deny(std::string_view request_id);
  // The user compared the code of a request to start sync over and pressed
  // "Same code, let it join": approves the request's join request
  // |join_request_id| with |verification_code|, both as the code step
  // showed them, also when a later read shows another request or none
  // (MACDC PANE:226-235). Nothing while an answer runs.
  void ApproveStartOver(std::string_view join_request_id,
                        std::string_view verification_code);
  // The user declined the request to start sync over that the view shows
  // (MACDC PANE:238-241). Nothing without one or while an answer runs.
  void DeclineStartOver();
  // The user closed the answer's message (MACDC PANE:789-805).
  void DismissStartOverAnswer();

  // An owner's work (a cleanup; MACDC PANE:280 `work.run`) waits for its turn
  // after the works asked before it: |on_turn| is told once when nothing of the
  // pane's is in flight any more, and the queue holds until Release (nothing is
  // sent meanwhile; later works wait). Also before Open (a pane opened while
  // the owner's work runs: its first reads wait). Nothing while a hold waits or
  // is held, and after the end.
  // |on_turn| is told like the listener, as the last thing of an input; it
  // may call Release or destroy the model.
  void Hold(std::function<void()> on_turn);
  // The owner's work ended (or went without this pane's turn): the hold
  // goes and the devices are read again (MACDC PANE:285); the view's
  // exclusive_running ends with that read's answer.
  void Release();
  // The turn came and is held.
  bool held() const { return held_; }

  // False when |completed| is not the answer of the model's work.
  bool OnCompleted(const host_v1::Completed& completed);
  // The mount ended: the view goes back to its default, nothing waits, and
  // every later input and answer is ignored.
  void OnEnded();

  const PaneView& view() const { return view_; }

 private:
  struct Work {
    // kHold: the owner's turn (Hold). kApproveStartOver, kDeclineStartOver:
    // an answer to the start-over request, sent as kApprove / kDeny are.
    enum class Kind {
      kDevices,
      kRequests,
      kApprove,
      kDeny,
      kHold,
      kApproveStartOver,
      kDeclineStartOver,
    };
    Kind kind = Kind::kDevices;
    // kApprove, kDeny, kApproveStartOver, kDeclineStartOver: the (join)
    // request.
    std::string request_id;
    // kApprove, kApproveStartOver: the code the row or the step showed.
    std::string verification_code;
    // kDevices after a decision: the request whose busy mark ends with this
    // read.
    std::optional<std::string> unbusy;
    // kDevices after a Release: exclusive_running ends with this read.
    bool ends_hold = false;
    // kDevices after a start-over answer: answering_start_over ends with
    // this read.
    bool ends_answer = false;
  };

  static const char* WorkName(Work::Kind kind);
  static size_t ExpectedAnswer(Work::Kind kind);

  // Queues a devices read unless one waits unsent.
  void WantDevices();
  // A devices read was queued: a failure shown gives way to kLoading, a
  // list stays (WORK:450-453).
  void ShowLoadingForRead();
  void ShowUnavailable();
  void ClearRequests();
  // Queues a requests read unless one waits unsent, or, with
  // |running_serves|, runs; clears the rows instead when no approval is
  // possible (WORK:480-485).
  void WantRequests(bool running_serves);
  // Queues a decision on |request_id| unless one runs for it.
  void Decide(Work work);
  // Queues a start-over answer: answering from the press (MACDC
  // PANE:245-247).
  void QueueStartOverAnswer(Work work);
  // After a decision or a start-over answer: a requests read (or the rows
  // cleared) and a devices read that ends |unbusy|'s busy mark, or the
  // answering when |ends_answer|.
  void FollowDecision(std::optional<std::string> unbusy, bool ends_answer);
  // Sends waiting works while nothing is in flight.
  void Pump();
  // The answer of |work|; nullptr for a Completed that is no usable answer
  // of it (and a work the core did not take): Mac's nil.
  void Take(const Work& work, const host_v1::Completed* completed);
  void TakeDevices(const Work& work, const host_v1::Completed* completed);
  void TakeRequests(const host_v1::Completed* completed);
  void TakeDecision(const Work& work, const host_v1::Completed* completed);
  void TakeStartOverAnswer(const Work& work,
                           const host_v1::Completed* completed);
  void Unbusy(const std::string& request_id);
  // A requests read waits unsent, or, with |running_serves|, runs.
  bool HasRequestsRead(bool running_serves) const;
  // A hold waits in the queue.
  bool HasHold() const;
  // Tells the listener when the view changed, and the hold's turn when it
  // came; the last thing each public entry does, since either may destroy
  // the model.
  void Update();

  const std::string store_;
  const Submit submit_;
  const Log log_;
  Listener listener_;

  PaneView view_;
  // The last view the listener was told of.
  PaneView told_;
  bool opened_ = false;
  bool ended_ = false;
  bool setup_open_ = false;
  bool approvals_possible_ = false;
  // A devices read was answered BUSY: the next Tick() reads again
  // (WORK:468-470).
  bool devices_owed_ = false;
  std::deque<Work> queue_;
  struct InFlight {
    uint64_t ticket = 0;
    Work work;
  };
  std::optional<InFlight> in_flight_;
  // The owner's turn is held (Hold), and its callback until it is told.
  bool held_ = false;
  std::function<void()> on_turn_;
  bool turn_to_tell_ = false;
  // Update's re-entrance guard, and the destructor's notice: points to
  // Update's local flag while it tells the listener.
  bool delivering_ = false;
  bool* destroyed_ = nullptr;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_PANE_WORK_H_
