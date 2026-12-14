// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_page_theme.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "client/json_write.h"
#include "client/test/fake_page_devtools.h"
#include "client/test/json_equal.h"
#include "client/test/message_list.h"
#include "gtest/gtest.h"

namespace phi_client {
namespace {

// --- The palette -----------------------------------------------------------

// The expected shades are Mac's formula (AgentPageTheme.swift:255-340,
// adb9b209) worked out by a separate transcription of it for the built-in
// themes' colours (ThemedColors.swift:199-302) and two more inputs.
struct Shades {
  const char* input;
  bool dark;
  const char* primary;
  const char* deep;
  const char* secondary;
  const char* accent;
  const char* on_primary;
  const char* soft;
};

TEST(AgentPagePaletteTest, TheShadesAreMacs) {
  const Shades kCases[] = {
      {"#3AA4D5", false, "#3AA4D5", "#1E688A", "#3754BE", "#51E6CB", "#FFFFFF",
       "#EBF1F4"},
      {"#1E7099", true, "#1E7099", "#13455F", "#3450C0", "#4FE8CF", "#FFFFFF",
       "rgba(30, 112, 153, .14)"},
      {"#D95757", false, "#D95757", "#922121", "#BB7639", "#E4539C", "#FFFFFF",
       "#F4EBEB"},
      {"#9C3E3E", true, "#9C3E3E", "#612626", "#A6774E", "#D0679C", "#FFFFFF",
       "rgba(156, 62, 62, .14)"},
      {"#D9B857", false, "#D9B857", "#927521", "#A0BB39", "#E47753", "#FFFFFF",
       "#F4F2EB"},
      {"#48802A", true, "#48802A", "#2D4F1A", "#49AC54", "#C6D85F", "#FFFFFF",
       "rgba(72, 128, 42, .14)"},
      // Lightness above 66: the dark ink on the primary (Mac :270).
      {"#FFD966", false, "#FFD966", "#9F7C14", "#A9CE27", "#F17146", "#17151A",
       "#F5F2EA"},
      // No hue, no saturation: the clamps (Mac :263-269).
      {"#383838", false, "#383838", "#481E1E", "#A6774E", "#CF689C", "#FFFFFF",
       "#F3ECEC"},
      // Lower case is the same colour.
      {"#3aa4d5", false, "#3AA4D5", "#1E688A", "#3754BE", "#51E6CB", "#FFFFFF",
       "#EBF1F4"},
  };
  for (const Shades& c : kCases) {
    const AgentPagePalette p = AgentPagePaletteFor(c.input, c.dark);
    EXPECT_EQ(c.primary, p.primary) << c.input;
    EXPECT_EQ(c.deep, p.deep) << c.input;
    EXPECT_EQ(c.secondary, p.secondary) << c.input;
    EXPECT_EQ(c.accent, p.accent) << c.input;
    EXPECT_EQ(c.on_primary, p.on_primary) << c.input;
    EXPECT_EQ(c.soft, p.soft) << c.input;
  }
}

// Mac :273-282: the light rule values name the palette's variables.
TEST(AgentPagePaletteTest, TheLightRulesNameTheVariables) {
  const AgentPagePalette p = AgentPagePaletteFor("#3AA4D5", false);
  EXPECT_EQ("var(--chroma-deep)", p.heading1);
  EXPECT_EQ("var(--chroma-primary)", p.heading2);
  EXPECT_EQ("var(--chroma-secondary)", p.subheading);
  EXPECT_EQ("var(--chroma-primary)", p.link);
  EXPECT_EQ("var(--chroma-accent)", p.accent_line);
  EXPECT_EQ("var(--chroma-deep)", p.table_head_text);
  EXPECT_EQ("var(--chroma-primary) var(--chroma-soft)", p.scrollbar);
  EXPECT_EQ("0 7px 20px rgba(58, 164, 213, .18)", p.button_shadow);
}

// Mac :283-298: the dark ones lift the inks toward white.
TEST(AgentPagePaletteTest, TheDarkRulesLiftTowardWhite) {
  const AgentPagePalette p = AgentPagePaletteFor("#1E7099", true);
  EXPECT_EQ("color-mix(in srgb, var(--chroma-primary) 48%, white)", p.heading1);
  EXPECT_EQ("color-mix(in srgb, var(--chroma-primary) 46%, white)", p.heading2);
  EXPECT_EQ("color-mix(in srgb, var(--chroma-secondary) 70%, white)",
            p.subheading);
  EXPECT_EQ("color-mix(in srgb, var(--chroma-primary) 70%, white)", p.link);
  EXPECT_EQ("color-mix(in srgb, var(--chroma-accent) 70%, white)",
            p.accent_line);
  EXPECT_EQ("color-mix(in srgb, var(--chroma-primary) 64%, white)",
            p.table_head_text);
  EXPECT_EQ("rgba(30, 112, 153, .45) transparent", p.scrollbar);
  EXPECT_EQ("0 8px 24px rgba(30, 112, 153, .24)", p.button_shadow);
}

// --- The style sheet -------------------------------------------------------

// Mac styleSheet(for:) (AgentPageTheme.swift:360-393), its lines joined as
// Swift joins a line that ends in a backslash, with Pure's light palette.
TEST(AgentPageStyleSheetTest, ItIsMacsSheet) {
  const std::string expected =
      ":root{--chroma-primary:#3AA4D5;--chroma-deep:#1E688A;"
      "--chroma-secondary:#3754BE;--chroma-accent:#51E6CB;"
      "--chroma-soft:#EBF1F4;--chroma-on:#FFFFFF;"
      "accent-color:var(--chroma-primary)!important}\n"
      "html{scrollbar-color:var(--chroma-primary) var(--chroma-soft)}\n"
      ":where(h1){color:var(--chroma-deep)!important;"
      "text-decoration-color:var(--chroma-accent)!important}\n"
      ":where(h2){color:var(--chroma-primary)!important;"
      "text-decoration-color:var(--chroma-secondary)!important}\n"
      ":where(h3,h4,h5,h6){color:var(--chroma-secondary)!important}\n"
      ":where(a:not([class*=\"button\" i]):not([class*=\"btn\" i])){"
      "color:var(--chroma-primary)!important;"
      "text-decoration-color:var(--chroma-accent)!important;"
      "text-decoration-thickness:.09em}\n"
      ":where(button[type=\"submit\"],input[type=\"submit\"],"
      "input[type=\"button\"]){"
      "background-color:var(--chroma-primary)!important;"
      "border-color:var(--chroma-deep)!important;"
      "color:var(--chroma-on)!important;"
      "box-shadow:0 7px 20px rgba(58, 164, 213, .18)!important}\n"
      ":where(button:not([type=\"submit\"]),[role=\"button\"],"
      "a[class*=\"button\" i],a[class*=\"btn\" i]){"
      "border-color:var(--chroma-primary)!important}\n"
      ":where(blockquote){border-color:var(--chroma-primary)!important;"
      "background:var(--chroma-soft)!important}\n"
      ":where(mark){background:var(--chroma-accent)!important;"
      "color:#17151a!important}\n"
      ":where(hr){border-color:var(--chroma-secondary)!important;"
      "opacity:.35}\n"
      ":where(input,textarea,select):focus{"
      "outline-color:var(--chroma-primary)!important;"
      "border-color:var(--chroma-primary)!important}\n"
      ":where(th){background-color:var(--chroma-soft)!important;"
      "color:var(--chroma-deep)!important}\n"
      "::selection{background:var(--chroma-primary);"
      "color:var(--chroma-on)}";
  EXPECT_EQ(expected,
            AgentPageStyleSheet(AgentPagePaletteFor("#3AA4D5", false)));
}

// The dark palette's values go into the same rules (Mac :347-348: the
// selector set never varies).
TEST(AgentPageStyleSheetTest, TheDarkPaletteFillsTheSameRules) {
  const std::string sheet =
      AgentPageStyleSheet(AgentPagePaletteFor("#1E7099", true));
  EXPECT_NE(std::string::npos,
            sheet.find(":where(h1){color:color-mix(in srgb, "
                       "var(--chroma-primary) 48%, white)!important;"))
      << sheet;
  EXPECT_NE(std::string::npos,
            sheet.find("--chroma-soft:rgba(30, 112, 153, .14);"))
      << sheet;
  EXPECT_NE(std::string::npos,
            sheet.find("html{scrollbar-color:rgba(30, 112, 153, .45) "
                       "transparent}"))
      << sheet;
}

// Linux-differs (agent_page_theme.h): both appearances in one sheet, each
// from the theme's colour for it (ThemedColors.swift:199-302), the dark one
// under the media query that follows Phi's appearance.
TEST(AgentPageThemeSheetTest, BothAppearancesOfTheSpacesTheme) {
  EXPECT_EQ(AgentPageStyleSheet(AgentPagePaletteFor("#3AA4D5", false)) +
                "\n@media (prefers-color-scheme: dark){\n" +
                AgentPageStyleSheet(AgentPagePaletteFor("#1E7099", true)) +
                "\n}",
            AgentPageThemeSheet("pure"));
  const struct {
    const char* id;
    const char* light;
    const char* dark;
  } kThemes[] = {
      {"pure", "#3AA4D5", "#1E7099"},  {"mist", "#57AED9", "#1E7099"},
      {"mint", "#73BD4B", "#48802A"},  {"aqua", "#4BB9BD", "#2A7D80"},
      {"iris", "#6357D9", "#3D339C"},  {"petal", "#B857D9", "#82339C"},
      {"coral", "#D95757", "#9C3E3E"}, {"amber", "#D9B857", "#9C8133"},
  };
  for (const auto& theme : kThemes) {
    const std::string sheet = AgentPageThemeSheet(theme.id);
    const size_t media = sheet.find("@media (prefers-color-scheme: dark)");
    ASSERT_NE(std::string::npos, media) << theme.id;
    EXPECT_LT(sheet.find(std::string("--chroma-primary:") + theme.light), media)
        << theme.id;
    EXPECT_NE(std::string::npos,
              sheet.find(std::string("--chroma-primary:") + theme.dark, media))
        << theme.id;
  }
}

// Mac Theme.default (Theme.swift:787): no pin, or an unknown one, is Pure.
TEST(AgentPageThemeSheetTest, AnUnknownThemeIsPure) {
  EXPECT_EQ(AgentPageThemeSheet("pure"), AgentPageThemeSheet(""));
  EXPECT_EQ(AgentPageThemeSheet("pure"), AgentPageThemeSheet("nonesuch"));
}

// Mac injectionScript(css:) (:191-212), the sheet as a JSON string literal
// (:217-222).
TEST(AgentPageInjectionScriptTest, ItIsMacsScript) {
  EXPECT_EQ(
      "(() => {\n"
      "  const id = 'phi-agent-page-theme';\n"
      "  const css = \"a{content:\\\"x\\\"}\\nb\\\\c\";\n"
      "  const apply = () => {\n"
      "    const root = document.documentElement;\n"
      "    if (!root) return;\n"
      "    let el = document.getElementById(id);\n"
      "    if (!el) {\n"
      "      el = document.createElement('style');\n"
      "      el.id = id;\n"
      "      root.appendChild(el);\n"
      "    }\n"
      "    if (el.textContent !== css) el.textContent = css;\n"
      "  };\n"
      "  apply();\n"
      "  if (document.readyState === 'loading') {\n"
      "    document.addEventListener('DOMContentLoaded', apply, { once: true "
      "});\n"
      "  }\n"
      "})();",
      AgentPageInjectionScript("a{content:\"x\"}\nb\\c"));
}

// --- The sessions ----------------------------------------------------------

std::string Json(const std::string& text) {
  return JsonQuoted(text);
}

std::string OnPage(const std::string& page,
                   const std::string& method,
                   const std::string& params) {
  return R"({"sessionId":")" + page + R"(","method":")" + method +
         R"(","params":)" + params + "}";
}

