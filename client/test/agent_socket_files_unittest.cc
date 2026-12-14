// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_socket_files.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

class AgentSocketFilesTest : public testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/phi-agent-files-XXXXXX";
    ASSERT_NE(nullptr, mkdtemp(pattern));
    root_ = pattern;
  }
  void TearDown() override {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
  }

  static mode_t ModeOf(const std::string& path) {
    struct stat st = {};
    EXPECT_EQ(0, lstat(path.c_str(), &st)) << path;
    return st.st_mode;
  }
  static bool Exists(const std::string& path) {
    struct stat st = {};
    return lstat(path.c_str(), &st) == 0;
  }
  static std::string Read(const std::string& path) {
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
  }

  std::string root_;
};

TEST_F(AgentSocketFilesTest, TheHashIsFnv1aOfTheDirectory) {
  // 32-bit FNV-1a of "a" (the published test vector).
  EXPECT_EQ("e40c292c", AgentDirectoryHash("a"));
  EXPECT_EQ(AgentDirectoryHash("/home/u/.config/phi"),
            AgentDirectoryHash("/home/u/.config/phi"));
  EXPECT_NE(AgentDirectoryHash("/home/u/.config/phi"),
            AgentDirectoryHash("/tmp/run-1"));
}

TEST_F(AgentSocketFilesTest, PathsUnderTheRuntimeDirectory) {
  const AgentSocketPaths paths =
      ResolveAgentSocketPaths("a", "/run/user/1000", 1000)
          .value_or(AgentSocketPaths());
  EXPECT_EQ("/run/user/1000/phi-cdp.e40c292c", paths.directory);
  EXPECT_EQ("/run/user/1000/phi-cdp.e40c292c/agent.sock", paths.socket);
  EXPECT_EQ("a/CDPAgentSocket", paths.pointer);
}

TEST_F(AgentSocketFilesTest, WithoutARuntimeDirectoryTmpAsOnMac) {
  for (const char* xdg : {"", "relative/dir"}) {
    const AgentSocketPaths paths =
        ResolveAgentSocketPaths("a", xdg, 1000).value_or(AgentSocketPaths());
    EXPECT_EQ("/tmp/phi-cdp-1000.e40c292c", paths.directory);
    EXPECT_EQ("/tmp/phi-cdp-1000.e40c292c/agent.sock", paths.socket);
  }
}

TEST_F(AgentSocketFilesTest, APathThatDoesNotFitSunPathIsNoChannel) {
  const std::string xdg = "/" + std::string(200, 'x');
  EXPECT_EQ(std::nullopt, ResolveAgentSocketPaths("a", xdg, 1000));
  // The longest that fits: 107 bytes and the NUL.
  const std::string suffix = "/phi-cdp.e40c292c/agent.sock";
  const std::string fits = "/" + std::string(107 - suffix.size() - 1, 'x');
  EXPECT_EQ(107u, ResolveAgentSocketPaths("a", fits, 1000)
                      .value_or(AgentSocketPaths())
                      .socket.size());
  EXPECT_EQ(std::nullopt, ResolveAgentSocketPaths("a", fits + "x", 1000));
}

TEST_F(AgentSocketFilesTest, ANewDirectoryIs0700) {
  const std::string dir = root_ + "/sock";
  ASSERT_TRUE(PrepareSocketDirectory(dir, getuid()));
  EXPECT_TRUE(S_ISDIR(ModeOf(dir)));
  EXPECT_EQ(0700u, ModeOf(dir) & 07777);
}

TEST_F(AgentSocketFilesTest, AnExistingOwnDirectoryIsNarrowedTo0700) {
  const std::string dir = root_ + "/sock";
  ASSERT_EQ(0, mkdir(dir.c_str(), 0755));
  ASSERT_EQ(0, chmod(dir.c_str(), 0755));
  ASSERT_TRUE(PrepareSocketDirectory(dir, getuid()));
  EXPECT_EQ(0700u, ModeOf(dir) & 07777);
}

TEST_F(AgentSocketFilesTest, ADirectoryOwnedBySomeoneElseIsRefused) {
  // A test cannot chown: the owner it expects is another uid instead.
  const std::string dir = root_ + "/sock";
  ASSERT_EQ(0, mkdir(dir.c_str(), 0755));
  EXPECT_FALSE(PrepareSocketDirectory(dir, getuid() + 1));
  EXPECT_EQ(0755u, ModeOf(dir) & 07777);  // Left as it was.
}

