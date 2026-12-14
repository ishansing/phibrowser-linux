// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The test-only seed tool (client/seed_tool/seed_spaces.h):
// its arguments, the old store's path and the data core's path.

#include "client/seed_tool/seed_spaces.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/data_core_host.h"
#include "client/url_rule_store.h"
#include "gtest/gtest.h"
#include "port/store/phi_store_files.h"

namespace phi_client::seed_tool {
namespace {

namespace fs = std::filesystem;

class SeedSpacesTest : public testing::Test {
 protected:
  void SetUp() override {
    // The old store ("0"; unset is the data core).
    ::setenv(kPhiDataCoreSwitch, "0", 1);
    root_ = fs::temp_directory_path() /
            ("phi_seed_spaces_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override {
    ::unsetenv(kPhiDataCoreSwitch);
    fs::remove_all(root_);
  }

  int Run(const std::vector<std::string>& args) {
    out_.clear();
    err_.clear();
    return RunSeedSpaces(args, &out_, &err_);
  }
  std::string Dir() const { return root_.string(); }

  fs::path root_;
  std::string out_;
  std::string err_;
};

// --- arguments (both paths) ---

TEST_F(SeedSpacesTest, NoArgumentPrintsTheUsage) {
  EXPECT_EQ(kBadArgument, Run({}));
  EXPECT_NE(std::string::npos, err_.find("usage: phi_seed_spaces"));
}

TEST_F(SeedSpacesTest, ASpaceWithoutASecondColonIsABadArgument) {
  EXPECT_EQ(kBadArgument, Run({Dir(), "s2:Beta"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: bad argument s2:Beta"));
}

TEST_F(SeedSpacesTest, APinWithThreeFieldsIsABadArgument) {
  EXPECT_EQ(kBadArgument, Run({Dir(), "--pin=Default|default-space|u"}));
}

// --- the old store (switch off): what the tool wrote before the data core ---

TEST_F(SeedSpacesTest, TheOldStoreGetsTheSpacesUnderTheirIdsInOrder) {
  ASSERT_EQ(kOk, Run({Dir(), "s2:Beta:Default", "s3:Gamma:Profile 1:x"}));
  EXPECT_EQ(
      "phi_seed_spaces: space s2 -> s2\n"
      "phi_seed_spaces: space s3 -> s3\n"
      "phi_seed_spaces: 3 spaces, 0 rules\n",
      out_);
  std::unique_ptr<SpaceSource> source = OpenCoreSpaceSource(Dir());
  const std::vector<SpaceInfo> spaces = source->LoadSpaces();
  ASSERT_EQ(3u, spaces.size());
  EXPECT_EQ("default-space", spaces[0].id);
  EXPECT_EQ("s2", spaces[1].id);
  EXPECT_EQ("Beta", spaces[1].name);
  EXPECT_EQ("Default", spaces[1].profile_id);
  EXPECT_EQ("#FF8800", spaces[1].color);
  EXPECT_EQ("phi:phi-icon-view-grid-add", spaces[1].icon);
  EXPECT_EQ("s3", spaces[2].id);
  EXPECT_EQ("Gamma", spaces[2].name);
  // The profile is everything after the second colon.
  EXPECT_EQ("Profile 1:x", spaces[2].profile_id);
}

TEST_F(SeedSpacesTest, TheOldStoreRefusesAnAliasGivenTwice) {
  EXPECT_EQ(kWriteFailed, Run({Dir(), "s2:Beta:Default", "s2:Again:Default"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: cannot create s2:Again:Default"));
}

TEST_F(SeedSpacesTest, TheOldStoreTakesARuleForASeededSpace) {
  ASSERT_EQ(kOk, Run({Dir(), "s2:Beta:Default", "--rule=s2|127.0.0.1||0"}));
  EXPECT_NE(std::string::npos, out_.find("2 spaces, 1 rules"));
}

// --- the data core (switch on) ---

// The "space ALIAS -> ID" lines of |out|, in order.
std::vector<std::pair<std::string, std::string>> SpaceLines(
    const std::string& out) {
  std::vector<std::pair<std::string, std::string>> lines;
  std::istringstream stream(out);
  const std::string head = "phi_seed_spaces: space ";
  for (std::string line; std::getline(stream, line);) {
    const size_t arrow = line.find(" -> ");
    if (line.rfind(head, 0) == 0 && arrow != std::string::npos) {
      lines.emplace_back(line.substr(head.size(), arrow - head.size()),
                         line.substr(arrow + 4));
    }
  }
  return lines;
}

// The titles of |records|, in order.
std::vector<std::string> Titles(const std::vector<PinRecord>& records) {
  std::vector<std::string> titles;
  titles.reserve(records.size());
  for (const PinRecord& record : records) {
    titles.push_back(record.title);
  }
  return titles;
}

class SeedSpacesDataCoreTest : public SeedSpacesTest {
 protected:
  void SetUp() override {
    SeedSpacesTest::SetUp();
    ::setenv(kPhiDataCoreSwitch, "1", 1);
  }
  void TearDown() override {
    WaitForDataCoreMountsClosed();
    SeedSpacesTest::TearDown();
  }

  // The account's Spaces as the browser's next start opens them, with a
  // framework that lists |profiles_json|; the mount is closed again.
  std::vector<SpaceInfo> Reopen(
      const std::string& profiles_json = R"([{"id":"Default"}])") {
    DataCoreHost host;
    host.list_profiles_json = [profiles_json] { return profiles_json; };
    std::vector<SpaceInfo> spaces;
    {
      std::unique_ptr<SpaceSource> source =
          OpenCoreSpaceSource(Dir(), std::string(), &host);
      EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
      spaces = source->LoadSpaces();
    }
    WaitForDataCoreMountsClosed();
    return spaces;
  }
  // The account's rules as the browser's next start reads them.
  std::vector<UrlRule> ReopenRules() {
    DataCoreHost host;
    host.list_profiles_json = [] {
      return std::string(R"([{"id":"Default"}])");
    };
    std::vector<UrlRule> rules;
    {
      std::unique_ptr<SpaceSource> source =
          OpenCoreSpaceSource(Dir(), std::string(), &host);
      EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
      rules = source->UrlRules()->Rules();
    }
    WaitForDataCoreMountsClosed();
    return rules;
  }
  struct ReopenedPins {
    PinnedTabScope scope = PinnedTabScope::kProfile;
    std::vector<PinRecord> records;
  };
  // The scope and the pins of (|profile|, |space|) as the browser's next
  // start reads them, with a framework that lists |profiles_json|.
  ReopenedPins ReopenPins(
      const std::string& profile,
      const std::string& space,
      const std::string& profiles_json = R"([{"id":"Default"}])") {
    DataCoreHost host;
    host.list_profiles_json = [profiles_json] { return profiles_json; };
    ReopenedPins pins;
    {
      std::unique_ptr<SpaceSource> source =
          OpenCoreSpaceSource(Dir(), std::string(), &host);
      EXPECT_EQ(StoreOpenFailure::kNone, source->OpenFailure());
      pins.scope = source->Pins()->Scope();
      pins.records = source->Pins()->Pins(profile, space);
    }
    WaitForDataCoreMountsClosed();
    return pins;
  }
  fs::path DataCoreDir() const {
    return root_ / "Phi" / "users" /
           port::AccountDirName(port::kGuestAccountId) / "dataCore";
  }
};

TEST_F(SeedSpacesDataCoreTest, TheSpacesGetTheCoresIdsInArgumentOrder) {
  ASSERT_EQ(kOk, Run({Dir(), "s2:Beta:Default", "s3:Gamma:Default"})) << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(2u, lines.size()) << out_;
  EXPECT_EQ("s2", lines[0].first);
  EXPECT_EQ("s3", lines[1].first);
  EXPECT_NE("s2", lines[0].second);
  EXPECT_NE("s3", lines[1].second);
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: 3 spaces, 0 rules"));

  const std::vector<SpaceInfo> spaces = Reopen();
  ASSERT_EQ(3u, spaces.size());
  EXPECT_EQ("default-space", spaces[0].id);
  EXPECT_EQ(lines[0].second, spaces[1].id);
  EXPECT_EQ("Beta", spaces[1].name);
  EXPECT_EQ("Default", spaces[1].profile_id);
  EXPECT_EQ("#FF8800", spaces[1].color);
  EXPECT_EQ("phi:phi-icon-view-grid-add", spaces[1].icon);
  EXPECT_EQ(lines[1].second, spaces[2].id);
  EXPECT_EQ("Gamma", spaces[2].name);
}

TEST_F(SeedSpacesDataCoreTest, ASecondCallAppendsAfterTheFirst) {
  ASSERT_EQ(kOk, Run({Dir(), "a:A:Default"})) << err_;
  const auto first = SpaceLines(out_);
  ASSERT_EQ(kOk, Run({Dir(), "b:B:Default"})) << err_;
  const auto second = SpaceLines(out_);
  ASSERT_EQ(1u, first.size());
  ASSERT_EQ(1u, second.size());
  EXPECT_NE(std::string::npos, out_.find("3 spaces, 0 rules"));

  const std::vector<SpaceInfo> spaces = Reopen();
  ASSERT_EQ(3u, spaces.size());
  EXPECT_EQ("default-space", spaces[0].id);
  EXPECT_EQ(first[0].second, spaces[1].id);
  EXPECT_EQ(second[0].second, spaces[2].id);
}

// The tool lists every profile its Spaces name, so a Space of a
// profile the framework does not have is made; a start whose framework does
// not list it keeps the Space (the core marks the profile absent and
// deletes nothing), which space-mismatch relies on.
TEST_F(SeedSpacesDataCoreTest, ASpaceOfAnUnknownProfileIsMadeAndKept) {
  ASSERT_EQ(kOk, Run({Dir(), "w:Work:Default", "x:Lost:NoSuchProfile"}))
      << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(2u, lines.size());
  const std::vector<SpaceInfo> spaces = Reopen();
  ASSERT_EQ(3u, spaces.size());
  EXPECT_EQ(lines[1].second, spaces[2].id);
  EXPECT_EQ("NoSuchProfile", spaces[2].profile_id);
}

// --pin and --scope go through the core
// after every Space and rule of the call, in argument order (the old path's
// order, seed_spaces.cc RunOnOldStore); a pin's SPACE through the aliases.
TEST_F(SeedSpacesDataCoreTest, APinNamesTheCoresIdOfItsSpace) {
  ASSERT_EQ(kOk, Run({Dir(), "--scope=space",
                      "--pin=Default|s2|http://127.0.0.1:9/p1|P1",
                      "s2:Beta:Default"}))
      << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(1u, lines.size());
  const ReopenedPins pins = ReopenPins("Default", lines[0].second);
  EXPECT_EQ(PinnedTabScope::kSpace, pins.scope);
  ASSERT_EQ(1u, pins.records.size());
  EXPECT_EQ("P1", pins.records[0].title);
  EXPECT_EQ("http://127.0.0.1:9/p1", pins.records[0].url);
  EXPECT_TRUE(ReopenPins("Default", "default-space").records.empty());
}

// A pin made before a --scope is migrated by it: Profile -> Space copies
// the profile's set into each of its Spaces (core_space_source_unittest
// ProfileToSpaceCopiesTheProfilesSetIntoEachSpace).
TEST_F(SeedSpacesDataCoreTest, PinsAndScopesAreWrittenInArgumentOrder) {
  ASSERT_EQ(kOk,
            Run({Dir(), "s2:Beta:Default",
                 "--pin=Default|s2|http://127.0.0.1:9/p1|P1", "--scope=space",
                 "--pin=Default|s2|http://127.0.0.1:9/p2|P2"}))
      << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(1u, lines.size());
  const ReopenedPins beta = ReopenPins("Default", lines[0].second);
  EXPECT_EQ(PinnedTabScope::kSpace, beta.scope);
  EXPECT_EQ((std::vector<std::string>{"P1", "P2"}), Titles(beta.records));
  EXPECT_EQ((std::vector<std::string>{"P1"}),
            Titles(ReopenPins("Default", "default-space").records));
}

// Setting the scope the store has is no error (the old path's rule).
TEST_F(SeedSpacesDataCoreTest, TheScopeTheStoreHasIsNoError) {
  ASSERT_EQ(kOk, Run({Dir(), "--scope=profile"})) << err_;
  EXPECT_EQ(PinnedTabScope::kProfile, ReopenPins("Default", "").scope);
}

// Every --pin profile joins the list the tool gives the core,
// so a profile no Space uses gets its pins.
TEST_F(SeedSpacesDataCoreTest, APinOfAProfileNoSpaceUsesIsMade) {
  ASSERT_EQ(kOk, Run({Dir(), "--scope=profile",
                      "--pin=Profile 1||http://127.0.0.1:9/q1|Q1",
                      "--pin=Profile 1||http://127.0.0.1:9/q2|Q2"}))
      << err_;
  EXPECT_EQ((std::vector<std::string>{"Q1", "Q2"}),
            Titles(ReopenPins("Profile 1", "",
                              R"([{"id":"Default"},{"id":"Profile 1"}])")
                       .records));
  EXPECT_TRUE(ReopenPins("Default", "").records.empty());
}

TEST_F(SeedSpacesDataCoreTest, APinTheCoreRefusesIsAWriteFailure) {
  EXPECT_EQ(kWriteFailed, Run({Dir(), "--pin=Default|default-space||T"}));
  EXPECT_NE(
      std::string::npos,
      err_.find("phi_seed_spaces: cannot pin --pin=Default|default-space||T"))
      << err_;
  EXPECT_TRUE(ReopenPins("Default", "").records.empty());
}

// --list-pins=PROFILE reads, through the SpaceSource, the scope
// and the titles of the pins a Space-less window of PROFILE shows, after
// every write of the call; it writes nothing itself.
TEST_F(SeedSpacesDataCoreTest, ListPinsPrintsTheScopeAndTheTitles) {
  ASSERT_EQ(kOk, Run({Dir(), "--pin=Profile 1||http://127.0.0.1:9/q1|Q1",
                      "--pin=Default||http://127.0.0.1:9/p1|P1"}))
      << err_;
  ASSERT_EQ(kOk, Run({Dir(), "--list-pins=Profile 1"})) << err_;
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: scope profile\n"))
      << out_;
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: pin Q1\n")) << out_;
  EXPECT_EQ(std::string::npos, out_.find("P1")) << out_;
  ASSERT_EQ(kOk, Run({Dir(), "--scope=app", "--list-pins=Default"})) << err_;
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: scope app\n"))
      << out_;
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: pin P1\n")) << out_;
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: pin Q1\n")) << out_;
}

// The old path keeps its store read in the scenario (sqlite): the option is
// the data core's only.
TEST_F(SeedSpacesTest, ListPinsIsABadArgumentOnTheOldStore) {
  EXPECT_EQ(kBadArgument, Run({Dir(), "--list-pins=Default"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: --list-pins is read through the data "
                      "core only"))
      << err_;
}

// --rule goes through the core after every Space of the
// call, its SPACE through the aliases; one write per rule, as
// the old path writes them; the summary counts the rules.
TEST_F(SeedSpacesDataCoreTest, ARuleNamesTheCoresIdOfItsSpace) {
  ASSERT_EQ(kOk, Run({Dir(), "--rule=s3|Localhost|/p|1", "s3:Gamma:Default",
                      "--rule=s3|second.localhost||0"}))
      << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(1u, lines.size());
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: 2 spaces, 2 rules"))
      << out_;
  const std::vector<UrlRule> rules = ReopenRules();
  ASSERT_EQ(2u, rules.size());
  EXPECT_EQ((UrlRule{rules[0].id, "", lines[0].second, "localhost",
                     std::optional<std::string>("/p"), true, 0}),
            rules[0]);
  EXPECT_EQ(lines[0].second, rules[1].space_id);
  EXPECT_EQ("second.localhost", rules[1].host);
  EXPECT_EQ(std::nullopt, rules[1].path_prefix);
  EXPECT_FALSE(rules[1].ask);
}

// SpaceAliases passes the names of the default Space and the generic
// Incognito through.
TEST_F(SeedSpacesDataCoreTest, TheDefaultSpaceAndIncognitoPassThrough) {
  ASSERT_EQ(kOk, Run({Dir(), "--rule=default-space|a.localhost||0",
                      "--rule=space.incognito|b.localhost||0"}))
      << err_;
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: 1 spaces, 2 rules"))
      << out_;
  const std::vector<UrlRule> rules = ReopenRules();
  ASSERT_EQ(2u, rules.size());
  EXPECT_EQ("default-space", rules[0].space_id);
  EXPECT_EQ("space.incognito", rules[1].space_id);
}

// A SPACE that is neither an alias of the call nor a Space of the core is
// refused by the core (UNAVAILABLE_OWNER): a write failure.
TEST_F(SeedSpacesDataCoreTest, ARuleForAnUnknownSpaceIsAWriteFailure) {
  EXPECT_EQ(kWriteFailed,
            Run({Dir(), "s2:Beta:Default", "--rule=nope|a.localhost||0"}));
  EXPECT_NE(
      std::string::npos,
      err_.find("phi_seed_spaces: cannot write --rule=nope|a.localhost||0"))
      << err_;
  EXPECT_TRUE(ReopenRules().empty());
}

TEST_F(SeedSpacesDataCoreTest, AnAliasGivenTwiceIsABadArgument) {
  EXPECT_EQ(kBadArgument, Run({Dir(), "s2:Beta:Default", "s2:Again:Default"}));
  EXPECT_NE(std::string::npos, err_.find("s2"));
  EXPECT_FALSE(fs::exists(root_ / "Phi"));
}

TEST_F(SeedSpacesDataCoreTest, ABadArgumentIsRefusedBeforeTheOpen) {
  EXPECT_EQ(kBadArgument, Run({Dir(), "s2:Beta:Default", "s3"}));
  EXPECT_FALSE(fs::exists(root_ / "Phi"));
}

// A profile name the list cannot carry (the JSON writer would put U+FFFD in
// its place, listing another profile): refused before the open.
TEST_F(SeedSpacesDataCoreTest, AProfileNameThatIsNotUtf8IsABadArgument) {
  for (const std::string& arg :
       {std::string("--profile=P\xff"), std::string("s2:Beta:P\xff")}) {
    EXPECT_EQ(kBadArgument, Run({Dir(), arg})) << err_;
    EXPECT_NE(std::string::npos,
              err_.find("phi_seed_spaces: a profile name is not UTF-8"))
        << err_;
    EXPECT_EQ("", out_);
    EXPECT_FALSE(fs::exists(root_ / "Phi"));
  }
}

TEST_F(SeedSpacesDataCoreTest, AStoreThatCannotOpenIsAWriteFailure) {
  // "Phi" is a file: no account directory can be made under it.
  std::ofstream(root_ / "Phi") << "";
  EXPECT_EQ(kWriteFailed, Run({Dir(), "s2:Beta:Default"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: cannot open the store (data core)"));
  EXPECT_EQ("", out_);
}

// The tool returns only after the account's mount has ended: the core's
// account lock is free for the browser that starts next (another process).
TEST_F(SeedSpacesDataCoreTest, TheAccountLockIsFreeWhenTheToolReturns) {
  ASSERT_EQ(kOk, Run({Dir(), "s2:Beta:Default"})) << err_;
  const fs::path lock = DataCoreDir() / "account.lock";
  ASSERT_TRUE(fs::exists(lock));
  const int fd = ::open(lock.c_str(), O_RDWR | O_CLOEXEC);
  ASSERT_GE(fd, 0);
  EXPECT_EQ(0, ::flock(fd, LOCK_EX | LOCK_NB));
  ::close(fd);
}

// --rebind=SPACE|PROFILE and --delete=SPACE
// change a Space through the core while no browser runs, after every other
// write of the call, in argument order. SPACE is an alias of the call or an id
// (one an earlier call printed). The core changes a Space only while its
// profile is listed (DC plan_rebind, writable_owner): --profile lists the
// Spaces' own profile, as the browser lists the profiles it has.
TEST_F(SeedSpacesDataCoreTest, ARebindMovesASpaceToAnotherProfile) {
  ASSERT_EQ(kOk, Run({Dir(), "s3:Gamma:Busy", "s4:Delta:Busy"})) << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(2u, lines.size());
  ASSERT_EQ(kOk, Run({Dir(), "--profile=Busy",
                      "--rebind=" + lines[0].second + "|Default",
                      "--rebind=" + lines[1].second + "|Default"}))
      << err_;
  const std::vector<SpaceInfo> spaces =
      Reopen(R"([{"id":"Default"},{"id":"Busy"}])");
  ASSERT_EQ(3u, spaces.size());
  EXPECT_EQ(lines[0].second, spaces[1].id);
  EXPECT_EQ("Default", spaces[1].profile_id);
  EXPECT_EQ(lines[1].second, spaces[2].id);
  EXPECT_EQ("Default", spaces[2].profile_id);
}

TEST_F(SeedSpacesDataCoreTest, ADeleteRemovesASpace) {
  ASSERT_EQ(kOk, Run({Dir(), "s3:Gamma:Busy", "s4:Delta:Busy"})) << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(2u, lines.size());
  ASSERT_EQ(kOk, Run({Dir(), "--profile=Busy", "--delete=" + lines[0].second,
                      "--delete=" + lines[1].second}))
      << err_;
  EXPECT_NE(std::string::npos, out_.find("phi_seed_spaces: 1 spaces, 0 rules"))
      << out_;
  const std::vector<SpaceInfo> spaces =
      Reopen(R"([{"id":"Default"},{"id":"Busy"}])");
  ASSERT_EQ(1u, spaces.size());
  EXPECT_EQ("default-space", spaces[0].id);
}

// After every Space of the call: an alias of the same call resolves.
TEST_F(SeedSpacesDataCoreTest, ADeleteNamesASpaceOfTheSameCall) {
  ASSERT_EQ(kOk,
            Run({Dir(), "--delete=s2", "s2:Beta:Default", "s3:Gamma:Default"}))
      << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(2u, lines.size());
  const std::vector<SpaceInfo> spaces = Reopen();
  ASSERT_EQ(2u, spaces.size());
  EXPECT_EQ(lines[1].second, spaces[1].id);
}

// Without --profile the Spaces' profile is not listed: the core refuses
// the rebind (UNAVAILABLE_OWNER).
TEST_F(SeedSpacesDataCoreTest, ARebindOfASpaceOfAnUnlistedProfileIsRefused) {
  ASSERT_EQ(kOk, Run({Dir(), "s3:Gamma:Busy"})) << err_;
  const auto lines = SpaceLines(out_);
  ASSERT_EQ(1u, lines.size());
  EXPECT_EQ(kWriteFailed,
            Run({Dir(), "--rebind=" + lines[0].second + "|Default"}));
  const std::vector<SpaceInfo> spaces =
      Reopen(R"([{"id":"Default"},{"id":"Busy"}])");
  ASSERT_EQ(2u, spaces.size());
  EXPECT_EQ("Busy", spaces[1].profile_id);
}

TEST_F(SeedSpacesDataCoreTest, ADeleteOrRebindTheCoreRefusesIsAWriteFailure) {
  EXPECT_EQ(kWriteFailed, Run({Dir(), "--delete=nope"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: cannot write --delete=nope"))
      << err_;
  EXPECT_EQ(kWriteFailed, Run({Dir(), "--rebind=nope|Default"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: cannot write --rebind=nope|Default"))
      << err_;
}

TEST_F(SeedSpacesTest, ARebindWithoutAProfileIsABadArgument) {
  EXPECT_EQ(kBadArgument, Run({Dir(), "--rebind=s2"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: bad argument --rebind=s2"));
}

// The old path keeps the scenario's SQL edit: the options are
// the data core's only.
TEST_F(SeedSpacesTest, RebindDeleteAndProfileAreBadArgumentsOnTheOldStore) {
  EXPECT_EQ(kBadArgument, Run({Dir(), "--delete=s2"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: --delete is for the data core only"))
      << err_;
  EXPECT_EQ(kBadArgument, Run({Dir(), "--rebind=s2|Default"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: --rebind is for the data core only"))
      << err_;
  EXPECT_EQ(kBadArgument, Run({Dir(), "--profile=Busy"}));
  EXPECT_NE(std::string::npos,
            err_.find("phi_seed_spaces: --profile is for the data core only"))
      << err_;
}

// --- the profile list the core is answered with ---

// The "id" of every entry of |json|, read with the JSON reader; an entry that
// is not a dictionary of that one key fails the test.
std::vector<std::string> ListedIds(const std::optional<std::string>& json) {
  std::vector<std::string> ids;
  const std::optional<base::Value> value =
      base::JSONReader::Read(json.value_or(""), base::JSON_PARSE_RFC);
  if (!value || !value->is_list()) {
    ADD_FAILURE() << "no JSON list: " << json.value_or("(nullopt)");
    return ids;
  }
  for (const base::Value& entry : value->GetList()) {
    const base::DictValue* dict = entry.GetIfDict();
    const std::string* id = dict ? dict->FindString("id") : nullptr;
    if (!id || dict->size() != 1u) {
      ADD_FAILURE() << "not {\"id\": ...}: " << json.value_or("");
      continue;
    }
    ids.push_back(*id);
  }
  return ids;
}

TEST(ProfileListJsonTest, AwkwardNamesComeBackInFirstSeenOrderOnceEach) {
  const std::string quote = "a\"b";
  const std::string backslash = "c\\d";
  const std::string control = "e\x01\nf";
  const std::string non_ascii = "Jos\xc3\xa9";
  EXPECT_EQ((std::vector<std::string>{"Default", quote, backslash, control,
                                      non_ascii}),
            ListedIds(ProfileListJson({quote, backslash, "Default", control,
                                       quote, non_ascii, backslash})));
}

// The unit test's fakes answer with this literal.
TEST(ProfileListJsonTest, TheDefaultProfileAloneIsThePlainList) {
  EXPECT_EQ(R"([{"id":"Default"}])", ProfileListJson({}));
  EXPECT_EQ(R"([{"id":"Default"}])", ProfileListJson({"Default"}));
}

TEST(ProfileListJsonTest, ANameThatIsNotUtf8GivesNoList) {
  EXPECT_EQ(std::nullopt, ProfileListJson({"P\xff"}));
}

// --- the aliases of one call (for --pin / --rule through the core) ---

TEST(SpaceAliasesTest, ASeededAliasResolvesAndOtherNamesPassThrough) {
  SpaceAliases aliases;
  aliases.Add("s2", "0f3c-id");
  EXPECT_EQ("0f3c-id", aliases.Resolve("s2"));
  EXPECT_EQ("default-space", aliases.Resolve("default-space"));
  EXPECT_EQ("gone", aliases.Resolve("gone"));
}

}  // namespace
}  // namespace phi_client::seed_tool
