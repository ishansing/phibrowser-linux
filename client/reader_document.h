// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_READER_DOCUMENT_H_
#define CLIENT_READER_DOCUMENT_H_

#include <optional>
#include <string>

namespace phi_client {

// What the article document is made of: the extension's article fields
// (Mac ReaderArticle, ReaderExtractionService.swift:9-39).
struct ReaderDocumentArticle {
  std::string title;
  std::optional<std::string> byline;
  std::optional<std::string> site_name;
  std::optional<std::string> lang;
  // The extension's sanitised markup, written as it is.
  std::string content_html;
};

// The article as one standalone HTML document: Mac's
// ReaderDocumentBuilder.makeDocument (ReaderDocumentBuilder.swift:30-64)
// with the reader's default style (ReaderStyle.standard,
// ReaderStyle.swift:34-42; Linux keeps no reading style) and the light
// appearance (the agent path's, AgentSpaceRouter+Reader.swift:106-110).
// The images keep their origin URLs: Mac's inlineImages false
// (ReaderExportService.swift:76); inlining is reader_image_inliner.h's.
std::string ReaderArticleDocument(const ReaderDocumentArticle& article);

// The file name for an article: Mac's suggestedFileName(title:,
// extension: "html") (ReaderExportService.swift:82-112).
std::string ReaderSuggestedFileName(const std::string& title);

}  // namespace phi_client

#endif  // CLIENT_READER_DOCUMENT_H_
