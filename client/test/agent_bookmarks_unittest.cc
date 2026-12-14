// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.bookmarks.list / add / addFolder / update / move
// (phibrowser-mac f616b194
// Sources/States/AgentSpace/AgentSpaceRouter+Management.swift, "MM" below,
// :1346-1526) and bookmarks.remove (MM:1528-1546).

#include "client/agent_bookmarks.h"

#include <string>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/bookmark_store.h"
#include "client/space_model.h"
#include "client/test/fake_access.h"
#include "client/test/fake_bookmark_store.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr AgentErrorCode kInvalid = AgentErrorCode::kInvalidPayload;

SpaceInfo Space(const std::string& id, const std::string& profile) {
  SpaceInfo space;
  space.id = id;
  space.name = id;
  space.profile_id = profile;
  return space;
}

BookmarkNode Page(const std::string& guid,
                  const std::string& parent,
                  const std::string& title,
                  const std::string& url) {
  BookmarkNode node;
  node.guid = guid;
  node.parent = parent;
  node.title = title;
  node.url = url;
  return node;
}

BookmarkNode Folder(const std::string& guid,
                    const std::string& parent,
                    const std::string& title) {
  BookmarkNode node;
  node.guid = guid;
  node.parent = parent;
  node.title = title;
  node.folder = true;
  return node;
}

// The shell side over a FakeBookmarkStore: the user's two Spaces (the
// default role on "s2", not on the first), an Incognito Space and an agent
// Space; counts the refreshes of the bookmark areas.
class FakeBookmarkHost : public AgentBookmarkHost {
 public:
  BookmarkStore* AgentBookmarkStore() override {
    return has_store ? &store : nullptr;
  }
  std::vector<SpaceInfo> AgentBookmarkSpaces() override { return spaces; }
  std::string AgentBookmarkDefaultSpace() override { return default_space; }
  void AgentBookmarksChanged() override { ++refreshes; }

  FakeBookmarkStore store;
  bool has_store = true;
  std::vector<SpaceInfo> spaces = {
      Space("default-space", "P"), Space("s2", "P2"),
      Space("space.incognito.1", "otr"), Space("agentspace-1", "P")};
  std::string default_space = "s2";
  int refreshes = 0;
};

class AgentBookmarksTest : public testing::Test {
 protected:
  AgentBookmarksTest() {
    preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  }
  AgentVerbResult Run(const std::string& verb, const std::string& payload) {
    return RunAgentBookmarkVerb(&preferences_, &host_,
                                "agentSpace.bookmarks." + verb, payload);
  }
  static void ExpectFails(const AgentVerbResult& result,
                          AgentErrorCode code,
                          const std::string& reason = "") {
    EXPECT_FALSE(result.ok);
    EXPECT_EQ(code, result.code) << AgentErrorCodeName(result.code);
    EXPECT_EQ(reason, result.reason);
  }
  // "default-space": a folder with a page in it, then a page; "s2": a folder
  // with a sub-folder, a page; the Incognito Space: one page.
  void Seed() {
    host_.store.Tree("default-space") = {
        Folder("F1", "", "Docs"), Page("B1", "F1", "One", "http://a.test/1"),
        Page("B2", "", "Two", "http://a.test/2")};
    host_.store.Tree("s2") = {Folder("F2", "", "Work"),
                              Folder("F3", "F2", "Inner"),
                              Page("B3", "", "Three", "http://b.test/")};
    host_.store.Tree("space.incognito.1") = {
        Page("B9", "", "Hidden", "http://c.test/")};
  }

  std::string LastCall() const {
    return host_.store.calls.empty() ? "" : host_.store.calls.back();
  }

  FakePreferences preferences_;
  FakeBookmarkHost host_;
};

