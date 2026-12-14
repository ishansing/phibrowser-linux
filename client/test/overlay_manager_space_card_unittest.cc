// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The Space hover card in the overlay (OverlayManager::SetSpaceCard) against
// the fake port. Mac's card is a borderless, non-activating panel that
// ignores the mouse (SpacesStripView.swift:3104-3116) and may lie over the
// web content (:2970-2988); the overlay draws it over the whole client area
// and takes no pointer event and no keyboard for it (rule 52, count 0).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/overlay_content.h"
#include "client/overlay_json.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/overlay_message.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr phi_framework::ShellId kShell = 1;
const OverlayRect kFull{0, 0, 100000, 100000};
// The fixture's content area, and where the toasts and the notices sit in it
// (OverlayManager::ToastRect, NoticeRect).
const OverlayRect kContent{260, 40, 740, 560};
const OverlayRect kOneToast{664, 520, 320, 64};
const OverlayRect kNoticeStrip{608, 52, 380, 160};

SpaceCardSpec Spec(const char* name = "Gamma") {
  SpaceCardSpec card;
  card.name = name;
  card.profile = "Work";
  card.index = 2;
  card.accent = "#3aa4d5";
  card.dark = false;
  card.x = 70;
  card.y = 50;
  return card;
}

DialogSpec Dialog() {
  DialogSpec dialog;
  dialog.title = "Title";
  DialogButton ok;
  ok.id = "ok";
  ok.label = "OK";
  dialog.buttons = {ok};
  return dialog;
}

std::string Gone(uint32_t id) {
  return "{\"v\":1,\"type\":\"space_card_gone\",\"id\":" + std::to_string(id) +
         "}";
}

class OverlaySpaceCardTest : public testing::Test {
 protected:
  OverlaySpaceCardTest() : manager_(&port_) {
    manager_.SetContentArea(kShell, kContent);
    manager_.OnOverlayReady(kShell);
  }
  std::vector<std::string> TakePosts() {
    std::vector<std::string> out;
    out.reserve(port_.posts.size());
    for (const auto& post : port_.posts) {
      out.push_back(post.json);
    }
    port_.posts.clear();
    return out;
  }
  // The id of the last space_card the page was told to open, 0 for none.
  static uint32_t CardId(const std::vector<std::string>& posts) {
    uint32_t id = 0;
    for (const std::string& post : posts) {
      if (post.find("\"kind\":\"space_card\"") != std::string::npos) {
        id = OverlayId(post);
      }
    }
    return id;
  }

  FakeOverlayPort port_;
  OverlayManager manager_;
};

TEST_F(OverlaySpaceCardTest, AloneItCoversTheClientAreaAndTakesNothing) {
  manager_.SetSpaceCard(kShell, Spec());
  EXPECT_TRUE(manager_.HasSpaceCard(kShell));
  ASSERT_FALSE(port_.shows.empty());
  const FakeOverlayPort::ShowCall& show = port_.shows.back();
  EXPECT_EQ(show.rect, kFull);
  EXPECT_EQ(show.margin, OverlayMargin{});
  EXPECT_FALSE(show.focus);
  EXPECT_TRUE(show.regions.empty()) << "no input region: rule 52, count 0";
  const std::vector<std::string> posts = TakePosts();
  const uint32_t id = CardId(posts);
  ASSERT_NE(id, 0u);
  // The page's top left is the client area's, then the card.
  ASSERT_EQ(posts.size(), 2u);
  EXPECT_EQ(posts[0], MakeOverlayLayout(0, 0));
  EXPECT_EQ(posts[1], MakeOverlayOpenSpaceCard(id, Spec()));
}

