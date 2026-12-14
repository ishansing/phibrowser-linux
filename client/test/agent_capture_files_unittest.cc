// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// The files of agentSpace.captureWindow. What Phi reads for an agent (its page
// picture, webPath) and where it writes the window picture.

#include "client/agent_capture_files.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>

#include "client/agent_socket_files.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

class AgentCaptureFilesTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-agent-capture-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
  }
  void TearDown() override {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  static struct stat StatOf(const std::string& path) {
    struct stat st = {};
    EXPECT_EQ(0, lstat(path.c_str(), &st)) << path;
    return st;
  }
  static bool Exists(const std::string& path) {
    struct stat st = {};
    return lstat(path.c_str(), &st) == 0;
  }
  static std::string Read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
  }
  static void Write(const std::string& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
  }

  std::string root_;
};

// Beside the agent channel's directory, with the same hash of the user data
// directory (agent_socket_files.h ResolveAgentSocketPaths), so two Phi
// instances never share or clear each other's pictures.
TEST_F(AgentCaptureFilesTest, TheDirectoryIsBesideTheChannels) {
  const std::string hash = AgentDirectoryHash("/data/phi");
  EXPECT_EQ("/run/user/1000/phi-capture." + hash,
            ResolveAgentCaptureDirectory("/data/phi", "/run/user/1000", 1000));
  // The channel's directory: the same parent and hash.
  EXPECT_EQ("/run/user/1000/phi-cdp." + hash,
            ResolveAgentSocketPaths("/data/phi", "/run/user/1000", 1000)
                .value_or(AgentSocketPaths())
                .directory);
  EXPECT_EQ("/tmp/phi-capture-1000." + hash,
            ResolveAgentCaptureDirectory("/data/phi", "", 1000));
  EXPECT_EQ("/tmp/phi-capture-1000." + hash,
            ResolveAgentCaptureDirectory("/data/phi", "relative", 1000));
}

// The picture is a new 0600 file of the user's, under an unguessable name,
// in a 0700 directory of the user's.
TEST_F(AgentCaptureFilesTest, WritesANewPrivateFileUnderARandomName) {
  const std::string dir = root_ + "/phi-capture.x";
  const std::optional<std::string> first =
      WriteAgentCapture(dir, geteuid(), "picture one");
  const std::optional<std::string> second =
      WriteAgentCapture(dir, geteuid(), "picture two");
  ASSERT_TRUE(first.has_value());
  ASSERT_TRUE(second.has_value());
  const std::string first_path = first.value_or("");
  const std::string second_path = second.value_or("");
  EXPECT_NE(first_path, second_path);
  const struct stat directory = StatOf(dir);
  EXPECT_TRUE(S_ISDIR(directory.st_mode));
  EXPECT_EQ(0700u, directory.st_mode & 07777);
  for (const std::string& path : {first_path, second_path}) {
    EXPECT_EQ(dir + "/", path.substr(0, dir.size() + 1));
    const std::string name = path.substr(dir.size() + 1);
    // window-<32 hex digits>.png: 128 random bits.
    ASSERT_EQ(7u + 32u + 4u, name.size()) << name;
    EXPECT_EQ("window-", name.substr(0, 7));
    EXPECT_EQ(".png", name.substr(39));
    EXPECT_EQ(std::string::npos,
              name.substr(7, 32).find_first_not_of("0123456789abcdef"));
    const struct stat file = StatOf(path);
    EXPECT_TRUE(S_ISREG(file.st_mode));
    EXPECT_EQ(0600u, file.st_mode & 07777);
    EXPECT_EQ(geteuid(), file.st_uid);
  }
  EXPECT_EQ("picture one", Read(first_path));
}

// A link or another kind of file put where the directory goes is refused:
// nothing is written through it.
TEST_F(AgentCaptureFilesTest, RefusesADirectoryThatIsALink) {
  const std::string elsewhere = root_ + "/elsewhere";
  ASSERT_EQ(0, mkdir(elsewhere.c_str(), 0700));
  const std::string dir = root_ + "/phi-capture.x";
  ASSERT_EQ(0, symlink(elsewhere.c_str(), dir.c_str()));
  EXPECT_FALSE(WriteAgentCapture(dir, geteuid(), "picture"));
  EXPECT_TRUE(std::filesystem::is_empty(elsewhere));
  const std::string file = root_ + "/phi-capture.y";
  Write(file, "");
  EXPECT_FALSE(WriteAgentCapture(file, geteuid(), "picture"));
}

