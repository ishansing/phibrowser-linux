// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_READER_JSON_H_
#define CLIENT_READER_JSON_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace phi_client {

// The JSON half of the Reader extension channel (client/reader_channel.h).
// Declared here, written in client/store/reader_json.cc, which is compiled
// with the core's JSON reader (the rest of the client has none).

// One bridge.chunk payload {id, seq, total, type, data} (Mac ChunkPayload,
// ExtensionMessageRouter.swift:583-592): every field present with its type.
// `data` is the base64 text as sent; `bytes` its decoding, nullopt when it
// is no valid base64. nullopt when the payload is not such an object.
struct ReaderChunk {
  std::string id;
  int64_t seq = 0;
  int64_t total = 0;
  std::string type;
  std::string data;
  std::optional<std::string> bytes;
};
std::optional<ReaderChunk> ReadReaderChunk(std::string_view payload);

// A reader.extractResult payload (Mac ExtractResult,
// ReaderExtensionBridge.swift:216-239): nullopt unless it decodes as Mac's
// does: a string requestId, a bool ok, an article that is absent, null or
// a WireArticle (sourceUrl, title, contentHtml, rung strings, a number
// coverage, a list of strings codeBlocks; byline, siteName, lang,
// contentMarkdown strings when there), ruleHost and error strings and
// bestCoverage a number when there. `article_json` is the article
// object's text ("" when there is none); `rule_host` and `error`
// "" when absent; `extra_json` every other field as an object's text.
struct ReaderResult {
  std::string request_id;
  bool ok = false;
  std::string article_json;
  std::string rule_host;
  std::string error;
  std::string extra_json = "{}";
};
std::optional<ReaderResult> ReadReaderResult(std::string_view payload);

// A reader.state payload as Mac decodes it (StatePayload,
// ReaderExtensionBridge.swift:35-41): a whole-number tabId and a bool
// active; error a string, or absent or null for none. nullopt otherwise.
struct ReaderStateReport {
  int64_t tab_id = 0;
  bool active = false;
  std::optional<std::string> error;
};
std::optional<ReaderStateReport> ReadReaderState(std::string_view payload);

// A reader.offerable payload as Mac decodes it (OfferablePayload,
// ReaderExtensionBridge.swift:27-33): a whole-number tabId and a bool
// offerable; url a string, or absent or null for none (""). nullopt
// otherwise.
struct ReaderOfferableReport {
  int64_t tab_id = 0;
  bool offerable = false;
  std::string url;
};
std::optional<ReaderOfferableReport> ReadReaderOfferable(
    std::string_view payload);

// The reader.extract payload, Mac's (ReaderExtensionBridge.swift:270-276):
// {"windowId":W,"tabId":T,"requestId":"..","settle":b,"includeMarkdown":
// false}, windowId only when `window_id` is above 0.
std::string ReaderExtractPayload(int64_t window_id,
                                 int64_t tab_id,
                                 const std::string& request_id,
                                 bool settle);

// The payload of agentSpace.readerArticle and agentSpace.readerDocument read
// as Mac reads it (AgentSpaceRouter+Reader.swift:31-37, :82-88): `valid`
// when it is an object with a string taskId; a targetId that is not a
// string is none (""), an includeHTML that is not a bool is true; so is an
// inlineImages that is not a bool (:88).
struct AgentReaderPayload {
  bool valid = false;
  std::string task_id;
  std::string target_id;
  bool include_html = true;
  bool inline_images = true;
};
AgentReaderPayload ReadAgentReaderPayload(std::string_view payload_json);

// agentSpace.readerArticle's answer fields for the extension's `article`
// object (Mac readerResponse, AgentSpaceRouter+Reader.swift:164-195):
// title, sourceURL, rung, coverage, isComplete (true: the extension reads
// the whole page), htmlLength (contentHtml's length in characters),
// codeBlockCount; byline, siteName, lang when the article has them, rule
// when `rule_host` is not ""; contentHTML when `include_html`. nullopt when
// `article_json` is no such object.
std::optional<std::string> ReaderArticleAnswerJson(
    std::string_view article_json,
    const std::string& rule_host,
    bool include_html);

