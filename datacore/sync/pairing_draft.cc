// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "datacore/sync/pairing_draft.h"

#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "datacore/codec/host_v1.h"

namespace phi_datacore::sync {

ProfileTarget ProfileTarget::AccountProfile(std::string id) {
  ProfileTarget target;
  target.account_profile = std::move(id);
  return target;
}

ProfileTarget ProfileTarget::RegisterNew() {
  ProfileTarget target;
  target.register_new = true;
  return target;
}

AccountProfileTarget AccountProfileTarget::AdoptedBy(std::string local) {
  AccountProfileTarget target;
  target.adopted_by = std::move(local);
  return target;
}

AccountProfileTarget AccountProfileTarget::Create() {
  AccountProfileTarget target;
  target.create = true;
  return target;
}

SpaceTarget SpaceTarget::AccountSpace(std::string id) {
  SpaceTarget target;
  target.account_space = std::move(id);
  return target;
}

SpaceTarget SpaceTarget::AddAsNew() {
  SpaceTarget target;
  target.add_as_new = true;
  return target;
}

PairingDraft::PairingDraft(host_v1::PairingView view) : view(std::move(view)) {
  for (const host_v1::PairingLocalProfile& profile : this->view.profiles) {
    if (const auto* id =
            std::get_if<host_v1::PairingLocalProfile::kAccountProfile>(
                &profile.proposal)) {
      profiles[profile.id] = ProfileTarget::AccountProfile(*id);
    } else if (profile.proposal.index() ==
               host_v1::PairingLocalProfile::kRegisterNew) {
      profiles[profile.id] = ProfileTarget::RegisterNew();
    }
  }
}

void PairingDraft::Take(const host_v1::PairingOptions& evaluated) {
  options = evaluated;
  for (const host_v1::PairingProfileOptions& row : evaluated.profiles) {
    if (!row.fixed && profiles.contains(row.profile)) {
      continue;
    }
    if (const auto* id =
            std::get_if<host_v1::PairingProfileOptions::kAccountProfile>(
                &row.selection)) {
      profiles[row.profile] = ProfileTarget::AccountProfile(*id);
    } else if (row.selection.index() ==
               host_v1::PairingProfileOptions::kRegisterNew) {
      profiles[row.profile] = ProfileTarget::RegisterNew();
    }
  }
  for (const host_v1::PairingAccountProfileOptions& row :
       evaluated.account_profiles) {
    if (account_profiles.contains(row.account_profile)) {
      continue;
    }
    if (const auto* local =
            std::get_if<host_v1::PairingAccountProfileOptions::kAdoptedBy>(
                &row.choice)) {
      account_profiles[row.account_profile] =
          AccountProfileTarget::AdoptedBy(*local);
    } else if (row.choice.index() ==
               host_v1::PairingAccountProfileOptions::kCreate) {
      account_profiles[row.account_profile] = AccountProfileTarget::Create();
    }
  }
  for (const host_v1::PairingSpaceOptions& row : evaluated.spaces) {
    if (spaces.contains(row.space)) {
      continue;
    }
    if (const auto* id =
            std::get_if<host_v1::PairingSpaceOptions::kAccountSpace>(
                &row.assignment)) {
      spaces[row.space] = SpaceTarget::AccountSpace(*id);
    } else if (row.assignment.index() ==
               host_v1::PairingSpaceOptions::kAddAsNew) {
      spaces[row.space] = SpaceTarget::AddAsNew();
    } else if (row.suggestion) {
      spaces[row.space] = SpaceTarget::AccountSpace(*row.suggestion);
    }
  }
}

host_v1::PairingChoices PairingDraft::Choices(
    const std::string& new_profile_name) const {
  host_v1::PairingChoices choices;
  for (const host_v1::PairingLocalProfile& profile : view.profiles) {
    const auto it = profiles.find(profile.id);
    if (it == profiles.end()) {
      continue;
    }
    host_v1::PairingProfileChoice& choice = choices.profiles.emplace_back();
    choice.profile = profile.id;
    if (it->second.register_new) {
      choice.target.emplace<host_v1::PairingProfileChoice::kRegisterNew>();
    } else {
      choice.target.emplace<host_v1::PairingProfileChoice::kAccountProfile>(
          it->second.account_profile);
    }
  }
  for (const host_v1::PairingAccountProfile& account : view.account_profiles) {
    const auto it = account_profiles.find(account.id);
    if (it == account_profiles.end()) {
      continue;
    }
    if (it->second.create) {
      choices.create.push_back(account.id);
      // The core refuses a confirmation with `create` and no
      // `new_profile_name`, whether or not a name is blank (FLOW:365-367).
      choices.new_profile_name = new_profile_name;
    } else {
      host_v1::PairingAccountProfileChoice& choice =
          choices.account_profiles.emplace_back();
      choice.account_profile = account.id;
      choice.adopted_by = it->second.adopted_by;
    }
  }
  for (const host_v1::PairingLocalSpace& space : view.spaces) {
    const auto it = spaces.find(space.id);
    if (it == spaces.end()) {
      continue;
    }
    host_v1::PairingSpaceChoice& choice = choices.spaces.emplace_back();
    choice.space = space.id;
    if (it->second.add_as_new) {
      choice.target.emplace<host_v1::PairingSpaceChoice::kAddAsNew>();
    } else {
      choice.target.emplace<host_v1::PairingSpaceChoice::kAccountSpace>(
          it->second.account_space);
    }
  }
  return choices;
}

// static
std::optional<ReplaceOffer> ReplaceOffer::Offered(
    const host_v1::ReplacePlan& plan,
    const host_v1::PairingView& view) {
  // REPL:132-134.
  if ((plan.admission != host_v1::ReplaceAdmission::kReplaceable &&
       plan.admission != host_v1::ReplaceAdmission::kDefaultUnavailable) ||
      !plan.device || !plan.device->holds_data) {
    return std::nullopt;
  }
  ReplaceOffer offer;
  offer.plan = plan;
  // REPL:135-137.
  for (const std::string& id : plan.removed_profiles) {
    std::string name = id;
    for (const host_v1::PairingLocalProfile& profile : view.profiles) {
      if (profile.id == id) {
        if (!profile.name.empty()) {
          name = profile.name;
        }
        break;
      }
    }
    offer.removed_names.push_back(std::move(name));
  }
  return offer;
}

bool ReplaceOffer::replaceable() const {
  return plan.admission == host_v1::ReplaceAdmission::kReplaceable;
}

}  // namespace phi_datacore::sync
