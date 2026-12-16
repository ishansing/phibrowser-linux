// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The overlay manager against the fake port: what it shows, posts
// and answers, with no framework and no page. The contract is the header's;
// each test is one behaviour.

#include "client/overlay_manager.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_port.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/json_equal.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

template <typename T>
bool Has(const std::vector<T>& list, const T& value) {
  for (const T& item : list) {
    if (item == value) {
      return true;
    }
  }
  return false;
}

constexpr phi_framework::ShellId kShell = 1;
constexpr phi_framework::ShellId kOther = 2;
const OverlayRect kFull{0, 0, 100000, 100000};
// The fixture's content area.
const OverlayRect kContent{260, 40, 740, 560};

bool HasLayout(const std::vector<std::string>& posts) {
  for (const std::string& post : posts) {
    if (post.find("\"type\":\"layout\"") != std::string::npos) {
      return true;
    }
  }
  return false;
}

MenuItem Item(const std::string& id, bool enabled = true) {
  MenuItem item;
  item.id = id;
  item.label = id;
  item.enabled = enabled;
  return item;
}

MenuSpec SampleMenu() {
  MenuSpec menu;
  menu.x = 50;
  menu.y = 60;
  MenuItem parent = Item("parent");
  parent.submenu = {Item("child"), Item("off", false)};
  MenuItem separator;
  separator.separator = true;
  menu.items = {Item("a"), Item("disabled", false), separator, parent};
  return menu;
}

DialogSpec SampleDialog(bool field = false) {
  DialogSpec dialog;
  dialog.title = "Title";
  dialog.body = "Body";
  DialogButton cancel;
  cancel.id = "cancel";
  cancel.label = "Cancel";
  DialogButton ok;
  ok.id = "ok";
  ok.label = "OK";
  ok.is_default = true;
  dialog.buttons = {cancel, ok};
  if (field) {
    dialog.field = DialogField{"start", true, ""};
  }
  return dialog;
}

std::string Choose(uint32_t id, const std::string& item) {
  return "{\"v\":1,\"type\":\"choose\",\"id\":" + std::to_string(id) +
         ",\"item\":\"" + item + "\"}";
}
std::string Button(uint32_t id,
                   const std::string& button,
                   const char* text = nullptr) {
  return "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
         ",\"button\":\"" + button + "\"" +
         (text ? std::string(",\"text\":\"") + text + "\"" : "") + "}";
}
std::string Dismiss(uint32_t id, const std::string& reason) {
  return "{\"v\":1,\"type\":\"dismiss\",\"id\":" + std::to_string(id) +
         ",\"reason\":\"" + reason + "\"}";
}
std::string NoticeClosed(uint32_t id, const std::string& reason) {
  return "{\"v\":1,\"type\":\"notice_closed\",\"id\":" + std::to_string(id) +
         ",\"reason\":\"" + reason + "\"}";
}

// Collects what a callback was told.
struct Answers {
  std::vector<OverlayResult> results;
  OverlayCallback Callback() {
    return [this](const OverlayResult& result) { results.push_back(result); };
  }
  size_t count() const { return results.size(); }
  const OverlayResult& last() const { return results.back(); }
};

class OverlayManagerTest : public testing::Test {
 protected:
  OverlayManagerTest() : manager_(&port_) {
    manager_.SetContentArea(kShell, {260, 40, 740, 560});
    manager_.OnOverlayReady(kShell);
  }
  // The posts since the last call.
  std::vector<std::string> TakePosts() {
    std::vector<std::string> out;
    out.reserve(port_.posts.size());
    for (const auto& post : port_.posts) {
      out.push_back(post.json);
    }
    port_.posts.clear();
    return out;
  }

  FakeOverlayPort port_;
  OverlayManager manager_;
  Answers answers_;
};

// --- menus --------------------------------------------------------------

TEST_F(OverlayManagerTest, AMenuShowsOverTheWholeAreaWithTheKeyboard) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  ASSERT_NE(id, 0u);
  ASSERT_EQ(port_.shows.size(), 1u);
  EXPECT_EQ(port_.shows[0].shell, kShell);
  EXPECT_EQ(port_.shows[0].rect, kFull);
  EXPECT_TRUE(port_.shows[0].focus);
  const std::vector<std::string> posts = TakePosts();
  ASSERT_FALSE(posts.empty());
  EXPECT_TRUE(Has(posts, MakeOverlayOpenMenu(id, SampleMenu())));
  EXPECT_TRUE(manager_.MenuOpen(kShell));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(manager_.DialogOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

TEST_F(OverlayManagerTest, AChosenItemIsAnsweredOnceAndTheOverlayHides) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id, "a"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kChosen);
  EXPECT_EQ(answers_.last().id, "a");
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  // A second answer for the same item does nothing.
  manager_.OnOverlayMessage(kShell, Choose(id, "a"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_EQ(answers_.count(), 1u);
  EXPECT_EQ(port_.hides.size(), 1u);
}

TEST_F(OverlayManagerTest, ASubmenuItemCanBeChosen) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id, "child"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().id, "child");
}

TEST_F(OverlayManagerTest, ItemsThatCannotBeChosenAreIgnored) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  for (const char* item : {"disabled", "off", "parent", "nothing", ""}) {
    manager_.OnOverlayMessage(kShell, Choose(id, item));
  }
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
}

TEST_F(OverlayManagerTest, AnAnswerForAnotherIdOrShellOrKindIsIgnored) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id + 1, "a"));
  manager_.OnOverlayMessage(kOther, Choose(id, "a"));
  manager_.OnOverlayMessage(kShell, Button(id, "ok"));
  manager_.OnOverlayMessage(kShell, "not json");
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
}

// What Chromium shows over the shell closes before a modal
// item opens; an item that is refused (a dialog is up, an empty menu) opens
// nothing, and so closes nothing either. A Linux choice.
TEST_F(OverlayManagerTest, OnlyAModalItemThatOpensSaysSoFirst) {
  std::vector<std::string> said;
  manager_.SetModalOpeningHandler([&](phi_framework::ShellId shell) {
    said.push_back(std::to_string(shell) + " at " +
                   std::to_string(port_.posts.size()));
  });
  manager_.OpenMenu(kShell, MenuSpec(), answers_.Callback());
  EXPECT_TRUE(said.empty());
  const size_t posts = port_.posts.size();
  manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  ASSERT_EQ(1u, said.size());
  EXPECT_EQ(std::to_string(kShell) + " at " + std::to_string(posts), said[0]);
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OpenInputPanel(kShell, InputPanelSpec(), answers_.Callback());
  manager_.OpenDownloads(kShell, DownloadsPanelSpec(), answers_.Callback());
  manager_.OpenExtensions(kShell, ExtensionsPanelSpec(), answers_.Callback());
  EXPECT_EQ(1u, said.size());  // All refused under the dialog.
}

// Who keeps something open under the overlay hears when its modal item opened
// and when none is left, once each: not when one item replaces another, not
// for a refused one, not for what is not modal.
TEST_F(OverlayManagerTest, SaysWhenAModalItemIsOpenAndWhenNoneIsLeft) {
  std::vector<std::string> said;
  manager_.SetModalChangedHandler([&](phi_framework::ShellId shell, bool open) {
    EXPECT_EQ(open, manager_.ModalOpen(shell));
    said.push_back(std::to_string(shell) + (open ? " open" : " closed"));
  });
  const std::string shell = std::to_string(kShell);
  manager_.OpenMenu(kShell, MenuSpec(), answers_.Callback());
  manager_.ShowNotice(kShell, NoticeSpec());
  EXPECT_TRUE(said.empty());
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  EXPECT_EQ(std::vector<std::string>({shell + " open"}), said);
  const uint32_t id =
      manager_.OpenInputPanel(kShell, InputPanelSpec(), answers_.Callback());
  EXPECT_EQ(1u, said.size());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_EQ(std::vector<std::string>({shell + " open", shell + " closed"}),
            said);
}

// A choice whose callback opens the next item leaves no gap between the two.
TEST_F(OverlayManagerTest, AnItemOpenedByTheLastOnesAnswerIsNoChange) {
  std::vector<bool> said;
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), [&](const OverlayResult&) {
        manager_.OpenInputPanel(kShell, InputPanelSpec(), answers_.Callback());
      });
  manager_.SetModalChangedHandler(
      [&](phi_framework::ShellId, bool open) { said.push_back(open); });
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  EXPECT_TRUE(said.empty());
}

TEST_F(OverlayManagerTest, AResizeDoesNotDismissADialog) {
  Answers answers;
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "resize"));
  EXPECT_EQ(answers.count(), 0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
}

TEST_F(OverlayManagerTest, AClickOutsideAndEscapeDismissAMenu) {
  for (const auto& [reason, expected] :
       std::vector<std::pair<std::string, DismissReason>>{
           {"outside", DismissReason::kOutsideClick},
           {"escape", DismissReason::kEscape},
           {"resize", DismissReason::kResize}}) {
    Answers answers;
    const uint32_t id =
        manager_.OpenMenu(kShell, SampleMenu(), answers.Callback());
    manager_.OnOverlayMessage(kShell, Dismiss(id, reason));
    ASSERT_EQ(answers.count(), 1u) << reason;
    EXPECT_EQ(answers.last().kind, OverlayResult::Kind::kDismissed);
    EXPECT_EQ(answers.last().reason, expected);
    EXPECT_FALSE(manager_.ModalOpen(kShell));
  }
  EXPECT_EQ(port_.hides.size(), 3u);
}

TEST_F(OverlayManagerTest, ADismissWithAnUnknownReasonIsIgnored) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "whatever"));
  EXPECT_EQ(answers_.count(), 0u);
}

TEST_F(OverlayManagerTest, AnEmptyMenuIsRefused) {
  EXPECT_EQ(manager_.OpenMenu(kShell, MenuSpec{}, answers_.Callback()), 0u);
  EXPECT_TRUE(port_.shows.empty());
  EXPECT_EQ(answers_.count(), 0u);
}

TEST_F(OverlayManagerTest, AMenuTheHostCannotShowIsRefusedAndLeavesNothing) {
  port_.show_result = false;
  EXPECT_EQ(manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback()), 0u);
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  EXPECT_TRUE(TakePosts().empty());
}

TEST_F(OverlayManagerTest, ANewMenuReplacesTheOpenOneOnce) {
  Answers first;
  Answers second;
  const uint32_t a = manager_.OpenMenu(kShell, SampleMenu(), first.Callback());
  TakePosts();
  const uint32_t b = manager_.OpenMenu(kShell, SampleMenu(), second.Callback());
  ASSERT_NE(b, a);
  ASSERT_EQ(first.count(), 1u);
  EXPECT_EQ(first.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(first.last().reason, DismissReason::kReplaced);
  EXPECT_EQ(second.count(), 0u);
  EXPECT_EQ(TakePosts(),
            (std::vector<std::string>{MakeOverlayOpenMenu(b, SampleMenu())}));
  EXPECT_TRUE(port_.hides.empty());  // It stayed up: no flicker.
  // The old id is dead, the new one answers.
  manager_.OnOverlayMessage(kShell, Choose(a, "a"));
  EXPECT_EQ(first.count(), 1u);
  manager_.OnOverlayMessage(kShell, Choose(b, "a"));
  EXPECT_EQ(second.count(), 1u);
}

// --- dialogs ------------------------------------------------------------

TEST_F(OverlayManagerTest, ADialogIsModalAndShowsOverTheWholeArea) {
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  ASSERT_NE(id, 0u);
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayOpenDialog(id, SampleDialog())));
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(manager_.MenuOpen(kShell));
}

TEST_F(OverlayManagerTest, AButtonAnswersTheDialogOnce) {
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "ok"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kButton);
  EXPECT_EQ(answers_.last().id, "ok");
  EXPECT_EQ(answers_.last().text, "");
  EXPECT_FALSE(manager_.DialogOpen(kShell));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.OnOverlayMessage(kShell, Button(id, "cancel"));
  EXPECT_EQ(answers_.count(), 1u);
}

TEST_F(OverlayManagerTest, TheFieldsTextComesBackOnlyForADialogWithAField) {
  const uint32_t with =
      manager_.OpenDialog(kShell, SampleDialog(true), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(with, "ok", "typed"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().text, "typed");

  Answers plain;
  const uint32_t without =
      manager_.OpenDialog(kShell, SampleDialog(), plain.Callback());
  manager_.OnOverlayMessage(kShell, Button(without, "ok", "injected"));
  ASSERT_EQ(plain.count(), 1u);
  EXPECT_EQ(plain.last().text, "");
}

// The checkbox's state comes back with whichever button answers, as a
// field's text does; a dialog without one gets false whatever the page sent.
TEST_F(OverlayManagerTest, TheCheckboxComesBackOnlyForADialogWithOne) {
  DialogSpec boxed = SampleDialog();
  boxed.checkbox = DialogCheckbox{"Do not ask again"};
  const uint32_t with =
      manager_.OpenDialog(kShell, std::move(boxed), answers_.Callback());
  manager_.OnOverlayMessage(
      kShell, "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(with) +
                  ",\"button\":\"cancel\",\"checked\":true}");
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().id, "cancel");
  EXPECT_TRUE(answers_.last().checked);

  Answers plain;
  const uint32_t without =
      manager_.OpenDialog(kShell, SampleDialog(), plain.Callback());
  manager_.OnOverlayMessage(
      kShell, "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(without) +
                  ",\"button\":\"ok\",\"checked\":true}");
  ASSERT_EQ(plain.count(), 1u);
  EXPECT_FALSE(plain.last().checked);
}

TEST_F(OverlayManagerTest, AButtonTheDialogDoesNotHaveIsIgnored) {
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "delete"));
  manager_.OnOverlayMessage(kShell, Choose(id, "ok"));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
}

TEST_F(OverlayManagerTest, EscapeCancelsADialogAndAClickOutsideDoesNot) {
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kEscape);
}

TEST_F(OverlayManagerTest, TheCallerClosesItsOwnDialogOnly) {
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  TakePosts();
  manager_.CloseDialog(kShell, id + 1);  // Not this dialog.
  manager_.CloseDialog(kShell + 1, id);  // Not this shell.
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
  manager_.CloseDialog(kShell, id);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kClosed);
  EXPECT_FALSE(manager_.DialogOpen(kShell));
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayClose(id)));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.CloseDialog(kShell, id);  // Once.
  EXPECT_EQ(answers_.count(), 1u);
}

TEST_F(OverlayManagerTest, CloseDialogLeavesAMenuOpen) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.CloseDialog(kShell, id);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

TEST_F(OverlayManagerTest, WhileADialogIsOpenNothingElseModalOpens) {
  Answers dialog;
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), dialog.Callback());
  Answers other;
  EXPECT_EQ(manager_.OpenMenu(kShell, SampleMenu(), other.Callback()), 0u);
  EXPECT_EQ(manager_.OpenDialog(kShell, SampleDialog(), other.Callback()), 0u);
  EXPECT_EQ(other.count(), 0u);
  EXPECT_EQ(dialog.count(), 0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  // The refused ones did not disturb the dialog's id.
  manager_.OnOverlayMessage(kShell, Button(id, "ok"));
  EXPECT_EQ(dialog.count(), 1u);
}

TEST_F(OverlayManagerTest, ADialogReplacesAnOpenMenu) {
  Answers menu;
  manager_.OpenMenu(kShell, SampleMenu(), menu.Callback());
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  ASSERT_NE(id, 0u);
  ASSERT_EQ(menu.count(), 1u);
  EXPECT_EQ(menu.last().reason, DismissReason::kReplaced);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
}

TEST_F(OverlayManagerTest, ADialogRequestedByAMenuItemOpensAfterTheMenuClosed) {
  bool menu_open_in_callback = true;
  bool dialog_in_callback_refused = true;
  uint32_t dialog_id = 0;
  const uint32_t menu_id =
      manager_.OpenMenu(kShell, SampleMenu(), [&](const OverlayResult& result) {
        EXPECT_EQ(result.id, "a");
        menu_open_in_callback = manager_.MenuOpen(kShell);
        dialog_id =
            manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
        dialog_in_callback_refused = dialog_id == 0;
      });
  TakePosts();
  manager_.OnOverlayMessage(kShell, Choose(menu_id, "a"));
  EXPECT_FALSE(menu_open_in_callback);
  EXPECT_FALSE(dialog_in_callback_refused);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  // The overlay stays up between the two and shows the dialog.
  EXPECT_TRUE(port_.hides.empty());
  EXPECT_EQ(TakePosts(), (std::vector<std::string>{MakeOverlayOpenDialog(
                             dialog_id, SampleDialog())}));
  manager_.OnOverlayMessage(kShell, Button(dialog_id, "ok"));
  EXPECT_EQ(answers_.count(), 1u);
}

// --- closing for other reasons ------------------------------------------

TEST_F(OverlayManagerTest, LosingTheActivationClosesAMenuButNotADialog) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnShellDeactivated(kOther);  // Another Phi window: nothing.
  EXPECT_EQ(answers_.count(), 0u);
  manager_.OnShellDeactivated(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kDeactivated);
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.OnOverlayMessage(kShell, Choose(id, "a"));
  EXPECT_EQ(answers_.count(), 1u);

  Answers dialog;
  manager_.OpenDialog(kShell, SampleDialog(), dialog.Callback());
  manager_.OnShellDeactivated(kShell);
  EXPECT_EQ(dialog.count(), 0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
}

TEST_F(OverlayManagerTest, ASpaceSwitchClosesAMenuButNotADialog) {
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnSpaceSwitched(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kSpaceSwitch);
  Answers dialog;
  manager_.OpenDialog(kShell, SampleDialog(), dialog.Callback());
  manager_.OnSpaceSwitched(kShell);
  EXPECT_EQ(dialog.count(), 0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
}

TEST_F(OverlayManagerTest, AShortcutClosesAMenuButNotADialog) {
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnShortcut(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kKey);
  Answers dialog;
  manager_.OpenDialog(kShell, SampleDialog(), dialog.Callback());
  manager_.OnShortcut(kShell);
  EXPECT_EQ(dialog.count(), 0u);
}

TEST_F(OverlayManagerTest, TheShellClosingDismissesWhatIsOpenWithoutHiding) {
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedShellClosing);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kWindowClosing);
  EXPECT_TRUE(port_.hides.empty());  // The framework hid it already.
  manager_.OnOverlayMessage(kShell, Button(id, "ok"));
  manager_.OnShellGone(kShell);
  EXPECT_EQ(answers_.count(), 1u);  // Exactly once.
}

TEST_F(OverlayManagerTest, AForcedCloseDismissesWhatIsLeft) {
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnShellGone(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kWindowClosing);
  manager_.OnShellGone(kShell);
  EXPECT_EQ(answers_.count(), 1u);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

TEST_F(OverlayManagerTest, APageReloadDismissesEverythingAndWaitsForReady) {
  Answers notice;
  manager_.ShowNotice(kShell, {"hello", 0}, notice.Callback());
  const uint32_t id =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedPageReloaded);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kPageReloaded);
  ASSERT_EQ(notice.count(), 1u);
  EXPECT_EQ(notice.last().reason, DismissReason::kPageReloaded);
  EXPECT_EQ(manager_.NoticeCount(kShell), 0u);
  manager_.OnOverlayMessage(kShell, Button(id, "ok"));
  EXPECT_EQ(answers_.count(), 1u);
  // Not ready any more: a new one waits for the page and then shows.
  port_.shows.clear();
  TakePosts();
  Answers again;
  const uint32_t next =
      manager_.OpenMenu(kShell, SampleMenu(), again.Callback());
  ASSERT_NE(next, 0u);
  EXPECT_TRUE(port_.shows.empty());
  manager_.OnOverlayReady(kShell);
  ASSERT_EQ(port_.shows.size(), 1u);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayOpenMenu(next, SampleMenu())));
}

TEST_F(OverlayManagerTest, AnItemOpenedBeforeThePageIsReadyShowsWhenItIs) {
  FakeOverlayPort port;
  OverlayManager manager(&port);
  const uint32_t id =
      manager.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  ASSERT_NE(id, 0u);
  EXPECT_TRUE(port.shows.empty());
  EXPECT_TRUE(port.posts.empty());
  EXPECT_TRUE(manager.DialogOpen(kShell));
  manager.OnOverlayReady(kShell);
  ASSERT_EQ(port.shows.size(), 1u);
  EXPECT_EQ(port.shows[0].rect, kFull);
  EXPECT_TRUE(port.shows[0].focus);
  ASSERT_FALSE(port.posts.empty());
  EXPECT_EQ(port.posts.back().json, MakeOverlayOpenDialog(id, SampleDialog()));
}

// The page can be ready before the Phi window has a client area: the host then
// refuses the rectangle. What waits is kept and shown when the content area
// arrives (found on the real binary: the store notice was lost).
TEST_F(OverlayManagerTest, AnItemTheHostRefusesAtReadyIsKeptUntilItCanShow) {
  FakeOverlayPort port;
  OverlayManager manager(&port);
  const uint32_t id =
      manager.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  port.show_result = false;
  manager.OnOverlayReady(kShell);
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager.DialogOpen(kShell));
  port.show_result = true;
  manager.SetContentArea(kShell, {260, 40, 740, 560});
  ASSERT_FALSE(port.shows.empty());
  EXPECT_TRUE(port.shows.back().focus);
  EXPECT_EQ(port.posts.back().json, MakeOverlayOpenDialog(id, SampleDialog()));
}

// A modal item shown before its Phi window was the active one did not get the
// keyboard (rule 30); the activation asks again.
TEST_F(OverlayManagerTest, ActivatingTheWindowGivesAModalItemTheKeyboardAgain) {
  manager_.OpenDialog(kShell, SampleDialog(), {});
  const size_t shows = port_.shows.size();
  manager_.OnShellActivated(kOther);  // Another window: nothing.
  EXPECT_EQ(port_.shows.size(), shows);
  manager_.OnShellActivated(kShell);
  ASSERT_EQ(port_.shows.size(), shows + 1);
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlayManagerTest, ActivatingAWindowWithNoModalItemDoesNothing) {
  manager_.ShowNotice(kShell, {"n", 0}, {});
  const size_t shows = port_.shows.size();
  manager_.OnShellActivated(kShell);
  EXPECT_EQ(port_.shows.size(), shows);
}

TEST_F(OverlayManagerTest, TwoPhiWindowsDoNotInterfere) {
  manager_.OnOverlayReady(kOther);
  Answers a;
  Answers b;
  const uint32_t ida =
      manager_.OpenDialog(kShell, SampleDialog(), a.Callback());
  const uint32_t idb = manager_.OpenMenu(kOther, SampleMenu(), b.Callback());
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  EXPECT_TRUE(manager_.MenuOpen(kOther));
  manager_.OnShellDeactivated(kOther);
  EXPECT_EQ(b.count(), 1u);
  EXPECT_EQ(a.count(), 0u);
  manager_.OnOverlayMessage(kShell, Choose(idb, "a"));  // idb is not shell 1's.
  manager_.OnOverlayMessage(kShell, Button(ida, "ok"));
  EXPECT_EQ(a.count(), 1u);
}

// --- notices ------------------------------------------------------------

TEST_F(OverlayManagerTest, ANoticeShowsInItsOwnCornerWithoutTheKeyboard) {
  const uint32_t id =
      manager_.ShowNotice(kShell, {"Saved", 4000}, answers_.Callback());
  ASSERT_NE(id, 0u);
  ASSERT_EQ(port_.shows.size(), 1u);
  // The top right of the content area (260, 40, 740 x 560 -> right edge 1000).
  const OverlayRect rect{
      1000 - OverlayManager::kNoticeWidth - OverlayManager::kNoticeMargin,
      40 + OverlayManager::kNoticeMargin, OverlayManager::kNoticeWidth,
      OverlayManager::kNoticeHeight};
  EXPECT_EQ(port_.shows[0].rect, rect);
  EXPECT_FALSE(port_.shows[0].focus);
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(
      Has(posts, MakeOverlayOpenNotice(id, {"Saved", 4000}, rect.x, rect.y)));
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(rect.x, rect.y)));
}