std::string Enable(const std::string& page) {
  return OnPage(page, "Page.enable", "{}");
}
std::string AddScript(const std::string& page, const std::string& css) {
  return OnPage(page, "Page.addScriptToEvaluateOnNewDocument",
                R"({"source":)" + Json(AgentPageInjectionScript(css)) + "}");
}
std::string Evaluate(const std::string& page, const std::string& expression) {
  return OnPage(
      page, "Runtime.evaluate",
      R"({"expression":)" + Json(expression) + R"(,"returnByValue":true})");
}
std::string Inject(const std::string& page, const std::string& css) {
  return Evaluate(page, AgentPageInjectionScript(css));
}
std::string RemoveScript(const std::string& page, const std::string& id) {
  return OnPage(page, "Page.removeScriptToEvaluateOnNewDocument",
                R"({"identifier":")" + id + R"("})");
}
// Mac :79.
std::string RemoveStyle(const std::string& page) {
  return Evaluate(page,
                  "document.getElementById('phi-agent-page-theme')?.remove()");
}

constexpr char kAutoAttach[] =
    R"({"method":"Target.setAutoAttach","params":{"autoAttach":true,)"
    R"("waitForDebuggerOnStart":false,"flatten":true,)"
    R"("filter":[{"type":"page"}]}})";

