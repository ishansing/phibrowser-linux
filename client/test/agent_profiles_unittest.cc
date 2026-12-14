// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// agentSpace.profiles.create / rename (phibrowser-mac f616b194
// Sources/States/AgentSpace/AgentSpaceRouter+Management.swift, "MM" below,
// :495-551, and Sources/States/ProfileManager.swift, "PM" below).

#include "client/agent_profiles.h"

#include <string>
#include <utility>
#include <vector>

#include "client/agent_user_space.h"
#include "client/agent_verbs.h"
#include "client/profile_list.h"
#include "client/test/fake_access.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr AgentErrorCode kInvalid = AgentErrorCode::kInvalidPayload;

constexpr char kTwoProfiles[] =
    R"([{"id":"Default","name":"Person 1","loaded":true},)"
    R"({"id":"Profile 1","name":"Work","loaded":false}])";

// The client's side: a list it reads from `json`, creations it holds until
// the test answers them, renames that take unless told not to.
class FakeProfileHost : public AgentProfileHost {
 public:
  const ProfileList& AgentProfileList() override {
    ++reads;
    list.Update(json.c_str());
    return list;
  }
  void CreateAgentProfile(const std::string& name, Created done) override {
    created.push_back(name);
    pending = std::move(done);
  }
  bool RenameAgentProfile(const std::string& profile_id,
                          const std::string& name) override {
    renamed.push_back(profile_id + "=" + name);
    return rename_takes;
  }
  // The framework's answer to the pending creation.
  void Answer(const std::string& id) {
    Created done = std::move(pending);
    pending = nullptr;
    ASSERT_TRUE(done);
    done(id);
  }

  std::string json = kTwoProfiles;
  ProfileList list;
  int reads = 0;
  std::vector<std::string> created;
  Created pending;
  std::vector<std::string> renamed;
  bool rename_takes = true;
};

class AgentProfileVerbsTest : public testing::Test {
 protected:
  AgentProfileVerbsTest() {
    preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, true);
  }
  // Runs `verb` and returns its answers (none yet for a pending create).
  std::vector<AgentVerbResult> Run(const std::string& verb,
                                   const std::string& payload) {
    answers_.clear();
    RunAgentProfileVerb(
        &preferences_, &host_, "agentSpace.profiles." + verb, payload,
        [this](const AgentVerbResult& result) { answers_.push_back(result); });
    return answers_;
  }
  static void ExpectFails(const std::vector<AgentVerbResult>& answers,
                          AgentErrorCode code,
                          const std::string& reason = "") {
    ASSERT_EQ(1u, answers.size());
    EXPECT_FALSE(answers[0].ok);
    EXPECT_EQ(code, answers[0].code) << AgentErrorCodeName(answers[0].code);
    EXPECT_EQ(reason, answers[0].reason);
  }

  FakePreferences preferences_;
  FakeProfileHost host_;
  std::vector<AgentVerbResult> answers_;
};

TEST_F(AgentProfileVerbsTest, OnlyCreateAndRenameAreProfileVerbs) {
  EXPECT_TRUE(IsAgentProfileVerb("agentSpace.profiles.create"));
  EXPECT_TRUE(IsAgentProfileVerb("agentSpace.profiles.rename"));
  EXPECT_FALSE(IsAgentProfileVerb("agentSpace.profiles.delete"));
  EXPECT_FALSE(IsAgentProfileVerb("agentSpace.listProfiles"));
}

// Mac (registerUserSpaceManaged, ExtensionMessageRouter.swift:65-80,
// :439-446): with the switch off both verbs are refused before the payload
// is read, and the client is not asked anything.
TEST_F(AgentProfileVerbsTest, WithTheSwitchOffBothVerbsAreRefusedFirst) {
  preferences_.SetSetting(kAgentUserSpaceOperationsEnabled, false);
  for (const char* payload :
       {R"({"displayName":"Home"})", "not json", R"({"agentOnly":true})"}) {
    ExpectFails(Run("create", payload),
                AgentErrorCode::kUserSpaceOperationsDisabled);
    ExpectFails(Run("rename", payload),
                AgentErrorCode::kUserSpaceOperationsDisabled);
  }
  EXPECT_EQ(0, host_.reads);
  EXPECT_TRUE(host_.created.empty());
  EXPECT_TRUE(host_.renamed.empty());
}

