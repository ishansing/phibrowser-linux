// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/pane_work.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/sync_state.h"

namespace phi_datacore::sync {

namespace {

// Why |completed| is no answer of the kind |expected|, for the log; nullptr
// when it is one. Each is Mac's nil (SWIFT:2004-2013, :677-684).
const char* FailureOf(const host_v1::Completed& completed, size_t expected) {
  if (completed.result.index() == expected) {
    return nullptr;
  }
  switch (completed.result.index()) {
    case host_v1::Completed::kFailed:
      return "failed";
    case host_v1::Completed::kCancelled:
      return "cancelled";
    case host_v1::Completed::kInterrupted:
      return "interrupted";
    case host_v1::Completed::kRetired:
      return "retired";
    default:
      return "another answer";
  }
}

const char* DevicesOutcomeName(host_v1::AccountDevicesOutcome outcome) {
  switch (outcome) {
    case host_v1::AccountDevicesOutcome::kListed:
      return "listed";
    case host_v1::AccountDevicesOutcome::kNotSignedIn:
      return "not signed in";
    case host_v1::AccountDevicesOutcome::kUnavailable:
      return "unavailable";
    case host_v1::AccountDevicesOutcome::kBusy:
      return "busy";
    default:
      return "unspecified";
  }
}

const char* RequestsOutcomeName(host_v1::JoinRequestsOutcome outcome) {
  switch (outcome) {
    case host_v1::JoinRequestsOutcome::kListed:
      return "listed";
    case host_v1::JoinRequestsOutcome::kNotSignedIn:
      return "not signed in";
    case host_v1::JoinRequestsOutcome::kUnavailable:
      return "unavailable";
    case host_v1::JoinRequestsOutcome::kBusy:
      return "busy";
    default:
      return "unspecified";
  }
}

const char* DecisionOutcomeName(host_v1::JoinRequestDecisionOutcome outcome) {
  using O = host_v1::JoinRequestDecisionOutcome;
  switch (outcome) {
    case O::kApproved:
      return "approved";
    case O::kDenied:
      return "denied";
    case O::kAlreadyResolved:
      return "already resolved";
    case O::kExpired:
      return "expired";
    case O::kChanged:
      return "changed";
    case O::kNotReady:
      return "not ready";
    case O::kNotEnrolled:
      return "not enrolled";
    case O::kNotSignedIn:
      return "not signed in";
    case O::kUnavailable:
      return "unavailable";
    case O::kBusy:
      return "busy";
    case O::kDeclinedStartOver:
      return "declined start over";
    default:
      return "unspecified";
  }
}

// MACDC PANE:510-538, one value per text; nullopt (Mac's nil) is the shared
// "request failed" text.
DecisionNote NoteOf(
    std::optional<host_v1::JoinRequestDecisionOutcome> outcome) {
  using O = host_v1::JoinRequestDecisionOutcome;
  if (!outcome) {
    return DecisionNote::kFailed;
  }
  switch (*outcome) {
    case O::kApproved:
    case O::kDenied:
    case O::kAlreadyResolved:
    case O::kDeclinedStartOver:
      return DecisionNote::kNone;
    case O::kExpired:
      return DecisionNote::kExpired;
    case O::kChanged:
      return DecisionNote::kChanged;
    case O::kNotReady:
      return DecisionNote::kNotReady;
    case O::kNotEnrolled:
      return DecisionNote::kNotEnrolled;
    case O::kNotSignedIn:
      return DecisionNote::kNotSignedIn;
    default:
      return DecisionNote::kFailed;
  }
}

// MACDC WORK:528-534 (DataCoreStartOverAnswer.of): a request that no
// longer waits reads as expired; every other outcome and nil fail with the
// decision note's text (PANE:858-873).
void SetStartOverAnswer(
    std::optional<host_v1::JoinRequestDecisionOutcome> outcome,
    PaneView& view) {
  using O = host_v1::JoinRequestDecisionOutcome;
  view.start_over_answer_note = DecisionNote::kNone;
  if (outcome == O::kApproved) {
    view.start_over_answer = StartOverAnswer::kApproved;
  } else if (outcome == O::kDeclinedStartOver || outcome == O::kDenied) {
    view.start_over_answer = StartOverAnswer::kDeclined;
  } else {
    view.start_over_answer = StartOverAnswer::kFailed;
    view.start_over_answer_note = outcome == O::kAlreadyResolved
                                      ? DecisionNote::kExpired
                                      : NoteOf(outcome);
  }
}

}  // namespace

PaneWork::PaneWork(std::string store, Submit submit, Log log)
    : store_(std::move(store)),
      submit_(std::move(submit)),
      log_(std::move(log)) {}

PaneWork::~PaneWork() {
  if (destroyed_) {
    *destroyed_ = true;
  }
}

// static
const char* PaneWork::WorkName(Work::Kind kind) {
  switch (kind) {
    case Work::Kind::kDevices:
      return "devices read";
    case Work::Kind::kRequests:
      return "requests read";
    case Work::Kind::kApprove:
      return "approval";
    case Work::Kind::kDeny:
      return "denial";
    case Work::Kind::kHold:
      return "cleanup's turn";
    case Work::Kind::kApproveStartOver:
      return "start-over approval";
    case Work::Kind::kDeclineStartOver:
      return "start-over decline";
  }
  return "";
}

// static
size_t PaneWork::ExpectedAnswer(Work::Kind kind) {
  switch (kind) {
    case Work::Kind::kDevices:
      return host_v1::Completed::kAccountDevices;
    case Work::Kind::kRequests:
      return host_v1::Completed::kJoinRequests;
    case Work::Kind::kApprove:
    case Work::Kind::kDeny:
    case Work::Kind::kHold:
    case Work::Kind::kApproveStartOver:
    case Work::Kind::kDeclineStartOver:
      return host_v1::Completed::kJoinRequestDecision;
  }
  return host_v1::Completed::kJoinRequestDecision;
}

void PaneWork::SetListener(Listener listener) {
  listener_ = std::move(listener);
}

void PaneWork::Open() {
  if (ended_ || opened_) {
    return;
  }
  // MACDC PANE:93-96: bind() reads the devices (:350), then the poll's
  // first tick runs at once (:158-166): the requests (WORK:504-507).
  opened_ = true;
  WantDevices();
  WantRequests(/*running_serves=*/true);
  Pump();
  Update();
}

void PaneWork::OnSyncView(const SyncView& view) {
  if (ended_) {
    return;
  }
  // MACDC PANE:355-366: a list that holds no answer of the service
  // (:258-262) is read again when this device's sync becomes ready.
  const bool became_possible = view.approvals_possible && !approvals_possible_;
  approvals_possible_ = view.approvals_possible;
  if (opened_ && became_possible &&
      (view_.listing == DeviceListing::kUnavailable || devices_owed_)) {
    WantDevices();
    Pump();
  }
  Update();
}

void PaneWork::Tick() {
  // MACDC PANE:171-174: nothing while the setup sheet shows; WORK:504-507.
  if (ended_ || !opened_ || setup_open_) {
    return;
  }
  if (devices_owed_) {
    WantDevices();
  }
  WantRequests(/*running_serves=*/true);
  Pump();
  Update();
}

void PaneWork::OnStartOverNotice() {
  // MACDC PANE:179-185: with the setup sheet open the notice is the setup's.
  if (ended_ || !opened_ || setup_open_) {
    return;
  }
  WantRequests(/*running_serves=*/false);
  Pump();
  Update();
}

void PaneWork::SetSetupOpen(bool open) {
  if (ended_ || !opened_) {
    return;
  }
  const bool closed = setup_open_ && !open;
  setup_open_ = open;
  // MACDC PANE:149-156: closing the sheet reads the devices again.
  if (closed) {
    WantDevices();
    Pump();
  }
  Update();
}

void PaneWork::OnSetupPaired() {
  // MACDC PANE:133-136, :144-147.
  if (ended_ || !opened_) {
    return;
  }
  WantDevices();
  Pump();
  Update();
}

void PaneWork::Approve(std::string_view request_id,
                       std::string_view verification_code) {
  // MACDC PANE:194-198: the code the row showed.
  Decide({Work::Kind::kApprove, std::string(request_id),
          std::string(verification_code), std::nullopt});
}

void PaneWork::Deny(std::string_view request_id) {
  // MACDC PANE:200-202.
  Decide({Work::Kind::kDeny, std::string(request_id), {}, std::nullopt});
}

void PaneWork::ApproveStartOver(std::string_view join_request_id,
                                std::string_view verification_code) {
  // MACDC PANE:231-235: the request the code step showed, guarded only by
  // the answer that runs (no busy mark, no row note: PANE:245-252).
  QueueStartOverAnswer({Work::Kind::kApproveStartOver,
                        std::string(join_request_id),
                        std::string(verification_code), std::nullopt});
}

void PaneWork::DeclineStartOver() {
  // MACDC PANE:238-240: the request the view shows.
  if (!view_.start_over) {
    return;
  }
  QueueStartOverAnswer({Work::Kind::kDeclineStartOver,
                        view_.start_over->join_request_id,
                        {},
                        std::nullopt});
}

void PaneWork::DismissStartOverAnswer() {
  // MACDC PANE:794-800: the alert's buttons clear it.
  if (ended_ || !opened_) {
    return;
  }
  view_.start_over_answer = StartOverAnswer::kNone;
  view_.start_over_answer_note = DecisionNote::kNone;
  Update();
}

void PaneWork::Hold(std::function<void()> on_turn) {
  // MACDC PANE:276 (one at a time), :278 (running from the press), :280
  // (`work.run`: after every work given before it, WORK:425-434).
  if (ended_ || held_ || HasHold()) {
    return;
  }
  on_turn_ = std::move(on_turn);
  view_.exclusive_running = true;
  queue_.push_back({Work::Kind::kHold, {}, {}, std::nullopt});
  Pump();
  Update();
}

void PaneWork::Release() {
  if (ended_) {
    return;
  }
  const bool waited = HasHold();
  std::erase_if(
      queue_, [](const Work& work) { return work.kind == Work::Kind::kHold; });
  if (!held_ && !waited) {
    return;
  }
  held_ = false;
  turn_to_tell_ = false;
  on_turn_ = nullptr;
  // MACDC PANE:285: the devices after the cleanup, always queued (never
  // merged with a read that waits, as after a decision); running ends with
  // its answer (:279).
  ShowLoadingForRead();
  Work devices{Work::Kind::kDevices, {}, {}, std::nullopt};
  devices.ends_hold = true;
  queue_.push_back(std::move(devices));
  Pump();
  Update();
}

bool PaneWork::HasHold() const {
  return std::any_of(queue_.begin(), queue_.end(), [](const Work& work) {
    return work.kind == Work::Kind::kHold;
  });
}

void PaneWork::Decide(Work work) {
  // MACDC PANE:206-211: nothing while the id is busy; busy until its reads
  // after the decision ended; the decision runs after the pane's work.
  if (ended_ || !opened_) {
    return;
  }
  std::vector<std::string>& busy = view_.busy_requests;
  if (std::find(busy.begin(), busy.end(), work.request_id) != busy.end()) {
    return;
  }
  busy.push_back(work.request_id);
  queue_.push_back(std::move(work));
  Pump();
  Update();
}

void PaneWork::QueueStartOverAnswer(Work work) {
  // MACDC PANE:232, :239 (nothing while an answer runs), :246-248 (answering
  // from the press; the answer runs after the pane's work, `work.run`).
  if (ended_ || !opened_ || view_.answering_start_over) {
    return;
  }
  view_.answering_start_over = true;
  queue_.push_back(std::move(work));
  Pump();
  Update();
}

bool PaneWork::OnCompleted(const host_v1::Completed& completed) {
  if (!in_flight_ || in_flight_->ticket != completed.ticket) {
    return false;
  }
  const Work work = std::move(in_flight_->work);
  in_flight_.reset();
  if (ended_) {
    return true;
  }
  Take(work, &completed);
  Pump();
  Update();
  return true;
}

void PaneWork::OnEnded() {
  // MACDC WORK:438-444: what was read goes; a late answer is not taken.
  ended_ = true;
  queue_.clear();
  held_ = false;
  turn_to_tell_ = false;
  on_turn_ = nullptr;
  devices_owed_ = false;
  view_ = PaneView();
  Update();
}

void PaneWork::WantDevices() {
  // A devices read that waits unsent reads for this wish too (a choice of this
  // port).
  for (const Work& work : queue_) {
    if (work.kind == Work::Kind::kDevices) {
      return;
    }
  }
  ShowLoadingForRead();
  queue_.push_back({Work::Kind::kDevices, {}, {}, std::nullopt});
}

void PaneWork::ShowLoadingForRead() {
  // MACDC WORK:450-453, when the read is asked for (before `run`).
  if (view_.listing == DeviceListing::kNotSignedIn ||
      view_.listing == DeviceListing::kUnavailable) {
    view_.listing = DeviceListing::kLoading;
  }
}

void PaneWork::ShowUnavailable() {
  devices_owed_ = false;
  view_.listing = DeviceListing::kUnavailable;
  view_.devices.clear();
}

void PaneWork::ClearRequests() {
  view_.requests.clear();
  view_.start_over.reset();
}

void PaneWork::WantRequests(bool running_serves) {
  // MACDC WORK:480-485: none while this device cannot approve.
  if (!approvals_possible_) {
    ClearRequests();
    return;
  }
  // A read that waits is sent after this wish and serves it. One that runs was
  // sent before: it serves a tick, not a notice (MACDC PANE:179-185,
  // WORK:425-434).
  if (HasRequestsRead(running_serves)) {
    return;
  }
  queue_.push_back({Work::Kind::kRequests, {}, {}, std::nullopt});
}

bool PaneWork::HasRequestsRead(bool running_serves) const {
  if (running_serves && in_flight_ &&
      in_flight_->work.kind == Work::Kind::kRequests) {
    return true;
  }
  return std::any_of(queue_.begin(), queue_.end(), [](const Work& work) {
    return work.kind == Work::Kind::kRequests;
  });
}

void PaneWork::FollowDecision(std::optional<std::string> unbusy,
                              bool ends_answer) {
  // MACDC PANE:212-213, :251-252: the requests, then the devices, each read on
  // its own (never merged); the busy mark or the answering ends with the
  // devices read.
  if (approvals_possible_) {
    queue_.push_back({Work::Kind::kRequests, {}, {}, std::nullopt});
  } else {
    ClearRequests();
  }
  ShowLoadingForRead();
  Work devices{Work::Kind::kDevices, {}, {}, std::move(unbusy)};
  devices.ends_answer = ends_answer;
  queue_.push_back(std::move(devices));
}

void PaneWork::Pump() {
  while (!ended_ && !in_flight_ && !held_ && !queue_.empty()) {
    Work work = std::move(queue_.front());
    queue_.pop_front();
    if (work.kind == Work::Kind::kHold) {
      // The owner's turn (MACDC WORK:425-434): told at the end of the input.
      held_ = true;
      turn_to_tell_ = true;
      return;
    }
    host_v1::Submission submission;
    switch (work.kind) {
      case Work::Kind::kHold:
        break;
      case Work::Kind::kDevices:
        submission.work.emplace<host_v1::Submission::kListAccountDevices>()
            .store = store_;
        break;
      case Work::Kind::kRequests:
        submission.work.emplace<host_v1::Submission::kListJoinRequests>()
            .store = store_;
        break;
      case Work::Kind::kApprove:
      case Work::Kind::kApproveStartOver: {
        auto& approve =
            submission.work.emplace<host_v1::Submission::kApproveJoinRequest>();
        approve.store = store_;
        approve.request_id = work.request_id;
        approve.verification_code = work.verification_code;
        break;
      }
      case Work::Kind::kDeny:
      case Work::Kind::kDeclineStartOver: {
        auto& deny =
            submission.work.emplace<host_v1::Submission::kDenyJoinRequest>();
        deny.store = store_;
        deny.request_id = work.request_id;
        break;
      }
    }
    const Submitted submitted = submit_(submission);
    if (submitted.status == SubmitStatus::kAccepted) {
      log_(std::string(WorkName(work.kind)) + " sent");
      in_flight_ = InFlight{submitted.ticket, std::move(work)};
      return;
    }
    // Mac's nil: the work did not run; nothing is resent.
    log_(std::string(WorkName(work.kind)) +
         (submitted.status == SubmitStatus::kBusy
              ? " not taken: the core is busy"
              : " not taken: refused"));
    Take(work, nullptr);
  }
}

void PaneWork::Take(const Work& work, const host_v1::Completed* completed) {
  if (completed) {
    if (const char* failure =
            FailureOf(*completed, ExpectedAnswer(work.kind))) {
      log_(std::string(WorkName(work.kind)) + ": " + failure);
      completed = nullptr;
    }
  }
  switch (work.kind) {
    case Work::Kind::kDevices:
      TakeDevices(work, completed);
      break;
    case Work::Kind::kRequests:
      TakeRequests(completed);
      break;
    case Work::Kind::kApprove:
    case Work::Kind::kDeny:
      TakeDecision(work, completed);
      break;
    case Work::Kind::kApproveStartOver:
    case Work::Kind::kDeclineStartOver:
      TakeStartOverAnswer(work, completed);
      break;
    case Work::Kind::kHold:
      break;
  }
}

void PaneWork::TakeDevices(const Work& work,
                           const host_v1::Completed* completed) {
  // MACDC WORK:455-474.
  if (!completed) {
    ShowUnavailable();
  } else {
    const auto& answer =
        std::get<host_v1::Completed::kAccountDevices>(completed->result);
    log_(std::string(WorkName(work.kind)) + ": " +
         DevicesOutcomeName(answer.outcome));
    switch (answer.outcome) {
      case host_v1::AccountDevicesOutcome::kListed:
        devices_owed_ = false;
        view_.listing = DeviceListing::kListed;
        view_.devices = answer.devices;
        break;
      case host_v1::AccountDevicesOutcome::kNotSignedIn:
        devices_owed_ = false;
        view_.listing = DeviceListing::kNotSignedIn;
        view_.devices.clear();
        break;
      case host_v1::AccountDevicesOutcome::kBusy:
        // Nothing was read: what shows stays, the next Tick reads.
        devices_owed_ = true;
        break;
      default:
        ShowUnavailable();
        break;
    }
  }
  if (work.unbusy) {
    Unbusy(*work.unbusy);
  }
  if (work.ends_hold) {
    // MACDC PANE:279: running ends after the devices read, whatever it
    // answered.
    view_.exclusive_running = false;
  }
  if (work.ends_answer) {
    // MACDC PANE:247: answering ends after the devices read, whatever it
    // answered.
    view_.answering_start_over = false;
  }
}

void PaneWork::TakeRequests(const host_v1::Completed* completed) {
  // MACDC WORK:488-499: nil changes nothing.
  if (!completed) {
    return;
  }
  const auto& answer =
      std::get<host_v1::Completed::kJoinRequests>(completed->result);
  log_(std::string(WorkName(Work::Kind::kRequests)) + ": " +
       RequestsOutcomeName(answer.outcome));
  switch (answer.outcome) {
    case host_v1::JoinRequestsOutcome::kListed:
      view_.requests = answer.requests;
      view_.start_over = answer.start_over;
      break;
    case host_v1::JoinRequestsOutcome::kNotSignedIn:
      ClearRequests();
      break;
    default:
      // The rows stay until the next read.
      break;
  }
}

void PaneWork::TakeDecision(const Work& work,
                            const host_v1::Completed* completed) {
  // MACDC PANE:211-213. Nothing is resent, also not for UNAVAILABLE (as Mac).
  std::optional<host_v1::JoinRequestDecisionOutcome> outcome;
  if (completed) {
    outcome =
        std::get<host_v1::Completed::kJoinRequestDecision>(completed->result)
            .outcome;
    log_(std::string(WorkName(work.kind)) + ": " +
         DecisionOutcomeName(*outcome));
  }
  view_.note = NoteOf(outcome);
  FollowDecision(work.request_id, /*ends_answer=*/false);
}

void PaneWork::TakeStartOverAnswer(const Work& work,
                                   const host_v1::Completed* completed) {
  // MACDC PANE:248-252: the outcome by name only; the answer before the two
  // reads. Nothing is resent (as for a decision).
  std::optional<host_v1::JoinRequestDecisionOutcome> outcome;
  if (completed) {
    outcome =
        std::get<host_v1::Completed::kJoinRequestDecision>(completed->result)
            .outcome;
    log_(std::string(WorkName(work.kind)) + ": " +
         DecisionOutcomeName(*outcome));
  } else {
    log_(std::string(WorkName(work.kind)) + ": not sent");
  }
  SetStartOverAnswer(outcome, view_);
  FollowDecision(/*unbusy=*/std::nullopt, /*ends_answer=*/true);
}

void PaneWork::Unbusy(const std::string& request_id) {
  std::vector<std::string>& busy = view_.busy_requests;
  busy.erase(std::remove(busy.begin(), busy.end(), request_id), busy.end());
}

void PaneWork::Update() {
  if (delivering_) {
    return;  // Told after the call in progress returns.
  }
  delivering_ = true;
  bool destroyed = false;
  destroyed_ = &destroyed;
  while (!(view_ == told_) || turn_to_tell_) {
    if (!(view_ == told_)) {
      told_ = view_;
      if (listener_) {
        // A copy: the call may destroy the model, and |listener_| with it.
        const Listener listener = listener_;
        listener();
        if (destroyed) {
          return;
        }
      }
      continue;
    }
    turn_to_tell_ = false;
    // Moved out: told once; it may destroy the model or release the turn.
    const std::function<void()> on_turn = std::move(on_turn_);
    on_turn_ = nullptr;
    if (on_turn) {
      on_turn();
      if (destroyed) {
        return;
      }
    }
  }
  destroyed_ = nullptr;
  delivering_ = false;
}

}  // namespace phi_datacore::sync
