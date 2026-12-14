// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_READER_CHANNEL_H_
#define CLIENT_READER_CHANNEL_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace phi_client {

class GlobalPreferences;

// The Phi Reader extension (Mirage, which carries Reader View; Mac
// ReaderExtensionBridge.extensionId, ReaderExtensionBridge.swift:25). The
// framework names the same id kPhiWebstoreCustomizerExtensionId
// (phi_extension_constants.h:31-32).
inline constexpr char kReaderExtensionId[] = "ickhcgejficcoofnjnnobadfdnfbilnm";

// How long a reader.extract request waits for the extension's answer, a
// Linux difference (Mac waits 45 s, ReaderExtensionBridge.swift:259).
inline constexpr int kReaderExtractLimitMs = 15000;

// What the channel needs of the framework and the process (ClientDelegate;
// a test's fake). UI thread.
class ReaderChannelPort {
 public:
  virtual ~ReaderChannelPort() = default;
  // PhiFramework::RespondToExtensionMessage / FailExtensionMessage
  // (phi_framework_api.h:1602-1610).
  virtual void Respond(const std::string& request_id,
                       const std::string& response_json) = 0;
  virtual void Fail(const std::string& request_id,
                    const std::string& error) = 0;
  // PhiFramework::BroadcastToExtensions (:1612-1619): false when nobody
  // could receive it.
  virtual bool Broadcast(const std::string& type,
                         const std::string& payload_json) = 0;
  // Runs `task` on the UI thread after at least `delay_ms`; it cannot be
  // taken back and may never run when the process ends. False when there is
  // nothing to post it to (the task is dropped).
  virtual bool PostDelayed(int delay_ms, std::function<void()> task) = 0;
  // A monotonic clock in milliseconds (the age of a half-assembled message).
  virtual int64_t NowMs() = 0;
  // A line for the client's log.
  virtual void Log(const std::string& line) = 0;
};

// What a reader.extract request came to.
struct ReaderExtraction {
  enum class Outcome {
    // The extension answered with an article.
    kArticle,
    // The extension answered with an error, or the tab had no id.
    kError,
    // No answer within kReaderExtractLimitMs, or the broadcast was refused
    // (only silence means "cannot answer").
    kSilent,
  };
  Outcome outcome = Outcome::kSilent;
  // kArticle: the extension's `article` object as JSON text (its fields:
  // sourceUrl, title, byline, siteName, lang, contentHtml, rung, coverage,
  // codeBlocks, ...), and its `ruleHost` ("" when it named none).
  std::string article_json;
  std::string rule_host;
  // kError: the extension's word (no_article_detected, below_coverage_floor,
  // no_target, ...; extraction_failed when it gave none, Mac
  // ReaderExtensionBridge.swift:288-303), or unknown_target for a tab that
  // has no id (Mac AgentSpaceRouter+Reader.swift:197-203).
  std::string error;
  // kError: the answer's other fields as a JSON object's text ("{}" when
  // there are none), e.g. {"bestCoverage":0.08}.
  std::string extra_json = "{}";
};

// The client's half of the extension message channel
// (PhiFrameworkDelegate::OnExtensionMessage, phi_framework_api.h:620-630):
// every request is answered exactly once, at once, in the call that brought
// it, from OnFrameworkReady on (before it
// there is no framework to answer through). And the way the client's own code
// asks the Reader extension for a tab's article (RequestArticle).
//
// The answers (Mac ExtensionMessageRouter.swift:189-210,
// Windows phi_reader.cc:206-222, phi_folio.cc:631-656,
// phi_coordinator.cc:2717-2737):
// - reader.extractResult, reader.offerable, reader.state, reader.setStyle:
//   {} (from another sender too; such a message is dropped). A
//   reader.extractResult from Mirage goes to its request, a reader.state
//   from Mirage to the state listener (Reader View).
// - reader.getStyle: from Mirage the reader's style (Mac
//   ReaderExtensionBridge.swift:149-153), from another sender {}. A
//   reader.setStyle from Mirage is stored and broadcast as
//   reader.styleChanged (:156-185).
// - saveForLater.*: as Mac and Windows answer while the feature is off,
//   from any sender.
// - bridge.chunk: Mac's reassembly (ExtensionMessageRouter.swift:607-649).
// - Everything else, and a non-reader type from another sender: failed.
// The first message of each type after a start writes one log line, its
// type and verdict only: the log goes out with a feedback report, and some
// types come with every page.
class ReaderChannel {
 public:
  using Done = std::function<void(const ReaderExtraction&)>;