TEST_F(OverlayManagerTest, TheNoticesCloseButtonAndTimeoutEndItAndHide) {
  const uint32_t id =
      manager_.ShowNotice(kShell, {"Saved", 4000}, answers_.Callback());
  manager_.OnOverlayMessage(kShell, NoticeClosed(id, "timeout"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kTimeout);
  EXPECT_EQ(manager_.NoticeCount(kShell), 0u);
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.OnOverlayMessage(kShell, NoticeClosed(id, "button"));
  EXPECT_EQ(answers_.count(), 1u);

  Answers by_button;
  const uint32_t second =
      manager_.ShowNotice(kShell, {"x", 0}, by_button.Callback());
  manager_.OnOverlayMessage(kShell, NoticeClosed(second, "button"));
  EXPECT_EQ(by_button.last().reason, DismissReason::kCloseButton);
}

TEST_F(OverlayManagerTest, ANoticesActionButtonEndsItAndSaysSo) {
  const uint32_t id = manager_.ShowNotice(
      kShell, {"Saved", 3000, "View Archive"}, answers_.Callback());
  manager_.OnOverlayMessage(kShell, NoticeClosed(id, "action"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kButton);
  EXPECT_EQ(answers_.last().id, "action");
  EXPECT_EQ(manager_.NoticeCount(kShell), 0u);
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.OnOverlayMessage(kShell, NoticeClosed(id, "action"));
  EXPECT_EQ(answers_.count(), 1u);
}

TEST_F(OverlayManagerTest, ANoticeWithNoActionTakesNoActionAnswer) {
  const uint32_t id =
      manager_.ShowNotice(kShell, {"Saved", 0}, answers_.Callback());
  manager_.OnOverlayMessage(kShell, NoticeClosed(id, "action"));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
}

TEST_F(OverlayManagerTest, TheCallerCanCloseANotice) {
  const uint32_t id =
      manager_.ShowNotice(kShell, {"x", 0}, answers_.Callback());
  manager_.CloseNotice(kShell, id + 5);  // Unknown: nothing.
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
  manager_.CloseNotice(kShell, id);
  EXPECT_EQ(manager_.NoticeCount(kShell), 0u);
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_EQ(answers_.count(), 1u);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayClose(id)));
}

TEST_F(OverlayManagerTest, ANoticeDoesNotBlockMoreThanItsOwnStrip) {
  manager_.ShowNotice(kShell, {"x", 0}, {});
  EXPECT_NE(port_.shows.back().rect, kFull);
  manager_.OnShellDeactivated(kShell);  // Notices are not menus.
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
  manager_.OnSpaceSwitched(kShell);
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
}

TEST_F(OverlayManagerTest, ANoticeStaysUnderAModalItemAndComesBackAfterIt) {
  const uint32_t notice = manager_.ShowNotice(kShell, {"n", 0}, {});
  const OverlayRect strip = port_.shows.back().rect;
  const uint32_t menu =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  // The page now starts at the window corner, and still places the notice.
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayLayout(0, 0)));
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);

  // Hidden before it grew (AModalOverANoticeHidesTheQuietOverlayFirst).
  EXPECT_EQ(port_.hides.size(), 1u);
  manager_.OnOverlayMessage(kShell, Dismiss(menu, "outside"));
  // The keyboard goes back (Hide), the strip stays (a quiet Show).
  EXPECT_EQ(port_.hides.size(), 2u);
  EXPECT_EQ(port_.shows.back().rect, strip);
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayLayout(strip.x, strip.y)));
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
  manager_.OnOverlayMessage(kShell, NoticeClosed(notice, "button"));
  EXPECT_EQ(port_.hides.size(), 3u);
}

TEST_F(OverlayManagerTest, TheStripFollowsTheContentAreaWhileOnlyNoticesAreUp) {
  manager_.ShowNotice(kShell, {"x", 0}, {});
  manager_.SetContentArea(kShell, {260, 40, 500, 400});
  EXPECT_EQ(port_.shows.back().rect.x,
            760 - OverlayManager::kNoticeWidth - OverlayManager::kNoticeMargin);
  const size_t shows = port_.shows.size();
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.SetContentArea(kShell, {260, 40, 400, 300});
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.size(), shows + 1);  // Only the menu's own show.
}

TEST_F(OverlayManagerTest, ANoticeTheHostCannotShowIsRefused) {
  port_.show_result = false;
  EXPECT_EQ(manager_.ShowNotice(kShell, {"x", 0}, answers_.Callback()), 0u);
  EXPECT_EQ(manager_.NoticeCount(kShell), 0u);
}

TEST_F(OverlayManagerTest, TheContentAreaIsWhatWasGiven) {
  EXPECT_EQ(manager_.ContentArea(kShell), (OverlayRect{260, 40, 740, 560}));
  EXPECT_EQ(manager_.ContentArea(kOther), OverlayRect());
}

TEST_F(OverlayManagerTest, WithoutAContentAreaTheStripIsAtTheCorner) {
  FakeOverlayPort port;
  OverlayManager manager(&port);
  manager.OnOverlayReady(kShell);
  manager.ShowNotice(kShell, {"x", 0}, {});
  ASSERT_EQ(port.shows.size(), 1u);
  EXPECT_EQ(port.shows[0].rect.x, 0);
  EXPECT_EQ(port.shows[0].rect.y, 0);
  EXPECT_GT(port.shows[0].rect.width, 0);
}

// --- the address bar's input panel ----------------------------------------

InputPanelSpec SamplePanel() {
  InputPanelSpec panel;
  panel.text = "phi://settings";
  panel.placeholder = "Search or Enter URL";
  panel.x = 270;
  panel.y = 80;
  panel.width = 460;
  return panel;
}

TEST_F(OverlayManagerTest, AnInputPanelIsModalAndPostsItsSpec) {
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
  EXPECT_FALSE(manager_.MenuOpen(kShell));
  ASSERT_FALSE(port_.shows.empty());
  // The overlay is the panel's box and nothing else: a press outside it is
  // the page's (rule 43). The row is 57 high until the page says more.
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  EXPECT_TRUE(port_.shows.back().focus);
  bool posted = false;
  for (const std::string& post : TakePosts()) {
    if (post.find("\"kind\":\"input\"") != std::string::npos &&
        post.find("\"text\":\"phi://settings\"") != std::string::npos &&
        post.find("\"x\":270") != std::string::npos &&
        post.find("\"width\":460") != std::string::npos) {
      posted = true;
    }
  }
  EXPECT_TRUE(posted);
}

TEST_F(OverlayManagerTest, SubmittingAnInputPanelAnswersOnceWithTheText) {
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "submit", "example.com"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kButton);
  EXPECT_EQ(answers_.last().id, "submit");
  EXPECT_EQ(answers_.last().text, "example.com");
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.OnOverlayMessage(kShell, Button(id, "submit", "again"));
  EXPECT_EQ(answers_.count(), 1u);
}

// The caller closes its own input panel (the shown Peek it was opened
// over went), and nothing else; its callback hears kClosed.
TEST_F(OverlayManagerTest, TheCallerClosesItsOwnInputPanelOnly) {
  const uint32_t dialog =
      manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  manager_.CloseInputPanel(kShell, dialog);  // A dialog, not a panel.
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  manager_.CloseDialog(kShell, dialog);
  ASSERT_EQ(answers_.count(), 1u);
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  TakePosts();
  manager_.CloseInputPanel(kShell, id + 1);  // Not this panel.
  manager_.CloseInputPanel(kShell + 1, id);  // Not this shell.
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
  EXPECT_EQ(answers_.count(), 1u);
  manager_.CloseInputPanel(kShell, id);
  ASSERT_EQ(answers_.count(), 2u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kClosed);
  EXPECT_FALSE(manager_.InputPanelOpen(kShell));
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayClose(id)));
  manager_.CloseInputPanel(kShell, id);  // Once.
  EXPECT_EQ(answers_.count(), 2u);
}

std::string Raw(uint32_t id, const std::string& rest);

TEST_F(OverlayManagerTest, AnInputPanelClosesOnEscapeAndKey) {
  uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kEscape);
  id = manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "key"));
  ASSERT_EQ(answers_.count(), 2u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kKey);
}

TEST_F(OverlayManagerTest, APressOutsideTheInputPanelClosesIt) {
  manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOutsidePress(kOther);  // Another window: nothing.
  EXPECT_EQ(answers_.count(), 0u);
  manager_.OnOutsidePress(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kOutsideClick);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(port_.hides.empty());
  manager_.OnOutsidePress(kShell);  // Nothing is open now.
  EXPECT_EQ(answers_.count(), 1u);
}

TEST_F(OverlayManagerTest, AnOutsidePressLeavesAMenuAndADialogAlone) {
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnOutsidePress(kShell);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
  manager_.OnShortcut(kShell);
  manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  manager_.OnOutsidePress(kShell);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
}

TEST_F(OverlayManagerTest, ThePanelsHeightFromThePageResizesTheOverlay) {
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  TakePosts();
  manager_.OnOverlayMessage(kShell,
                            Raw(id, "\"type\":\"input_size\",\"height\":283"));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 283}));
  EXPECT_TRUE(port_.shows.back().focus);
  // Shrinking follows; the same height again shows nothing new.
  const size_t shows = port_.shows.size();
  manager_.OnOverlayMessage(kShell,
                            Raw(id, "\"type\":\"input_size\",\"height\":283"));
  EXPECT_EQ(port_.shows.size(), shows);
  manager_.OnOverlayMessage(kShell,
                            Raw(id, "\"type\":\"input_size\",\"height\":101"));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 101}));
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
}

TEST_F(OverlayManagerTest, ASizeOfAnotherIdOrANonPositiveHeightIsIgnored) {
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(
      kShell, Raw(id + 1, "\"type\":\"input_size\",\"height\":200"));
  manager_.OnOverlayMessage(kShell,
                            Raw(id, "\"type\":\"input_size\",\"height\":0"));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  MenuSpec menu;
  menu.items.push_back(Item("a"));
  const uint32_t menu_id = manager_.OpenMenu(kShell, menu, {});
  manager_.OnOverlayMessage(
      kShell, Raw(menu_id, "\"type\":\"input_size\",\"height\":200"));
  EXPECT_EQ(port_.shows.back().rect, kFull);
}

TEST_F(OverlayManagerTest, ActivatingTheWindowKeepsThePanelsRectangle) {
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  manager_.OnShellActivated(kShell);
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlayManagerTest, ThePageIsToldWhereThePanelsOverlayStarts) {
  manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  bool layout = false;
  for (const std::string& post : TakePosts()) {
    layout |= post == MakeOverlayLayout(220, 50);
  }
  EXPECT_TRUE(layout);
}

// Mac's shadow (OmniBoxViewController.swift:33-38): blur 50, offset 20 down.
// It reaches 50 to the sides, 50 - 20 above and 50 + 20 below the box.
const OverlayMargin kShadowMargin{50, 30, 50, 70};

TEST_F(OverlayManagerTest, TheInputPanelIsShownWithRoomForItsShadow) {
  manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  ASSERT_FALSE(port_.shows.empty());
  // The rectangle is still the panel's box; the margin was set before it.
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  EXPECT_EQ(port_.shows.back().margin, kShadowMargin);
}

TEST_F(OverlayManagerTest, EveryCallCarriesThePanelsMargin) {
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(kShell,
                            Raw(id, "\"type\":\"input_size\",\"height\":283"));
  manager_.OnShellActivated(kShell);
  // Every call carries it (rule 52): the panel's shadow, whatever the height.
  ASSERT_FALSE(port_.shows.empty());
  for (const auto& call : port_.shows) {
    EXPECT_EQ(call.margin, kShadowMargin);
  }
}

TEST_F(OverlayManagerTest, NearTheWindowEdgeThePageOriginIsNegative) {
  // Panel 8 from the left and 20 from the top: the window is not cut (the
  // framework, overlay_host.cc:76-80), so the page starts at the box less
  // the whole margin and the box is at (50, 30) in it (rule 45).
  InputPanelSpec panel = SamplePanel();
  panel.x = 8;
  panel.y = 20;
  manager_.OpenInputPanel(kShell, panel, answers_.Callback());
  bool layout = false;
  for (const std::string& post : TakePosts()) {
    layout |= post == MakeOverlayLayout(-42, -10);
  }
  EXPECT_TRUE(layout);
}

TEST_F(OverlayManagerTest, AMenuAndANoticeAfterThePanelHaveNoMargin) {
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  manager_.OpenMenu(kShell, SampleMenu(), {});
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  EXPECT_EQ(port_.shows.back().margin, kShadowMargin);
  manager_.OpenDialog(kShell, SampleDialog(), {});
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
}

TEST_F(OverlayManagerTest, ANoticeAfterThePanelClosedHasNoMargin) {
  manager_.ShowNotice(kShell, {"n", 0}, {});
  const uint32_t id = manager_.OpenInputPanel(kShell, SamplePanel(), {});
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
}

// A notice is a strip and not modal: a press outside it is not its business.
TEST_F(OverlayManagerTest, AnOutsidePressLeavesANoticeAlone) {
  manager_.ShowNotice(kShell, {"n", 0}, answers_.Callback());
  manager_.OnOutsidePress(kShell);
  EXPECT_EQ(manager_.NoticeCount(kShell), 1u);
  EXPECT_EQ(answers_.count(), 0u);
}

TEST_F(OverlayManagerTest,
       AnInputPanelClosesOnDeactivationSpaceTabAndShortcut) {
  const struct {
    void (*close)(OverlayManager&);
    DismissReason reason;
  } cases[] = {
      {[](OverlayManager& m) { m.OnShellDeactivated(kShell); },
       DismissReason::kDeactivated},
      {[](OverlayManager& m) { m.OnSpaceSwitched(kShell); },
       DismissReason::kSpaceSwitch},
      {[](OverlayManager& m) { m.OnFocusedTabChanged(kShell); },
       DismissReason::kTabChanged},
      {[](OverlayManager& m) { m.OnShortcut(kShell); }, DismissReason::kKey},
  };
  for (const auto& c : cases) {
    Answers answers;
    manager_.OpenInputPanel(kShell, SamplePanel(), answers.Callback());
    c.close(manager_);
    ASSERT_EQ(answers.count(), 1u);
    EXPECT_EQ(answers.last().reason, c.reason);
    EXPECT_FALSE(manager_.InputPanelOpen(kShell));
  }
}

TEST_F(OverlayManagerTest, ATabChangeLeavesAMenuAndADialogAlone) {
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnFocusedTabChanged(kShell);
  EXPECT_EQ(answers_.count(), 0u);
  Answers dialog;
  manager_.OpenDialog(kShell, SampleDialog(), dialog.Callback());
  manager_.OnFocusedTabChanged(kShell);
  EXPECT_EQ(dialog.count(), 0u);
}

TEST_F(OverlayManagerTest, AnInputPanelAndTheOtherModalsReplaceEachOther) {
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  Answers panel;
  ASSERT_GT(manager_.OpenInputPanel(kShell, SamplePanel(), panel.Callback()),
            0u);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  Answers menu;
  ASSERT_GT(manager_.OpenMenu(kShell, SampleMenu(), menu.Callback()), 0u);
  ASSERT_EQ(panel.count(), 1u);
  EXPECT_EQ(panel.last().reason, DismissReason::kReplaced);
}

TEST_F(OverlayManagerTest, AnInputPanelIsRefusedWhileADialogIsOpen) {
  manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  Answers panel;
  EXPECT_EQ(manager_.OpenInputPanel(kShell, SamplePanel(), panel.Callback()),
            0u);
  EXPECT_EQ(panel.count(), 0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
}

TEST_F(OverlayManagerTest, OnlyTheSubmitButtonAnswersAnInputPanel) {
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "ok", "x"));
  manager_.OnOverlayMessage(kShell, Choose(id, "submit"));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
}

// --- the input panel's suggestions ----------------------------------------

class OmniboxRequests {
 public:
  OverlayManager::OmniboxHandler Handler() {
    return [this](phi_framework::ShellId shell, const OmniboxRequest& request) {
      shells.push_back(shell);
      requests.push_back(request);
    };
  }
  std::vector<phi_framework::ShellId> shells;
  std::vector<OmniboxRequest> requests;
};

std::string Raw(uint32_t id, const std::string& rest) {
  return "{\"v\":1,\"id\":" + std::to_string(id) + "," + rest + "}";
}

TEST_F(OverlayManagerTest, TheOpenInputPanelsQueriesGoToTheHandler) {
  OmniboxRequests got;
  const uint32_t id = manager_.OpenInputPanel(
      kShell, SamplePanel(), answers_.Callback(), {got.Handler()});
  manager_.OnOverlayMessage(kShell, Raw(id,
                                        "\"type\":\"omnibox_query\",\"text\":"
                                        "\"goo\",\"prevent_inline\":true"));
  manager_.OnOverlayMessage(kShell,
                            Raw(id, "\"type\":\"omnibox_delete\",\"line\":3"));
  manager_.OnOverlayMessage(kShell, Raw(id, "\"type\":\"omnibox_stop\""));
  ASSERT_EQ(got.requests.size(), 3u);
  EXPECT_EQ(got.shells[0], kShell);
  EXPECT_EQ(got.requests[0].kind, OmniboxRequest::Kind::kQuery);
  EXPECT_EQ(got.requests[0].text, "goo");
  EXPECT_TRUE(got.requests[0].prevent_inline);
  EXPECT_EQ(got.requests[1].kind, OmniboxRequest::Kind::kDelete);
  EXPECT_EQ(got.requests[1].line, 3);
  EXPECT_EQ(got.requests[2].kind, OmniboxRequest::Kind::kStop);
  // Asking is not answering: the panel stays open.
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

TEST_F(OverlayManagerTest, QueriesOfAnotherIdOrAMenuAreDropped) {
  OmniboxRequests got;
  const uint32_t id = manager_.OpenInputPanel(
      kShell, SamplePanel(), answers_.Callback(), {got.Handler()});
  manager_.OnOverlayMessage(
      kShell, Raw(id + 1, "\"type\":\"omnibox_query\",\"text\":\"x\""));
  MenuSpec menu;
  menu.items.push_back(Item("a"));
  const uint32_t menu_id = manager_.OpenMenu(kShell, menu, answers_.Callback());
  manager_.OnOverlayMessage(
      kShell, Raw(menu_id, "\"type\":\"omnibox_query\",\"text\":\"x\""));
  EXPECT_TRUE(got.requests.empty());
}

TEST_F(OverlayManagerTest, ResultsAreBroughtToTheOpenInputPanelOnly) {
  EXPECT_FALSE(manager_.PostOmniboxResults(kShell, "{}"));
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  TakePosts();
  EXPECT_TRUE(manager_.PostOmniboxResults(kShell, "{\"input\":\"a\"}"));
  const std::vector<std::string> posts = TakePosts();
  ASSERT_EQ(posts.size(), 1u);
  EXPECT_TRUE(JsonEq(
      "{\"v\":1,\"type\":\"omnibox_results\",\"id\":" + std::to_string(id) +
          ",\"json\":\"{\\\"input\\\":\\\"a\\\"}\"}",
      posts[0]));
  EXPECT_FALSE(manager_.PostOmniboxResults(kOther, "{}"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_FALSE(manager_.PostOmniboxResults(kShell, "{}"));
}

TEST_F(OverlayManagerTest, ASubmitCarriesTheRowAndTheSwitchToTab) {
  uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(
      kShell, Raw(id,
                  "\"type\":\"button\",\"button\":\"submit\",\"text\":\"go\","
                  "\"line\":2,\"switch_tab\":true"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().line, 2);
  EXPECT_TRUE(answers_.last().switch_tab);
  id = manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "submit", "plain"));
  EXPECT_EQ(answers_.last().line, -1);
  EXPECT_FALSE(answers_.last().switch_tab);
}

TEST_F(OverlayManagerTest, ASubmitCarriesTheKeywordAndTheSiteFlag) {
  uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(
      kShell, Raw(id,
                  "\"type\":\"button\",\"button\":\"submit\",\"text\":\"cats\","
                  "\"keyword\":\"youtube.com\""));
  EXPECT_EQ(answers_.last().keyword, "youtube.com");
  EXPECT_FALSE(answers_.last().site);
  id = manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(
      kShell,
      Raw(id,
          "\"type\":\"button\",\"button\":\"submit\",\"text\":\"bing.com\","
          "\"keyword\":\"bing.com\",\"site\":true"));
  EXPECT_TRUE(answers_.last().site);
  id = manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "submit", "plain"));
  EXPECT_EQ(answers_.last().keyword, "");
}

TEST_F(OverlayManagerTest, TheInputPanelSaysWhetherSpaceChoosesAnEngine) {
  InputPanelSpec panel = SamplePanel();
  panel.keyword_space = true;
  manager_.OpenInputPanel(kShell, panel, answers_.Callback());
  bool posted = false;
  for (const std::string& post : TakePosts()) {
    posted |= post.find("\"keyword_space\":true") != std::string::npos;
  }
  EXPECT_TRUE(posted);
}

// --- the downloads popup ----------------------------------------------------

DownloadsPanelSpec SampleDownloads() {
  DownloadsPanelSpec panel;
  panel.x = 12;
  panel.y = 52;
  panel.max_height = 400;
  panel.rows_json = "[{\"id\":3}]";
  return panel;
}

// The popup's shadow (overlay.css --menu-shadow: blur 30, 8 down): sides 30,
// above 30 - 8, below 30 + 8.
const OverlayMargin kPopupShadow{30, 22, 30, 38};

std::string Action(uint32_t id, int download, const std::string& action) {
  return Raw(id, "\"type\":\"download_action\",\"download\":" +
                     std::to_string(download) + ",\"action\":\"" + action +
                     "\"");
}

struct DownloadRequests {
  std::vector<std::string> got;
  OverlayManager::DownloadsHandler Handler() {
    return [this](phi_framework::ShellId shell, uint32_t download,
                  const std::string& action) {
      got.push_back(std::to_string(shell) + " " + std::to_string(download) +
                    " " + action);
    };
  }
};

// The overlay is the popup's box and nothing else,
// as the input panel's (rules 43, 45), so that a press outside it reaches
// what is below; Mac's popover is an NSPopover of behavior .transient
// (SidebarBottomBar.swift:274-283), whose closing press reaches the page
// (measured on a real Mac).
TEST_F(OverlayManagerTest, TheDownloadsPopupIsItsBoxWithTheKeyboard) {
  const uint32_t id =
      manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.DownloadsOpen(kShell));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(manager_.MenuOpen(kShell));
  // One row of 56 and the footer of 33 (DownloadsListView.swift:12-15,27).
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{12, 52, 340, 56 + 33}));
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, kPopupShadow);
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(12 - 30, 52 - 22)));
  EXPECT_TRUE(Has(posts, MakeOverlayOpenDownloads(id, SampleDownloads())));
  EXPECT_TRUE(JsonEq("{\"v\":1,\"type\":\"open\",\"id\":" + std::to_string(id) +
                         ",\"kind\":\"downloads\",\"x\":12,\"y\":52,"
                         "\"max_height\":400,\"json\":\"[{\\\"id\\\":3}]\"}",
                     MakeOverlayOpenDownloads(id, SampleDownloads())));
}

// The box is as high as the page draws the popup: the empty list's 120, at
// most 317 (Windows' popover), and no more than the room the client gave.
TEST_F(OverlayManagerTest, ThePopupsBoxIsAsHighAsItsRows) {
  struct Case {
    const char* rows;
    int max_height;
    int height;
  };
  const Case cases[] = {{"[]", 400, 120 + 33},
                        {"[1,2,3]", 400, 3 * 56 + 33},
                        {"[1,2,3,4,5,6,7,8]", 400, 317},
                        // Six rows (369 of content) with room to
                        // spare are the 317 the page must draw too.
                        {"[1,2,3,4,5,6]", 600, 317},
                        {"[1,2,3]", 150, 150}};
  for (const Case& c : cases) {
    DownloadsPanelSpec panel = SampleDownloads();
    panel.rows_json = c.rows;
    panel.max_height = c.max_height;
    manager_.OpenDownloads(kShell, panel, {});
    EXPECT_EQ(port_.shows.back().rect, (OverlayRect{12, 52, 340, c.height}))
        << c.rows << " " << c.max_height;
  }
}

TEST_F(OverlayManagerTest, NewRowsResizeThePopupsBox) {
  manager_.OpenDownloads(kShell, SampleDownloads(), {});
  ASSERT_TRUE(manager_.PostDownloadsRows(kShell, "[1,2,3]"));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{12, 52, 340, 3 * 56 + 33}));
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlayManagerTest, APressOutsideThePopupClosesIt) {
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  manager_.OnOutsidePress(kOther);
  EXPECT_TRUE(manager_.DownloadsOpen(kShell));
  manager_.OnOutsidePress(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kOutsideClick);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(port_.hides.empty());
}

// A Linux choice (keeps the close on a resize): the page
// no longer sees the Phi window's size (its window is the box), so the
// client closes the popup when the content area moves or resizes.
TEST_F(OverlayManagerTest, ThePopupClosesWhenTheContentAreaChanges) {
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  manager_.SetContentArea(kShell, {260, 40, 740, 560});  // the same
  EXPECT_TRUE(manager_.DownloadsOpen(kShell));
  manager_.SetContentArea(kShell, {260, 40, 700, 560});
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kResize);
}

