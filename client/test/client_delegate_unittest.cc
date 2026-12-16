// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/client_delegate.h"

#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_controller.h"
#include "client/access_state.h"
#include "client/auth_json.h"
#include "client/auth_session.h"
#include "client/bookmark_store.h"
#include "client/key_commands.h"
#include "client/linux_shell_controller.h"
#include "client/pinned_tabs.h"
#include "client/reader_channel.h"
#include "client/secret_store.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/global_preferences_file.h"
#include "client/tab_state.h"
#include "client/test/fake_auth.h"
#include "client/test/fake_content_blocking_backend.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// Only compared, never dereferenced.
phi_framework::PhiFramework* FakeFramework() {
  static int storage = 0;
  return reinterpret_cast<phi_framework::PhiFramework*>(&storage);
}

// The framework is never dereferenced here, so the calls the delegate makes
// of it (the profile list when a profile loads) go to this stand-in.
class SilentPort : public FrameworkPort {
 public:
  void SetPeekPreferences(bool, bool) override {}
  void SetAutoPeekSameSiteLinks(bool) override {}
  void MarkSignOutSessionDiscard() override {}
  void ConsumeSignOutSessionDiscard() override {}
  void SetMetricsReportingEnabled(bool) override {}
  void SetNewTabOpensOmnibox(bool) override {}
  void SetAppearance(int) override {}
  void SetRestoreOnStartup(const std::string&, bool) override {}
  bool FetchFeedbackSystemLogs(int64_t, int) override { return false; }
  std::string ListSearchEnginesJson(const std::string&) override { return ""; }
  bool SetDefaultSearchEngine(const std::string&, const std::string&) override {
    return false;
  }
  std::string DownloadDirectory(const std::string&) override { return ""; }
  bool SetDownloadDirectory(const std::string&, const std::string&) override {
    return false;
  }
  std::string ListProfilesJson() override { return "[]"; }
  void CreateProfile(const std::string&) override {}
  void RenameProfile(const std::string&, const std::string&) override {}
  void DeleteProfile(const std::string&) override {}
  void CloseBrowserWindow(int64_t) override {}
  uint64_t RequestIncognitoSpaceBrowser() override { return 0; }
};

TEST(ClientDelegateTest, FrameworkReadyKeepsTheFramework) {
  ClientDelegate delegate;
  EXPECT_EQ(nullptr, delegate.framework());
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  EXPECT_EQ(FakeFramework(), delegate.framework());
}

// The log file starts once the user data directory is
// known, and only in the browser (a framework is there).
TEST(ClientDelegateTest, FrameworkReadyStartsTheLogFileInTheUserDataDir) {
  ClientDelegate delegate;
  std::vector<std::string> started;
  delegate.SetLogFileStarter(
      [&started](const std::string& dir) { started.push_back(dir); });
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  EXPECT_EQ(std::vector<std::string>{"/tmp/user-data"}, started);
}

TEST(ClientDelegateTest, NoLogFileWithoutAFrameworkOrADirectory) {
  ClientDelegate delegate;
  std::vector<std::string> started;
  delegate.SetLogFileStarter(
      [&started](const std::string& dir) { started.push_back(dir); });
  // The load test and the entry-point test call it so.
  delegate.OnFrameworkReady(nullptr, "/tmp/user-data");
  ClientDelegate other;
  other.SetLogFileStarter(
      [&started](const std::string& dir) { started.push_back(dir); });
  other.OnFrameworkReady(FakeFramework(), "");
  EXPECT_TRUE(started.empty());
}

// Every message an extension sends reaches the reader channel,
// which answers it in the same call (phi_framework_api.h:620-630); before the
// framework is ready there is no channel and nothing to answer with.
class RecordingReaderPort final : public ReaderChannelPort {
 public:
  void Respond(const std::string& id, const std::string& json) override {
    answers.push_back(id + " " + json);
  }
  void Fail(const std::string& id, const std::string& error) override {
    answers.push_back(id + " failed " + error);
  }
  bool Broadcast(const std::string&, const std::string&) override {
    return true;
  }
  bool PostDelayed(int, std::function<void()>) override { return false; }
  int64_t NowMs() override { return 0; }
  void Log(const std::string&) override {}
  std::vector<std::string> answers;
};