// agentSpace.readerDocument's answer fields for the extension's `article`
// object (Mac handleReaderDocument, AgentSpaceRouter+Reader.swift:111-120):
// title, sourceURL, rung, isComplete (true), suggestedFileName and the
// document (client/reader_document.h). nullopt when `article_json` is no
// such object.
std::optional<std::string> ReaderDocumentAnswerJson(
    std::string_view article_json);

// The same answer in its parts, so that the document's images can be put in
// before it goes (Mac AgentSpaceRouter+Reader.swift:106-120):
// the answer's fields but the document, and the document.
struct ReaderDocumentParts {
  std::string title;
  std::string source_url;
  std::string rung;
  std::string document;
};
std::optional<ReaderDocumentParts> ReadReaderDocumentParts(
    std::string_view article_json);
// The answer's fields (the same as ReaderDocumentAnswerJson's).
std::string ReaderDocumentFieldsJson(const ReaderDocumentParts& parts);

// The framework's Distiller answer (OnReaderArticleExtracted,
// phi_framework_api.h:607-613) read as Windows reads it
// (phi_surface_coordinator.cc:176-219): not `ok` unless the text is an
// object whose "ok" is true; then `error` is its "error" string, or
// no_article_detected when it has none (also for text that is no object).
// When ok, the strings that are missing are "" and pageCount 1.
struct DistilledArticle {
  bool ok = false;
  std::string error;
  std::string title;
  std::string source_url;
  std::string content_html;
  int page_count = 1;
};
DistilledArticle ReadDistilledArticle(std::string_view json);

// agentSpace.readerArticle's answer fields for a Distiller article
// (Windows phi_surface_coordinator.cc:180-219 where Mac has
// no Distiller path): title, sourceURL, rung "distiller", isComplete (true),
// htmlLength (content_html's length in characters, as Mac counts),
// pageCount; contentHTML when `include_html`.
std::string DistilledArticleAnswerJson(const DistilledArticle& article,
                                       bool include_html);

// agentSpace.readerDocument's answer fields for a Distiller article: Mac's
// fields (AgentSpaceRouter+Reader.swift:111-120) with rung "distiller", and
// the document of client/reader_document.h made of the title and the markup.
std::string DistilledDocumentAnswerJson(const DistilledArticle& article);
// The same in its parts (ReaderDocumentParts).
ReaderDocumentParts DistilledDocumentParts(const DistilledArticle& article);

// below_coverage_floor's extra field (Mac AgentSpaceRouter+Reader.swift:
// 206-212): {"bestCoverage":x} from the extension answer's other fields
// `extra_json`, 0 when it has none (ReaderExtensionBridge.swift:292-294).
std::string ReaderBestCoverageJson(std::string_view extra_json);

// The reader's style as the extension's reader page and Mac speak it (Mac
// WireStyle, ReaderExtensionBridge.swift:46-55).
struct ReaderWireStyle {
  int font_size = 0;
  std::string width;
  std::string theme;
  std::string typeface;
  std::string line_height;
  std::string letter_spacing;
  bool shows_images = false;
  bool highlights_links = false;
};
// A reader.setStyle payload decoded as Mac's JSONDecoder decodes a WireStyle:
// an object with all eight fields, fontSize a whole number (kept within
// int's range), the five axes strings, the two flags bools; other fields
// are ignored. nullopt otherwise.
std::optional<ReaderWireStyle> ReadReaderStyle(std::string_view payload);
// `style` as a WireStyle object's text (Mac encodeCurrentStyle,
// ReaderExtensionBridge.swift:188-200).
std::string ReaderStyleJson(const ReaderWireStyle& style);

}  // namespace phi_client

#endif  // CLIENT_READER_JSON_H_