// The toasts stay seen through the margin; only the
// box takes input.
TEST_F(OverlayManagerTest, ThePopupsMarginHoldsTheToasts) {
  manager_.SetToasts(kShell, "[1]");
  manager_.OpenDownloads(kShell, SampleDownloads(), {});
  // Box 12, 52, 340 x 89 (right 352, bottom 141). Toast 664, 520, 320 x 64
  // with its shadow: right 984 + 20 = 1004, bottom 584 + 30 = 614.
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{12, 52, 340, 89}));
  EXPECT_EQ(port_.shows.back().margin,
            (OverlayMargin{30, 22, 1004 - 352, 614 - 141}));
}

TEST_F(OverlayManagerTest, NewRowsGoToTheOpenPopupOnly) {
  EXPECT_FALSE(manager_.PostDownloadsRows(kShell, "[]"));
  const uint32_t id =
      manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  TakePosts();
  EXPECT_TRUE(manager_.PostDownloadsRows(kShell, "[{\"id\":4}]"));
  EXPECT_EQ(
      CanonicalJson(TakePosts()),
      CanonicalJson(std::vector<std::string>{"{\"v\":1,\"type\":"
                                             "\"downloads_rows\",\"id\":" +
                                             std::to_string(id) +
                                             ",\"json\":\"[{\\\"id\\\":4}]"
                                             "\"}"}));
  EXPECT_FALSE(manager_.PostDownloadsRows(kOther, "[]"));
}

TEST_F(OverlayManagerTest, RowsGivenBeforeThePageIsReadyAreTheOnesItOpensWith) {
  manager_.OnOverlayDismissed(kShell, 2);  // The page reloads: not ready.
  const uint32_t id =
      manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  EXPECT_FALSE(manager_.PostDownloadsRows(kShell, "[{\"id\":9}]"));
  TakePosts();
  manager_.OnOverlayReady(kShell);
  DownloadsPanelSpec now = SampleDownloads();
  now.rows_json = "[{\"id\":9}]";
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayOpenDownloads(id, now)));
}

TEST_F(OverlayManagerTest, ARowsActionGoesToTheHandlerAndThePopupStays) {
  DownloadRequests requests;
  const uint32_t id = manager_.OpenDownloads(
      kShell, SampleDownloads(), answers_.Callback(), {requests.Handler()});
  manager_.OnOverlayMessage(kShell, Action(id, 3, "pause"));
  manager_.OnOverlayMessage(kShell, Action(id + 100, 3, "cancel"));
  EXPECT_EQ(requests.got, (std::vector<std::string>{"1 3 pause"}));
  EXPECT_TRUE(manager_.DownloadsOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

TEST_F(OverlayManagerTest, AnActionForAMenuIsDropped) {
  DownloadRequests requests;
  // The handler can only come with a popup: the menu replaces it.
  manager_.OpenDownloads(kShell, SampleDownloads(), {}, {requests.Handler()});
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Action(id, 3, "pause"));
  EXPECT_TRUE(requests.got.empty());
}

TEST_F(OverlayManagerTest, TheFooterEndsThePopupWithItsButton) {
  const uint32_t id =
      manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "nope"));
  EXPECT_TRUE(manager_.DownloadsOpen(kShell));
  manager_.OnOverlayMessage(kShell, Button(id, "page"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kButton);
  EXPECT_EQ(answers_.last().id, "page");
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

TEST_F(OverlayManagerTest, ThePopupClosesForTheReasonsAMenuDoes) {
  struct Case {
    const char* page_reason;  // nullptr: the client's own call below
    DismissReason reason;
  };
  // A press outside and a resize are the client's now (above).
  const Case cases[] = {{"escape", DismissReason::kEscape},
                        {"key", DismissReason::kKey}};
  for (const Case& c : cases) {
    const uint32_t id =
        manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
    manager_.OnOverlayMessage(kShell, Dismiss(id, c.page_reason));
    ASSERT_FALSE(manager_.DownloadsOpen(kShell)) << c.page_reason;
    EXPECT_EQ(answers_.last().reason, c.reason) << c.page_reason;
  }
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  manager_.OnShellDeactivated(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kDeactivated);
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  manager_.OnSpaceSwitched(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kSpaceSwitch);
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  manager_.OnShortcut(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kKey);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

// The popup has its own margin: after a shown panel it is the popup's, and
// a panel after it has its own again.
TEST_F(OverlayManagerTest, ThePopupAfterTheInputPanelHasItsOwnMargin) {
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  ASSERT_EQ(port_.shows.back().margin, kShadowMargin);
  manager_.OpenDownloads(kShell, SampleDownloads(), {});
  EXPECT_EQ(port_.shows.back().margin, kPopupShadow);
  EXPECT_TRUE(port_.shows.back().focus);
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  EXPECT_EQ(port_.shows.back().margin, kShadowMargin);
}

TEST_F(OverlayManagerTest, AMenuReplacesThePopupAndADialogRefusesIt) {
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  manager_.OpenMenu(kShell, SampleMenu(), {});
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  manager_.OpenDialog(kShell, SampleDialog(), {});
  EXPECT_EQ(manager_.OpenDownloads(kShell, SampleDownloads(), {}), 0u);
}

// --- downloads toasts --------------------------------------------------------

std::string ToastClosed(uint32_t id, uint32_t download) {
  return "{\"v\":1,\"type\":\"toast_closed\",\"id\":" + std::to_string(id) +
         ",\"download\":" + std::to_string(download) +
         ",\"reason\":\"timeout\"}";
}

std::string ToastClosedBecause(uint32_t id,
                               uint32_t download,
                               const char* reason) {
  return "{\"v\":1,\"type\":\"toast_closed\",\"id\":" + std::to_string(id) +
         ",\"download\":" + std::to_string(download) + ",\"reason\":\"" +
         reason + "\"}";
}

// Collects what the toast handler was told.
struct ToastsClosed {
  std::vector<std::pair<phi_framework::ShellId, uint32_t>> calls;
  OverlayManager::ToastHandler Handler() {
    return [this](phi_framework::ShellId shell, uint32_t download) {
      calls.emplace_back(shell, download);
    };
  }
};

std::string OpenToasts(uint32_t id, const std::string& rows, int x, int y) {
  DownloadsPanelSpec stack;
  stack.x = x;
  stack.y = y;
  stack.rows_json = rows;
  return MakeOverlayOpenToasts(id, stack);
}

// The id of the last "toasts" item posted, 0 for none.
uint32_t ToastsId(const std::vector<std::string>& posts) {
  uint32_t id = 0;
  for (const std::string& post : posts) {
    if (post.find("\"kind\":\"toasts\"") != std::string::npos) {
      id = OverlayId(post);
    }
  }
  return id;
}

// Bottom right of the content area, 320
// wide, 16 from its edges (Mac LivingDownloadsListView.swift:252,
// OverlayToastContainer.swift:82,146-158), 64 high (padding 12 around a
// 40 icon, LivingDownloadsListView.swift:335-337,360-361). Not modal: no
// keyboard, only its own rectangle takes input.
TEST_F(OverlayManagerTest, AToastShowsAtTheBottomRightWithoutTheKeyboard) {
  manager_.SetToasts(kShell, "[1]");
  ASSERT_EQ(port_.shows.size(), 1u);
  // The content area 260, 40, 740 x 560: right edge 1000, bottom 600.
  const OverlayRect rect{1000 - 16 - 320, 600 - 16 - 64, 320, 64};
  EXPECT_EQ(port_.shows[0].rect, rect);
  EXPECT_FALSE(port_.shows[0].focus);
  EXPECT_EQ(port_.shows[0].margin, OverlayManager::kToastMargin);
  EXPECT_EQ(manager_.ToastCount(kShell), 1u);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  const std::vector<std::string> posts = TakePosts();
  const uint32_t id = ToastsId(posts);
  ASSERT_NE(id, 0u);
  EXPECT_TRUE(Has(posts, OpenToasts(id, "[1]", rect.x, rect.y)));
  // Rule 45: the rectangle's top left is at the margin's in the page.
  EXPECT_TRUE(
      Has(posts, MakeOverlayLayout(rect.x - OverlayManager::kToastMargin.left,
                                   rect.y - OverlayManager::kToastMargin.top)));
}

// Stacked 8 apart (LivingDownloadsListView.swift:252), growing
// upwards from the corner; the same item takes the new rows.
TEST_F(OverlayManagerTest, MoreToastsStackUpwardsInTheSameItem) {
  manager_.SetToasts(kShell, "[1]");
  const uint32_t id = ToastsId(TakePosts());
  manager_.SetToasts(kShell, "[1,2]");
  const OverlayRect rect{664, 600 - 16 - 136, 320, 136};
  EXPECT_EQ(port_.shows.back().rect, rect);
  EXPECT_FALSE(port_.shows.back().focus);
  const std::vector<std::string> posts = TakePosts();
  EXPECT_EQ(ToastsId(posts), id);
  EXPECT_TRUE(Has(posts, OpenToasts(id, "[1,2]", rect.x, rect.y)));
  // The same rows again post nothing.
  manager_.SetToasts(kShell, "[1,2]");
  EXPECT_TRUE(TakePosts().empty());
}

TEST_F(OverlayManagerTest, NoToastsLeftClosesTheItemAndHides) {
  manager_.SetToasts(kShell, "[1]");
  const uint32_t id = ToastsId(TakePosts());
  manager_.SetToasts(kShell, "[]");
  EXPECT_EQ(manager_.ToastCount(kShell), 0u);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayClose(id)));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
}

// While something of the idle strip stays, the window
// does not shrink or move when another item leaves: the page would show its
// last picture at the new place for a frame (the same fault as for the
// extensions popup). The
// window keeps its rectangle and margin, the regions follow at once. The
// content area is 260, 40, 740 x 560: two toasts 664, 448, 320 x 136, one
// 664, 520, 320 x 64.
TEST_F(OverlayManagerTest, WhenOneOfTwoToastsLeavesTheWindowKeepsItsRectangle) {
  manager_.SetToasts(kShell, "[1,2]");
  const FakeOverlayPort::ShowCall two = port_.shows.back();
  const uint32_t id = ToastsId(TakePosts());
  manager_.SetToasts(kShell, "[2]");
  EXPECT_EQ(port_.shows.back().rect, two.rect);
  EXPECT_EQ(port_.shows.back().margin, two.margin);
  EXPECT_FALSE(port_.shows.back().focus);
  // The pointer passes where the first toast was.
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{664, 520, 320, 64}}));
  EXPECT_TRUE(port_.hides.empty());
  // The page's origin stays; the item is placed at the bottom still.
  const std::vector<std::string> posts = TakePosts();
  EXPECT_FALSE(Has(posts, MakeOverlayLayout(two.rect.x - two.margin.left,
                                            two.rect.y - two.margin.top)));
  for (const std::string& post : posts) {
    EXPECT_EQ(post.find("\"type\":\"layout\""), std::string::npos) << post;
  }
  EXPECT_TRUE(Has(posts, OpenToasts(id, "[2]", 664, 520)));
}

// The last one leaving hides the window; a toast arriving after that gets
// the small rectangle again (a window that is shown from hidden has no
// last picture).
TEST_F(OverlayManagerTest, AToastAfterTheLastOneLeftGetsTheSmallRectangle) {
  manager_.SetToasts(kShell, "[1,2]");
  manager_.SetToasts(kShell, "[2]");
  manager_.SetToasts(kShell, "[]");
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.SetToasts(kShell, "[3]");
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{664, 520, 320, 64}));
  EXPECT_EQ(port_.shows.back().margin, OverlayManager::kToastMargin);
}

// A toast arriving while the window is still big: the big window holds it.
TEST_F(OverlayManagerTest, AToastArrivingInTheKeptWindowStaysInIt) {
  manager_.SetToasts(kShell, "[1,2]");
  const FakeOverlayPort::ShowCall two = port_.shows.back();
  manager_.SetToasts(kShell, "[2]");
  manager_.SetToasts(kShell, "[2,3]");
  EXPECT_EQ(port_.shows.back().rect, two.rect);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{664, 448, 320, 136}}));
}

// A third toast grows the window upwards as before.
TEST_F(OverlayManagerTest, AToastThatDoesNotFitGrowsTheWindowAsBefore) {
  manager_.SetToasts(kShell, "[1,2]");
  manager_.SetToasts(kShell, "[1,2,3]");
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{664, 376, 320, 208}));
}

// A notice and toasts, both orders: what stays does not move.
TEST_F(OverlayManagerTest, WhenAToastLeavesWithANoticeUpTheWindowStays) {
  const uint32_t notice = manager_.ShowNotice(kShell, {"n", 0}, {});
  manager_.SetToasts(kShell, "[1,2]");
  const FakeOverlayPort::ShowCall both = port_.shows.back();
  TakePosts();
  manager_.SetToasts(kShell, "[2]");
  EXPECT_EQ(port_.shows.back().rect, both.rect);
  EXPECT_EQ(port_.shows.back().margin, both.margin);
  ASSERT_EQ(port_.shows.back().regions.size(), 2u);
  for (const std::string& post : TakePosts()) {
    EXPECT_EQ(post.find("\"type\":\"layout\""), std::string::npos) << post;
  }
  // The notice leaves: the toast stays in the same window.
  manager_.CloseNotice(kShell, notice);
  EXPECT_EQ(port_.shows.back().rect, both.rect);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{664, 520, 320, 64}}));
  EXPECT_TRUE(port_.hides.empty());
}

TEST_F(OverlayManagerTest, WhenTheLastToastLeavesWithANoticeUpTheWindowStays) {
  manager_.SetToasts(kShell, "[1]");
  manager_.ShowNotice(kShell, {"n", 0}, {});
  const FakeOverlayPort::ShowCall both = port_.shows.back();
  TakePosts();
  manager_.SetToasts(kShell, "[]");
  EXPECT_EQ(port_.shows.back().rect, both.rect);
  EXPECT_EQ(port_.shows.back().margin, both.margin);
  ASSERT_EQ(port_.shows.back().regions.size(), 1u);
  EXPECT_TRUE(port_.hides.empty());
  for (const std::string& post : TakePosts()) {
    EXPECT_EQ(post.find("\"type\":\"layout\""), std::string::npos) << post;
  }
}

// The page counts a toast's time and says when it ran out; the
// client decides what goes (the manager keeps the rows until told).
TEST_F(OverlayManagerTest, AToastThatRanOutIsReportedToTheHandler) {
  ToastsClosed closed;
  manager_.SetToasts(kShell, "[3,4]",
                     {.on_closed = closed.Handler(), .on_action = {}});
  const uint32_t id = ToastsId(TakePosts());
  manager_.OnOverlayMessage(kShell, ToastClosed(id + 7, 3));  // Not it.
  EXPECT_TRUE(closed.calls.empty());
  manager_.OnOverlayMessage(kShell, ToastClosed(id, 3));
  ASSERT_EQ(closed.calls.size(), 1u);
  EXPECT_EQ(closed.calls[0].first, kShell);
  EXPECT_EQ(closed.calls[0].second, 3u);
  EXPECT_EQ(manager_.ToastCount(kShell), 2u);
}

// The page says "timeout" (3 s ran out) or "dismiss" (the button); any other
// reason is not a message of the protocol and is dropped.
TEST_F(OverlayManagerTest, AToastClosedForAnotherReasonIsDropped) {
  ToastsClosed closed;
  manager_.SetToasts(kShell, "[3,4]",
                     {.on_closed = closed.Handler(), .on_action = {}});
  const uint32_t id = ToastsId(TakePosts());
  manager_.OnOverlayMessage(kShell, ToastClosedBecause(id, 3, "button"));
  manager_.OnOverlayMessage(kShell, ToastClosedBecause(id, 3, ""));
  manager_.OnOverlayMessage(kShell, ToastClosedBecause(id, 3, "Timeout"));
  EXPECT_TRUE(closed.calls.empty());
  manager_.OnOverlayMessage(kShell, ToastClosedBecause(id, 3, "dismiss"));
  manager_.OnOverlayMessage(kShell, ToastClosedBecause(id, 4, "timeout"));
  ASSERT_EQ(closed.calls.size(), 2u);
  EXPECT_EQ(closed.calls[0].second, 3u);
  EXPECT_EQ(closed.calls[1].second, 4u);
}

// The toasts are counted from their rows: there is no count to disagree
// with them.
TEST_F(OverlayManagerTest, TheToastCountIsTheRowsOfTheJson) {
  manager_.SetToasts(kShell, "[3,4,5]");
  EXPECT_EQ(manager_.ToastCount(kShell), 3u);
  manager_.SetToasts(kShell, "[3]");
  EXPECT_EQ(manager_.ToastCount(kShell), 1u);
  // Rows that are no array are no toasts.
  manager_.SetToasts(kShell, "{\"a\":1}");
  EXPECT_EQ(manager_.ToastCount(kShell), 0u);
  manager_.SetToasts(kShell, "[3]");
  manager_.SetToasts(kShell, "not json");
  EXPECT_EQ(manager_.ToastCount(kShell), 0u);
}

// The count reads brackets and strings only: a comma, a bracket or a quote
// inside a name is no row.
TEST_F(OverlayManagerTest, TheToastCountIgnoresWhatIsInsideStrings) {
  manager_.SetToasts(kShell,
                     "[{\"name\":\"a,]b\",\"x\":[1,2]}, "
                     "{\"name\":\"c\\\"d,\\\\\"}\n]");
  EXPECT_EQ(manager_.ToastCount(kShell), 2u);
  manager_.SetToasts(kShell, " [ ] ");
  EXPECT_EQ(manager_.ToastCount(kShell), 0u);
  manager_.SetToasts(kShell, "[{\"a\":1}");  // Cut.
  EXPECT_EQ(manager_.ToastCount(kShell), 0u);
}

// A menu, the downloads popup or a dialog covers the whole area
// and the toasts stay drawn in it; when it closes they are as they were.
TEST_F(OverlayManagerTest, ToastsStayUnderAModalItemAndComeBackAfterIt) {
  manager_.SetToasts(kShell, "[1]");
  const OverlayRect toast = port_.shows.back().rect;
  const uint32_t id = ToastsId(TakePosts());
  const uint32_t menu =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  std::vector<std::string> posts = TakePosts();
  EXPECT_FALSE(Has(posts, MakeOverlayClose(id)));
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(0, 0)));
  EXPECT_EQ(manager_.ToastCount(kShell), 1u);
  manager_.OnOverlayMessage(kShell, Dismiss(menu, "escape"));
  EXPECT_EQ(port_.shows.back().rect, toast);
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, OverlayManager::kToastMargin);
  posts = TakePosts();
  EXPECT_FALSE(Has(posts, MakeOverlayClose(id)));
  EXPECT_EQ(manager_.ToastCount(kShell), 1u);
}

// A shown quiet overlay (toasts, notices) that grew into the whole area
// made the page read its own growth as a resize of the Phi window and close
// the menu at once (seen on the real binary); a hidden overlay that
// is shown at the whole area does not. So it is hidden first.
TEST_F(OverlayManagerTest, AModalOverToastsHidesTheQuietOverlayFirst) {
  manager_.SetToasts(kShell, "[1]");
  ASSERT_TRUE(port_.hides.empty());
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
}

TEST_F(OverlayManagerTest, AModalOverANoticeHidesTheQuietOverlayFirst) {
  manager_.ShowNotice(kShell, {"n", 0}, {});
  manager_.OpenDialog(kShell, SampleDialog(), answers_.Callback());
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_EQ(port_.shows.back().rect, kFull);
}

// The input panel: the overlay is the panel's box, the toasts are not
// closed (as notices, which it hides too) and come back after it.
TEST_F(OverlayManagerTest, ToastsAreNotClosedByTheInputPanel) {
  manager_.SetToasts(kShell, "[1]");
  const OverlayRect toast = port_.shows.back().rect;
  const uint32_t id = ToastsId(TakePosts());
  const uint32_t panel = manager_.OpenInputPanel(kShell, SamplePanel(), {});
  EXPECT_FALSE(Has(TakePosts(), MakeOverlayClose(id)));
  manager_.OnOverlayMessage(kShell, Dismiss(panel, "escape"));
  EXPECT_EQ(port_.shows.back().rect, toast);
  EXPECT_EQ(manager_.ToastCount(kShell), 1u);
}

// With the input panel open the toasts stay
// seen (Mac draws them in their own window, OverlayToastContainer.swift:
// 145-160). The input rectangle stays the panel's box (rules 43, 45: a press
// anywhere else reaches what is below); only the overlay window grows,
// through the margin, to hold the stack and its shadow (kToastMargin).
TEST_F(OverlayManagerTest, TheInputPanelsMarginHoldsTheToasts) {
  manager_.SetToasts(kShell, "[1]");
  const uint32_t id = ToastsId(TakePosts());
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  // Box 270, 80, 460 x 57 (right 730, bottom 137). Toast 664, 520,
  // 320 x 64 with its shadow: right 984 + 20 = 1004, bottom 584 + 30 = 614.
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin,
            (OverlayMargin{50, 30, 1004 - 730, 614 - 137}));
  // Never shown with the panel's own margin first: the toast would blink.
  for (const auto& call : port_.shows) {
    EXPECT_NE(call.margin, kShadowMargin);
  }
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(220, 50)));
  EXPECT_FALSE(Has(posts, MakeOverlayClose(id)));
}

// The same for a notice (the toast's defect):
// the top right strip is outside the panel's window unless the margin
// reaches it. The input rectangle stays the panel's box.
TEST_F(OverlayManagerTest, TheInputPanelsMarginHoldsTheNotice) {
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  ASSERT_EQ(port_.shows.back().margin, kShadowMargin);
  const uint32_t notice =
      manager_.ShowNotice(kShell, {"Saved", 0}, answers_.Callback());
  ASSERT_NE(notice, 0u);
  // Box 270, 80, 460 x 57 (right 730, bottom 137). Notice 608, 52, 380 x 160
  // (right 988, bottom 212): the right and the bottom grow, the left and the
  // top (80 - 52 = 28 < 30) already hold it.
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin,
            (OverlayMargin{50, 30, 988 - 730, 212 - 137}));
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayLayout(220, 50)));
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
  // It goes: the window shrinks back to the panel's shadow.
  manager_.CloseNotice(kShell, notice);
  EXPECT_EQ(port_.shows.back().margin, kShadowMargin);
}

// A notice that was up before the panel opened: the panel opens with the
// margin that holds it (it would blink otherwise).
TEST_F(OverlayManagerTest, ThePanelOpensWithTheMarginThatHoldsAnOldNotice) {
  manager_.ShowNotice(kShell, {"Saved", 0}, {});
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  EXPECT_EQ(port_.shows.back().margin,
            (OverlayMargin{50, 30, 988 - 730, 212 - 137}));
  for (const auto& call : port_.shows) {
    EXPECT_NE(call.margin, kShadowMargin);
  }
}

// Both at once: the margin holds each (the larger of the two on a side).
TEST_F(OverlayManagerTest, TheInputPanelsMarginHoldsTheNoticeAndTheToasts) {
  manager_.SetToasts(kShell, "[1]");
  manager_.ShowNotice(kShell, {"Saved", 0}, {});
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  EXPECT_EQ(port_.shows.back().margin,
            (OverlayMargin{50, 30, 1004 - 730, 614 - 137}));
}

// The panel's height changes with its suggestions: the margin follows so
// the window still ends at the toast's shadow.
TEST_F(OverlayManagerTest, TheInputPanelsToastMarginFollowsItsHeight) {
  manager_.SetToasts(kShell, "[1]");
  const uint32_t panel = manager_.OpenInputPanel(kShell, SamplePanel(), {});
  manager_.OnOverlayMessage(
      kShell, Raw(panel, "\"type\":\"input_size\",\"height\":283"));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 283}));
  EXPECT_EQ(port_.shows.back().margin,
            (OverlayMargin{50, 30, 1004 - 730, 614 - 363}));
}