TEST(ClientDelegateTest, ExtensionMessagesAreAnsweredByTheReaderChannel) {
  ClientDelegate delegate;
  RecordingReaderPort port;
  delegate.SetReaderPortForTest(&port);
  delegate.OnExtensionMessage("r0", kReaderExtensionId, "reader.state", "{}");
  EXPECT_TRUE(port.answers.empty());
  EXPECT_EQ(nullptr, delegate.reader());
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  ASSERT_NE(nullptr, delegate.reader());
  delegate.OnExtensionMessage("r1", kReaderExtensionId, "saveForLater.getArmed",
                              "{}");
  delegate.OnExtensionMessage("r2", kReaderExtensionId, "getWindowTheme",
                              R"({"windowId":1})");
  EXPECT_EQ(port.answers,
            (std::vector<std::string>{R"(r1 {"armed":false,"enabled":false})",
                                      "r2 failed Unhandled message type"}));
}

TEST(ClientDelegateTest, FirstProfileOpensTheShellAndLaterOnesDoNot) {
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 1);
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetShell(&shell);
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  EXPECT_EQ(0, host.create_calls);  // No profile yet: nothing to create.

  delegate.OnProfileLoaded("Default");
  delegate.OnProfileLoaded("Profile 2");
  EXPECT_EQ(1, host.create_calls);
  EXPECT_EQ(1u, host.shows.size());
}

// A port whose profile list the test changes.
class ListedPort final : public SilentPort {
 public:
  std::string ListProfilesJson() override { return json; }
  std::string json;
};

// The Space strip's hover card and list read the profile names from the
// client's one list: a load, a creation and a rename seen at the next read all
// reach every window's `spaces` slice.
TEST(ClientDelegateTest, TheSpaceStripFollowsTheProfileList) {
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 1);
  FakeSpaceSource source;
  SpaceInfo space;
  space.id = "default-space";
  space.name = "One";
  space.color = "#112233";
  space.profile_id = "Default";
  source.spaces = {space};
  FakeInstanceHost instances;
  shell.SetSpaces(&source, &instances);
  ClientDelegate delegate;
  ListedPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetShell(&shell);
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  port.json = R"([{"id":"Default","name":"Person 1","loaded":true}])";
  delegate.OnProfileLoaded("Default");
  ASSERT_EQ(1u, host.shows.size());
  shell.OnShellPageReady(host.shows[0]);
  EXPECT_NE(std::string::npos,
            host.posts.back().json.find("\"profile\":\"Person 1\""));

  port.json = R"([{"id":"Default","name":"Home","loaded":true}])";
  delegate.OnProfileCreated("");  // Any answer reads the list again.
  EXPECT_NE(std::string::npos,
            host.posts.back().json.find("\"profile\":\"Home\""));
}

// The account's store outlives a shell that
// is replaced (PhiClientBindLinuxShell deletes the old controller before it
// makes the next); a store that tells of changes, the data core's, must
// not reach the controller that is gone (--sanitize: no use after free).
TEST(ClientDelegateTest, AShellThatGoesIsNoLongerToldOfStoreChanges) {
  FakeShellHost host;
  auto shell =
      std::make_unique<LinuxShellController>(&host, &NoResource, 10, 1);
  FakeSpaceSource* source = nullptr;
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetSpaceSourceOpenerForTest([&source](const std::string&) {
    auto made = std::make_unique<FakeSpaceSource>();
    SpaceInfo space;
    space.id = "default-space";
    space.profile_id = "Default";
    made->spaces = {space};
    source = made.get();
    return made;
  });
  FakeInstanceHost instances;
  delegate.SetInstanceHostForTest(&instances);
  delegate.EnableSpaces();
  delegate.SetShell(shell.get());
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  ASSERT_NE(nullptr, source);
  ASSERT_NE(nullptr, source->observer);
  delegate.SetShell(nullptr);
  shell.reset();
  EXPECT_EQ(nullptr, source->observer);
  source->FireStoreChanged({true, true, true, true});
}

