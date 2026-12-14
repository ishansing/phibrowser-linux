// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/reader_channel.h"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "client/access_controller.h"
#include "client/reader_json.h"

namespace phi_client {

namespace {

constexpr char kEmpty[] = "{}";
// Mac's answers to a piece (ExtensionMessageRouter.swift:607-649).
constexpr char kInvalid[] = R"({"error":"invalid"})";
constexpr char kPieceTaken[] = R"({"ok":true})";
// Mac's bounds on a reassembly (:599-603): 64 pieces, each piece's base64
// text at most 1 MiB.
constexpr int64_t kMaxChunks = 64;
constexpr size_t kMaxChunkBytes = size_t{1024} * 1024;
constexpr int64_t kChunkIdleMs = 60000;
// The log's bounds on the sender's text.
constexpr size_t kLoggedTypesMax = 32;
constexpr size_t kLoggedTypeLength = 64;

bool IsReaderType(const std::string& type) {
  return type == "reader.extractResult" || type == "reader.offerable" ||
         type == "reader.state" || type == "reader.setStyle" ||
         type == "reader.getStyle";
}

// The reader's style: Mac PhiPreferences.Reader's keys
// (PhiPreferences.swift:775, :795-801), defaults (ReaderStyle.swift:33-42)
// and raw values (ReaderStyle.swift:63-64, :84-85, :99-100, :125-126,
// :141-142). The size is kept as sent; 0 (nothing, or no number) reads as
// the default and anything else clamped to [15, 39] (PhiPreferences.swift:
// 780-791; ReaderDocumentBuilder.swift:25-28).
constexpr IntSettingKey kReaderFontSize{"PhiReaderFontSize", 0, INT_MIN,
                                        INT_MAX};
constexpr int kReaderFontSizeDefault = 19;
constexpr int kReaderFontSizeMin = 15;
constexpr int kReaderFontSizeMax = 39;
constexpr BoolSettingKey kReaderShowsImages{"PhiReaderShowsImages", true};
constexpr BoolSettingKey kReaderHighlightsLinks{"PhiReaderHighlightsLinks",
                                                true};
constexpr std::string_view kWidths[] = {"narrow", "normal", "wide", "full"};
constexpr std::string_view kThemes[] = {"matchBrowser", "light",   "sepia",
                                        "yellow",       "blue",    "dark",
                                        "dim",          "contrast"};
constexpr std::string_view kTypefaces[] = {"serif", "sans", "book", "rounded",
                                           "mono"};
constexpr std::string_view kLineHeights[] = {"tight", "normal", "relaxed",
                                             "loose"};
constexpr std::string_view kLetterSpacings[] = {"normal", "wide", "wider"};

// One of the style's text axes: its key, its default and the values Mac
// knows; a stored value it does not know reads as the default
// (PhiPreferences.swift:863-867), a sent one is not stored
// (ReaderExtensionBridge.swift:164-178).
struct StyleAxis {
  StringSettingKey key;
  std::string_view fallback;
  std::span<const std::string_view> known;
  std::string ReaderWireStyle::* field;
};
constexpr StyleAxis kStyleAxes[] = {
    {{"PhiReaderWidth"}, "normal", kWidths, &ReaderWireStyle::width},
    {{"PhiReaderTheme"}, "matchBrowser", kThemes, &ReaderWireStyle::theme},
    {{"PhiReaderTypeface"}, "serif", kTypefaces, &ReaderWireStyle::typeface},
    {{"PhiReaderLineHeight"},
     "normal",
     kLineHeights,
     &ReaderWireStyle::line_height},
    {{"PhiReaderLetterSpacing"},
     "normal",
     kLetterSpacings,
     &ReaderWireStyle::letter_spacing},
};

bool Knows(const StyleAxis& axis, const std::string& value) {
  return std::find(axis.known.begin(), axis.known.end(), value) !=
         axis.known.end();
}

// Mac ReaderStyle.current (ReaderStyle.swift:44-54); the defaults when
// there are no preferences.
ReaderWireStyle CurrentStyle(const GlobalPreferences* preferences) {
  ReaderWireStyle style;
  const int size = preferences ? preferences->IntSetting(kReaderFontSize) : 0;
  style.font_size =
      size == 0 ? kReaderFontSizeDefault
                : std::clamp(size, kReaderFontSizeMin, kReaderFontSizeMax);
  for (const StyleAxis& axis : kStyleAxes) {
    const std::string stored =
        preferences ? preferences->StringSetting(axis.key) : std::string();
    style.*axis.field =
        Knows(axis, stored) ? stored : std::string(axis.fallback);
  }
  style.shows_images = preferences ? preferences->Setting(kReaderShowsImages)
                                   : kReaderShowsImages.fallback;
  style.highlights_links = preferences
                               ? preferences->Setting(kReaderHighlightsLinks)
                               : kReaderHighlightsLinks.fallback;
  return style;
}

// Mac handleSetStyle's writes (ReaderExtensionBridge.swift:162-180).
void StoreStyle(GlobalPreferences& preferences, const ReaderWireStyle& style) {
  preferences.SetIntSetting(kReaderFontSize, style.font_size);
  for (const StyleAxis& axis : kStyleAxes) {
    const std::string& value = style.*axis.field;
    if (Knows(axis, value)) {
      preferences.SetStringSetting(axis.key, value);
    }
  }
  preferences.SetSetting(kReaderShowsImages, style.shows_images);
  preferences.SetSetting(kReaderHighlightsLinks, style.highlights_links);
}

// Folio's answers while it is off, and to another sender (Windows
// phi_folio.cc:637-656; Mac SaveForLaterService.swift:236-249 for getArmed,
// :1170-1174 for saveResult).
constexpr char kSaveForLater[] = "saveForLater.";

std::string SaveForLaterOff(const std::string& type) {
  const std::string verb = type.substr(sizeof(kSaveForLater) - 1);
  if (verb == "getArmed") {
    return R"({"armed":false,"enabled":false})";
  }
  if (verb == "saveResult") {
    return R"({"accepted":false})";
  }
  if (verb == "videoArticles") {
    return R"({"available":false})";
  }
  return R"({"error":"unavailable"})";
}

// Whether `bytes` is well-formed UTF-8 (RFC 3629: no overlong forms, no
// surrogates, nothing above U+10FFFF), what Mac's String(data:encoding:
// .utf8) accepts (ExtensionMessageRouter.swift:636-638).
bool IsUtf8(const std::string& bytes) {
  size_t i = 0;
  while (i < bytes.size()) {
    const auto c = static_cast<unsigned char>(bytes[i]);
    size_t more = 0;
    uint32_t code = 0;
    uint32_t least = 0;
    if (c < 0x80) {
      ++i;
      continue;
    }
    if ((c & 0xE0) == 0xC0) {
      more = 1;
      code = c & 0x1F;
      least = 0x80;
    } else if ((c & 0xF0) == 0xE0) {
      more = 2;
      code = c & 0x0F;
      least = 0x800;
    } else if ((c & 0xF8) == 0xF0) {
      more = 3;
      code = c & 0x07;
      least = 0x10000;
    } else {
      return false;
    }
    if (more > bytes.size() - 1 - i) {  // Cut short.
      return false;
    }
    for (size_t k = 1; k <= more; ++k) {
      const auto next = static_cast<unsigned char>(bytes[i + k]);
      if ((next & 0xC0) != 0x80) {
        return false;
      }
      code = (code << 6) | (next & 0x3F);
    }
    if (code < least || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
      return false;
    }
    i += more + 1;
  }
  return true;
}

}  // namespace

ReaderChannel::ReaderChannel(ReaderChannelPort& port) : port_(port) {}

ReaderChannel::~ReaderChannel() {
  *alive_ = false;
}

void ReaderChannel::OnMessage(const char* request_id,
                              const char* sender_id,
                              const char* type,
                              const char* payload_json) {
  const std::string id = request_id ? request_id : "";
  const std::string kind = type ? type : "";
  const Answer answer = Handle(sender_id ? sender_id : "", kind,
                               payload_json ? payload_json : "");
  if (answer.verdict == Verdict::kAnswer) {
    port_.Respond(id, answer.text);
  } else {
    port_.Fail(id, answer.text);
  }
  LogFirst(kind, answer.verdict);
  // Last: the request's `done` and the listener may end the channel.
  if (state_to_hand_) {
    const std::string state = std::move(*state_to_hand_);
    state_to_hand_.reset();
    if (state_listener_) {
      state_listener_(state);
    }
    return;
  }
  if (offerable_to_hand_) {
    const std::string offerable = std::move(*offerable_to_hand_);
    offerable_to_hand_.reset();
    if (offerable_listener_) {
      offerable_listener_(offerable);
    }
    return;
  }
  if (result_to_take_) {
    const std::string result = std::move(*result_to_take_);
    result_to_take_.reset();
    TakeResult(result);
  }
}

void ReaderChannel::LogFirst(const std::string& type, Verdict verdict) {
  if (logged_.size() >= kLoggedTypesMax) {
    return;
  }
  std::string tame;
  for (const char c : type.substr(0, kLoggedTypeLength)) {
    tame += (c >= 0x20 && c < 0x7F) ? c : '?';
  }
  if (!logged_.insert(tame).second) {
    return;
  }
  port_.Log("Extension message " + tame + ": " +
            (verdict == Verdict::kAnswer ? "answered" : "failed"));
}

ReaderChannel::Answer ReaderChannel::Handle(const std::string& sender,
                                            const std::string& type,
                                            const std::string& payload) {
  // Every extension shares this one channel (phi_framework_api.h:627-629):
  // a reader message from anyone but Mirage is answered and dropped (Mac
  // ReaderExtensionBridge.swift:94, :117, :146, :152, :320; Windows
  // phi_reader.cc:214-221); Save for Later gets its refusals whoever asks
  // (Mac SaveForLaterService.swift:236-240, :1170-1174; Windows
  // phi_folio.cc:637-655).
  if (type == "bridge.chunk") {
    return HandleChunk(sender, payload);
  }
  if (sender == kReaderExtensionId && type == "reader.extractResult") {
    result_to_take_ = payload;
  }
  if (sender == kReaderExtensionId && type == "reader.state") {
    state_to_hand_ = payload;
  }
  if (sender == kReaderExtensionId && type == "reader.offerable") {
    offerable_to_hand_ = payload;
  }
  if (sender == kReaderExtensionId && type == "reader.getStyle") {
    return {Verdict::kAnswer,
            ReaderStyleJson(CurrentStyle(StylePreferences()))};
  }
  if (sender == kReaderExtensionId && type == "reader.setStyle") {
    TakeStyle(payload);
  }
  if (IsReaderType(type)) {
    return {Verdict::kAnswer, kEmpty};
  }
  if (type.rfind(kSaveForLater, 0) == 0) {
    return {Verdict::kAnswer, SaveForLaterOff(type)};
  }
  return {Verdict::kFail, "Unhandled message type"};
}

GlobalPreferences* ReaderChannel::StylePreferences() const {
  return style_preferences_ ? style_preferences_() : nullptr;
}

void ReaderChannel::TakeStyle(const std::string& payload) {
  GlobalPreferences* preferences = StylePreferences();
  const std::optional<ReaderWireStyle> style = ReadReaderStyle(payload);
  if (!preferences || !style) {
    return;
  }
  StoreStyle(*preferences, *style);
  // Mac broadcasts what reads back, so every reader page agrees
  // (ReaderExtensionBridge.swift:181-184).
  port_.Broadcast("reader.styleChanged",
                  ReaderStyleJson(CurrentStyle(preferences)));
}

ReaderChannel::Answer ReaderChannel::HandleChunk(const std::string& sender,
                                                 const std::string& payload) {
  // Mac :607-614: the checks come first.
  const std::optional<ReaderChunk> chunk = ReadReaderChunk(payload);
  if (!chunk || chunk->total < 1 || chunk->total > kMaxChunks ||
      chunk->seq < 0 || chunk->seq >= chunk->total ||
      chunk->data.size() > kMaxChunkBytes || !chunk->bytes) {
    return {Verdict::kAnswer, kInvalid};
  }
  // Mac :615-619: no timer; each valid piece drops the assemblies
  // that have been idle for 60 s.
  const int64_t now = port_.NowMs();
  for (auto it = chunks_.begin(); it != chunks_.end();) {
    it = now - it->second.touched_ms >= kChunkIdleMs ? chunks_.erase(it)
                                                     : std::next(it);
  }
  Chunks& pending = chunks_[chunk->id];
  const auto total = static_cast<size_t>(chunk->total);
  if (pending.parts.empty()) {
    pending.type = chunk->type;
    pending.parts.resize(total);
    pending.have.resize(total);
  } else if (pending.type != chunk->type || pending.parts.size() != total) {
    chunks_.erase(chunk->id);
    return {Verdict::kAnswer, kInvalid};
  }
  const auto seq = static_cast<size_t>(chunk->seq);
  pending.parts[seq] = *chunk->bytes;
  pending.have[seq] = true;
  pending.touched_ms = now;
  for (const bool have : pending.have) {
    if (!have) {
      return {Verdict::kAnswer, kPieceTaken};
    }
  }
  std::string whole;
  for (const std::string& part : pending.parts) {
    whole += part;
  }
  const std::string type = pending.type;
  chunks_.erase(chunk->id);
  if (!IsUtf8(whole)) {
    return {Verdict::kAnswer, kInvalid};
  }
  return Handle(sender, type, whole);
}

std::string ReaderChannel::RequestArticle(int64_t tab_id,
                                          int64_t window_id,
                                          bool settle,
                                          Done done) {
  if (tab_id < 0) {
    ReaderExtraction none;
    none.outcome = ReaderExtraction::Outcome::kError;
    none.error = "unknown_target";
    done(none);
    return std::string();
  }
  std::string id = "phi-extract-" + base::NumberToString(++next_id_);
  if (!port_.Broadcast("reader.extract",
                       ReaderExtractPayload(window_id, tab_id, id, settle))) {
    done(ReaderExtraction{});  // kSilent: nobody received it.
    return std::string();
  }
  // Mac :277-287: the wait is never cancelled; when it ends it looks the
  // request up by its id and does nothing if the answer came first.
  std::shared_ptr<bool> alive = alive_;
  if (!port_.PostDelayed(kReaderExtractLimitMs, [this, alive, id] {
        if (*alive) {
          Complete(id, ReaderExtraction{});  // kSilent.
        }
      })) {
    done(ReaderExtraction{});  // No limit could be set: silent now.
    return std::string();
  }
  waiting_[id] = std::move(done);
  return id;
}

void ReaderChannel::Abandon(const std::string& id) {
  waiting_.erase(id);
}

void ReaderChannel::TakeResult(const std::string& payload) {
  // Mac handleExtractResult (ReaderExtensionBridge.swift:318-326): an
  // answer that does not decode, or names no waiting request, is dropped.
  const std::optional<ReaderResult> result = ReadReaderResult(payload);
  if (!result) {
    return;
  }
  ReaderExtraction extraction;
  if (result->ok && !result->article_json.empty()) {
    extraction.outcome = ReaderExtraction::Outcome::kArticle;
    extraction.article_json = result->article_json;
    extraction.rule_host = result->rule_host;
  } else {
    extraction.outcome = ReaderExtraction::Outcome::kError;
    extraction.error =
        result->error.empty() ? "extraction_failed" : result->error;
    extraction.extra_json = result->extra_json;
  }
  Complete(result->request_id, extraction);
}

void ReaderChannel::Complete(const std::string& id,
                             const ReaderExtraction& result) {
  auto it = waiting_.find(id);
  if (it == waiting_.end()) {
    return;
  }
  // Out of the table before the call: `done` may start or drop requests.
  Done done = std::move(it->second);
  waiting_.erase(it);
  done(result);
}

}  // namespace phi_client