class AgentPageThemeTest : public ::testing::Test {
 protected:
  AgentPageThemeTest()
      : theme_(std::make_unique<AgentPageTheme>(
            &devtools_,
            [this](int delay_ms, std::function<void()> task) {
              delayed_.emplace_back(delay_ms, std::move(task));
            })) {}

  // Browser 300 styled with "A{}", its page "S1" attached and its script's
  // identifier "7" answered.
  uint64_t StyledWithOnePage() {
    theme_->Sync({{300, "A{}"}});
    const uint64_t session = *devtools_.OpenSessions().begin();
    devtools_.Attach(session, "S1");
    for (size_t i = 0; i < devtools_.sent.size(); ++i) {
      if (devtools_.sent[i].second.find("addScriptToEvaluate") !=
          std::string::npos) {
        devtools_.Answer(i, R"({"identifier":"7"})");
      }
    }
    return session;
  }
  void RunDelayed() {
    std::vector<std::pair<int, std::function<void()>>> tasks;
    tasks.swap(delayed_);
    for (auto& [delay, task] : tasks) {
      task();
    }
  }

  FakePageDevTools devtools_;
  std::vector<std::pair<int, std::function<void()>>> delayed_;
  std::unique_ptr<AgentPageTheme> theme_;
};

// Mac opens the app's own session (:99) and finds the window's pages by
// Browser.getWindowForTarget (:152-156); here the client's own browser-level
// session is scoped to the one Browser (phi_framework_api.h:1688-1706) and
// auto-attaches its pages.
TEST_F(AgentPageThemeTest, ABrowserGetsASessionOfItsOwnScopedToIt) {
  theme_->Sync({{300, "A{}"}, {301, "B{}"}});
  EXPECT_EQ((std::vector<std::string>{"", ""}), devtools_.opened);
  ASSERT_EQ(2u, devtools_.scopes.size());
  std::set<std::vector<int64_t>> scopes;
  for (const auto& [session, windows] : devtools_.scopes) {
    scopes.insert(windows);
    EXPECT_TRUE(SameMessages(std::vector<std::string>{kAutoAttach},
                             devtools_.SentOn(session)));
  }
  EXPECT_EQ((std::set<std::vector<int64_t>>{{300}, {301}}), scopes);
}