// A directory of another owner is refused.
TEST_F(AgentCaptureFilesTest, RefusesADirectoryOfAnotherOwner) {
  const std::string dir = root_ + "/phi-capture.x";
  EXPECT_FALSE(WriteAgentCapture(dir, geteuid() + 1, "picture"));
}

// A directory left with a wider mode is made 0700 again.
TEST_F(AgentCaptureFilesTest, NarrowsAWideDirectory) {
  const std::string dir = root_ + "/phi-capture.x";
  ASSERT_EQ(0, mkdir(dir.c_str(), 0755));
  ASSERT_EQ(0, chmod(dir.c_str(), 0755));
  ASSERT_TRUE(WriteAgentCapture(dir, geteuid(), "picture"));
  EXPECT_EQ(0700u, StatOf(dir).st_mode & 07777);
}

// When the channel starts and stops, the pictures left in the directory go;
// only the verb's own names are touched.
TEST_F(AgentCaptureFilesTest, ClearsTheOldPictures) {
  const std::string dir = root_ + "/phi-capture.x";
  const std::optional<std::string> old =
      WriteAgentCapture(dir, geteuid(), "old");
  ASSERT_TRUE(old.has_value());
  const std::string old_path = old.value_or("");
  Write(dir + "/notes.txt", "kept");
  ClearAgentCaptures(dir);
  EXPECT_FALSE(Exists(old_path));
  EXPECT_TRUE(Exists(dir + "/notes.txt"));
  EXPECT_TRUE(Exists(dir));
  std::filesystem::remove(dir + "/notes.txt");
  ASSERT_TRUE(WriteAgentCapture(dir, geteuid(), "new"));
  RemoveAgentCaptures(dir);
  EXPECT_FALSE(Exists(dir));
  // Nothing there: nothing happens.
  ClearAgentCaptures(dir);
  RemoveAgentCaptures(dir);
}

// --- What Phi reads for the agent (webPath) ----------------------------------

TEST_F(AgentCaptureFilesTest, ReadsARegularFile) {
  Write(root_ + "/web.png", "page");
  EXPECT_EQ("page",
            ReadAgentPagePicture(root_ + "/web.png", 1024).value_or(""));
}

// Only an absolute path: a relative one would be read against the browser's
// working directory, which the agent does not know.
TEST_F(AgentCaptureFilesTest, RefusesARelativePath) {
  Write(root_ + "/web.png", "page");
  ASSERT_EQ(0, chdir(root_.c_str()));
  EXPECT_FALSE(ReadAgentPagePicture("web.png", 1024));
  EXPECT_FALSE(ReadAgentPagePicture("", 1024));
  ASSERT_EQ(0, chdir("/"));
}

// A FIFO would hold the read forever: refused at once, without a writer.
TEST_F(AgentCaptureFilesTest, RefusesAFifoWithoutBlocking) {
  const std::string fifo = root_ + "/web.png";
  ASSERT_EQ(0, mkfifo(fifo.c_str(), 0600));
  const auto began = std::chrono::steady_clock::now();
  EXPECT_FALSE(ReadAgentPagePicture(fifo, 1024));
  EXPECT_LT(std::chrono::steady_clock::now() - began, std::chrono::seconds(2));
}

TEST_F(AgentCaptureFilesTest, RefusesADirectoryAndADevice) {
  EXPECT_FALSE(ReadAgentPagePicture(root_, 1024));
  EXPECT_FALSE(ReadAgentPagePicture("/dev/zero", 1024));
  EXPECT_FALSE(ReadAgentPagePicture(root_ + "/missing.png", 1024));
}

// Above the size limit the file is not read at all.
TEST_F(AgentCaptureFilesTest, RefusesAFileAboveTheLimit) {
  Write(root_ + "/web.png", std::string(2048, 'x'));
  EXPECT_FALSE(ReadAgentPagePicture(root_ + "/web.png", 2047));
  EXPECT_TRUE(ReadAgentPagePicture(root_ + "/web.png", 2048));
}

}  // namespace
}  // namespace phi_client
