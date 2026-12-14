// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/reader_document.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

#include "base/strings/string_number_conversions.h"
#include "client/i18n.h"

namespace phi_client {

namespace {

// Mac's ReaderDocumentBuilder.swift (below "D"), ReaderStyle.swift (below
// "S") and ReaderExportService.swift (below "E"), head f616b194.

// D:28: the default body size, ReaderStyle.standard's (S:34-42).
constexpr int kDefaultFontSize = 19;

// D:91-152: a theme's palette, in the order of ReaderStyle.Theme.allCases
// (S:84-85) without matchBrowser, which is resolved before it reaches the
// document (D:156).
struct Palette {
  const char* theme;
  uint32_t background;
  uint32_t text;
  uint32_t muted;
  uint32_t rule;
  uint32_t accent;
  uint32_t surface;
  bool dark;
};
constexpr std::array<Palette, 7> kPalettes = {{
    {"light", 0xFBFBF9, 0x1C1C1E, 0x6B6B70, 0xE2E2DD, 0x0B5CD5, 0xF2F2EE,
     false},
    {"sepia", 0xF6EFE1, 0x3B3226, 0x7A6E5C, 0xE0D5BF, 0x9A5B12, 0xEFE6D3,
     false},
    {"yellow", 0xFBF3C9, 0x2A2405, 0x6B6231, 0xE6D98F, 0x8A4B00, 0xF4E9A9,
     false},
    {"blue", 0xE8F0FA, 0x172533, 0x566577, 0xC6D9EF, 0x0A4FA0, 0xDBE8F7, false},
    {"dark", 0x1A1A1C, 0xE6E6E3, 0x9A9A9F, 0x333336, 0x6EA8FE, 0x232326, true},
    {"dim", 0x26262A, 0xB9B9BE, 0x909097, 0x3A3A3F, 0x8FB6E8, 0x2E2E33, true},
    {"contrast", 0x000000, 0xFFFFFF, 0xC8C8C8, 0x8A8A8A, 0xFFD400, 0x111111,
     true},
}};

// A variant and its CSS value (S:63-151), in allCases order.
struct Variant {
  const char* name;
  const char* value;
};
constexpr std::array<Variant, 4> kWidths = {{
    {"narrow", "32em"},
    {"normal", "40em"},
    {"wide", "56em"},
    {"full", "none"},
}};
constexpr std::array<Variant, 5> kTypefaces = {{
    {"serif", "Georgia, \"Times New Roman\", serif"},
    {"sans",
     "-apple-system, BlinkMacSystemFont, \"Helvetica Neue\", "
     "sans-serif"},
    {"book",
     "\"Iowan Old Style\", Palatino, \"Book Antiqua\", Georgia, "
     "serif"},
    {"rounded",
     "ui-rounded, \"SF Pro Rounded\", \"Hiragino Maru Gothic "
     "ProN\", -apple-system, sans-serif"},
    {"mono", "ui-monospace, \"SF Mono\", SFMono-Regular, Menlo, monospace"},
}};
constexpr std::array<Variant, 4> kLineHeights = {{
    {"tight", "1.4"},
    {"normal", "1.65"},
    {"relaxed", "1.9"},
    {"loose", "2.15"},
}};
constexpr std::array<Variant, 3> kLetterSpacings = {{
    {"normal", "normal"},
    {"wide", "0.02em"},
    {"wider", "0.06em"},
}};

// D:216-237, from the source's own text (two characters and the dashes of
// its comments are not ASCII: written as their UTF-8 bytes).
constexpr std::string_view kStylesBeforeFontSize =
    R"css(/* Prose only. An illustration is hidden with its caption, because a
   caption describing something that is not there reads as a fault
   rather than a choice, but inline SVG stays: a page that sets its
   equations as SVG )css"
    "\xE2\x80\x94"
    R"css( which every MathJax page does )css"
    "\xE2\x80\x94"
    R"css( would otherwise
   lose its argument along with its pictures. */
html[data-images="off"] img,
html[data-images="off"] picture,
html[data-images="off"] video,
html[data-images="off"] figure { display: none; }
/* Still links, just no longer shouting. */
html[data-links="off"] a {
  color: inherit;
  text-decoration: none;
}
* { box-sizing: border-box; }
html, body {
  margin: 0;
  padding: 0;
  background: var(--phi-bg);
  color: var(--phi-text);
}
body {
  font-size: )css";
// D:238-441.
constexpr std::string_view kStylesAfterFontSize =
    R"css(px;
  -webkit-font-smoothing: antialiased;
}
.phi-reader {
  margin: 0 auto;
  padding: 56px 28px 96px;
}
.phi-title {
  font-family: -apple-system, BlinkMacSystemFont, "Helvetica Neue", sans-serif;
  font-size: 1.9em;
  line-height: 1.2;
  font-weight: 700;
  margin: 0 0 12px;
}
.phi-meta {
  font-family: -apple-system, BlinkMacSystemFont, "Helvetica Neue", sans-serif;
  font-size: 0.72em;
  letter-spacing: 0.02em;
  text-transform: uppercase;
  color: var(--phi-muted);
  margin: 0 0 28px;
  padding-bottom: 24px;
  border-bottom: 1px solid var(--phi-rule);
}
article > *:first-child { margin-top: 0; }
p { margin: 0 0 1.1em; }
h1, h2, h3, h4, h5, h6 {
  font-family: -apple-system, BlinkMacSystemFont, "Helvetica Neue", sans-serif;
  line-height: 1.3;
  margin: 1.8em 0 0.6em;
}
h2 { font-size: 1.35em; }
h3 { font-size: 1.15em; }
h4, h5, h6 { font-size: 1em; }
a { color: var(--phi-accent); text-decoration: underline; }
img, video, svg {
  max-width: 100%;
  height: auto;
  display: block;
  margin: 1.6em auto;
  border-radius: 4px;
}
figure { margin: 1.8em 0; }
/* A figure whose pixels could not be recovered (PDF path): show the
   caption in place so the reading order still makes sense. */
