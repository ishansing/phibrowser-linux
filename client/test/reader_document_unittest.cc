// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.
//
// The standalone article document of
// agentSpace.readerDocument, Mac's ReaderDocumentBuilder
// (Sources/UserInterface/WebContent/ReaderDocumentBuilder.swift, below "D")
// with the reader's default style, and Mac's file name rule
// (Sources/States/ReaderExportService.swift:82-112, below "E"). The cases
// follow Mac's own tests (Tests/PhiBrowserTests/ReaderDocumentBuilderTests,
// ReaderExportTests).

#include "client/reader_document.h"

#include <string>
#include <utility>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

ReaderDocumentArticle Plain(std::string html) {
  ReaderDocumentArticle article;
  article.title = "Title";
  article.lang = "en";
  article.content_html = std::move(html);
  return article;
}

bool Has(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

// D:47-63 with ReaderStyle.standard (ReaderStyle.swift:34-42) resolved
// light (the agent path passes appearanceIsDark false,
// AgentSpaceRouter+Reader.swift:106-110): the head and the end exactly.
TEST(ReaderDocumentTest, TheDocumentIsMacsWithTheDefaultStyle) {
  const std::string doc =
      ReaderArticleDocument(Plain("<p>body</p><img src=\"http://x/a.png\">"));
  const std::string head =
      "<!DOCTYPE html>\n"
      "<html lang=\"en\" data-theme=\"light\" data-width=\"normal\" "
      "data-typeface=\"serif\" data-line-height=\"normal\" "
      "data-letter-spacing=\"normal\" data-images=\"on\" data-links=\"on\">\n"
      "<head>\n"
      "<meta charset=\"utf-8\">\n"
      "<meta name=\"viewport\" content=\"width=device-width, "
      "initial-scale=1\">\n"
      "<title>Title</title>\n"
      "<style>html[data-theme=\"light\"] {\n"
      "  color-scheme: light;\n"
      "  --phi-bg: #fbfbf9;\n";
  EXPECT_EQ(head, doc.substr(0, head.size()));
  const std::string tail =
      "</style>\n"
      "</head>\n"
      "<body>\n"
      "<main class=\"phi-reader\">\n"
      "<header><h1 class=\"phi-title\">Title</h1></header>\n"
      // The images keep their origin URLs: inlining is the inliner's;
      // Mac's inlineImages false is this document (E:76).
      "<article><p>body</p><img src=\"http://x/a.png\"></article>\n"
      "</main>\n"
      "</body>\n"
      "</html>";
  ASSERT_GE(doc.size(), tail.size());
  EXPECT_EQ(tail, doc.substr(doc.size() - tail.size()));
  // The font size of the default style (D:28, :238).
  EXPECT_TRUE(Has(doc, "  font-size: 19px;\n"));
}

// Mac testTheDocumentCarriesEveryVariant: every palette and variant is in
// the stylesheet; the root attributes pick one (D:206-215).
TEST(ReaderDocumentTest, TheDocumentCarriesEveryVariant) {
  const std::string doc = ReaderArticleDocument(Plain("<p>x</p>"));
  for (const char* width : {"narrow", "normal", "wide", "full"}) {
    EXPECT_TRUE(Has(doc, std::string("html[data-width=\"") + width + "\"]"))
        << width;
  }
  for (const char* face : {"serif", "sans", "book", "rounded", "mono"}) {
    EXPECT_TRUE(Has(doc, std::string("html[data-typeface=\"") + face + "\"]"))
        << face;
  }
  for (const char* theme :
       {"light", "sepia", "yellow", "blue", "dark", "dim", "contrast"}) {
    EXPECT_TRUE(Has(doc, std::string("html[data-theme=\"") + theme + "\"]"))
        << theme;
  }
  EXPECT_FALSE(Has(doc, "html[data-theme=\"matchBrowser\"]"));
  for (const char* height : {"tight", "normal", "relaxed", "loose"}) {
    EXPECT_TRUE(
        Has(doc, std::string("html[data-line-height=\"") + height + "\"]"))
        << height;
  }
  for (const char* spacing : {"normal", "wide", "wider"}) {
    EXPECT_TRUE(
        Has(doc, std::string("html[data-letter-spacing=\"") + spacing + "\"]"))
        << spacing;
  }
  EXPECT_TRUE(Has(doc, "html[data-images=\"off\"]"));
  EXPECT_TRUE(Has(doc, "html[data-links=\"off\"]"));
  EXPECT_TRUE(Has(doc, "max-width: 32em"));
  EXPECT_TRUE(Has(doc, "max-width: none"));
  EXPECT_TRUE(Has(doc, "#f6efe1"));  // Sepia.
  // ReaderStyle.swift:104-118 and :128-149.
  EXPECT_TRUE(
      Has(doc,
          "html[data-typeface=\"book\"] body { font-family: \"Iowan "
          "Old Style\", Palatino, \"Book Antiqua\", Georgia, serif; }"));
  EXPECT_TRUE(Has(doc,
                  "html[data-line-height=\"loose\"] body { line-height: "
                  "2.15; }"));
  EXPECT_TRUE(Has(doc,
                  "html[data-letter-spacing=\"wider\"] body { "
                  "letter-spacing: 0.06em; }"));
}

// Mac testStylesEveryPartOfAThreadTheExtractorEmits.
TEST(ReaderDocumentTest, ThreadsAreStyled) {
  const std::string doc = ReaderArticleDocument(Plain("<p>x</p>"));
  for (const char* rule :
       {".phi-post {", ".phi-post-by {", ".phi-post-author {",
        ".phi-post-meta {", ".phi-post[data-depth] {"}) {
    EXPECT_TRUE(Has(doc, rule)) << rule;
  }
  for (int depth = 2; depth <= 5; ++depth) {
    EXPECT_TRUE(Has(doc, "[data-depth=\"" + std::to_string(depth) + "\"]"))
        << depth;
  }
  // D:364 and D:378, the two characters Mac writes as themselves (UTF-8).
  EXPECT_TRUE(Has(doc, "content: \"\xC2\xB7\";"));
  EXPECT_TRUE(Has(doc, "content: \"\xE2\x86\xB3\";"));
}

// D:33-45: lang only when the article has one; byline and site name joined
// by " \u00b7 " (a middle dot) in a meta line only when there is one; the
// title, byline, site name and lang escaped (D:449-463); the article markup is
// not (the extension sanitised it, D:447-448).
TEST(ReaderDocumentTest, TheHeaderEscapesWhatItInterpolates) {
  ReaderDocumentArticle article;
  article.title = "A <b> & \"c\" 'd'";
  article.byline = "Ann & Bo";
  article.site_name = "Site";
  article.content_html = "<p>a &amp; b</p>";
  const std::string doc = ReaderArticleDocument(article);
  EXPECT_TRUE(Has(doc, "<html data-theme=\"light\""));
  EXPECT_TRUE(
      Has(doc, "<title>A &lt;b&gt; &amp; &quot;c&quot; &#39;d&#39;</title>"));
  EXPECT_TRUE(Has(doc,
                  "<header><h1 class=\"phi-title\">A &lt;b&gt; &amp; "
                  "&quot;c&quot; &#39;d&#39;</h1><p class=\"phi-meta\">Ann "
                  "&amp; Bo \xC2\xB7 Site</p></header>"));
  EXPECT_TRUE(Has(doc, "<article><p>a &amp; b</p></article>"));

  ReaderDocumentArticle only_site = Plain("<p>x</p>");
  only_site.site_name = "Site";
  only_site.lang = "fr\"x";
  const std::string site_doc = ReaderArticleDocument(only_site);
  EXPECT_TRUE(Has(site_doc, "<html lang=\"fr&quot;x\" data-theme"));
  EXPECT_TRUE(Has(site_doc, "</h1><p class=\"phi-meta\">Site</p></header>"));
}

// Mac ReaderExportTests (the file name half).
TEST(ReaderDocumentTest, TheFileNameIsMacs) {
  EXPECT_EQ("One week of bugs.html",
            ReaderSuggestedFileName("One week of bugs"));
  EXPECT_EQ("TCP IP illustrated.html",
            ReaderSuggestedFileName("TCP/IP illustrated"));
  EXPECT_EQ("a b c d e f g h.html",
            ReaderSuggestedFileName("a:b?c*d|e\"f<g>h"));
  EXPECT_EQ("Rate limiting and you.html",
            ReaderSuggestedFileName("Rate  limiting //  and you"));
  EXPECT_EQ("Article.html", ReaderSuggestedFileName("   "));
  EXPECT_EQ("Article.html", ReaderSuggestedFileName("///"));
  EXPECT_EQ("bashrc explained.html",
            ReaderSuggestedFileName(".bashrc explained"));
  // % and backslash too (E:94); a control character and NUL are separators
  // as well; a no-break space is whitespace (collapsed, trimmed).
  EXPECT_EQ("a b c d.html",
            ReaderSuggestedFileName(std::string("a%b\\c\t\x01") + '\0' + "d"));
  EXPECT_EQ("x y.html", ReaderSuggestedFileName("\xC2\xA0x \xC2\xA0 y"));
}

// E:108-110: the base is cut to 120 bytes of UTF-8, at a character
// boundary: a CJK title reaches it in a third of the characters.
TEST(ReaderDocumentTest, TheFileNameIsCutInBytesAtACharacter) {
  std::string cjk;
  for (int i = 0; i < 40; ++i) {
    cjk += "\xE7\xA7\x91\xE6\x8A\x80";  // Two 3-byte characters.
  }
  const std::string name = ReaderSuggestedFileName(cjk);
  EXPECT_EQ(120u + 5u, name.size());  // 40 characters and ".html".
  EXPECT_EQ(".html", name.substr(name.size() - 5));
  EXPECT_EQ(std::string(70, 'a') + ".html",
            ReaderSuggestedFileName(std::string(70, 'a')));
  EXPECT_EQ(std::string(120, 'a') + ".html",
            ReaderSuggestedFileName(std::string(130, 'a')));
}

}  // namespace
}  // namespace phi_client