// Mac (registerUserSpaceManaged, ExtensionMessageRouter.swift:65-80,
// :535-552): with the switch off every verb is refused before its payload is
// read, and the store is neither read nor written.
TEST_F(AgentBookmarksTest, WithTheSwitchOffEveryVerbIsRefusedFirst) {
  Seed();
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  for (const char* verb :
       {"list", "add", "addFolder", "update", "move", "remove"}) {
    for (const char* payload :
         {"not json", "{}",
          R"({"guid":"B2","url":"http://x.test/","title":"T"})"}) {
      SCOPED_TRACE(std::string(verb) + " " + payload);
      ExpectFails(Run(verb, payload),
                  AgentErrorCode::kUserSpaceOperationsDisabled);
    }
  }
  ExpectFails(
      RunAgentBookmarkVerb(nullptr, &host_, "agentSpace.bookmarks.list", "{}"),
      AgentErrorCode::kUserSpaceOperationsDisabled);
  EXPECT_TRUE(host_.store.calls.empty());
  EXPECT_EQ(0, host_.refreshes);
}

// MM:1352-1358: without a spaceId (or with an empty one) the tree is the
// default Space's, not the first's; MM:1371-1407 the fields; a split
// bookmark's second pane is secondaryUrl.
TEST_F(AgentBookmarksTest, ListWithoutASpaceIsTheDefaultSpacesTree) {
  Seed();
  BookmarkNode split = Page("B4", "", "Split", "http://b.test/a");
  split.panes = {{"http://b.test/b", ""}};
  host_.store.Tree("s2").push_back(split);
  const char* expected =
      R"({"bookmarks":[)"
      R"({"children":[{"children":[],"guid":"F3","index":0,"isFolder":true,)"
      R"("title":"Inner"}],"guid":"F2","index":0,"isFolder":true,)"
      R"("title":"Work"},)"
      R"({"guid":"B3","index":1,"isFolder":false,"title":"Three",)"
      R"("url":"http://b.test/"},)"
      R"({"guid":"B4","index":2,"isFolder":false,)"
      R"("secondaryUrl":"http://b.test/b","title":"Split",)"
      R"("url":"http://b.test/a"}],"profileId":"P2","spaceId":"s2"})";
  for (const char* payload : {"{}", R"({"spaceId":""})", R"({"spaceId":3})"}) {
    SCOPED_TRACE(payload);
    const AgentVerbResult result = Run("list", payload);
    ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code);
    EXPECT_EQ(expected, result.fields_json);
  }
  EXPECT_EQ(0, host_.refreshes);
}

TEST_F(AgentBookmarksTest, ListNamesASpace) {
  Seed();
  const AgentVerbResult result = Run("list", R"({"spaceId":"default-space"})");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(R"({"bookmarks":[)"
            R"({"children":[{"guid":"B1","index":0,"isFolder":false,)"
            R"("title":"One","url":"http://a.test/1"}],"guid":"F1","index":0,)"
            R"("isFolder":true,"title":"Docs"},)"
            R"({"guid":"B2","index":1,"isFolder":false,"title":"Two",)"
            R"("url":"http://a.test/2"}],)"
            R"("profileId":"P","spaceId":"default-space"})",
            result.fields_json);
}

// An agent Space's id is agent_space; an Incognito Space's is
// unknown_space, as an id no
// Space has (MM:1369-1371).
TEST_F(AgentBookmarksTest, AgentAndIncognitoSpacesAreRefused) {
  Seed();
  for (const char* verb : {"list", "add", "addFolder"}) {
    SCOPED_TRACE(verb);
    const std::string fields = R"("url":"http://x.test/","title":"T")";
    ExpectFails(Run(verb, R"({"spaceId":"agentspace-1",)" + fields + "}"),
                kInvalid, "agent_space");
    ExpectFails(Run(verb, R"({"spaceId":"space.incognito.1",)" + fields + "}"),
                kInvalid, "unknown_space");
    ExpectFails(Run(verb, R"({"spaceId":"nope",)" + fields + "}"), kInvalid,
                "unknown_space");
  }
  EXPECT_TRUE(host_.store.calls.empty());
}

