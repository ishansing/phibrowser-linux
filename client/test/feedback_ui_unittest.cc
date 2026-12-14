// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The feedback form in a Phi window's overlay and
// its Send, which stores the report in the account's queue on the device
// (Mac FeedbackViewController.swift, FeedbackOutbox.swift,
// SpaceSessionController+Actions.swift:702-743).

#include "client/feedback_ui.h"

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/feedback_job.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/tab_state.h"
#include "client/test/fake_feature_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

using phi_framework::ShellId;

constexpr ShellId kA = 1;
constexpr ShellId kB = 2;
constexpr int64_t kBrowserA = 100;
constexpr int64_t kBrowserB = 200;

class FakeFeedbackPort : public FeedbackPort {
 public:
  FeedbackAccount Account() const override { return account; }
  bool FetchSystemLogs(int64_t window_id, int request_id) override {
    fetches.push_back({window_id, request_id});
    if (on_fetch) {
      on_fetch(request_id);
    }
    return fetch_result;
  }
  FeedbackJob NewJob() override {
    FeedbackJob job;
    job.id = "JOB-1";
    return job;
  }
  std::string WriteJob(const std::string& account_dir,
                       const FeedbackJob& job,
                       const std::function<bool()>& same_account) override {
    if (before_write) {
      before_write();
    }
    if (!same_account()) {
      return "No account is available for feedback submission.";
    }
    writes.push_back({account_dir, job});
    return write_error;
  }

  struct Fetch {
    int64_t window_id;
    int request_id;
  };
  struct Write {
    std::string account_dir;
    FeedbackJob job;
  };
  FeedbackAccount account{true, "auth0|abc", "someone@example.test",
                          "/data/Phi/users/auth0_abc"};
  bool fetch_result = true;
  std::function<void(int)> on_fetch;
  std::function<void()> before_write;
  std::string write_error;
  std::vector<Fetch> fetches;
  std::vector<Write> writes;
};

TabItem Tab(int32_t id,
            const std::string& url,
            const std::string& title,
            bool active) {
  TabItem tab;
  tab.id = id;
  tab.url = url;
  tab.title = title;
  tab.active = active;
  return tab;
}

class FeedbackUiTest : public testing::Test {
 protected:
  FeedbackUiTest()
      : host_(&overlay_port_),
        ui_(
            host_,
            [this](ShellId shell) { raised_.push_back(shell); },
            shell_host_) {
    host_.presented[kA] = kBrowserA;
    host_.presented[kB] = kBrowserB;
    host_.raw_tabs[kA] = {
        Tab(1, "http://127.0.0.1:8000/a.html", "Page A", true),
        Tab(2, "http://127.0.0.1:8000/b.html", "Page B", false)};
    host_.raw_tabs[kB] = {Tab(3, "chrome://settings/", "Settings", true)};
    host_.Overlay().OnOverlayReady(kA);
    host_.Overlay().OnOverlayReady(kB);
    ui_.SetPort(&port_);
  }