// Mac :164-175: Page.enable, the new-document script, and the script on the
// document already there.
TEST_F(AgentPageThemeTest, EveryPageThatAttachesIsStyled) {
  theme_->Sync({{300, "A{}"}});
  const uint64_t session = *devtools_.OpenSessions().begin();
  const size_t before = devtools_.sent.size();
  devtools_.Attach(session, "S1");
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{Enable("S1"), AddScript("S1", "A{}"),
                                Inject("S1", "A{}")}),
      devtools_.SentOn(session, before)));
  // A new tab of the task: its page attaches later and is styled too.
  const size_t later = devtools_.sent.size();
  devtools_.Attach(session, "S2");
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{Enable("S2"), AddScript("S2", "A{}"),
                                Inject("S2", "A{}")}),
      devtools_.SentOn(session, later)));
}

// Mac :120: page targets only.
TEST_F(AgentPageThemeTest, AnotherKindOfTargetIsLeftAlone) {
  theme_->Sync({{300, "A{}"}});
  const uint64_t session = *devtools_.OpenSessions().begin();
  const size_t before = devtools_.sent.size();
  devtools_.Attach(session, "W1", "service_worker");
  devtools_.Attach(session, "F1", "iframe");
  EXPECT_TRUE(devtools_.SentOn(session, before).empty());
}

