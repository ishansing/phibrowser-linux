// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/reader_json.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/json_write.h"
#include "client/reader_document.h"

namespace phi_client {

namespace {

std::optional<base::DictValue> ReadObject(std::string_view json) {
  return base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
}

std::string Write(base::Value value) {
  std::string json;
  base::JSONWriter::Write(value, &json);
  return json;
}

// A JSON number that is a whole number (Swift's Int decoding of a JSON
// number accepts 3 and 3.0, not 3.5).
std::optional<int64_t> WholeNumber(const base::Value* value) {
  if (!value) {
    return std::nullopt;
  }
  if (value->is_int()) {
    return value->GetInt();
  }
  if (value->is_double()) {
    const double d = value->GetDouble();
    if (d >= -9.0e15 && d <= 9.0e15 &&
        static_cast<double>(static_cast<int64_t>(d)) == d) {
      return static_cast<int64_t>(d);
    }
  }
  return std::nullopt;
}

// Swift's decoding of an optional field: absent or null, or of the type.
bool OptionalString(const base::DictValue& dict, std::string_view key) {
  const base::Value* value = dict.Find(key);
  return !value || value->is_none() || value->is_string();
}

bool OptionalNumber(const base::DictValue& dict, std::string_view key) {
  const base::Value* value = dict.Find(key);
  return !value || value->is_none() || value->is_int() || value->is_double();
}

// Whether `value` decodes as Mac's WireArticle
// (ReaderExtensionBridge.swift:226-239).
bool IsWireArticle(const base::Value& value) {
  const base::DictValue* article = value.GetIfDict();
  if (!article) {
    return false;
  }
  for (const char* key : {"sourceUrl", "title", "contentHtml", "rung"}) {
    if (!article->FindString(key)) {
      return false;
    }
  }
  const base::Value* coverage = article->Find("coverage");
  if (!coverage || !(coverage->is_int() || coverage->is_double())) {
    return false;
  }
  const base::ListValue* blocks = article->FindList("codeBlocks");
  if (!blocks) {
    return false;
  }
  for (const base::Value& block : *blocks) {
    if (!block.is_string()) {
      return false;
    }
  }
  for (const char* key : {"byline", "siteName", "lang", "contentMarkdown"}) {
    if (!OptionalString(*article, key)) {
      return false;
    }
  }
  return true;
}

// The number of characters (Unicode code points) of valid UTF-8 text: Mac
// counts String.count (AgentSpaceRouter+Reader.swift:178), whose characters
// are grapheme clusters; a code point count differs only for combined
// characters (an accent written as a second code point, most emoji).
int CharacterCount(const std::string& text) {
  int count = 0;
  for (const char c : text) {
    // Every byte but a continuation byte (10xxxxxx) starts a code point.
    if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) {
      ++count;
    }
  }
  return count;
}

}  // namespace

std::optional<ReaderChunk> ReadReaderChunk(std::string_view payload) {
  std::optional<base::DictValue> dict = ReadObject(payload);
  if (!dict) {
    return std::nullopt;
  }
  const std::string* id = dict->FindString("id");
  const std::string* type = dict->FindString("type");
  const std::string* data = dict->FindString("data");
  const std::optional<int64_t> seq = WholeNumber(dict->Find("seq"));
  const std::optional<int64_t> total = WholeNumber(dict->Find("total"));
  if (!id || !type || !data || !seq || !total) {
    return std::nullopt;
  }
  ReaderChunk chunk;
  chunk.id = *id;
  chunk.seq = *seq;
  chunk.total = *total;
  chunk.type = *type;
  chunk.data = *data;
  std::string bytes;
  if (base::Base64Decode(*data, &bytes)) {
    chunk.bytes = std::move(bytes);
  }
  return chunk;
}

