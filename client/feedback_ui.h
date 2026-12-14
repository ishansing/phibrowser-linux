// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FEEDBACK_UI_H_
#define CLIENT_FEEDBACK_UI_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/feedback_job.h"
#include "client/overlay_content.h"
#include "client/shell_feature_host.h"

namespace phi_client {

// The account the Phi windows show, as the feedback form needs it.
struct FeedbackAccount {
  bool signed_in = false;
  std::string sub;       // The session's subject: the same account or not.
  std::string email;     // "" when the identity has none.
  std::string data_dir;  // The account's data directory.
};

// What the feedback form needs outside the Phi windows: the access state,
// the framework's logs call and the job on disk (ClientDelegate; a test's
// fake). All on the UI thread.
class FeedbackPort {
 public:
  virtual ~FeedbackPort() = default;
  virtual FeedbackAccount Account() const = 0;
  // PhiFramework::FetchFeedbackSystemLogs (phi_framework_api.h:1570-1576):
  // false when nothing will answer.
  virtual bool FetchSystemLogs(int64_t window_id, int request_id) = 0;
  // A job with what the form does not know: its id and time, the version,
  // the channel and the device's values.
  virtual FeedbackJob NewJob() = 0;
  // WriteFeedbackJob (client/feedback_job.h).
  virtual std::string WriteJob(const std::string& account_dir,
                               const FeedbackJob& job,
                               const std::function<bool()>& same_account) = 0;
};

// The feedback form (Mac FeedbackViewController.
// swift, SpaceSessionController+Actions.swift:702-743): one in the whole
// application, a dialog in a Phi window's overlay. Asked for while it
// is open, the window that has it is brought forward. The typed text is kept
// while the application runs and dropped after a Send that
// stored it or when the account changes. Send asks the framework for its
// system logs and then stores the report in the account's queue, only for
// the account of the press; a failure is shown in the form, which stays.
class FeedbackUi {
 public:
  // `raise` brings a Phi window forward and gives it the activation.
  // `files` opens the file dialog and the file manager (shell interface
  // rules 55, 56).
  FeedbackUi(ShellFeatureHost& host,
             std::function<void(phi_framework::ShellId)> raise,
             phi_framework::PhiLinuxShellHost& files);
  FeedbackUi(const FeedbackUi&) = delete;
  FeedbackUi& operator=(const FeedbackUi&) = delete;

  // Without a port Send stores nothing and shows Mac's no-account error.
  void SetPort(FeedbackPort* port) { port_ = port; }

  // The footer's button in `shell`, or Chromium's request for the Phi window
  // the user is looking at.
  void Open(phi_framework::ShellId shell);
  // OnFeedbackSystemLogs (phi_framework_api.h:641-645).
  void OnSystemLogs(int request_id, const std::string& text);
  // The answer to ChooseFiles (shell interface rule 55).
  void OnFilesChosen(phi_framework::ShellId shell, const char* paths_json);
  // The windows show another account (or none): the kept draft goes.
  void OnAccountChanged();

 private:
  struct Pending {
    int request_id = 0;
    std::string sub;
    std::string description;
    std::string url;
    std::string title;
    std::vector<FeedbackAttachment> attachments;
  };
  struct Attachment {
    std::string id;
    FeedbackAttachment file;
  };
  void OnMessage(phi_framework::ShellId shell, const FeedbackSaid& said);
  // The form's row and button, Mac FeedbackOutbox.swift:52-102.
  void ChooseFiles(phi_framework::ShellId shell);
  void Paste(const std::string& data);
  void PastedTooLarge();
  void Remove(const std::string& id);
  void Show(const std::string& id);
  void Add(FeedbackAttachment file);
  // The draft's rows, for the page.
  std::vector<FeedbackAttachmentItem> Items() const;
  // Tells the open form its rows and the alert's text ("").
  void PostAttachments(const std::string& error);
  // Mac addPastedImage's name (:90): "image-N.png", N the images plus one.
  std::string NextImageName() const;
  void Send(phi_framework::ShellId shell,
            const std::string& text,
            const std::string& url);
  // The logs' answer (or none) to `pending`, which is no longer pending.
  void Store(const Pending& pending, const std::string& logs);
  // The active tab of the Browser `shell` presents, if any.
  std::optional<TabItem> CurrentTab(phi_framework::ShellId shell) const;

  ShellFeatureHost& host_;
  std::function<void(phi_framework::ShellId)> raise_;
  phi_framework::PhiLinuxShellHost& files_;
  FeedbackPort* port_ = nullptr;
  // The open form: its window and item, 0 for none.
  phi_framework::ShellId shell_ = 0;
  uint32_t form_ = 0;
  // The page title noted at the opening (Mac viewModel.pageTitle).
  std::string title_;
  // The address text the form was opened with (empty without a tab).
  std::string opened_url_;
  std::string kept_;
  // The draft's attachments, kept and dropped with `kept_`.
  std::vector<Attachment> attachments_;
  int next_attachment_ = 0;
  // The window whose file dialog is up for the form, 0 for none.
  phi_framework::ShellId chooser_ = 0;
  std::optional<Pending> pending_;
  int next_request_ = 0;
};

// Mac Locale.current.identifier from a POSIX locale name: the language and
// region, without the codeset or modifier ("en_US.UTF-8" is "en_US").
std::string FeedbackLocale(std::string_view posix_locale);
// Values of an os-release file's text, unquoted; "" when it has none.
// OsVersionFromOsRelease: VERSION_ID, else BUILD_ID (Arch Linux has no
// VERSION_ID).
std::string OsVersionFromOsRelease(std::string_view os_release);
// PRETTY_NAME, else NAME.
std::string OsNameFromOsRelease(std::string_view os_release);
// ID.
std::string OsIdFromOsRelease(std::string_view os_release);
// The input method framework's name, from the
// environment `getenv` reads: the <name> of XMODIFIERS' "@im=<name>", else
// GTK_IM_MODULE, else QT_IM_MODULE; "" when none says one. Not the active
// engine, which only IBus or fcitx itself could tell.
std::string InputMethodOf(
    const std::function<const char*(const char*)>& getenv);

}  // namespace phi_client

#endif  // CLIENT_FEEDBACK_UI_H_