// The other owner path: a shell replaced by another one (the
// next PhiClientBindLinuxShell) is no longer told either.
TEST(ClientDelegateTest, AnotherShellTakesTheStoreNoticesFromTheOldOne) {
  FakeShellHost host;
  LinuxShellController first(&host, &NoResource, 10, 1);
  LinuxShellController second(&host, &NoResource, 10, 1);
  FakeSpaceSource* source = nullptr;
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetSpaceSourceOpenerForTest([&source](const std::string&) {
    auto made = std::make_unique<FakeSpaceSource>();
    SpaceInfo space;
    space.id = "default-space";
    space.profile_id = "Default";
    made->spaces = {space};
    source = made.get();
    return made;
  });
  FakeInstanceHost instances;
  delegate.SetInstanceHostForTest(&instances);
  delegate.EnableSpaces();
  delegate.SetShell(&first);
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  ASSERT_NE(nullptr, source);
  ASSERT_NE(nullptr, source->observer);
  delegate.SetShell(&second);
  EXPECT_EQ(nullptr, source->observer);
  delegate.SetShell(nullptr);
}

// A store that records whom it would still tell when it goes.
class EndRecordingSource final : public FakeSpaceSource {
 public:
  explicit EndRecordingSource(std::vector<SpaceSourceObserver*>* ends)
      : ends_(ends) {}
  ~EndRecordingSource() override { ends_->push_back(observer); }

 private:
  std::vector<SpaceSourceObserver*>* ends_;
};

// The account switch (ClientDelegate::OpenDataAccount): the old
// account's store stops telling the shell before it goes, whatever its
// owner does with it after.
// Needs sign-in, which a build without it (PHI_OSS_BUILD) does not have.
#if !defined(PHI_OSS_BUILD)
TEST(ClientDelegateTest, AnAccountsOldStoreTellsTheShellNothingMore) {
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() /
      ("phi_delegate_old_store_" + std::to_string(::getpid()));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  {
    // A signed-in account whose session the next start finds (as
    // client_delegate_access_unittest.cc SaveSession).
    FakeSecrets secrets;
    StoredSession session;
    session.refresh_token = "RT";
    session.user.sub = "auth0|abc";
    secrets.values["PhiAuth"] = EncodeStoredSession(session);
    OpenGlobalPreferences(root.string())
        ->SetLoginPhase("auth0|abc", kLoginPhaseDone);
    FakeHttp http;
    AuthSession auth(ProductionAuthConfig(), &http, &secrets,
                     TokenStorage::kCryptohome,
                     [](size_t n) { return std::string(n, 'x'); });
    http.Answer(FakeHttp::Ok(R"({"access_token":"AT"})"));

    FakeShellHost host;
    LinuxShellController shell(&host, &NoResource, 10, 1);
    std::vector<std::string> opened;
    std::vector<SpaceSourceObserver*> ends;
    ClientDelegate delegate;
    SilentPort port;
    delegate.SetFrameworkPortForTest(&port);
    delegate.SetSpaceSourceOpenerForTest(
        [&opened, &ends](const std::string& account) {
          opened.push_back(account);
          auto made = std::make_unique<EndRecordingSource>(&ends);
          SpaceInfo space;
          space.id = "default-space";
          space.profile_id = "Default";
          made->spaces = {space};
          return made;
        });
    FakeInstanceHost instances;
    delegate.SetInstanceHostForTest(&instances);
    delegate.EnableSpaces();
    delegate.SetShell(&shell);
    delegate.SetAuthSession(&auth);
    delegate.EnableAccess({"chrome"});
    delegate.OnFrameworkReady(FakeFramework(), root.c_str());
    delegate.OnProfileLoaded("Default");
    ASSERT_EQ(std::vector<std::string>{"auth0|abc"}, opened);
    ASSERT_EQ(Access::kSignedIn, delegate.access()->access());
    delegate.access()->SignOut();
    ASSERT_EQ(2u, opened.size());
    ASSERT_EQ(1u, ends.size());  // The signed-in account's store went.
    EXPECT_EQ(nullptr, ends[0]);
    delegate.SetShell(nullptr);
    host.RunTasks();
  }
  std::filesystem::remove_all(root);
}
#endif  // !defined(PHI_OSS_BUILD)