std::optional<ReaderResult> ReadReaderResult(std::string_view payload) {
  std::optional<base::DictValue> dict = ReadObject(payload);
  if (!dict) {
    return std::nullopt;
  }
  const std::string* request_id = dict->FindString("requestId");
  const std::optional<bool> ok = dict->FindBool("ok");
  if (!request_id || !ok) {
    return std::nullopt;
  }
  // The rest of Mac's ExtractResult (:216-223): a field of another type
  // fails the whole decoding.
  const base::Value* article = dict->Find("article");
  if ((article && !article->is_none() && !IsWireArticle(*article)) ||
      !OptionalString(*dict, "ruleHost") || !OptionalString(*dict, "error") ||
      !OptionalNumber(*dict, "bestCoverage")) {
    return std::nullopt;
  }
  ReaderResult result;
  result.request_id = *request_id;
  result.ok = *ok;
  base::DictValue extra;
  for (auto [key, value] : *dict) {
    if (key == "requestId" || key == "ok") {
      continue;
    }
    if (key == "article") {
      if (value.is_dict()) {
        result.article_json = Write(value.Clone());
      }
      continue;
    }
    if (key == "ruleHost" || key == "error") {
      if (value.is_string()) {
        (key == "error" ? result.error : result.rule_host) = value.GetString();
      }
      continue;
    }
    extra.Set(key, value.Clone());
  }
  result.extra_json = Write(base::Value(std::move(extra)));
  return result;
}

std::string ReaderExtractPayload(int64_t window_id,
                                 int64_t tab_id,
                                 const std::string& request_id,
                                 bool settle) {
  // The members Mac sends (ReaderExtensionBridge.swift:270-276); the
  // extension reads them by name, so their order is free. The id is one of
  // the client's own ("phi-extract-<n>").
  base::DictValue payload;
  if (window_id > 0) {
    payload.Set("windowId", JsonNumber(window_id));
  }
  payload.Set("tabId", JsonNumber(tab_id));
  payload.Set("requestId", request_id);
  payload.Set("settle", settle);
  payload.Set("includeMarkdown", false);
  return WriteJson(payload);
}

std::optional<ReaderStateReport> ReadReaderState(std::string_view payload) {
  const std::optional<base::DictValue> dict = ReadObject(payload);
  if (!dict) {
    return std::nullopt;
  }
  const std::optional<int64_t> tab_id = WholeNumber(dict->Find("tabId"));
  const std::optional<bool> active = dict->FindBool("active");
  if (!tab_id || !active || !OptionalString(*dict, "error")) {
    return std::nullopt;
  }
  ReaderStateReport report;
  report.tab_id = *tab_id;
  report.active = *active;
  if (const std::string* error = dict->FindString("error")) {
    report.error = *error;
  }
  return report;
}

std::optional<ReaderOfferableReport> ReadReaderOfferable(
    std::string_view payload) {
  const std::optional<base::DictValue> dict = ReadObject(payload);
  if (!dict) {
    return std::nullopt;
  }
  const std::optional<int64_t> tab_id = WholeNumber(dict->Find("tabId"));
  const std::optional<bool> offerable = dict->FindBool("offerable");
  if (!tab_id || !offerable || !OptionalString(*dict, "url")) {
    return std::nullopt;
  }
  ReaderOfferableReport report;
  report.tab_id = *tab_id;
  report.offerable = *offerable;
  if (const std::string* url = dict->FindString("url")) {
    report.url = *url;
  }
  return report;
}

AgentReaderPayload ReadAgentReaderPayload(std::string_view payload_json) {
  AgentReaderPayload payload;
  const std::optional<base::DictValue> dict = ReadObject(payload_json);
  const std::string* task_id = dict ? dict->FindString("taskId") : nullptr;
  if (!task_id) {
    return payload;
  }
  payload.valid = true;
  payload.task_id = *task_id;
  if (const std::string* target_id = dict->FindString("targetId")) {
    payload.target_id = *target_id;
  }
  payload.include_html = dict->FindBool("includeHTML").value_or(true);
  payload.inline_images = dict->FindBool("inlineImages").value_or(true);
  return payload;
}