TEST_F(OverlaySpaceCardTest, WithToastsOnlyTheToastsTakeThePointer) {
  manager_.SetToasts(kShell, "[1]");
  manager_.SetSpaceCard(kShell, Spec());
  const FakeOverlayPort::ShowCall& show = port_.shows.back();
  EXPECT_EQ(show.rect, kFull);
  EXPECT_FALSE(show.focus);
  EXPECT_EQ(show.regions, (std::vector<OverlayRect>{kOneToast}));
  // The toasts are told their place again for the page's new top left.
  bool toasts_told = false;
  for (const std::string& post : TakePosts()) {
    toasts_told |= OverlayHas(post, R"({"kind":"toasts","x":664})");
  }
  EXPECT_TRUE(toasts_told);
}

TEST_F(OverlaySpaceCardTest, WithANoticeOnlyTheNoticeStripTakesThePointer) {
  manager_.ShowNotice(kShell, NoticeSpec{});
  manager_.SetSpaceCard(kShell, Spec());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().regions,
            (std::vector<OverlayRect>{kNoticeStrip}));
}

TEST_F(OverlaySpaceCardTest, NoCardWhileAModalItemIsOpen) {
  MenuSpec menu;
  MenuItem item;
  item.id = "a";
  item.label = "A";
  menu.items = {item};
  manager_.OpenMenu(kShell, menu, {});
  TakePosts();
  manager_.SetSpaceCard(kShell, Spec());
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  EXPECT_EQ(CardId(TakePosts()), 0u);
}

TEST_F(OverlaySpaceCardTest, OpeningAModalItemTakesTheCardAway) {
  manager_.SetSpaceCard(kShell, Spec());
  const uint32_t id = CardId(TakePosts());
  MenuSpec menu;
  MenuItem item;
  item.id = "a";
  item.label = "A";
  menu.items = {item};
  manager_.OpenMenu(kShell, menu, {});
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  const std::vector<std::string> posts = TakePosts();
  bool closed = false;
  for (const std::string& post : posts) {
    closed |= post == MakeOverlayClose(id);
  }
  EXPECT_TRUE(closed);
  // The menu has the client area and the keyboard as ever.
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_TRUE(port_.shows.back().focus);
}

TEST_F(OverlaySpaceCardTest, ClearedItStaysShownTakingNothingUntilThePage) {
  manager_.SetSpaceCard(kShell, Spec());
  const uint32_t id = CardId(TakePosts());
  manager_.ClearSpaceCard(kShell);
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  EXPECT_EQ(TakePosts(), (std::vector<std::string>{MakeOverlayClose(id)}));
  EXPECT_TRUE(port_.hides.empty())
      << "hidden now, the page's last picture still has the card";
  EXPECT_TRUE(port_.shows.back().regions.empty());
  EXPECT_FALSE(port_.shows.back().focus);
  // Another item's word, or the card's twice, hides once.
  manager_.OnOverlayMessage(kShell, Gone(id + 9));
  EXPECT_TRUE(port_.hides.empty());
  manager_.OnOverlayMessage(kShell, Gone(id));
  EXPECT_EQ(port_.hides, (std::vector<phi_framework::ShellId>{kShell}));
  manager_.OnOverlayMessage(kShell, Gone(id));
  EXPECT_EQ(port_.hides.size(), 1u);
}

TEST_F(OverlaySpaceCardTest, ANewCardBeforeThePageAnsweredIsNotHidden) {
  manager_.SetSpaceCard(kShell, Spec());
  const uint32_t first = CardId(TakePosts());
  manager_.ClearSpaceCard(kShell);
  manager_.SetSpaceCard(kShell, Spec("Beta"));
  const uint32_t second = CardId(TakePosts());
  EXPECT_NE(second, first);
  manager_.OnOverlayMessage(kShell, Gone(first));
  EXPECT_TRUE(port_.hides.empty()) << "the second card is up";
  EXPECT_TRUE(manager_.HasSpaceCard(kShell));
}