.phi-figure-placeholder {
  border: 1px dashed var(--phi-rule);
  border-radius: 6px;
  padding: 14px 16px;
  background: var(--phi-surface);
}
.phi-figure-placeholder figcaption { margin: 0; text-align: left; }
figcaption {
  font-family: -apple-system, BlinkMacSystemFont, "Helvetica Neue", sans-serif;
  font-size: 0.76em;
  color: var(--phi-muted);
  text-align: center;
  margin-top: 0.6em;
}
blockquote {
  margin: 1.6em 0;
  padding: 0.2em 0 0.2em 1.2em;
  border-left: 3px solid var(--phi-rule);
  color: var(--phi-muted);
  font-style: italic;
}
pre, code, kbd, samp {
  font-family: "SF Mono", SFMono-Regular, Menlo, Consolas, monospace;
  /* Tracking is a prose setting. Widening a monospace face breaks the
     column alignment that is the whole reason code is set in one. */
  letter-spacing: normal;
}
code {
  font-size: 0.85em;
  background: var(--phi-surface);
  padding: 0.15em 0.35em;
  border-radius: 3px;
}
pre {
  background: var(--phi-surface);
  padding: 14px 16px;
  border-radius: 6px;
  overflow-x: auto;
  font-size: 0.82em;
  line-height: 1.5;
}
pre code { background: none; padding: 0; font-size: 1em; }
ul, ol { margin: 0 0 1.1em; padding-left: 1.4em; }
li { margin-bottom: 0.4em; }
hr { border: 0; border-top: 1px solid var(--phi-rule); margin: 2.2em 0; }
/* A thread is many short pieces by different people, so the reader has
   to answer three questions a concatenated page cannot: where does this
   one end, who wrote it, and is it a post or a reply to one.

   A full-width rule closes each top-level post. The name answers the
   second question and so is set in body colour and weight )css"
    "\xE2\x80\x94"
    R"css( as a muted
   caption, the same grey as the score, it read as a footnote and the
   posts ran together. Depth answers the third: replies lose the rule,
   gain a spine on the left and step inward, capped so the deepest
   reply is still worth reading at the narrow width. */
.phi-post {
  border-top: 1px solid var(--phi-rule);
  padding-top: 1.3em;
  margin: 1.9em 0 0;
}
.phi-post:first-child { border-top: none; padding-top: 0; margin-top: 0; }
.phi-post-by {
  display: flex;
  flex-wrap: wrap;
  align-items: baseline;
  gap: 0 0.55em;
  margin: 0 0 0.7em;
}
.phi-post-author {
  color: var(--phi-text);
  font-weight: 600;
  font-size: 0.92em;
  letter-spacing: 0.01em;
}
.phi-post-meta {
  color: var(--phi-muted);
  font-size: 0.78em;
}
/* Only between the two, so a post with a score and no name does not
   start with a dangling separator. */
.phi-post-author + .phi-post-meta::before {
  content: ")css"
    "\xC2\xB7"
    R"css(";
  margin-right: 0.5em;
}
/* An indented reply belongs to the one above it, so the separator
   becomes a spine on the left rather than a full-width rule implying a
   new top-level post, and the arrow says which it is without relying
   on the indent surviving a narrow window. */
