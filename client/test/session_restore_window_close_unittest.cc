// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Which member of a whole Phi window's close Undo Close discards on arrival
// (session restore), ported from Mac's table tests
// (phibrowser-mac a3e51aed, Tests/PhiBrowserTests/
// WindowCloseUndoRoutingTests.swift:219-246; the rule is
// discardsWindowCloseMember, Sources/States/Space/SpaceManager.swift:
// 4608-4625). Each case names the Mac test or line it comes from.

#include <string>
#include <vector>

#include "client/session_restore/lazy_restore.h"
#include "client/session_restore/window_close.h"
#include "gtest/gtest.h"

namespace phi_client::session_restore {
namespace {

// Mac's fixture: the stored Spaces "default-space" and "second" on Default,
// "other" on Profile 1, an agent Space and an Incognito Space; "deleted" is
// none of them.
const std::vector<SpaceCandidate> kKnown = {
    {"default-space", "Default", true},    {"second", "Default", true},
    {"other", "Profile 1", true},          {"agent", "Default", false},
    {"incognito", "phi-incognito", false},
};

// MT:219-222.
TEST(DiscardsWindowCloseMemberTest, AMemberOnADeletedSpaceIsDiscarded) {
  EXPECT_TRUE(
      DiscardsWindowCloseMember("close-1", "deleted", "Default", kKnown));
}

// MT:224-227.
TEST(DiscardsWindowCloseMemberTest, AMemberOnAnAgentSpaceIsDiscarded) {
  EXPECT_TRUE(DiscardsWindowCloseMember("close-1", "agent", "Default", kKnown));
}

// MT:229-235.
TEST(DiscardsWindowCloseMemberTest,
     AMemberWhoseSpaceMovedToAnotherProfileIsDiscarded) {
  EXPECT_TRUE(DiscardsWindowCloseMember("close-1", "other", "Default", kKnown));
}

// MT:237-240.
TEST(DiscardsWindowCloseMemberTest, AMemberOnALiveSpaceIsKept) {
  EXPECT_FALSE(
      DiscardsWindowCloseMember("close-1", "second", "Default", kKnown));
}

// MT:242-246.
TEST(DiscardsWindowCloseMemberTest, AWindowWithoutACloseIdIsNeverDiscarded) {
  EXPECT_FALSE(DiscardsWindowCloseMember("", "deleted", "Default", kKnown));
}

// SM:4618-4619: an empty profile id keeps the stamped Space.
TEST(DiscardsWindowCloseMemberTest, AnEmptyProfileKeepsTheStampedSpace) {
  EXPECT_FALSE(DiscardsWindowCloseMember("close-1", "other", "", kKnown));
}

// SM:4569-4573 with :520-522: an Incognito Space is no automatic target.
TEST(DiscardsWindowCloseMemberTest, AMemberOnAnIncognitoSpaceIsDiscarded) {
  EXPECT_TRUE(
      DiscardsWindowCloseMember("close-1", "incognito", "Default", kKnown));
}

// SM:4616: a member without a restored Space is not this rule's.
TEST(DiscardsWindowCloseMemberTest, AMemberWithoutARestoredSpaceIsKept) {
  EXPECT_FALSE(DiscardsWindowCloseMember("close-1", "", "Default", kKnown));
}

}  // namespace
}  // namespace phi_client::session_restore