TEST_F(AgentProfileVerbsTest, WithoutPreferencesBothVerbsAreRefused) {
  std::vector<AgentVerbResult> answers;
  RunAgentProfileVerb(
      nullptr, &host_, "agentSpace.profiles.create",
      R"({"displayName":"Home"})",
      [&answers](const AgentVerbResult& result) { answers.push_back(result); });
  ExpectFails(answers, AgentErrorCode::kUserSpaceOperationsDisabled);
  EXPECT_TRUE(host_.created.empty());
}

// MM:497-505: displayName must be a string that is not blank once trimmed.
TEST_F(AgentProfileVerbsTest, CreateNeedsADisplayName) {
  for (const char* payload :
       {"not json", "[]", R"({})", R"({"displayName":3})",
        R"({"displayName":""})", R"({"displayName":" \n\t "})"}) {
    ExpectFails(Run("create", payload), kInvalid);
  }
  EXPECT_TRUE(host_.created.empty());
}

// PM:202-218, :255-263: a name another profile has, the case ignored, makes
// nothing: invalid_or_duplicate_name (MM:513-518).
TEST_F(AgentProfileVerbsTest, CreateRefusesADuplicateName) {
  for (const char* payload :
       {R"({"displayName":"Work"})", R"({"displayName":" person 1 "})"}) {
    ExpectFails(Run("create", payload), kInvalid, "invalid_or_duplicate_name");
  }
  EXPECT_TRUE(host_.created.empty());
}

// The list is read at the request, not kept (PM:255).
TEST_F(AgentProfileVerbsTest, CreateChecksTheListAsItIsNow) {
  host_.json = R"([{"id":"Default","name":"Person 1","loaded":true},)"
               R"({"id":"Profile 2","name":"Home","loaded":false}])";
  ExpectFails(Run("create", R"({"displayName":"home"})"), kInvalid,
              "invalid_or_duplicate_name");
}

// Linux makes ordinary profiles only.
TEST_F(AgentProfileVerbsTest, CreateRefusesAnAgentOnlyProfile) {
  ExpectFails(Run("create", R"({"displayName":"Home","agentOnly":true})"),
              kInvalid, "agent_only_not_supported");
  EXPECT_TRUE(host_.created.empty());
  // The name is checked first, as Mac reads it first (MM:497-506).
  ExpectFails(Run("create", R"({"agentOnly":true})"), kInvalid);
}

// MM:507-512, PM:268-287: the answer comes once the profile exists, with
// its id; agentOnly false or absent makes an ordinary profile.
TEST_F(AgentProfileVerbsTest, CreateAnswersOnceTheProfileExists) {
  EXPECT_TRUE(Run("create", R"({"displayName":"  Home \n"})").empty());
  EXPECT_EQ(std::vector<std::string>{"Home"}, host_.created);
  host_.Answer("Profile 2");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_TRUE(answers_[0].ok);
  EXPECT_EQ(R"({"agentOnly":false,"profileId":"Profile 2"})",
            answers_[0].fields_json);

  EXPECT_TRUE(
      Run("create", R"({"displayName":"Play","agentOnly":false})").empty());
  host_.Answer("Profile 3");
  ASSERT_EQ(1u, answers_.size());
  EXPECT_TRUE(answers_[0].ok);
  EXPECT_EQ(R"({"agentOnly":false,"profileId":"Profile 3"})",
            answers_[0].fields_json);
}