// Try Again of the "couldn't be opened" dialog opens
// the same account's data again in the running browser (Mac
// AccountDataCore.swift:945-947, open() = start(), :757-769 install; the
// windows follow the read model, SpaceManager.swift:8584-8642). The first
// source fails; the second opens unless `second_fails_`.
class TryAgainTest : public testing::Test {
 protected:
  TryAgainTest() : shell_(&host_, &NoResource, 10, 3) {
    shell_.SetTabBackend(&backend_);
    shell_.SetOverlayPort(&overlay_);
    delegate_.SetFrameworkPortForTest(&port_);
    delegate_.SetSpaceSourceOpenerForTest([this](const std::string& account) {
      opened_.push_back(account);
      auto made = std::make_unique<EndRecordingSource>(&ends_);
      made->spaces = {Space("default-space")};
      if (opened_.size() == 1 || second_fails_) {
        made->open_failure = StoreOpenFailure::kAccountDataUnavailable;
      } else {
        SpaceInfo beta = Space("s2");
        beta.name = "Beta";
        made->spaces.push_back(beta);
        PinRecord pin;
        pin.guid = "P1";
        pin.url = "http://127.0.0.1/pinned-of-the-store";
        pin.title = "Pinned";
        made->pins.records = {pin};
        BookmarkNode bookmark;
        bookmark.guid = "B1";
        bookmark.title = "Bookmark of the store";
        bookmark.url = "http://127.0.0.1/bookmark";
        made->bookmarks.trees["default-space"] = {bookmark};
      }
      sources_.push_back(made.get());
      return made;
    });
    delegate_.SetInstanceHostForTest(&instances_);
    delegate_.EnableSpaces();
    delegate_.SetShell(&shell_);
    delegate_.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
    // The framework here is a placeholder pointer: no downloads list.
    shell_.SetDownloadsSource(nullptr);
    delegate_.OnProfileLoaded("Default");
    framework_.AnnounceThrough(&delegate_);
    window_ = framework_.ChromiumBrowser(42);
    host_.RunTasks();
    shell_.OnOverlayReady(window_);
    shell_.OnShellPageReady(window_);
    host_.RunTasks();
  }
  void TearDown() override {
    delegate_.SetShell(nullptr);
    host_.RunTasks();
  }
  // The ids of the dialogs posted with a Try Again button, in order.
  std::vector<uint32_t> Dialogs() const {
    std::vector<uint32_t> ids;
    for (const auto& post : overlay_.posts) {
      if (post.json.find("\"try_again\"") != std::string::npos) {
        ids.push_back(OverlayId(post.json));
      }
    }
    return ids;
  }
  void TryAgain() {
    const std::vector<uint32_t> ids = Dialogs();
    ASSERT_FALSE(ids.empty());
    const std::string answer =
        "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(ids.back()) +
        ",\"button\":\"try_again\"}";
    shell_.OnOverlayMessage(window_, answer.c_str());
    host_.RunTasks();
  }
  // Whether a message posted to the window's page since `from` has `text`.
  bool PostedSince(size_t from, const std::string& text) const {
    for (size_t i = from; i < host_.posts.size(); ++i) {
      if (host_.posts[i].json.find(text) != std::string::npos) {
        return true;
      }
    }
    return false;
  }

  // Before the delegate: its last source writes into `ends_` as it goes.
  std::vector<std::string> opened_;
  std::vector<SpaceSourceObserver*> ends_;
  std::vector<FakeSpaceSource*> sources_;
  bool second_fails_ = false;
  FakeShellHost host_;
  FakeTabBackend backend_;
  FakeOverlayPort overlay_;
  SilentPort port_;
  FakeInstanceHost instances_;
  LinuxShellController shell_;
  ClientDelegate delegate_;
  FrameworkDriver framework_{&shell_, &host_};
  phi_framework::ShellId window_ = 0;
};

