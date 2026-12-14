// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/feedback_ui.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/feedback_job.h"
#include "client/i18n.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/shell_feature_host.h"
#include "client/tab_state.h"
#include "client/trim.h"

namespace phi_client {

namespace {

// Mac FeedbackViewController.swift:20, :24.
constexpr char kPrivacyUrl[] = "https://phibrowser.com/privacy/";
constexpr char kTermsUrl[] = "https://phibrowser.com/terms-of-service/";

}  // namespace

FeedbackUi::FeedbackUi(ShellFeatureHost& host,
                       std::function<void(phi_framework::ShellId)> raise,
                       phi_framework::PhiLinuxShellHost& files)
    : host_(host), raise_(std::move(raise)), files_(files) {}

void FeedbackUi::OnAccountChanged() {
  kept_.clear();
  attachments_.clear();
}

void FeedbackUi::ChooseFiles(phi_framework::ShellId shell) {
  // Mac FeedbackView.swift:104-115: any kind, several at once, modal to the
  // form's window; no title or start folder of its own (the platform's).
  // False: a dialog of that window is up already and keeps its answer.
  if (files_.ChooseFiles(shell, "", "")) {
    chooser_ = shell;
  }
}

void FeedbackUi::OnFilesChosen(phi_framework::ShellId shell,
                               const char* paths_json) {
  if (!chooser_ || shell != chooser_) {
    return;
  }
  chooser_ = 0;
  // Mac addFileURLs (FeedbackOutbox.swift:52-82).
  if (pending_ || !paths_json) {
    return;
  }
  const std::vector<std::string> paths = ParseFeedbackPaths(paths_json);
  if (paths.empty()) {
    return;  // Cancelled.
  }
  std::vector<std::string> errors;
  for (const std::string& path : paths) {
    const std::string name = FeedbackFileName(path);
    FeedbackFileInfo info;
    const std::string error = CheckFeedbackFile(path, &info);
    if (!error.empty()) {
      errors.push_back(
          i18n::Tf("linux.feedback.attachmentError", {name, error}));
      continue;
    }
    FeedbackAttachment file;
    file.filename = name;
    file.is_image = info.is_image;
    file.path = path;
    Add(std::move(file));
  }
  PostAttachments(JoinAttachmentErrors(errors));
}

std::string FeedbackUi::NextImageName() const {
  size_t images = 0;
  for (const Attachment& attachment : attachments_) {
    images += attachment.file.is_image;
  }
  return "image-" + base::NumberToString(images + 1) + ".png";
}

void FeedbackUi::Paste(const std::string& data) {
  // Mac addPastedImage (:84-97): a PNG; one that cannot be read adds
  // nothing.
  FeedbackAttachment file;
  if (!DecodeFeedbackPng(data, &file.png)) {
    return;
  }
  if (static_cast<int64_t>(file.png.size()) > kFeedbackMaxFileBytes) {
    PastedTooLarge();
    return;
  }
  file.filename = NextImageName();
  file.is_image = true;
  Add(std::move(file));
  PostAttachments("");
}

void FeedbackUi::PastedTooLarge() {
  // A Linux choice: an image over 10 MB is not added (the page
  // does not send one); Mac's line for a file too large (:77, :196).
  const std::string name = NextImageName();
  PostAttachments(
      JoinAttachmentErrors({name + ": " + FeedbackTooLargeError(name)}));
}

void FeedbackUi::Remove(const std::string& id) {
  // Mac removeAttachment (:99-102).
  for (auto it = attachments_.begin(); it != attachments_.end(); ++it) {
    if (it->id == id) {
      attachments_.erase(it);
      PostAttachments("");
      return;
    }
  }
}

void FeedbackUi::Show(const std::string& id) {
  // Mac FeedbackView.swift:363-436 reveals a chosen file in the file
  // manager; Linux does the same for a chosen image (no image viewer of its
  // own to name). A pasted image has no file.
  for (const Attachment& attachment : attachments_) {
    if (attachment.id == id && !attachment.file.path.empty()) {
      files_.ShowItemInFolder(attachment.file.path.c_str());
      return;
    }
  }
}

void FeedbackUi::Add(FeedbackAttachment file) {
  attachments_.push_back(
      {base::NumberToString(++next_attachment_), std::move(file)});
}

std::vector<FeedbackAttachmentItem> FeedbackUi::Items() const {
  std::vector<FeedbackAttachmentItem> items;
  items.reserve(attachments_.size());
  for (const Attachment& attachment : attachments_) {
    items.push_back({attachment.id, attachment.file.filename,
                     attachment.file.is_image, !attachment.file.path.empty()});
  }
  return items;
}

void FeedbackUi::PostAttachments(const std::string& error) {
  if (form_) {
    host_.Overlay().PostFeedbackAttachments(shell_, form_, Items(), error);
  }
}

std::optional<TabItem> FeedbackUi::CurrentTab(
    phi_framework::ShellId shell) const {
  for (const TabItem& tab : host_.RawTabs(shell)) {
    if (tab.active) {
      return tab;
    }
  }
  return std::nullopt;
}

void FeedbackUi::Open(phi_framework::ShellId shell) {
  // One form in the application (Mac SpaceSessionController+Actions.swift:
  // 706-722): the window that has it comes forward.
  if (form_ && host_.Overlay().FeedbackFormOpen(shell_)) {
    raise_(shell_);
    return;
  }
  if (!host_.HasWindow(shell)) {
    return;
  }
  // The address and title are the current tab's at each opening (Mac
  // FeedbackViewController.swift:98-104, :113-125).
  FeedbackFormSpec spec;
  spec.description = kept_;
  spec.attachments = Items();
  title_.clear();
  opened_url_.clear();
  if (const std::optional<TabItem> tab = CurrentTab(shell)) {
    spec.url = CopyLinkText(tab->url);
    opened_url_ = spec.url;
    title_ = tab->title;
  }
  OverlayManager::FeedbackChannel channel;
  channel.on_message = [this](phi_framework::ShellId from,
                              const FeedbackSaid& said) {
    OnMessage(from, said);
  };
  const uint32_t id = host_.Overlay().OpenFeedbackForm(
      shell, std::move(spec),
      [this, shell](const OverlayResult&) {
        // However it ended; a Send under way goes on (Mac :165-168).
        if (shell_ == shell) {
          shell_ = 0;
          form_ = 0;
        }
      },
      std::move(channel));
  if (!id) {
    return;  // A dialog is open in that window.
  }
  shell_ = shell;
  form_ = id;
  if (pending_) {
    host_.Overlay().PostFeedbackState(shell, id, true, "");
  }
}

void FeedbackUi::OnMessage(phi_framework::ShellId shell,
                           const FeedbackSaid& said) {
  const std::string& action = said.action;
  // Mac :53, :85, :100: nothing is added or removed while submitting.
  const bool editable = !pending_;
  if (action == "draft") {
    kept_ = said.text;
  } else if (action == "send") {
    Send(shell, said.text, said.url);
  } else if (action == "choose" && editable) {
    ChooseFiles(shell);
  } else if (action == "paste" && editable) {
    Paste(said.data);
  } else if (action == "paste_too_large" && editable) {
    PastedTooLarge();
  } else if (action == "remove" && editable) {
    Remove(said.attachment);
  } else if (action == "show") {
    Show(said.attachment);
  } else if (action == "privacy" || action == "terms") {
    // Mac :17-25: a new tab of the form's window. The form closes: it is
    // modal and the tab would open behind it.
    const int64_t browser = host_.PresentedBrowser(shell);
    const uint32_t form = form_;
    host_.Overlay().CloseFeedbackForm(shell, form);
    if (browser) {
      host_.OpenUserNewTab(browser,
                           action == "privacy" ? kPrivacyUrl : kTermsUrl);
    }
  }
}

void FeedbackUi::Send(phi_framework::ShellId shell,
                      const std::string& text,
                      const std::string& url) {
  // Mac canSend (FeedbackOutbox.swift:24-26).
  if (pending_ || TrimSpaces(text).empty()) {
    return;
  }
  kept_ = text;
  Pending pending;
  pending.description = text;
  // Linux-differs (Mac :133 takes the current tab's address and, at
  // :122-123, its title again): the URL row as the user left it. The
  // title of the opening goes only with the address of the opening, compared
  // after the trimming the manifest applies; a changed or emptied row sends
  // no title (Mac leaves a nil title out of the manifest too,
  // FeedbackV2.swift:104-107).
  pending.url = url;
  pending.title =
      TrimSpaces(url) == TrimSpaces(opened_url_) ? title_ : std::string();
  for (const Attachment& attachment : attachments_) {
    pending.attachments.push_back(attachment.file);
  }
  // Mac :137: the account of the press.
  if (port_) {
    const FeedbackAccount account = port_->Account();
    pending.sub = account.signed_in ? account.sub : std::string();
  }
  pending.request_id = ++next_request_;
  pending_ = pending;
  host_.Overlay().PostFeedbackState(shell, form_, true, "");
  // Mac :146, :170-184: the logs of the form's window; no answer to wait for
  // when the call says so. There is no deadline on the wait (Mac has none).
  const int64_t browser = host_.PresentedBrowser(shell);
  if (!port_ || !port_->FetchSystemLogs(browser, pending.request_id)) {
    if (pending_ && pending_->request_id == pending.request_id) {
      pending_.reset();
      Store(pending, std::string());
    }
  }
}

void FeedbackUi::OnSystemLogs(int request_id, const std::string& text) {
  if (!pending_ || pending_->request_id != request_id) {
    return;
  }
  const Pending pending = *pending_;
  pending_.reset();
  Store(pending, text);
}

void FeedbackUi::Store(const Pending& pending, const std::string& logs) {
  std::string error = FeedbackText(kFeedbackNoAccountError);
  // Mac :149-151: only for the account of the press.
  if (port_) {
    const FeedbackAccount account = port_->Account();
    if (account.signed_in && !account.sub.empty() &&
        account.sub == pending.sub) {
      FeedbackJob job = port_->NewJob();
      job.description = pending.description;
      job.page_url = pending.url;
      job.page_title = pending.title;
      job.contact_email = account.email;
      job.system_logs = logs;
      job.attachments = pending.attachments;
      FeedbackPort* port = port_;
      const std::string sub = pending.sub;
      error = port_->WriteJob(account.data_dir, job, [port, sub] {
        const FeedbackAccount now = port->Account();
        return now.signed_in && now.sub == sub;
      });
    }
  }
  if (error.empty()) {
    // A stored draft is not shown again.
    kept_.clear();
    attachments_.clear();
    if (form_) {
      host_.Overlay().CloseFeedbackForm(shell_, form_);
    }
    return;
  }
  // Mac FeedbackView.swift:116-130: the alert; the form (the one open now,
  // which may have been opened again while the logs came) stays with its
  // text.
  if (form_) {
    host_.Overlay().PostFeedbackState(shell_, form_, false, error);
  }
}

std::string FeedbackLocale(std::string_view posix_locale) {
  const size_t end = posix_locale.find_first_of(".@");
  return std::string(posix_locale.substr(0, end));
}

namespace {

// The value of `key` in an os-release file's text (os-release(5): KEY=value
// lines, the value maybe in single or double quotes), unquoted; "" when the
// file has no such line.
std::string OsReleaseValue(std::string_view os_release, std::string_view key) {
  size_t start = 0;
  while (start < os_release.size()) {
    size_t end = os_release.find('\n', start);
    if (end == std::string_view::npos) {
      end = os_release.size();
    }
    std::string_view line = os_release.substr(start, end - start);
    if (line.size() > key.size() && line.starts_with(key) &&
        line[key.size()] == '=') {
      line.remove_prefix(key.size() + 1);
      if (line.size() >= 2 && (line.front() == '"' || line.front() == '\'') &&
          line.back() == line.front()) {
        line = line.substr(1, line.size() - 2);
      }
      return std::string(line);
    }
    start = end + 1;
  }
  return std::string();
}

}  // namespace

std::string OsVersionFromOsRelease(std::string_view os_release) {
  // A rolling distribution has no VERSION_ID (Arch Linux: BUILD_ID).
  std::string version = OsReleaseValue(os_release, "VERSION_ID");
  return version.empty() ? OsReleaseValue(os_release, "BUILD_ID") : version;
}

std::string OsNameFromOsRelease(std::string_view os_release) {
  std::string name = OsReleaseValue(os_release, "PRETTY_NAME");
  return name.empty() ? OsReleaseValue(os_release, "NAME") : name;
}

std::string OsIdFromOsRelease(std::string_view os_release) {
  return OsReleaseValue(os_release, "ID");
}

std::string InputMethodOf(
    const std::function<const char*(const char*)>& getenv) {
  if (const char* modifiers = getenv("XMODIFIERS")) {
    // XMODIFIERS is "@im=<name>", maybe followed by other "@<key>=" parts.
    constexpr std::string_view kIm = "@im=";
    std::string_view text = modifiers;
    const size_t at = text.find(kIm);
    if (at != std::string_view::npos) {
      text.remove_prefix(at + kIm.size());
      text = text.substr(0, text.find('@'));
      if (!text.empty()) {
        return std::string(text);
      }
    }
  }
  for (const char* name : {"GTK_IM_MODULE", "QT_IM_MODULE"}) {
    const char* value = getenv(name);
    if (value && *value) {
      return value;
    }
  }
  return std::string();
}

}  // namespace phi_client