// MM:513-518: no profile made answers invalid_or_duplicate_name.
TEST_F(AgentProfileVerbsTest, AFailedCreationSaysSo) {
  EXPECT_TRUE(Run("create", R"({"displayName":"Home"})").empty());
  host_.Answer("");
  ExpectFails(answers_, kInvalid, "invalid_or_duplicate_name");
}

// MM:525-534: profileId a string, displayName a string not blank.
TEST_F(AgentProfileVerbsTest, RenameNeedsAnIdAndAName) {
  for (const char* payload :
       {"not json", R"({"displayName":"Home"})", R"({"profileId":"Default"})",
        R"({"profileId":1,"displayName":"H"})",
        R"({"profileId":"Default","displayName":"  "})"}) {
    ExpectFails(Run("rename", payload), kInvalid);
  }
  EXPECT_TRUE(host_.renamed.empty());
}

// MM:536-540.
TEST_F(AgentProfileVerbsTest, RenameOfAnUnknownProfileIsRefused) {
  ExpectFails(Run("rename", R"({"profileId":"Profile 9","displayName":"X"})"),
              kInvalid, "unknown_profile");
  EXPECT_TRUE(host_.renamed.empty());
}

// PM:556-564: another profile's name, the case ignored, is refused; the
// profile's own name is no duplicate.
TEST_F(AgentProfileVerbsTest, RenameRefusesAnotherProfilesName) {
  ExpectFails(
      Run("rename", R"({"profileId":"Profile 1","displayName":"PERSON 1"})"),
      kInvalid, "invalid_or_duplicate_name");
  EXPECT_TRUE(host_.renamed.empty());
}

// MM:541-543: any profile, the user's first one too, is
// renamed with the trimmed name; the answer is a plain ok.
TEST_F(AgentProfileVerbsTest, RenameRenamesAnyProfile) {
  std::vector<AgentVerbResult> answers =
      Run("rename", R"({"profileId":"Default","displayName":" Me \n"})");
  ASSERT_EQ(1u, answers.size());
  EXPECT_TRUE(answers[0].ok);
  EXPECT_EQ("{}", answers[0].fields_json);
  EXPECT_EQ(std::vector<std::string>{"Default=Me"}, host_.renamed);

  answers = Run("rename", R"({"profileId":"Profile 1","displayName":"work"})");
  ASSERT_EQ(1u, answers.size());
  EXPECT_TRUE(answers[0].ok);
}

// MM:544-547: a rename that did not take answers invalid_or_duplicate_name.
TEST_F(AgentProfileVerbsTest, ARenameThatDidNotTakeSaysSo) {
  host_.rename_takes = false;
  ExpectFails(
      Run("rename", R"({"profileId":"Profile 1","displayName":"Home"})"),
      kInvalid, "invalid_or_duplicate_name");
}

TEST_F(AgentProfileVerbsTest, WithoutAHostTheVerbsAnswerInternal) {
  for (const char* verb : {"create", "rename"}) {
    std::vector<AgentVerbResult> answers;
    RunAgentProfileVerb(&preferences_, nullptr,
                        std::string("agentSpace.profiles.") + verb,
                        R"({"profileId":"Default","displayName":"Home"})",
                        [&answers](const AgentVerbResult& result) {
                          answers.push_back(result);
                        });
    ExpectFails(answers, AgentErrorCode::kInternal);
  }
}

// profiles.delete is not registered: unknown_verb; create
// and rename are.
TEST_F(AgentProfileVerbsTest, DeleteIsAnUnknownVerb) {
  AgentPrincipal principal;
  principal.capabilities = ~0u;
  const AgentVerbResult result = DispatchAgentVerb(
      "agentSpace.profiles.delete", R"({"profileId":"Profile 1"})", principal);
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(AgentErrorCode::kUnknownVerb, result.code)
      << AgentErrorCodeName(result.code);
  EXPECT_NE(nullptr, FindAgentVerb("agentSpace.profiles.create", "{}"));
  EXPECT_NE(nullptr, FindAgentVerb("agentSpace.profiles.rename", "{}"));
}

}  // namespace
}  // namespace phi_client