// A download that starts while the panel is open: the window grows to it;
// when the last toast leaves it shrinks back to the panel's shadow.
TEST_F(OverlayManagerTest, ToastsThatComeAndGoUnderThePanelResizeItsWindow) {
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  ASSERT_EQ(port_.shows.back().margin, kShadowMargin);
  TakePosts();
  manager_.SetToasts(kShell, "[1]");
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{270, 80, 460, 57}));
  EXPECT_EQ(port_.shows.back().margin,
            (OverlayMargin{50, 30, 1004 - 730, 614 - 137}));
  std::vector<std::string> posts = TakePosts();
  const uint32_t id = ToastsId(posts);
  EXPECT_TRUE(Has(posts, OpenToasts(id, "[1]", 664, 520)));
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
  manager_.SetToasts(kShell, "[]");
  EXPECT_EQ(port_.shows.back().margin, kShadowMargin);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayClose(id)));
  EXPECT_TRUE(manager_.InputPanelOpen(kShell));
}

// When the panel closes with a toast up, the overlay is the toasts' quiet
// rectangle again, with their own shadow margin (they take the pointer).
TEST_F(OverlayManagerTest, ThePanelClosingGivesTheToastsTheirRectangleBack) {
  manager_.SetToasts(kShell, "[1]");
  const uint32_t panel = manager_.OpenInputPanel(kShell, SamplePanel(), {});
  manager_.OnOverlayMessage(kShell, Dismiss(panel, "escape"));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{664, 520, 320, 64}));
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, OverlayManager::kToastMargin);
}

// The smallest Phi window: the toast lies under the panel's box. The margin
// never shrinks below the panel's shadow on any side.
TEST_F(OverlayManagerTest, InASmallWindowTheMarginIsAtLeastTheShadow) {
  manager_.SetContentArea(kShell, {260, 40, 400, 300});
  manager_.SetToasts(kShell, "[1]");
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  // Toast 260 + 400 - 16 - 320 = 324, 40 + 300 - 16 - 64 = 260; shadow to
  // right 664, bottom 354. Box right 730, bottom 137.
  EXPECT_EQ(port_.shows.back().margin, (OverlayMargin{50, 30, 50, 354 - 137}));
}

// With a notice at the top right and toasts at the bottom right the window
// is the bounding box of both; the pointer is taken in each.
TEST_F(OverlayManagerTest, ANoticeAndToastsShareOneWindow) {
  manager_.ShowNotice(kShell, {"n", 0}, {});
  manager_.SetToasts(kShell, "[1]");
  // Notice: 1000 - 380 - 12 = 608, 40 + 12 = 52, 380 x 160.
  // Toast: 664, 520, 320 x 64 -> right 984, bottom 584.
  const OverlayRect both{608, 52, 1000 - 12 - 608, 584 - 52};
  EXPECT_EQ(port_.shows.back().rect, both);
  EXPECT_FALSE(port_.shows.back().focus);
  const std::vector<std::string> posts = TakePosts();
  const uint32_t id = ToastsId(posts);
  // Each is still placed where it goes alone.
  EXPECT_TRUE(Has(posts, OpenToasts(id, "[1]", 664, 520)));
  // The toast leaves, the notice stays: the window keeps its rectangle (it
  // shrank before, and the notice was gone from the screen for a frame);
  // only the regions are the notice's.
  manager_.SetToasts(kShell, "[]");
  EXPECT_EQ(port_.shows.back().rect, both);
  EXPECT_EQ(port_.shows.back().margin, OverlayManager::kToastMargin);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{608, 52, OverlayManager::kNoticeWidth,
                                       OverlayManager::kNoticeHeight}}));
}

TEST_F(OverlayManagerTest, ToastsFollowTheContentArea) {
  manager_.SetToasts(kShell, "[1]");
  const uint32_t id = ToastsId(TakePosts());
  manager_.SetContentArea(kShell, {260, 40, 500, 400});
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{424, 360, 320, 64}));
  EXPECT_TRUE(Has(TakePosts(), OpenToasts(id, "[1]", 424, 360)));
}

// Not a menu: deactivation, a Space switch, a shortcut and a press outside
// leave the toasts alone.
TEST_F(OverlayManagerTest, ToastsDoNotCloseLikeAMenu) {
  manager_.SetToasts(kShell, "[1]");
  manager_.OnShellDeactivated(kShell);
  manager_.OnSpaceSwitched(kShell);
  manager_.OnShortcut(kShell);
  manager_.OnOutsidePress(kShell);
  EXPECT_EQ(manager_.ToastCount(kShell), 1u);
  EXPECT_TRUE(port_.hides.empty());
}

// A page that reloaded or a Phi window that closed: the toasts are gone
// with the page (the client sets them again when it has new rows).
TEST_F(OverlayManagerTest, ToastsAreShownAgainToAPageThatReloaded) {
  manager_.SetToasts(kShell, "[1]");
  TakePosts();
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedPageReloaded);
  manager_.OnOverlayReady(kShell);
  EXPECT_NE(ToastsId(TakePosts()), 0u);
}

// --- the extensions popup ---------------------------------------------------

// `count` entries; the manager only counts them.
ExtensionsPanelSpec Extensions(int count, int max_height = 600) {
  ExtensionsPanelSpec panel;
  panel.x = 100;
  panel.y = 80;
  panel.max_height = max_height;
  panel.items_json = "[";
  for (int i = 0; i < count; ++i) {
    panel.items_json += (i == 0 ? "{}" : ",{}");
  }
  panel.items_json += "]";
  return panel;
}

// Mac ExtensionList.swift:50-56, :75-83, :98-133: 242 wide, the grid's rows of
// 32 and 6 apart, four at most, 100 for the empty text, and 106 of titles,
// gaps, padding and the Manage Extensions row (worked by hand).
TEST_F(OverlayManagerTest, TheExtensionsPopupIsAsHighAsItsGrid) {
  const struct {
    int count;
    int height;
  } cases[] = {{0, 206}, {1, 138}, {4, 138}, {5, 176}, {16, 252}, {17, 252}};
  for (const auto& c : cases) {
    ASSERT_NE(manager_.OpenExtensions(kShell, Extensions(c.count),
                                      answers_.Callback()),
              0u);
    EXPECT_EQ(port_.shows.back().regions[0],
              (OverlayRect{100, 80, 242, c.height}))
        << c.count;
    EXPECT_TRUE(port_.shows.back().focus);
  }
  // No more than the room below.
  manager_.OpenExtensions(kShell, Extensions(16, 150), answers_.Callback());
  EXPECT_EQ(port_.shows.back().regions[0].height, 150);
}

// Only one of the two popups is open at a time.
TEST_F(OverlayManagerTest, OneOfTheTwoPopupsIsOpenAtATime) {
  DownloadsPanelSpec downloads;
  manager_.OpenDownloads(kShell, downloads, answers_.Callback());
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  EXPECT_FALSE(manager_.DownloadsOpen(kShell));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  manager_.OpenDownloads(kShell, downloads, answers_.Callback());
  EXPECT_FALSE(manager_.ExtensionsOpen(kShell));
  EXPECT_TRUE(manager_.DownloadsOpen(kShell));
}

// What the downloads popup closes on.
TEST_F(OverlayManagerTest, TheExtensionsPopupClosesAsTheDownloadsPopupDoes) {
  const struct {
    std::function<void(OverlayManager&, uint32_t)> close;
    DismissReason reason;
  } cases[] = {
      {[](OverlayManager& m, uint32_t) { m.OnOutsidePress(kShell); },
       DismissReason::kOutsideClick},
      {[](OverlayManager& m, uint32_t id) {
         m.OnOverlayMessage(kShell, Dismiss(id, "escape"));
       },
       DismissReason::kEscape},
      {[](OverlayManager& m, uint32_t) { m.OnSpaceSwitched(kShell); },
       DismissReason::kSpaceSwitch},
      {[](OverlayManager& m, uint32_t) { m.OnShortcut(kShell); },
       DismissReason::kKey},
      {[](OverlayManager& m, uint32_t) { m.OnShellDeactivated(kShell); },
       DismissReason::kDeactivated},
      {[](OverlayManager& m, uint32_t) {
         m.SetContentArea(kShell, {300, 40, 700, 560});
       },
       DismissReason::kResize},
  };
  for (const auto& c : cases) {
    const uint32_t id =
        manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
    ASSERT_TRUE(manager_.ExtensionsOpen(kShell));
    c.close(manager_, id);
    EXPECT_FALSE(manager_.ExtensionsOpen(kShell));
    ASSERT_FALSE(answers_.results.empty());
    EXPECT_EQ(answers_.last().reason, c.reason);
  }
}

// The popup stays open (Mac's toggle,
// ExtensionList.swift:383-406).
TEST_F(OverlayManagerTest, APinToggleReachesItsHandlerAndThePopupStays) {
  std::vector<std::string> pins;
  const uint32_t id = manager_.OpenExtensions(
      kShell, Extensions(1), answers_.Callback(),
      {.on_pin =
           [&pins](phi_framework::ShellId, const std::string& id, bool pinned) {
             pins.push_back(id + (pinned ? " true" : " false"));
           },
       .on_press = {},
       .on_site_settings = {},
       .on_site_certificate = {},
       .on_site_content_blocking = {}});
  const auto pin = [](uint32_t item) {
    return "{\"v\":1,\"type\":\"extension_pin\",\"id\":" +
           std::to_string(item) + ",\"extension\":\"abc\",\"pinned\":true}";
  };
  manager_.OnOverlayMessage(kShell, pin(id + 1));  // Another item: dropped.
  manager_.OnOverlayMessage(kShell, pin(id));
  EXPECT_EQ(pins, std::vector<std::string>{"abc true"});
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

// Mac ExtensionList.swift:122-129: Manage Extensions closes the popover.
TEST_F(OverlayManagerTest, ManageAnswersTheExtensionsPopupOnce) {
  const uint32_t id =
      manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "page"));  // Not its button.
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  manager_.OnOverlayMessage(kShell, Button(id, "manage"));
  manager_.OnOverlayMessage(kShell, Button(id, "manage"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kButton);
  EXPECT_EQ(answers_.last().id, "manage");
  EXPECT_FALSE(manager_.ExtensionsOpen(kShell));
}

// A menu over the extensions popup, only while it is open.
TEST_F(OverlayManagerTest, AMenuOverTheExtensionsPopupNeedsThePopup) {
  EXPECT_EQ(0u, manager_.OpenMenuOverExtensions(kShell, SampleMenu(),
                                                answers_.Callback()));
  manager_.OpenDownloads(kShell, DownloadsPanelSpec(), answers_.Callback());
  EXPECT_EQ(0u, manager_.OpenMenuOverExtensions(kShell, SampleMenu(),
                                                answers_.Callback()));
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  EXPECT_EQ(0u, manager_.OpenMenuOverExtensions(kShell, MenuSpec(),
                                                answers_.Callback()));
  EXPECT_NE(0u, manager_.OpenMenuOverExtensions(kShell, SampleMenu(),
                                                answers_.Callback()));
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  EXPECT_FALSE(manager_.MenuOpen(kShell));
}

// Wanted 4: a menu, a dialog or the address panel opened elsewhere replaces
// the popup as before, and the menu over it goes first with it.
TEST_F(OverlayManagerTest, AnItemOpenedElsewhereEndsTheMenuOverThePopupFirst) {
  Answers popup;
  Answers over;
  const uint32_t popup_id =
      manager_.OpenExtensions(kShell, Extensions(1), popup.Callback());
  const uint32_t over_id =
      manager_.OpenMenuOverExtensions(kShell, SampleMenu(), over.Callback());
  TakePosts();
  Answers menu;
  manager_.OpenMenu(kShell, SampleMenu(), menu.Callback());
  ASSERT_EQ(over.count(), 1u);
  EXPECT_EQ(over.last().reason, DismissReason::kReplaced);
  ASSERT_EQ(popup.count(), 1u);
  EXPECT_EQ(popup.last().reason, DismissReason::kReplaced);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayClose(over_id)));
  // The popup is replaced in the page by the next open, as any modal item.
  EXPECT_FALSE(Has(posts, MakeOverlayClose(popup_id)));
}

// A press the framework reports outside the overlay (on the web page) while
// the menu shows ends the menu and the popup under it, the menu first. The
// rule is a Linux decision, not an inference
// about AppKit. A press on the popup's box beside the menu is another path
// (the page's "outside" dismiss) and ends the menu only.
TEST_F(OverlayManagerTest, APressOutsideTheOverlayEndsTheMenuAndThePopup) {
  Answers popup;
  Answers over;
  std::vector<std::string> order;
  manager_.OpenExtensions(kShell, Extensions(1),
                          [&](const OverlayResult& result) {
                            order.push_back("popup");
                            popup.Callback()(result);
                          });
  manager_.OpenMenuOverExtensions(kShell, SampleMenu(),
                                  [&](const OverlayResult& result) {
                                    order.push_back("menu");
                                    over.Callback()(result);
                                  });
  manager_.OnOutsidePress(kShell);
  ASSERT_EQ(over.count(), 1u);
  EXPECT_EQ(over.last().reason, DismissReason::kOutsideClick);
  ASSERT_EQ(popup.count(), 1u);
  EXPECT_EQ(popup.last().reason, DismissReason::kOutsideClick);
  EXPECT_EQ(order, (std::vector<std::string>{"menu", "popup"}));
  EXPECT_FALSE(manager_.ExtensionsOpen(kShell));
  EXPECT_FALSE(manager_.MenuOpen(kShell));
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

// The page's "outside" dismiss of the menu over the popup (a press on the
// popup's box, which the menu's backdrop covers) ends the menu only; its
// "page" dismiss (a press on the backdrop away from the box, which is the
// web page below) ends the menu and then the popup, as a press the framework
// reports outside the overlay does (a Linux decision).
TEST_F(OverlayManagerTest,
       TheOutsideDismissOfTheMenuOverThePopupEndsTheMenuOnly) {
  Answers popup;
  Answers over;
  manager_.OpenExtensions(kShell, Extensions(1), popup.Callback());
  const uint32_t over_id =
      manager_.OpenMenuOverExtensions(kShell, SampleMenu(), over.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(over_id, "outside"));
  ASSERT_EQ(over.count(), 1u);
  EXPECT_EQ(over.last().reason, DismissReason::kOutsideClick);
  EXPECT_EQ(popup.count(), 0u);
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
}

TEST_F(OverlayManagerTest, ThePageDismissOfTheMenuOverThePopupEndsBoth) {
  Answers popup;
  Answers over;
  std::vector<std::string> order;
  manager_.OpenExtensions(kShell, Extensions(1),
                          [&](const OverlayResult& result) {
                            order.push_back("popup");
                            popup.Callback()(result);
                          });
  const uint32_t over_id = manager_.OpenMenuOverExtensions(
      kShell, SampleMenu(), [&](const OverlayResult& result) {
        order.push_back("menu");
        over.Callback()(result);
      });
  manager_.OnOverlayMessage(kShell, Dismiss(over_id, "page"));
  ASSERT_EQ(over.count(), 1u);
  EXPECT_EQ(over.last().reason, DismissReason::kOutsideClick);
  ASSERT_EQ(popup.count(), 1u);
  EXPECT_EQ(popup.last().reason, DismissReason::kOutsideClick);
  EXPECT_EQ(order, (std::vector<std::string>{"menu", "popup"}));
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

// Deactivation and a Space switch close the popup as a menu, and take the
// menu over it first with the same reason (guard).
TEST_F(OverlayManagerTest, DeactivationOrASpaceSwitchEndsTheMenuOverThePopup) {
  for (const DismissReason reason :
       {DismissReason::kDeactivated, DismissReason::kSpaceSwitch}) {
    Answers popup;
    Answers over;
    manager_.OpenExtensions(kShell, Extensions(1), popup.Callback());
    manager_.OpenMenuOverExtensions(kShell, SampleMenu(), over.Callback());
    if (reason == DismissReason::kDeactivated) {
      manager_.OnShellDeactivated(kShell);
    } else {
      manager_.OnSpaceSwitched(kShell);
    }
    ASSERT_EQ(over.count(), 1u);
    EXPECT_EQ(over.last().reason, reason);
    ASSERT_EQ(popup.count(), 1u);
    EXPECT_EQ(popup.last().reason, reason);
    EXPECT_FALSE(manager_.ModalOpen(kShell));
  }
}

// An item of the menu answers the menu once; the popup is the caller's.
TEST_F(OverlayManagerTest, AnItemAnswersTheMenuOverThePopupOnce) {
  Answers popup;
  Answers over;
  const uint32_t popup_id =
      manager_.OpenExtensions(kShell, Extensions(1), popup.Callback());
  const uint32_t id =
      manager_.OpenMenuOverExtensions(kShell, SampleMenu(), over.Callback());
  TakePosts();
  manager_.OnOverlayMessage(kShell, Choose(id, "nope"));
  EXPECT_EQ(over.count(), 0u);
  manager_.OnOverlayMessage(kShell, Choose(popup_id, "a"));
  EXPECT_EQ(over.count(), 0u);
  manager_.OnOverlayMessage(kShell, Choose(id, "a"));
  manager_.OnOverlayMessage(kShell, Choose(id, "a"));
  ASSERT_EQ(over.count(), 1u);
  EXPECT_EQ(over.last().kind, OverlayResult::Kind::kChosen);
  EXPECT_EQ(over.last().id, "a");
  EXPECT_EQ(popup.count(), 0u);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayClose(id)));
}

TEST_F(OverlayManagerTest, ANewListGoesToTheOpenPopupAndItsBoxFollows) {
  EXPECT_FALSE(manager_.PostExtensionsList(kShell, "[{}]"));
  const uint32_t id =
      manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  TakePosts();
  EXPECT_TRUE(manager_.PostExtensionsList(kShell, "[{},{},{},{},{}]"));
  EXPECT_TRUE(
      Has(TakePosts(), MakeOverlayExtensionsList(id, "[{},{},{},{},{}]")));
  EXPECT_EQ(port_.shows.back().regions[0].height, 176);
}

// --- the Website section ---------------------------------------------------

// Mac ExtensionList.swift:136-165: the title 20, a gap of 4, the status row
// 22, a gap of 4 and the Settings row 22, after the gap of 8 that every
// section has: 80 more than the popup without it.
TEST_F(OverlayManagerTest, TheWebsiteSectionAddsItsRowsToTheBox) {
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  const int plain = port_.shows.back().regions[0].height;
  ExtensionsPanelSpec with_site = Extensions(1);
  with_site.site = "secure";
  manager_.OpenExtensions(kShell, with_site, answers_.Callback());
  EXPECT_EQ(plain + 80, port_.shows.back().regions[0].height);
  // Never higher than the room it was given.
  ExtensionsPanelSpec tight = Extensions(1, /*max_height=*/150);
  tight.site = "secure";
  manager_.OpenExtensions(kShell, tight, answers_.Callback());
  EXPECT_EQ(150, port_.shows.back().regions[0].height);
}

TEST_F(OverlayManagerTest, TheOpenMessageCarriesTheSiteStateWhenThereIsOne) {
  ExtensionsPanelSpec with_site = Extensions(1);
  with_site.site = "partial";
  const uint32_t id =
      manager_.OpenExtensions(kShell, with_site, answers_.Callback());
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayOpenExtensions(id, with_site)));
  EXPECT_EQ(OverlayMember(MakeOverlayOpenExtensions(id, with_site), "site"),
            "\"partial\"");
  EXPECT_EQ(OverlayMember(MakeOverlayOpenExtensions(id, Extensions(1)), "site"),
            "");
}

TEST_F(OverlayManagerTest, ANewSiteStateGoesToTheOpenPopupAndItsBoxFollows) {
  EXPECT_FALSE(manager_.PostExtensionsSite(kShell, "secure"));
  const uint32_t id =
      manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  TakePosts();
  const int plain = port_.shows.back().regions[0].height;
  EXPECT_TRUE(manager_.PostExtensionsSite(kShell, "insecure"));
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayExtensionsSite(id, "insecure")));
  EXPECT_EQ(port_.shows.back().regions[0].height, plain + 80);
  // The section goes away again (a chrome:// page): "" removes it.
  EXPECT_TRUE(manager_.PostExtensionsSite(kShell, ""));
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayExtensionsSite(id, "")));
  EXPECT_EQ(port_.shows.back().regions[0].height, plain);
}

TEST_F(OverlayManagerTest, TheSettingsRowReachesItsHandlerAndThePopupStays) {
  std::vector<std::string> presses;
  ExtensionsPanelSpec panel = Extensions(1);
  panel.site = "secure";
  const uint32_t id = manager_.OpenExtensions(
      kShell, panel, answers_.Callback(),
      {.on_pin = {},
       .on_press = {},
       .on_site_settings =
           [&presses](phi_framework::ShellId, int32_t x, int32_t y) {
             presses.push_back(std::to_string(x) + "," + std::to_string(y));
           },
       .on_site_certificate = {},
       .on_site_content_blocking = {}});
  const auto press = [](uint32_t item) {
    return "{\"v\":1,\"type\":\"site_settings\",\"id\":" +
           std::to_string(item) + ",\"x\":250,\"y\":120}";
  };
  manager_.OnOverlayMessage(kShell, press(id + 1));  // Another item: dropped.
  manager_.OnOverlayMessage(kShell, press(id));
  EXPECT_EQ(presses, std::vector<std::string>{"250,120"});
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

// --- the certificate row ---------------------------------------------------

// Mac ExtensionList.swift:146-158, :480-504: the row of 22 between the status
// row and the Settings row, with the section's gap of 4: 26 more, and only
// in the section.
TEST_F(OverlayManagerTest, TheCertificateRowAddsItsRowToTheBox) {
  ExtensionsPanelSpec with_site = Extensions(1);
  with_site.site = "insecure";
  manager_.OpenExtensions(kShell, with_site, answers_.Callback());
  const int section = port_.shows.back().regions[0].height;
  ExtensionsPanelSpec with_row = with_site;
  with_row.certificate = "invalid";
  manager_.OpenExtensions(kShell, with_row, answers_.Callback());
  EXPECT_EQ(section + 26, port_.shows.back().regions[0].height);
  // No section, no row.
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  const int plain = port_.shows.back().regions[0].height;
  ExtensionsPanelSpec row_only = Extensions(1);
  row_only.certificate = "valid";
  manager_.OpenExtensions(kShell, row_only, answers_.Callback());
  EXPECT_EQ(plain, port_.shows.back().regions[0].height);
}

TEST_F(OverlayManagerTest,
       TheOpenMessageCarriesTheCertificateRowWhenThereIsOne) {
  ExtensionsPanelSpec panel = Extensions(1);
  panel.site = "secure";
  panel.certificate = "valid";
  const uint32_t id =
      manager_.OpenExtensions(kShell, panel, answers_.Callback());
  const std::string open = MakeOverlayOpenExtensions(id, panel);
  EXPECT_TRUE(Has(TakePosts(), open));
  EXPECT_EQ(OverlayMember(open, "certificate"), "\"valid\"") << open;
  panel.certificate = "";
  EXPECT_EQ(OverlayMember(MakeOverlayOpenExtensions(id, panel), "certificate"),
            "");
}

TEST_F(OverlayManagerTest,
       ANewCertificateRowGoesToTheOpenPopupAndItsBoxFollows) {
  ExtensionsPanelSpec panel = Extensions(1);
  panel.site = "partial";
  const uint32_t id =
      manager_.OpenExtensions(kShell, panel, answers_.Callback());
  TakePosts();
  const int section = port_.shows.back().regions[0].height;
  EXPECT_TRUE(manager_.PostExtensionsSite(kShell, "insecure", "invalid"));
  EXPECT_TRUE(
      Has(TakePosts(), MakeOverlayExtensionsSite(id, "insecure", "invalid")));
  EXPECT_EQ(OverlayMember(MakeOverlayExtensionsSite(id, "insecure", "invalid"),
                          "certificate"),
            "\"invalid\"");
  EXPECT_EQ(port_.shows.back().regions[0].height, section + 26);
  EXPECT_TRUE(manager_.PostExtensionsSite(kShell, "partial", ""));
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayExtensionsSite(id, "partial", "")));
  EXPECT_EQ(port_.shows.back().regions[0].height, section);
}

