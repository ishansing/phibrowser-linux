// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The record of this machine's physical profiles. The rules are the data
// core author's: the incarnation is the same after
// a restart, differs for a profile deleted and made again under the same
// id, and is unique for each physical profile. The behaviour is Mac's
// (phibrowser-mac integration/phi-data-core 84ad0715,
// Sources/DataCore/DataCoreProfileRecord.swift and DataCoreProfiles.swift),
// cited at each test.

#include "client/store/data_core/profile_record.h"

#include <unistd.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "gtest/gtest.h"

namespace phi_client::data_core {
namespace {

namespace fs = std::filesystem;

// The value of an optional a test has asserted, in a form clang-tidy's
// optional check can follow (it does not read gtest's ASSERT_TRUE).
template <typename T>
T ValueOf(const std::optional<T>& value) {
  return value.value_or(T{});
}

std::string ReadFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

void WriteFile(const fs::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}

class ProfileRecordTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::temp_directory_path() /
            ("phi_profile_record_" + std::to_string(::getpid()) + "_" +
             testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(root_);
    fs::create_directories(root_ / "Phi");
    fs::create_directories(root_ / "Default");
    fs::create_directories(root_ / "Profile 1");
  }
  void TearDown() override { fs::remove_all(root_); }

  fs::path File() const { return root_ / "Phi" / ProfileRecord::kFileName; }

  ProfileRecord::Options Options() {
    ProfileRecord::Options options;
    options.path = File().string();
    options.profiles_dir = root_.string();
    return options;
  }

  // The record files left beside the record (a temporary one is not).
  std::vector<std::string> FilesBeside() const {
    std::vector<std::string> names;
    for (const fs::directory_entry& entry :
         fs::directory_iterator(root_ / "Phi")) {
      names.push_back(entry.path().filename().string());
    }
    return names;
  }

