// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_CONTENT_BLOCKING_H_
#define CLIENT_CONTENT_BLOCKING_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/content_blocking_state.h"

namespace phi_client {

using ContentBlockingCategory =
    phi_framework::PhiFramework::ContentBlockingCategory;

// The framework's content blocking calls (phi_framework_api.h, ABI 9) that
// the settings need, so that ContentBlocking can be tested without the
// framework. `profile_id` is the profile's directory name on disk. Every
// call returns a request id (> 0) answered once, later, through
// ContentBlocking::OnReply; 0 when nothing was started. UI thread.
class ContentBlockingBackend {
 public:
  virtual ~ContentBlockingBackend() = default;
  virtual int64_t RequestContentBlockingSettings(
      const std::string& profile_id) = 0;
  virtual int64_t SetContentBlockingCategory(const std::string& profile_id,
                                             ContentBlockingCategory category,
                                             bool enabled) = 0;
  virtual int64_t SetContentBlockingList(const std::string& profile_id,
                                         const std::string& list_id,
                                         bool checked) = 0;
  // Exactly one of `url` and `rules` is not empty.
  virtual int64_t AddContentBlockingCustomList(const std::string& profile_id,
                                               const std::string& name,
                                               const std::string& url,
                                               const std::string& rules) = 0;
  virtual int64_t RemoveContentBlockingCustomList(
      const std::string& profile_id,
      const std::string& list_id) = 0;
  // `list_ids_json` is a JSON array of list ids.
  virtual int64_t DownloadContentBlockingLists(
      const std::string& profile_id,
      const std::string& list_ids_json) = 0;
};

// Told when the state of a profile is another than before.
class ContentBlockingObserver {
 public:
  virtual void OnContentBlockingStateChanged(const std::string& profile_id) = 0;

 protected:
  virtual ~ContentBlockingObserver() = default;
};

// What the client knows of each profile's content blocking, and the only way
// its pages read or change it. The state is the framework's: this keeps the
// last one read and guesses ahead in one point only, see DownloadLists. It is
// read again after every answer to a change, accepted or not (Windows
// phi_content_blocking.cc:562-564), and whenever the framework says that it
// moved. Nothing is asked of the framework before someone asks for a
// profile's state or changes it.
//
// Neither an observer nor a completion may destroy this object; anything
// else they may do from the call. UI thread.
class ContentBlocking {
 public:
  // The answer to a request: `text` is the new list's id for an
  // AddCustomList that worked, "" for the others, and the error when not
  // `ok`. Runs once, never inside the call it was given to; not at all when
  // this object goes first, or the backend before it answered.
  using Done = std::function<void(bool ok, const std::string& text)>;
  // Runs a task later on the UI thread.
  using Post = std::function<void(std::function<void()> task)>;

  // The error of a request the framework did not start.
  static constexpr char kUnavailable[] = "unavailable";
  // The error of a read whose answer is no settings JSON.
  static constexpr char kUnreadable[] = "unreadable";

  explicit ContentBlocking(Post post);
  ContentBlocking(const ContentBlocking&) = delete;
  ContentBlocking& operator=(const ContentBlocking&) = delete;
  ~ContentBlocking();

  // Null (the start): every request fails. Not owned; outlives this object
  // or is reset first. With another backend, what the old one was asked is
  // forgotten; the states read stay.
  void SetBackend(ContentBlockingBackend* backend);

  // Not owned; removes itself before it goes.
  void AddObserver(ContentBlockingObserver* observer);
  void RemoveObserver(ContentBlockingObserver* observer);

  // The last state read of `profile_id`, null before the first; valid until
  // the next reply, DownloadLists or task of this object. The first ask starts
  // the read; observers hear of the state it brings, nobody of its failure, and
  // asking again does not repeat it. Who must know of a failure calls Refresh.
  const ContentBlockingState* State(const std::string& profile_id);
  // Reads the state again. `done` hears of a read that started after this
  // call. A failed read leaves the state as it was.
  void Refresh(const std::string& profile_id, Done done = nullptr);

  // The changes. `done` hears of the answer; the state read after it comes
  // later, to the observers. One the framework did not start changed
  // nothing, so nothing is read after it.
  void SetCategory(const std::string& profile_id,
                   ContentBlockingCategory category,
                   bool enabled,
                   Done done = nullptr);
  void SetList(const std::string& profile_id,
               const std::string& list_id,
               bool checked,
               Done done = nullptr);
  // A list from an address (downloaded at once) or from typed rules: exactly
  // one of `url` and `rules` is not empty, else nothing is started.
  void AddCustomList(const std::string& profile_id,
                     const std::string& name,
                     const std::string& url,
                     const std::string& rules,
                     Done done = nullptr);
  void RemoveCustomList(const std::string& profile_id,
                        const std::string& list_id,
                        Done done = nullptr);
  // Starts the downloads, ticked or not; their progress is in the state. The
  // state shows the lists as downloading, without their last error, from this
  // call on (Mac ContentBlockingSettings.swift:407-424), until a read that
  // began after the answer has ended, well or not, or a task when nothing was
  // started. From then on it says what the framework says. So a wait for the
  // downloads can end at the first state that shows none: the framework may
  // accept a download and skip it (a list that just failed is not fetched
  // again for a while), and then no state of its own would change. Before the
  // first read there is no state to show them in.
  void DownloadLists(const std::string& profile_id,
                     const std::vector<std::string>& list_ids,
                     Done done = nullptr);

  // PhiFrameworkDelegate::OnContentBlockingReply. An id this object did not
  // ask for is ignored.
  void OnReply(int64_t request_id, bool success, const char* payload);
  // PhiFrameworkDelegate::OnContentBlockingChanged. Nothing for a profile
  // whose state nobody asked for.
  void OnChanged(const char* profile_id);

 private:
  struct Profile {
    std::optional<ContentBlockingState> read;   // As the framework said.
    std::optional<ContentBlockingState> shown;  // With `downloads` on top.
    // The lists of each download that is shown whatever `read` says, and of
    // these the ones whose answer came: the next read to start ends them.
    std::map<int, std::vector<std::string>> downloads;
    std::vector<int> answered;
    bool reading = false;  // A read is on its way ...
    bool again = false;    // ... and another is wanted after it.
    // Who hears of the next read to start.
    std::vector<Done> waiting;
  };
  struct Pending {
    std::string profile_id;
    bool read = false;
    std::vector<Done> done;
    std::vector<int> downloads;  // The one asked for; the ones a read ends.
  };

  // Starts a read, or remembers it when one is on its way.
  void Read(const std::string& profile_id);
  // Waits for the answer to the change `request_id` (<= 0: nothing started).
  void Started(const std::string& profile_id, int64_t request_id, Done done);
  // Tells `done`, from a task, that nothing was started.
  void Refuse(std::vector<Done> done);
  // Takes `download` off what is shown, when called.
  Done EndDownload(const std::string& profile_id, int download);
  // Puts together what is shown; tells the observers when it is another.
  void Show(const std::string& profile_id);
  void Notify(const std::string& profile_id);

  const Post post_;
  ContentBlockingBackend* backend_ = nullptr;
  std::vector<ContentBlockingObserver*> observers_;
  // The profiles somebody asked for.
  std::map<std::string, Profile> profiles_;
  std::map<int64_t, Pending> pending_;
  int last_download_ = 0;
  // Gone with this object: a posted task does nothing then.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_CONTENT_BLOCKING_H_