TEST_F(OverlayManagerTest, TheCertificateRowReachesItsHandlerAndThePopupStays) {
  std::vector<phi_framework::ShellId> presses;
  ExtensionsPanelSpec panel = Extensions(1);
  panel.site = "insecure";
  panel.certificate = "invalid";
  const uint32_t id =
      manager_.OpenExtensions(kShell, panel, answers_.Callback(),
                              {.on_pin = {},
                               .on_press = {},
                               .on_site_settings = {},
                               .on_site_certificate =
                                   [&presses](phi_framework::ShellId shell) {
                                     presses.push_back(shell);
                                   },
                               .on_site_content_blocking = {}});
  const auto press = [](uint32_t item) {
    return "{\"v\":1,\"type\":\"site_certificate\",\"id\":" +
           std::to_string(item) + "}";
  };
  manager_.OnOverlayMessage(kShell, press(id + 1));  // Another item: dropped.
  manager_.OnOverlayMessage(kShell, press(id));
  EXPECT_EQ(presses, std::vector<phi_framework::ShellId>{kShell});
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

// --- the content blocking row ----------------------------------------------

// Mac ExtensionList.swift:160-164, :566-630: one more row of 22 with the
// section's gap of 4, beside the certificate row or without it.
TEST_F(OverlayManagerTest, TheContentBlockingRowAddsItsRowToTheBox) {
  const auto height = [this](const std::string& site,
                             const std::string& certificate,
                             const std::string& content_blocking) {
    ExtensionsPanelSpec panel = Extensions(1);
    panel.site = site;
    panel.certificate = certificate;
    panel.content_blocking = content_blocking;
    manager_.OpenExtensions(kShell, panel, answers_.Callback());
    return port_.shows.back().regions[0].height;
  };
  const int section = height("insecure", "", "");
  EXPECT_EQ(section + 26, height("insecure", "", "on"));
  EXPECT_EQ(section + 26, height("insecure", "", "off"));
  EXPECT_EQ(section + 52, height("insecure", "invalid", "on"));
  // No section, no row.
  EXPECT_EQ(height("", "", ""), height("", "", "on"));
}

TEST_F(OverlayManagerTest,
       TheOpenMessageCarriesTheContentBlockingRowWhenThereIsOne) {
  ExtensionsPanelSpec panel = Extensions(1);
  panel.site = "secure";
  panel.content_blocking = "on";
  const uint32_t id =
      manager_.OpenExtensions(kShell, panel, answers_.Callback());
  const std::string open = MakeOverlayOpenExtensions(id, panel);
  EXPECT_TRUE(Has(TakePosts(), open));
  EXPECT_EQ(OverlayMember(open, "content_blocking"), "\"on\"") << open;
  panel.content_blocking = "";
  EXPECT_EQ(
      OverlayMember(MakeOverlayOpenExtensions(id, panel), "content_blocking"),
      "");
}

TEST_F(OverlayManagerTest,
       ANewContentBlockingRowGoesToTheOpenPopupAndItsBoxFollows) {
  ExtensionsPanelSpec panel = Extensions(1);
  panel.site = "partial";
  const uint32_t id =
      manager_.OpenExtensions(kShell, panel, answers_.Callback());
  TakePosts();
  const int section = port_.shows.back().regions[0].height;
  EXPECT_TRUE(manager_.PostExtensionsSite(kShell, "partial", "", "off"));
  const std::string post = MakeOverlayExtensionsSite(id, "partial", "", "off");
  EXPECT_TRUE(Has(TakePosts(), post));
  EXPECT_EQ(OverlayMember(post, "content_blocking"), "\"off\"");
  EXPECT_EQ(port_.shows.back().regions[0].height, section + 26);
  EXPECT_TRUE(manager_.PostExtensionsSite(kShell, "partial", "", ""));
  EXPECT_EQ(port_.shows.back().regions[0].height, section);
}

TEST_F(OverlayManagerTest,
       TheContentBlockingRowReachesItsHandlerAndThePopupStays) {
  std::vector<phi_framework::ShellId> presses;
  ExtensionsPanelSpec panel = Extensions(1);
  panel.site = "insecure";
  panel.content_blocking = "on";
  const uint32_t id = manager_.OpenExtensions(
      kShell, panel, answers_.Callback(),
      {.on_pin = {},
       .on_press = {},
       .on_site_settings = {},
       .on_site_certificate = {},
       .on_site_content_blocking = [&presses](phi_framework::ShellId shell) {
         presses.push_back(shell);
       }});
  const auto press = [](uint32_t item) {
    return "{\"v\":1,\"type\":\"site_content_blocking\",\"id\":" +
           std::to_string(item) + "}";
  };
  manager_.OnOverlayMessage(kShell, press(id + 1));  // Another item: dropped.
  manager_.OnOverlayMessage(kShell, press(id));
  EXPECT_EQ(presses, std::vector<phi_framework::ShellId>{kShell});
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

// --- an item's channel ---------------------------------------------------
//
// The handlers of an item's live messages are given by its opener with the
// item and live and die with it (the header's contract): a message of an
// item that closed or was replaced reaches nobody, by construction, and a
// handler may close or replace its own item or open another.

std::string Query(uint32_t id) {
  return Raw(id, "\"type\":\"omnibox_query\",\"text\":\"x\"");
}

TEST_F(OverlayManagerTest, AReplacedPanelsChannelIsGoneAndHearsNothing) {
  OmniboxRequests got;
  auto token = std::make_shared<int>(0);
  const std::weak_ptr<int> watch = token;
  const uint32_t id =
      manager_.OpenInputPanel(kShell, SamplePanel(), answers_.Callback(),
                              {[&got, token](phi_framework::ShellId shell,
                                             const OmniboxRequest& request) {
                                got.Handler()(shell, request);
                              }});
  token.reset();
  ASSERT_FALSE(watch.expired());
  manager_.OpenMenu(kShell, SampleMenu(), {});  // Replaces the panel.
  EXPECT_TRUE(watch.expired());
  manager_.OnOverlayMessage(kShell, Query(id));
  EXPECT_TRUE(got.requests.empty());
}

TEST_F(OverlayManagerTest, APanelsChannelIsGoneBeforeItsCallbackRuns) {
  auto token = std::make_shared<int>(0);
  const std::weak_ptr<int> watch = token;
  std::vector<bool> gone_in_callback;
  manager_.OpenInputPanel(
      kShell, SamplePanel(),
      [&](const OverlayResult&) {
        gone_in_callback.push_back(watch.expired());
      },
      {[token](phi_framework::ShellId, const OmniboxRequest&) {}});
  token.reset();
  manager_.OnShortcut(kShell);
  EXPECT_EQ(gone_in_callback, std::vector<bool>{true});
}

TEST_F(OverlayManagerTest, ASecondPanelHasItsOwnChannel) {
  OmniboxRequests first;
  OmniboxRequests second;
  const uint32_t one = manager_.OpenInputPanel(
      kShell, SamplePanel(), answers_.Callback(), {first.Handler()});
  const uint32_t two = manager_.OpenInputPanel(
      kShell, SamplePanel(), answers_.Callback(), {second.Handler()});
  manager_.OnOverlayMessage(kShell, Query(one));
  manager_.OnOverlayMessage(kShell, Query(two));
  EXPECT_TRUE(first.requests.empty());
  EXPECT_EQ(second.requests.size(), 1u);
}

TEST_F(OverlayManagerTest, APanelsHandlerMayCloseItsOwnPanel) {
  std::vector<std::string> heard;
  const std::string name = "the handler's own state, read after the close";
  const uint32_t id = manager_.OpenInputPanel(
      kShell, SamplePanel(), answers_.Callback(),
      {[this, &heard, name](phi_framework::ShellId shell,
                            const OmniboxRequest&) {
        manager_.OnFocusedTabChanged(shell);  // Closes the panel.
        heard.push_back(name);
      }});
  TakePosts();
  manager_.OnOverlayMessage(kShell, Query(id));
  EXPECT_EQ(heard, std::vector<std::string>{name});
  EXPECT_FALSE(manager_.InputPanelOpen(kShell));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kTabChanged);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayClose(id)));
  manager_.OnOverlayMessage(kShell, Query(id));  // Nobody hears it now.
  EXPECT_EQ(heard.size(), 1u);
}

TEST_F(OverlayManagerTest, APanelsHandlerMayOpenAnotherItem) {
  uint32_t menu = 0;
  int calls = 0;
  const uint32_t id = manager_.OpenInputPanel(
      kShell, SamplePanel(), answers_.Callback(),
      {[this, &menu, &calls](phi_framework::ShellId shell,
                             const OmniboxRequest&) {
        ++calls;
        menu = manager_.OpenMenu(shell, SampleMenu(), {});
      }});
  TakePosts();
  manager_.OnOverlayMessage(kShell, Query(id));
  ASSERT_NE(menu, 0u);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayOpenMenu(menu, SampleMenu())));
  manager_.OnOverlayMessage(kShell, Query(id));  // The panel's: nobody.
  EXPECT_EQ(calls, 1);
  EXPECT_TRUE(manager_.MenuOpen(kShell));
}

TEST_F(OverlayManagerTest, AClosedPopupsActionReachesNobody) {
  DownloadRequests requests;
  const uint32_t id = manager_.OpenDownloads(
      kShell, SampleDownloads(), answers_.Callback(), {requests.Handler()});
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_FALSE(manager_.DownloadsOpen(kShell));
  manager_.OnOverlayMessage(kShell, Action(id, 3, "pause"));
  EXPECT_TRUE(requests.got.empty());
}

TEST_F(OverlayManagerTest, ASecondPopupHasItsOwnChannel) {
  DownloadRequests first;
  DownloadRequests second;
  const uint32_t one = manager_.OpenDownloads(
      kShell, SampleDownloads(), answers_.Callback(), {first.Handler()});
  const uint32_t two = manager_.OpenDownloads(
      kShell, SampleDownloads(), answers_.Callback(), {second.Handler()});
  manager_.OnOverlayMessage(kShell, Action(one, 3, "pause"));
  manager_.OnOverlayMessage(kShell, Action(two, 4, "resume"));
  EXPECT_TRUE(first.got.empty());
  EXPECT_EQ(second.got, std::vector<std::string>{"1 4 resume"});
}

// The real case: a cell's left click closes the popup
// from inside the handler, which then goes on with what it captured.
TEST_F(OverlayManagerTest, APressHandlerMayCloseItsOwnPopup) {
  std::vector<std::string> pressed;
  const std::string tail = " pressed after the close";
  const uint32_t id = manager_.OpenExtensions(
      kShell, Extensions(1), answers_.Callback(),
      {.on_pin = {},
       .on_press =
           [this, &pressed, tail](phi_framework::ShellId shell,
                                  const std::string& extension, int32_t,
                                  int32_t, bool left) {
             manager_.CloseExtensions(shell);
             pressed.push_back(extension + (left ? " left" : " right") + tail);
           },
       .on_site_settings = {},
       .on_site_certificate = {},
       .on_site_content_blocking = {}});
  const std::string click =
      "{\"v\":1,\"type\":\"extension_action\",\"id\":" + std::to_string(id) +
      ",\"extension\":\"abc\",\"x\":5,\"y\":6}";
  manager_.OnOverlayMessage(kShell, click);
  EXPECT_EQ(pressed, std::vector<std::string>{"abc left" + tail});
  EXPECT_FALSE(manager_.ExtensionsOpen(kShell));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  manager_.OnOverlayMessage(kShell, click);  // Its popup is gone: nobody.
  EXPECT_EQ(pressed.size(), 1u);
}

// The toasts are the shell's, not a modal item: their channel comes with
// their rows, stays while there are toasts and goes with the last one and
// with the shell.
TEST_F(OverlayManagerTest, TheToastsChannelGoesWithTheLastToastAndTheShell) {
  ToastsClosed closed;
  auto token = std::make_shared<int>(0);
  const std::weak_ptr<int> watch = token;
  const auto channel = [&closed, &token] {
    OverlayManager::ToastsChannel made;
    made.on_closed = [&closed, keep = token](phi_framework::ShellId shell,
                                             uint32_t download) {
      closed.Handler()(shell, download);
    };
    return made;
  };
  manager_.SetToasts(kShell, "[3]", channel());
  manager_.SetToasts(kShell, "[]");
  token.reset();
  EXPECT_TRUE(watch.expired());

  token = std::make_shared<int>(0);
  const std::weak_ptr<int> again = token;
  manager_.SetToasts(kShell, "[4]", channel());
  const uint32_t id = ToastsId(TakePosts());
  token.reset();
  ASSERT_FALSE(again.expired());
  manager_.OnShellGone(kShell);
  EXPECT_TRUE(again.expired());
  manager_.OnOverlayMessage(kShell, ToastClosed(id, 4));
  EXPECT_TRUE(closed.calls.empty());
}

// The downloads module's handlers set the toasts again from inside (the
// toast that left, or a cancel, is taken away): the channel they came from
// is replaced while they run.
TEST_F(OverlayManagerTest, AToastHandlerMaySetTheToastsAgain) {
  std::vector<std::string> heard;
  const std::string tail = " after the toasts were set again";
  OverlayManager::ToastsChannel channel;
  channel.on_closed = [this, &heard, tail](phi_framework::ShellId shell,
                                           uint32_t download) {
    manager_.SetToasts(shell, "[4]", {});
    heard.push_back(std::to_string(download) + tail);
  };
  channel.on_action = [this, &heard, tail](phi_framework::ShellId shell,
                                           uint32_t download,
                                           const std::string& action) {
    manager_.SetToasts(shell, "[]");
    heard.push_back(std::to_string(download) + " " + action + tail);
  };
  manager_.SetToasts(kShell, "[3,4]", channel);
  const uint32_t id = ToastsId(TakePosts());
  manager_.OnOverlayMessage(kShell, ToastClosed(id, 3));
  EXPECT_EQ(manager_.ToastCount(kShell), 1u);
  // The new rows came with no channel: nobody hears the next one.
  manager_.OnOverlayMessage(kShell, ToastClosed(id, 4));
  EXPECT_EQ(heard, std::vector<std::string>{"3" + tail});

  manager_.SetToasts(kShell, "[5]", channel);
  const uint32_t next = ToastsId(TakePosts());
  manager_.OnOverlayMessage(kShell, Action(next, 5, "cancel"));
  EXPECT_EQ(manager_.ToastCount(kShell), 0u);
  EXPECT_EQ(heard.back(), "5 cancel" + tail);
}

// --- the Space icon picker -------------------------------------------------

IconPickerSpec SamplePicker() {
  IconPickerSpec picker;
  picker.x = 41;
  picker.y = 70;
  picker.selected = "phi:phi-icon-mail";
  return picker;
}

// A fixed 262 x 280 box (Mac IconPicker.swift:
// 511-513) that reaches over the web page; its overlay is the box only, with
// the keyboard (the search field has it, rules 30, 31) and the popups'
// shadow (rule 45).
TEST_F(OverlayManagerTest, TheIconPickerIsItsBoxWithTheKeyboard) {
  const uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.IconPickerOpen(kShell));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(manager_.MenuOpen(kShell));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{41, 70, 262, 280}));
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, kPopupShadow);
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(41 - 30, 70 - 22)));
  EXPECT_TRUE(Has(posts, MakeOverlayOpenIconPicker(id, SamplePicker())));
  EXPECT_TRUE(JsonEq("{\"v\":1,\"type\":\"open\",\"id\":" + std::to_string(id) +
                         ",\"kind\":\"icon_picker\",\"x\":41,\"y\":70,"
                         "\"selected\":\"phi:phi-icon-mail\"}",
                     MakeOverlayOpenIconPicker(id, SamplePicker())));
}

// A press on an icon applies it and closes the picker (Mac
// SpacesStripView.swift:1476-1479): one kChosen with the icon's value.
TEST_F(OverlayManagerTest, AnIconChosenAnswersThePickerOnce) {
  const uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id, "phi:phi-icon-bell"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kChosen);
  EXPECT_EQ(answers_.last().id, "phi:phi-icon-bell");
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(port_.hides.empty());
  manager_.OnOverlayMessage(kShell, Choose(id, "phi:phi-icon-sun"));
  EXPECT_EQ(answers_.count(), 1u);
}

// An emoji of the catalog is a choice too (Mac IconPickerSelection.swift:
// 48-53).
TEST_F(OverlayManagerTest, AnEmojiOfTheCatalogIsAChoice) {
  const uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id, "emoji:1F44D-1F3FB"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kChosen);
  EXPECT_EQ(answers_.last().id, "emoji:1F44D-1F3FB");
}

// What is no Phi icon value and no emoji of the catalog is no choice: the
// picker stays.
TEST_F(OverlayManagerTest, AChoiceThatIsNoIconLeavesThePickerOpen) {
  const uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  for (const char* item :
       {"", "phi:phi-icon-", "javascript:alert(1)", "phi:phi-icon-Bell",
        "emoji:1f680", "emoji:2764", "emoji:"}) {
    manager_.OnOverlayMessage(kShell, Choose(id, item));
    EXPECT_TRUE(manager_.IconPickerOpen(kShell)) << item;
  }
  manager_.OnOverlayMessage(kShell, Button(id, "page"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "key"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "resize"));
  EXPECT_TRUE(manager_.IconPickerOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

// Mac IconPicker.swift:75-81, Tab+Sidebar.swift:510-513:
// the pinned cell's picker has a reset button, which answers once with the
// button "reset"; the Space's picker has none, drops the message and stays.
TEST_F(OverlayManagerTest, ThePickerWithTheResetFlagAnswersTheResetOnce) {
  IconPickerSpec spec = SamplePicker();
  spec.reset = true;
  const uint32_t id =
      manager_.OpenIconPicker(kShell, spec, answers_.Callback());
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayOpenIconPicker(id, spec)));
  manager_.OnOverlayMessage(kShell, Button(id, "other"));
  EXPECT_TRUE(manager_.IconPickerOpen(kShell));
  manager_.OnOverlayMessage(kShell, Button(id, "reset"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kButton);
  EXPECT_EQ(answers_.last().id, "reset");
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  manager_.OnOverlayMessage(kShell, Button(id, "reset"));
  EXPECT_EQ(answers_.count(), 1u);
}

TEST_F(OverlayManagerTest, ThePickerWithoutTheResetFlagDropsAResetAndStays) {
  const uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Button(id, "reset"));
  EXPECT_TRUE(manager_.IconPickerOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_EQ(
      OverlayMember(MakeOverlayOpenIconPicker(id, SamplePicker()), "reset"),
      "");
}

// The caller closes the picker (a cell that left the grid): it hears
// kReplaced and the overlay hides; nothing open: nothing happens.
TEST_F(OverlayManagerTest, TheCallerClosesTheIconPicker) {
  manager_.CloseIconPicker(kShell);
  ASSERT_GT(
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback()), 0u);
  manager_.CloseIconPicker(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  EXPECT_FALSE(manager_.IconPickerOpen(kShell));
}

// The close rules: Escape (the page), a press outside its
// box (which reaches what is below, rule 43), the Phi window
// losing the activation, a Space switch, a resize, a shortcut (the popups'
// rules, overlay_manager.cc OnShellDeactivated ... SetContentArea).
TEST_F(OverlayManagerTest, TheIconPickerClosesAsThePopupsDo) {
  uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kEscape);

  manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnOutsidePress(kOther);
  EXPECT_TRUE(manager_.IconPickerOpen(kShell));
  manager_.OnOutsidePress(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kOutsideClick);

  manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnShellDeactivated(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kDeactivated);

  manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnSpaceSwitched(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kSpaceSwitch);

  manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.SetContentArea(kShell, {260, 40, 740, 560});  // the same
  EXPECT_TRUE(manager_.IconPickerOpen(kShell));
  manager_.SetContentArea(kShell, {200, 40, 800, 560});
  EXPECT_EQ(answers_.last().reason, DismissReason::kResize);

  manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnShortcut(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kKey);

  EXPECT_EQ(answers_.count(), 6u);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

// Another menu or pop-up opening closes it; a dialog refuses it, as it
// refuses a menu.
TEST_F(OverlayManagerTest, AMenuReplacesTheIconPickerAndADialogRefusesIt) {
  const uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  Answers menu;
  manager_.OpenMenu(kShell, SampleMenu(), menu.Callback());
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  // A choice for the replaced picker reaches nobody.
  manager_.OnOverlayMessage(kShell, Choose(id, "phi:phi-icon-bell"));
  EXPECT_EQ(answers_.count(), 1u);
  EXPECT_EQ(menu.count(), 0u);
  EXPECT_TRUE(manager_.MenuOpen(kShell));

  manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  EXPECT_EQ(menu.last().reason, DismissReason::kReplaced);
  manager_.OpenDownloads(kShell, SampleDownloads(), {});
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  EXPECT_EQ(answers_.count(), 2u);

  manager_.OpenDialog(kShell, SampleDialog(), {});
  EXPECT_EQ(manager_.OpenIconPicker(kShell, SamplePicker(), {}), 0u);
  EXPECT_FALSE(manager_.IconPickerOpen(kShell));
}

// Activating the window gives the open picker the keyboard again in its own
// box.
TEST_F(OverlayManagerTest, ActivatingTheWindowKeepsThePickersBox) {
  ASSERT_GT(manager_.OpenIconPicker(kShell, SamplePicker(), {}), 0u);
  const size_t shown = port_.shows.size();
  manager_.OnShellActivated(kShell);
  ASSERT_EQ(port_.shows.size(), shown + 1);
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{41, 70, 262, 280}));
  EXPECT_TRUE(port_.shows.back().focus);
}

// --- the Edit Theme strip --------------------------------------------------

ThemePickerSpec SampleThemes() {
  ThemePickerSpec picker;
  picker.x = 41;
  picker.y = 70;
  picker.selected = "mint";
  return picker;
}

// The eight swatches in one row, 232 wide and as high
// as the page draws it (OverlayManager::kThemePickerHeight), with the
// keyboard (the selected swatch has it) and the popups' shadow (rule 45).
TEST_F(OverlayManagerTest, TheThemeStripIsItsBoxWithTheKeyboard) {
  const uint32_t id =
      manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.ThemePickerOpen(kShell));
  EXPECT_FALSE(manager_.IconPickerOpen(kShell));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect,
            (OverlayRect{41, 70, 232, OverlayManager::kThemePickerHeight}));
  EXPECT_EQ(OverlayManager::kThemePickerWidth, 232);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, kPopupShadow);
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(41 - 30, 70 - 22)));
  EXPECT_TRUE(Has(posts, MakeOverlayOpenThemePicker(id, SampleThemes())));
  EXPECT_TRUE(JsonEq("{\"v\":1,\"type\":\"open\",\"id\":" + std::to_string(id) +
                         ",\"kind\":\"theme_picker\",\"x\":41,\"y\":70,"
                         "\"selected\":\"mint\"}",
                     MakeOverlayOpenThemePicker(id, SampleThemes())));
}

// A press on a swatch applies the theme and closes the strip: one kChosen
// with the built-in theme's id.
TEST_F(OverlayManagerTest, AThemeChosenAnswersTheStripOnce) {
  const uint32_t id =
      manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id, "coral"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kChosen);
  EXPECT_EQ(answers_.last().id, "coral");
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  EXPECT_FALSE(port_.hides.empty());
  manager_.OnOverlayMessage(kShell, Choose(id, "iris"));
  EXPECT_EQ(answers_.count(), 1u);
}

// What is no built-in theme id is no choice (an icon value neither): the
// strip stays, and it has no button and no other way out from the page.
TEST_F(OverlayManagerTest, AChoiceThatIsNoThemeLeavesTheStripOpen) {
  const uint32_t id =
      manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  for (const char* item :
       {"", "Coral", "nope", "phi:phi-icon-bell", "coral ", "pure/"}) {
    manager_.OnOverlayMessage(kShell, Choose(id, item));
    EXPECT_TRUE(manager_.ThemePickerOpen(kShell)) << item;
  }
  manager_.OnOverlayMessage(kShell, Button(id, "reset"));
  manager_.OnOverlayMessage(kShell, Button(id, "page"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "key"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "resize"));
  EXPECT_TRUE(manager_.ThemePickerOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
}

// An icon picker does not take a theme id as an icon, nor the strip an icon.
TEST_F(OverlayManagerTest, EachPickerTakesOnlyItsOwnKindOfValue) {
  uint32_t id =
      manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id, "coral"));
  EXPECT_TRUE(manager_.IconPickerOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
  id = manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  EXPECT_EQ(answers_.count(), 1u);  // the icon picker was replaced
  manager_.OnOverlayMessage(kShell, Choose(id, "phi:phi-icon-bell"));
  EXPECT_TRUE(manager_.ThemePickerOpen(kShell));
  EXPECT_EQ(answers_.count(), 1u);
}

// The close rules are the icon picker's: Escape (the page), a press outside
// (which reaches what is below), the window losing the activation, a Space
// switch, a resize, a shortcut.
TEST_F(OverlayManagerTest, TheThemeStripClosesAsThePopupsDo) {
  uint32_t id =
      manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kEscape);

  manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  manager_.OnOutsidePress(kOther);
  EXPECT_TRUE(manager_.ThemePickerOpen(kShell));
  manager_.OnOutsidePress(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kOutsideClick);

  manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  manager_.OnShellDeactivated(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kDeactivated);

  manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  manager_.OnSpaceSwitched(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kSpaceSwitch);

  manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  manager_.SetContentArea(kShell, {260, 40, 740, 560});  // the same
  EXPECT_TRUE(manager_.ThemePickerOpen(kShell));
  manager_.SetContentArea(kShell, {200, 40, 800, 560});
  EXPECT_EQ(answers_.last().reason, DismissReason::kResize);

  manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  manager_.OnShortcut(kShell);
  EXPECT_EQ(answers_.last().reason, DismissReason::kKey);

  EXPECT_EQ(answers_.count(), 6u);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