TEST_F(TryAgainTest, TryAgainOpensTheSameAccountAgain) {
  ASSERT_EQ(1u, opened_.size());
  ASSERT_EQ(1u, Dialogs().size());
  TryAgain();
  EXPECT_EQ((std::vector<std::string>{"", ""}), opened_);
  ASSERT_EQ(2u, sources_.size());
  EXPECT_NE(nullptr, sources_[1]->observer);  // The shell holds it.
  // The failed source went, and told nobody any more when it did.
  EXPECT_EQ(std::vector<SpaceSourceObserver*>{nullptr}, ends_);
}

TEST_F(TryAgainTest, TryAgainThatSucceedsShowsTheStoresSpacesWithoutRestart) {
  const size_t shows = host_.shows.size();
  const size_t posts = host_.posts.size();
  const size_t tables = instances_.routing_tables.size();
  EXPECT_FALSE(PostedSince(0, "Beta"));
  TryAgain();
  EXPECT_FALSE(shell_.overlay().DialogOpen(window_));
  EXPECT_EQ(1u, Dialogs().size());
  EXPECT_TRUE(PostedSince(posts, "\"Beta\""));
  EXPECT_TRUE(PostedSince(posts, "http://127.0.0.1/pinned-of-the-store"));
  EXPECT_TRUE(PostedSince(posts, "Bookmark of the store"));
  EXPECT_GT(instances_.routing_tables.size(), tables);
  // No window was closed or opened.
  EXPECT_EQ(shows, host_.shows.size());
  EXPECT_TRUE(host_.close_requests.empty());
}

// Linux differs from Mac's code: the dialog comes back after each Try Again
// that fails (Mac's feed tells only a change, DataCoreSyncReport.swift:256-263;
// for Mac's behaviour this test expects one dialog).
TEST_F(TryAgainTest, TryAgainThatFailsAgainShowsTheDialogAgain) {
  second_fails_ = true;
  TryAgain();
  ASSERT_EQ(2u, sources_.size());
  EXPECT_NE(nullptr, sources_[1]->observer);  // The shell holds the new one.
  EXPECT_EQ(StoreOpenFailure::kAccountDataUnavailable,
            sources_[1]->OpenFailure());
  EXPECT_TRUE(shell_.overlay().DialogOpen(window_));
  EXPECT_EQ(2u, Dialogs().size());
  EXPECT_EQ(2u, opened_.size());
}

TEST(ClientDelegateTest, WithoutAShellAProfileLoadIsHarmless) {
  ClientDelegate delegate;
  delegate.OnProfileLoaded("Default");
  delegate.OnProfileLoaded(nullptr);
}

// The shared ABI's browser callbacks reach the shell controller with the
// window id and kind they carry.
TEST(ClientDelegateTest, BrowserCallbacksReachTheShellController) {
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 2);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  ASSERT_EQ(1u, host.shows.size());
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  ASSERT_EQ(host.shows[0], framework.ChromiumBrowser(42));
  ASSERT_EQ(1u, host.presents.size());
  EXPECT_EQ(42, host.presents[0].window);

  bool handled = false;
  delegate.OnHostedWindowShow(42, true, &handled);
  EXPECT_TRUE(handled);

  delegate.OnBrowserWindowClosing(42);
  handled = false;
  delegate.OnHostedWindowShow(42, true, &handled);
  EXPECT_FALSE(handled);
}

TEST(ClientDelegateTest, BrowserCallbacksWithoutAShellAreHarmless) {
  // By hand: announcements to a delegate with no controller are the point.
  ClientDelegate delegate;
  phi_framework::WindowCreation creation;
  creation.window = phi_framework::WindowId{1};
  delegate.OnBrowserWindowCreated(creation);
  bool handled = false;
  delegate.OnHostedWindowShow(1, true, &handled);
  EXPECT_FALSE(handled);
  delegate.OnBrowserWindowClosing(1);

  // A shell bound afterwards starts from nothing: the earlier calls left no
  // trace that could present or claim window 1.
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 2);
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  delegate.OnBrowserWindowCreated(creation);
  EXPECT_TRUE(host.presents.empty());
  // The shell goes first here: the delegate must not reach it on its way out.
  delegate.SetShell(nullptr);
}