  // The last open message of the form in `shell`, "" for none.
  std::string LastOpen(ShellId shell) const {
    for (size_t i = overlay_port_.posts.size(); i-- > 0;) {
      const auto& post = overlay_port_.posts[i];
      if (post.shell == shell &&
          post.json.find(R"("kind":"feedback")") != std::string::npos) {
        return post.json;
      }
    }
    return "";
  }
  uint32_t FormId(ShellId shell) const { return OverlayId(LastOpen(shell)); }
  size_t Opens() const {
    size_t count = 0;
    for (const auto& post : overlay_port_.posts) {
      count += post.json.find(R"("kind":"feedback")") != std::string::npos;
    }
    return count;
  }
  std::vector<std::string> States(ShellId shell) const {
    std::vector<std::string> states;
    for (const auto& post : overlay_port_.posts) {
      if (post.shell == shell &&
          post.json.find(R"("type":"feedback_state")") != std::string::npos) {
        states.push_back(OverlayRest(post.json));
      }
    }
    return states;
  }
  void Say(ShellId shell,
           const std::string& action,
           const std::string& text = "",
           const std::string& url = "") {
    host_.Overlay().OnOverlayMessage(
        shell, R"({"v":1,"type":"feedback","id":)" +
                   std::to_string(FormId(shell)) + R"(,"action":")" + action +
                   R"(","text":")" + text + R"(","url":")" + url + "\"}");
  }
  // A feedback message with one more string member.
  void SayWith(ShellId shell,
               const std::string& action,
               const std::string& key,
               const std::string& value) {
    host_.Overlay().OnOverlayMessage(
        shell, R"({"v":1,"type":"feedback","id":)" +
                   std::to_string(FormId(shell)) + R"(,"action":")" + action +
                   R"(","text":"","url":"",")" + key + R"(":")" + value +
                   "\"}");
  }
  // The last feedback_attachments message to `shell`, from its "attachments"
  // on; "" for none.
  std::string LastAttachments(ShellId shell) const {
    for (size_t i = overlay_port_.posts.size(); i-- > 0;) {
      const auto& post = overlay_port_.posts[i];
      if (post.shell == shell &&
          post.json.find(R"("type":"feedback_attachments")") !=
              std::string::npos) {
        return OverlayRest(post.json);
      }
    }
    return "";
  }
  size_t AttachmentPosts() const {
    size_t count = 0;
    for (const auto& post : overlay_port_.posts) {
      count += post.json.find(R"("type":"feedback_attachments")") !=
               std::string::npos;
    }
    return count;
  }
  std::string Make(const std::string& name, size_t size) {
    const std::filesystem::path path = dir_ / name;
    std::ofstream(path, std::ios::binary) << std::string(size, 'x');
    return path.string();
  }
  void Escape(ShellId shell) {
    host_.Overlay().OnOverlayMessage(shell, R"({"v":1,"type":"dismiss","id":)" +
                                                std::to_string(FormId(shell)) +
                                                R"(,"reason":"escape"})");
  }

  void SetUp() override {
    dir_ = std::filesystem::temp_directory_path() /
           ("phi_feedback_ui_" + std::to_string(::getpid()) + "_" +
            testing::UnitTest::GetInstance()->current_test_info()->name());
    std::filesystem::remove_all(dir_);
    std::filesystem::create_directories(dir_);
  }
  void TearDown() override { std::filesystem::remove_all(dir_); }

  std::filesystem::path dir_;
  FakeOverlayPort overlay_port_;
  FakeFeatureHost host_;
  FakeShellHost shell_host_;
  FakeFeedbackPort port_;
  std::vector<ShellId> raised_;
  FeedbackUi ui_;
};