// Another menu or pop-up opening closes it (and it closes them); a dialog
// refuses it.
TEST_F(OverlayManagerTest, AMenuReplacesTheThemeStripAndADialogRefusesIt) {
  const uint32_t id =
      manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  Answers menu;
  manager_.OpenMenu(kShell, SampleMenu(), menu.Callback());
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  // A choice for the replaced strip reaches nobody.
  manager_.OnOverlayMessage(kShell, Choose(id, "coral"));
  EXPECT_EQ(answers_.count(), 1u);
  EXPECT_EQ(menu.count(), 0u);

  manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  EXPECT_EQ(menu.last().reason, DismissReason::kReplaced);
  manager_.OpenIconPicker(kShell, SamplePicker(), {});
  EXPECT_EQ(answers_.last().reason, DismissReason::kReplaced);
  EXPECT_EQ(answers_.count(), 2u);

  manager_.OpenDialog(kShell, SampleDialog(), {});
  EXPECT_EQ(manager_.OpenThemePicker(kShell, SampleThemes(), {}), 0u);
  EXPECT_FALSE(manager_.ThemePickerOpen(kShell));
}

// Activating the window gives the open strip the keyboard again in its own
// box.
TEST_F(OverlayManagerTest, ActivatingTheWindowKeepsTheThemeStripsBox) {
  ASSERT_GT(manager_.OpenThemePicker(kShell, SampleThemes(), {}), 0u);
  const size_t shown = port_.shows.size();
  manager_.OnShellActivated(kShell);
  ASSERT_EQ(port_.shows.size(), shown + 1);
  EXPECT_EQ(port_.shows.back().rect,
            (OverlayRect{41, 70, 232, OverlayManager::kThemePickerHeight}));
  EXPECT_TRUE(port_.shows.back().focus);
}

// --- the agent fog --------------------------------------------------------

// Mac EdgeFogOverlayView.swift:430-441: the fog takes every pointer event
// over the page and the keys; the sidebar is not under it.
TEST_F(OverlayManagerTest, TheFogCoversTheContentAreaWithTheKeyboard) {
  TakePosts();
  manager_.SetFog(kShell, FogSpec{"mint"});
  ASSERT_FALSE(port_.shows.empty());
  // The window is the client area; the page takes the pointer on the
  // content area only.
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_TRUE(manager_.HasFog(kShell));
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(0, 0)));
  ASSERT_FALSE(posts.empty());
  EXPECT_NE(posts.back().find("\"kind\":\"fog\""), std::string::npos);
  EXPECT_TRUE(
      OverlayHas(posts.back(), R"({"x":260,"y":40,"width":740,"height":560})"))
      << posts.back();
  EXPECT_NE(posts.back().find("\"theme\":\"mint\""), std::string::npos);
}

TEST_F(OverlayManagerTest, TheSameFogAgainChangesNothing) {
  manager_.SetFog(kShell, FogSpec{""});
  const size_t shows = port_.shows.size();
  TakePosts();
  manager_.SetFog(kShell, FogSpec{""});
  EXPECT_EQ(port_.shows.size(), shows);
  EXPECT_TRUE(TakePosts().empty());
}

TEST_F(OverlayManagerTest, ClearingTheFogClosesItAndHidesTheOverlay) {
  manager_.SetFog(kShell, FogSpec{""});
  TakePosts();
  manager_.ClearFog(kShell);
  EXPECT_FALSE(manager_.HasFog(kShell));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  const std::vector<std::string> posts = TakePosts();
  ASSERT_EQ(posts.size(), 1u);
  EXPECT_NE(posts[0].find("\"type\":\"close\""), std::string::npos);
  // Clearing again does nothing.
  manager_.ClearFog(kShell);
  EXPECT_EQ(port_.hides.size(), 1u);
}

// A menu takes the pointer over the whole area as ever; when it closes the
// fog is still there, with the keyboard, and the overlay is never hidden in
// between.
TEST_F(OverlayManagerTest, AMenuOpensAboveTheFogAndLeavesItAsItWas) {
  manager_.SetFog(kShell, FogSpec{""});
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kFull});
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_TRUE(port_.hides.empty());
  EXPECT_TRUE(manager_.HasFog(kShell));
}

// The downloads popup (in the sidebar) and the fog share one region: their
// bounding box; its shadow is inside the window,
// the client area; a press on the fog closes the popup (the page says
// "outside").
TEST_F(OverlayManagerTest, APopupOverTheFogTakesTheirBoundingBox) {
  manager_.SetFog(kShell, FogSpec{""});
  const uint32_t id =
      manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  ASSERT_NE(id, 0u);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{12, 40, 988, 560}}));
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kOutsideClick);
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_EQ(port_.shows.back().rect, kFull);
}

TEST_F(OverlayManagerTest, TheFogFollowsTheContentArea) {
  manager_.SetFog(kShell, FogSpec{""});
  TakePosts();
  manager_.SetContentArea(kShell, {300, 40, 700, 560});
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{300, 40, 700, 560}}));
  const std::vector<std::string> posts = TakePosts();
  ASSERT_FALSE(posts.empty());
  EXPECT_NE(posts.back().find("\"x\":300"), std::string::npos);
}

// A shell that was not active could not take the keyboard (rule 30): it
// takes it when it becomes active.
TEST_F(OverlayManagerTest, TheFogTakesTheKeyboardWhenTheShellIsActivated) {
  manager_.SetFog(kShell, FogSpec{""});
  const size_t shows = port_.shows.size();
  manager_.OnShellActivated(kShell);
  ASSERT_EQ(port_.shows.size(), shows + 1);
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlayManagerTest, AReloadedPageIsToldTheFogAgain) {
  manager_.SetFog(kShell, FogSpec{""});
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedPageReloaded);
  TakePosts();
  manager_.OnOverlayReady(kShell);
  const std::vector<std::string> posts = TakePosts();
  ASSERT_FALSE(posts.empty());
  EXPECT_NE(posts.back().find("\"kind\":\"fog\""), std::string::npos);
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlayManagerTest, TheFogIsPerShell) {
  manager_.SetContentArea(kOther, {260, 40, 740, 560});
  manager_.OnOverlayReady(kOther);
  manager_.SetFog(kShell, FogSpec{""});
  EXPECT_FALSE(manager_.HasFog(kOther));
  for (const auto& show : port_.shows) {
    EXPECT_EQ(show.shell, kShell);
  }
}

// --- the agent pill --------------------------------------------------------

AgentPillSpec Pill(bool user) {
  AgentPillSpec pill;
  pill.name = "Claude Code";
  pill.mark = "agent-claude";
  pill.caption = user ? "Agent paused" : "Agent is working";
  pill.user = user;
  return pill;
}

// The id of the last pill told to the page, 0 for none.
uint32_t PillId(const std::vector<std::string>& posts) {
  uint32_t id = 0;
  for (const std::string& post : posts) {
    if (post.find("\"kind\":\"agent_pill\"") != std::string::npos) {
      id = OverlayId(post);
    }
  }
  return id;
}

std::string PillBox(uint32_t id, int x, int y, int width, int height) {
  return "{\"v\":1,\"type\":\"pill_box\",\"id\":" + std::to_string(id) +
         ",\"x\":" + std::to_string(x) + ",\"y\":" + std::to_string(y) +
         ",\"width\":" + std::to_string(width) +
         ",\"height\":" + std::to_string(height) + "}";
}

std::string PillButton(uint32_t id, const char* button) {
  return "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
         ",\"button\":\"" + button + "\"}";
}

// Mac AgentSpaceOverlayView (PILL :238-243, :303-334): the pill sits above
// the fog, inside the content area the fog already takes with the keyboard.
TEST_F(OverlayManagerTest, ThePillOverTheFogIsInsideItsRectangle) {
  manager_.SetFog(kShell, FogSpec{""});
  TakePosts();
  manager_.SetAgentPill(kShell, Pill(false), {});
  EXPECT_TRUE(manager_.HasAgentPill(kShell));
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
  const std::vector<std::string> posts = TakePosts();
  ASSERT_EQ(posts.size(), 1u);
  EXPECT_EQ(posts[0], MakeOverlayOpenAgentPill(PillId(posts), Pill(false),
                                               {260, 40, 740, 560}));
}

// Without the fog the overlay is the pill's box alone and
// takes no keyboard, so the page beside it gets every press. Until the page
// says where its box is, the band the pill may take at the bottom (Mac:
// 40 high, 24 above the bottom, 16 from either side, PILL :316-326).
TEST_F(OverlayManagerTest, ThePillAloneTakesItsBoxWithoutTheKeyboard) {
  manager_.SetAgentPill(kShell, Pill(true), {});
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{276, 536, 708, 40}));
  EXPECT_FALSE(port_.shows.back().focus);
  const uint32_t id = PillId(TakePosts());
  ASSERT_NE(id, 0u);
  manager_.OnOverlayMessage(kShell, PillBox(id, 510, 536, 240, 40));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{510, 536, 240, 40}));
  EXPECT_FALSE(port_.shows.back().focus);
  // A box for another item, or an empty one, changes nothing.
  const size_t shows = port_.shows.size();
  manager_.OnOverlayMessage(kShell, PillBox(id + 50, 1, 1, 9, 9));
  manager_.OnOverlayMessage(kShell, PillBox(id, 1, 1, 0, 9));
  EXPECT_EQ(port_.shows.size(), shows);
}

// Mac hideAgentAnimationOverlay (WebContentViewController.swift:4258-4268):
// with the fog gone the keyboard goes back to the page. The overlay is
// hidden first (only a hide gives it back, shell rule 31), then shown in
// the pill's box without it.
TEST_F(OverlayManagerTest, TheFogGoingGivesTheKeyboardBackAndLeavesThePill) {
  manager_.SetFog(kShell, FogSpec{""});
  manager_.SetAgentPill(kShell, Pill(false), {});
  const uint32_t id = PillId(TakePosts());
  manager_.OnOverlayMessage(kShell, PillBox(id, 510, 536, 240, 40));
  port_.hides.clear();
  manager_.ClearFog(kShell);
  manager_.SetAgentPill(kShell, Pill(true), {});
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{510, 536, 240, 40}));
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_TRUE(manager_.HasAgentPill(kShell));
}

// --- The fog over one pane ---------------------------------------------------

// The right pane of a vertical split, as shares of the content area.
constexpr ContentShare kRightPane{0.5, 0, 1, 1};
// kRightPane of kContent.
const OverlayRect kRightRect{630, 40, 370, 560};

FogSpec PaneFog(bool keyboard) {
  FogSpec fog;
  fog.part = kRightPane;
  fog.keyboard = keyboard;
  return fog;
}

// Mac WebContentViewController.swift:4303-4319: a driven user tab's mask
// lies over that tab's pane only; the other pane, the sidebar and the
// address field stay the user's, and the keyboard is taken only while the
// tab is the focused one (:4317-4318).
TEST_F(OverlayManagerTest, APaneFogCoversItsPaneOnly) {
  TakePosts();
  manager_.SetFog(kShell, PaneFog(/*keyboard=*/true));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kRightRect});
  EXPECT_TRUE(port_.shows.back().focus);
  const std::vector<std::string> posts = TakePosts();
  ASSERT_FALSE(posts.empty());
  EXPECT_TRUE(
      OverlayHas(posts.back(), R"({"x":630,"y":40,"width":370,"height":560})"))
      << posts.back();
}

TEST_F(OverlayManagerTest, APaneFogWithoutTheKeyboardLeavesItWhereItIs) {
  manager_.SetFog(kShell, PaneFog(/*keyboard=*/false));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_FALSE(port_.shows.back().focus);
  // The shell activated: the fog still does not take it.
  const size_t shows = port_.shows.size();
  manager_.OnShellActivated(kShell);
  for (size_t i = shows; i < port_.shows.size(); ++i) {
    EXPECT_FALSE(port_.shows[i].focus);
  }
}

// The tab stops being the focused one (the user pressed the other pane):
// the keyboard the fog took is given back (a hide gives it back, shell rule
// 31) and the fog stays.
TEST_F(OverlayManagerTest, APaneFogLettingTheKeyboardGoGivesItBack) {
  manager_.SetFog(kShell, PaneFog(/*keyboard=*/true));
  port_.hides.clear();
  manager_.SetFog(kShell, PaneFog(/*keyboard=*/false));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kRightRect});
  EXPECT_TRUE(manager_.HasFog(kShell));
}

// The pill sits in the pane it belongs to, and over a pane fog it takes the
// pointer in its own box too.
TEST_F(OverlayManagerTest, APanePillSitsInItsPane) {
  manager_.SetFog(kShell, PaneFog(/*keyboard=*/false));
  TakePosts();
  AgentPillSpec pill = Pill(false);
  pill.part = kRightPane;
  manager_.SetAgentPill(kShell, pill, {});
  const std::vector<std::string> posts = TakePosts();
  ASSERT_EQ(posts.size(), 1u);
  EXPECT_EQ(posts[0],
            MakeOverlayOpenAgentPill(PillId(posts), pill, kRightRect));
  manager_.OnOverlayMessage(kShell, PillBox(PillId(posts), 700, 536, 240, 40));
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kRightRect, {700, 536, 240, 40}}));
}

// Alone (the user holds the tab: no fog) the pill's default box is the band
// at the bottom of its pane.
TEST_F(OverlayManagerTest, APanePillAloneTakesTheBandOfItsPane) {
  AgentPillSpec pill = Pill(true);
  pill.part = kRightPane;
  manager_.SetAgentPill(kShell, pill, {});
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{646, 536, 338, 40}));
}

// The pane follows the content area: a resized window needs no new spec.
TEST_F(OverlayManagerTest, APaneFogFollowsTheContentArea) {
  manager_.SetFog(kShell, PaneFog(/*keyboard=*/true));
  manager_.SetContentArea(kShell, {260, 40, 940, 560});
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{730, 40, 470, 560}}));
}

// PILL :854-863: the pill's buttons; the page names which.
TEST_F(OverlayManagerTest, APillButtonReachesItsHandler) {
  std::vector<std::string> pressed;
  manager_.SetAgentPill(
      kShell, Pill(true),
      [&pressed](phi_framework::ShellId shell, const std::string& button) {
        EXPECT_EQ(shell, kShell);
        pressed.push_back(button);
      });
  const uint32_t id = PillId(TakePosts());
  manager_.OnOverlayMessage(kShell, PillButton(id, "hand_back"));
  manager_.OnOverlayMessage(kShell, PillButton(id, "finish"));
  manager_.OnOverlayMessage(kShell, PillButton(id, "take_control"));
  manager_.OnOverlayMessage(kShell, PillButton(id, "submit"));
  manager_.OnOverlayMessage(kShell, PillButton(id + 7, "finish"));
  EXPECT_EQ(pressed,
            (std::vector<std::string>{"hand_back", "finish", "take_control"}));
  EXPECT_TRUE(manager_.HasAgentPill(kShell)) << "the client takes it away";
}

TEST_F(OverlayManagerTest, ThePillChangesInPlaceAndGoesWhenCleared) {
  manager_.SetAgentPill(kShell, Pill(true), {});
  const uint32_t id = PillId(TakePosts());
  manager_.SetAgentPill(kShell, Pill(true), {});
  EXPECT_TRUE(TakePosts().empty());
  AgentPillSpec failed = Pill(true);
  failed.caption = "no network";
  failed.error = true;
  manager_.SetAgentPill(kShell, failed, {});
  EXPECT_EQ(TakePosts(), (std::vector<std::string>{MakeOverlayOpenAgentPill(
                             id, failed, {260, 40, 740, 560})}));
  manager_.ClearAgentPill(kShell);
  EXPECT_FALSE(manager_.HasAgentPill(kShell));
  EXPECT_EQ(TakePosts(), (std::vector<std::string>{MakeOverlayClose(id)}));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
}

TEST_F(OverlayManagerTest, AReloadedPageIsToldThePillAgain) {
  manager_.SetAgentPill(kShell, Pill(true), {});
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedPageReloaded);
  TakePosts();
  manager_.OnOverlayReady(kShell);
  EXPECT_NE(PillId(TakePosts()), 0u);
}

// --- the handoff card ------------------------------------------------------

HandoffCardSpec Card(const char* body = "Sign in, please") {
  return HandoffCardSpec{body};
}

uint32_t CardId(const std::vector<std::string>& posts) {
  uint32_t id = 0;
  for (const std::string& post : posts) {
    if (post.find("\"kind\":\"handoff_card\"") != std::string::npos) {
      id = OverlayId(post);
    }
  }
  return id;
}

// Mac's panel is centred on the window (AgentSpaceManager.swift:1070-1075)
// and never takes the keyboard (:1049-1052): the overlay is the card's box
// alone, quiet, so a press beside it reaches the page. Until the page says
// where its box is, a guess centred in the content area (260, 40, 740 x
// 560).
TEST_F(OverlayManagerTest, TheCardAloneTakesItsBoxWithoutTheKeyboard) {
  manager_.SetHandoffCard(kShell, Card(), {});
  EXPECT_TRUE(manager_.HasHandoffCard(kShell));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{470, 230, 320, 180}));
  EXPECT_FALSE(port_.shows.back().focus);
  const std::vector<std::string> posts = TakePosts();
  const uint32_t id = CardId(posts);
  ASSERT_NE(id, 0u);
  // The page's own top left first, then the card.
  ASSERT_EQ(posts.size(), 2u);
  EXPECT_EQ(posts[1],
            MakeOverlayOpenHandoffCard(id, Card(), {260, 40, 740, 560}));
  manager_.OnOverlayMessage(kShell, PillBox(id, 470, 211, 320, 218));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{470, 211, 320, 218}));
  EXPECT_FALSE(port_.shows.back().focus);
  // A box for another item, or an empty one, changes nothing.
  const size_t shows = port_.shows.size();
  manager_.OnOverlayMessage(kShell, PillBox(id + 50, 1, 1, 9, 9));
  manager_.OnOverlayMessage(kShell, PillBox(id, 1, 1, 0, 9));
  EXPECT_EQ(port_.shows.size(), shows);
}

TEST_F(OverlayManagerTest, TheCardsButtonsReachItsHandlerAndItStays) {
  std::vector<std::string> pressed;
  manager_.SetHandoffCard(
      kShell, Card(),
      [&pressed](phi_framework::ShellId shell, const std::string& button) {
        EXPECT_EQ(shell, kShell);
        pressed.push_back(button);
      });
  const uint32_t id = CardId(TakePosts());
  manager_.OnOverlayMessage(kShell, PillButton(id, "switch"));
  manager_.OnOverlayMessage(kShell, PillButton(id, "later"));
  manager_.OnOverlayMessage(kShell, PillButton(id, "finish"));
  manager_.OnOverlayMessage(kShell, PillButton(id + 7, "later"));
  EXPECT_EQ(pressed, (std::vector<std::string>{"switch", "later"}));
  EXPECT_TRUE(manager_.HasHandoffCard(kShell)) << "the client takes it away";
}

TEST_F(OverlayManagerTest, TheCardChangesInPlaceAndGoesWhenCleared) {
  manager_.SetHandoffCard(kShell, Card(), {});
  const uint32_t id = CardId(TakePosts());
  manager_.SetHandoffCard(kShell, Card(), {});
  EXPECT_TRUE(TakePosts().empty());
  manager_.SetHandoffCard(kShell, Card("Solve the captcha"), {});
  EXPECT_EQ(TakePosts(),
            (std::vector<std::string>{MakeOverlayOpenHandoffCard(
                id, Card("Solve the captcha"), {260, 40, 740, 560})}));
  manager_.ClearHandoffCard(kShell);
  EXPECT_FALSE(manager_.HasHandoffCard(kShell));
  EXPECT_EQ(TakePosts(), (std::vector<std::string>{MakeOverlayClose(id)}));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
}

// The card is above the fog and the pill: the fog's rectangle (with the
// keyboard) holds it; the pill's box and the card's box together are the
// overlay without the fog, and the keyboard stays with the page.
TEST_F(OverlayManagerTest, TheCardIsInsideTheFogAndBesideThePill) {
  manager_.SetFog(kShell, FogSpec{""});
  manager_.SetHandoffCard(kShell, Card(), {});
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
  manager_.ClearFog(kShell);
  manager_.SetAgentPill(kShell, Pill(true), {});
  const uint32_t pill = PillId(TakePosts());
  manager_.OnOverlayMessage(kShell, PillBox(pill, 510, 536, 240, 40));
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{470, 230, 320, 346}));
  EXPECT_FALSE(port_.shows.back().focus);
}

// A menu or a dialog opens over it as it does over the pill: the card stays,
// underneath, and is told nothing.
TEST_F(OverlayManagerTest, AModalItemOpensOverTheCardAndTheCardStays) {
  manager_.SetHandoffCard(kShell, Card(), {});
  TakePosts();
  MenuSpec menu;
  menu.x = 300;
  menu.y = 100;
  menu.items.push_back(Item("a"));
  ASSERT_NE(manager_.OpenMenu(kShell, menu, {}), 0u);
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{0, 0, 100000, 100000}));
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_TRUE(manager_.HasHandoffCard(kShell));
  for (const std::string& post : TakePosts()) {
    EXPECT_EQ(post.find("handoff_card"), std::string::npos) << post;
  }
}

TEST_F(OverlayManagerTest, AReloadedPageIsToldTheCardAgain) {
  manager_.SetHandoffCard(kShell, Card(), {});
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedPageReloaded);
  TakePosts();
  manager_.OnOverlayReady(kShell);
  EXPECT_NE(CardId(TakePosts()), 0u);
}

// --- the group overview ----------------------------------------------------

GroupOverviewSpec Overview() {
  GroupOverviewSpec overview;
  overview.title = "Work";
  overview.color = "blue";
  overview.cards = {{1, "T1", "https://t1/", 0, 0, ""},
                    {2, "", "https://two/", 7, 0, ""}};
  return overview;
}

// The id of the last overview told to the page, 0 for none.
uint32_t OverviewId(const std::vector<std::string>& posts) {
  uint32_t id = 0;
  for (const std::string& post : posts) {
    if (post.find("\"kind\":\"group_overview\"") != std::string::npos) {
      id = OverlayId(post);
    }
  }
  return id;
}

std::string OverviewCard(uint32_t id, const char* action, int tab) {
  return "{\"v\":1,\"type\":\"overview_card\",\"id\":" + std::to_string(id) +
         ",\"action\":\"" + action + "\",\"tab\":" + std::to_string(tab) + "}";
}

// Mac GroupOverviewView.swift:267-311 (the overview fills the web content
// area) and GroupOverviewViewController.swift:79-91 (it takes Escape): the
// overlay is the content area, with the keyboard, as the fog's.
TEST_F(OverlayManagerTest,
       TheGroupOverviewCoversTheContentAreaWithTheKeyboard) {
  TakePosts();
  manager_.SetGroupOverview(kShell, Overview(), {});
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_TRUE(manager_.HasGroupOverview(kShell));
  const std::vector<std::string> posts = TakePosts();
  ASSERT_FALSE(posts.empty());
  const std::string& open = posts.back();
  EXPECT_NE(open.find("\"kind\":\"group_overview\""), std::string::npos);
  EXPECT_TRUE(OverlayHas(open, R"({"x":260,"y":40,"width":740,"height":560})"));
  EXPECT_NE(open.find("\"title\":\"Work\""), std::string::npos);
  EXPECT_NE(open.find("\"color\":\"blue\""), std::string::npos);
  EXPECT_TRUE(JsonEq(
      R"([{"tab":1,"title":"T1","url":"https://t1/","favicon":0,"picture":0},)"
      R"({"tab":2,"title":"","url":"https://two/","favicon":7,"picture":0}])",
      OverlayMember(open, "cards")));
}

TEST_F(OverlayManagerTest, TheSameGroupOverviewAgainChangesNothing) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  const size_t shows = port_.shows.size();
  TakePosts();
  manager_.SetGroupOverview(kShell, Overview(), {});
  EXPECT_EQ(port_.shows.size(), shows);
  EXPECT_TRUE(TakePosts().empty());
}