TEST_F(OverlaySpaceCardTest, TheSameCardAgainChangesNothingAnotherReplacesIt) {
  manager_.SetSpaceCard(kShell, Spec());
  const uint32_t id = CardId(TakePosts());
  const size_t shows = port_.shows.size();
  manager_.SetSpaceCard(kShell, Spec());
  EXPECT_TRUE(TakePosts().empty());
  EXPECT_EQ(port_.shows.size(), shows);
  manager_.SetSpaceCard(kShell, Spec("Beta"));
  const std::vector<std::string> posts = TakePosts();
  const uint32_t next = CardId(posts);
  EXPECT_NE(next, 0u);
  EXPECT_NE(next, id);
  EXPECT_EQ(posts.front(), MakeOverlayClose(id));
  EXPECT_TRUE(port_.hides.empty());
}

TEST_F(OverlaySpaceCardTest, TheToastsWindowStaysTheClientAreaAfterTheCard) {
  // A window that moves shows the page's last picture at its new place for a
  // frame: once the card is gone the toasts keep the window they had.
  manager_.SetToasts(kShell, "[1]");
  manager_.SetSpaceCard(kShell, Spec());
  const uint32_t id = CardId(TakePosts());
  manager_.ClearSpaceCard(kShell);
  manager_.OnOverlayMessage(kShell, Gone(id));
  EXPECT_TRUE(port_.hides.empty());
  EXPECT_EQ(port_.shows.back().rect, kFull);
  EXPECT_EQ(port_.shows.back().regions, (std::vector<OverlayRect>{kOneToast}));
}

TEST_F(OverlaySpaceCardTest, ItGoesWithTheShellAndWithAPageReload) {
  manager_.SetSpaceCard(kShell, Spec());
  TakePosts();
  manager_.OnOverlayDismissed(kShell, 2);
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  manager_.OnOverlayReady(kShell);
  EXPECT_EQ(CardId(TakePosts()), 0u) << "not shown again after the reload";
  manager_.SetSpaceCard(kShell, Spec());
  manager_.OnShellGone(kShell);
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
}

TEST_F(OverlaySpaceCardTest, NothingBeforeThePageIsReadyThenItShows) {
  FakeOverlayPort port;
  OverlayManager manager(&port);
  manager.SetContentArea(kShell, kContent);
  manager.SetSpaceCard(kShell, Spec());
  EXPECT_TRUE(port.shows.empty());
  manager.OnOverlayReady(kShell);
  ASSERT_FALSE(port.shows.empty());
  EXPECT_TRUE(port.shows.back().regions.empty());
}

// Mac shows a pip's card while it is hovered and no picker is open
// (SpacesStripView.swift:1563-1566, isHoverCardPresented): closing the
// picker with the pointer still resting on the pip presents the card again,
// because the strip's hover (hoveredSpaceId) outlives the picker.
TEST_F(OverlaySpaceCardTest, ACardTakenByAModalItemIsBackWhenItCloses) {
  manager_.SetSpaceCard(kShell, Spec());
  const uint32_t first = CardId(TakePosts());
  const uint32_t dialog = manager_.OpenDialog(kShell, Dialog(), {});
  ASSERT_NE(dialog, 0u);
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  TakePosts();
  manager_.CloseDialog(kShell, dialog);
  EXPECT_TRUE(manager_.HasSpaceCard(kShell));
  const std::vector<std::string> posts = TakePosts();
  const uint32_t again = CardId(posts);
  ASSERT_NE(again, 0u) << "the card is told to the page again";
  EXPECT_NE(again, first) << "a new item: the page closed the first";
  bool same_spec = false;
  for (const std::string& post : posts) {
    same_spec |= post == MakeOverlayOpenSpaceCard(again, Spec());
  }
  EXPECT_TRUE(same_spec);
  EXPECT_FALSE(port_.shows.back().focus);
  EXPECT_TRUE(port_.shows.back().regions.empty());
}

