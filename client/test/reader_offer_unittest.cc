// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Whether the address bar offers Reader View for a tab (Mac
// Tab.swift:294-344, :460-473, ReaderExtensionBridge.swift:91-111) and the
// nine hazards of its 300 ms wait, driven through the module's interface with a
// fake port whose delayed tasks run on a fake clock.

#include "client/reader_offer.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

constexpr int64_t kWindow = 100;
constexpr int64_t kOtherWindow = 200;
constexpr int32_t kTab = 7;
constexpr int32_t kOtherTab = 8;
constexpr char kArticle[] = "http://127.0.0.1:8000/article.html";
constexpr char kOtherPage[] = "http://127.0.0.1:8000/list.html";

class FakePort : public ReaderOfferPort {
 public:
  struct Posted {
    int64_t due = 0;
    int delay = 0;
    std::function<void()> task;
  };
  void PostDelayed(int delay_ms, std::function<void()> task) override {
    posted.push_back({now + delay_ms, delay_ms, std::move(task)});
  }
  void Changed(int64_t window, int32_t tab) override {
    changed.push_back(std::to_string(window) + ":" + std::to_string(tab));
  }
  // Moves the fake clock on by `ms`, running every task that falls due, in
  // the order they fall due.
  void Advance(int64_t ms) {
    const int64_t until = now + ms;
    for (;;) {
      auto next = std::min_element(
          posted.begin(), posted.end(),
          [](const Posted& a, const Posted& b) { return a.due < b.due; });
      if (next == posted.end() || next->due > until) {
        break;
      }
      now = next->due;
      std::function<void()> task = std::move(next->task);
      posted.erase(next);
      task();
    }
    now = until;
  }

  int64_t now = 0;
  std::vector<Posted> posted;
  std::vector<std::string> changed;
};

class ReaderOfferTest : public testing::Test {
 protected:
  void Snapshot(const std::string& url,
                bool loading = false,
                int32_t tab = kTab,
                int64_t window = kWindow) {
    offer_->OnWindowTabs(window, {{tab, url, loading}});
  }
  // A tab that has been on `url` long enough to be judged.
  void Settled(const std::string& url, bool distillable) {
    Snapshot(url);
    offer_->OnDistillable(kTab, distillable);
    port_.Advance(kReaderOfferDebounceMs);
  }
  bool Readable(int32_t tab = kTab) const { return offer_->Readable(tab); }
  static std::string Offerable(int32_t tab, const std::string& url) {
    return "{\"tabId\":" + std::to_string(tab) +
           ",\"offerable\":true,\"url\":\"" + url + "\"}";
  }

  FakePort port_;
  std::unique_ptr<ReaderOffer> offer_ = std::make_unique<ReaderOffer>(port_);
};

// Mac ReaderExtractionService.swift:82-88, Tab.swift:1199-1205.
TEST(ReaderAddressGateTest, AWebAddressPasses) {
  EXPECT_TRUE(ReaderAddressGate("https://example.com/2026/story"));
  EXPECT_TRUE(ReaderAddressGate(kArticle));
  // "pdf" as a name, not an extension.
  EXPECT_TRUE(ReaderAddressGate("https://example.com/pdf"));
  EXPECT_TRUE(ReaderAddressGate("https://example.com/a.pdf.html"));
}

TEST(ReaderAddressGateTest, NoAddressAndLocalPagesFail) {
  EXPECT_FALSE(ReaderAddressGate(""));
  EXPECT_FALSE(ReaderAddressGate("chrome://newtab/"));
  EXPECT_FALSE(ReaderAddressGate("phi://newtab/"));
  EXPECT_FALSE(ReaderAddressGate("chrome://conversation/"));
  EXPECT_FALSE(ReaderAddressGate("phi://skills/"));
  EXPECT_FALSE(ReaderAddressGate("chrome://skills/"));
  // Linux's new tab page commits this one.
  EXPECT_FALSE(ReaderAddressGate("chrome://new-tab-page/"));
}

TEST(ReaderAddressGateTest, APdfPathFailsInAnyCase) {
  EXPECT_FALSE(ReaderAddressGate("https://example.com/paper.pdf"));
  EXPECT_FALSE(ReaderAddressGate("https://example.com/PAPER.Pdf"));
  EXPECT_FALSE(ReaderAddressGate("https://example.com/paper.pdf?page=2"));
  EXPECT_FALSE(ReaderAddressGate("https://example.com/paper.pdf#p3"));
}

