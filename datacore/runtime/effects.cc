// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/runtime/effects.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <variant>

#include "datacore/codec/host_v1.h"
#include "datacore/runtime/core_api.h"

namespace phi_datacore::runtime {

using host_v1::Effect;
using host_v1::EffectCompletion;

CoreStatus SendCompletion(CoreApi& api,
                          uint64_t handle,
                          const EffectCompletion& completion) {
  if (completion.result.index() == 0) {
    return CoreStatus::kInvalidArgument;
  }
  std::string bytes;
  const CoreStatus encoded = EncodeForCore(completion, &bytes);
  if (encoded != CoreStatus::kOk) {
    return encoded;
  }
  return api.CompleteEffect(handle, bytes);
}

EffectReply::EffectReply(CoreApi* api,
                         uint64_t handle,
                         host_v1::EffectToken token)
    : api_(api), handle_(handle), token_(token) {}

CoreStatus EffectReply::Answer(EffectResult result) const {
  EffectCompletion completion;
  completion.token = token_;
  completion.result = std::move(result);
  return SendCompletion(*api_, handle_, completion);
}

CoreStatus EffectReply::AnswerSecret(std::span<const uint8_t> key) const {
  // phi_core.h, complete_effect_secret: "INVALID_ARGUMENT for a key that is
  // not 32 bytes".
  constexpr size_t kDeviceKeyBytes = 32;
  if (key.size() != kDeviceKeyBytes) {
    return CoreStatus::kInvalidArgument;
  }
  return api_->CompleteEffectSecret(handle_, token_.mount, token_.serial, key);
}

CoreStatus EffectReply::TakeSecret(
    uint64_t ticket,
    const std::function<void(std::span<const uint8_t>)>& use) const {
  return api_->TakeSecret(handle_, ticket, use);
}

EffectCompletion Declined(const Effect& effect) {
  // The forms of Swift Effect.declined() (AccountSession.swift), member by
  // member of Effect.kind (phi_host.proto, Effect; answers EffectCompletion).
  EffectCompletion answer;
  answer.token = effect.token;
  auto& result = answer.result;
  switch (effect.kind.index()) {
    case Effect::kHideSpace:
      result.emplace<EffectCompletion::kSpaceHidden>().outcome =
          host_v1::SpaceHideOutcome::kUnknown;
      break;
    case Effect::kReadDeviceKey:
    case Effect::kCreateDeviceKey:
      // Nobody read the secret store: "missing" would prove to the core that
      // the key is gone, and it would enable a new one over it.
      result.emplace<EffectCompletion::kDeviceKeyUnavailable>();
      break;
    case Effect::kHttp:
      result.emplace<EffectCompletion::kHttp>()
          .kind.emplace<host_v1::HttpAnswer::kNoResponse>();
      break;
    case Effect::kObserveProfiles:
      result.emplace<EffectCompletion::kProfiles>()
          .kind.emplace<host_v1::NativeProfileList::kUnavailable>();
      break;
    case Effect::kCheckProfileNames:
      result.emplace<EffectCompletion::kProfileNames>()
          .kind.emplace<host_v1::ProfileNamesChecked::kUnavailable>();
      break;
    case Effect::kCreateProfile:
      result.emplace<EffectCompletion::kProfileCreation>()
          .kind.emplace<host_v1::ProfileCreation::kUnresolved>();
      break;
    case Effect::kCompareProfileNames:
      result.emplace<EffectCompletion::kProfileNamesCompared>()
          .kind.emplace<host_v1::ProfileNamesCompared::kUnavailable>();
      break;
    case Effect::kRenameProfile:
      result.emplace<EffectCompletion::kProfileRenamed>()
          .kind.emplace<host_v1::ProfileRenamed::kUnresolved>();
      break;
    case Effect::kObserveProfile:
      result.emplace<EffectCompletion::kProfileObserved>()
          .kind.emplace<host_v1::ProfileObserved::kUnavailable>();
      break;
    case Effect::kDeleteProfile:
      result.emplace<EffectCompletion::kProfileDeleted>().outcome =
          host_v1::ProfileDeletionOutcome::kUnknown;
      break;
    case Effect::kOpenInvalidationStream:
      result.emplace<EffectCompletion::kStreamOpened>()
          .kind.emplace<host_v1::StreamOpened::kNoResponse>();
      break;
    case Effect::kQuiesceSync:
      result.emplace<EffectCompletion::kSyncQuiesced>().quiesced = false;
      break;
    case Effect::kSyncArtifacts:
      result.emplace<EffectCompletion::kSyncArtifacts>().available = false;
      break;
    case Effect::kDeviceKeyRotation:
      result.emplace<EffectCompletion::kDeviceKeyRotation>().result =
          host_v1::DeviceKeyRotationResult::kUnavailable;
      break;
    case Effect::kDeviceKeyRemoval:
      result.emplace<EffectCompletion::kDeviceKeyRemoval>().available = false;
      break;
    case Effect::kRemoveAccountData:
      result.emplace<EffectCompletion::kAccountDataRemoval>().accepted = false;
      break;
    default:  // observe_space, and an effect with no kind.
      result.emplace<EffectCompletion::kSpaceObserved>()
          .kind.emplace<host_v1::SpaceObserved::kUnavailable>();
      break;
  }
  return answer;
}

}  // namespace phi_datacore::runtime