TEST_F(OverlayManagerTest, AChangedGroupOverviewIsToldAgainWithTheSameId) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  const uint32_t id = OverviewId(TakePosts());
  GroupOverviewSpec fewer = Overview();
  fewer.cards.pop_back();
  manager_.SetGroupOverview(kShell, fewer, {});
  const std::vector<std::string> posts = TakePosts();
  EXPECT_EQ(OverviewId(posts), id);
  EXPECT_EQ(posts.back().find("https://two/"), std::string::npos);
}

TEST_F(OverlayManagerTest, ClearingTheGroupOverviewClosesItAndHidesTheOverlay) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  TakePosts();
  manager_.ClearGroupOverview(kShell);
  EXPECT_FALSE(manager_.HasGroupOverview(kShell));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  const std::vector<std::string> posts = TakePosts();
  ASSERT_EQ(posts.size(), 1u);
  EXPECT_NE(posts[0].find("\"type\":\"close\""), std::string::npos);
  manager_.ClearGroupOverview(kShell);
  EXPECT_EQ(port_.hides.size(), 1u);
}

// GroupOverviewViewController.swift:49-63: a card's press, a card's close
// button, the header's close button (and Escape, which the page sends as
// the close button).
TEST_F(OverlayManagerTest, TheGroupOverviewsAnswersReachItsHandler) {
  std::vector<std::string> got;
  manager_.SetGroupOverview(
      kShell, Overview(),
      [&got](phi_framework::ShellId, OverlayManager::OverviewAnswer answer,
             int32_t tab, const std::string&) {
        const char* name =
            answer == OverlayManager::OverviewAnswer::kSelect     ? "select"
            : answer == OverlayManager::OverviewAnswer::kCloseTab ? "close_tab"
                                                                  : "close";
        got.push_back(std::string(name) + " " + std::to_string(tab));
      });
  const uint32_t id = OverviewId(TakePosts());
  manager_.OnOverlayMessage(kShell, OverviewCard(id, "select", 2));
  manager_.OnOverlayMessage(kShell, OverviewCard(id, "close", 1));
  manager_.OnOverlayMessage(kShell, Button(id, "close"));
  // Not the overview's id, an unknown action, no tab: dropped.
  manager_.OnOverlayMessage(kShell, OverviewCard(id + 100, "select", 2));
  manager_.OnOverlayMessage(kShell, OverviewCard(id, "open", 2));
  manager_.OnOverlayMessage(kShell,
                            "{\"v\":1,\"type\":\"overview_card\",\"id\":" +
                                std::to_string(id) + ",\"action\":\"select\"}");
  EXPECT_EQ(got,
            (std::vector<std::string>{"select 2", "close_tab 1", "close 0"}));
}

TEST_F(OverlayManagerTest, TheGroupOverviewFollowsTheContentArea) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  TakePosts();
  manager_.SetContentArea(kShell, {300, 40, 700, 560});
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{300, 40, 700, 560}}));
  const std::vector<std::string> posts = TakePosts();
  ASSERT_FALSE(posts.empty());
  EXPECT_NE(posts.back().find("\"x\":300"), std::string::npos);
}

TEST_F(OverlayManagerTest, TheGroupOverviewTakesTheKeyboardOnActivation) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  const size_t shows = port_.shows.size();
  manager_.OnShellActivated(kShell);
  ASSERT_EQ(port_.shows.size(), shows + 1);
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlayManagerTest, AReloadedPageIsToldTheGroupOverviewAgain) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  manager_.OnOverlayDismissed(kShell,
                              phi_framework::kOverlayDismissedPageReloaded);
  TakePosts();
  manager_.OnOverlayReady(kShell);
  EXPECT_NE(OverviewId(TakePosts()), 0u);
  EXPECT_TRUE(port_.shows.back().focus);
}

// The fog and the overview share the content area; clearing one leaves the
// other up with the keyboard.
TEST_F(OverlayManagerTest, TheFogAndTheGroupOverviewShareTheContentArea) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  manager_.SetFog(kShell, FogSpec{""});
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  manager_.ClearFog(kShell);
  EXPECT_TRUE(port_.hides.empty());
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
}

// --- the overlay window under a cover -------------------------------------

// A right press on a sidebar row while the group
// overview showed made the whole Phi window flicker. Mac shows the menu as
// an AppKit menu window and leaves the overview as it is
// (SideBarOutlineView.swift:403-407). Here the menu shares the overlay with
// the overview: a window that moves or changes its size shows the page's
// last picture once at its new place (as measured). So while the fog or
// the overview is up the window stays the client
// area, and only where the page takes the pointer changes (rule 52).
class OverlayCoverTest : public OverlayManagerTest {
 protected:
  using Window = std::pair<OverlayRect, OverlayMargin>;
  static Window WindowOf(const FakeOverlayPort::ShowCall& call) {
    return {call.rect, call.margin};
  }
  void Cover(bool fog) {
    if (fog) {
      manager_.SetFog(kShell, FogSpec{""});
    } else {
      manager_.SetGroupOverview(kShell, Overview(), {});
    }
  }
  // Opens an item over the cover and closes it again: every call keeps the
  // cover's window; the regions are `open_regions` while it is open and the
  // content area after; the page's origin is not posted again; nothing
  // hides.
  void ExpectOnlyTheRegionsChange(
      bool fog,
      const std::function<uint32_t()>& open,
      const std::function<void(uint32_t)>& close,
      const std::vector<OverlayRect>& open_regions) {
    Cover(fog);
    ASSERT_FALSE(port_.shows.empty());
    const Window window = WindowOf(port_.shows.back());
    const size_t from = port_.shows.size();
    TakePosts();
    const uint32_t id = open();
    ASSERT_NE(id, 0u);
    ASSERT_GT(port_.shows.size(), from);
    EXPECT_EQ(port_.shows.back().regions, open_regions);
    EXPECT_TRUE(port_.shows.back().focus);
    EXPECT_FALSE(HasLayout(TakePosts()));
    close(id);
    EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
    EXPECT_TRUE(port_.shows.back().focus);
    EXPECT_FALSE(HasLayout(TakePosts()));
    for (size_t i = from; i < port_.shows.size(); ++i) {
      EXPECT_EQ(WindowOf(port_.shows[i]), window) << "call " << i;
    }
    EXPECT_TRUE(port_.hides.empty());
  }
  void Menu(bool fog) {
    ExpectOnlyTheRegionsChange(
        fog,
        [this] {
          return manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
        },
        [this](uint32_t id) {
          manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
        },
        {kFull});
  }
  void Dialog(bool fog) {
    ExpectOnlyTheRegionsChange(
        fog,
        [this] {
          return manager_.OpenDialog(kShell, SampleDialog(),
                                     answers_.Callback());
        },
        [this](uint32_t id) {
          manager_.OnOverlayMessage(kShell, Button(id, "cancel"));
        },
        {kFull});
  }
  void Downloads(bool fog) {
    // The popup and the content area as one region, as the rectangle was.
    ExpectOnlyTheRegionsChange(
        fog,
        [this] {
          return manager_.OpenDownloads(kShell, SampleDownloads(),
                                        answers_.Callback());
        },
        [this](uint32_t id) {
          manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
        },
        {{12, 40, 988, 560}});
  }
};

TEST_F(OverlayCoverTest, AMenuOverTheGroupOverviewChangesOnlyTheRegions) {
  Menu(false);
}

TEST_F(OverlayCoverTest, ADialogOverTheGroupOverviewChangesOnlyTheRegions) {
  Dialog(false);
}

TEST_F(OverlayCoverTest, DownloadsOverTheGroupOverviewChangeOnlyTheRegions) {
  Downloads(false);
}

TEST_F(OverlayCoverTest, AMenuOverTheFogChangesOnlyTheRegions) {
  Menu(true);
}

TEST_F(OverlayCoverTest, ADialogOverTheFogChangesOnlyTheRegions) {
  Dialog(true);
}

TEST_F(OverlayCoverTest, DownloadsOverTheFogChangeOnlyTheRegions) {
  Downloads(true);
}

// A notice that comes and goes over the overview: the same window, never
// hidden (it was shown as a quiet strip first, then hidden and shown again).
TEST_F(OverlayCoverTest, ANoticeOverTheGroupOverviewKeepsTheWindow) {
  Cover(false);
  const Window window = WindowOf(port_.shows.back());
  const size_t from = port_.shows.size();
  const uint32_t notice =
      manager_.ShowNotice(kShell, {"Saved", 0}, answers_.Callback());
  ASSERT_NE(notice, 0u);
  manager_.CloseNotice(kShell, notice);
  for (size_t i = from; i < port_.shows.size(); ++i) {
    EXPECT_EQ(WindowOf(port_.shows[i]), window) << "call " << i;
    EXPECT_TRUE(port_.shows[i].focus) << "call " << i;
  }
  EXPECT_TRUE(port_.hides.empty());
  EXPECT_TRUE(manager_.HasGroupOverview(kShell));
}

// TakeKeyboard shows again with the regions it has: a plain ShowOverlay
// would make the rectangle (the client area) the one region.
TEST_F(OverlayCoverTest, TakingTheKeyboardKeepsTheRegions) {
  Cover(false);
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  const size_t from = port_.shows.size();
  manager_.OnShellActivated(kShell);
  ASSERT_EQ(port_.shows.size(), from + 1);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{{12, 40, 988, 560}}));
}

// A shell whose page is not ready yet: nothing is shown; once ready, the
// cover's window with the content area as its region.
TEST_F(OverlayCoverTest, AShellNotReadyYetShowsTheCoverOnceReady) {
  manager_.SetContentArea(kOther, kContent);
  manager_.SetGroupOverview(kOther, Overview(), {});
  for (const auto& call : port_.shows) {
    EXPECT_NE(call.shell, kOther);
  }
  manager_.OnOverlayReady(kOther);
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().shell, kOther);
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  EXPECT_TRUE(port_.shows.back().focus);
}

// A quiet strip that becomes a cover grows to the whole area while it takes
// the keyboard: hidden first, as before; only a
// window that keeps its place takes the keyboard back without a hide.
TEST_F(OverlayCoverTest, AQuietStripThatBecomesACoverIsHiddenFirst) {
  manager_.ShowNotice(kShell, {"n", 0}, {});
  ASSERT_FALSE(port_.shows.empty());
  ASSERT_FALSE(port_.shows.back().focus);
  const size_t from = port_.shows.size();
  Cover(false);
  ASSERT_EQ(port_.hides.size(), 1u);
  EXPECT_EQ(port_.hide_at, std::vector<size_t>{from});
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().rect, kFull);
}

// The shell page asks for the keyboard (a sidebar field) while the
// cover holds it. The overlay lets it go in place: hidden and shown again
// without the keyboard in one go, the same window, margin and regions, and
// nothing posted to the page (no layout: the page sees no change).
class OverlayLendTest : public OverlayCoverTest {
 protected:
  void ExpectLentInPlace(bool fog) {
    Cover(fog);
    ASSERT_FALSE(port_.shows.empty());
    ASSERT_TRUE(port_.shows.back().focus);
    const FakeOverlayPort::ShowCall shown = port_.shows.back();
    const size_t from = port_.shows.size();
    TakePosts();
    manager_.LendKeyboard(kShell);
    ASSERT_EQ(port_.hides, std::vector<phi_framework::ShellId>{kShell});
    EXPECT_EQ(port_.hide_at, std::vector<size_t>{from});
    ASSERT_EQ(port_.shows.size(), from + 1);
    EXPECT_FALSE(port_.shows.back().focus);
    EXPECT_EQ(WindowOf(port_.shows.back()), WindowOf(shown));
    EXPECT_EQ(port_.shows.back().regions, shown.regions);
    EXPECT_TRUE(TakePosts().empty());
  }
  // Every show since `from` is without the keyboard.
  void ExpectNoKeyboardSince(size_t from) {
    for (size_t i = from; i < port_.shows.size(); ++i) {
      EXPECT_FALSE(port_.shows[i].focus) << "call " << i;
    }
  }
};

TEST_F(OverlayLendTest, TheOverviewLetsTheShellPageHaveTheKeyboardInPlace) {
  ExpectLentInPlace(false);
}

TEST_F(OverlayLendTest, TheFogLetsTheShellPageHaveTheKeyboardInPlace) {
  ExpectLentInPlace(true);
}

// While lent, nothing of the cover's own takes the keyboard back: a notice
// over it, the window activated again, a second request.
TEST_F(OverlayLendTest, WhileLentTheCoverDoesNotTakeTheKeyboardBack) {
  ExpectLentInPlace(false);
  const size_t from = port_.shows.size();
  manager_.ShowNotice(kShell, {"n", 0}, {});
  manager_.OnShellActivated(kShell);
  manager_.LendKeyboard(kShell);
  ExpectNoKeyboardSince(from);
  EXPECT_EQ(port_.hides.size(), 1u);
}

// The field ends: the cover takes the keyboard back in the same window, not
// hidden first, nothing posted.
TEST_F(OverlayLendTest, TheKeyboardComesBackInPlaceWhenTheFieldEnds) {
  ExpectLentInPlace(false);
  const FakeOverlayPort::ShowCall lent = port_.shows.back();
  const size_t from = port_.shows.size();
  manager_.ReturnKeyboard(kShell);
  ASSERT_EQ(port_.shows.size(), from + 1);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(WindowOf(port_.shows.back()), WindowOf(lent));
  EXPECT_EQ(port_.shows.back().regions, lent.regions);
  EXPECT_EQ(port_.hides.size(), 1u);
  EXPECT_FALSE(HasLayout(TakePosts()));
  // Once only.
  manager_.ReturnKeyboard(kShell);
  EXPECT_EQ(port_.shows.size(), from + 1);
}

// A menu opened meanwhile still gets the keyboard, over the same window, and
// keeps it for the cover when it closes: the lending is over.
TEST_F(OverlayLendTest, AMenuOpenedWhileLentTakesTheKeyboard) {
  ExpectLentInPlace(false);
  const Window window = WindowOf(port_.shows.back());
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  ASSERT_NE(id, 0u);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(WindowOf(port_.shows.back()), window);
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_EQ(WindowOf(port_.shows.back()), window);
  EXPECT_EQ(port_.hides.size(), 1u);
  const size_t from = port_.shows.size();
  manager_.ReturnKeyboard(kShell);
  EXPECT_EQ(port_.shows.size(), from);
}

// The overview closes while lent (Escape in the shell page, Mac's monitor):
// the overlay hides without the keyboard, so the framework leaves it in the
// shell page (rule 31 gives back only a keyboard the overlay had).
TEST_F(OverlayLendTest, TheCoverEndingWhileLentHidesWithoutTheKeyboard) {
  ExpectLentInPlace(false);
  const size_t from = port_.shows.size();
  manager_.ClearGroupOverview(kShell);
  EXPECT_EQ(port_.hides.size(), 2u);
  ExpectNoKeyboardSince(from);
  manager_.ReturnKeyboard(kShell);
  EXPECT_EQ(port_.shows.size(), from);
  // A new overview has the keyboard again.
  Cover(false);
  EXPECT_TRUE(port_.shows.back().focus);
}

// Nothing to lend: no cover, a modal item over the cover (it keeps the
// keyboard), a shell not ready.
TEST_F(OverlayLendTest, WithoutACoverOrWithAModalItemNothingChanges) {
  manager_.LendKeyboard(kShell);
  manager_.ShowNotice(kShell, {"n", 0}, {});
  const size_t quiet = port_.shows.size();
  manager_.LendKeyboard(kShell);
  EXPECT_EQ(port_.shows.size(), quiet);
  EXPECT_TRUE(port_.hides.empty());
  Cover(false);
  manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  const size_t from = port_.shows.size();
  const size_t hides = port_.hides.size();
  manager_.LendKeyboard(kShell);
  EXPECT_EQ(port_.shows.size(), from);
  EXPECT_EQ(port_.hides.size(), hides);
  manager_.ReturnKeyboard(kShell);
  EXPECT_EQ(port_.shows.size(), from);
}

// Without a cover nothing changes: a menu's window is the client area with
// no margin, its one region the same; it hides after.
TEST_F(OverlayManagerTest, WithoutACoverAMenuIsOneRegionOverTheWholeArea) {
  const uint32_t id =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kFull});
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
}

// A popup without a cover: its box with its shadow's margin, the box the one
// region.
TEST_F(OverlayManagerTest, WithoutACoverAPopupIsItsBoxWithItsShadow) {
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  const OverlayRect box = port_.shows.back().rect;
  EXPECT_EQ(box.x, 12);
  EXPECT_EQ(box.y, 52);
  EXPECT_EQ(port_.shows.back().margin, (OverlayMargin{30, 22, 30, 38}));
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{box});
}

// While the extensions popup shows, alone or with the
// menu of its Settings row over it, the window is the client area with no
// margin and the page's origin (0, 0) stays; the popup's box is the region.
// A window that changes its rectangle shows the page's last picture at its
// new place for a frame.
class ExtensionsWindowTest : public OverlayManagerTest {
 protected:
  // The popup's box for Extensions(count): Extensions() puts it at 100, 80.
  static OverlayRect Box(int height) { return {100, 80, 242, height}; }
  static std::vector<OverlayRect> One(const OverlayRect& rect) {
    return {rect};
  }
  // Every window call since `from`: the same rectangle and margin.
  void ExpectOneWindowSince(size_t from) {
    for (size_t i = from; i < port_.shows.size(); ++i) {
      EXPECT_EQ(port_.shows[i].rect, kFull) << i;
      EXPECT_EQ(port_.shows[i].margin, OverlayMargin{}) << i;
    }
  }
};

TEST_F(ExtensionsWindowTest, ThePopupOpensWithTheClientAreaAndItsBoxAsRegion) {
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_EQ(port_.shows.back().regions, One(Box(138)));
  EXPECT_TRUE(port_.shows.back().focus);
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayLayout(0, 0)));
}

TEST_F(ExtensionsWindowTest, TheMenuOpensAndClosesInTheSameWindow) {
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  TakePosts();
  const size_t from = port_.shows.size();
  const uint32_t over = manager_.OpenMenuOverExtensions(kShell, SampleMenu(),
                                                        answers_.Callback());
  ASSERT_NE(over, 0u);
  ASSERT_EQ(port_.shows.size(), from + 1);
  // The menu over it: the whole area takes the pointer, as before.
  EXPECT_EQ(port_.shows.back().regions, One(kFull));
  EXPECT_TRUE(port_.hides.empty());
  EXPECT_FALSE(HasLayout(TakePosts()));
  manager_.OnOverlayMessage(kShell, Dismiss(over, "escape"));
  ASSERT_EQ(port_.shows.size(), from + 2);
  EXPECT_EQ(port_.shows.back().regions, One(Box(138)));
  EXPECT_TRUE(manager_.ExtensionsOpen(kShell));
  EXPECT_FALSE(HasLayout(TakePosts()));
  ExpectOneWindowSince(from);
  EXPECT_TRUE(port_.hides.empty());
}

TEST_F(ExtensionsWindowTest, AChangeOfTheBoxHeightChangesTheRegionOnly) {
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  TakePosts();
  const size_t from = port_.shows.size();
  ASSERT_TRUE(manager_.PostExtensionsList(kShell, "[{},{},{},{},{}]"));
  EXPECT_EQ(port_.shows.back().regions, One(Box(176)));
  EXPECT_TRUE(manager_.PostExtensionsSite(kShell, "secure", "valid"));
  EXPECT_EQ(port_.shows.back().regions, One(Box(176 + 80 + 26)));
  EXPECT_FALSE(HasLayout(TakePosts()));
  ExpectOneWindowSince(from);
}

// The toast is drawn (the window holds the client area) and takes no
// pointer: a press on it is a press outside the overlay (rules 43, 52),
// as it was when the margin reached it.
TEST_F(ExtensionsWindowTest, AToastArrivingChangesNeitherWindowNorRegions) {
  Answers popup;
  manager_.OpenExtensions(kShell, Extensions(1), popup.Callback());
  TakePosts();
  const size_t from = port_.shows.size();
  manager_.SetToasts(kShell, "[1]");
  const std::vector<std::string> posts = TakePosts();
  EXPECT_NE(ToastsId(posts), 0u);
  EXPECT_FALSE(HasLayout(posts));
  ExpectOneWindowSince(from);
  EXPECT_EQ(port_.shows.back().regions, One(Box(138)));
  EXPECT_TRUE(port_.hides.empty());
  manager_.OnOutsidePress(kShell);
  ASSERT_EQ(popup.count(), 1u);
  EXPECT_EQ(popup.last().reason, DismissReason::kOutsideClick);
}

TEST_F(ExtensionsWindowTest, ThePopupClosingHidesTheWindow) {
  const uint32_t id =
      manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  EXPECT_FALSE(manager_.ExtensionsOpen(kShell));
}

// Guards (green before the change): the popup under the fog is the client
// area with no margin as before; the other popups keep their box and margin.
TEST_F(ExtensionsWindowTest, UnderTheFogThePopupIsStillTheClientArea) {
  manager_.SetFog(kShell, FogSpec{""});
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayLayout(0, 0)));
}

// Guard (green before the change): with the agent pill up the popup keeps
// the cover path's window, whose one region is the window itself.
TEST_F(ExtensionsWindowTest, WithThePillUpThePopupTakesTheCoverPath) {
  manager_.SetAgentPill(kShell, Pill(true), {});
  manager_.OpenExtensions(kShell, Extensions(1), answers_.Callback());
  const FakeOverlayPort::ShowCall& call = port_.shows.back();
  EXPECT_NE(call.rect, kFull);
  ASSERT_EQ(call.regions.size(), 1u);
  EXPECT_EQ(call.regions[0], call.rect);
}

TEST_F(ExtensionsWindowTest, TheOtherPopupsKeepTheirBoxAndMargin) {
  manager_.OpenIconPicker(kShell, SamplePicker(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{41, 70, 262, 280}));
  EXPECT_EQ(port_.shows.back().margin, kPopupShadow);
  manager_.OpenThemePicker(kShell, SampleThemes(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().margin, kPopupShadow);
  manager_.OpenDownloads(kShell, SampleDownloads(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{12, 52, 340, 89}));
  EXPECT_EQ(port_.shows.back().margin, kPopupShadow);
  EXPECT_EQ(port_.shows.back().regions, One(port_.shows.back().rect));
}

// --- regions without a cover ------------------------------------------

// Without a fog, an overview or a modal item the window stays the bounding
// box of what is up, but the page takes the pointer only in each item's own
// box, one region each: the web page between two of them is pressed and
// hovered (Mac AgentSpaceOverlayView.swift:867-877, the pill's own view;
// OverlayToastViewController.swift:219-240, only the toasts' frames hit).
class OverlayRegionsTest : public OverlayManagerTest {
 protected:
  // Where each item is once the pill and the card reported their boxes.
  static constexpr OverlayRect kPillBox{400, 536, 200, 40};
  static constexpr OverlayRect kCardBox{470, 211, 320, 218};
  static constexpr OverlayRect kNotices{608, 52, 380, 160};
  static constexpr OverlayRect kToast{664, 520, 320, 64};
  void ShowPill() {
    manager_.SetAgentPill(kShell, Pill(true), {});
    pill_ = PillId(TakePosts());
    manager_.OnOverlayMessage(kShell, PillBox(pill_, kPillBox.x, kPillBox.y,
                                              kPillBox.width, kPillBox.height));
  }
  void ShowCard() {
    manager_.SetHandoffCard(kShell, Card(), {});
    card_ = CardId(TakePosts());
    manager_.OnOverlayMessage(kShell, PillBox(card_, kCardBox.x, kCardBox.y,
                                              kCardBox.width, kCardBox.height));
  }
  uint32_t ShowNotice() { return manager_.ShowNotice(kShell, {"n", 0}, {}); }
  uint32_t pill_ = 0;
  uint32_t card_ = 0;
};

TEST_F(OverlayRegionsTest, ThePillAndAToastTakeTheirOwnBoxes) {
  ShowPill();
  manager_.SetToasts(kShell, "[1]");
  // The window is as before: both boxes' bounding box, the toasts' margin.
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{400, 520, 584, 64}));
  EXPECT_EQ(port_.shows.back().margin, OverlayManager::kToastMargin);
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kPillBox, kToast}));
}

TEST_F(OverlayRegionsTest, TheCardThePillAndTheNoticesTakeTheirOwnBoxes) {
  ShowPill();
  ShowCard();
  ShowNotice();
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{400, 52, 588, 524}));
  EXPECT_EQ(port_.shows.back().margin, OverlayMargin{});
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kPillBox, kCardBox, kNotices}));
}