  // `port` outlives the channel.
  explicit ReaderChannel(ReaderChannelPort& port);
  // Drops every request without calling its `done`.
  ~ReaderChannel();
  ReaderChannel(const ReaderChannel&) = delete;
  ReaderChannel& operator=(const ReaderChannel&) = delete;

  // One message an extension sent (OnExtensionMessage's arguments, null
  // read as "").
  void OnMessage(const char* request_id,
                 const char* sender_id,
                 const char* type,
                 const char* payload_json);

  // Asks the Reader extension for the article of `tab_id` (a session tab
  // id, -1 or less for none), whose Browser is `window_id` (0 or less: not
  // named, the active window's profile gets it). Broadcasts reader.extract
  // as Mac does (ReaderExtensionBridge.swift:255-287) and calls `done`
  // exactly once: with the extension's answer, or kSilent when it has not
  // answered within kReaderExtractLimitMs. `settle` asks the extension to
  // walk the page for lazy content first (Mac: callers no user watches,
  // the agent's; ReaderExtensionBridge.swift:250-253). A tab without an
  // id, a refused broadcast and a limit that cannot be posted call `done`
  // before this returns. Returns the request's id ("" when `done` already
  // ran).
  std::string RequestArticle(int64_t tab_id,
                             int64_t window_id,
                             bool settle,
                             Done done);
  // The caller is going away: `done` of request `id` will never be called.
  void Abandon(const std::string& id);

  // Reader View: gets the payload of every reader.state
  // Mirage sends, after the extension has its answer. Null: none.
  void SetStateListener(std::function<void(const std::string&)> listener) {
    state_listener_ = std::move(listener);
  }
  // Reader View's button: likewise every reader.offerable
  // Mirage sends. Null: none.
  void SetOfferableListener(std::function<void(const std::string&)> listener) {
    offerable_listener_ = std::move(listener);
  }

  // Reader View: where the reader's style is kept; it
  // answers null while there is none (no account open yet).
  void SetStylePreferences(std::function<GlobalPreferences*()> preferences) {
    style_preferences_ = std::move(preferences);
  }

 private:
  struct Chunks {
    std::string type;
    std::vector<std::string> parts;
    std::vector<bool> have;
    int64_t touched_ms = 0;
  };
  enum class Verdict { kAnswer, kFail };
  struct Answer {
    Verdict verdict = Verdict::kAnswer;
    std::string text;
  };

  Answer Handle(const std::string& sender,
                const std::string& type,
                const std::string& payload);
  Answer HandleChunk(const std::string& sender, const std::string& payload);
  void TakeResult(const std::string& payload);
  // A reader.setStyle from Mirage: stored and broadcast.
  void TakeStyle(const std::string& payload);
  // Where the style is kept now; null while there is none.
  GlobalPreferences* StylePreferences() const;
  void Complete(const std::string& id, const ReaderExtraction& result);
  void LogFirst(const std::string& type, Verdict verdict);

  ReaderChannelPort& port_;
  std::map<std::string, Done> waiting_;
  // Mac's reassemblies; as on Mac, not bounded in number (each is, and the
  // 60-second rule ends an idle one).
  std::map<std::string, Chunks> chunks_;
  // A reader.extractResult that Handle accepted: OnMessage hands it to its
  // request after the extension has its answer (the request's caller may
  // end the channel).
  std::optional<std::string> result_to_take_;
  // Likewise a reader.state from Mirage, for the listener.
  std::optional<std::string> state_to_hand_;
  std::function<void(const std::string&)> state_listener_;
  // Likewise a reader.offerable from Mirage.
  std::optional<std::string> offerable_to_hand_;
  std::function<void(const std::string&)> offerable_listener_;
  std::function<GlobalPreferences*()> style_preferences_;
  // The types logged so far (only the first message of each is).
  std::set<std::string> logged_;
  uint64_t next_id_ = 0;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_READER_CHANNEL_H_