// OnPlaceholderModeChanged reaches the controller, which tells the page.
TEST(ClientDelegateTest, PlaceholderModeReachesTheShellController) {
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 3);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(42);
  host.posts.clear();  // What the window's appearance sent.

  delegate.OnPlaceholderModeChanged(42, true);
  ASSERT_EQ(1u, host.posts.size());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"placeholder":{"active":true}}})",
      host.posts[0].json));
  delegate.OnPlaceholderModeChanged(42, false);
  ASSERT_EQ(2u, host.posts.size());
  EXPECT_TRUE(JsonEq(
      R"({"v":1,"type":"state","state":{"placeholder":{"active":false}}})",
      host.posts[1].json));
}

TEST(ClientDelegateTest, PlaceholderModeWithoutAShellIsHarmless) {
  ClientDelegate delegate;
  delegate.OnPlaceholderModeChanged(1, true);
}

// The shared ABI's OnExtensionsChanged reaches the controller, which reads
// the presented instance's list again.
TEST(ClientDelegateTest, ExtensionsChangedReachesTheShellController) {
  FakeShellHost host;
  FakeTabBackend backend;
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&backend);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(42);
  backend.calls.clear();
  delegate.OnExtensionsChanged(42);
  EXPECT_EQ(1, backend.CountCalls("extensions 42"));
  ClientDelegate without_shell;
  without_shell.OnExtensionsChanged(42);  // Harmless.
}

// The shared ABI's OnRouteURLToSpace reaches the controller,
// which opens the URL from a task: here in the Space the source Browser is
// in, so in that Browser.
TEST(ClientDelegateTest, RouteUrlToSpaceReachesTheShellController) {
  FakeShellHost host;
  FakeTabBackend backend;
  FakeSpaceSource source;
  source.spaces = {Space("default-space")};
  FakeInstanceHost instances;
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&backend);
  shell.SetSpaces(&source, &instances);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(42);
  host.RunTasks();
  delegate.OnRouteURLToSpace("default-space", "http://localhost/", 42);
  host.RunTasks();
  EXPECT_EQ(1, backend.CountCalls("open_bypass 42 http://localhost/"));
  ClientDelegate without_shell;
  without_shell.OnRouteURLToSpace("s2", "http://localhost/", 42);  // Harmless.
}

// OnOpenLinkInSpace takes the path of a routed URL (Mac
// openLink(inSpace:), PhiChromiumCoordinator.swift:2306-2318): the Phi window
// of the right press goes to the Space and the link opens there; a Space
// with no Browser yet has it opened once the Browser comes; a Space that is
// gone leaves the link to the source Browser.
class OpenLinkInSpaceTest : public testing::Test {
 protected:
  OpenLinkInSpaceTest() : shell_(&host_, &NoResource, 10, 3) {
    source_.spaces = {Space("default-space"), Space("s2")};
    shell_.SetTabBackend(&backend_);
    shell_.SetSpaces(&source_, &instances_);
    delegate_.SetShell(&shell_);
    delegate_.OnProfileLoaded("Default");
    framework_.AnnounceThrough(&delegate_);
    framework_.ChromiumBrowser(42);
    host_.RunTasks();
  }
  void Open(const char* space) {
    delegate_.OnOpenLinkInSpace(42, space, "http://localhost/");
    host_.RunTasks();
  }

  FakeShellHost host_;
  FakeTabBackend backend_;
  FakeSpaceSource source_;
  FakeInstanceHost instances_;
  LinuxShellController shell_;
  ClientDelegate delegate_;
  FrameworkDriver framework_{&shell_, &host_};
};

TEST_F(OpenLinkInSpaceTest, ASpaceWithNoBrowserGetsTheLinkOnceItComes) {
  Open("s2");
  ASSERT_EQ(1U, instances_.requested_profiles.size());
  EXPECT_EQ(0, backend_.CountCalls("open_bypass 43 http://localhost/"));
  framework_.RequestedBrowser(43, instances_.next_token - 1);
  host_.RunTasks();
  EXPECT_EQ(1, backend_.CountCalls("open_bypass 43 http://localhost/"));
  EXPECT_EQ(0, backend_.CountCalls("open_bypass 42 http://localhost/"));
}

