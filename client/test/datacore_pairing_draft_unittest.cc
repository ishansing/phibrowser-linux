// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The rows of a pairing with choices (datacore/sync/pairing_draft.h). The
// contract is Mac's data-core branch (MACDC = phibrowser-mac
// origin/integration/phi-data-core 84ad0715): "FLOW:N" =
// Sources/DataCore/DataCoreSyncSetup.swift; and the data core's
// phi_host.proto (pin 823f8e2, "proto:N").

#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "datacore/codec/host_v1.h"
#include "datacore/sync/pairing_draft.h"
#include "gtest/gtest.h"

namespace phi_datacore::sync {

// Found by the test framework through the targets' namespace.
void PrintTo(const ProfileTarget& target, std::ostream* out) {
  *out << (target.register_new ? "register_new"
                               : "account_profile " + target.account_profile);
}

void PrintTo(const AccountProfileTarget& target, std::ostream* out) {
  *out << (target.create ? "create" : "adopted_by " + target.adopted_by);
}

void PrintTo(const SpaceTarget& target, std::ostream* out) {
  *out << (target.add_as_new ? "add_as_new"
                             : "account_space " + target.account_space);
}

namespace {

using Choices = host_v1::PairingChoices;
using LocalProfile = host_v1::PairingLocalProfile;

// The row of |key|, or nullopt: a missing row fails the comparison, not the
// test program.
template <typename T>
std::optional<T> At(const std::map<std::string, T>& rows,
                    const std::string& key) {
  const auto it = rows.find(key);
  if (it == rows.end()) {
    return std::nullopt;
  }
  return it->second;
}

LocalProfile Local(const std::string& id,
                   std::optional<std::string> proposal,
                   bool fixed = false) {
  LocalProfile profile;
  profile.id = id;
  profile.name = id + "-name";
  profile.is_default = fixed;
  profile.fixed = fixed;
  if (proposal) {
    profile.proposal.emplace<LocalProfile::kAccountProfile>(*proposal);
  } else {
    profile.proposal.emplace<LocalProfile::kRegisterNew>();
  }
  return profile;
}

host_v1::PairingAccountProfile Account(std::string id) {
  host_v1::PairingAccountProfile profile;
  profile.id = std::move(id);
  profile.name = profile.id + "-name";
  profile.creatable = true;
  return profile;
}

host_v1::PairingLocalSpace LocalSpace(std::string id) {
  host_v1::PairingLocalSpace space;
  space.id = std::move(id);
  space.profile = "default";
  space.name = space.id + "-name";
  return space;
}

// Default (fixed, proposed for A0), Work (proposed for A1), Home (register
// new); the account's A0, A1, A2; the device's Spaces s1, s2, s3.
host_v1::PairingView ThreeProfiles() {
  host_v1::PairingView view;
  view.profiles = {Local("default", "A0", /*fixed=*/true), Local("work", "A1"),
                   Local("home", std::nullopt)};
  view.account_profiles = {Account("A0"), Account("A1"), Account("A2"),
                           Account("A3")};
  view.spaces = {LocalSpace("s1"), LocalSpace("s2"), LocalSpace("s3")};
  return view;
}

host_v1::PairingProfileChoice ProfileChoice(std::string profile,
                                            std::optional<std::string> target) {
  host_v1::PairingProfileChoice choice;
  choice.profile = std::move(profile);
  if (target) {
    choice.target.emplace<host_v1::PairingProfileChoice::kAccountProfile>(
        *target);
  } else {
    choice.target.emplace<host_v1::PairingProfileChoice::kRegisterNew>();
  }
  return choice;
}

host_v1::PairingSpaceChoice SpaceChoice(std::string space,
                                        std::optional<std::string> target) {
  host_v1::PairingSpaceChoice choice;
  choice.space = std::move(space);
  if (target) {
    choice.target.emplace<host_v1::PairingSpaceChoice::kAccountSpace>(*target);
  } else {
    choice.target.emplace<host_v1::PairingSpaceChoice::kAddAsNew>();
  }
  return choice;
}

TEST(DatacorePairingDraftTest, DraftTakesTheProposal) {
  // Mac: FLOW:304-313 (the proposal of each Profile of the device),
  // :344-354 (a choice per row with a target, in the view's order).
  const PairingDraft draft(ThreeProfiles());
  EXPECT_EQ(ProfileTarget::AccountProfile("A0"), At(draft.profiles, "default"));
  EXPECT_EQ(ProfileTarget::AccountProfile("A1"), At(draft.profiles, "work"));
  EXPECT_EQ(ProfileTarget::RegisterNew(), At(draft.profiles, "home"));
  EXPECT_EQ(3u, draft.profiles.size());
  EXPECT_TRUE(draft.account_profiles.empty());
  EXPECT_TRUE(draft.spaces.empty());
  EXPECT_FALSE(draft.options.has_value());

  Choices expected;
  expected.profiles = {ProfileChoice("default", "A0"),
                       ProfileChoice("work", "A1"),
                       ProfileChoice("home", std::nullopt)};
  // No create, so no name (FLOW:365-368).
  EXPECT_EQ(expected, draft.Choices("Profile"));
}

TEST(DatacorePairingDraftTest, AProfileWithoutAProposalHasNoRow) {
  // Mac: FLOW:310 (`case nil: break`).
  host_v1::PairingView view = ThreeProfiles();
  view.profiles[2].proposal = std::monostate();
  const PairingDraft draft(std::move(view));
  EXPECT_EQ(0u, draft.profiles.count("home"));
  EXPECT_EQ(2u, draft.Choices("Profile").profiles.size());
}

host_v1::PairingProfileOptions ProfileOptions(
    std::string profile,
    std::optional<std::string> selection,
    bool fixed = false) {
  host_v1::PairingProfileOptions row;
  row.profile = std::move(profile);
  row.fixed = fixed;
  if (selection) {
    row.selection.emplace<host_v1::PairingProfileOptions::kAccountProfile>(
        *selection);
  } else {
    row.selection.emplace<host_v1::PairingProfileOptions::kRegisterNew>();
  }
  return row;
}

TEST(DatacorePairingDraftTest, TakeFillsOnlyUnchosenRowsAndFixed) {
  // Mac: FLOW:317-341.
  struct Row {
    const char* what;
    // Applied to a draft of ThreeProfiles() before Take.
    void (*before)(PairingDraft&);
    host_v1::PairingOptions options;
    // Checked after Take.
    void (*check)(const PairingDraft&);
  };
  host_v1::PairingOptions fixed_overrides;
  fixed_overrides.profiles = {ProfileOptions("default", "A0", true)};
  host_v1::PairingOptions unfixed_kept;
  unfixed_kept.profiles = {ProfileOptions("work", "A2")};
  host_v1::PairingOptions unchosen_profile;
  unchosen_profile.profiles = {ProfileOptions("home", "A3")};

  host_v1::PairingOptions account_rows;
  account_rows.account_profiles.resize(3);
  account_rows.account_profiles[0].account_profile = "A1";
  account_rows.account_profiles[0]
      .choice.emplace<host_v1::PairingAccountProfileOptions::kCreate>();
  account_rows.account_profiles[1].account_profile = "A2";
  account_rows.account_profiles[1]
      .choice.emplace<host_v1::PairingAccountProfileOptions::kAdoptedBy>(
          "home");
  account_rows.account_profiles[2].account_profile = "A3";
  account_rows.account_profiles[2]
      .choice.emplace<host_v1::PairingAccountProfileOptions::kCreate>();

  host_v1::PairingOptions space_rows;
  space_rows.spaces.resize(4);
  space_rows.spaces[0].space = "s1";
  space_rows.spaces[0]
      .assignment.emplace<host_v1::PairingSpaceOptions::kAccountSpace>("X1");
  space_rows.spaces[0].suggestion = "X9";
  space_rows.spaces[1].space = "s2";
  space_rows.spaces[1].suggestion = "X2";
  space_rows.spaces[2].space = "s3";
  space_rows.spaces[2]
      .assignment.emplace<host_v1::PairingSpaceOptions::kAddAsNew>();
  space_rows.spaces[3].space = "s4";  // Neither: no row.

  const Row rows[] = {
      {"a fixed row's selection overrides the user's",
       [](PairingDraft& d) {
         d.profiles["default"] = ProfileTarget::AccountProfile("A2");
       },
       fixed_overrides,
       [](const PairingDraft& d) {
         EXPECT_EQ(ProfileTarget::AccountProfile("A0"),
                   At(d.profiles, "default"));
       }},
      {"a chosen row that is not fixed keeps the user's choice",
       [](PairingDraft& d) {
         d.profiles["work"] = ProfileTarget::RegisterNew();
       },
       unfixed_kept,
       [](const PairingDraft& d) {
         EXPECT_EQ(ProfileTarget::RegisterNew(), At(d.profiles, "work"));
       }},
      {"an unchosen Profile row takes the selection",
       [](PairingDraft& d) { d.profiles.erase("home"); }, unchosen_profile,
       [](const PairingDraft& d) {
         EXPECT_EQ(ProfileTarget::AccountProfile("A3"), At(d.profiles, "home"));
       }},
      {"unchosen account rows take create / adopted_by; a chosen one keeps it",
       [](PairingDraft& d) {
         d.account_profiles["A3"] = AccountProfileTarget::AdoptedBy("work");
       },
       account_rows,
       [](const PairingDraft& d) {
         EXPECT_EQ(AccountProfileTarget::Create(),
                   At(d.account_profiles, "A1"));
         EXPECT_EQ(AccountProfileTarget::AdoptedBy("home"),
                   At(d.account_profiles, "A2"));
         EXPECT_EQ(AccountProfileTarget::AdoptedBy("work"),
                   At(d.account_profiles, "A3"));
       }},
      {"an unchosen Space takes the assignment, else the suggestion",
       [](PairingDraft& d) {}, space_rows,
       [](const PairingDraft& d) {
         EXPECT_EQ(SpaceTarget::AccountSpace("X1"), At(d.spaces, "s1"));
         EXPECT_EQ(SpaceTarget::AccountSpace("X2"), At(d.spaces, "s2"));
         EXPECT_EQ(SpaceTarget::AddAsNew(), At(d.spaces, "s3"));
         EXPECT_EQ(0u, d.spaces.count("s4"));
       }},
      {"a chosen Space keeps the user's choice",
       [](PairingDraft& d) { d.spaces["s2"] = SpaceTarget::AddAsNew(); },
       space_rows,
       [](const PairingDraft& d) {
         EXPECT_EQ(SpaceTarget::AddAsNew(), At(d.spaces, "s2"));
       }},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(row.what);
    PairingDraft draft(ThreeProfiles());
    row.before(draft);
    draft.Take(row.options);
    row.check(draft);
    // The options are kept as the last evaluation's.
    ASSERT_TRUE(draft.options.has_value());
    EXPECT_EQ(std::optional(row.options), draft.options);
  }
}

TEST(DatacorePairingDraftTest, ChoicesCarryCreateWithTheName) {
  // Mac: FLOW:356-384; the core refuses `create` without
  // `new_profile_name` (FLOW:365-368, proto:736-739).
  PairingDraft draft(ThreeProfiles());
  draft.account_profiles["A2"] = AccountProfileTarget::Create();
  draft.account_profiles["A3"] = AccountProfileTarget::AdoptedBy("home");
  draft.spaces["s3"] = SpaceTarget::AddAsNew();
  draft.spaces["s1"] = SpaceTarget::AccountSpace("X1");
  // A row the view does not list is not sent (FLOW:356, :373: by the view).
  draft.spaces["gone"] = SpaceTarget::AddAsNew();
  draft.account_profiles["A9"] = AccountProfileTarget::Create();

  Choices expected;
  expected.profiles = {ProfileChoice("default", "A0"),
                       ProfileChoice("work", "A1"),
                       ProfileChoice("home", std::nullopt)};
  host_v1::PairingAccountProfileChoice adopted;
  adopted.account_profile = "A3";
  adopted.adopted_by = "home";
  expected.account_profiles = {adopted};
  expected.create = {"A2"};
  expected.new_profile_name = "Profil";
  // In the view's order, not the order of choosing.
  expected.spaces = {SpaceChoice("s1", "X1"), SpaceChoice("s3", std::nullopt)};
  EXPECT_EQ(expected, draft.Choices("Profil"));

  // An account row removed again (the user chose "Not on this device"):
  // no entry, and no name without a create.
  draft.account_profiles.erase("A2");
  const Choices without = draft.Choices("Profil");
  EXPECT_TRUE(without.create.empty());
  EXPECT_EQ("", without.new_profile_name);
  EXPECT_EQ(1u, without.account_profiles.size());
}

// --- ReplaceOffer (Mac DataCoreReplace.swift, "REPL:N") ---

host_v1::ReplacePlan PlanOf(host_v1::ReplaceAdmission admission,
                            bool holds_data,
                            std::vector<std::string> removed) {
  host_v1::ReplacePlan plan;
  plan.admission = admission;
  plan.removed_profiles = std::move(removed);
  host_v1::ReplaceDeviceCounts device;
  device.holds_data = holds_data;
  device.spaces = 3;
  plan.device = device;
  return plan;
}

// REPL:132-134: an offer only for REPLACEABLE or DEFAULT_UNAVAILABLE and a
// device that holds data; replaceable only for REPLACEABLE (REPL:126).
TEST(DatacoreReplaceOfferTest, OfferedOnlyForAdmittedPlansOfDevicesWithData) {
  using Admission = host_v1::ReplaceAdmission;
  struct Row {
    Admission admission;
    bool holds_data;
    bool offered;
    bool replaceable;
  };
  const Row rows[] = {
      {Admission::kReplaceable, true, true, true},
      {Admission::kDefaultUnavailable, true, true, false},
      {Admission::kReplaceable, false, false, false},
      {Admission::kDefaultUnavailable, false, false, false},
      {Admission::kAccountEmpty, true, false, false},
      {Admission::kUnspecified, true, false, false},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(static_cast<int>(row.admission));
    SCOPED_TRACE(row.holds_data);
    const std::optional<ReplaceOffer> offer = ReplaceOffer::Offered(
        PlanOf(row.admission, row.holds_data, {}), ThreeProfiles());
    ASSERT_EQ(row.offered, offer.has_value());
    if (offer) {
      EXPECT_EQ(row.replaceable, offer->replaceable());
    }
  }
  // A plan without device counts holds no data.
  host_v1::ReplacePlan bare;
  bare.admission = Admission::kReplaceable;
  EXPECT_FALSE(ReplaceOffer::Offered(bare, ThreeProfiles()).has_value());
}

// REPL:135-137: the review's names in the plan's order; the native id when
// the review has no name for it, or an empty one.
TEST(DatacoreReplaceOfferTest, RemovedNamesFollowThePlanWithIdFallback) {
  host_v1::PairingView view = ThreeProfiles();
  view.profiles[1].name = "";  // "work" has an empty name.
  const std::optional<ReplaceOffer> offer =
      ReplaceOffer::Offered(PlanOf(host_v1::ReplaceAdmission::kReplaceable,
                                   true, {"home", "work", "unknown"}),
                            view);
  ASSERT_TRUE(offer.has_value());
  const ReplaceOffer offered = offer.value_or(ReplaceOffer());
  EXPECT_EQ((std::vector<std::string>{"home-name", "work", "unknown"}),
            offered.removed_names);
  EXPECT_EQ((std::vector<std::string>{"home", "work", "unknown"}),
            offered.plan.removed_profiles);
}

}  // namespace
}  // namespace phi_datacore::sync
