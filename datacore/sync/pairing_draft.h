// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef DATACORE_SYNC_PAIRING_DRAFT_H_
#define DATACORE_SYNC_PAIRING_DRAFT_H_

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "datacore/codec/host_v1.h"

// The rows of a pairing with choices: what the review showed, the options of
// the last evaluation, and the user's choices, from which the confirmation is
// built unchanged. Mac's DataCorePairingDraft (MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715,
// Sources/DataCore/DataCoreSyncSetup.swift:275-392, "FLOW" below). The client
// matches nothing itself: every change is evaluated by the core (phi_host.proto
// EvaluatePairing).

namespace phi_datacore::sync {

namespace host_v1 = phi_datacore::host_v1;

// What a Profile of this device becomes (FLOW:279-282).
struct ProfileTarget {
  static ProfileTarget AccountProfile(std::string id);
  static ProfileTarget RegisterNew();

  // Empty with |register_new|.
  std::string account_profile;
  bool register_new = false;

  bool operator==(const ProfileTarget&) const = default;
};

// What a Profile of the account becomes on this device (FLOW:284-287).
struct AccountProfileTarget {
  static AccountProfileTarget AdoptedBy(std::string local);
  static AccountProfileTarget Create();

  // The Profile of this device that stands for it; empty with |create|.
  std::string adopted_by;
  bool create = false;

  bool operator==(const AccountProfileTarget&) const = default;
};

// What a Space of this device becomes (FLOW:289-292).
struct SpaceTarget {
  static SpaceTarget AccountSpace(std::string id);
  static SpaceTarget AddAsNew();

  // Empty with |add_as_new|.
  std::string account_space;
  bool add_as_new = false;

  bool operator==(const SpaceTarget&) const = default;
};

struct PairingDraft {
  // The review's proposal for each Profile of this device (FLOW:304-313).
  explicit PairingDraft(host_v1::PairingView view);

  // Takes what the evaluation says the model takes where the user chose
  // nothing, and the selection of a row that no choice changes
  // (FLOW:317-341).
  void Take(const host_v1::PairingOptions& evaluated);

  // The choices that the confirmation sends: exactly these rows, in the
  // view's order (FLOW:344-384). |new_profile_name| goes with a `create`
  // only (FLOW:365-368).
  host_v1::PairingChoices Choices(const std::string& new_profile_name) const;

  host_v1::PairingView view;
  std::optional<host_v1::PairingOptions> options;
  // By the native id of a Profile of this device.
  std::map<std::string, ProfileTarget> profiles;
  // By the id of a Profile of the account.
  std::map<std::string, AccountProfileTarget> account_profiles;
  // By the id of a Space of this device.
  std::map<std::string, SpaceTarget> spaces;

  bool operator==(const PairingDraft&) const = default;
};

// What the sync method page and the replace's confirmation show: the core's
// plan and the names of the Profiles it removes, from the review that waits.
// Mac's DataCoreReplaceOffer (MACDC
// Sources/DataCore/DataCoreReplace.swift:116-140).
struct ReplaceOffer {
  // The offer of the core's preview for |view|, the review that waits;
  // nullopt when the core admits none (an account that holds nothing) or
  // the device holds no more than a new installation (REPL:128-134).
  static std::optional<ReplaceOffer> Offered(const host_v1::ReplacePlan& plan,
                                             const host_v1::PairingView& view);

  // Whether the replace can start; DEFAULT_UNAVAILABLE shows the
  // confirmation without it (REPL:124-126).
  bool replaceable() const;

  host_v1::ReplacePlan plan;
  // The names of plan.removed_profiles, in that order: the review's name,
  // the native id when the review has none (REPL:120-122, :135-137).
  std::vector<std::string> removed_names;

  bool operator==(const ReplaceOffer&) const = default;
};

}  // namespace phi_datacore::sync

#endif  // DATACORE_SYNC_PAIRING_DRAFT_H_