TEST_F(OpenLinkInSpaceTest, ASpaceWithItsBrowserGetsTheLinkThere) {
  Open("s2");
  framework_.RequestedBrowser(43, instances_.next_token - 1);
  host_.RunTasks();
  backend_.calls.clear();
  Open("default-space");
  EXPECT_EQ(1, backend_.CountCalls("open_bypass 42 http://localhost/"));
}

TEST_F(OpenLinkInSpaceTest, ASpaceThatIsGoneLeavesTheLinkToTheSource) {
  Open("removed");
  EXPECT_EQ(1, backend_.CountCalls("open_bypass 42 http://localhost/"));
  ClientDelegate without_shell;
  without_shell.OnOpenLinkInSpace(42, "s2", "http://localhost/");  // Harmless.
}

// OnAskSpaceForURL reaches the controller: with the source
// Browser's Space the one its window shows, the chooser is posted to that
// window's overlay page.
TEST(ClientDelegateTest, AskSpaceForUrlReachesTheShellController) {
  FakeShellHost host;
  FakeTabBackend backend;
  FakeOverlayPort port;
  FakeSpaceSource source;
  source.spaces = {Space("default-space")};
  FakeInstanceHost instances;
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&backend);
  shell.SetOverlayPort(&port);
  shell.SetSpaces(&source, &instances);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  const phi_framework::ShellId window = framework.ChromiumBrowser(42);
  host.RunTasks();
  shell.OnOverlayReady(window);
  shell.OnShellPageReady(window);
  host.RunTasks();
  delegate.OnAskSpaceForURL("http://localhost/", "default-space", 42, false);
  host.RunTasks();
  const bool asked =
      std::any_of(port.posts.begin(), port.posts.end(), [](const auto& post) {
        return post.json.find("\"kind\":\"space_chooser\"") !=
               std::string::npos;
      });
  EXPECT_TRUE(asked);
  ClientDelegate without_shell;
  without_shell.OnAskSpaceForURL("http://localhost/", "s2", 42, false);
}

// OnRefreshNewTab reaches the controller: a stranded new tab
// of the Browser is reset to a clean New Tab page.
TEST(ClientDelegateTest, RefreshNewTabReachesTheShellController) {
  FakeShellHost host;
  FakeTabBackend backend;
  FakeSpaceSource source;
  source.spaces = {Space("default-space")};
  FakeInstanceHost instances;
  LinuxShellController shell(&host, &NoResource, 10, 3);
  shell.SetTabBackend(&backend);
  shell.SetSpaces(&source, &instances);
  ClientDelegate delegate;
  delegate.SetShell(&shell);
  delegate.OnProfileLoaded("Default");
  FrameworkDriver framework(&shell, &host);
  framework.AnnounceThrough(&delegate);
  framework.ChromiumBrowser(42);
  host.RunTasks();
  TabItem fresh;
  fresh.id = 7;
  fresh.url = "chrome://newtab/";
  fresh.active = true;
  backend.windows[42].items = {fresh};
  delegate.OnRefreshNewTab(42);
  host.RunTasks();
  EXPECT_EQ(1, backend.CountCalls("inplace 42 7 chrome://newtab"));
  ClientDelegate without_shell;
  without_shell.OnRefreshNewTab(42);  // Harmless.
}

// The shared ABI's OnUnhandledPageKey reaches the controller. Ctrl+D is
// recorded only, so no framework call is made (the framework here is a
// placeholder pointer).
TEST(ClientDelegateTest, UnhandledPageKeyReachesTheShellController) {
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 4);
  ClientDelegate delegate;
  SilentPort port;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetShell(&shell);
  delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
  delegate.OnProfileLoaded("Default");
  // By hand, attached and never announced: an announcement would present 42,
  // which reads its downloads from the placeholder framework.
  const phi_framework::ShellId id = shell.OnBrowserNeedsShell(42);
  host.Attach(42, id);

  bool handled = false;
  delegate.OnUnhandledPageKey(42, 0x44, /*ctrl=*/true, /*shift=*/false,
                              /*alt=*/false, &handled);
  EXPECT_TRUE(handled);
  ASSERT_EQ(1u, shell.recorded_commands().size());
  EXPECT_EQ(Command::kBookmarkTab, shell.recorded_commands()[0].command);

  handled = false;
  delegate.OnUnhandledPageKey(42, 0x41, false, false, false, &handled);
  EXPECT_FALSE(handled);
}

