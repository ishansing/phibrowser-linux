// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/runtime/mount.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"
#include "datacore/runtime/effects.h"
#include "datacore/runtime/events.h"

namespace phi_datacore::runtime {

namespace {

using host_v1::Effect;
using host_v1::Event;

// Why a message of |bytes| bytes was refused: Decode refuses one over the
// limit before reading it (host_v1.h, DecodeRoot); any other refusal is a
// message of another schema.
EndReport::Refused RefusedFor(size_t bytes) {
  return bytes > host_v1::kMaxMessageBytes ? EndReport::Refused::kTooLarge
                                           : EndReport::Refused::kNotDecoded;
}

// Member |I| of |variant|, whose index the caller has checked.
template <size_t I, class Variant>
const auto& Member(const Variant& variant) {
  return *std::get_if<I>(&variant);
}

}  // namespace

Mount::Mount(CoreApi& api, uint64_t handle, EventSink& sink, Handlers handlers)
    : api_(api), handle_(handle), sink_(sink), handlers_(handlers) {}

Mount::OpenResult Mount::Open(CoreApi& api,
                              const host_v1::OpenRequest& request,
                              EventSink& sink,
                              Handlers handlers) {
  std::string bytes;
  const CoreStatus encoded = EncodeForCore(request, &bytes);
  if (encoded != CoreStatus::kOk) {
    return {encoded, nullptr};
  }
  uint64_t handle = 0;
  const CoreStatus status = api.Open(bytes, &handle);
  if (status != CoreStatus::kOk) {
    return {status, nullptr};
  }
  return {CoreStatus::kOk,
          std::unique_ptr<Mount>(new Mount(api, handle, sink, handlers))};
}

Mount::PumpResult Mount::PumpOnce(uint32_t wait_ms) {
  if (busy_.exchange(true, std::memory_order_acquire)) {
    return PumpResult::kIdle;  // A JoinClose runs; see the class comment.
  }
  PumpResult result = PumpResult::kIdle;
  if (over_) {
    result = *over_;
  } else {
    std::string bytes;
    if (api_.Poll(handle_, wait_ms, &bytes) != CoreStatus::kOk) {
      Fail();
      result = PumpResult::kFailed;
    } else if (!bytes.empty()) {
      const std::optional<Event> event = host_v1::Decode<Event>(bytes);
      if (!event || !Dispatch(*event)) {
        Fail(RefusedFor(bytes.size()), bytes.size());
        result = PumpResult::kFailed;
      } else {
        result = over_.value_or(PumpResult::kEvent);
      }
    }
  }
  busy_.store(false, std::memory_order_release);
  return result;
}

Mount::SubmitResult Mount::Submit(const host_v1::Submission& submission) {
  // An unset oneof encodes as nothing, which the core refuses.
  if (submission.work.index() == 0) {
    return {CoreStatus::kInvalidArgument, 0};
  }
  std::string bytes;
  const CoreStatus encoded = EncodeForCore(submission, &bytes);
  if (encoded != CoreStatus::kOk) {
    return {encoded, 0};
  }
  uint64_t ticket = 0;
  const CoreStatus status = api_.Submit(handle_, bytes, &ticket);
  if (status != CoreStatus::kOk) {
    return {status, 0};
  }
  return {CoreStatus::kOk, ticket};
}

Mount::SubmitResult Mount::SubmitSecret(const host_v1::Submission& submission,
                                        std::string_view secret) {
  if (submission.work.index() == 0) {
    return {CoreStatus::kInvalidArgument, 0};
  }
  std::string bytes;
  const CoreStatus encoded = EncodeForCore(submission, &bytes);
  if (encoded != CoreStatus::kOk) {
    return {encoded, 0};
  }
  uint64_t ticket = 0;
  const CoreStatus status = api_.SubmitSecret(handle_, bytes, secret, &ticket);
  if (status != CoreStatus::kOk) {
    return {status, 0};
  }
  return {CoreStatus::kOk, ticket};
}

CoreStatus Mount::TakeSecret(
    uint64_t ticket,
    const std::function<void(std::span<const uint8_t>)>& use) {
  return api_.TakeSecret(handle_, ticket, use);
}

CoreStatus Mount::CompleteEffect(const host_v1::EffectCompletion& completion) {
  return SendCompletion(api_, handle_, completion);
}

CoreStatus Mount::Cancel(uint64_t ticket, bool* cancelled) {
  return api_.Cancel(handle_, ticket, cancelled);
}

CoreStatus Mount::CancelMount() {
  return api_.CancelMount(handle_);
}

CoreStatus Mount::BeginClose(uint32_t deadline_ms) {
  // Recorded before the call, whatever it answers (Swift CoreClient
  // closeBegun). Asked once: the core keeps the first deadline (DC
  // crates/phi-runtime/src/lib.rs, begin_close) and a joined handle is gone, so
  // a second call could only add a refusal.
  if (close_asked_.exchange(true, std::memory_order_acq_rel)) {
    return close_answer_.load(std::memory_order_acquire);
  }
  const CoreStatus status = api_.BeginClose(handle_, deadline_ms);
  close_answer_.store(status, std::memory_order_release);
  return status;
}

Mount::JoinStatus Mount::JoinClose(uint32_t wait_ms) {
  if (busy_.exchange(true, std::memory_order_acquire)) {
    return JoinStatus::kPumpRunning;
  }
  JoinStatus result = JoinStatus::kRunning;
  std::string bytes;
  if (api_.JoinClose(handle_, wait_ms, &bytes) != CoreStatus::kOk) {
    Fail();
    result = JoinStatus::kFailed;
  } else if (!bytes.empty()) {
    const std::optional<host_v1::JoinResult> joined =
        host_v1::Decode<host_v1::JoinResult>(bytes);
    const auto no_kind = [](const Event& event) {
      return event.kind.index() == 0;
    };
    if (!joined || std::any_of(joined->undelivered.begin(),
                               joined->undelivered.end(), no_kind)) {
      // No answer of this schema: nothing of it is handed on.
      Fail(RefusedFor(bytes.size()), bytes.size());
      result = JoinStatus::kFailed;
    } else {
      // Handed on like polled events (Swift AccountSession close), but
      // the effects: the handle is dead, and an effect with no answer when
      // the mount closes is never answered (phi_host.proto, Effect).
      for (const Event& event : joined->undelivered) {
        if (event.kind.index() != Event::kEffect) {
          Dispatch(event);
        }
      }
      // The core queues Closed before its worker ends (DC worker.rs, run);
      // without one the JoinResult's own report ends the mount.
      if (!over_) {
        over_ = PumpResult::kEnded;
      }
      End(joined->report);
      result = JoinStatus::kJoined;
    }
  }
  busy_.store(false, std::memory_order_release);
  return result;
}

bool Mount::Dispatch(const Event& event) {
  const auto& kind = event.kind;
  switch (kind.index()) {
    case Event::kMountReady:
      sink_.OnMountReady(Member<Event::kMountReady>(kind));
      return true;
    case Event::kMountRetrying:
      sink_.OnMountRetrying(Member<Event::kMountRetrying>(kind));
      return true;
    case Event::kMountUnavailable:
      sink_.OnMountUnavailable(Member<Event::kMountUnavailable>(kind));
      return true;
    case Event::kVerification:
      sink_.OnVerificationProgress(Member<Event::kVerification>(kind));
      return true;
    case Event::kCompleted:
      sink_.OnCompleted(Member<Event::kCompleted>(kind));
      return true;
    case Event::kClosing:
      sink_.OnClosingProgress(Member<Event::kClosing>(kind));
      return true;
    case Event::kClosed:
      if (!over_) {
        over_ = PumpResult::kEnded;
      }
      End(Member<Event::kClosed>(kind).report);
      return true;
    case Event::kChanged:
      sink_.OnChanged(Member<Event::kChanged>(kind));
      return true;
    case Event::kEffect:
      RouteEffect(Member<Event::kEffect>(kind));
      return true;
    case Event::kSync:
      sink_.OnSyncStatus(Member<Event::kSync>(kind));
      return true;
    case Event::kStreamClosed:
      sink_.OnStreamClosed(Member<Event::kStreamClosed>(kind));
      return true;
    case Event::kChromiumInvalidation:
      sink_.OnChromiumInvalidation(Member<Event::kChromiumInvalidation>(kind));
      return true;
    case Event::kPinScopeApplied:
      sink_.OnPinScopeApplied(Member<Event::kPinScopeApplied>(kind));
      return true;
    case Event::kChromiumKeysChanged:
      sink_.OnChromiumKeysChanged();
      return true;
    case Event::kSyncReport:
      sink_.OnSyncReport(Member<Event::kSyncReport>(kind));
      return true;
    case Event::kMigrationSession:
      sink_.OnMigrationSession(Member<Event::kMigrationSession>(kind));
      return true;
    case Event::kStartOverNotice:
      sink_.OnStartOverNotice();
      return true;
    default:  // No kind: the bytes are no event of this schema.
      return false;
  }
}

void Mount::RouteEffect(const Effect& effect) {
  const host_v1::EffectToken token =
      effect.token.value_or(host_v1::EffectToken());
  const EffectReply reply(&api_, handle_, token);
  const auto& kind = effect.kind;
  SpaceEffects* const spaces = handlers_.spaces;
  ProfileEffects* const profiles = handlers_.profiles;
  SyncEffects* const sync = handlers_.sync;
  switch (kind.index()) {
    case Effect::kObserveSpace:
      if (spaces) {
        spaces->ObserveSpace(token, Member<Effect::kObserveSpace>(kind), reply);
        return;
      }
      break;
    case Effect::kHideSpace:
      if (spaces) {
        spaces->HideSpace(token, Member<Effect::kHideSpace>(kind), reply);
        return;
      }
      break;
    case Effect::kObserveProfiles:
      if (profiles) {
        profiles->ObserveProfiles(token, Member<Effect::kObserveProfiles>(kind),
                                  reply);
        return;
      }
      break;
    case Effect::kCheckProfileNames:
      if (profiles) {
        profiles->CheckProfileNames(
            token, Member<Effect::kCheckProfileNames>(kind), reply);
        return;
      }
      break;
    case Effect::kCreateProfile:
      if (profiles) {
        profiles->CreateProfile(token, Member<Effect::kCreateProfile>(kind),
                                reply);
        return;
      }
      break;
    case Effect::kCompareProfileNames:
      if (profiles) {
        profiles->CompareProfileNames(
            token, Member<Effect::kCompareProfileNames>(kind), reply);
        return;
      }
      break;
    case Effect::kRenameProfile:
      if (profiles) {
        profiles->RenameProfile(token, Member<Effect::kRenameProfile>(kind),
                                reply);
        return;
      }
      break;
    case Effect::kObserveProfile:
      if (profiles) {
        profiles->ObserveProfile(token, Member<Effect::kObserveProfile>(kind),
                                 reply);
        return;
      }
      break;
    case Effect::kDeleteProfile:
      if (profiles) {
        profiles->DeleteProfile(token, Member<Effect::kDeleteProfile>(kind),
                                reply);
        return;
      }
      break;
    case Effect::kReadDeviceKey:
      if (sync) {
        sync->ReadDeviceKey(token, Member<Effect::kReadDeviceKey>(kind), reply);
        return;
      }
      break;
    case Effect::kHttp:
      if (sync) {
        sync->Http(token, Member<Effect::kHttp>(kind), reply);
        return;
      }
      break;
    case Effect::kCreateDeviceKey:
      if (sync) {
        sync->CreateDeviceKey(token, Member<Effect::kCreateDeviceKey>(kind),
                              reply);
        return;
      }
      break;
    case Effect::kOpenInvalidationStream:
      if (sync) {
        sync->OpenInvalidationStream(
            token, Member<Effect::kOpenInvalidationStream>(kind), reply);
        return;
      }
      break;
    case Effect::kQuiesceSync:
      if (sync) {
        sync->QuiesceSync(token, Member<Effect::kQuiesceSync>(kind), reply);
        return;
      }
      break;
    case Effect::kSyncArtifacts:
      if (sync) {
        sync->SyncArtifacts(token, Member<Effect::kSyncArtifacts>(kind), reply);
        return;
      }
      break;
    case Effect::kDeviceKeyRotation:
      if (sync) {
        sync->DeviceKeyRotation(token, Member<Effect::kDeviceKeyRotation>(kind),
                                reply);
        return;
      }
      break;
    case Effect::kDeviceKeyRemoval:
      if (sync) {
        sync->DeviceKeyRemoval(token, Member<Effect::kDeviceKeyRemoval>(kind),
                               reply);
        return;
      }
      break;
    case Effect::kRemoveAccountData:
      if (sync) {
        sync->RemoveAccountData(token, Member<Effect::kRemoveAccountData>(kind),
                                reply);
        return;
      }
      break;
    default:  // No kind: declined as Swift does; the core refuses it.
      break;
  }
  Decline(effect);
}

void Mount::Decline(const Effect& effect) {
  const CoreStatus status = SendCompletion(api_, handle_, Declined(effect));
  if (status != CoreStatus::kOk) {
    sink_.OnEffectAnswerFailed(effect.token.value_or(host_v1::EffectToken()),
                               status);
  }
}

void Mount::Fail(EndReport::Refused refused, size_t refused_bytes) {
  if (!over_) {
    over_ = PumpResult::kFailed;
  }
  End(std::nullopt, refused, refused_bytes);
}

void Mount::End(std::optional<host_v1::CloseReport> report,
                EndReport::Refused refused,
                size_t refused_bytes) {
  if (end_reported_) {
    return;
  }
  end_reported_ = true;
  // Swift AccountSession.ending: the worker ends after a close the host
  // asked for, or after a panic (POISONED), never by itself.
  const bool host_report = report == host_v1::CloseReport::kClean ||
                           report == host_v1::CloseReport::kUnclean ||
                           report == host_v1::CloseReport::kNotMounted;
  sink_.OnEnded({close_asked_.load(std::memory_order_acquire) && host_report,
                 report, refused, refused_bytes});
}

PlanResult PlanIds(CoreApi& api, const host_v1::Submission& submission) {
  if (submission.work.index() == 0) {
    return {CoreStatus::kInvalidArgument, std::nullopt};
  }
  std::string bytes;
  const CoreStatus encoded = EncodeForCore(submission, &bytes);
  if (encoded != CoreStatus::kOk) {
    return {encoded, std::nullopt};
  }
  std::string answer;
  const CoreStatus status = api.PlannedIds(bytes, &answer);
  if (status != CoreStatus::kOk) {
    return {status, std::nullopt};
  }
  std::optional<host_v1::PlannedIds> ids =
      host_v1::Decode<host_v1::PlannedIds>(answer);
  if (!ids) {
    return {CoreStatus::kInternalError, std::nullopt};
  }
  return {CoreStatus::kOk, std::move(ids)};
}

}  // namespace phi_datacore::runtime
