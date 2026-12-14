// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FEEDBACK_UPLOAD_H_
#define CLIENT_FEEDBACK_UPLOAD_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "client/feedback_outbox.h"
#include "client/feedback_ui.h"
#include "client/http_client.h"

namespace phi_client {

// What the uploader needs of the account (ClientDelegate; a test's fake).
// UI thread.
class FeedbackUploadPort {
 public:
  virtual ~FeedbackUploadPort() = default;
  // The account the Phi windows show (FeedbackPort::Account).
  virtual FeedbackAccount Account() const = 0;
  // AuthSession::GetAccessToken: "" when there is none to give.
  virtual void GetAccessToken(std::function<void(std::string)> done) = 0;
  // AuthSession::AccountBaseUrl.
  virtual std::string AccountBaseUrl() const = 0;
  // The account service answered 401: the session's cached token is dropped
  // (AuthSession::InvalidateAccessToken), so that the next token is a fresh
  // one. Nothing else of the session is touched.
  virtual void DropAccessToken() = 0;
  // Unix seconds of the wall clock: the archive's time stamps, a job's next
  // try (nextAttemptAt) and its age (createdAt).
  virtual int64_t Now() const = 0;
  // Runs `task` on the UI thread after at least `delay_ms`; it cannot be
  // taken back and may never run when the process ends (the shell host's
  // PostTask, phi_linux_shell_api.h:1121-1123).
  virtual void PostDelayed(int delay_ms, std::function<void()> task) = 0;
  // A run gave up one or more jobs: the user is told with the
  // notice "Your feedback couldn't be sent ..." in the active Phi window, or
  // in the next one shown when none is active. False when it could not be
  // shown now.
  virtual bool TellGivenUp() = 0;
  // A line for the client's log: a job id, a status, a server's feedback id,
  // an error's text; never an address, a header or a body.
  virtual void Log(const std::string& line) = 0;
};

// Mac backoffDelay (FeedbackOutbox.swift:1768-1770): the seconds from the
// `retry_count`-th failed try of a job to its next one.
int64_t FeedbackRetryDelaySeconds(int retry_count);
// The give-up rule (Windows ShouldDiscardFailedJob, phi_feedback_outbox
// .h:79-84, :142-146): a job is given up once it has failed at least five
// times AND was created more than seven days before `now` (Unix seconds).
bool ShouldGiveUpFeedbackJob(int retry_count, int64_t created_at, int64_t now);

// Sends the reports queued on the device to the account service
// (Mac FeedbackOutboxUploader,
// FeedbackOutbox.swift:1427-1777). RequestRun is Mac's
// scheduleCurrentAccountProcessing without a delay: for a signed-in account
// it goes through the account's queue in name order. A job: its attachments
// prepared (the log archive, the user's images and files as Mac's
// prepareAttachments makes them: client/feedback_prepare.h; archives under
// prepared/, an image as the copy saved under images/), uploaded (presign,
// PUT; a PUT that fails twice gets one more presign for that file and one
// more PUT), and the report submitted; then its directory goes.
//
// Over time (three timers, each through the port's PostDelayed
// and harmless once the uploader is gone):
// - T1, Mac `retrying` (:1750-1766): a presign and the submit are tried
//   three times, a PUT twice; after a failed try that is not the last the
//   next waits 2 s, then 4 s. Only the last failure fails the step.
// - T2, Mac :1608-1622: a failed job gets failedWaitingRetry, retryCount one
//   more, lastError and nextAttemptAt (FeedbackRetryDelaySeconds); it is not
//   tried before that time and then counts as still to retry (:1534-1536).
// - T3, Mac :1459-1495: a run that ends with a job still to retry asks for
//   another run 60 s later; a newer such request replaces the pending one.
//   When it comes it is RequestRun: the queue of whoever is signed in then.
// - The give-up (Windows' rule at Mac's two places, :1537-1541,
//   :1612-1616): ShouldGiveUpFeedbackJob removes the job with a log line;
//   a run that gave one up tells the user once (TellGivenUp).
//
// One run at a time: a request during a run is remembered and served by one
// more run when this one ends (a Send during a run that the tries make long
// is not lost; Mac drops it, :1480-1482). The account is checked at Mac's
// steps and before each request that carries the token, so no job of one
// account is sent with another's. The token is asked of the session for
// each request; a 401 drops the cached one once per request.
// The file work is on the UI thread, as the job's own write is
// (FeedbackUi::Store). Answers and timers after the destructor change
// nothing.
class FeedbackUploader {
 public:
  FeedbackUploader(FeedbackUploadPort& port, HttpClient& http);
  ~FeedbackUploader();
  FeedbackUploader(const FeedbackUploader&) = delete;
  FeedbackUploader& operator=(const FeedbackUploader&) = delete;

  void RequestRun();
  bool running() const { return running_; }

 private:
  struct Run;
  // One try of a request: it calls back once with "" or the error's text.
  using Try = std::function<void(std::function<void(const std::string&)>)>;
  using Done = std::function<void(const std::string& error)>;

  void NextJob();
  void ProcessJob(const std::string& dir);
  bool Prepare();
  void UploadNextBatch();
  // Mac retrying: `attempt` up to `attempts` times, `done` with the last
  // try's result.
  void Retrying(int attempts, const Try& attempt, Done done, int tried = 1);
  // A presign of `asked` with Mac's three tries; the answer in `out`.
  void Presign(const std::vector<FeedbackPreparedAttachment>& asked,
               const std::shared_ptr<std::vector<FeedbackPresigned>>& out,
               Done done);
  // The PUT of the prepared attachment `index` with Mac's two tries.
  void Put(size_t index, const FeedbackPresigned& target, Done done);
  void PutFile(size_t index, const FeedbackPresigned& target, Done done);
  void PutNext(std::vector<size_t> batch,
               std::vector<FeedbackPresigned> presigned,
               size_t position);
  void Submit();
  void Fail(const std::string& error);
  // Removes the job in hand or at `dir` for good.
  void GiveUp(const std::string& dir,
              const std::string& id,
              int retry_count,
              const std::string& error);
  void EndRun();
  // T3.
  void ArmRescan();
  bool StillCurrent() const;
  bool WriteManifest();
  // Sends a POST to the account service with the session's token; `done`
  // gets the answer's body, or the error's text in `error`. A 401 drops
  // the cached token unless `*dropped`, which it then sets.
  void PostJson(const std::string& path,
                const std::string& body,
                std::shared_ptr<bool> dropped,
                std::function<void(const std::string& error,
                                   const std::string& body)> done);

  FeedbackUploadPort& port_;
  HttpClient& http_;
  bool running_ = false;
  bool again_ = false;
  std::unique_ptr<Run> run_;
  // The pending rescan's number; an older one that fires does nothing.
  uint64_t rescan_ = 0;
  // Cleared by the destructor: an answer or a timer that comes later is
  // dropped.
  std::shared_ptr<bool> alive_;
};

}  // namespace phi_client

#endif  // CLIENT_FEEDBACK_UPLOAD_H_