TEST_F(OverlayRegionsTest, AllFourAreFourRegions) {
  ShowPill();
  ShowCard();
  ShowNotice();
  manager_.SetToasts(kShell, "[1]");
  EXPECT_EQ(port_.shows.back().rect, (OverlayRect{400, 52, 588, 532}));
  EXPECT_EQ(port_.shows.back().margin, OverlayManager::kToastMargin);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kPillBox, kCardBox, kNotices, kToast}));
}

TEST_F(OverlayRegionsTest, OneItemAloneIsOneRegionItsBox) {
  ShowPill();
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kPillBox});
  manager_.ClearAgentPill(kShell);
  ShowCard();
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kCardBox});
  manager_.ClearHandoffCard(kShell);
  const uint32_t notice = ShowNotice();
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kNotices});
  manager_.CloseNotice(kShell, notice);
  manager_.SetToasts(kShell, "[1]");
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kToast});
}

// A strip is one region however many it holds: rule 52 allows 16.
TEST_F(OverlayRegionsTest, TwentyToastsAndNoticesAreOneRegionEachStrip) {
  ShowPill();
  for (int i = 0; i < 20; ++i) {
    ShowNotice();
  }
  manager_.SetToasts(kShell,
                     "[1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20]");
  ASSERT_EQ(manager_.ToastCount(kShell), 20u);
  // 20 x 64 + 19 x 8 = 1432, higher than the content area: from y 0.
  EXPECT_EQ(
      port_.shows.back().regions,
      (std::vector<OverlayRect>{kPillBox, kNotices, {664, 0, 320, 1432}}));
}

// The middle one goes and the window stays as it was: the call is still made,
// for the regions.
TEST_F(OverlayRegionsTest, AnItemThatGoesTakesItsRegionWithIt) {
  ShowPill();
  const uint32_t notice = ShowNotice();
  manager_.SetToasts(kShell, "[1]");
  ShowCard();
  const OverlayRect window = port_.shows.back().rect;
  manager_.ClearHandoffCard(kShell);
  EXPECT_EQ(port_.shows.back().rect, window);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kPillBox, kNotices, kToast}));
  manager_.CloseNotice(kShell, notice);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kPillBox, kToast}));
  manager_.SetToasts(kShell, "[]");
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kPillBox});
}

// A modal item over them is one region, as without them.
TEST_F(OverlayRegionsTest, AModalItemOverThemIsOneRegion) {
  ShowPill();
  ShowCard();
  manager_.SetToasts(kShell, "[1]");
  const uint32_t menu =
      manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kFull});
  const size_t from = port_.shows.size();
  manager_.OnShellActivated(kShell);
  ASSERT_EQ(port_.shows.size(), from + 1);
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kFull});
  manager_.OnOverlayMessage(kShell, Dismiss(menu, "escape"));
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kPillBox, kCardBox, kToast}));
  manager_.OpenInputPanel(kShell, SamplePanel(), {});
  EXPECT_EQ(port_.shows.back().regions,
            std::vector<OverlayRect>{port_.shows.back().rect});
}

// Under the fog or the group overview the content area is the one region,
// whatever is up in it.
TEST_F(OverlayRegionsTest, ACoverOverThemIsOneRegion) {
  ShowPill();
  manager_.SetToasts(kShell, "[1]");
  manager_.SetFog(kShell, FogSpec{""});
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
  manager_.ClearFog(kShell);
  manager_.SetGroupOverview(kShell, Overview(), {});
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kContent});
}

// --- the Space chooser -------------------------------------------------------

SpaceChooserSpec SampleChooser() {
  SpaceChooserSpec chooser;
  chooser.theme = "mint";
  chooser.items = {{"s1", "Work", "emoji:1F4BC", "mint", true},
                   {"s2", "Play", "", "", false},
                   {"space.incognito", "Incognito", "emoji:1F977", "", false}};
  return chooser;
}

// Mac SpaceChooserView.swift:63-86 and PhiChromiumCoordinator.swift:2240-2252:
// the dimmed ground covers the whole source window and the list has the
// keyboard; Linux: the whole client area, as a dialog's.
TEST_F(OverlayManagerTest, TheSpaceChooserCoversTheClientAreaWithTheKeyboard) {
  TakePosts();
  const uint32_t id =
      manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.SpaceChooserOpen(kShell));
  EXPECT_TRUE(manager_.ModalOpen(kShell));
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  const std::vector<std::string> posts = TakePosts();
  EXPECT_TRUE(Has(posts, MakeOverlayOpenSpaceChooser(id, SampleChooser())));
  EXPECT_TRUE(JsonEq(
      "{\"v\":1,\"type\":\"open\",\"id\":" + std::to_string(id) +
          ",\"kind\":\"space_chooser\",\"theme\":\"mint\",\"items\":["
          "{\"id\":\"s1\",\"name\":\"Work\",\"icon\":\"emoji:1F4BC\","
          "\"theme\":\"mint\",\"current\":true},"
          "{\"id\":\"s2\",\"name\":\"Play\",\"icon\":\"\",\"theme\":\"\","
          "\"current\":false},"
          "{\"id\":\"space.incognito\",\"name\":\"Incognito\","
          "\"icon\":\"emoji:1F977\",\"theme\":\"\",\"current\":false}]}",
      MakeOverlayOpenSpaceChooser(id, SampleChooser())));
}

// Mac :89, :154: Return or a press on a row opens that destination, once.
// An id the chooser does not list is dropped.
TEST_F(OverlayManagerTest, ARowChosenAnswersTheChooserOnce) {
  const uint32_t id =
      manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Choose(id, "elsewhere"));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.SpaceChooserOpen(kShell));
  manager_.OnOverlayMessage(kShell, Choose(id, "space.incognito"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kChosen);
  EXPECT_EQ(answers_.last().id, "space.incognito");
  EXPECT_FALSE(manager_.ModalOpen(kShell));
  manager_.OnOverlayMessage(kShell, Choose(id, "s2"));
  EXPECT_EQ(answers_.count(), 1u);
}

// Mac :66-69, :90: Escape and a press on the dimmed ground keep the page
// where it is.
TEST_F(OverlayManagerTest, EscapeOrAPressOnTheGroundEndsTheChooser) {
  uint32_t id =
      manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kEscape);
  id = manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  ASSERT_EQ(answers_.count(), 2u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kOutsideClick);
  EXPECT_FALSE(manager_.ModalOpen(kShell));
}

// Mac SpaceSessionController.swift:1302-1306: the Space leaving the window
// ends it. The window's deactivation, a shortcut or a resize do not (Mac's
// chooser is a child window).
TEST_F(OverlayManagerTest, OnlyASpaceSwitchOfTheWindowEndsTheChooser) {
  const uint32_t id =
      manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  manager_.OnShellDeactivated(kShell);
  manager_.OnShortcut(kShell);
  manager_.OnOverlayMessage(kShell, Dismiss(id, "resize"));
  manager_.OnSpaceSwitched(kOther);
  EXPECT_EQ(answers_.count(), 0u);
  manager_.OnSpaceSwitched(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kSpaceSwitch);
  EXPECT_FALSE(manager_.SpaceChooserOpen(kShell));
}

TEST_F(OverlayManagerTest, TheChooserEndsWithItsWindow) {
  manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  manager_.OnShellGone(kShell);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kWindowClosing);
}

// Modal as a dialog: nothing else opens over it, and the shortcuts are off
// (DialogOpen, which the controller checks).
TEST_F(OverlayManagerTest, NothingElseOpensOverTheChooser) {
  manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  Answers other;
  EXPECT_EQ(manager_.OpenMenu(kShell, SampleMenu(), other.Callback()), 0u);
  EXPECT_EQ(manager_.OpenDialog(kShell, SampleDialog(), other.Callback()), 0u);
  EXPECT_EQ(manager_.OpenThemePicker(kShell, SampleThemes(), other.Callback()),
            0u);
  EXPECT_TRUE(manager_.DialogOpen(kShell));
  EXPECT_TRUE(manager_.SpaceChooserOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_EQ(other.count(), 0u);
}

// It replaces a menu, as a dialog does; an open dialog refuses it.
TEST_F(OverlayManagerTest, TheChooserReplacesAMenuAndIsRefusedByADialog) {
  Answers menu;
  manager_.OpenMenu(kShell, SampleMenu(), menu.Callback());
  EXPECT_GT(
      manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback()),
      0u);
  ASSERT_EQ(menu.count(), 1u);
  EXPECT_EQ(menu.last().reason, DismissReason::kReplaced);

  Answers dialog;
  manager_.OpenDialog(kOther, SampleDialog(), dialog.Callback());
  EXPECT_EQ(
      manager_.OpenSpaceChooser(kOther, SampleChooser(), answers_.Callback()),
      0u);
  EXPECT_FALSE(manager_.SpaceChooserOpen(kOther));
}

// Over the group overview the window stays the client area: only the
// regions change, no layout is sent.
TEST_F(OverlayManagerTest, TheChooserOverTheGroupOverviewKeepsTheWindow) {
  manager_.SetGroupOverview(kShell, Overview(), {});
  const OverlayRect window = port_.shows.back().rect;
  TakePosts();
  manager_.OpenSpaceChooser(kShell, SampleChooser(), answers_.Callback());
  EXPECT_EQ(port_.shows.back().rect, window);
  EXPECT_EQ(port_.shows.back().regions, std::vector<OverlayRect>{kFull});
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_FALSE(HasLayout(TakePosts()));
  EXPECT_TRUE(port_.hides.empty());
}

// --- the feedback form (sidebar-bottom-bar B5a1) -----------------------------

FeedbackFormSpec SampleForm() {
  FeedbackFormSpec form;
  form.description = "Kept \"text\"";
  form.url = "http://127.0.0.1:8000/a.html";
  return form;
}

std::string FeedbackMessage(uint32_t id,
                            const std::string& action,
                            const std::string& text = "",
                            const std::string& url = "") {
  return R"({"v":1,"type":"feedback","id":)" + std::to_string(id) +
         R"(,"action":")" + action + R"(","text":")" + text + R"(","url":")" +
         url + "\"}";
}

// A centred dialog in the Phi window, modal like the confirmation
// dialogs (the whole client area, the keyboard).
TEST_F(OverlayManagerTest, TheFeedbackFormCoversTheClientAreaWithTheKeyboard) {
  TakePosts();
  const uint32_t id =
      manager_.OpenFeedbackForm(kShell, SampleForm(), answers_.Callback(), {});
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.FeedbackFormOpen(kShell));
  EXPECT_TRUE(manager_.DialogOpen(kShell));  // The shortcuts do nothing.
  ASSERT_FALSE(port_.shows.empty());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_TRUE(Has(
      CanonicalJson(TakePosts()),
      CanonicalJson("{\"v\":1,\"type\":\"open\",\"id\":" + std::to_string(id) +
                    ",\"kind\":\"feedback\",\"description\":\"Kept "
                    "\\\"text\\\"\",\"url\":\"http://127.0.0.1:8000/"
                    "a.html\",\"attachments\":[]}")));
  // Modal: a menu or another dialog is refused.
  EXPECT_EQ(0u, manager_.OpenMenu(kShell, SampleMenu(), answers_.Callback()));
  EXPECT_TRUE(manager_.FeedbackFormOpen(kShell));
}

// As a dialog: the window's deactivation, a Space switch, a shortcut and a
// resize leave it; Escape (and the close button, which says the same) ends it.
TEST_F(OverlayManagerTest, OnlyEscapeOrItsWindowEndsTheFeedbackForm) {
  const uint32_t id =
      manager_.OpenFeedbackForm(kShell, SampleForm(), answers_.Callback(), {});
  manager_.OnShellDeactivated(kShell);
  manager_.OnSpaceSwitched(kShell);
  manager_.OnShortcut(kShell);
  manager_.OnOverlayMessage(kShell, Dismiss(id, "resize"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  EXPECT_EQ(answers_.count(), 0u);
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kEscape);
  EXPECT_FALSE(manager_.FeedbackFormOpen(kShell));

  manager_.OpenFeedbackForm(kShell, SampleForm(), answers_.Callback(), {});
  manager_.OnShellGone(kShell);
  ASSERT_EQ(answers_.count(), 2u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kWindowClosing);
}

// What the form says while it stays open goes to its channel.
TEST_F(OverlayManagerTest, TheFeedbackFormsMessagesGoToItsChannel) {
  std::vector<std::string> heard;
  OverlayManager::FeedbackChannel channel;
  channel.on_message = [&](phi_framework::ShellId shell,
                           const FeedbackSaid& said) {
    EXPECT_EQ(shell, kShell);
    heard.push_back(said.action + "|" + said.text + "|" + said.url);
  };
  const uint32_t id = manager_.OpenFeedbackForm(kShell, SampleForm(),
                                                answers_.Callback(), channel);
  manager_.OnOverlayMessage(kShell, FeedbackMessage(id, "draft", "ab"));
  manager_.OnOverlayMessage(kShell,
                            FeedbackMessage(id, "send", "ab", "http://x/"));
  manager_.OnOverlayMessage(kShell, FeedbackMessage(id + 1, "draft", "no"));
  EXPECT_EQ(heard,
            (std::vector<std::string>{"draft|ab|", "send|ab|http://x/"}));
  EXPECT_TRUE(manager_.FeedbackFormOpen(kShell));
  EXPECT_EQ(answers_.count(), 0u);
  // A dialog's button or a choice means nothing to it.
  manager_.OnOverlayMessage(kShell, Choose(id, "x"));
  EXPECT_TRUE(manager_.FeedbackFormOpen(kShell));
}

TEST_F(OverlayManagerTest, TheFeedbackFormIsToldItsStateAndClosedByItsOpener) {
  const uint32_t id =
      manager_.OpenFeedbackForm(kShell, SampleForm(), answers_.Callback(), {});
  TakePosts();
  EXPECT_TRUE(manager_.PostFeedbackState(kShell, id, true, ""));
  EXPECT_TRUE(manager_.PostFeedbackState(kShell, id, false, "No \"account\""));
  EXPECT_FALSE(manager_.PostFeedbackState(kShell, id + 1, true, ""));
  EXPECT_EQ(
      CanonicalJson(TakePosts()),
      CanonicalJson(std::vector<std::string>{
          "{\"v\":1,\"type\":\"feedback_state\",\"id\":" + std::to_string(id) +
              ",\"submitting\":true,\"error\":\"\"}",
          "{\"v\":1,\"type\":\"feedback_state\",\"id\":" + std::to_string(id) +
              ",\"submitting\":false,\"error\":\"No \\\"account\\\"\"}"}));
  // B5a2: its attachments and the alert's text.
  EXPECT_TRUE(manager_.PostFeedbackAttachments(
      kShell, id, {{"1", "a \"b\".txt", false, true}}, "x: y"));
  EXPECT_FALSE(manager_.PostFeedbackAttachments(kShell, id + 1, {}, ""));
  EXPECT_EQ(CanonicalJson(TakePosts()),
            CanonicalJson(std::vector<std::string>{
                "{\"v\":1,\"type\":\"feedback_attachments\",\"id\":" +
                std::to_string(id) +
                ",\"attachments\":[{\"id\":\"1\",\"name\":\"a "
                "\\\"b\\\".txt\",\"image\":false,\"show\":true}],"
                "\"error\":\"x: y\"}"}));
  manager_.CloseFeedbackForm(kShell, id + 1);
  EXPECT_TRUE(manager_.FeedbackFormOpen(kShell));
  manager_.CloseFeedbackForm(kShell, id);
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kClosed);
  EXPECT_FALSE(manager_.FeedbackFormOpen(kShell));
}

// The editor is modal as a dialog (Mac EditPinnedTabView
// is a sheet on its window, EV:233-235): the whole client area with the
// keyboard, the shortcuts off, and it ends only on Save, Escape (Cancel says
// the same) or the ends every item has.
EditorSpec SampleEditor(size_t panes = 1) {
  EditorSpec editor;
  editor.title = "Edit Pinned Tab";
  editor.subtitle = "Sub";
  for (size_t i = 0; i < panes; ++i) {
    EditorPane pane;
    pane.name = "Work";
    pane.url = "http://127.0.0.1:8000/a.html";
    pane.name_label = "Name";
    pane.url_label = "URL";
    editor.panes.push_back(pane);
  }
  editor.cancel = "Cancel";
  editor.save = "Save";
  return editor;
}

std::string Save(uint32_t id, const std::string& panes) {
  return "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
         ",\"button\":\"save\",\"panes\":" + panes + "}";
}

TEST_F(OverlayManagerTest, TheEditorIsModalOverTheWholeAreaWithTheKeyboard) {
  TakePosts();
  const uint32_t id =
      manager_.OpenEditor(kShell, SampleEditor(), answers_.Callback());
  ASSERT_GT(id, 0u);
  EXPECT_TRUE(manager_.EditorOpen(kShell));
  EXPECT_TRUE(manager_.DialogOpen(kShell));  // The shortcuts do nothing.
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
  EXPECT_TRUE(Has(TakePosts(), MakeOverlayOpenEditor(id, SampleEditor())));
  Answers other;
  EXPECT_EQ(0u, manager_.OpenMenu(kShell, SampleMenu(), other.Callback()));
  EXPECT_EQ(0u, manager_.OpenDialog(kShell, SampleDialog(), other.Callback()));
  EXPECT_EQ(0u, manager_.OpenEditor(kShell, SampleEditor(), other.Callback()));
  EXPECT_EQ(other.count(), 0u);
  EXPECT_TRUE(manager_.EditorOpen(kShell));
}

TEST_F(OverlayManagerTest, TheEditorReplacesAMenuAndADialogRefusesIt) {
  Answers menu;
  manager_.OpenMenu(kShell, SampleMenu(), menu.Callback());
  ASSERT_GT(manager_.OpenEditor(kShell, SampleEditor(), answers_.Callback()),
            0u);
  ASSERT_EQ(menu.count(), 1u);
  EXPECT_EQ(menu.last().reason, DismissReason::kReplaced);
  manager_.OnOverlayMessage(kShell, Dismiss(1000, "escape"));  // Not it.
  EXPECT_TRUE(manager_.EditorOpen(kShell));
}

TEST_F(OverlayManagerTest, SaveAnswersTheEditorOnceWithItsPanes) {
  const uint32_t id =
      manager_.OpenEditor(kShell, SampleEditor(), answers_.Callback());
  manager_.OnOverlayMessage(
      kShell, Save(id, R"([{"name":"Mail","url":"127.0.0.1/c.html"}])"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kButton);
  EXPECT_EQ(answers_.last().id, "save");
  EXPECT_EQ(answers_.last().panes,
            (std::vector<EditorPaneText>{{"Mail", "127.0.0.1/c.html"}}));
  EXPECT_FALSE(manager_.EditorOpen(kShell));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.OnOverlayMessage(kShell, Save(id, R"([{"name":"a","url":"b"}])"));
  EXPECT_EQ(answers_.count(), 1u);
}

// A Save without one text per pane, or another button, is not the page's
// answer: the editor stays.
TEST_F(OverlayManagerTest, ASaveWithoutEveryPaneIsIgnored) {
  const uint32_t id =
      manager_.OpenEditor(kShell, SampleEditor(2), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Save(id, R"([{"name":"a","url":"b"}])"));
  manager_.OnOverlayMessage(kShell, Save(id, R"([{"name":"a"},{"url":"b"}])"));
  manager_.OnOverlayMessage(kShell, Button(id, "save"));
  manager_.OnOverlayMessage(kShell, Button(id, "ok"));
  manager_.OnOverlayMessage(
      kShell, "{\"v\":1,\"type\":\"button\",\"id\":" + std::to_string(id) +
                  ",\"button\":\"cancel\",\"panes\":[{\"name\":\"a\",\"url\":"
                  "\"b\"},{\"name\":\"c\",\"url\":\"d\"}]}");
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.EditorOpen(kShell));
  manager_.OnOverlayMessage(
      kShell, Save(id, R"([{"name":"a","url":"b"},{"name":"c","url":"d"}])"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().panes.size(), 2u);
}

// With a folder choice, Save answers only with one of
// its entries' ids, which the answer carries; without one a folder is not
// read.
TEST_F(OverlayManagerTest, ASaveOfAnEditorWithFoldersNamesAListedFolder) {
  EditorSpec editor = SampleEditor();
  editor.folder_label = "Folder";
  editor.folders = {{"", "Bookmarks Bar", 0}, {"F1", "Reading", 1}};
  editor.folder = "";
  const uint32_t id = manager_.OpenEditor(kShell, editor, answers_.Callback());
  const std::string panes = R"([{"name":"a","url":"b"}])";
  manager_.OnOverlayMessage(kShell, Save(id, panes));
  manager_.OnOverlayMessage(kShell,
                            Save(id, panes + R"(,"folder":"elsewhere")"));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.EditorOpen(kShell));
  manager_.OnOverlayMessage(kShell, Save(id, panes + R"(,"folder":"F1")"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().folder, "F1");

  const uint32_t plain =
      manager_.OpenEditor(kShell, SampleEditor(), answers_.Callback());
  manager_.OnOverlayMessage(kShell, Save(plain, panes + R"(,"folder":"F1")"));
  ASSERT_EQ(answers_.count(), 2u);
  EXPECT_EQ(answers_.last().folder, "");
}

// A Save from the new folder's page carries the folder's
// name, and only an editor that has the entry takes one; a blank name is no
// answer.
TEST_F(OverlayManagerTest, ASaveWithANewFolderNeedsTheEntryAndAName) {
  EditorSpec editor = SampleEditor();
  editor.folder_label = "Folder";
  editor.folders = {{"", "Bookmarks Bar", 0}, {"F1", "Reading", 1}};
  editor.folder = "F1";
  const std::string panes = R"([{"name":"a","url":"b"}],"folder":"F1")";
  // Opened without the entry: the name is not an answer.
  const uint32_t plain =
      manager_.OpenEditor(kShell, editor, answers_.Callback());
  manager_.OnOverlayMessage(kShell,
                            Save(plain, panes + R"(,"new_folder":"Later")"));
  EXPECT_EQ(answers_.count(), 0u);
  EXPECT_TRUE(manager_.EditorOpen(kShell));
  manager_.OnOverlayMessage(kShell, Save(plain, panes));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().new_folder, "");

  EditorNewFolder page;
  page.entry = "New Folder";
  editor.new_folder = page;
  const uint32_t id = manager_.OpenEditor(kShell, editor, answers_.Callback());
  manager_.OnOverlayMessage(kShell, Save(id, panes + R"(,"new_folder":"")"));
  manager_.OnOverlayMessage(kShell, Save(id, panes + R"(,"new_folder":"  ")"));
  EXPECT_EQ(answers_.count(), 1u);
  EXPECT_TRUE(manager_.EditorOpen(kShell));
  manager_.OnOverlayMessage(kShell,
                            Save(id, panes + R"(,"new_folder":"Later")"));
  ASSERT_EQ(answers_.count(), 2u);
  EXPECT_EQ(answers_.last().new_folder, "Later");
  EXPECT_EQ(answers_.last().folder, "F1");
  EXPECT_EQ(answers_.last().panes.size(), 1u);

  // With the entry, a plain Save is still a plain Save.
  const uint32_t again =
      manager_.OpenEditor(kShell, editor, answers_.Callback());
  manager_.OnOverlayMessage(kShell, Save(again, panes));
  ASSERT_EQ(answers_.count(), 3u);
  EXPECT_EQ(answers_.last().new_folder, "");
}

TEST_F(OverlayManagerTest, OnlyEscapeOrItsWindowEndsTheEditor) {
  const uint32_t id =
      manager_.OpenEditor(kShell, SampleEditor(), answers_.Callback());
  manager_.OnShellDeactivated(kShell);
  manager_.OnSpaceSwitched(kShell);
  manager_.OnShortcut(kShell);
  manager_.OnOverlayMessage(kShell, Dismiss(id, "resize"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "outside"));
  manager_.OnOverlayMessage(kShell, Dismiss(id, "key"));
  EXPECT_EQ(answers_.count(), 0u);
  manager_.OnOverlayMessage(kShell, Dismiss(id, "escape"));
  ASSERT_EQ(answers_.count(), 1u);
  EXPECT_EQ(answers_.last().kind, OverlayResult::Kind::kDismissed);
  EXPECT_EQ(answers_.last().reason, DismissReason::kEscape);
  EXPECT_FALSE(manager_.EditorOpen(kShell));

  manager_.OpenEditor(kShell, SampleEditor(), answers_.Callback());
  manager_.OnShellGone(kShell);
  ASSERT_EQ(answers_.count(), 2u);
  EXPECT_EQ(answers_.last().reason, DismissReason::kWindowClosing);
}

}  // namespace
}  // namespace phi_client