// MM:1366-1368 and the others: no store is no_account.
TEST_F(AgentBookmarksTest, WithoutAStoreEveryVerbIsNoAccount) {
  Seed();
  host_.store.usable = false;
  for (const char* verb :
       {"list", "add", "addFolder", "update", "move", "remove"}) {
    SCOPED_TRACE(verb);
    ExpectFails(
        Run(verb, R"({"guid":"B2","url":"http://x.test/","title":"T"})"),
        kInvalid, "no_account");
  }
  host_.has_store = false;
  ExpectFails(Run("list", "{}"), kInvalid, "no_account");
}

// MM:1412-1438: a bookmark in the default Space's tree at the end of its
// folder; the URL normalized as Mac's normalizedURL (LocalStore+Bookmark.
// swift:2414-2423); `index` ignored; the bookmark area reads
// the store again.
TEST_F(AgentBookmarksTest, AddPutsABookmarkAtTheEndOfItsFolder) {
  Seed();
  const AgentVerbResult result = Run(
      "add",
      R"({"url":" b.test/new ","title":"New","parentGuid":"F2","index":0})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  ASSERT_EQ(1u, host_.store.calls.size());
  EXPECT_EQ("create s2 [F2] https://b.test/new | New", host_.store.calls[0]);
  EXPECT_EQ(R"({"guid":"B1"})", result.fields_json);
  EXPECT_EQ(1, host_.refreshes);

  // No title: the store's (the URL); no parent: the top level.
  ASSERT_TRUE(
      Run("add", R"({"url":"http://a.test/3","spaceId":"default-space"})").ok);
  EXPECT_EQ("create default-space [] http://a.test/3 | ", host_.store.calls[1]);
}

TEST_F(AgentBookmarksTest, AddRefusesABadPayloadFirst) {
  Seed();
  // The payload is checked before the Space (MM:1413-1414).
  for (const char* payload : {"[]", "{}", R"({"url":""})", R"({"url":7})",
                              R"({"spaceId":"agentspace-1"})"}) {
    SCOPED_TRACE(payload);
    ExpectFails(Run("add", payload), kInvalid);
  }
  // MM:1422: what normalizedURL refuses.
  ExpectFails(Run("add", R"({"url":"   "})"), kInvalid, "invalid_url");
  ExpectFails(Run("add", R"({"url":"a b.test"})"), kInvalid, "invalid_url");
  EXPECT_TRUE(host_.store.calls.empty());
}

// MM:1423-1428: the parent must be a folder; Linux's choice: one of the
// target Space's tree.
TEST_F(AgentBookmarksTest, AddNeedsAFolderOfThatSpace) {
  Seed();
  for (const char* parent : {"nope", "B3", "F1", ""}) {
    SCOPED_TRACE(parent);
    ExpectFails(Run("add", R"({"url":"http://x.test/","parentGuid":")" +
                               std::string(parent) + R"("})"),
                kInvalid, "unknown_folder");
    ExpectFails(Run("addFolder", R"({"title":"T","parentGuid":")" +
                                     std::string(parent) + R"("})"),
                kInvalid, "unknown_folder");
  }
  EXPECT_TRUE(host_.store.calls.empty());
}

TEST_F(AgentBookmarksTest, AWriteTheStoreRefusedFails) {
  Seed();
  host_.store.succeed = false;
  ExpectFails(Run("add", R"({"url":"http://x.test/"})"), kInvalid,
              "write_failed");
  ExpectFails(Run("addFolder", R"({"title":"T"})"), kInvalid, "write_failed");
  ExpectFails(Run("update", R"({"guid":"B3","title":"T"})"), kInvalid,
              "write_failed");
  ExpectFails(Run("move", R"({"guid":"B3","parentGuid":"F2"})"), kInvalid,
              "write_failed");
  ExpectFails(Run("remove", R"({"guid":"B3"})"), kInvalid, "write_failed");
  EXPECT_EQ(0, host_.refreshes);
}

// MM:1442-1469: the title trimmed and not empty.
TEST_F(AgentBookmarksTest, AddFolderMakesAFolder) {
  Seed();
  const AgentVerbResult result =
      Run("addFolder", R"({"title":"  Reading \n","parentGuid":"F2"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_EQ("folder s2 [F2] Reading", LastCall());
  EXPECT_EQ(R"({"guid":"F1"})", result.fields_json);
  EXPECT_EQ(1, host_.refreshes);
  for (const char* payload :
       {"{}", R"({"title":"  "})", R"({"title":1})", "nope"}) {
    SCOPED_TRACE(payload);
    ExpectFails(Run("addFolder", payload), kInvalid);
  }
}

// MM:1473-1496: by guid in any of the user's Spaces (no Space check); the
// answer names the row's Space.
TEST_F(AgentBookmarksTest, UpdateChangesTheRowByGuid) {
  Seed();
  AgentVerbResult result = Run("update", R"({"guid":"B1","title":"Renamed"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_EQ(R"({"spaceId":"default-space"})", result.fields_json);
  EXPECT_EQ("rename B1 Renamed", LastCall());
  EXPECT_EQ(1, host_.refreshes);

  result = Run("update", R"({"guid":"B3","url":"b.test/x"})");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(R"({"spaceId":"s2"})", result.fields_json);
  EXPECT_EQ("update B3  | https://b.test/x", LastCall());

  ASSERT_TRUE(
      Run("update", R"({"guid":"B3","url":"http://b.test/y","title":"Y"})").ok);
  EXPECT_EQ("update B3 Y | http://b.test/y", LastCall());

  // A folder takes a title.
  ASSERT_TRUE(Run("update", R"({"guid":"F2","title":"Job"})").ok);
  EXPECT_EQ("rename F2 Job", LastCall());
  EXPECT_EQ(4, host_.refreshes);
}

TEST_F(AgentBookmarksTest, UpdateRefusesWhatMacRefuses) {
  Seed();
  ExpectFails(Run("update", R"({"title":"T"})"), kInvalid);
  ExpectFails(Run("update", R"({"guid":3})"), kInvalid);
  // Unknown, or a row of an Incognito Space.
  ExpectFails(Run("update", R"({"guid":"nope","title":"T"})"), kInvalid,
              "unknown_bookmark");
  ExpectFails(Run("update", R"({"guid":"B9","title":"T"})"), kInvalid,
              "unknown_bookmark");
  ExpectFails(Run("update", R"({"guid":"F2","url":"http://x.test/"})"),
              kInvalid, "not_a_bookmark");
  ExpectFails(Run("update", R"({"guid":"B3","url":" "})"), kInvalid,
              "invalid_url");
  EXPECT_TRUE(host_.store.calls.empty());
}

// MM:1500-1526: by guid; without parentGuid to the top level of the row's
// own Space; at the end (`index` ignored).
TEST_F(AgentBookmarksTest, MoveTakesTheRowToTheEndOfAFolder) {
  Seed();
  AgentVerbResult result = Run("move", R"({"guid":"B1","index":0})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_EQ(R"({"spaceId":"default-space"})", result.fields_json);
  EXPECT_EQ("move B1 []", LastCall());
  EXPECT_EQ(1, host_.refreshes);

  result = Run("move", R"({"guid":"B3","parentGuid":"F3","index":0})");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(R"({"spaceId":"s2"})", result.fields_json);
  EXPECT_EQ("move B3 [F3]", LastCall());
}

TEST_F(AgentBookmarksTest, MoveRefusesWhatCannotMove) {
  Seed();
  ExpectFails(Run("move", "{}"), kInvalid);
  // The hidden root is in no tree (MM:1509), nor is a row of an Incognito
  // Space.
  ExpectFails(Run("move", R"({"guid":"root-of-s2"})"), kInvalid,
              "unknown_bookmark");
  ExpectFails(Run("move", R"({"guid":"B9"})"), kInvalid, "unknown_bookmark");
  // Into itself (MM:1514), into its own subtree, into a
  // page, a folder of another Space or none.
  for (const char* parent : {"F2", "F3", "B3", "F1", "nope"}) {
    SCOPED_TRACE(parent);
    ExpectFails(Run("move", R"({"guid":"F2","parentGuid":")" +
                                std::string(parent) + R"("})"),
                kInvalid, "unknown_folder");
  }
  EXPECT_TRUE(host_.store.calls.empty());
}

// MM:1528-1546: a single bookmark of any of the user's Spaces, found by
// guid without a Space, is removed by the store's delete; the answer is the
// row's Space once the store wrote; the bookmark areas follow.
TEST_F(AgentBookmarksTest, RemoveDeletesASingleBookmark) {
  Seed();
  AgentVerbResult result = Run("remove", R"({"guid":"B1"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_EQ("delete B1", LastCall());
  EXPECT_EQ(R"({"spaceId":"default-space"})", result.fields_json);
  EXPECT_EQ(1, host_.refreshes);
  EXPECT_EQ(2u, host_.store.Tree("default-space").size());

  result = Run("remove", R"({"guid":"B3"})");
  ASSERT_TRUE(result.ok) << AgentErrorCodeName(result.code) << result.reason;
  EXPECT_EQ(R"({"spaceId":"s2"})", result.fields_json);
  EXPECT_EQ(2, host_.refreshes);
}

// Windows phi_verb_registry.cc:1692-1697,
// phi_control_dispatcher.cc:1030-1037): a folder, empty or not, is refused
// with test_rig_only and nothing is removed. Mac deletes it (MM:1543).
TEST_F(AgentBookmarksTest, RemoveRefusesAFolder) {
  Seed();
  host_.store.Tree("s2").push_back(Folder("F4", "", "Empty"));
  for (const char* guid : {"F1", "F2", "F3", "F4"}) {
    SCOPED_TRACE(guid);
    ExpectFails(Run("remove", R"({"guid":")" + std::string(guid) + R"("})"),
                AgentErrorCode::kTestRigOnly);
  }
  EXPECT_TRUE(host_.store.calls.empty());
  EXPECT_EQ(0, host_.refreshes);
  EXPECT_EQ(3u, host_.store.Tree("default-space").size());
  EXPECT_EQ(4u, host_.store.Tree("s2").size());
}

// MM:1531-1532 a guid that is no string; MM:1537-1542 a row that is not
// found, a root (in no tree), and (as for update)
// a row of an Incognito Space or of an agent Space.
TEST_F(AgentBookmarksTest, RemoveRefusesWhatMacRefuses) {
  Seed();
  host_.store.Tree("agentspace-1") = {
      Page("B8", "", "Agent", "http://d.test/")};
  for (const char* payload : {"not json", "[]", "{}", R"({"guid":7})"}) {
    SCOPED_TRACE(payload);
    ExpectFails(Run("remove", payload), kInvalid);
  }
  for (const char* guid : {"", "nope", "B9", "B8"}) {
    SCOPED_TRACE(guid);
    ExpectFails(Run("remove", R"({"guid":")" + std::string(guid) + R"("})"),
                kInvalid, "unknown_bookmark");
  }
  EXPECT_TRUE(host_.store.calls.empty());
  EXPECT_EQ(0, host_.refreshes);
}

// The six bookmark verbs are registered with the
// capability of the other user-space write verbs.
TEST(AgentBookmarkVerbsTest, RemoveIsRegistered) {
  for (const char* verb :
       {"list", "add", "addFolder", "update", "move", "remove"}) {
    const std::string type = std::string("agentSpace.bookmarks.") + verb;
    const AgentVerbSpec* spec = FindAgentVerb(type, "{}");
    ASSERT_NE(nullptr, spec) << type;
    EXPECT_EQ(kAgentSpaceCapability, spec->required) << type;
    EXPECT_TRUE(IsAgentBookmarkVerb(type)) << type;
  }
  EXPECT_FALSE(IsAgentBookmarkVerb("agentSpace.bookmarks.removeAll"));
}

}  // namespace
}  // namespace phi_client