// Tab.swift:338-344: gate AND (distillable OR the extension's address).
TEST_F(ReaderOfferTest, ChromiumsYesOnAWebPageMakesItReadable) {
  Settled(kArticle, true);
  EXPECT_TRUE(Readable());
  EXPECT_EQ(port_.changed, std::vector<std::string>{"100:7"});
}

TEST_F(ReaderOfferTest, NoVerdictIsNotReadable) {
  Settled(kArticle, false);
  EXPECT_FALSE(Readable());
  EXPECT_TRUE(port_.changed.empty());
}

TEST_F(ReaderOfferTest, TheGateWinsOverChromiumsYes) {
  Settled("http://127.0.0.1:8000/paper.pdf", true);
  EXPECT_FALSE(Readable());
}

TEST_F(ReaderOfferTest, AnUnknownTabIsNotReadable) {
  EXPECT_FALSE(Readable(99));
  offer_->OnDistillable(99, true);
  offer_->OnOfferable(Offerable(99, kArticle));
  EXPECT_FALSE(Readable(99));
  EXPECT_TRUE(port_.changed.empty());
  // Nothing of it stays past the next snapshot that does not list it.
  Snapshot(kArticle);
  EXPECT_EQ(offer_->RecordCount(), 1u);
}

// Chromium's verdict may come before the first snapshot that lists the tab
// (Mac reads the wrapper's last value whenever it judges): it is kept.
TEST_F(ReaderOfferTest, ChromiumsYesBeforeTheFirstSnapshotIsKept) {
  offer_->OnDistillable(kTab, true);
  Snapshot(kArticle);
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_TRUE(Readable());
}

// Tab.swift:460-473: a rising "yes" judges at once while not readable.
TEST_F(ReaderOfferTest, ChromiumsYesJudgesAtOnce) {
  Settled(kArticle, false);
  offer_->OnDistillable(kTab, true);
  EXPECT_TRUE(Readable());
}

TEST_F(ReaderOfferTest, ChromiumsYesOnTheGatedPageStaysOff) {
  Settled("chrome://new-tab-page/", false);
  offer_->OnDistillable(kTab, true);
  EXPECT_FALSE(Readable());
}

// A "no" is no verdict: nothing at once; it counts at the next judgement
// (the framework sends it when a new page commits).
TEST_F(ReaderOfferTest, ChromiumsNoDoesNotTurnItOffAtOnce) {
  Settled(kArticle, true);
  offer_->OnDistillable(kTab, false);
  EXPECT_TRUE(Readable());
  Snapshot(kOtherPage);
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_FALSE(Readable());
}

// ReaderExtensionBridge.swift:91-111, Tab.swift:160-166: the extension's
// yes lights it at once and its address keeps it while the tab is there.
TEST_F(ReaderOfferTest, TheExtensionsYesLightsItAtOnce) {
  Settled(kArticle, false);
  offer_->OnOfferable(Offerable(kTab, kArticle));
  EXPECT_TRUE(Readable());
  EXPECT_EQ(port_.changed, std::vector<std::string>{"100:7"});
}

TEST_F(ReaderOfferTest, TheExtensionsAddressKeepsItOnAJudgement) {
  Settled(kArticle, false);
  offer_->OnOfferable(Offerable(kTab, kArticle));
  // The load finishes after the extension's report (Tab.swift:152-157).
  Snapshot(kArticle, true);
  Snapshot(kArticle, false);
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_TRUE(Readable());
}

TEST_F(ReaderOfferTest, TheExtensionsAddressCountsOnlyThere) {
  Settled(kArticle, false);
  offer_->OnOfferable(Offerable(kTab, kArticle));
  Snapshot(kOtherPage);
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_FALSE(Readable());
  EXPECT_EQ(port_.changed, (std::vector<std::string>{"100:7", "100:7"}));
}

TEST_F(ReaderOfferTest, TheExtensionsNoAndBadPayloadsAreIgnored) {
  Settled(kArticle, false);
  offer_->OnOfferable("{\"tabId\":7,\"offerable\":false,\"url\":\"" +
                      std::string(kArticle) + "\"}");
  offer_->OnOfferable("{\"tabId\":7}");
  offer_->OnOfferable("{\"tabId\":\"7\",\"offerable\":true}");
  offer_->OnOfferable("not json");
  EXPECT_FALSE(Readable());
}

// Mac's url is optional: a yes without one lights the button until the next
// judgement.
TEST_F(ReaderOfferTest, TheExtensionsYesWithoutAnAddress) {
  Settled(kArticle, false);
  offer_->OnOfferable("{\"tabId\":7,\"offerable\":true,\"url\":null}");
  EXPECT_TRUE(Readable());
  Snapshot(kArticle, true);
  Snapshot(kArticle, false);
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_FALSE(Readable());
}