// Mac :122: a Browser already carrying the sheet is not touched again.
TEST_F(AgentPageThemeTest, TheSameSheetAgainSendsNothing) {
  const uint64_t session = StyledWithOnePage();
  const size_t before = devtools_.sent.size();
  theme_->Sync({{300, "A{}"}});
  EXPECT_TRUE(devtools_.SentOn(session, before).empty());
  EXPECT_EQ(1u, devtools_.opened.size());
}

// Mac :124-149: a changed sheet restyles in place through the held session.
TEST_F(AgentPageThemeTest, AChangedSheetRestylesInPlace) {
  const uint64_t session = StyledWithOnePage();
  const size_t before = devtools_.sent.size();
  theme_->Sync({{300, "B{}"}});
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{RemoveScript("S1", "7"), AddScript("S1", "B{}"),
                                Inject("S1", "B{}")}),
      devtools_.SentOn(session, before)));
  EXPECT_EQ(1u, devtools_.opened.size());
}

// Mac clear (:77-93): the script and the element go from every page, then
// the session closes; nothing stays behind on a page the user takes over.
TEST_F(AgentPageThemeTest, ClearingRemovesEverythingThenCloses) {
  const uint64_t session = StyledWithOnePage();
  const size_t before = devtools_.sent.size();
  theme_->Sync({});
  EXPECT_TRUE(SameMessages(
      (std::vector<std::string>{RemoveScript("S1", "7"), RemoveStyle("S1")}),
      devtools_.SentOn(session, before)));
  // The removals are not dropped by a close before they ran
  // (phi_devtools_transport.cc: Close forgets queued messages).
  EXPECT_TRUE(devtools_.IsOpen(session));
  devtools_.Answer(before);
  EXPECT_TRUE(devtools_.IsOpen(session));
  devtools_.Answer(before + 1);
  EXPECT_FALSE(devtools_.IsOpen(session));
  EXPECT_EQ(std::vector<uint64_t>{session}, devtools_.closed);
}

// Mac's commands give up after 15 s (AppDevToolsPageSession.swift:247-248):
// a page that never answers (a dialog holds it) does not keep the session.
TEST_F(AgentPageThemeTest, ClearingWaitsFifteenSecondsAtMost) {
  const uint64_t session = StyledWithOnePage();
  theme_->Sync({});
  ASSERT_TRUE(devtools_.IsOpen(session));
  ASSERT_EQ(1u, delayed_.size());
  EXPECT_EQ(15000, delayed_[0].first);
  RunDelayed();
  EXPECT_FALSE(devtools_.IsOpen(session));
}

TEST_F(AgentPageThemeTest, ClearingWithNoPageClosesAtOnce) {
  theme_->Sync({{300, "A{}"}});
  const uint64_t session = *devtools_.OpenSessions().begin();
  theme_->Sync({});
  EXPECT_FALSE(devtools_.IsOpen(session));
}

// The new-document script has not answered yet: the element still goes, and
// the script goes with the session (Mac :25-28).
TEST_F(AgentPageThemeTest, APageWhoseScriptHasNoIdYetLosesItsElement) {
  theme_->Sync({{300, "A{}"}});
  const uint64_t session = *devtools_.OpenSessions().begin();
  devtools_.Attach(session, "S1");
  const size_t before = devtools_.sent.size();
  theme_->Sync({});
  EXPECT_TRUE(SameMessages(std::vector<std::string>{RemoveStyle("S1")},
                           devtools_.SentOn(session, before)));
}

TEST_F(AgentPageThemeTest, APageThatGoesWhileClearingIsNotWaitedFor) {
  const uint64_t session = StyledWithOnePage();
  theme_->Sync({});
  devtools_.Detach(session, "S1");
  EXPECT_FALSE(devtools_.IsOpen(session));
}

