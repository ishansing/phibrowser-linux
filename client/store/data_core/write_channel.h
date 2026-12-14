// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_WRITE_CHANNEL_H_
#define CLIENT_STORE_DATA_CORE_WRITE_CHANNEL_H_

#include <cstdint>
#include <optional>
#include <string>

#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"

// The write path of one account's source: a write of the client's store
// interfaces is synchronous, the data core's command is not, so the call waits
// on the UI thread for the core's answer and for the re-read of what the
// command changed, in the start-up wait's loop and with no limit. Nothing is
// shown before the core answered and nothing is ever rolled back.

namespace phi_client::data_core {

namespace host_v1 = phi_datacore::host_v1;
namespace model = phi_datacore::model;

class DataCoreMount;

// 16 bytes from the kernel's random source (an ExecuteCommand's operation
// is host-made: phi_host.proto ExecuteCommand); false when it fails.
bool RandomOperation(std::string* operation);

// What a Completed that is not the call's success says, for the line of a
// write that was not written: "rejected <RejectionCode>", "store error
// <StoreErrorCode>", "cancelled", "interrupted", "retired", "unchanged",
// a SpaceDeletion state as phi_host.proto names it ("NOT_DELETED", ...),
// or "answer <n>" for any other result.
std::string Unwritten(const host_v1::Completed& completed);
// The one stderr line of a write that was not written: "[PhiClient] data core:
// <call> was not written (<what>)". It names no Space, profile or URL.
void LogUnwritten(const char* call, const std::string& what);

class WriteChannel {
 public:
  // |mount| null: an account whose mount could not even be opened (every
  // write is refused before it reaches the channel).
  WriteChannel(DataCoreMount* mount, const model::ReadModel& model)
      : mount_(mount), model_(model) {}
  WriteChannel(const WriteChannel&) = delete;
  WriteChannel& operator=(const WriteChannel&) = delete;

  // UI thread: submits |command| as the ExecuteCommand of a new operation on
  // the mount's store (no expected revision: one writer) and waits, with no
  // limit, until its Completed was handled and the model has no read pending of
  // |reads| (a command's Changed comes before its Completed, phi_host.proto
  // Changed), or until the mount is unavailable or ended. Returns that
  // Completed. Nullopt, with the words of the line in |*why|, when the core did
  // not take the submission ("not accepted (<status>)"; no resubmit), when the
  // mount ended before the answer ("the mount ended": the write may be on
  // disk), or when a write is already waiting (one at a time).
  std::optional<host_v1::Completed> Execute(host_v1::Command command,
                                            const model::Families& reads,
                                            std::string* why);
  // The mount's store ("" without a mount).
  std::string store() const;
  // UI thread: the same for a Space deletion (phi_host.proto DeleteSpace) under
  // the caller's |operation| (the same one again resolves an open deletion).
  // The core's Space effects are answered during the wait (the mount hands them
  // to the source).
  std::optional<host_v1::Completed> DeleteSpace(const std::string& operation,
                                                const std::string& space,
                                                const model::Families& reads,
                                                std::string* why);
  // UI thread: the same wait for a submission that is not a command
  // (MarkRowSeen takes no operation, phi_host.proto MarkRowSeen); its store is
  // set here for the kinds Run knows. The profile rows' FollowNativeProfiles,
  // DeleteLocalProfile and ListProfileDeletions fill in their store (store())
  // and operation themselves.
  std::optional<host_v1::Completed> Submit(host_v1::Submission work,
                                           const model::Families& reads,
                                           std::string* why);
  // UI thread: every Completed the mount hands on, before the model; the
  // one that answers the write being waited for is kept.
  void OnCompleted(const host_v1::Completed& completed);
  // UI thread: the mount ended; no write is submitted any more.
  void OnEnded() { ended_ = true; }
  // A write waits for its answer (the source holds its notices meanwhile).
  bool writing() const { return writing_; }
  // The last Execute / DeleteSpace reached the core (it took the
  // submission), whatever came of it.
  bool submitted() const { return submitted_; }

 private:
  // Submits |submission| (its store is set here) and waits as Execute says.
  std::optional<host_v1::Completed> Run(host_v1::Submission submission,
                                        const model::Families& reads,
                                        std::string* why);

  DataCoreMount* const mount_;
  const model::ReadModel& model_;
  bool ended_ = false;
  bool writing_ = false;
  bool submitted_ = false;
  uint64_t ticket_ = 0;
  std::optional<host_v1::Completed> answer_;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_WRITE_CHANNEL_H_