// Only a load finishing starts the wait, not one starting.
TEST_F(ReaderOfferTest, ALoadStartingIsNoEvent) {
  Settled(kArticle, true);
  ASSERT_TRUE(Readable());
  offer_->OnDistillable(kTab, false);
  Snapshot(kArticle, true);
  EXPECT_TRUE(port_.posted.empty());
}

// A debounce, not a delay.
TEST_F(ReaderOfferTest, EventsAt0And200JudgeOnceAt500) {
  Snapshot(kArticle, true);
  offer_->OnDistillable(kTab, true);  // Judged at once: readable.
  ASSERT_TRUE(Readable());
  offer_->OnDistillable(kTab, false);
  Snapshot(kOtherPage, true);  // 0 ms: the address changed.
  port_.Advance(200);
  Snapshot(kOtherPage, false);  // 200 ms: the load finished.
  port_.Advance(100);           // 300 ms.
  EXPECT_TRUE(Readable());
  port_.Advance(199);  // 499 ms.
  EXPECT_TRUE(Readable());
  port_.Advance(1);  // 500 ms.
  EXPECT_FALSE(Readable());
  EXPECT_EQ(port_.changed, (std::vector<std::string>{"100:7", "100:7"}));
}

// 299 ms no, 300 ms yes.
TEST_F(ReaderOfferTest, ThreeHundredMillisecondsIsTheBoundary) {
  Snapshot(kArticle);
  offer_->OnDistillable(kTab, true);
  ASSERT_TRUE(Readable());
  offer_->OnDistillable(kTab, false);
  Snapshot(kOtherPage);
  port_.Advance(kReaderOfferDebounceMs - 1);
  EXPECT_TRUE(Readable());
  port_.Advance(1);
  EXPECT_FALSE(Readable());
}

// The tab closes while it waits.
TEST_F(ReaderOfferTest, TheTabClosedWhileWaiting) {
  Snapshot(kArticle);
  offer_->OnDistillable(kTab, true);
  port_.changed.clear();
  offer_->OnDistillable(kTab, false);
  offer_->OnWindowTabs(kWindow, {});
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_TRUE(port_.changed.empty());
  offer_->OnWindowTabs(kWindow, {});
  EXPECT_FALSE(Readable());
  EXPECT_EQ(offer_->RecordCount(), 0u);
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_TRUE(port_.changed.empty());
}

TEST_F(ReaderOfferTest, TheBrowserClosedWhileWaiting) {
  Snapshot(kArticle);
  offer_->OnBrowserClosing(kWindow);
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_EQ(offer_->RecordCount(), 0u);
  EXPECT_TRUE(port_.changed.empty());
}

// A new navigation while waiting starts the wait again, and the
// judgement is of the last address.
TEST_F(ReaderOfferTest, ANewNavigationWhileWaiting) {
  Snapshot("http://127.0.0.1:8000/redirect");
  offer_->OnDistillable(kTab, true);  // At once on the first address.
  ASSERT_TRUE(Readable());
  port_.Advance(100);
  Snapshot("http://127.0.0.1:8000/final.pdf");
  port_.Advance(kReaderOfferDebounceMs - 1);
  EXPECT_TRUE(Readable());
  port_.Advance(1);
  EXPECT_FALSE(Readable());
}

// In Mac's terms: an immediate
// signal while a wait runs lights it at once; the wait's judgement then
// applies the rule with the remembered address: the state agrees.
TEST_F(ReaderOfferTest, AnExtensionYesWhileWaiting) {
  Snapshot(kArticle);
  port_.Advance(100);
  offer_->OnOfferable(Offerable(kTab, kArticle));
  EXPECT_TRUE(Readable());
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_TRUE(Readable());
  EXPECT_EQ(port_.changed, std::vector<std::string>{"100:7"});
}

TEST_F(ReaderOfferTest, AChromiumYesWhileWaiting) {
  Snapshot(kArticle);
  port_.Advance(100);
  offer_->OnDistillable(kTab, true);
  EXPECT_TRUE(Readable());
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_TRUE(Readable());
  EXPECT_EQ(port_.changed, std::vector<std::string>{"100:7"});
}