namespace {

// `article_json` when it decodes as Mac's WireArticle, else nullopt.
std::optional<base::DictValue> ReadWireArticle(std::string_view article_json) {
  std::optional<base::Value> value =
      base::JSONReader::Read(article_json, base::JSON_PARSE_RFC);
  if (!value || !IsWireArticle(*value)) {
    return std::nullopt;
  }
  return std::move(*value).TakeDict();
}

// The fields both answers start with (AgentSpaceRouter+Reader.swift:170-174,
// :113-116): title, sourceURL, rung and isComplete (true: the extension's
// article is one page, ReaderExtractionService.swift:31).
base::DictValue CommonAnswerFields(const base::DictValue& article) {
  base::DictValue out;
  out.Set("title", *article.FindString("title"));
  out.Set("sourceURL", *article.FindString("sourceUrl"));
  out.Set("rung", *article.FindString("rung"));
  out.Set("isComplete", true);
  return out;
}

}  // namespace

std::optional<std::string> ReaderArticleAnswerJson(
    std::string_view article_json,
    const std::string& rule_host,
    bool include_html) {
  const std::optional<base::DictValue> article = ReadWireArticle(article_json);
  if (!article) {
    return std::nullopt;
  }
  const std::string& html = *article->FindString("contentHtml");
  base::DictValue out = CommonAnswerFields(*article);
  out.Set("coverage", *article->FindDouble("coverage"));
  out.Set("htmlLength", CharacterCount(html));
  out.Set("codeBlockCount",
          static_cast<int>(article->FindList("codeBlocks")->size()));
  for (const char* key : {"byline", "siteName", "lang"}) {
    if (const std::string* field = article->FindString(key)) {
      out.Set(key, *field);
    }
  }
  if (!rule_host.empty()) {
    out.Set("rule", rule_host);
  }
  if (include_html) {
    out.Set("contentHTML", html);
  }
  return Write(base::Value(std::move(out)));
}

std::optional<ReaderDocumentParts> ReadReaderDocumentParts(
    std::string_view article_json) {
  const std::optional<base::DictValue> article = ReadWireArticle(article_json);
  if (!article) {
    return std::nullopt;
  }
  ReaderDocumentArticle parts;
  parts.title = *article->FindString("title");
  parts.content_html = *article->FindString("contentHtml");
  const auto optional = [&article](const char* key) {
    const std::string* field = article->FindString(key);
    return field ? std::optional<std::string>(*field) : std::nullopt;
  };
  parts.byline = optional("byline");
  parts.site_name = optional("siteName");
  parts.lang = optional("lang");
  ReaderDocumentParts out;
  out.title = parts.title;
  out.source_url = *article->FindString("sourceUrl");
  out.rung = *article->FindString("rung");
  out.document = ReaderArticleDocument(parts);
  return out;
}

std::string ReaderDocumentFieldsJson(const ReaderDocumentParts& parts) {
  // Mac's fields (AgentSpaceRouter+Reader.swift:111-120); isComplete is
  // true: the extension's article is one page, the Distiller's all of it.
  base::DictValue out;
  out.Set("title", parts.title);
  out.Set("sourceURL", parts.source_url);
  out.Set("rung", parts.rung);
  out.Set("isComplete", true);
  out.Set("suggestedFileName", ReaderSuggestedFileName(parts.title));
  out.Set("document", parts.document);
  return Write(base::Value(std::move(out)));
}

std::optional<std::string> ReaderDocumentAnswerJson(
    std::string_view article_json) {
  const std::optional<ReaderDocumentParts> parts =
      ReadReaderDocumentParts(article_json);
  if (!parts) {
    return std::nullopt;
  }
  return ReaderDocumentFieldsJson(*parts);
}

DistilledArticle ReadDistilledArticle(std::string_view json) {
  DistilledArticle article;
  const std::optional<base::DictValue> dict = ReadObject(json);
  article.ok = dict && dict->FindBool("ok").value_or(false);
  if (!article.ok) {
    const std::string* error = dict ? dict->FindString("error") : nullptr;
    article.error = error ? *error : "no_article_detected";
    return article;
  }
  const auto text = [&dict](const char* key) {
    const std::string* field = dict->FindString(key);
    return field ? *field : std::string();
  };
  article.title = text("title");
  article.source_url = text("sourceURL");
  article.content_html = text("contentHTML");
  article.page_count = dict->FindInt("pageCount").value_or(1);
  return article;
}