// Mac FeedbackViewController.swift:113-125 (the focused tab's address
// through URLProcessor.phiBrandEnsuredUrlString, URLProcessor.swift:79-83).
TEST_F(FeedbackUiTest, TheFormOpensWithTheCurrentTabsAddress) {
  ui_.Open(kA);
  EXPECT_TRUE(host_.Overlay().FeedbackFormOpen(kA));
  EXPECT_TRUE(
      OverlayHas(LastOpen(kA),
                 R"({"description":"","url":"http://127.0.0.1:8000/a.html"})"))
      << LastOpen(kA);
  Escape(kA);
  ui_.Open(kB);
  EXPECT_NE(LastOpen(kB).find(R"("url":"phi://settings/")"), std::string::npos)
      << LastOpen(kB);
}

// Mac SpaceSessionController+Actions.swift:706-722: one form in the whole
// application; asked again, the one there is comes to the front (the
// Phi window that has it).
TEST_F(FeedbackUiTest, OneFormInTheApplication) {
  ui_.Open(kA);
  ui_.Open(kB);
  ui_.Open(kA);
  EXPECT_EQ(1u, Opens());
  EXPECT_FALSE(host_.Overlay().FeedbackFormOpen(kB));
  EXPECT_EQ(raised_, (std::vector<ShellId>{kA, kA}));
  // Once it is closed, the next press opens it where it is asked.
  Escape(kA);
  ui_.Open(kB);
  EXPECT_TRUE(host_.Overlay().FeedbackFormOpen(kB));
}

// The form is modal like a dialog: a window with a dialog takes
// no other modal item, and no form is held open for it.
TEST_F(FeedbackUiTest, AWindowWithADialogOpensNothing) {
  DialogSpec dialog;
  dialog.title = "Busy";
  dialog.buttons = {{"ok", "OK", true, false}};
  host_.Overlay().OpenDialog(kA, dialog, [](const OverlayResult&) {});
  ui_.Open(kA);
  EXPECT_EQ(0u, Opens());
  // Nothing is held open: another window can have it.
  ui_.Open(kB);
  EXPECT_TRUE(host_.Overlay().FeedbackFormOpen(kB));
}

// Choice (Mac keeps the window and its view model, :706-722, :738):
// the typed text shows again; the address is the current tab's again
// (:98-104, :113-125).
TEST_F(FeedbackUiTest, TheTypedTextIsKeptWhenTheFormIsClosed) {
  ui_.Open(kA);
  Say(kA, "draft", "The tab froze");
  Escape(kA);
  host_.raw_tabs[kA][0].active = false;
  host_.raw_tabs[kA][1].active = true;
  ui_.Open(kA);
  EXPECT_TRUE(OverlayHas(LastOpen(kA),
                         R"({"description":"The tab froze",)"
                         R"("url":"http://127.0.0.1:8000/b.html"})"))
      << LastOpen(kA);
}

// Choice: the kept text goes with the account.
TEST_F(FeedbackUiTest, TheKeptTextIsDroppedWhenTheAccountChanges) {
  ui_.Open(kA);
  Say(kA, "draft", "Mine");
  Escape(kA);
  ui_.OnAccountChanged();
  ui_.Open(kA);
  EXPECT_NE(LastOpen(kA).find(R"("description":"")"), std::string::npos);
}

// Mac FeedbackViewController.swift:127-163: submitting, the logs of the
// window's Browser, then the job in the account's queue, then the form
// closes.
TEST_F(FeedbackUiTest, SendStoresTheReportAndClosesTheForm) {
  ui_.Open(kA);
  Say(kA, "send", "  It froze  ", "http://127.0.0.1:8000/a.html");
  EXPECT_EQ(States(kA), (std::vector<std::string>{CanonicalJson(
                            R"({"submitting":true,"error":""})")}));
  ASSERT_EQ(1u, port_.fetches.size());
  EXPECT_EQ(kBrowserA, port_.fetches[0].window_id);
  EXPECT_TRUE(port_.writes.empty());
  // An answer to another request is not this one's.
  ui_.OnSystemLogs(port_.fetches[0].request_id + 1, "other");
  EXPECT_TRUE(port_.writes.empty());
  ui_.OnSystemLogs(port_.fetches[0].request_id, "key: value\n");
  ASSERT_EQ(1u, port_.writes.size());
  const FeedbackJob& job = port_.writes[0].job;
  EXPECT_EQ("/data/Phi/users/auth0_abc", port_.writes[0].account_dir);
  EXPECT_EQ("JOB-1", job.id);
  EXPECT_EQ("  It froze  ", job.description);  // Trimmed when written.
  EXPECT_EQ("http://127.0.0.1:8000/a.html", job.page_url);
  EXPECT_EQ("Page A", job.page_title);
  EXPECT_EQ("someone@example.test", job.contact_email);
  EXPECT_EQ(std::optional<std::string>("key: value\n"), job.system_logs);
  EXPECT_FALSE(host_.Overlay().FeedbackFormOpen(kA));
  // The answer once more writes nothing.
  ui_.OnSystemLogs(port_.fetches[0].request_id, "key: value\n");
  EXPECT_EQ(1u, port_.writes.size());
  // Choice: a sent text is not shown again.
  ui_.Open(kA);
  EXPECT_NE(LastOpen(kA).find(R"("description":"")"), std::string::npos);
}

// Linux differs (Mac FeedbackViewController.swift:133 takes the
// focused tab's address again at Send): the URL row as the user left it; an
// emptied row sends no address.
TEST_F(FeedbackUiTest, SendTakesTheUrlRowAsTheUserLeftIt) {
  ui_.Open(kA);
  Say(kA, "send", "x", "http://edited.test/");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ("http://edited.test/", port_.writes[0].job.page_url);

  ui_.Open(kA);
  Say(kA, "send", "y", "");
  ui_.OnSystemLogs(port_.fetches[1].request_id, "");
  ASSERT_EQ(2u, port_.writes.size());
  EXPECT_EQ("", port_.writes[1].job.page_url);
}

// Linux differs (Mac sends the current tab's title with its address at
// Send, FeedbackViewController.swift:122-123): the title of the opening goes
// only with the address of the opening.
TEST_F(FeedbackUiTest, AnUnchangedAddressSendsTheTitleOfTheOpening) {
  ui_.Open(kA);
  Say(kA, "send", "x", "http://127.0.0.1:8000/a.html");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ("Page A", port_.writes[0].job.page_title);
}

TEST_F(FeedbackUiTest, AnEditedAddressSendsNoTitle) {
  ui_.Open(kA);
  Say(kA, "send", "x", "http://edited.test/");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ("http://edited.test/", port_.writes[0].job.page_url);
  EXPECT_EQ("", port_.writes[0].job.page_title);
}

TEST_F(FeedbackUiTest, AnEmptiedAddressSendsNeitherAddressNorTitle) {
  ui_.Open(kA);
  Say(kA, "send", "x", "");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ("", port_.writes[0].job.page_url);
  EXPECT_EQ("", port_.writes[0].job.page_title);
}

// Choice: the comparison is after the trimming the
// manifest applies to the address.
TEST_F(FeedbackUiTest, SpacesAroundTheUnchangedAddressStillSendTheTitle) {
  ui_.Open(kA);
  Say(kA, "send", "x", "  http://127.0.0.1:8000/a.html ");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ("Page A", port_.writes[0].job.page_title);
}

TEST_F(FeedbackUiTest, ASecondOpeningComparesAgainstItsOwnTab) {
  ui_.Open(kA);
  Escape(kA);
  // Another tab is current at the second opening.
  host_.raw_tabs[kA] = {Tab(1, "http://127.0.0.1:8000/a.html", "Page A", false),
                        Tab(2, "http://127.0.0.1:8000/b.html", "Page B", true)};
  ui_.Open(kA);
  // The first opening's address is an edit now: no title.
  Say(kA, "send", "x", "http://127.0.0.1:8000/a.html");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ("", port_.writes[0].job.page_title);

  ui_.Open(kA);
  Say(kA, "send", "y", "http://127.0.0.1:8000/b.html");
  ui_.OnSystemLogs(port_.fetches[1].request_id, "");
  ASSERT_EQ(2u, port_.writes.size());
  EXPECT_EQ("Page B", port_.writes[1].job.page_title);
}

// phi_framework_api.h:1570-1576: false means nothing answers; the report is
// stored without logs (Mac :170-184: no text is not an error).
TEST_F(FeedbackUiTest, WithoutLogsTheReportIsStoredWithout) {
  port_.fetch_result = false;
  ui_.Open(kA);
  Say(kA, "send", "x", "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ("", port_.writes[0].job.system_logs.value_or(""));
  EXPECT_FALSE(host_.Overlay().FeedbackFormOpen(kA));
}

// The framework may answer before FetchFeedbackSystemLogs returns.
TEST_F(FeedbackUiTest, AnAnswerFromInsideTheFetchIsTaken) {
  port_.on_fetch = [this](int request_id) {
    ui_.OnSystemLogs(request_id, "early");
  };
  ui_.Open(kA);
  Say(kA, "send", "x", "");
  ASSERT_EQ(1u, port_.writes.size());
  EXPECT_EQ(std::optional<std::string>("early"),
            port_.writes[0].job.system_logs);
}

// Mac FeedbackOutbox.swift:109-112, :187-188; FeedbackView.swift:116-130;
// FeedbackViewController.swift:158-161: the form stays with its text.
TEST_F(FeedbackUiTest, AGuestIsToldNoAccountIsAvailable) {
  port_.account = FeedbackAccount();
  ui_.Open(kA);
  Say(kA, "draft", "Mine");
  Say(kA, "send", "Mine", "");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  EXPECT_TRUE(port_.writes.empty());
  EXPECT_TRUE(host_.Overlay().FeedbackFormOpen(kA));
  EXPECT_EQ(States(kA).back(),
            CanonicalJson(
                R"({"submitting":false,"error":"No account is available for )"
                R"(feedback submission."})"));
  Escape(kA);
  ui_.Open(kA);
  EXPECT_NE(LastOpen(kA).find(R"("description":"Mine")"), std::string::npos);
}

// Mac FeedbackViewController.swift:136-151: the account of the press.
TEST_F(FeedbackUiTest, AnotherAccountAfterTheLogsStoresNothing) {
  ui_.Open(kA);
  Say(kA, "send", "x", "");
  port_.account.sub = "auth0|other";
  port_.account.data_dir = "/data/Phi/users/auth0_other";
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  EXPECT_TRUE(port_.writes.empty());
  EXPECT_NE(States(kA).back().find("No account is available"),
            std::string::npos);
}

// Mac FeedbackOutbox.swift:314-317: checked once more before the manifest.
TEST_F(FeedbackUiTest, SignedOutWhileWritingStoresNothing) {
  port_.before_write = [this] { port_.account = FeedbackAccount(); };
  ui_.Open(kA);
  Say(kA, "send", "x", "");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  EXPECT_TRUE(port_.writes.empty());
  EXPECT_NE(States(kA).back().find("No account is available"),
            std::string::npos);
}

// Mac FeedbackViewController.swift:158-161, FeedbackView.swift:116-130: the
// error in the alert, the form and its text stay, Send works again.
TEST_F(FeedbackUiTest, AFailedWriteShowsItsErrorAndKeepsTheForm) {
  port_.write_error = "The disk is full.";
  ui_.Open(kA);
  Say(kA, "send", "x", "");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  EXPECT_TRUE(host_.Overlay().FeedbackFormOpen(kA));
  EXPECT_EQ(
      States(kA).back(),
      CanonicalJson(R"({"submitting":false,"error":"The disk is full."})"));
  // It can be sent again.
  port_.write_error.clear();
  Say(kA, "send", "x", "");
  EXPECT_EQ(2u, port_.fetches.size());
}

// Mac FeedbackViewModel canSend (FeedbackOutbox.swift:24-26).
TEST_F(FeedbackUiTest, WhiteSpaceOrASecondSendDoesNothing) {
  ui_.Open(kA);
  Say(kA, "send", " \n ", "");
  EXPECT_TRUE(port_.fetches.empty());
  Say(kA, "send", "x", "");
  Say(kA, "send", "x", "");
  EXPECT_EQ(1u, port_.fetches.size());
}

// Mac FeedbackViewController.swift:17-25: the address in a new tab of the
// form's window; the form closes (it is modal: the tab would open behind it).
TEST_F(FeedbackUiTest, TheLinksOpenMacsAddressesInANewTab) {
  ui_.Open(kA);
  Say(kA, "privacy");
  EXPECT_FALSE(host_.Overlay().FeedbackFormOpen(kA));
  ui_.Open(kA);
  Say(kA, "terms");
  EXPECT_EQ(host_.commands.calls,
            (std::vector<std::string>{
                "new_tab 100 'https://phibrowser.com/privacy/'",
                "new_tab 100 'https://phibrowser.com/terms-of-service/'"}));
}

// "Choose Files" opens the system's dialog for
// several files of any kind, modal to the form's window (Mac FeedbackView.
// swift:104-115; shell interface rule 55); only that window's answer counts.
TEST_F(FeedbackUiTest, ChooseFilesAsksTheFormsWindowAndTakesItsAnswer) {
  const std::string notes = Make("notes.txt", 5);
  const std::string shot = Make("shot.png", 9);
  ui_.Open(kA);
  Say(kA, "choose");
  ASSERT_EQ(1u, shell_host_.files_asks.size());
  EXPECT_EQ(kA, shell_host_.files_asks[0].shell);
  EXPECT_EQ("", shell_host_.files_asks[0].title);
  EXPECT_EQ("", shell_host_.files_asks[0].start_folder);
  const std::string json = "[\"" + notes + "\",\"" + shot + "\"]";
  ui_.OnFilesChosen(kB, json.c_str());
  EXPECT_EQ(0u, AttachmentPosts());
  ui_.OnFilesChosen(kA, json.c_str());
  EXPECT_EQ(LastAttachments(kA),
            CanonicalJson(
                R"({"attachments":[{"id":"1","name":"notes.txt","image":false,)"
                R"("show":true},{"id":"2","name":"shot.png","image":true,)"
                R"("show":true}],"error":""})"));
  // One answer per question (rule 46): a second one is not taken.
  ui_.OnFilesChosen(kA, json.c_str());
  EXPECT_EQ(1u, AttachmentPosts());
}

// Rule 55: "[]" when the user cancelled; nothing changes.
TEST_F(FeedbackUiTest, ACancelledDialogAddsNothing) {
  ui_.Open(kA);
  Say(kA, "choose");
  ui_.OnFilesChosen(kA, "[]");
  EXPECT_EQ(0u, AttachmentPosts());
  // A dialog the framework refused (one is up) waits for no answer.
  shell_host_.choose_files_result = false;
  Say(kA, "choose");
  ui_.OnFilesChosen(kA, ("[\"" + Make("a.txt", 1) + "\"]").c_str());
  EXPECT_EQ(0u, AttachmentPosts());
}

// Mac addFileURLs (FeedbackOutbox.swift:52-82): the files that pass are
// added; the others are told together in the alert "Could Not Add
// Attachment" (FeedbackView.swift:131-145).
TEST_F(FeedbackUiTest, FilesThatFailTheChecksAreToldTheOthersAdded) {
  const std::string fine = Make("fine.txt", 1);
  const std::string big = Make("big.bin", (size_t{10} * 1024 * 1024) + 1);
  std::filesystem::create_directories(dir_ / "folder");
  ui_.Open(kA);
  Say(kA, "choose");
  const std::string json = "[\"" + big + "\",\"" + fine + "\",\"" +
                           (dir_ / "folder").string() + "\"]";
  ui_.OnFilesChosen(kA, json.c_str());
  EXPECT_EQ(
      LastAttachments(kA),
      CanonicalJson(
          R"({"attachments":[{"id":"1","name":"fine.txt","image":false,)"
          R"("show":true}],"error":"big.bin: big.bin is larger than 10 MB.\n)"
          R"(folder: Only regular files can be attached."})"));
}

// Mac addPastedImage (:84-97): "image-N.png", N the number of image
// attachments plus one; FeedbackView.swift:322-360 has no "Show in Finder"
// for it (a pasted image has no file). Not a PNG: nothing (Mac logs the
// failed encoding and adds nothing).
TEST_F(FeedbackUiTest, APastedImageIsNamedAfterTheImagesThere) {
  const std::string shot = Make("shot.png", 9);
  ui_.Open(kA);
  Say(kA, "choose");
  ui_.OnFilesChosen(kA, ("[\"" + shot + "\"]").c_str());
  SayWith(kA, "paste", "data", "iVBORw0KGgphYmM=");
  EXPECT_EQ(LastAttachments(kA),
            CanonicalJson(
                R"({"attachments":[{"id":"1","name":"shot.png","image":true,)"
                R"("show":true},{"id":"2","name":"image-2.png","image":true,)"
                R"("show":false}],"error":""})"));
  SayWith(kA, "paste", "data", "R0lGODlh");
  SayWith(kA, "paste", "data", "not base64!");
  EXPECT_EQ(2u, AttachmentPosts());
}

// Choice: an image over 10 MB, which the page does not
// send or which arrives anyway, is told as Mac tells a chosen file too large
// (:77, :196), under the name it would have had, and not added.
TEST_F(FeedbackUiTest, APastedImageTooLargeIsTold) {
  ui_.Open(kA);
  SayWith(kA, "paste_too_large", "data", "");
  EXPECT_EQ(
      LastAttachments(kA),
      CanonicalJson(
          R"({"attachments":[],"error":"image-1.png: image-1.png is larger )"
          R"(than 10 MB."})"));
  // The base64 of a PNG signature, "x", then "xxx" until the bytes pass
  // 10 MB.
  std::string data = "iVBORw0KGgp4";
  for (size_t bytes = 9; bytes <= size_t{10} * 1024 * 1024; bytes += 3) {
    data += "eHh4";
  }
  SayWith(kA, "paste", "data", data);
  EXPECT_EQ(2u, AttachmentPosts());
  EXPECT_NE(LastAttachments(kA).find(R"("attachments":[],)"),
            std::string::npos);
}

// Mac removeAttachment (:99-102); the magnifier shows a chosen file in the
// file manager (FeedbackView.swift:363-436, shell interface rule 56).
TEST_F(FeedbackUiTest, ARowIsRemovedOrShownInItsFolder) {
  const std::string notes = Make("notes.txt", 5);
  ui_.Open(kA);
  Say(kA, "choose");
  ui_.OnFilesChosen(kA, ("[\"" + notes + "\"]").c_str());
  SayWith(kA, "paste", "data", "iVBORw0KGgphYmM=");
  SayWith(kA, "show", "attachment", "2");  // The pasted image: no file.
  SayWith(kA, "show", "attachment", "1");
  EXPECT_EQ(shell_host_.shown_items, (std::vector<std::string>{notes}));
  SayWith(kA, "remove", "attachment", "1");
  EXPECT_EQ(
      LastAttachments(kA),
      CanonicalJson(
          R"({"attachments":[{"id":"2","name":"image-1.png","image":true,)"
          R"("show":false}],"error":""})"));
  SayWith(kA, "remove", "attachment", "9");
  EXPECT_EQ(3u, AttachmentPosts());
}

// Mac :53, :85, :100: nothing is added or removed while a Send is under way,
// and no dialog opens.
TEST_F(FeedbackUiTest, NothingChangesWhileSubmitting) {
  ui_.Open(kA);
  Say(kA, "choose");
  SayWith(kA, "paste", "data", "iVBORw0KGgphYmM=");
  Say(kA, "send", "x", "");  // The logs do not come yet.
  const size_t posts = AttachmentPosts();
  SayWith(kA, "remove", "attachment", "1");
  SayWith(kA, "paste", "data", "iVBORw0KGgphYmM=");
  SayWith(kA, "paste_too_large", "data", "");
  ui_.OnFilesChosen(kA, ("[\"" + Make("a.txt", 1) + "\"]").c_str());
  Say(kA, "choose");
  EXPECT_EQ(posts, AttachmentPosts());
  EXPECT_EQ(1u, shell_host_.files_asks.size());
}

// Mac :350-394 (what Send stores); choice: the draft, with its
// attachments, shows again until a Send stores it or the account changes.
TEST_F(FeedbackUiTest, TheAttachmentsGoWithTheDraft) {
  const std::string notes = Make("notes.txt", 5);
  ui_.Open(kA);
  Say(kA, "choose");
  ui_.OnFilesChosen(kA, ("[\"" + notes + "\"]").c_str());
  SayWith(kA, "paste", "data", "iVBORw0KGgphYmM=");
  Escape(kA);
  ui_.Open(kA);
  EXPECT_TRUE(
      JsonEq(R"([{"id":"1","name":"notes.txt","image":false,"show":true},)"
             R"({"id":"2","name":"image-1.png","image":true,"show":false}])",
             OverlayMember(LastOpen(kA), "attachments")));
  // A failed write keeps them.
  port_.write_error = "The disk is full.";
  Say(kA, "send", "x", "");
  ui_.OnSystemLogs(port_.fetches[0].request_id, "");
  ASSERT_EQ(1u, port_.writes.size());
  const std::vector<FeedbackAttachment>& sent = port_.writes[0].job.attachments;
  ASSERT_EQ(2u, sent.size());
  EXPECT_EQ("notes.txt", sent[0].filename);
  EXPECT_EQ(notes, sent[0].path);
  EXPECT_FALSE(sent[0].is_image);
  EXPECT_EQ("image-1.png", sent[1].filename);
  EXPECT_EQ("", sent[1].path);
  EXPECT_TRUE(sent[1].is_image);
  EXPECT_EQ(std::string("\x89PNG\r\n\x1a\nabc", 11), sent[1].png);
  // Stored: the next form has none.
  port_.write_error.clear();
  Say(kA, "send", "x", "");
  ui_.OnSystemLogs(port_.fetches[1].request_id, "");
  EXPECT_EQ(2u, port_.writes[1].job.attachments.size());
  ui_.Open(kA);
  EXPECT_NE(LastOpen(kA).find(R"("attachments":[])"), std::string::npos)
      << LastOpen(kA);
}

// Choice: the draft, its attachments too, goes with the account.
TEST_F(FeedbackUiTest, TheAttachmentsAreDroppedWhenTheAccountChanges) {
  ui_.Open(kA);
  SayWith(kA, "paste", "data", "iVBORw0KGgphYmM=");
  Escape(kA);
  ui_.OnAccountChanged();
  ui_.Open(kA);
  EXPECT_NE(LastOpen(kA).find(R"("attachments":[])"), std::string::npos)
      << LastOpen(kA);
}

TEST(FeedbackValuesTest, TheLocaleIsLanguageAndRegion) {
  EXPECT_EQ("en_US", FeedbackLocale("en_US.UTF-8"));
  EXPECT_EQ("de_DE", FeedbackLocale("de_DE@euro"));
  EXPECT_EQ("fr", FeedbackLocale("fr"));
  EXPECT_EQ("", FeedbackLocale(""));
}

TEST(FeedbackValuesTest, TheOsVersionIsOsReleasesVersionId) {
  EXPECT_EQ("24.04",
            OsVersionFromOsRelease("NAME=\"Ubuntu\"\nVERSION_ID=\"24.04\"\n"));
  EXPECT_EQ("14", OsVersionFromOsRelease("VERSION_ID=14\nID=x\n"));
  EXPECT_EQ("", OsVersionFromOsRelease("NAME=x\n"));
}

// Which Linux the report ran on.
// Abridged from Ubuntu 24.04's and Arch Linux's /etc/os-release.
constexpr char kUbuntuOsRelease[] =
    "PRETTY_NAME=\"Ubuntu 24.04.1 LTS\"\n"
    "NAME=\"Ubuntu\"\n"
    "VERSION_ID=\"24.04\"\n"
    "VERSION=\"24.04.1 LTS (Noble Numbat)\"\n"
    "ID=ubuntu\n"
    "ID_LIKE=debian\n";
constexpr char kArchOsRelease[] =
    "NAME=\"Arch Linux\"\n"
    "PRETTY_NAME=\"Arch Linux\"\n"
    "ID=arch\n"
    "BUILD_ID=rolling\n"
    "ANSI_COLOR=\"38;2;23;147;209\"\n";

TEST(FeedbackValuesTest, TheOsNameIsPrettyNameElseName) {
  EXPECT_EQ("Ubuntu 24.04.1 LTS", OsNameFromOsRelease(kUbuntuOsRelease));
  EXPECT_EQ("Arch Linux", OsNameFromOsRelease(kArchOsRelease));
  EXPECT_EQ("Fedora Linux", OsNameFromOsRelease("NAME='Fedora Linux'\n"));
  EXPECT_EQ("Debian", OsNameFromOsRelease("NAME=Debian\nPRETTY_NAME=\n"));
  EXPECT_EQ("", OsNameFromOsRelease(""));
}

TEST(FeedbackValuesTest, TheOsIdIsIdNotIdLike) {
  EXPECT_EQ("ubuntu", OsIdFromOsRelease(kUbuntuOsRelease));
  EXPECT_EQ("arch", OsIdFromOsRelease(kArchOsRelease));
  EXPECT_EQ("fedora", OsIdFromOsRelease("ID_LIKE=rhel\nID=\"fedora\"\n"));
  EXPECT_EQ("", OsIdFromOsRelease("ID_LIKE=debian\n"));
  EXPECT_EQ("", OsIdFromOsRelease(""));
}

// An environment of the given variables only, for InputMethodOf.
std::function<const char*(const char*)> EnvOf(
    std::vector<std::pair<std::string, std::string>> vars) {
  return [vars = std::move(vars)](const char* name) -> const char* {
    for (const auto& [key, value] : vars) {
      if (key == name) {
        return value.c_str();
      }
    }
    return nullptr;
  };
}

TEST(FeedbackValuesTest, TheInputMethodIsXModifiersImFirst) {
  EXPECT_EQ("fcitx", InputMethodOf(EnvOf({{"XMODIFIERS", "@im=fcitx"},
                                          {"GTK_IM_MODULE", "ibus"},
                                          {"QT_IM_MODULE", "ibus"}})));
  EXPECT_EQ("ibus", InputMethodOf(EnvOf({{"XMODIFIERS", "@im=ibus@x=y"}})));
}

TEST(FeedbackValuesTest, TheInputMethodFallsBackToGtkThenQt) {
  EXPECT_EQ("ibus", InputMethodOf(EnvOf({{"XMODIFIERS", "@im="},
                                         {"GTK_IM_MODULE", "ibus"},
                                         {"QT_IM_MODULE", "fcitx"}})));
  EXPECT_EQ(
      "ibus",
      InputMethodOf(EnvOf({{"XMODIFIERS", "x"}, {"GTK_IM_MODULE", "ibus"}})));
  EXPECT_EQ(
      "fcitx",
      InputMethodOf(EnvOf({{"GTK_IM_MODULE", ""}, {"QT_IM_MODULE", "fcitx"}})));
}

TEST(FeedbackValuesTest, NoInputMethodVariableIsNoInputMethod) {
  EXPECT_EQ("", InputMethodOf(EnvOf({})));
  EXPECT_EQ("", InputMethodOf(EnvOf({{"XMODIFIERS", ""},
                                     {"GTK_IM_MODULE", ""},
                                     {"QT_IM_MODULE", ""}})));
}

TEST(FeedbackValuesTest, TheOsVersionFallsBackToBuildId) {
  EXPECT_EQ("24.04", OsVersionFromOsRelease(kUbuntuOsRelease));
  EXPECT_EQ("rolling", OsVersionFromOsRelease(kArchOsRelease));
  EXPECT_EQ("", OsVersionFromOsRelease(""));
}

}  // namespace
}  // namespace phi_client