TEST_F(OverlaySpaceCardTest, ACardAskedWhileAModalItemIsOpenShowsAfterIt) {
  const uint32_t dialog = manager_.OpenDialog(kShell, Dialog(), {});
  TakePosts();
  manager_.SetSpaceCard(kShell, Spec());
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  EXPECT_EQ(CardId(TakePosts()), 0u);
  manager_.CloseDialog(kShell, dialog);
  EXPECT_TRUE(manager_.HasSpaceCard(kShell));
  EXPECT_NE(CardId(TakePosts()), 0u);
}

TEST_F(OverlaySpaceCardTest, ACardHiddenWhileAModalItemIsOpenStaysGone) {
  manager_.SetSpaceCard(kShell, Spec());
  const uint32_t dialog = manager_.OpenDialog(kShell, Dialog(), {});
  manager_.ClearSpaceCard(kShell);
  TakePosts();
  manager_.CloseDialog(kShell, dialog);
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  EXPECT_EQ(CardId(TakePosts()), 0u);
}

TEST_F(OverlaySpaceCardTest, ACardHeldOverAReloadOrTheShellIsGone) {
  const uint32_t dialog = manager_.OpenDialog(kShell, Dialog(), {});
  manager_.SetSpaceCard(kShell, Spec());
  manager_.OnOverlayDismissed(kShell, 2);
  manager_.OnOverlayReady(kShell);
  manager_.CloseDialog(kShell, dialog);
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  EXPECT_EQ(CardId(TakePosts()), 0u);
}

// A card asked for inside a callback (the overlay is brought in line after
// it) right after a modal item opened is the one held, not the card that was
// up before.
TEST_F(OverlaySpaceCardTest, TheLastCardAskedForIsTheOneHeld) {
  manager_.SetSpaceCard(kShell, Spec());
  uint32_t dialog = 0;
  const uint32_t notice =
      manager_.ShowNotice(kShell, NoticeSpec{}, [&](const OverlayResult&) {
        dialog = manager_.OpenDialog(kShell, Dialog(), {});
        manager_.SetSpaceCard(kShell, Spec("Beta"));
      });
  manager_.OnOverlayMessage(
      kShell, "{\"v\":1,\"type\":\"notice_closed\",\"id\":" +
                  std::to_string(notice) + ",\"reason\":\"button\"}");
  ASSERT_NE(dialog, 0u);
  EXPECT_FALSE(manager_.HasSpaceCard(kShell));
  TakePosts();
  manager_.CloseDialog(kShell, dialog);
  const std::vector<std::string> posts = TakePosts();
  const uint32_t id = CardId(posts);
  ASSERT_NE(id, 0u);
  bool beta = false;
  for (const std::string& post : posts) {
    beta |= post == MakeOverlayOpenSpaceCard(id, Spec("Beta"));
  }
  EXPECT_TRUE(beta);
}

// The client's log says when a card is held back, shown and hidden, without
// the Space's or the profile's name (user text never goes into the log).
TEST_F(OverlaySpaceCardTest, TheLogSaysShownHeldAndHiddenWithoutNames) {
  testing::internal::CaptureStderr();
  manager_.SetSpaceCard(kShell, Spec("SecretSpace"));
  std::string log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("[PhiClient] space card shown"), std::string::npos) << log;
  testing::internal::CaptureStderr();
  const uint32_t dialog = manager_.OpenDialog(kShell, Dialog(), {});
  manager_.SetSpaceCard(kShell, Spec("OtherSecret"));
  log = testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("[PhiClient] space card held: a modal item is open"),
            std::string::npos)
      << log;
  testing::internal::CaptureStderr();
  manager_.CloseDialog(kShell, dialog);
  manager_.ClearSpaceCard(kShell);
  log += testing::internal::GetCapturedStderr();
  EXPECT_NE(log.find("[PhiClient] space card shown"), std::string::npos) << log;
  EXPECT_NE(log.find("[PhiClient] space card hidden"), std::string::npos)
      << log;
  EXPECT_EQ(log.find("Secret"), std::string::npos) << log;
  EXPECT_EQ(log.find("Work"), std::string::npos) << log;
}

}  // namespace
}  // namespace phi_client