namespace {

// The fields both Distiller answers start with: the extension's (above)
// with the Distiller's rung (Windows phi_surface_coordinator.cc:195).
base::DictValue DistilledCommonFields(const DistilledArticle& article) {
  base::DictValue out;
  out.Set("title", article.title);
  out.Set("sourceURL", article.source_url);
  out.Set("rung", "distiller");
  out.Set("isComplete", true);
  return out;
}

}  // namespace

std::string DistilledArticleAnswerJson(const DistilledArticle& article,
                                       bool include_html) {
  base::DictValue out = DistilledCommonFields(article);
  out.Set("htmlLength", CharacterCount(article.content_html));
  out.Set("pageCount", article.page_count);
  if (include_html) {
    out.Set("contentHTML", article.content_html);
  }
  return Write(base::Value(std::move(out)));
}

ReaderDocumentParts DistilledDocumentParts(const DistilledArticle& article) {
  ReaderDocumentArticle parts;
  parts.title = article.title;
  parts.content_html = article.content_html;
  ReaderDocumentParts out;
  out.title = article.title;
  out.source_url = article.source_url;
  out.rung = "distiller";
  out.document = ReaderArticleDocument(parts);
  return out;
}

std::string DistilledDocumentAnswerJson(const DistilledArticle& article) {
  return ReaderDocumentFieldsJson(DistilledDocumentParts(article));
}

std::string ReaderBestCoverageJson(std::string_view extra_json) {
  const std::optional<base::DictValue> extra = ReadObject(extra_json);
  base::DictValue out;
  out.Set("bestCoverage",
          extra ? extra->FindDouble("bestCoverage").value_or(0.0) : 0.0);
  return Write(base::Value(std::move(out)));
}

std::optional<ReaderWireStyle> ReadReaderStyle(std::string_view payload) {
  const std::optional<base::DictValue> dict = ReadObject(payload);
  if (!dict) {
    return std::nullopt;
  }
  const std::optional<int64_t> size = WholeNumber(dict->Find("fontSize"));
  const std::string* width = dict->FindString("width");
  const std::string* theme = dict->FindString("theme");
  const std::string* typeface = dict->FindString("typeface");
  const std::string* line_height = dict->FindString("lineHeight");
  const std::string* letter_spacing = dict->FindString("letterSpacing");
  const std::optional<bool> shows_images = dict->FindBool("showsImages");
  const std::optional<bool> highlights_links =
      dict->FindBool("highlightsLinks");
  if (!size || !width || !theme || !typeface || !line_height ||
      !letter_spacing || !shows_images || !highlights_links) {
    return std::nullopt;
  }
  ReaderWireStyle style;
  // Mac's Int is 64 bits; a size beyond int's range is stored at its end,
  // which reads back the same once clamped to the reader's range.
  style.font_size = static_cast<int>(std::clamp<int64_t>(
      *size, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
  style.width = *width;
  style.theme = *theme;
  style.typeface = *typeface;
  style.line_height = *line_height;
  style.letter_spacing = *letter_spacing;
  style.shows_images = *shows_images;
  style.highlights_links = *highlights_links;
  return style;
}

std::string ReaderStyleJson(const ReaderWireStyle& style) {
  base::DictValue dict;
  dict.Set("fontSize", style.font_size);
  dict.Set("width", style.width);
  dict.Set("theme", style.theme);
  dict.Set("typeface", style.typeface);
  dict.Set("lineHeight", style.line_height);
  dict.Set("letterSpacing", style.letter_spacing);
  dict.Set("showsImages", style.shows_images);
  dict.Set("highlightsLinks", style.highlights_links);
  return Write(base::Value(std::move(dict)));
}

}  // namespace phi_client