.phi-post[data-depth] {
  border-top: none;
  border-left: 2px solid var(--phi-rule);
  padding: 0.1em 0 0.1em 1em;
  margin-top: 1.2em;
}
.phi-post[data-depth] .phi-post-author::before {
  content: ")css"
    "\xE2\x86\xB3"
    R"css(";
  color: var(--phi-muted);
  font-weight: 400;
  margin-right: 0.4em;
}
.phi-post[data-depth="2"] { margin-left: 1.3em; }
.phi-post[data-depth="3"] { margin-left: 2.6em; }
.phi-post[data-depth="4"] { margin-left: 3.9em; }
.phi-post[data-depth="5"] { margin-left: 5.2em; }
/* Wide content scrolls inside its own box; the page never does. */
.phi-table-scroll, table { display: block; overflow-x: auto; }
table {
  width: 100%;
  border-collapse: collapse;
  font-size: 0.86em;
  margin: 1.6em 0;
}
/* An infobox is a summary card, not a data table: MediaWiki sites put
   one in the right rail of an article and the reader should read the
   same way. Without this it inherits the full-width table rules above
   and becomes a two-thousand-pixel block before the first paragraph.
   `display: table` undoes the scroll treatment, which a card neither
   needs nor survives. */
.infobox {
  display: table;
  float: right;
  clear: right;
  width: 16em;
  max-width: 45%;
  margin: 0.3em 0 1.2em 1.6em;
  padding: 0.2em;
  border: 1px solid var(--phi-rule);
  border-radius: 6px;
  background: var(--phi-surface);
  font-size: 0.74em;
  overflow: visible;
}
.infobox th, .infobox td {
  border: none;
  padding: 0.25em 0.5em;
  vertical-align: top;
}
.infobox img { max-width: 100%; height: auto; }
.infobox caption, .infobox > tbody > tr > th[colspan] {
  font-weight: 600;
  text-align: center;
}
/* Too narrow to sit beside the text: give it the full column instead
   of squeezing the prose into a gutter. */
@media (max-width: 34em) {
  .infobox {
    float: none;
    width: auto;
    max-width: none;
    margin: 1.4em 0;
  }
}
th, td {
  border: 1px solid var(--phi-rule);
  padding: 7px 10px;
  text-align: left;
}
th { background: var(--phi-surface); font-weight: 600; }
sup, sub { line-height: 0; font-size: 0.72em; })css";

// D:202-204.
std::string Css(uint32_t value) {
  std::array<char, 8> text{};
  std::snprintf(text.data(), text.size(), "#%06x", value);
  return text.data();
}

// D:154-172.
std::string ThemeBlocks() {
  std::string out;
  for (const Palette& palette : kPalettes) {
    if (!out.empty()) {
      out += "\n";
    }
    out += std::string("html[data-theme=\"") + palette.theme + "\"] {\n" +
           "  color-scheme: " + (palette.dark ? "dark" : "light") + ";\n" +
           "  --phi-bg: " + Css(palette.background) + ";\n" +
           "  --phi-text: " + Css(palette.text) + ";\n" +
           "  --phi-muted: " + Css(palette.muted) + ";\n" +
           "  --phi-rule: " + Css(palette.rule) + ";\n" +
           "  --phi-accent: " + Css(palette.accent) + ";\n" +
           "  --phi-surface: " + Css(palette.surface) + ";\n" + "}";
  }
  return out;
}

// D:174-200: `html[data-<attribute>="<name>"]<selector> { <property>:
// <value>; }` per variant, one per line.
template <size_t N>
std::string VariantBlocks(const std::array<Variant, N>& variants,
                          const char* attribute,
                          const char* selector,
                          const char* property) {
  std::string out;
  for (const Variant& variant : variants) {
    if (!out.empty()) {
      out += "\n";
    }
    out += std::string("html[data-") + attribute + "=\"" + variant.name +
           "\"]" + selector + " { " + property + ": " + variant.value + "; }";
  }
  return out;
}

// D:209-443.
std::string Stylesheet(int font_size) {
  return ThemeBlocks() + "\n" +
         VariantBlocks(kWidths, "width", " .phi-reader", "max-width") + "\n" +
         VariantBlocks(kTypefaces, "typeface", " body", "font-family") + "\n" +
         VariantBlocks(kLineHeights, "line-height", " body", "line-height") +
         "\n" +
         VariantBlocks(kLetterSpacings, "letter-spacing", " body",
                       "letter-spacing") +
         "\n" + std::string(kStylesBeforeFontSize) +
         base::NumberToString(font_size) + std::string(kStylesAfterFontSize);
}