// Tabs wait each on their own.
TEST_F(ReaderOfferTest, TabsWaitIndependently) {
  offer_->OnWindowTabs(kWindow,
                       {{kTab, kArticle, false}, {kOtherTab, kArticle, false}});
  offer_->OnDistillable(kTab, true);
  offer_->OnDistillable(kOtherTab, true);
  port_.Advance(kReaderOfferDebounceMs);
  ASSERT_TRUE(Readable(kTab));
  ASSERT_TRUE(Readable(kOtherTab));
  offer_->OnDistillable(kTab, false);
  offer_->OnDistillable(kOtherTab, false);
  offer_->OnWindowTabs(
      kWindow, {{kTab, kOtherPage, false}, {kOtherTab, kArticle, false}});
  port_.Advance(200);
  offer_->OnWindowTabs(
      kWindow, {{kTab, kOtherPage, false}, {kOtherTab, kOtherPage, false}});
  port_.Advance(100);  // 300 ms after the first tab's event.
  EXPECT_FALSE(Readable(kTab));
  EXPECT_TRUE(Readable(kOtherTab));
  port_.Advance(200);
  EXPECT_FALSE(Readable(kOtherTab));
}

// A wait left at exit does nothing when it runs.
TEST_F(ReaderOfferTest, NothingWaitsAtExit) {
  Snapshot(kArticle);
  offer_->OnDistillable(kTab, true);
  ASSERT_FALSE(port_.posted.empty());
  offer_.reset();
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_EQ(port_.changed, std::vector<std::string>{"100:7"});
}

// One small record per tab, gone with the tab.
TEST_F(ReaderOfferTest, OneRecordPerTabRemovedWithIt) {
  for (int i = 0; i < 50; ++i) {
    Snapshot(kArticle + std::to_string(i), i % 2 == 0);
  }
  offer_->OnWindowTabs(kOtherWindow, {{kOtherTab, kArticle, false}});
  EXPECT_EQ(offer_->RecordCount(), 2u);
  offer_->OnWindowTabs(kWindow, {});
  offer_->OnWindowTabs(kWindow, {});
  EXPECT_EQ(offer_->RecordCount(), 1u);
  offer_->OnBrowserClosing(kOtherWindow);
  EXPECT_EQ(offer_->RecordCount(), 0u);
}

// A tab moved to another Browser keeps its record when the new Browser
// reports it first.
TEST_F(ReaderOfferTest, AMovedTabIsNotForgotten) {
  Settled(kArticle, true);
  offer_->OnWindowTabs(kOtherWindow, {{kTab, kArticle, false}});
  offer_->OnWindowTabs(kWindow, {});
  EXPECT_EQ(offer_->RecordCount(), 1u);
  EXPECT_TRUE(Readable());
}

// A tab moved to another Browser keeps its record when the Browser it left
// reports first: the record waits for the next snapshot (Mac keeps the
// state on the Tab, which moves).
TEST_F(ReaderOfferTest, AMovedTabReportedLeftFirstIsKept) {
  Settled(kArticle, true);
  offer_->OnWindowTabs(kWindow, {});
  offer_->OnWindowTabs(kOtherWindow, {{kTab, kArticle, false}});
  EXPECT_EQ(offer_->RecordCount(), 1u);
  EXPECT_TRUE(Readable());
  // Its value follows to the new Browser.
  offer_->OnDistillable(kTab, false);
  offer_->OnWindowTabs(kOtherWindow, {{kTab, kOtherPage, false}});
  port_.Advance(kReaderOfferDebounceMs);
  EXPECT_FALSE(Readable());
  EXPECT_EQ(port_.changed.back(), "200:7");
}

// A closed tab's record goes at the next snapshot of any Browser, so the
// records do not grow with the tabs closed.
TEST_F(ReaderOfferTest, AClosedTabGoesAtTheNextSnapshot) {
  for (int32_t tab = 1; tab <= 20; ++tab) {
    offer_->OnWindowTabs(kWindow, {{tab, kArticle, false}});
  }
  EXPECT_LE(offer_->RecordCount(), 2u);
  offer_->OnWindowTabs(kWindow, {});
  offer_->OnWindowTabs(kWindow, {});
  EXPECT_EQ(offer_->RecordCount(), 0u);
}

// The module has no clock; every wait is the host's delayed task
// of exactly kReaderOfferDebounceMs (Chromium runs those on its monotonic
// clock).
TEST_F(ReaderOfferTest, EveryWaitIsTheHostsDelayedTask) {
  Snapshot(kArticle);
  Snapshot(kOtherPage);
  Snapshot(kOtherPage, true);
  Snapshot(kOtherPage, false);
  ASSERT_EQ(port_.posted.size(), 3u);
  for (const FakePort::Posted& posted : port_.posted) {
    EXPECT_EQ(posted.delay, kReaderOfferDebounceMs);
  }
}

}  // namespace
}  // namespace phi_client