  fs::path root_;
};

// "32 random bytes minted at the first observation"
// (DataCoreProfileRecord.swift:43-44; DataCoreProfiles.swift:239-245: minted
// and written at its first observation).
TEST_F(ProfileRecordTest, FirstSightMintsThirtyTwoBytesAndPersistsThem) {
  ProfileRecord record(Options());
  const std::optional<std::string> incarnation =
      record.Incarnation("Profile 1");
  ASSERT_TRUE(incarnation.has_value());
  EXPECT_EQ(32u, ValueOf(incarnation).size());
  EXPECT_TRUE(fs::exists(File()));
  // Asked again, the same value, and nothing new is minted.
  EXPECT_EQ(incarnation, record.Incarnation("Profile 1"));
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      record.Read();
  ASSERT_TRUE(profiles.has_value());
  ASSERT_EQ(1u, ValueOf(profiles).size());
  EXPECT_EQ("Profile 1", ValueOf(profiles)[0].basename);
  EXPECT_FALSE(ValueOf(profiles)[0].gone);
}

// Rule 1: the same after a restart (a new record reads the file).
TEST_F(ProfileRecordTest, TheSameDirectoryAfterAReloadKeepsItsValue) {
  std::optional<std::string> first;
  {
    ProfileRecord record(Options());
    first = record.Incarnation("Profile 1");
  }
  ASSERT_TRUE(first.has_value());
  ProfileRecord again(Options());
  EXPECT_EQ(first, again.Incarnation("Profile 1"));
}

// Rule 3: unique for each physical profile.
TEST_F(ProfileRecordTest, TwoDirectoriesHaveDifferentValues) {
  ProfileRecord record(Options());
  const std::optional<std::string> one = record.Incarnation("Default");
  const std::optional<std::string> two = record.Incarnation("Profile 1");
  ASSERT_TRUE(one.has_value());
  ASSERT_TRUE(two.has_value());
  EXPECT_NE(one, two);
}

// Rule 2: a profile deleted and made again under the
// same basename has a directory of another identity, so a new incarnation,
// and the old physical profile is marked gone
// (DataCoreProfileRecord.swift:124-139).
TEST_F(ProfileRecordTest, ADirectoryMadeAgainGetsANewValueAndTheOldIsGone) {
  std::optional<std::string> first;
  {
    ProfileRecord record(Options());
    first = record.Incarnation("Profile 1");
  }
  ASSERT_TRUE(first.has_value());
  fs::remove_all(root_ / "Profile 1");
  fs::create_directories(root_ / "Profile 1");
  ProfileRecord record(Options());
  const std::optional<std::string> second = record.Incarnation("Profile 1");
  ASSERT_TRUE(second.has_value());
  EXPECT_NE(first, second);
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      record.Read();
  ASSERT_TRUE(profiles.has_value());
  ASSERT_EQ(2u, ValueOf(profiles).size());
  EXPECT_EQ(first, ValueOf(profiles)[0].incarnation);
  EXPECT_TRUE(ValueOf(profiles)[0].gone);
  EXPECT_EQ(second, ValueOf(profiles)[1].incarnation);
  EXPECT_FALSE(ValueOf(profiles)[1].gone);
  EXPECT_EQ(second, record.Latest("Profile 1"));
}

// The same through the identity alone (an inode can be handed out again,
// so the birth time or the marker must differ): another identity under the
// same basename is another physical profile.
TEST_F(ProfileRecordTest, AnotherIdentityUnderTheSameBasenameIsANewProfile) {
  DirectoryIdentity identity{7, 1, 100, ""};
  ProfileRecord::Options options = Options();
  options.identity = [&identity](const std::string&) { return identity; };
  ProfileRecord record(options);
  const std::optional<std::string> first = record.Incarnation("Profile 1");
  identity.birth_ns = 200;  // Same inode, another birth.
  const std::optional<std::string> second = record.Incarnation("Profile 1");
  ASSERT_TRUE(first.has_value());
  ASSERT_TRUE(second.has_value());
  EXPECT_NE(first, second);
}

TEST_F(ProfileRecordTest, MarkGoneMarksTheCurrentProfileOnly) {
  ProfileRecord record(Options());
  const std::optional<std::string> first = record.Incarnation("Profile 1");
  EXPECT_TRUE(record.MarkGone("Profile 1"));
  EXPECT_FALSE(record.MarkGone("Profile 1"));  // Nothing left to mark.
  // The latest stays known after it is gone (:39 "kept after it is gone").
  EXPECT_EQ(first, record.Latest("Profile 1"));
  // The same directory listed again after it was marked gone is minted
  // again (resolve looks at profiles that are not gone, :130).
  const std::optional<std::string> again = record.Incarnation("Profile 1");
  ASSERT_TRUE(again.has_value());
  EXPECT_NE(first, again);
  ProfileRecord reloaded(Options());
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      reloaded.Read();
  ASSERT_TRUE(profiles.has_value());
  ASSERT_EQ(2u, ValueOf(profiles).size());
  EXPECT_TRUE(ValueOf(profiles)[0].gone);
}

TEST_F(ProfileRecordTest, ABasenameWithoutADirectoryCannotTell) {
  ProfileRecord record(Options());
  EXPECT_EQ(std::nullopt, record.Incarnation("Profile 9"));
  EXPECT_EQ(std::nullopt, record.Latest("Profile 9"));
  // Nothing was written for it.
  EXPECT_FALSE(fs::exists(File()));
}

// A basename is a name inside the profiles' directory, never a path.
TEST_F(ProfileRecordTest, ABasenameThatIsAPathIsRefused) {
  ProfileRecord record(Options());
  for (const char* name : {"", ".", "..", "../Profile 1", "Phi/x", "a/b"}) {
    EXPECT_EQ(std::nullopt, record.Incarnation(name)) << name;
  }
}

TEST_F(ProfileRecordTest, AFailedRandomSourceCannotTell) {
  ProfileRecord::Options options = Options();
  options.random = [](size_t) -> std::optional<std::string> {
    return std::nullopt;
  };
  ProfileRecord record(options);
  EXPECT_EQ(std::nullopt, record.Incarnation("Profile 1"));
  EXPECT_FALSE(fs::exists(File()));
}

// A missing file is an empty record (DataCoreProfileRecord.swift:215-219).
TEST_F(ProfileRecordTest, AMissingFileIsAnEmptyRecord) {
  ProfileRecord record(Options());
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      record.Read();
  ASSERT_TRUE(profiles.has_value());
  EXPECT_TRUE(ValueOf(profiles).empty());
}

// A file that exists and cannot be read or parsed, or has another format,
// "is never replaced silently": it stays as it is and every use answers
// that it cannot tell (DataCoreProfileRecord.swift:160-164, 212-233).
TEST_F(ProfileRecordTest, AnUnreadableFileIsLeftAsItIsAndCannotTell) {
  for (const std::string& text :
       {std::string(), std::string("not json"), std::string("[]"),
        std::string(R"({"version":2,"profiles":[]})"),
        std::string(R"({"version":1,"profiles":[{"basename":"x"}]})"),
        std::string(R"({"version":1,"profiles":[{"basename":"Profile 1",)"
                    R"("inode":"1","generation":"0","birth_ns":"2",)"
                    R"("marker":"",)"
                    R"("incarnation":"00","gone":false}]})")}) {
    WriteFile(File(), text);
    ProfileRecord record(Options());
    EXPECT_EQ(std::nullopt, record.Read()) << text;
    EXPECT_EQ(std::nullopt, record.Incarnation("Profile 1")) << text;
    EXPECT_EQ(std::nullopt, record.Latest("Profile 1")) << text;
    EXPECT_FALSE(record.MarkGone("Profile 1")) << text;
    EXPECT_EQ(text, ReadFile(File())) << text;
  }
}

// "A change could not be written. The record in memory is unchanged"
// (DataCoreProfileRecord.swift:165-166, 199-210, 235-275): a write that
// fails before its rename leaves the old file whole and no temporary file.
TEST_F(ProfileRecordTest, AFailedWriteLeavesTheOldFileWhole) {
  std::optional<std::string> first;
  {
    ProfileRecord record(Options());
    first = record.Incarnation("Default");
  }
  ASSERT_TRUE(first.has_value());
  const std::string before = ReadFile(File());
  ProfileRecord::Options options = Options();
  options.before_rename_for_testing = [] { return false; };
  ProfileRecord record(options);
  EXPECT_EQ(std::nullopt, record.Incarnation("Profile 1"));
  EXPECT_EQ(before, ReadFile(File()));
  EXPECT_EQ(std::vector<std::string>{ProfileRecord::kFileName}, FilesBeside());
  // Nothing was taken: the record still holds Default only.
  const std::optional<std::vector<ProfileRecord::Profile>> profiles =
      record.Read();
  ASSERT_TRUE(profiles.has_value());
  ASSERT_EQ(1u, ValueOf(profiles).size());
  EXPECT_EQ(first, record.Incarnation("Default"));
}

// The record is read once (at the first use), not per answer: a change of
// the file behind it is not seen by the same record.
TEST_F(ProfileRecordTest, TheFileIsReadOnce) {
  ProfileRecord record(Options());
  const std::optional<std::string> first = record.Incarnation("Profile 1");
  ASSERT_TRUE(first.has_value());
  WriteFile(File(), "not json");
  EXPECT_EQ(first, record.Incarnation("Profile 1"));
}

// --- The directory's identity ---

TEST_F(ProfileRecordTest, TheIdentityOfADirectoryIsStable) {
  const std::optional<DirectoryIdentity> one =
      ReadDirectoryIdentity((root_ / "Profile 1").string());
  ASSERT_TRUE(one.has_value());
  EXPECT_EQ(one, ReadDirectoryIdentity((root_ / "Profile 1").string()));
  EXPECT_NE(one, ReadDirectoryIdentity((root_ / "Default").string()));
}

TEST_F(ProfileRecordTest, NoIdentityForAFileOrNothing) {
  WriteFile(root_ / "file", "x");
  EXPECT_EQ(std::nullopt, ReadDirectoryIdentity((root_ / "file").string()));
  EXPECT_EQ(std::nullopt, ReadDirectoryIdentity((root_ / "none").string()));
}

// The fallback where no birth time is reported: a marker file in the
// directory; a directory made again has a new marker, so another identity
// (a Linux choice).
TEST_F(ProfileRecordTest, TheMarkerFallbackTellsADirectoryMadeAgain) {
  const std::string dir = (root_ / "Profile 1").string();
  const std::optional<DirectoryIdentity> one =
      ReadDirectoryIdentity(dir, /*birth_time=*/false);
  ASSERT_TRUE(one.has_value());
  EXPECT_FALSE(ValueOf(one).marker.empty());
  EXPECT_EQ(0, ValueOf(one).birth_ns);
  EXPECT_TRUE(fs::exists(root_ / "Profile 1" / kProfileMarkerName));
  EXPECT_EQ(one, ReadDirectoryIdentity(dir, false));
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::optional<DirectoryIdentity> two =
      ReadDirectoryIdentity(dir, false);
  ASSERT_TRUE(two.has_value());
  EXPECT_NE(ValueOf(one).marker, ValueOf(two).marker);
}

TEST_F(ProfileRecordTest,
       TheMarkerFallbackCannotTellInADirectoryItCannotWrite) {
  if (::geteuid() == 0) {
    GTEST_SKIP() << "root writes into a read-only directory";
  }
  const fs::path dir = root_ / "Profile 1";
  fs::permissions(dir, fs::perms::owner_read | fs::perms::owner_exec);
  EXPECT_EQ(std::nullopt, ReadDirectoryIdentity(dir.string(), false));
  fs::permissions(dir, fs::perms::owner_all);
}

TEST(SecureRandomBytesTest, GivesTheCountAskedFor) {
  const std::optional<std::string> one = SecureRandomBytes(32);
  const std::optional<std::string> two = SecureRandomBytes(32);
  ASSERT_TRUE(one.has_value());
  ASSERT_TRUE(two.has_value());
  EXPECT_EQ(32u, ValueOf(one).size());
  EXPECT_NE(one, two);
}

// --- The creation works ---
//
// Mac keeps "the work that it ran on them for the data core" in the same
// record (DataCoreProfileRecord.swift:31-34, 64-82: `works` beside
// `profiles`, keyed by store and operation, :95-97, :151-157). Linux keeps
// creations only, in its own encoding (byte fields as lower-case
// hex, like the existing incarnation; Mac's member names and raw values).

ProfileRecord::Work Intent(const std::string& operation) {
  ProfileRecord::Work work;
  work.store = std::string(16, '\x07');
  work.operation = operation;
  work.name = "Work";
  work.run = "run-1";
  return work;
}

// Members of the one work in |file|, read by value.
base::Value::Dict OnlyWork(const fs::path& file) {
  std::optional<base::Value> value =
      base::JSONReader::Read(ReadFile(file), base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return base::Value::Dict();
  }
  base::Value::List* works = value->GetDict().FindList("works");
  if (!works || works->size() != 1 || !(*works)[0].is_dict()) {
    return base::Value::Dict();
  }
  return (*works)[0].GetDict().Clone();
}

// A file with one work written by the new code reads back equal.
TEST_F(ProfileRecordTest, AWorkIsKeptAcrossAReopen) {
  const ProfileRecord::Work intent = Intent(std::string(16, '\x2a'));
  ProfileRecord::Work settled = intent;
  settled.basename = "Profile 3";
  settled.incarnation = std::string(32, '\x01');
  settled.outcome = ProfileRecord::Work::Outcome::kCreated;
  {
    ProfileRecord record(Options());
    ASSERT_TRUE(record.PutWork(intent));
    EXPECT_EQ(intent, record.FindWork(intent.store, intent.operation));
  }
  {
    ProfileRecord record(Options());
    EXPECT_EQ(intent, record.FindWork(intent.store, intent.operation));
    // The same store and operation: the work is replaced
    // (DataCoreProfileRecord.swift:151-157).
    ASSERT_TRUE(record.PutWork(settled));
  }
  ProfileRecord record(Options());
  EXPECT_EQ(settled, record.FindWork(intent.store, intent.operation));
  const std::optional<std::vector<ProfileRecord::Work>> works = record.Works();
  ASSERT_TRUE(works.has_value());
  EXPECT_EQ(1u, ValueOf(works).size());
  // Another store or operation names no work (:95-97).
  EXPECT_EQ(std::nullopt,
            record.FindWork(std::string(16, '\x08'), intent.operation));
  EXPECT_EQ(std::nullopt,
            record.FindWork(intent.store, std::string(16, '\x2b')));
}

// Mac's names and raw values, bytes as lower-case hex, optional
// members left out while unset.
TEST_F(ProfileRecordTest, AWorkIsWrittenWithMacsNamesAndHexBytes) {
  ProfileRecord::Work intent = Intent(std::string(2, '\xab'));
  intent.store = std::string(2, '\x0c');
  {
    ProfileRecord record(Options());
    ASSERT_TRUE(record.PutWork(intent));
  }
  base::Value::Dict work = OnlyWork(File());
  EXPECT_EQ(base::Value::Dict()
                .Set("store", "0c0c")
                .Set("operation", "abab")
                .Set("kind", "creation")
                .Set("name", "Work")
                .Set("run", "run-1"),
            work);
  ProfileRecord::Work settled = intent;
  settled.basename = "Profile 3";
  settled.incarnation = std::string(32, '\xfe');
  settled.outcome = ProfileRecord::Work::Outcome::kCreated;
  {
    ProfileRecord record(Options());
    ASSERT_TRUE(record.PutWork(settled));
  }
  work = OnlyWork(File());
  EXPECT_EQ("Profile 3", *work.FindString("basename"));
  std::string fe;
  for (int i = 0; i < 32; ++i) {
    fe += "fe";
  }
  EXPECT_EQ(fe, *work.FindString("incarnation"));
  EXPECT_EQ("created", *work.FindString("outcome"));
  settled.outcome = ProfileRecord::Work::Outcome::kNotCreated;
  {
    ProfileRecord record(Options());
    ASSERT_TRUE(record.PutWork(settled));
  }
  EXPECT_EQ("notCreated", *OnlyWork(File()).FindString("outcome"));
}

// A file without `works` (every file written so far) reads as "no works":
// nothing is migrated, and a work added keeps its profiles.
TEST_F(ProfileRecordTest, AFileWrittenBeforeTheWorksReads) {
  {
    ProfileRecord record(Options());
    ASSERT_TRUE(record.Incarnation("Profile 1").has_value());
  }
  const std::string before = ReadFile(File());
  {
    std::optional<base::Value> value =
        base::JSONReader::Read(before, base::JSON_PARSE_RFC);
    if (!value || !value->is_dict()) {
      ADD_FAILURE() << before;
      return;
    }
    EXPECT_EQ(nullptr, value->GetDict().Find("works")) << before;
  }
  ProfileRecord record(Options());
  const std::optional<std::vector<ProfileRecord::Work>> works = record.Works();
  ASSERT_TRUE(works.has_value());
  EXPECT_TRUE(ValueOf(works).empty());
  const std::optional<std::string> incarnation = record.Latest("Profile 1");
  ASSERT_TRUE(record.PutWork(Intent(std::string(16, '\x2a'))));
  ProfileRecord again(Options());
  EXPECT_EQ(incarnation, again.Latest("Profile 1"));
  EXPECT_EQ(1u, ValueOf(again.Works()).size());
}

// An entry of `works` that does not parse, or a `kind` / `outcome` this
// build does not know, makes the record unreadable, exactly as a bad
// `profiles` entry does, and nothing is written over the file.
TEST_F(ProfileRecordTest, AWorkThatDoesNotParseMakesTheRecordUnreadable) {
  const std::string head = R"({"version":1,"profiles":[],"works":)";
  const std::string good =
      R"("store":"07","operation":"2a","kind":"creation","run":"r")";
  for (const std::string& works : std::vector<std::string>{
           "{}", "[1]", "[{" + good.substr(good.find(',') + 1) + "}]",
           R"([{"store":"07","operation":"2a","kind":"rename","run":"r"}])",
           R"([{"store":"07","operation":"2a","kind":"deletion","run":"r"}])",
           "[{" + good + R"(,"outcome":"deleted"}])",
           "[{" + good + R"(,"outcome":"renamed"}])",
           R"([{"store":"0g","operation":"2a","kind":"creation","run":"r"}])",
           R"([{"store":"07","operation":"2","kind":"creation","run":"r"}])",
           R"([{"store":"07","operation":"2a","kind":"creation"}])",
           "[{" + good + R"(,"incarnation":"0101"}])",
           "[{" + good + R"(,"basename":7}])",
           "[{" + good + R"(,"name":false}])"}) {
    const std::string text = head + works + "}";
    WriteFile(File(), text);
    ProfileRecord record(Options());
    EXPECT_EQ(std::nullopt, record.Works()) << text;
    EXPECT_EQ(std::nullopt, record.Read()) << text;
    EXPECT_FALSE(record.PutWork(Intent(std::string(1, '\x2a')))) << text;
    EXPECT_EQ(text, ReadFile(File())) << text;
  }
  // The good entry itself reads.
  WriteFile(File(), head + "[{" + good + "}]}");
  ProfileRecord record(Options());
  EXPECT_EQ(1u, ValueOf(record.Works()).size());
}

// Mac DataCoreProfileRecord.swift:199-210: "Nothing is taken when the
// write fails".
TEST_F(ProfileRecordTest, AWorkThatCannotBeWrittenIsNotTaken) {
  ProfileRecord::Options options = Options();
  options.before_rename_for_testing = [] { return false; };
  ProfileRecord record(options);
  const ProfileRecord::Work intent = Intent(std::string(16, '\x2a'));
  EXPECT_FALSE(record.PutWork(intent));
  EXPECT_EQ(std::nullopt, record.FindWork(intent.store, intent.operation));
  EXPECT_FALSE(fs::exists(File()));
}

// "The ID of this process run, a random value per launch"
// (DataCoreProfileRecord.swift:180-181, 187): every record of the process
// has the same.
TEST_F(ProfileRecordTest, TheRunIsThisProcesssOwn) {
  ProfileRecord one(Options());
  ProfileRecord two(Options());
  EXPECT_FALSE(one.run().empty());
  EXPECT_EQ(one.run(), two.run());
}

// One record per file in the process, as Mac's one actor per device
// (DataCoreProfileRecord.swift:169-174): every mount that asks while
// another holds it gets the same; once none holds it, the next reads the
// file again.
TEST_F(ProfileRecordTest, SharedGivesOneRecordPerFile) {
  std::shared_ptr<ProfileRecord> one = ProfileRecord::Shared(Options());
  std::shared_ptr<ProfileRecord> two = ProfileRecord::Shared(Options());
  ASSERT_NE(nullptr, one);
  EXPECT_EQ(one, two);
  ProfileRecord::Options elsewhere = Options();
  elsewhere.path = (root_ / "other.json").string();
  EXPECT_NE(one, ProfileRecord::Shared(elsewhere));
  ProfileRecord* const first = one.get();
  ASSERT_TRUE(first->Incarnation("Profile 1").has_value());
  one.reset();
  two.reset();
  WriteFile(File(), "not json");
  std::shared_ptr<ProfileRecord> again = ProfileRecord::Shared(Options());
  EXPECT_EQ(std::nullopt, again->Read());
}

}  // namespace
}  // namespace phi_client::data_core