// D:449-463.
std::string Escape(std::string_view value) {
  std::string out;
  out.reserve(value.size());
  for (const char c : value) {
    switch (c) {
      case '&':
        out += "&amp;";
        break;
      case '<':
        out += "&lt;";
        break;
      case '>':
        out += "&gt;";
        break;
      case '"':
        out += "&quot;";
        break;
      case '\'':
        out += "&#39;";
        break;
      default:
        out += c;
    }
  }
  return out;
}

// The code point that starts at text[at] and its length in bytes (the text
// is valid UTF-8: it came out of the JSON reader).
char32_t CodePointAt(std::string_view text, size_t at, size_t* length) {
  const auto byte = [&](size_t i) {
    return static_cast<unsigned char>(text[at + i]);
  };
  const unsigned char lead = byte(0);
  size_t size = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
  if (at + size > text.size()) {
    size = 1;
  }
  char32_t point = size == 1   ? lead
                   : size == 2 ? lead & 0x1Fu
                   : size == 3 ? lead & 0x0Fu
                               : lead & 0x07u;
  for (size_t i = 1; i < size; ++i) {
    point = (point << 6) | (byte(i) & 0x3Fu);
  }
  *length = size;
  return point;
}

// Foundation's CharacterSet.controlCharacters (Unicode Cc) and the
// characters E:94 names.
bool Forbidden(char32_t c) {
  return c < 0x20 || (c >= 0x7F && c <= 0x9F) ||
         std::u32string_view(U"/\\:?%*|\"<>").find(c) !=
             std::u32string_view::npos;
}

// Unicode White_Space: what the regular expression's \s collapses and
// .whitespacesAndNewlines trims (E:97-99).
bool WhiteSpace(char32_t c) {
  return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0 ||
         c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 ||
         c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

}  // namespace

std::string ReaderArticleDocument(const ReaderDocumentArticle& article) {
  // D:33-45.
  const std::string lang =
      article.lang ? " lang=\"" + Escape(*article.lang) + "\"" : "";
  std::string header =
      "<h1 class=\"phi-title\">" + Escape(article.title) + "</h1>";
  std::string meta;
  int parts = 0;
  for (const std::optional<std::string>* part :
       {&article.byline, &article.site_name}) {
    if (*part) {
      // Joined by a space, a middle dot (U+00B7) and a space (D:44).
      meta += (parts++ == 0 ? "" : " \xC2\xB7 ") + Escape(**part);
    }
  }
  if (parts > 0) {
    header += "<p class=\"phi-meta\">" + meta + "</p>";
  }
  // D:70-85 for ReaderStyle.standard resolved light (S:34-42, :91-93).
  const std::string attributes =
      " data-theme=\"light\" data-width=\"normal\" data-typeface=\"serif\" "
      "data-line-height=\"normal\" data-letter-spacing=\"normal\" "
      "data-images=\"on\" data-links=\"on\"";
  // D:47-63.
  return "<!DOCTYPE html>\n<html" + lang + attributes +
         ">\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" "
         "content=\"width=device-width, initial-scale=1\">\n<title>" +
         Escape(article.title) + "</title>\n<style>" +
         Stylesheet(kDefaultFontSize) +
         "</style>\n</head>\n<body>\n<main class=\"phi-reader\">\n<header>" +
         header + "</header>\n<article>" + article.content_html +
         "</article>\n</main>\n</body>\n</html>";
}

std::string ReaderSuggestedFileName(const std::string& title) {
  // E:93-111: separators to spaces, white space collapsed to one space and
  // trimmed, one leading dot dropped, "Article" when nothing is left, then
  // whole characters off the end while the UTF-8 is over 120 bytes.
  std::string base;
  bool space = false;
  for (size_t at = 0; at < title.size();) {
    size_t length = 0;
    const char32_t c = CodePointAt(title, at, &length);
    if (Forbidden(c) || WhiteSpace(c)) {
      space = true;
    } else {
      if (space && !base.empty()) {
        base += ' ';
      }
      space = false;
      base.append(title, at, length);
    }
    at += length;
  }
  if (!base.empty() && base.front() == '.') {
    base.erase(0, 1);
  }
  if (base.empty()) {
    base = std::string(i18n::T("browser.readerView.untitledArticle"));
  }
  while (base.size() > 120) {
    size_t last = base.size() - 1;
    while (last > 0 &&
           (static_cast<unsigned char>(base[last]) & 0xC0) == 0x80) {
      --last;
    }
    base.erase(last);
  }
  return base + ".html";
}

}  // namespace phi_client