TEST_F(AgentSocketFilesTest, ASymbolicLinkOrAFileIsRefused) {
  const std::string real = root_ + "/real";
  ASSERT_EQ(0, mkdir(real.c_str(), 0700));
  const std::string link = root_ + "/link";
  ASSERT_EQ(0, symlink(real.c_str(), link.c_str()));
  EXPECT_FALSE(PrepareSocketDirectory(link, getuid()));
  const std::string file = root_ + "/file";
  std::ofstream(file) << "x";
  EXPECT_FALSE(PrepareSocketDirectory(file, getuid()));
}

TEST_F(AgentSocketFilesTest, TheSocketIs0600CloseOnExecAndAccepts) {
  const std::string path = root_ + "/agent.sock";
  const int fd = ListenAgentSocket(path);
  ASSERT_GE(fd, 0);
  EXPECT_TRUE(S_ISSOCK(ModeOf(path)));
  EXPECT_EQ(0600u, ModeOf(path) & 07777);
  EXPECT_TRUE(fcntl(fd, F_GETFD) & FD_CLOEXEC);
  EXPECT_TRUE(fcntl(fd, F_GETFL) & O_NONBLOCK);
  const int client = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  sockaddr_un addr = {};
  addr.sun_family = AF_UNIX;
  path.copy(addr.sun_path, path.size());
  EXPECT_EQ(0,
            connect(client, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)));
  close(client);
  close(fd);
}

TEST_F(AgentSocketFilesTest, AStaleSocketIsReplaced) {
  const std::string path = root_ + "/agent.sock";
  const int first = ListenAgentSocket(path);
  ASSERT_GE(first, 0);
  close(first);  // The earlier run died; its socket file stayed.
  ASSERT_TRUE(Exists(path));
  const int second = ListenAgentSocket(path);
  EXPECT_GE(second, 0);
  close(second);
}

TEST_F(AgentSocketFilesTest, ThePointerFileHasTwoLinesAndMode0600) {
  const std::string pointer = root_ + "/CDPAgentSocket";
  const std::string token(64, 'f');
  ASSERT_TRUE(WritePointerFile(pointer, "/run/x/agent.sock", token));
  EXPECT_EQ("/run/x/agent.sock\n" + token + "\n", Read(pointer));
  EXPECT_EQ(0600u, ModeOf(pointer) & 07777);
}

TEST_F(AgentSocketFilesTest, ALeftoverPointerFileIsReplacedNotReused) {
  const std::string pointer = root_ + "/CDPAgentSocket";
  std::ofstream(pointer) << "old\nold\n";
  ASSERT_EQ(0, chmod(pointer.c_str(), 0644));
  ASSERT_TRUE(WritePointerFile(pointer, "/s", std::string(64, 'f')));
  EXPECT_EQ(0600u, ModeOf(pointer) & 07777);
  EXPECT_EQ("/s\n" + std::string(64, 'f') + "\n", Read(pointer));
}

TEST_F(AgentSocketFilesTest, APointerLinkIsNotWrittenThrough) {
  const std::string target = root_ + "/elsewhere";
  std::ofstream(target) << "keep";
  const std::string pointer = root_ + "/CDPAgentSocket";
  ASSERT_EQ(0, symlink(target.c_str(), pointer.c_str()));
  ASSERT_TRUE(WritePointerFile(pointer, "/s", std::string(64, 'f')));
  EXPECT_EQ("keep", Read(target));
  EXPECT_TRUE(S_ISREG(ModeOf(pointer)));
}

TEST_F(AgentSocketFilesTest, EverythingIsRemovedAtStop) {
  AgentSocketPaths paths;
  paths.directory = root_ + "/sock";
  paths.socket = paths.directory + "/agent.sock";
  paths.pointer = root_ + "/CDPAgentSocket";
  ASSERT_TRUE(PrepareSocketDirectory(paths.directory, getuid()));
  const int fd = ListenAgentSocket(paths.socket);
  ASSERT_GE(fd, 0);
  ASSERT_TRUE(WritePointerFile(paths.pointer, paths.socket, "t"));
  RemoveAgentSocketFiles(paths);
  close(fd);
  EXPECT_FALSE(Exists(paths.pointer));
  EXPECT_FALSE(Exists(paths.socket));
  EXPECT_FALSE(Exists(paths.directory));
  RemoveAgentSocketFiles(paths);  // Already gone: nothing happens.
}

}  // namespace
}  // namespace phi_client