TEST_F(AgentPageThemeTest, APageAttachingWhileClearingIsNotStyled) {
  const uint64_t session = StyledWithOnePage();
  theme_->Sync({});
  const size_t before = devtools_.sent.size();
  devtools_.Attach(session, "S2");
  EXPECT_TRUE(devtools_.SentOn(session, before).empty());
}

// Hand back while the takeover's clearing still waits: a new session styles
// the Browser; the old one finishes its clearing.
TEST_F(AgentPageThemeTest, StylingAgainWhileClearingOpensANewSession) {
  const uint64_t first = StyledWithOnePage();
  theme_->Sync({});
  theme_->Sync({{300, "A{}"}});
  ASSERT_EQ(2u, devtools_.opened.size());
  EXPECT_TRUE(devtools_.IsOpen(first));
  RunDelayed();
  EXPECT_FALSE(devtools_.IsOpen(first));
  EXPECT_EQ(1u, devtools_.OpenSessions().size());
}

// The framework ended the session: it is released, and the next Sync that
// wants the Browser styled opens another.
TEST_F(AgentPageThemeTest, ASessionTheFrameworkEndedIsReleasedAndRenewed) {
  const uint64_t session = StyledWithOnePage();
  devtools_.CloseFromFramework(session);
  EXPECT_EQ(std::vector<uint64_t>{session}, devtools_.closed);
  theme_->Sync({{300, "A{}"}});
  EXPECT_EQ(2u, devtools_.opened.size());
}

TEST_F(AgentPageThemeTest, ARefusedSessionLeavesNothingBehind) {
  devtools_.refuse_open = true;
  theme_->Sync({{300, "A{}"}});
  theme_->Sync({});
  EXPECT_TRUE(devtools_.sent.empty());
  EXPECT_TRUE(devtools_.closed.empty());
}

// The client frees its PhiDevToolsClient only after closing its sessions
// (phi_framework_api.h:1989-1991).
TEST_F(AgentPageThemeTest, GoingAwayClosesEverySession) {
  StyledWithOnePage();
  theme_->Sync({{300, "A{}"}, {301, "B{}"}});
  theme_.reset();
  EXPECT_TRUE(devtools_.OpenSessions().empty());
}

// Review: a timeout posted by a clearing must not reach a theme that is gone
// (the controller replaces it in SetAgentPageDevTools).
TEST_F(AgentPageThemeTest, AClearingTimeoutAfterTheThemeWentDoesNothing) {
  StyledWithOnePage();
  theme_->Sync({});
  ASSERT_EQ(1u, delayed_.size());
  theme_.reset();
  RunDelayed();
  EXPECT_TRUE(devtools_.OpenSessions().empty());
}

// Review: the new-document script a restyle replaced before it answered is
// removed when its answer comes; the page keeps only the newest one.
TEST_F(AgentPageThemeTest, AScriptARestyleReplacedIsRemovedWhenItAnswers) {
  theme_->Sync({{300, "A{}"}});
  const uint64_t session = *devtools_.OpenSessions().begin();
  devtools_.Attach(session, "S1");
  size_t old_add = 0;
  for (size_t i = 0; i < devtools_.sent.size(); ++i) {
    if (devtools_.sent[i].second.find("addScriptToEvaluate") !=
        std::string::npos) {
      old_add = i;
    }
  }
  theme_->Sync({{300, "B{}"}});
  const size_t new_add = devtools_.sent.size() - 2;
  EXPECT_TRUE(
      JsonEq(FakePageDevTools::WithoutId(devtools_.sent[new_add].second),
             AddScript("S1", "B{}")));
  const size_t before = devtools_.sent.size();
  devtools_.Answer(old_add, R"({"identifier":"old"})");
  EXPECT_TRUE(SameMessages(std::vector<std::string>{RemoveScript("S1", "old")},
                           devtools_.SentOn(session, before)));
  devtools_.Answer(new_add, R"({"identifier":"new"})");
  const size_t clearing = devtools_.sent.size();
  theme_->Sync({});
  EXPECT_TRUE(SameMessages(
      std::vector<std::string>{RemoveScript("S1", "new"), RemoveStyle("S1")},
      devtools_.SentOn(session, clearing)));
}

}  // namespace
}  // namespace phi_client