// The framework's two content blocking callbacks arrive at the delegate,
// which also hands the shell its content blocking calls.
TEST(ClientDelegateTest, ContentBlockingIsWiredToTheShellController) {
  FakeShellHost host;
  LinuxShellController shell(&host, &NoResource, 10, 4);
  FakeContentBlockingBackend backend;
  SilentPort port;
  using Call = FakeContentBlockingBackend::Call;
  {
    ClientDelegate delegate;
    delegate.SetFrameworkPortForTest(&port);
    delegate.SetContentBlockingBackendForTest(&backend);
    delegate.SetShell(&shell);
    delegate.OnFrameworkReady(FakeFramework(), "/tmp/user-data");
    delegate.OnProfileLoaded("Default");
    host.RunTasks();
    // A browser in which nobody asks makes no content blocking request.
    EXPECT_TRUE(backend.calls.empty());

    EXPECT_EQ(shell.content_blocking()->State("Default"), nullptr);
    ASSERT_EQ(backend.calls, (std::vector<Call>{{"read", "Default"}}));
    delegate.OnContentBlockingReply(100, true, R"({"blockAds":true})");
    ASSERT_NE(shell.content_blocking()->State("Default"), nullptr);
    EXPECT_TRUE(shell.content_blocking()->State("Default")->block_ads);

    delegate.OnContentBlockingChanged("Default");
    EXPECT_EQ(backend.calls.size(), 2u);
    delegate.OnContentBlockingReply(101, true, R"({"blockAds":true})");

    // What was not started is told from a task of the shell's.
    backend.refuse = true;
    std::string told;
    shell.content_blocking()->SetList(
        "Default", "easylist", true,
        [&told](bool, const std::string& text) { told = text; });
    EXPECT_EQ(told, "");
    host.RunTasks();
    EXPECT_EQ(told, "unavailable");
  }
  // The shell outlives the delegate and asks its link nothing more.
  const size_t asked = backend.calls.size();
  shell.content_blocking()->Refresh("Default");
  EXPECT_EQ(backend.calls.size(), asked);
  host.RunTasks();
}

// The answers to what a shell asked before it went reach nobody.
TEST(ClientDelegateTest, AContentBlockingReplyAfterTheShellIsGoneIsDropped) {
  FakeShellHost host;
  auto shell =
      std::make_unique<LinuxShellController>(&host, &NoResource, 10, 4);
  FakeContentBlockingBackend backend;
  SilentPort port;
  ClientDelegate delegate;
  delegate.SetFrameworkPortForTest(&port);
  delegate.SetContentBlockingBackendForTest(&backend);
  delegate.SetShell(shell.get());
  bool told = false;
  shell->content_blocking()->Refresh(
      "Default", [&told](bool, const std::string&) { told = true; });
  ASSERT_EQ(backend.calls.size(), 1u);
  delegate.SetShell(nullptr);
  shell.reset();
  delegate.OnContentBlockingReply(100, true, R"({"blockAds":true})");
  delegate.OnContentBlockingChanged("Default");
  EXPECT_FALSE(told);
  EXPECT_EQ(backend.calls.size(), 1u);
}

TEST(ClientDelegateTest, ContentBlockingCallbacksWithoutAShellAreHarmless) {
  ClientDelegate delegate;
  delegate.OnContentBlockingReply(1, true, "{}");
  delegate.OnContentBlockingChanged("Default");
}

TEST(ClientDelegateTest, UnhandledPageKeyWithoutAShellIsHarmless) {
  ClientDelegate delegate;
  bool handled = false;
  delegate.OnUnhandledPageKey(42, 0x4C, true, false, false, &handled);
  EXPECT_FALSE(handled);
}

}  // namespace
}  // namespace phi_client
