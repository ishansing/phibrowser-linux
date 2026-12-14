// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/replace_work.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/ports.h"

namespace phi_datacore::sync {

namespace {

using Outcome = host_v1::LocalReplacementOutcome;

constexpr size_t kOperationSize = 16;
// The UUID's text: the positions of its four dashes (8-4-4-4-12).
constexpr size_t kUuidTextSize = 36;
constexpr size_t kDashes[] = {8, 13, 18, 23};

bool IsDash(size_t position) {
  for (const size_t dash : kDashes) {
    if (position == dash) {
      return true;
    }
  }
  return false;
}

int HexValue(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

}  // namespace

ReplaceRecordChange RecordChangeAfter(Outcome outcome) {
  // REPL:77-87.
  switch (outcome) {
    case Outcome::kReplaced:
      return ReplaceRecordChange::kMarkReplaced;
    case Outcome::kPaired:
    case Outcome::kNothingReviewed:
    case Outcome::kAccountEmpty:
    case Outcome::kDefaultUnavailable:
    case Outcome::kHistory:
    case Outcome::kPendingWork:
    case Outcome::kImportedData:
    case Outcome::kProfileNotDeletable:
    case Outcome::kOperationReused:
    case Outcome::kPlanChanged:
      return ReplaceRecordChange::kRemove;
    case Outcome::kProfilesRemain:
    case Outcome::kBusy:
    case Outcome::kUnspecified:
      return ReplaceRecordChange::kKeep;
  }
  // An answer this build does not know (Mac's UNRECOGNIZED).
  return ReplaceRecordChange::kKeep;
}

const char* LocalReplacementName(Outcome outcome) {
  switch (outcome) {
    case Outcome::kUnspecified:
      return "unspecified";
    case Outcome::kReplaced:
      return "replaced";
    case Outcome::kNothingReviewed:
      return "nothingReviewed";
    case Outcome::kAccountEmpty:
      return "accountEmpty";
    case Outcome::kDefaultUnavailable:
      return "defaultUnavailable";
    case Outcome::kHistory:
      return "history";
    case Outcome::kPendingWork:
      return "pendingWork";
    case Outcome::kImportedData:
      return "importedData";
    case Outcome::kProfileNotDeletable:
      return "profileNotDeletable";
    case Outcome::kOperationReused:
      return "operationReused";
    case Outcome::kPaired:
      return "paired";
    case Outcome::kBusy:
      return "busy";
    case Outcome::kPlanChanged:
      return "planChanged";
    case Outcome::kProfilesRemain:
      return "profilesRemain";
  }
  return "unrecognized";
}

std::string OperationText(std::string_view operation) {
  if (operation.size() != kOperationSize) {
    return std::string();
  }
  static constexpr char kDigits[] = "0123456789ABCDEF";
  std::string text;
  text.reserve(kUuidTextSize);
  for (const char byte : operation) {
    if (IsDash(text.size())) {
      text.push_back('-');
    }
    const auto value = static_cast<uint8_t>(byte);
    text.push_back(kDigits[value >> 4]);
    text.push_back(kDigits[value & 0x0f]);
  }
  return text;
}

std::optional<std::string> OperationFromText(std::string_view text) {
  if (text.size() != kUuidTextSize) {
    return std::nullopt;
  }
  std::string bytes;
  int high = -1;
  for (size_t i = 0; i < text.size(); ++i) {
    if (IsDash(i)) {
      if (text[i] != '-') {
        return std::nullopt;
      }
      continue;
    }
    const int value = HexValue(text[i]);
    if (value < 0) {
      return std::nullopt;
    }
    if (high < 0) {
      high = value;
    } else {
      bytes.push_back(static_cast<char>((high << 4) | value));
      high = -1;
    }
  }
  return bytes;
}

ReplaceResume::ReplaceResume(std::string store,
                             Submit submit,
                             ReadRecord read_record,
                             WriteRecord write_record,
                             RemoveRecord remove_record,
                             Log log)
    : store_(std::move(store)),
      submit_(std::move(submit)),
      read_record_(std::move(read_record)),
      write_record_(std::move(write_record)),
      remove_record_(std::move(remove_record)),
      log_(std::move(log)) {}

ReplaceResume::~ReplaceResume() = default;

void ReplaceResume::OnMountReady() {
  if (stage_ != Stage::kIdle) {
    return;
  }
  stage_ = Stage::kReading;
  read_record_();
}

void ReplaceResume::OnRecordRead(const ReplaceRecordRead& read) {
  if (stage_ != Stage::kReading) {
    return;
  }
  stage_ = Stage::kDone;
  if (!read.readable) {
    // REPL:101-103: the kind only; the file stays.
    log_("[replace] the record cannot be read");
    return;
  }
  // REPL:99.
  if (!read.record || read.record->replaced) {
    return;
  }
  record_ = *read.record;
  host_v1::Submission submission;
  host_v1::ReplaceLocalData& work =
      submission.work.emplace<host_v1::Submission::kReplaceLocalData>();
  work.store = store_;
  work.operation = record_.operation;
  work.profiles = record_.profiles;
  const Submitted submitted = submit_(submission);
  if (submitted.status != SubmitStatus::kAccepted) {
    log_("[replace] the resumed work failed: not accepted");
    return;
  }
  ticket_ = submitted.ticket;
  stage_ = Stage::kSent;
}

bool ReplaceResume::OnCompleted(const host_v1::Completed& completed) {
  if (stage_ != Stage::kSent || completed.ticket != ticket_) {
    return false;
  }
  stage_ = Stage::kDone;
  const auto* answer =
      std::get_if<host_v1::Completed::kLocalReplacement>(&completed.result);
  if (!answer) {
    // REPL:109-111: failed, interrupted, retired or another kind.
    log_("[replace] the resumed work failed: no answer");
    return true;
  }
  const std::string line = std::string("[replace] resumed at the mount: ") +
                           LocalReplacementName(answer->outcome);
  switch (RecordChangeAfter(answer->outcome)) {
    case ReplaceRecordChange::kKeep:
      log_(line);
      return true;
    case ReplaceRecordChange::kMarkReplaced: {
      ReplaceRecord replaced = record_;
      replaced.replaced = true;
      stage_ = Stage::kChanging;
      logged_ = line;
      write_record_(std::move(replaced));
      return true;
    }
    case ReplaceRecordChange::kRemove:
      stage_ = Stage::kChanging;
      logged_ = line;
      remove_record_();
      return true;
  }
  return true;
}

void ReplaceResume::OnRecordChanged(bool done) {
  if (stage_ != Stage::kChanging) {
    return;
  }
  stage_ = Stage::kDone;
  // REPL:105-111: the record's change is part of the work.
  log_(done ? logged_
            : std::string(
                  "[replace] the resumed work failed: the record was not "
                  "changed"));
}

void ReplaceResume::OnEnded() {
  stage_ = Stage::kDone;
}

}  // namespace phi_datacore::sync
