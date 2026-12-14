// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_spaces_ui.h"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <sys/random.h>
#include <sys/types.h>

#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_controller.h"
#include "client/agent_bookmarks.h"
#include "client/agent_capture_json.h"
#include "client/agent_channel.h"
#include "client/agent_json.h"
#include "client/agent_notifications.h"
#include "client/agent_pill.h"
#include "client/agent_pinned_tabs.h"
#include "client/agent_profiles.h"
#include "client/agent_space_management.h"
#include "client/agent_task_host.h"
#include "client/agent_tasks.h"
#include "client/agent_url_rules.h"
#include "client/agent_user_space.h"
#include "client/agent_user_space_open.h"
#include "client/agent_user_space_verbs.h"
#include "client/agent_verbs.h"
#include "client/agent_window_capture.h"
#include "client/distiller_queue.h"
#include "client/json_write.h"
#include "client/menu_specs.h"
#include "client/overlay_content.h"
#include "client/overlay_manager.h"
#include "client/overlay_port.h"
#include "client/profile_list.h"
#include "client/reader_channel.h"
#include "client/reader_image_inliner.h"
#include "client/reader_json.h"
#include "client/shell_feature_host.h"
#include "client/shell_json.h"
#include "client/space_model.h"
#include "client/tab_backend.h"
#include "client/tab_state.h"
#include "client/window_picture.h"

namespace phi_client {

uint64_t FrameworkAgentBrowsers::RequestAgentBrowser(
    const std::string& profile_id) {
  if (!framework_) {
    return 0;
  }
  phi_framework::CreateRequest request;
  request.kind = phi_framework::WindowKind::kAgent;
  request.profile_id = profile_id.c_str();
  return framework_->RequestBrowser(request).value;
}

std::vector<ProfileInfo> FrameworkAgentBrowsers::Profiles() {
  ProfileList list;
  if (framework_) {
    list.Update(framework_->ListProfilesJson());
  }
  return list.profiles();
}

std::vector<std::string> FrameworkAgentBrowsers::DisallowedProfiles() {
  return preferences_ ? preferences_->StringList(kAgentDisallowedProfileIds)
                      : std::vector<std::string>();
}

void FrameworkAgentBrowsers::CloseBrowser(int64_t window) {
  if (framework_) {
    framework_->CloseBrowserWindow(window);
  }
}

int32_t FrameworkAgentBrowsers::TabOfTarget(const std::string& target_id) {
  return framework_ ? framework_->TabIdForCdpTarget(target_id.c_str()) : -1;
}

std::string FrameworkAgentBrowsers::JavaScriptDialogState(
    const std::string& target_id) {
  return framework_ ? framework_->JavaScriptDialogStateJson(target_id.c_str())
                    : std::string();
}

bool FrameworkAgentBrowsers::HandleJavaScriptDialog(
    const std::string& target_id,
    bool accept,
    const std::optional<std::string>& prompt_text,
    bool* handled) {
  *handled = false;
  return framework_ &&
         framework_->HandleJavaScriptDialog(
             target_id.c_str(), accept,
             prompt_text ? prompt_text->c_str() : nullptr, handled);
}

void FrameworkAgentBrowsers::SetAgentMode(int64_t window, bool enabled) {
  if (framework_) {
    framework_->SetAgentMode(window, enabled);
  }
}

std::string FrameworkAgentBrowsers::DownloadsJson(int64_t window) {
  const char* json =
      framework_ ? framework_->DownloadsJsonForAgent(window) : nullptr;
  return json ? json : "";
}

bool FrameworkAgentBrowsers::DownloadActionByGuid(int64_t window,
                                                  const std::string& guid,
                                                  const std::string& action) {
  return framework_ &&
         framework_->DownloadActionByGuid(window, guid.c_str(), action.c_str());
}

void AgentBrowsers::ReadShellPage(
    uint64_t request,
    const std::vector<std::string>& targets,
    const ShellPageQuery& query,
    std::function<void(const ShellPageReading&)> done) {
  const std::function<void(const ShellPageReading&)> answer = std::move(done);
  answer(ShellPageReading());
}

FrameworkAgentBrowsers::FrameworkAgentBrowsers() = default;
FrameworkAgentBrowsers::~FrameworkAgentBrowsers() = default;

void FrameworkAgentBrowsers::set_framework(
    phi_framework::PhiFramework* framework) {
  framework_ = framework;
  devtools_ = framework ? FrameworkAgentDevTools(framework) : nullptr;
}

std::vector<std::string> FrameworkAgentBrowsers::DiscoverShellPages() {
  return devtools_ ? phi_client::DiscoverShellPages(*devtools_)
                   : std::vector<std::string>();
}

void FrameworkAgentBrowsers::ReadShellPage(
    uint64_t request,
    const std::vector<std::string>& targets,
    const ShellPageQuery& query,
    std::function<void(const ShellPageReading&)> done) {
  // The readers that finished are destroyed here, never inside their own
  // callback.
  for (auto it = readers_.begin(); it != readers_.end();) {
    it = it->second->finished() ? readers_.erase(it) : std::next(it);
  }
  if (!devtools_) {
    done(ShellPageReading());
    return;
  }
  auto reader = std::make_unique<ShellPageReader>(*devtools_, targets, query,
                                                  std::move(done));
  ShellPageReader* started = reader.get();
  readers_[request] = std::move(reader);
  started->Start();
}

void FrameworkAgentBrowsers::CancelShellPage(uint64_t request) {
  const auto it = readers_.find(request);
  if (it != readers_.end()) {
    it->second->Cancel();
  }
}

bool FrameworkAgentBrowsers::TabContentBounds(int64_t window,
                                              int32_t tab,
                                              PictureRect* bounds) {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
  if (!framework_ ||
      !framework_->TabContentBoundsById(window, tab, &left, &top, &right,
                                        &bottom) ||
      right <= left || bottom <= top) {
    return false;
  }
  *bounds = {left, top, right - left, bottom - top};
  return true;
}

void FrameworkAgentBrowsers::RunOffUiThread(std::function<void()> work) {
  // One short-lived thread per capture (decoding, composing and writing a
  // few MB): the verb is rare and an agent waits for each answer.
  std::thread(std::move(work)).detach();
}

std::string AgentBrowsers::RequestArticle(
    int64_t tab,
    int64_t window,
    std::function<void(const ReaderExtraction&)> done) {
  const std::function<void(const ReaderExtraction&)> silent = std::move(done);
  silent(ReaderExtraction());
  return "";
}

std::string FrameworkAgentBrowsers::RequestArticle(
    int64_t tab,
    int64_t window,
    std::function<void(const ReaderExtraction&)> done) {
  if (!reader_) {
    return AgentBrowsers::RequestArticle(tab, window, std::move(done));
  }
  return reader_->RequestArticle(tab, window, /*settle=*/true, std::move(done));
}

void FrameworkAgentBrowsers::AbandonArticle(const std::string& id) {
  if (reader_) {
    reader_->Abandon(id);
  }
}

bool FrameworkAgentBrowsers::StartReaderExtraction(int64_t window,
                                                   const std::string& target_id,
                                                   int request_id) {
  return framework_ && framework_->StartReaderExtraction(
                           window, target_id.c_str(), request_id);
}

std::optional<AgentErrorCode> FrameworkAgentBrowsers::UserSpaceRefusal() {
  return AgentUserSpaceOperationsRefusal(preferences_);
}

void FrameworkAgentBrowsers::SetAgentDriveContext(const std::string& tag) {
  if (framework_) {
    framework_->SetAgentDriveContext(tag.c_str());
  }
}

void FrameworkAgentBrowsers::OpenTabBypassingRouting(int64_t browser,
                                                     const std::string& url) {
  if (framework_) {
    framework_->OpenTabBypassingSpaceRouting(browser, url.c_str());
  }
}

int32_t FrameworkAgentBrowsers::ActiveTab(int64_t browser) {
  if (!framework_) {
    return -1;
  }
  // Framework-owned scratch (rule 5): read before the next call.
  const phi_framework::WindowSnapshotView* view =
      framework_->Snapshot(phi_framework::WindowId{browser});
  if (!view) {
    return -1;
  }
  for (size_t i = 0; i < view->tab_count; ++i) {
    if (view->tabs[i].active) {
      return view->tabs[i].id.value;
    }
  }
  return -1;
}

bool FrameworkAgentBrowsers::ActivateTab(int64_t browser, int32_t tab) {
  return framework_ && framework_->ActivateTabById(browser, tab);
}

namespace {

// The prefix of the tab group verbs.
constexpr char kTabGroupVerbs[] = "agentSpace.tabGroups.";
// The prefix of the split view verbs.
constexpr char kSplitViewVerbs[] = "agentSpace.splitView.";
// The prefix of the download verbs.
constexpr char kDownloadVerbs[] = "agentSpace.downloads.";
// The prefix of the URL rule verbs (agent_url_rules.h).
constexpr char kUrlRuleVerbs[] = "agentSpace.urlRules.";
// The prefix of the pinned tab verbs (agent_pinned_tabs.h).
constexpr char kPinnedTabVerbs[] = "agentSpace.pinnedTabs.";
// The only actions that reach the framework: an agent never opens or shows a
// file (phi_framework_api.h:1130-1138).
constexpr const char* kDownloadActions[] = {"pause", "resume", "cancel",
                                            "remove"};

// The group `id` of a Browser's snapshot; null for none.
const TabGroup* FindGroupIn(const TabsSnapshot& snapshot,
                            const std::string& id) {
  for (const TabGroup& group : snapshot.groups) {
    if (group.id == id) {
      return &group;
    }
  }
  return nullptr;
}

// The groups of a Browser's snapshot as agentSpace.tabGroups.list gives
// them: the snapshot's group id is the token (TabGroupId::ToString, the
// hex of its token as Mac's TabGroupIdToHex), the members in strip order.
std::vector<AgentTabGroupEntry> GroupsOf(const TabsSnapshot& snapshot) {
  std::vector<AgentTabGroupEntry> groups;
  for (const TabGroup& group : snapshot.groups) {
    AgentTabGroupEntry entry;
    entry.token = group.id;
    entry.title = group.title;
    entry.color = TabGroupColorName(group.color);
    entry.collapsed = group.collapsed;
    for (const TabItem& tab : snapshot.items) {
      if (tab.group_id == group.id) {
        entry.tab_ids.push_back(tab.id);
      }
    }
    groups.push_back(std::move(entry));
  }
  return groups;
}

// The splits of a Browser's snapshot as agentSpace.splitView.list gives them;
// a split whose shares the snapshot lacks has equal ones.
std::vector<AgentSplitEntry> SplitsOf(const TabsSnapshot& snapshot) {
  std::vector<AgentSplitEntry> splits;
  for (size_t i = 0; i < snapshot.splits.size(); ++i) {
    const TabSplit& split = snapshot.splits[i];
    AgentSplitEntry entry;
    entry.split_id = split.id;
    entry.tab_ids = split.tabs;
    entry.horizontal = split.horizontal;
    entry.fractions =
        i < snapshot.split_fractions.size()
            ? snapshot.split_fractions[i]
            : std::vector<double>(split.tabs.size(),
                                  1.0 / static_cast<double>(split.tabs.size()));
    splits.push_back(std::move(entry));
  }
  return splits;
}

// Mac SplitGroup.normalizedFractions (BrowserState+Split.swift:185-193):
// shares that sum to 1, or equal ones when any is negative or not finite,
// or they sum to 0.
std::vector<double> NormalizedFractions(const std::vector<double>& fractions) {
  const double equal = 1.0 / static_cast<double>(fractions.size());
  double sum = 0.0;
  for (double share : fractions) {
    if (!std::isfinite(share) || share < 0.0) {
      return std::vector<double>(fractions.size(), equal);
    }
    sum += share;
  }
  if (!(sum > 0.0)) {
    return std::vector<double>(fractions.size(), equal);
  }
  std::vector<double> normalized;
  normalized.reserve(fractions.size());
  for (double share : fractions) {
    normalized.push_back(share / sum);
  }
  return normalized;
}

bool IsSplitLayoutName(const std::string& name) {
  return name == "vertical" || name == "horizontal";
}

// agentSpace.splitView.create's split of `primary` and `secondary`, the tabs
// of the Browser `window` (the task's or a user Space's) as `snapshot` has
// them. `drive`: empty on the task's path.
AgentVerbResult CreateSplitOf(TabBackend& tabs,
                              int64_t window,
                              const TabsSnapshot& snapshot,
                              int32_t primary,
                              int32_t secondary,
                              bool horizontal,
                              const std::function<void(bool)>& drive) {
  // Mac's bridge refuses a tab that is not in the window or is split
  // already (tabs_proxy.cc:2646-2662): create_failed (MR:1085-1087). Any id
  // not of the target Browser is refused before a call, as the tab group verbs
  // refuse one.
  int32_t active = 0;
  for (int32_t id : {primary, secondary}) {
    const auto item =
        std::find_if(snapshot.items.begin(), snapshot.items.end(),
                     [id](const TabItem& tab) { return tab.id == id; });
    if (item == snapshot.items.end() || !item->split_id.empty()) {
      return AgentVerbResult::Fail(AgentErrorCode::kCreateFailed);
    }
  }
  for (const TabItem& tab : snapshot.items) {
    if (tab.active) {
      active = tab.id;
    }
  }
  // The panes in the order asked: Mac's bridge lines them up around the
  // first, in its group (ArrangeAroundAnchor, tabs_proxy.cc:2577-2617,
  // :2697-2703), since the split orders its panes by strip position. A
  // refused move would let the strip order win: no split then.
  // On a user's window the changes run inside the drive
  // context: `drive(true)` begins it, `drive(false)` ends it.
  if (drive) {
    drive(true);
  }
  if (!PlaceRightAfter(tabs, window, secondary, primary)) {
    return AgentVerbResult::Fail(AgentErrorCode::kCreateFailed);
  }
  // Mac's bridge never changes the active tab (tabs_proxy.cc:2682-2694,
  // :2724-2733); the shared call activates the one it is given first
  // (phi_framework_impl.cc:2476-2478), which by strip order stays a pane
  // either way.
  const bool secondary_active = active == secondary;
  const std::string made =
      secondary_active
          ? tabs.CreateSplit(window, secondary, primary, horizontal)
          : tabs.CreateSplit(window, primary, secondary, horizontal);
  if (made.empty()) {
    return AgentVerbResult::Fail(AgentErrorCode::kCreateFailed);
  }
  if (active != 0 && active != primary && !secondary_active) {
    // On a user's window outside the drive context: putting
    // the user's own selection back is not the agent driving that tab, as
    // OpenTabIn puts it back (agent_user_space_open.cc).
    if (drive) {
      drive(false);
    }
    tabs.ActivateTab(window, active);
  }
  return AgentVerbResult::Ok(AgentSplitIdJson(made));
}

// Windows answers the targets that live in a tab and leaves the rest to
// the host (phi_control_dispatcher.cc:1308-1314); "" is the page route's
// ref, which carries no type.
bool TabTargetType(const std::string& type) {
  return type.empty() || type == "page" || type == "iframe" || type == "tab";
}

bool Allowed(const std::vector<std::string>& disallowed,
             const std::string& profile_id) {
  return std::find(disallowed.begin(), disallowed.end(), profile_id) ==
         disallowed.end();
}

// Where a create's Browser is made, or why it is not.
struct ProfileChoice {
  std::string id;  // Empty: refused, see `not_allowed`.
  bool not_allowed = false;
};

// The profile a new task runs in. No profile named: the first one agents
// may use, a loaded one first (Windows ResolveAgentProfile,
// phi_verbs_lifecycle.cc:68-95; Mac takes the first allowed,
// AgentSpaceManager.swift:567-574); none left is refused as Windows
// refuses it (:263; Linux-differs: Mac makes a profile of the agent's own,
// :591-609). A named one by id, then by display name (Mac :577-579): one
// switched off is refused (Mac AgentSpaceRouter.swift:186-189, Windows
// :263-269); one that matches nothing fails (Mac :190-193 and
// AgentSpaceManager.swift:699-703).
ProfileChoice ChooseProfile(const std::string& requested,
                            const std::vector<ProfileInfo>& profiles,
                            const std::vector<std::string>& disallowed) {
  ProfileChoice choice;
  if (requested.empty()) {
    for (const ProfileInfo& profile : profiles) {
      if (!Allowed(disallowed, profile.id)) {
        continue;
      }
      if (profile.loaded) {
        choice.id = profile.id;
        return choice;
      }
      if (choice.id.empty()) {
        choice.id = profile.id;
      }
    }
    choice.not_allowed = choice.id.empty();
    return choice;
  }
  const ProfileInfo* match = nullptr;
  for (const ProfileInfo& profile : profiles) {
    if (profile.id == requested) {
      match = &profile;
      break;
    }
  }
  for (const ProfileInfo& profile : profiles) {
    if (!match && profile.name == requested) {
      match = &profile;
    }
  }
  if (match && Allowed(disallowed, match->id)) {
    choice.id = match->id;
  } else {
    choice.not_allowed = match != nullptr;
  }
  return choice;
}

// Windows's profile_not_agent_allowed, a reason the closed table names
// internal (phi_verb_registry.cc:170-185, :302-316); the skill reads the
// reason (cdp.mjs #flatten).
AgentVerbResult NotAgentAllowed() {
  AgentVerbResult result = AgentVerbResult::Fail(AgentErrorCode::kInternal);
  result.fields_json =
      WriteJson(base::DictValue().Set("reason", "profile_not_agent_allowed"));
  return result;
}

// A fresh notification id from the kernel's random bytes; "" when it has
// none to give.
std::string NewNotificationId() {
  uint8_t bytes[16];
  size_t done = 0;
  while (done < sizeof(bytes)) {
    const ssize_t got = getrandom(bytes + done, sizeof(bytes) - done, 0);
    if (got <= 0) {
      return "";
    }
    done += static_cast<size_t>(got);
  }
  return FormatAgentNotificationId(bytes);
}

// The answer to a reading the extension answered (Mac readerResponse and
// readerFailure, AgentSpaceRouter+Reader.swift:164-224; its silence falls
// back to the Distiller). The extension's words are not in
// the closed table: internal with the word as the reason, as Windows folds
// a reason it does not know (PhiErrorCodeForReason,
// phi_verb_registry.cc:174-190); unknown_target is invalid_payload (:70).
AgentVerbResult ReaderAnswer(const ReaderExtraction& result,
                             bool document,
                             bool include_html) {
  switch (result.outcome) {
    case ReaderExtraction::Outcome::kSilent:
      // Not answered here: AgentSpacesUi::OnArticle falls back.
      return AgentVerbResult::FailWithReason(AgentErrorCode::kInternal,
                                             "extraction_failed");
    case ReaderExtraction::Outcome::kError: {
      if (result.error == "unknown_target") {
        return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                               result.error);
      }
      AgentVerbResult failure = AgentVerbResult::FailWithReason(
          AgentErrorCode::kInternal, result.error);
      // Mac decodes no other field of the extension's answer
      // (ReaderExtensionBridge.swift:216-224) but this one.
      if (result.error == "below_coverage_floor") {
        failure.fields_json = ReaderBestCoverageJson(result.extra_json);
      }
      return failure;
    }
    case ReaderExtraction::Outcome::kArticle:
      break;
  }
  const std::optional<std::string> fields =
      document ? ReaderDocumentAnswerJson(result.article_json)
               : ReaderArticleAnswerJson(result.article_json, result.rule_host,
                                         include_html);
  return fields ? AgentVerbResult::Ok(*fields)
                : AgentVerbResult::FailWithReason(AgentErrorCode::kInternal,
                                                  "extraction_failed");
}

// The answer to a reading the Distiller answered: its
// article, or its word as the extension's words are answered (internal with
// the word as the reason); a page it was not given is unknown_target
// (Windows phi_verbs_lifecycle.cc:780-782); a limit, timeout (Windows
// phi_control_dispatcher.cc:585-610).
AgentVerbResult DistilledAnswer(const Distilled& result,
                                bool document,
                                bool include_html) {
  switch (result.outcome) {
    case Distilled::Outcome::kNotStarted:
      return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                             "unknown_target");
    case Distilled::Outcome::kTimedOut:
      return AgentVerbResult::Fail(AgentErrorCode::kTimeout);
    case Distilled::Outcome::kAnswered:
      break;
  }
  const DistilledArticle article = ReadDistilledArticle(result.json);
  if (!article.ok) {
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInternal,
                                           article.error);
  }
  return AgentVerbResult::Ok(
      document ? DistilledDocumentAnswerJson(article)
               : DistilledArticleAnswerJson(article, include_html));
}

}  // namespace

AgentSpacesUi::AgentSpacesUi(ShellFeatureHost& host) : host_(host) {}
AgentSpacesUi::~AgentSpacesUi() {
  // The browser quits: no answer is owed. The images' downloads are
  // cancelled, before the fetchers they use may go.
  inlinings_.clear();
  // The Reader channel may outlive this: its callbacks must
  // never reach it.
  for (const auto& [serial, reading] : readings_) {
    if (browsers_ && !reading.request.empty()) {
      browsers_->AbandonArticle(reading.request);
    }
  }
}

void AgentSpacesUi::set_browsers(AgentBrowsers* browsers) {
  if (browsers != browsers_) {
    inlinings_.clear();
  }
  browsers_ = browsers;
}

int64_t AgentSpacesUi::Now() const {
  return host_.SteadyNowMs();
}

AgentClaim AgentSpacesUi::Claim(uint64_t token) {
  if (pending_.count(token) != 0) {
    return AgentClaim::kWanted;
  }
  auto it = std::find(forgotten_.begin(), forgotten_.end(), token);
  if (it != forgotten_.end()) {
    forgotten_.erase(it);
    return AgentClaim::kForgotten;
  }
  return AgentClaim::kNone;
}

void AgentSpacesUi::OnBrowserHosted(uint64_t token,
                                    int64_t window,
                                    bool hosted) {
  auto it = pending_.find(token);
  if (it == pending_.end()) {
    return;
  }
  if (hosted) {
    it->second.window = window;
    return;
  }
  // No Phi window could take it (the controller closes it): the task fails
  // as Mac's does without a slot (AgentSpaceManager.swift:807-812).
  Pending pending = std::move(it->second);
  pending_.erase(it);
  tasks_.Remove(pending.task_id);
  Publish();
  pending.reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
}

void AgentSpacesUi::OnBrowserCreated(int64_t window) {
  for (auto it = pending_.begin(); it != pending_.end(); ++it) {
    if (it->second.window != window) {
      continue;
    }
    Pending pending = std::move(it->second);
    pending_.erase(it);
    tasks_.Bind(pending.task_id, window);
    // The scope first: the agent's sessions see the Browser before the
    // answer that names it reaches them.
    Publish();
    // Agent Autoview may surface it (Mac AgentSpaceManager.swift:788, :941).
    NotifyRunState(true);
    // The Browser gets its first tab after this announcement returns
    // (linux_shell_controller.cc, the sign-in Browser's same wait): the
    // answer goes from a later task.
    answers_[pending.task_id] = std::move(pending.reply);
    if (!answers_posted_) {
      answers_posted_ = true;
      host_.PostTask(&AgentSpacesUi::RunAnswers, this, 0);
    }
    return;
  }
}

void AgentSpacesUi::OnBrowserClosed(int64_t window) {
  // Its last page closed, its host window closed, sign-out: the task ends
  // with it, as Mac's ends with its Space (spaceWasDeleted,
  // AgentSpaceManager.swift:1450-1465). A Browser closed for a task that
  // ended first is no task's any more.
  const AgentTask* task = tasks_.FindByWindow(window);
  if (!task) {
    return;
  }
  tasks_.Remove(task->task_id);
  Publish();
  NotifyRunState(true);  // Mac :1464.
  // Its documents' downloads stop; each is answered with the
  // images it has (the agent may still be there to take it).
  std::vector<uint64_t> stopping;
  for (const auto& [serial, inlining] : inlinings_) {
    if (inlining.window == window) {
      stopping.push_back(serial);
    }
  }
  for (const uint64_t serial : stopping) {
    const auto it = inlinings_.find(serial);
    if (it != inlinings_.end()) {
      it->second.inliner->Stop();
    }
  }
  ArmReaderClock();
}

std::vector<AgentPip> AgentSpacesUi::Pips() const {
  std::vector<AgentTask> tasks = tasks_.All();
  // "agentspace-N" counts up: a shorter id began earlier.
  std::sort(tasks.begin(), tasks.end(),
            [](const AgentTask& a, const AgentTask& b) {
              return a.space_id.size() != b.space_id.size()
                         ? a.space_id.size() < b.space_id.size()
                         : a.space_id < b.space_id;
            });
  std::vector<AgentPip> pips;
  for (const AgentTask& task : tasks) {
    if (task.window == 0) {
      continue;
    }
    AgentPip pip;
    pip.space_id = task.space_id;
    // Mac AgentSpaceManager.swift:313-325, :711-718.
    pip.name = task.persistent ? task.task_id
                               : "R" + base::NumberToString(task.number);
    pip.color = task.persistent ? "#5856D6" : "#8E8E93";
    pip.badge = AgentBadge(task);
    if (!task.finished) {
      pip.agent_image = LabelForAgent(task.agent_name).image;
    }
    pip.profile_id = task.profile_id;
    pip.window = task.window;
    pip.number = task.number;
    pip.running = task.status == "running";
    pip.user_holds = task.ownership == AgentOwnership::kUser;
    pip.agent_controls =
        task.ownership == AgentOwnership::kAgent && !task.finished;
    pip.pill = PillForTask(task);
    pip.finished = task.finished;
    pip.handoff_serial = task.handoff_serial;
    pip.handoff_message = task.handoff_message;
    pips.push_back(std::move(pip));
  }
  return pips;
}

void AgentSpacesUi::OnSpaceShown(const std::string& space_id) {
  for (const AgentTask& task : tasks_.All()) {
    if (task.space_id == space_id) {
      tasks_.MarkSeen(task.task_id);
      NotifyPipsChanged();
      return;
    }
  }
}

void AgentSpacesUi::NotifyPipsChanged() {
  host_.AgentSpacesChanged();
}

void AgentSpacesUi::NotifyRunState(bool settle) {
  host_.AgentRunStateChanged(settle);
}

void AgentSpacesUi::RunAgentVerb(const AgentPrincipal& principal,
                                 const std::string& type,
                                 const std::string& payload_json,
                                 Reply reply) {
  if (type == "agentSpace.list") {
    reply(AgentVerbResult::Ok(
        AgentTaskListJson(tasks_.TasksOf(principal.capability_id), Now())));
    return;
  }
  if (type == "agentSpace.create") {
    Create(principal, payload_json, std::move(reply));
    return;
  }
  if (IsAgentUserSpaceReadVerb(type)) {
    // App-level, of no task (Mac registerUserSpaceManaged).
    std::string named;
    const AgentVerbResult result = RunAgentUserSpaceReadVerb(
        type, payload_json, browsers_ ? browsers_->Preferences() : nullptr,
        user_spaces_, &named);
    NameSpace(principal.capability_id, named);
    reply(result);
    return;
  }
  if (type == "notification.show") {
    ShowNotification(principal, payload_json, reply);
    return;
  }
  if (IsAgentSpaceManagementVerb(type)) {
    reply(RunAgentSpaceManagementVerb(
        space_management_, browsers_ ? browsers_->Preferences() : nullptr, type,
        payload_json));
    return;
  }
  if (IsAgentProfileVerb(type)) {
    // A create answers once the framework has made the profile.
    RunAgentProfileVerb(browsers_ ? browsers_->Preferences() : nullptr,
                        agent_profiles_, type, payload_json, reply);
    return;
  }
  if (type.rfind(kUrlRuleVerbs, 0) == 0) {
    reply(RunAgentUrlRuleVerb(browsers_ ? browsers_->Preferences() : nullptr,
                              url_rules_, type, payload_json));
    return;
  }
  if (IsAgentBookmarkVerb(type)) {  // See agent_bookmarks.h.
    std::string resolved;
    const AgentVerbResult result =
        RunAgentBookmarkVerb(browsers_ ? browsers_->Preferences() : nullptr,
                             bookmarks_, type, payload_json, &resolved);
    NameSpace(principal.capability_id, resolved);
    reply(result);
    return;
  }
  if (type.rfind(kPinnedTabVerbs, 0) == 0) {
    reply(RunAgentPinnedTabVerb(browsers_ ? browsers_->Preferences() : nullptr,
                                pinned_tabs_, type, payload_json));
    return;
  }
  if (type == "agentSpace.listProfiles") {
    // No task needed, nothing kept alive (Windows kScopeNone,
    // phi_verb_registry.cc:1230-1232).
    reply(AgentVerbResult::Ok(
        browsers_ ? AgentProfileListJson(browsers_->Profiles(),
                                         browsers_->DisallowedProfiles())
                  : AgentProfileListJson({}, {})));
    return;
  }
  if (type == "agentSpace.resolveTabIds") {
    reply(ResolveTabIds(principal, payload_json));
    return;
  }
  if (type == "agentSpace.getJavaScriptDialogState" ||
      type == "agentSpace.handleJavaScriptDialog") {
    reply(DialogVerb(principal, type, payload_json));
    return;
  }
  if (type.rfind(kTabGroupVerbs, 0) == 0) {
    reply(TabGroupVerb(principal, type, payload_json));
    return;
  }
  if (type.rfind(kSplitViewVerbs, 0) == 0) {
    reply(SplitViewVerb(principal, type, payload_json));
    return;
  }
  if (type.rfind(kDownloadVerbs, 0) == 0) {
    reply(DownloadVerb(principal, type, payload_json));
    return;
  }
  if (type == "agentSpace.cursor" || type == "agentSpace.effect") {
    reply(CursorVerb(principal, type, payload_json));
    return;
  }
  if (type == "agentSpace.captureWindow") {
    CaptureWindow(principal, payload_json, std::move(reply));
    return;
  }
  if (type == "agentSpace.readerArticle" ||
      type == "agentSpace.readerDocument") {
    ReaderVerb(principal, type, payload_json, std::move(reply));
    return;
  }
  if (user_space_open_ && AgentUserSpaceOpen::Handles(type)) {
    user_space_open_->Run(principal, type, payload_json, reply);
    return;
  }
  const AgentTaskPayload payload = ReadAgentTaskPayload(payload_json);
  if (!payload.valid) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload));
    return;
  }
  const AgentTask* task =
      tasks_.FindOwned(principal.capability_id, payload.task_id);
  if (type == "agentSpace.getOwnership") {
    // Mac AgentSpaceRouter.swift:532-547: another driver's task, or an
    // unknown one, has no owner the caller may learn of.
    const char* owner = !task                                      ? "none"
                        : task->ownership == AgentOwnership::kUser ? "user"
                                                                   : "agent";
    if (task) {
      tasks_.Touch(payload.task_id, Now());
    }
    reply(
        AgentVerbResult::Ok(WriteJson(base::DictValue().Set("owner", owner))));
    return;
  }
  // The payload is checked whole before the task is looked at (Mac's
  // order: each handler's guards come before callerMayControl).
  if ((type == "agentSpace.log" && !payload.has_log_line) ||
      (type == "agentSpace.openTab" && payload.url.value_or("").empty())) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload));
    return;
  }
  // Another capability's task answers as an unknown one (Mac
  // AgentSpaceRouter.swift:52-57, callerMayControl).
  if (!task) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kUnknownTask));
    return;
  }
  if (type == "agentSpace.panelSize") {
    // Scoped to the caller's task as Windows's row is (kTask,
    // phi_verbs_lifecycle.cc:554-565); Mac's takes a windowId and is not
    // scoped (AgentSpaceRouter.swift:502-531).
    reply(PanelSize(*task));
    return;
  }
  // Every control message of the caller's task keeps it alive (Mac
  // callerMayControl, :59-64), but a log line marked touch:false (Mac
  // :390-392). panelSize above is none (Mac :514-531 does not pass
  // callerMayControl).
  if (type != "agentSpace.log" || payload.touch) {
    tasks_.Touch(payload.task_id, Now());
  }
  if (type == "agentSpace.ping") {
    tasks_.Ping(payload.task_id, payload.ttl_seconds, Now());
    reply(AgentVerbResult::Ok());
    return;
  }
  if (type == "agentSpace.complete") {
    Complete(payload.task_id, payload.keep,
             payload.status.value_or("success") == "success",
             payload.message.value_or(""));
    reply(AgentVerbResult::Ok());
    return;
  }
  if (type == "agentSpace.handoff") {
    // Mac handleHandoff (AgentSpaceRouter.swift:548-561): the user's, as
    // the pill's Take control; the message is the prompt's.
    tasks_.SetHandoff(payload.task_id, payload.message.value_or(""));
    SetControl(payload.task_id, AgentOwnership::kUser);
    // The user may hold control already: the card is still owed, and
    // SetControl then tells nobody.
    NotifyPipsChanged();
    reply(AgentVerbResult::Ok());
    return;
  }
  if (type == "agentSpace.takeover") {
    // Mac resumeAgentControl (AgentSpaceManager.swift:1153-1171; Windows
    // VerbAgentTakeover, phi_verbs_lifecycle.cc:380-391): no check of the
    // user's go-ahead, which the agent's own client keeps; from the user, a
    // fresh driving round; already the agent's, nothing.
    if (task->ownership == AgentOwnership::kUser) {
      SetControl(payload.task_id, AgentOwnership::kAgent,
                 AgentTasks::kDefaultTtlSeconds);
    }
    reply(AgentVerbResult::Ok());
    return;
  }
  if (type == "agentSpace.setState") {
    // Mac :310-329; the pill and the pip that show it are not built yet.
    tasks_.SetState(payload.task_id,
                    payload.caption ? &*payload.caption : nullptr,
                    payload.state ? &*payload.state : nullptr, Now());
    NotifyPipsChanged();
    // Mac's setRunState (AgentSpaceManager.swift:1341-1370) evaluates Agent
    // Autoview at once, for "running" and "idle" and never for a finished
    // task; a caption alone is none (AgentSpaceRouter.swift:310-329).
    if (payload.state &&
        (*payload.state == "running" || *payload.state == "idle")) {
      const AgentTask* now = tasks_.Find(payload.task_id);
      if (now && now->status != "completed" && now->status != "failed") {
        NotifyRunState(false);
      }
    }
    reply(AgentVerbResult::Ok());
    return;
  }
  if (type == "agentSpace.markError") {
    // Mac :474-483: the message defaults to "error".
    tasks_.MarkError(payload.task_id, payload.message.value_or("error"));
    NotifyPipsChanged();
    reply(AgentVerbResult::Ok());
    return;
  }
  if (type == "agentSpace.openTab") {
    // Mac :588-590: a task whose Browser has not come is unknown here.
    const int64_t window = task->window;
    if (window == 0) {
      reply(AgentVerbResult::Fail(AgentErrorCode::kUnknownTask));
      return;
    }
    reply(OpenBackgroundTab(window, payload.url.value_or("")));
    return;
  }
  if (type == "agentSpace.readUserMessages") {
    // Linux has no console the user types into (Mac :454-472).
    reply(AgentVerbResult::Ok(
        WriteJson(base::DictValue().Set("messages", base::ListValue()))));
    return;
  }
  if (type == "agentSpace.log") {
    // Checked and dropped: Linux keeps no transcript (Windows
    // phi_verbs_lifecycle.cc:413-467).
    reply(AgentVerbResult::Ok());
    return;
  }
  reply(AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb));
}

AgentVerbResult AgentSpacesUi::CursorVerb(const AgentPrincipal& principal,
                                          const std::string& type,
                                          const std::string& payload_json) {
  // Mac handleCursor and handleEffect (AgentSpaceRouter.swift:331-372): the
  // payload is checked whole first, then the caller's own task; both
  // renew the keep-alive as every callerMayControl does, and answer ok
  // whether or not anything is drawn.
  const bool cursor = type == "agentSpace.cursor";
  const AgentCursorPayload at =
      cursor ? ReadAgentCursorPayload(payload_json) : AgentCursorPayload();
  const AgentEffectPayload effect =
      cursor ? AgentEffectPayload() : ReadAgentEffectPayload(payload_json);
  if (cursor ? !at.valid : !effect.valid) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  const std::string& task_id = cursor ? at.task_id : effect.task_id;
  const AgentTask* task = tasks_.FindOwned(principal.capability_id, task_id);
  if (!task) {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownTask);
  }
  tasks_.Touch(task_id, Now());
  if (cursor) {
    tasks_.SetCursor(task_id, at.x, at.y);
    host_.AgentCursorMoved(task->space_id, at.x, at.y);
    return AgentVerbResult::Ok();
  }
  // A point-less effect is drawn at the task's cursor, and with none
  // nowhere (Mac WebContentViewController.swift:4176-4180).
  std::optional<std::pair<double, double>> where;
  if (effect.x && effect.y) {
    where = std::make_pair(*effect.x, *effect.y);
  } else {
    where = task->cursor;
  }
  if (where) {
    AgentEffectSpec spec;
    spec.kind = effect.kind;
    spec.x = where->first;
    spec.y = where->second;
    spec.w = effect.w;
    spec.h = effect.h;
    spec.dy = effect.dy;
    host_.AgentEffectPlayed(task->space_id, spec);
  }
  return AgentVerbResult::Ok();
}

const std::pair<double, double>* AgentSpacesUi::CursorOf(
    const std::string& space_id) const {
  const AgentTask* task = TaskOfSpace(space_id);
  return task && task->cursor ? &*task->cursor : nullptr;
}

AgentVerbResult AgentSpacesUi::ResolveTabIds(const AgentPrincipal& principal,
                                             const std::string& payload_json) {
  // Mac's is a DevTools command of the framework with no task and no scope
  // check (phi_agent_space_handler.cc:115-134); here, as Windows's row
  // (phi_verbs_lifecycle.cc:877-892), only a target the caller may see
  // resolves, by the same test as the dialog verbs. Nothing is kept alive.
  const std::optional<std::vector<std::string>> ids =
      ReadAgentTargetIdsPayload(payload_json);
  if (!ids) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  std::vector<AgentTargetRef> targets;
  for (const std::string& id : *ids) {
    targets.push_back({id, "page"});
  }
  // The scope of the page list and attach: the task windows and, while the
  // switch is on, the named Spaces (Windows TargetInScope,
  // phi_control_dispatcher.cc:1320-1325).
  const std::vector<bool> visible =
      TargetsIn(ScopeOf(principal.capability_id), targets);
  std::vector<int32_t> tab_ids(ids->size(), -1);
  for (size_t i = 0; i < ids->size() && i < visible.size(); ++i) {
    if (visible[i]) {
      tab_ids[i] = browsers_->TabOfTarget((*ids)[i]);
    }
  }
  return AgentVerbResult::Ok(AgentTabIdsJson(tab_ids));
}

std::optional<AgentVerbResult> AgentSpacesUi::LayoutWindow(
    const AgentPrincipal& principal,
    const std::optional<std::string>& space_id,
    std::optional<int64_t> window_id,
    const std::optional<std::string>& task_id,
    int64_t* window) {
  if (space_id) {
    // Mac :928-946: spaceId first, the switch (userSpaceOperationsRefusal),
    // then spaceWindow; no window answers space_not_open, or window_not_open
    // for a windowId. An agent or Incognito Space has no such window.
    const std::optional<AgentErrorCode> refusal =
        user_space_tabs_ ? user_space_tabs_->UserSpaceRefusal()
                         : std::optional<AgentErrorCode>(
                               AgentErrorCode::kUserSpaceOperationsDisabled);
    if (refusal) {
      return AgentVerbResult::Fail(*refusal);
    }
    if (!user_spaces_) {
      return AgentVerbResult::Fail(AgentErrorCode::kInternal);
    }
    const std::optional<int64_t> browser =
        AgentUserSpaceBrowser(*user_spaces_, *space_id, window_id);
    if (!browser) {
      return AgentVerbResult::Fail(window_id ? AgentErrorCode::kWindowNotOpen
                                             : AgentErrorCode::kSpaceNotOpen);
    }
    *window = *browser;
    // Windows' rows of the three families carry the Space as
    // their scope (phi_verb_registry.cc:1881-1982, kAny).
    NameSpace(principal.capability_id, *space_id);
    return std::nullopt;
  }
  // Mac :948-950: the caller's own task (its owner only, whoever holds
  // control: callerMayControl, which keeps it alive).
  if (!task_id) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  const AgentTask* task = tasks_.FindOwned(principal.capability_id, *task_id);
  if (!task) {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownTask);
  }
  *window = task->window;
  tasks_.Touch(*task_id, Now());
  if (*window == 0) {
    // Mac taskWindow (:814-820): a task with no Browser yet is unknown.
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownTask);
  }
  return std::nullopt;
}

AgentVerbResult AgentSpacesUi::TabGroupVerb(const AgentPrincipal& principal,
                                            const std::string& type,
                                            const std::string& payload_json) {
  // Mac withLayoutWindow and its seven handlers
  // (AgentSpaceRouter+Management.swift:918-1093), in Mac's order: the
  // verb's own fields, an unknown colour, the window (LayoutWindow), then
  // the group.
  const std::string verb = type.substr(sizeof(kTabGroupVerbs) - 1);
  const AgentTabGroupPayload payload = ReadAgentTabGroupPayload(payload_json);
  const bool takes_tabs =
      verb == "create" || verb == "addTabs" || verb == "removeTabs";
  const bool takes_token = verb == "update" || verb == "addTabs" ||
                           verb == "ungroup" || verb == "close";
  if (!payload.is_object ||
      (takes_tabs && (!payload.tab_ids || payload.tab_ids->empty())) ||
      (takes_token && !payload.token)) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  const std::vector<int32_t> tab_ids =
      payload.tab_ids.value_or(std::vector<int32_t>());
  if ((verb == "create" || verb == "update") && payload.color &&
      !IsGroupColorName(*payload.color)) {
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                           "unknown_color");
  }
  int64_t window = 0;
  if (std::optional<AgentVerbResult> refused =
          LayoutWindow(principal, payload.space_id, payload.window_id,
                       payload.task_id, &window)) {
    return *refused;
  }
  const bool user = payload.space_id.has_value();
  TabBackend* tabs = host_.Tabs();
  if (!tabs) {
    return AgentVerbResult::Fail(user ? AgentErrorCode::kInternal
                                      : AgentErrorCode::kUnknownTask);
  }
  // An unknown window reads as one with no tab and no group, as Mac's
  // missing BrowserState does (:906).
  TabsSnapshot snapshot;
  tabs->Snapshot(window, &snapshot);
  if (verb == "list") {
    return AgentVerbResult::Ok(AgentTabGroupListJson(GroupsOf(snapshot)));
  }
  if (takes_token && !FindGroupIn(snapshot, *payload.token)) {
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                           "unknown_group");
  }
  if (takes_tabs) {
    // Stricter than Mac, whose bridge is handed the ids for that window
    // (MR:932-941): any id that is not a tab of the target Browser refuses
    // the whole request, so no call reaches a tab of another window.
    for (int32_t id : tab_ids) {
      if (std::none_of(snapshot.items.begin(), snapshot.items.end(),
                       [id](const TabItem& tab) { return tab.id == id; })) {
        return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
      }
    }
  }
  // As Windows (phi_control_dispatcher.cc:1042-1050): a change of a
  // user's window runs inside the connection's drive context, so the
  // framework reports the tabs it touches as driven and refuses a tab the
  // user took back (phi_framework_api.h:1773-1811). A refused call is
  // answered as Windows answers it (PhiVerbOk(false): invalid_payload,
  // phi_verb_registry.cc:322-326); the task's path answers as Mac's
  // bridge, ok.
  std::optional<AgentDriveContext> drive;
  if (user) {
    drive.emplace(*user_space_tabs_, AgentDriveTag(principal));
  }
  bool done = true;
  if (verb == "create") {
    // The client's create takes no title or colour: they follow, in the
    // same task, before anyone can list the group.
    const std::string token = tabs->CreateTabGroupOf(window, tab_ids);
    if (token.empty()) {
      return AgentVerbResult::Fail(AgentErrorCode::kCreateFailed);
    }
    if (payload.title) {
      tabs->RenameTabGroup(window, token, *payload.title);
    }
    if (payload.color) {
      tabs->SetTabGroupColor(window, token, *payload.color);
    }
    return AgentVerbResult::Ok(AgentTabGroupTokenJson(token));
  }
  const std::string& group = payload.token.value_or("");
  if (verb == "update") {
    if (payload.title) {
      done &= tabs->RenameTabGroup(window, group, *payload.title);
    }
    if (payload.color) {
      done &= tabs->SetTabGroupColor(window, group, *payload.color);
    }
    if (payload.collapsed) {
      // The shared call refuses to collapse the group of every tab; Mac's
      // bridge opens a foreground tab first (tab_groups_proxy.cc:1359-1361),
      // as LinuxShellController::SetGroupCollapsed does for the user's
      // press: no collapse when the tab did not open.
      const bool every_tab = std::all_of(
          snapshot.items.begin(), snapshot.items.end(),
          [&group](const TabItem& tab) { return tab.group_id == group; });
      if (*payload.collapsed && every_tab && tabs->OpenTab(window, "") == 0) {
        return AgentVerbResult::Ok();
      }
      done &= tabs->SetTabGroupCollapsed(window, group, *payload.collapsed);
    }
  } else if (verb == "addTabs") {
    for (int32_t tab : tab_ids) {
      done &= tabs->AddTabToGroup(window, group, tab);
    }
  } else if (verb == "removeTabs") {
    for (int32_t tab : tab_ids) {
      done &= tabs->RemoveTabFromGroup(window, tab);
    }
  } else if (verb == "ungroup") {
    done = tabs->UngroupTabGroup(window, group);
  } else if (verb == "close") {
    // A group of every tab leaves the Browser in its placeholder and the
    // task running, as a Mac Space window. On a
    // user's window the group's tabs close too (Mac :1081-1093).
    done = tabs->CloseTabGroup(window, group);
  } else {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb);
  }
  if (user && !done) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  return AgentVerbResult::Ok();
}

AgentVerbResult AgentSpacesUi::SplitViewVerb(const AgentPrincipal& principal,
                                             const std::string& type,
                                             const std::string& payload_json) {
  // Mac's five handlers over withLayoutWindow
  // (AgentSpaceRouter+Management.swift:918-951, :1095-1209), in Mac's order:
  // the verb's own fields, the window (LayoutWindow), then the split.
  const std::string verb = type.substr(sizeof(kSplitViewVerbs) - 1);
  if (verb != "list" && verb != "create" && verb != "update" &&
      verb != "swap" && verb != "remove") {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb);
  }
  const AgentSplitPayload payload = ReadAgentSplitPayload(payload_json);
  if (!payload.is_object) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  std::vector<int32_t> tab_ids =
      payload.tab_ids.value_or(std::vector<int32_t>());
  if (verb == "create") {
    // Two to four ids, none twice, a known layout (Mac :1070-1081).
    std::vector<int32_t> sorted = tab_ids;
    std::sort(sorted.begin(), sorted.end());
    if (sorted.size() < 2 || sorted.size() > 4 ||
        std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end() ||
        (payload.layout && !IsSplitLayoutName(*payload.layout))) {
      return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
    }
    // Two panes for now; wider splits come with the split view's own.
    if (tab_ids.size() > 2) {
      return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                             "wider_split_not_supported");
    }
  } else if (verb != "list" &&
             (!payload.split_id || (verb == "update" && payload.layout &&
                                    !IsSplitLayoutName(*payload.layout)))) {
    // A splitId; a layout given must be known (Mac :1097-1104).
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  int64_t window = 0;
  if (std::optional<AgentVerbResult> refused =
          LayoutWindow(principal, payload.space_id, payload.window_id,
                       payload.task_id, &window)) {
    return *refused;
  }
  const bool user = payload.space_id.has_value();
  TabBackend* tabs = host_.Tabs();
  if (!tabs) {
    return AgentVerbResult::Fail(user ? AgentErrorCode::kInternal
                                      : AgentErrorCode::kUnknownTask);
  }
  // A Browser the framework does not know is Mac's missing BrowserState:
  // no split to list or name, window_unavailable for a create (:1046,
  // :1084, :1105).
  TabsSnapshot snapshot;
  const bool known = tabs->Snapshot(window, &snapshot);
  const std::vector<AgentSplitEntry> splits = SplitsOf(snapshot);
  if (verb == "list") {
    return AgentVerbResult::Ok(AgentSplitListJson(splits));
  }
  // As TabGroupVerb: a change of a user's window inside the drive
  // context; a refused call is invalid_payload there (Windows), ok on the
  // task's path (Mac).
  std::optional<AgentDriveContext> drive;
  if (verb == "create") {
    if (!known) {
      return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                             "window_unavailable");
    }
    return CreateSplitOf(*tabs, window, snapshot, tab_ids[0], tab_ids[1],
                         payload.layout.value_or("") == "horizontal",
                         user ? std::function<void(bool)>([&](bool begin) {
                           if (begin) {
                             drive.emplace(*user_space_tabs_,
                                           AgentDriveTag(principal));
                           } else {
                             drive.reset();
                           }
                         })
                              : std::function<void(bool)>());
  }
  const std::string& id = payload.split_id.value_or("");
  const auto split = std::find_if(
      splits.begin(), splits.end(),
      [&id](const AgentSplitEntry& s) { return s.split_id == id; });
  if (split == splits.end()) {
    return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                           "unknown_split");
  }
  if (user) {
    drive.emplace(*user_space_tabs_, AgentDriveTag(principal));
  }
  bool done = true;
  if (verb == "swap") {
    done = tabs->ReverseSplit(window, id);
  } else if (verb == "remove") {
    done = tabs->RemoveSplit(window, id);
  } else {
    // update (Mac :1106-1121): fractions win over ratio, then the layout.
    // A pair's shares are its ratio (the shared call's UpdateSplitView).
    std::optional<double> ratio;
    if (payload.fractions) {
      if (payload.fractions->size() != split->tab_ids.size()) {
        return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                               "fraction_count_mismatch");
      }
      // A wider split's shares would need UpdateSplitFractions; the client
      // makes none and takes none here.
      if (split->tab_ids.size() == 2) {
        ratio = NormalizedFractions(*payload.fractions)[0];
      }
    } else if (payload.ratio) {
      if (split->tab_ids.size() != 2) {
        return AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                               "ratio_requires_pair");
      }
      // Mac updateSplitRatio clamps (BrowserState+Split.swift:1044-1055).
      ratio = std::clamp(*payload.ratio, 0.0, 1.0);
    }
    if (ratio) {
      done &= tabs->SetSplitRatio(window, id, *ratio);
    }
    if (payload.layout) {
      done &= tabs->SetSplitLayout(window, id, *payload.layout == "horizontal");
    }
  }
  if (user && !done) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  return AgentVerbResult::Ok();
}

AgentVerbResult AgentSpacesUi::DownloadVerb(const AgentPrincipal& principal,
                                            const std::string& type,
                                            const std::string& payload_json) {
  // Mac's six handlers over withLayoutWindow
  // (AgentSpaceRouter+Management.swift:1589-1665, :923-951), in Mac's
  // order: the guid (get and the actions), then the window (LayoutWindow:
  // the user's Space behind the switch, or the agent's own task). A
  // download is not a tab: no drive context on a user's window (Windows'
  // rows are kVerbPlain, phi_verb_registry.cc:1948-1982; the framework
  // gates no download call, phi_framework_api.h:1773-1811).
  const std::string verb = type.substr(sizeof(kDownloadVerbs) - 1);
  const bool action =
      std::find(std::begin(kDownloadActions), std::end(kDownloadActions),
                verb) != std::end(kDownloadActions);
  if (!action && verb != "list" && verb != "get") {
    return AgentVerbResult::Fail(AgentErrorCode::kUnknownVerb);
  }
  const AgentDownloadPayload payload = ReadAgentDownloadPayload(payload_json);
  if (!payload.is_object || (verb != "list" && !payload.guid)) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  int64_t window = 0;
  if (std::optional<AgentVerbResult> refused =
          LayoutWindow(principal, payload.space_id, payload.window_id,
                       payload.task_id, &window)) {
    return *refused;
  }
  if (!browsers_) {
    return AgentVerbResult::Fail(payload.space_id
                                     ? AgentErrorCode::kInternal
                                     : AgentErrorCode::kUnknownTask);
  }
  const std::string guid = payload.guid.value_or("");
  if (action) {
    // Echoed at once, whether or not there is such a download: Mac does not
    // ask (:1537-1543).
    browsers_->DownloadActionByGuid(window, guid, verb);
    return AgentVerbResult::Ok(AgentDownloadGuidJson(guid));
  }
  // The profile's downloads (every Space of that profile shares them), the
  // framework's newest-first order (:1546-1560).
  const std::string rows = browsers_->DownloadsJson(window);
  if (verb == "list") {
    return AgentVerbResult::Ok(AgentDownloadListJson(rows));
  }
  const std::optional<std::string> row = AgentDownloadJson(rows, guid);
  return row ? AgentVerbResult::Ok(*row)
             : AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                               "unknown_download");
}

AgentVerbResult AgentSpacesUi::DialogVerb(const AgentPrincipal& principal,
                                          const std::string& type,
                                          const std::string& payload_json) {
  // Mac serves the same two commands inside its DevTools server, with no
  // task and no keep-alive (framework phi_agent_space_handler.cc:136-213).
  // They name a target, not a task: Windows's rows are kScopeNone
  // (phi_verb_registry.cc:1309-1316) and keep nothing alive.
  const AgentDialogPayload payload = ReadAgentDialogPayload(payload_json);
  if (!payload.valid) {
    return AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload);
  }
  // Windows says scope_not_allowed for a target outside the caller's
  // windows (phi_control_dispatcher.cc:1450-1458, before the handler);
  // here it is the unknown one, so that nothing about the user's pages or
  // another agent's is revealed. The test is the page list's
  // and attach's over the same scope, the named Spaces included
  // (Windows TargetInScope, :1320-1325).
  const std::vector<bool> visible = TargetsIn(ScopeOf(principal.capability_id),
                                              {{payload.target_id, "page"}});
  AgentVerbResult unknown = AgentVerbResult::FailWithReason(
      AgentErrorCode::kInvalidPayload, "unknown_target");
  if (!browsers_ || visible.size() != 1 || !visible[0]) {
    return unknown;
  }
  if (type == "agentSpace.getJavaScriptDialogState") {
    // Windows phi_verbs_lifecycle.cc:894-918.
    const std::optional<std::string> state = AgentDialogStateJson(
        browsers_->JavaScriptDialogState(payload.target_id));
    return state ? AgentVerbResult::Ok(*state) : unknown;
  }
  // :920-933.
  bool handled = false;
  if (!browsers_->HandleJavaScriptDialog(payload.target_id, payload.accept,
                                         payload.prompt_text, &handled)) {
    return unknown;
  }
  return AgentVerbResult::Ok(AgentDialogHandledJson(handled));
}

void AgentSpacesUi::CaptureWindow(const AgentPrincipal& principal,
                                  const std::string& payload_json,
                                  Reply reply) {
  const AgentCapturePayload payload = ReadAgentCapturePayload(payload_json);
  // Choosing where Phi writes is the host's capability, which no agent
  // holds here: Windows refuses it at the gate, before the handler
  // (phi_control_dispatcher.cc:1027-1029, test_rig_only :636-644).
  if (payload.has_out_path) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kTestRigOnly));
    return;
  }
  // Mac AgentSpaceRouter+Capture.swift:22-26 (without outPath, Windows's
  // shape, which the skill sends: helpers.mjs:3968-3969).
  if (!payload.is_object || !payload.task_id) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload));
    return;
  }
  // The caller's own task, NOT kept alive (Mac :28-29 touchKeepAlive:
  // false); one with no Browser yet is unknown too (:34-37).
  const AgentTask* task =
      tasks_.FindOwned(principal.capability_id, *payload.task_id);
  if (!task || task->window == 0 || !browsers_) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kUnknownTask));
    return;
  }
  const int64_t window = task->window;
  const phi_framework::ShellId shell = host_.ShellOfBrowser(window);
  if (shell == 0 || !host_.HasWindow(shell)) {
    // Mac :38-41; Windows folds the reason into window_not_open
    // (phi_verb_registry.cc:84).
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kWindowNotOpen,
                                          "no_window"));
    return;
  }
  // Each capture holds a few full-size pictures: a bounded number at once
  // (Linux's own; Mac and Windows answer on their UI thread, one at a time).
  if (captures_.size() >= kMaxCaptures) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kBusy));
    return;
  }
  const OverlayRect area = host_.Overlay().ContentArea(shell);
  PendingCapture pending;
  pending.task_id = *payload.task_id;
  pending.space_id = task->space_id;
  pending.window = window;
  pending.shell = shell;
  // The shell page shows the agent's Space only while its window
  // presents it; otherwise its sidebar is the user's.
  pending.watched = host_.PresentedBrowser(shell) == window;
  pending.content = {area.x, area.y, area.width, area.height};
  pending.page = PageArea(window, pending.content);
  pending.web_path = payload.web_path.value_or("");
  pending.deadline_ms = Now() + kCaptureTimeoutMs;
  pending.work = std::make_shared<CaptureWork>();
  pending.reply = std::move(reply);
  const uint64_t request = next_capture_++;
  // The discovery document may not be asked for on the UI thread
  // (phi_framework_api.h, DevToolsDiscoveryJson).
  browsers_->RunOffUiThread([work = pending.work, browsers = browsers_] {
    std::vector<std::string> targets = browsers->DiscoverShellPages();
    const std::lock_guard<std::mutex> lock(work->mutex);
    work->targets = std::move(targets);
    work->done = true;
  });
  captures_[request] = std::move(pending);
  ArmCapturePoll();
}

void AgentSpacesUi::ReaderVerb(const AgentPrincipal& principal,
                               const std::string& type,
                               const std::string& payload_json,
                               Reply reply) {
  // Mac handleReaderArticle / handleReaderDocument
  // (AgentSpaceRouter+Reader.swift:30-128): the payload, the caller's own
  // task, NOT kept alive (touchKeepAlive: false, :40-41), whoever holds
  // control (reading is passive, :38-39).
  const AgentReaderPayload payload = ReadAgentReaderPayload(payload_json);
  if (!payload.valid) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload));
    return;
  }
  const AgentTask* task =
      tasks_.FindOwned(principal.capability_id, payload.task_id);
  // readerTab (:137-160): a task whose window is not there is unknown.
  TabBackend* tabs = host_.Tabs();
  TabsSnapshot snapshot;
  if (!task || task->window == 0 || !browsers_ || !tabs ||
      !tabs->Snapshot(task->window, &snapshot)) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kUnknownTask));
    return;
  }
  // The target among the tabs of the task's OWN window (:154-159), else
  // its active tab (:146-151): never a page of another task or of the user
  // (the framework would read any page of the process).
  const int32_t wanted = payload.target_id.empty()
                             ? -1
                             : browsers_->TabOfTarget(payload.target_id);
  int32_t tab = -1;
  for (const TabItem& item : snapshot.items) {
    if (payload.target_id.empty() ? item.active : item.id == wanted) {
      tab = item.id;
    }
  }
  if (tab < 0) {
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                          "unknown_target"));
    return;
  }
  const uint64_t serial = next_reading_++;
  PendingReading& pending = readings_[serial];
  pending.document = type == "agentSpace.readerDocument";
  pending.include_html = payload.include_html;
  pending.inline_images = payload.inline_images;
  pending.reply = std::move(reply);
  pending.deadline_ms = Now() + (pending.document ? kReaderDocumentLimitMs
                                                  : kReaderArticleLimitMs);
  pending.window = task->window;
  pending.tab = tab;
  pending.target_id = payload.target_id;
  const std::string request = browsers_->RequestArticle(
      tab, task->window, [this, serial](const ReaderExtraction& result) {
        OnArticle(serial, result);
      });
  const auto it = readings_.find(serial);
  if (it != readings_.end() && it->second.job == 0) {
    it->second.request = request;
  }
  ArmReaderClock();
}

void AgentSpacesUi::OnArticle(uint64_t reading,
                              const ReaderExtraction& result) {
  const auto it = readings_.find(reading);
  if (it == readings_.end()) {
    return;
  }
  if (result.outcome == ReaderExtraction::Outcome::kSilent) {
    FallBackToDistiller(reading);
    return;
  }
  PendingReading pending = std::move(it->second);
  readings_.erase(it);
  if (pending.document && pending.inline_images &&
      result.outcome == ReaderExtraction::Outcome::kArticle) {
    std::optional<ReaderDocumentParts> parts =
        ReadReaderDocumentParts(result.article_json);
    if (parts) {
      InlineImages(reading, std::move(pending.reply), pending.window,
                   pending.tab, pending.deadline_ms, std::move(*parts));
      return;
    }
  }
  pending.reply(ReaderAnswer(result, pending.document, pending.include_html));
}

void AgentSpacesUi::FallBackToDistiller(uint64_t reading) {
  const auto it = readings_.find(reading);
  if (it == readings_.end()) {
    return;
  }
  it->second.request.clear();
  it->second.job = distiller_.Add(
      [this, reading](int request_id) {
        return StartDistilling(reading, request_id);
      },
      [this, reading](const Distilled& result) {
        OnDistilled(reading, result);
      });
  ArmReaderTurn();
}

bool AgentSpacesUi::StartDistilling(uint64_t reading, int request_id) {
  const auto it = readings_.find(reading);
  TabBackend* tabs = host_.Tabs();
  TabsSnapshot snapshot;
  if (it == readings_.end() || !browsers_ || !tabs ||
      !tabs->Snapshot(it->second.window, &snapshot)) {
    return false;
  }
  // The same page as when the reading came: the target is still that tab
  // of the task's Browser, or (none given) that tab is still its active
  // one. The framework would read the active tab in place of a target it
  // does not find (phi_framework_impl.cc:2911-2916).
  const PendingReading& pending = it->second;
  const bool given = !pending.target_id.empty();
  if (given && browsers_->TabOfTarget(pending.target_id) != pending.tab) {
    return false;
  }
  const bool there =
      std::any_of(snapshot.items.begin(), snapshot.items.end(),
                  [&pending, given](const TabItem& item) {
                    return item.id == pending.tab && (given || item.active);
                  });
  return there && browsers_->StartReaderExtraction(
                      pending.window, pending.target_id, request_id);
}

void AgentSpacesUi::OnDistilled(uint64_t reading, const Distilled& result) {
  const auto it = readings_.find(reading);
  if (it == readings_.end()) {
    return;
  }
  PendingReading pending = std::move(it->second);
  readings_.erase(it);
  if (pending.document && pending.inline_images &&
      result.outcome == Distilled::Outcome::kAnswered) {
    const DistilledArticle article = ReadDistilledArticle(result.json);
    if (article.ok) {
      InlineImages(reading, std::move(pending.reply), pending.window,
                   pending.tab, pending.deadline_ms,
                   DistilledDocumentParts(article));
      return;
    }
  }
  pending.reply(
      DistilledAnswer(result, pending.document, pending.include_html));
}

void AgentSpacesUi::InlineImages(uint64_t reading,
                                 Reply reply,
                                 int64_t window,
                                 int32_t tab,
                                 int64_t deadline_ms,
                                 ReaderDocumentParts parts) {
  // The whole answer's limit counts from the request's arrival: the
  // extension, the Distiller's queue and the downloads.
  ReaderImageFetcher* fetcher = browsers_ && browsers_->ImageFetcher()
                                    ? browsers_->ImageFetcher()
                                    : &no_images_;
  PendingInlining& inlining = inlinings_[reading];
  inlining.reply = std::move(reply);
  inlining.window = window;
  std::string document = std::move(parts.document);
  inlining.parts = std::move(parts);
  inlining.inliner = std::make_unique<ReaderImageInliner>(
      *fetcher, std::move(document), deadline_ms, [this] { return Now(); },
      // Nothing more is fetched once the page that was read is gone from
      // the task's Browser.
      [this, window, tab] {
        TabBackend* tabs = host_.Tabs();
        TabsSnapshot snapshot;
        return tabs && tabs->Snapshot(window, &snapshot) &&
               std::any_of(
                   snapshot.items.begin(), snapshot.items.end(),
                   [tab](const TabItem& item) { return item.id == tab; });
      },
      [this, reading](std::string html) {
        OnInlined(reading, std::move(html));
      });
  // May be answered (and forgotten) before Start returns.
  ReaderImageInliner* started = inlining.inliner.get();
  started->Start();
  ArmReaderClock();
}

void AgentSpacesUi::OnInlined(uint64_t reading, std::string document) {
  const auto it = inlinings_.find(reading);
  if (it == inlinings_.end()) {
    return;
  }
  PendingInlining inlining = std::move(it->second);
  inlinings_.erase(it);
  inlining.parts.document = std::move(document);
  inlining.reply(AgentVerbResult::Ok(ReaderDocumentFieldsJson(inlining.parts)));
  // `inlining.inliner` goes here: its `done` was its last act.
}

void AgentSpacesUi::OnReaderArticleExtracted(int request_id,
                                             const std::string& json) {
  distiller_.OnExtracted(request_id, json);
  ArmReaderTurn();
  ArmReaderClock();
}

void AgentSpacesUi::ArmReaderTurn() {
  if (reader_turn_posted_ || !distiller_.NeedsPump()) {
    return;
  }
  reader_turn_posted_ = true;
  host_.PostTask(&AgentSpacesUi::RunReaderTurn, this, 0);
}

// static
void AgentSpacesUi::RunReaderTurn(void* context) {
  auto* self = static_cast<AgentSpacesUi*>(context);
  self->reader_turn_posted_ = false;
  self->distiller_.Pump(self->Now());
  self->ArmReaderTurn();
  self->ArmReaderClock();
}

void AgentSpacesUi::ArmReaderClock() {
  std::optional<int64_t> next = distiller_.NextDeadline();
  for (const auto& [serial, reading] : readings_) {
    if (!next || reading.deadline_ms < *next) {
      next = reading.deadline_ms;
    }
  }
  for (const auto& [serial, inlining] : inlinings_) {
    const std::optional<int64_t> due = inlining.inliner->NextDeadline();
    if (due && (!next || *due < *next)) {
      next = due;
    }
  }
  if (!next || (!reader_wakes_.empty() && *reader_wakes_.begin() <= *next)) {
    return;
  }
  reader_wakes_.insert(*next);
  const int64_t delay = std::max<int64_t>(*next - Now(), 0);
  host_.PostTask(&AgentSpacesUi::RunReaderClock, this,
                 static_cast<int32_t>(std::min<int64_t>(
                     delay, std::numeric_limits<int32_t>::max())));
}

// static
void AgentSpacesUi::RunReaderClock(void* context) {
  auto* self = static_cast<AgentSpacesUi*>(context);
  if (!self->reader_wakes_.empty()) {
    self->reader_wakes_.erase(self->reader_wakes_.begin());
  }
  const int64_t now = self->Now();
  // The extraction under way first: its answer is its own.
  self->distiller_.Expire(now);
  // Then every reading over its whole limit, wherever it is.
  std::vector<uint64_t> due;
  for (const auto& [serial, reading] : self->readings_) {
    if (now >= reading.deadline_ms) {
      due.push_back(serial);
    }
  }
  for (const uint64_t serial : due) {
    const auto it = self->readings_.find(serial);
    if (it == self->readings_.end()) {
      continue;
    }
    PendingReading pending = std::move(it->second);
    self->readings_.erase(it);
    if (pending.job != 0) {
      // Waiting: it never starts; under way: the place stays taken.
      self->distiller_.Withdraw(pending.job);
    } else if (self->browsers_ && !pending.request.empty()) {
      self->browsers_->AbandonArticle(pending.request);
    }
    pending.reply(AgentVerbResult::Fail(AgentErrorCode::kTimeout));
  }
  // The images' limits; each document is answered at its
  // deadline with what it has.
  std::vector<uint64_t> inlining;
  inlining.reserve(self->inlinings_.size());
  for (const auto& [serial, entry] : self->inlinings_) {
    inlining.push_back(serial);
  }
  for (const uint64_t serial : inlining) {
    const auto it = self->inlinings_.find(serial);
    if (it != self->inlinings_.end()) {
      it->second.inliner->Advance();
    }
  }
  self->ArmReaderTurn();
  self->ArmReaderClock();
}

void AgentSpacesUi::OnShellPageRead(uint64_t request,
                                    const ShellPageReading& reading) {
  const auto it = captures_.find(request);
  if (it == captures_.end() || it->second.stage != CaptureStage::kReading) {
    return;  // Timed out.
  }
  PendingCapture& pending = it->second;
  if (!reading.found || !browsers_) {
    Reply reply = std::move(pending.reply);
    captures_.erase(it);
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInternal,
                                          "capture_failed"));
    return;
  }
  // The shell's pixels only when its window presented the task's Browser
  // both when the capture began and now, and the reader found its page
  // showing the agent's Space: the user's sidebar is never in a picture for
  // a Space the user does not watch; in doubt, the ground.
  const AgentTask* task = tasks_.Find(pending.task_id);
  const bool still_watched =
      task && task->window == pending.window &&
      host_.ShellOfBrowser(pending.window) == pending.shell &&
      host_.PresentedBrowser(pending.shell) == pending.window;
  WindowCaptureJob job;
  if (pending.watched && still_watched && !reading.ambiguous) {
    job.shell_png = reading.png;
  }
  job.css_width = reading.css_width;
  job.css_height = reading.css_height;
  job.scale = reading.scale;
  job.ground = reading.dark ? kShellGroundDark : kShellGroundLight;
  job.page = pending.page;
  job.web_path = pending.web_path;
  job.directory = browsers_->CaptureDirectory();
  job.owner = geteuid();
  pending.stage = CaptureStage::kComposing;
  // Reading the agent's file, decoding, composing and writing are not done
  // on the UI thread; the poll answers when they are.
  browsers_->RunOffUiThread([job = std::move(job), work = pending.work] {
    std::optional<std::string> path = RunWindowCapture(job);
    const std::lock_guard<std::mutex> lock(work->mutex);
    work->path = std::move(path);
    work->done = true;
  });
  ArmCapturePoll();
}

PictureRect AgentSpacesUi::PageArea(int64_t window,
                                    const PictureRect& content) {
  // In a split, the active pane's part of the content area: its rect among
  // the panes the framework lays out (TabContentBoundsById), whatever its
  // unit. A pane the framework cannot place: the whole area.
  TabBackend* tabs = host_.Tabs();
  TabsSnapshot snapshot;
  if (!tabs || !browsers_ || !tabs->Snapshot(window, &snapshot)) {
    return content;
  }
  const TabItem* active = nullptr;
  for (const TabItem& item : snapshot.items) {
    if (item.active) {
      active = &item;
    }
  }
  if (!active || active->split_id.empty()) {
    return content;
  }
  for (const TabSplit& split : snapshot.splits) {
    if (split.id != active->split_id ||
        std::find(split.tabs.begin(), split.tabs.end(), active->id) ==
            split.tabs.end()) {
      continue;
    }
    PictureRect panes;
    PictureRect own;
    bool first = true;
    for (const int32_t tab : split.tabs) {
      PictureRect bounds;
      if (!browsers_->TabContentBounds(window, tab, &bounds)) {
        return content;
      }
      panes = first ? bounds : UnionOf(panes, bounds);
      first = false;
      if (tab == active->id) {
        own = bounds;
      }
    }
    return first ? content : PaneInContent(content, own, panes);
  }
  return content;
}

void AgentSpacesUi::ArmCapturePoll() {
  if (capture_poll_armed_ || captures_.empty()) {
    return;
  }
  capture_poll_armed_ = true;
  host_.PostTask(&AgentSpacesUi::RunCapturePoll, this, kCapturePollMs);
}

// static
void AgentSpacesUi::RunCapturePoll(void* context) {
  auto* self = static_cast<AgentSpacesUi*>(context);
  self->capture_poll_armed_ = false;
  const int64_t now = self->Now();
  std::vector<uint64_t> requests;
  requests.reserve(self->captures_.size());
  for (const auto& [request, pending] : self->captures_) {
    requests.push_back(request);
  }
  for (const uint64_t request : requests) {
    // Looked up again each time: an answer may have changed the map.
    auto it = self->captures_.find(request);
    if (it == self->captures_.end()) {
      continue;
    }
    PendingCapture& pending = it->second;
    if (now >= pending.deadline_ms) {
      const bool reading = pending.stage == CaptureStage::kReading;
      Reply reply = std::move(pending.reply);
      self->captures_.erase(it);
      if (reading && self->browsers_) {
        self->browsers_->CancelShellPage(request);
      }
      // A late picture is left for the clean-up at exit.
      reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInternal,
                                            "capture_failed"));
      continue;
    }
    if (pending.stage == CaptureStage::kReading) {
      continue;  // The reader answers by itself.
    }
    std::vector<std::string> targets;
    std::optional<std::string> path;
    {
      const std::lock_guard<std::mutex> lock(pending.work->mutex);
      if (!pending.work->done) {
        continue;
      }
      pending.work->done = false;
      targets = std::move(pending.work->targets);
      path = std::move(pending.work->path);
    }
    if (pending.stage == CaptureStage::kComposing) {
      Reply reply = std::move(pending.reply);
      self->captures_.erase(it);
      reply(path ? AgentVerbResult::Ok(AgentCapturePathJson(*path))
                 : AgentVerbResult::FailWithReason(AgentErrorCode::kInternal,
                                                   "capture_failed"));
      continue;
    }
    pending.stage = CaptureStage::kReading;
    const ShellPageQuery query{pending.content, pending.space_id,
                               pending.watched};
    if (!self->browsers_) {
      continue;  // The deadline answers it.
    }
    self->browsers_->ReadShellPage(
        request, targets, query,
        [self, request](const ShellPageReading& reading) {
          self->OnShellPageRead(request, reading);
        });
  }
  self->ArmCapturePoll();
}

AgentVerbResult AgentSpacesUi::PanelSize(const AgentTask& task) {
  // A hidden instance follows its shell's content rectangle
  // (phi_linux_shell_api.h rule 14): the task's page renders at the host
  // window's content area, so that is the answer, live. Windows answers a
  // hidden Space with the size it last held (phi_verbs_lifecycle.cc:
  // 566-578) because its agent shell is a window of its own; here the page
  // itself follows the host (a Linux choice). DIPs, the page's CSS
  // pixels.
  const phi_framework::ShellId shell = host_.ShellOfBrowser(task.window);
  const OverlayRect area =
      shell != 0 ? host_.Overlay().ContentArea(shell) : OverlayRect();
  if (area.width <= 0 || area.height <= 0) {
    // Windows's no_visible_panel, a reason the closed table names
    // internal (phi_verb_registry.cc:179-184, :302-316).
    AgentVerbResult result = AgentVerbResult::Fail(AgentErrorCode::kInternal);
    result.fields_json =
        WriteJson(base::DictValue().Set("reason", "no_visible_panel"));
    return result;
  }
  // Mac's shape (AgentSpaceRouter.swift:529).
  return AgentVerbResult::Ok(WriteJson(
      base::DictValue().Set("width", area.width).Set("height", area.height)));
}

AgentVerbResult AgentSpacesUi::OpenBackgroundTab(int64_t window,
                                                 const std::string& url) {
  TabBackend* tabs = host_.Tabs();
  if (!tabs) {
    return AgentVerbResult::Fail(AgentErrorCode::kInternal);
  }
  // Mac opens it in the background (TabsProxy::NewTabWithUrlBackground,
  // AgentSpaceRouter.swift:591-597); the framework's OpenTab opens it in
  // front, loaded and laid out, so the tab that was active is selected
  // again. The Browser is hidden: the user sees neither. No scheme is
  // refused (Windows phi_verbs_lifecycle.cc:512-521; the framework opens
  // the new tab page for a URL it cannot parse).
  int32_t active = 0;
  TabsSnapshot snapshot;
  if (tabs->Snapshot(window, &snapshot)) {
    for (const TabItem& item : snapshot.items) {
      if (item.active) {
        active = item.id;
      }
    }
  }
  const int32_t opened = tabs->OpenTab(window, url);
  if (opened == 0) {
    return AgentVerbResult::Fail(AgentErrorCode::kInternal);
  }
  // Looked up again: OpenTab may have called back.
  TabBackend* still = host_.Tabs();
  if (still && active != 0 && active != opened) {
    still->ActivateTab(window, active);
  }
  return AgentVerbResult::Ok();
}

void AgentSpacesUi::Create(const AgentPrincipal& principal,
                           const std::string& payload_json,
                           Reply reply) {
  const AgentTaskPayload payload = ReadAgentTaskPayload(payload_json);
  if (!payload.valid) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInvalidPayload));
    return;
  }
  if (const AgentTask* existing = tasks_.Find(payload.task_id)) {
    // Mac AgentSpaceManager.swift:626-667: another driver's task fails the
    // create; one still spawning fails it; a live one is answered again.
    if (existing->owner != principal.capability_id || existing->window == 0) {
      reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
      return;
    }
    if (existing->finished) {
      // A completed persistent task runs again in its own profile, but not
      // in one the user switched off since (Mac AgentSpaceManager.swift:
      // 669-683). A live task keeps working whatever its profile (Windows
      // phi_verbs_lifecycle.cc:255-262, the settings page's sentence).
      if (!browsers_ ||
          !Allowed(browsers_->DisallowedProfiles(), existing->profile_id)) {
        reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
        return;
      }
      tasks_.Rebind(payload.task_id);
      // Driven again (Windows NoteAgentDriving at the re-bind,
      // phi_verbs_lifecycle.cc:234; Mac's re-bind opens a new window, which
      // starts in agent mode).
      browsers_->SetAgentMode(existing->window, true);
      NotifyPipsChanged();
      NotifyRunState(true);  // Mac :905.
    }
    tasks_.Touch(payload.task_id, Now());
    reply(AgentVerbResult::Ok(AgentCreateAnswerJson(*existing)));
    return;
  }
  if (!browsers_) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
    return;
  }
  // Settings > Developer > "Profiles agents can use", read now: a change
  // there counts from the next create.
  const ProfileChoice profile = ChooseProfile(
      payload.profile, browsers_->Profiles(), browsers_->DisallowedProfiles());
  if (profile.id.empty()) {
    reply(profile.not_allowed
              ? NotAgentAllowed()
              : AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
    return;
  }
  // No normal Phi window, or the gate shut: nothing is made. Mac reopens a
  // window first (AgentSpaceManager.swift:796-823) only when no browser
  // window is open at all, and a standalone Incognito window counts as one
  // (SpaceManager.swift:1496-1497, :1580-1585;
  // LazySpaceRestoreWiringTests.swift:964-971), so with that window alone
  // Mac fails the create too. On Linux the last Phi window's close quits.
  if (host_.AgentHostShell() == 0) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
    return;
  }
  const uint64_t token = browsers_->RequestAgentBrowser(profile.id);
  if (token == 0) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
    return;
  }
  // Recorded at once, number and all (Mac :724-743).
  tasks_.Begin(payload.task_id, principal.capability_id, payload.agent_name,
               payload.persistent, Now(), profile.id);
  Pending pending;
  pending.task_id = payload.task_id;
  pending.reply = std::move(reply);
  pending.deadline_ms = Now() + kCreateTimeoutMs;
  pending_[token] = std::move(pending);
  Publish();
  ArmTick();
}

void AgentSpacesUi::End(const std::string& task_id) {
  const AgentTask* task = tasks_.Find(task_id);
  if (!task) {
    return;
  }
  const int64_t window = task->window;
  // A Browser still on its way is closed when it comes; its create fails.
  for (auto it = pending_.begin(); it != pending_.end(); ++it) {
    if (it->second.task_id == task_id) {
      Reply reply = std::move(it->second.reply);
      forgotten_.push_back(it->first);
      pending_.erase(it);
      reply(AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
      break;
    }
  }
  // The record first, then the close (Windows CloseAgentSpace,
  // phi_agent_space_manager.cc:567-585): OnBrowserClosed finds no task.
  tasks_.Remove(task_id);
  Publish();
  NotifyRunState(true);  // Mac :1440, :1464.
  if (window != 0 && browsers_) {
    browsers_->CloseBrowser(window);
  }
}

void AgentSpacesUi::Complete(const std::string& task_id,
                             bool keep,
                             bool success,
                             const std::string& message) {
  const AgentTask* task = tasks_.Find(task_id);
  if (!task) {
    return;
  }
  if (!task->persistent || !keep || task->window == 0) {
    End(task_id);
    return;
  }
  // Kept with its Browser for the next create of the task (Windows
  // CompleteTask, phi_agent_space_manager.cc:481-512; Linux-differs: Mac
  // closes the window and keeps the Space's stored tabs,
  // AgentSpaceManager.swift:1404-1441, and a Linux agent task has no
  // stored Space). One whose Browser has not come
  // has none to keep: it ends (above).
  const int64_t window = task->window;
  tasks_.Finish(task_id, success, message);
  // Nobody drives it until it runs again (Mac taskDidComplete :1422-1423;
  // Windows CompleteTask).
  if (browsers_) {
    browsers_->SetAgentMode(window, false);
  }
  NotifyPipsChanged();
  NotifyRunState(true);  // Mac :1440.
}

void AgentSpacesUi::SetControl(const std::string& task_id,
                               AgentOwnership ownership,
                               int ttl_seconds) {
  const AgentTask* task = tasks_.Find(task_id);
  // A kept completed task is nobody's to drive until it runs again (Mac
  // drops a completed task's record, AgentSpaceManager.swift:1427).
  if (!task || task->finished || task->ownership == ownership) {
    return;
  }
  tasks_.SetOwnership(task_id, ownership, Now());
  if (ownership == AgentOwnership::kAgent) {
    // The prompt the message was for goes when the agent has control again
    // (Windows DismissAgentHandoffPrompt, phi_agent_space_manager.cc:
    // 470, :539).
    tasks_.ClearHandoff(task_id);
  }
  if (ttl_seconds > 0) {
    tasks_.ResetTtl(task_id, ttl_seconds, Now());
  }
  // The framework refuses the agent's driving commands while the user
  // holds control (phi_framework_api.h:741-744); a Browser on its way
  // starts in agent mode and is told at its first flip.
  if (browsers_ && task->window != 0) {
    browsers_->SetAgentMode(task->window, ownership == AgentOwnership::kAgent);
  }
  if (observer_) {
    observer_->OnAgentEvent(task->owner, "agentSpace.ownershipChanged",
                            AgentOwnershipEventJson(*task));
  }
  NotifyPipsChanged();
}

const AgentTask* AgentSpacesUi::TaskOfSpace(const std::string& space_id) const {
  for (const auto& [id, task] : tasks_.Tasks()) {
    if (task.space_id == space_id) {
      return &task;
    }
  }
  return nullptr;
}

void AgentSpacesUi::TakeControl(const std::string& space_id) {
  const AgentTask* task = TaskOfSpace(space_id);
  if (task) {
    SetControl(task->task_id, AgentOwnership::kUser);
  }
}

void AgentSpacesUi::EndSpace(const std::string& space_id) {
  if (const AgentTask* task = TaskOfSpace(space_id)) {
    End(task->task_id);
  }
}

void AgentSpacesUi::HandBack(const std::string& space_id) {
  // Mac handBack for a task that came over CDP (AgentSpaceManager.swift:
  // 1100-1125): the clock restarts with the inter-round grace
  // (SetOwnership's).
  const AgentTask* task = TaskOfSpace(space_id);
  if (task) {
    SetControl(task->task_id, AgentOwnership::kAgent);
  }
}

void AgentSpacesUi::Finish(const std::string& space_id) {
  // Mac onFinish (WebContentViewController.swift:484-497):
  // taskDidComplete(success: true, keep: true).
  const AgentTask* task = TaskOfSpace(space_id);
  if (task && !task->finished) {
    Complete(task->task_id, /*keep=*/true, /*success=*/true, std::string());
  }
}

std::vector<bool> AgentSpacesUi::AgentTargetsVisible(
    const std::string& owner,
    const std::vector<AgentTargetRef>& targets) {
  // The page list and attach see the scope, the user's named
  // windows included (Windows VisibleWindows, phi_control_dispatcher.cc:
  // 1059-1107).
  return TargetsIn(ScopeOf(owner), targets);
}

std::vector<bool> AgentSpacesUi::TargetsIn(
    const std::vector<int64_t>& windows,
    const std::vector<AgentTargetRef>& targets) const {
  std::vector<bool> out(targets.size(), false);
  TabBackend* tabs = host_.Tabs();
  if (windows.empty() || !browsers_ || !tabs) {
    return out;
  }
  // Each window's tabs once.
  std::vector<std::vector<int32_t>> tab_ids;
  for (int64_t window : windows) {
    TabsSnapshot snapshot;
    std::vector<int32_t> ids;
    if (tabs->Snapshot(window, &snapshot)) {
      for (const TabItem& item : snapshot.items) {
        ids.push_back(item.id);
      }
    }
    tab_ids.push_back(std::move(ids));
  }
  for (size_t i = 0; i < targets.size(); ++i) {
    if (!TabTargetType(targets[i].type)) {
      continue;
    }
    const int32_t tab = browsers_->TabOfTarget(targets[i].id);
    if (tab < 0) {
      continue;
    }
    for (const std::vector<int32_t>& ids : tab_ids) {
      if (std::find(ids.begin(), ids.end(), tab) != ids.end()) {
        out[i] = true;
        break;
      }
    }
  }
  return out;
}

void AgentSpacesUi::SetAgentTaskObserver(AgentTaskObserver* observer) {
  observer_ = observer;
  Publish();
}

void AgentSpacesUi::Publish() {
  NotifyPipsChanged();
  if (!observer_) {
    return;
  }
  published_ = Snapshot();
  observer_->OnAgentTasksChanged(published_);
}

void AgentSpacesUi::RefreshScope() {
  if (!observer_) {
    return;
  }
  AgentTaskSnapshot snapshot = Snapshot();
  if (snapshot == published_) {
    return;
  }
  published_ = std::move(snapshot);
  observer_->OnAgentTasksChanged(published_);
}

AgentTaskSnapshot AgentSpacesUi::Snapshot() const {
  AgentTaskSnapshot snapshot;
  for (const std::string& owner : tasks_.Owners()) {
    std::vector<std::string>& ids = snapshot.tasks[owner];
    for (const AgentTask& task : tasks_.TasksOf(owner)) {
      ids.push_back(task.task_id);
    }
  }
  // A capability that named a Space has a scope with no task of its own.
  std::set<std::string> owners;
  for (const auto& [owner, ids] : snapshot.tasks) {
    owners.insert(owner);
  }
  for (const auto& [owner, spaces] : named_) {
    owners.insert(owner);
  }
  for (const std::string& owner : owners) {
    std::vector<int64_t> windows = ScopeOf(owner);
    if (!windows.empty()) {
      snapshot.windows[owner] = std::move(windows);
    }
  }
  return snapshot;
}

void AgentSpacesUi::set_user_space_open(AgentUserSpaceOpen* open) {
  user_space_open_ = open;
  if (open) {
    open->set_named(
        [this](const AgentPrincipal& principal, const std::string& space_id) {
          NameSpace(principal.capability_id, space_id);
        });
  }
}

void AgentSpacesUi::NameSpace(const std::string& capability,
                              const std::string& space_id) {
  // An agent Space is the task's, an Incognito Space never an agent's
  // (Windows :998-1006, :1092-1095); the verbs refused both before.
  if (space_id.empty() || IsAgentSpaceId(space_id) ||
      IsIncognitoSpaceId(space_id) || !user_spaces_ ||
      !AgentUserSpaceBrowser(*user_spaces_, space_id, std::nullopt)) {
    return;
  }
  if (named_[capability].insert(space_id).second) {
    RefreshScope();
  }
}

std::vector<int64_t> AgentSpacesUi::ScopeOf(const std::string& owner) const {
  std::vector<int64_t> windows = tasks_.WindowsOf(owner);
  auto named = named_.find(owner);
  // The switch as stored now (off, the user's windows leave; the
  // names stay and count again when it is on).
  if (named == named_.end() || !user_spaces_ ||
      AgentUserSpaceOperationsRefusal(browsers_ ? browsers_->Preferences()
                                                : nullptr)) {
    return windows;
  }
  // Every Browser of a named Space in a normal Phi window (Windows
  // :1096-1104); Windows() holds no standalone incognito window. In id
  // order: the window used last changes the list's order, not the scope.
  std::vector<int64_t> user;
  for (const AgentUserSpaceWindow& window : user_spaces_->Windows()) {
    if (named->second.count(window.space_id) != 0 &&
        !IsIncognitoSpaceId(window.space_id) &&
        std::find(windows.begin(), windows.end(), window.window) ==
            windows.end()) {
      user.push_back(window.window);
    }
  }
  std::sort(user.begin(), user.end());
  windows.insert(windows.end(), user.begin(), user.end());
  return windows;
}

void AgentSpacesUi::ArmTick() {
  if (tick_armed_) {
    return;
  }
  tick_armed_ = true;
  host_.PostTask(&AgentSpacesUi::RunTick, this, kTickMs);
}

// static
void AgentSpacesUi::RunTick(void* context) {
  auto* self = static_cast<AgentSpacesUi*>(context);
  self->tick_armed_ = false;
  const int64_t now = self->Now();
  // Requests whose Browser did not come in time (Windows sweeps them with
  // its timer too): create_timeout, and a late Browser is closed.
  std::vector<uint64_t> late;
  for (const auto& [token, pending] : self->pending_) {
    if (now >= pending.deadline_ms) {
      late.push_back(token);
    }
  }
  for (uint64_t token : late) {
    auto it = self->pending_.find(token);
    if (it == self->pending_.end()) {
      continue;
    }
    Pending pending = std::move(it->second);
    self->pending_.erase(it);
    self->forgotten_.push_back(token);
    self->tasks_.Remove(pending.task_id);
    self->Publish();
    pending.reply(AgentVerbResult::Fail(AgentErrorCode::kCreateTimeout));
  }
  // Tasks whose agent went silent (Mac sweepExpiredTasks,
  // AgentSpaceManager.swift:468-481).
  for (const std::string& task_id : self->tasks_.Expired(now)) {
    std::fprintf(stderr, "[PhiAgent] a task expired: no agent activity\n");
    self->End(task_id);
  }
  if (!self->tasks_.empty() || !self->pending_.empty()) {
    self->ArmTick();
  }
}

// static
void AgentSpacesUi::RunAnswers(void* context) {
  auto* self = static_cast<AgentSpacesUi*>(context);
  self->answers_posted_ = false;
  std::map<std::string, Reply> answers;
  answers.swap(self->answers_);
  for (auto& [task_id, reply] : answers) {
    const AgentTask* task = self->tasks_.Find(task_id);
    // Its Browser may have closed meanwhile.
    reply(task && task->window != 0
              ? AgentVerbResult::Ok(AgentCreateAnswerJson(*task))
              : AgentVerbResult::Fail(AgentErrorCode::kCreateFailed));
  }
}

void AgentSpacesUi::ShowNotification(const AgentPrincipal& principal,
                                     const std::string& payload_json,
                                     const Reply& reply) {
  // Mac's order (NotificationCardManager.swift:234-244): the session, then
  // the payload. Every admitted connection holds a capability, so the first
  // is Mac's check kept, not a path Linux reaches today. Linux's wire for
  // both is Windows's (phi_verb_registry.cc:170-184, the reason named).
  if (principal.capability_id.empty()) {
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kCapabilityRequired,
                                          "agent_session_required"));
    return;
  }
  const std::optional<AgentNotificationRequest> request =
      ReadAgentNotificationPayload(payload_json);
  if (!request || !AgentNotificationRequestValid(*request)) {
    reply(AgentVerbResult::FailWithReason(AgentErrorCode::kInvalidPayload,
                                          "invalid_params"));
    return;
  }
  const std::string id = NewNotificationId();
  if (id.empty()) {
    reply(AgentVerbResult::Fail(AgentErrorCode::kInternal));
    return;
  }
  const std::vector<AgentNotificationResponse> pushed =
      notifications_.Show(id, principal.capability_id, *request, Now());
  // The answer first, then the timeout of a card the new one pushed out
  // (Mac answers at once and delivers its events later, :256-259).
  reply(AgentVerbResult::Ok(AgentNotificationIdJson(id)));
  NotificationsChanged(pushed);
  ArmNotificationClock();
}

void AgentSpacesUi::DecideNotification(const std::string& id, bool accept) {
  const std::optional<AgentNotificationResponse> response =
      notifications_.Decide(id, accept ? AgentNotificationDecision::kAccept
                                       : AgentNotificationDecision::kReject);
  if (response) {
    NotificationsChanged({*response});
  }
}

void AgentSpacesUi::PageNotifications(bool next) {
  const size_t before = notifications_.current_index();
  if (next) {
    notifications_.ShowNext();
  } else {
    notifications_.ShowPrevious();
  }
  if (notifications_.current_index() != before) {
    host_.AgentNotificationsChanged();
  }
}

void AgentSpacesUi::ShowNotifications(bool show) {
  const bool before = notifications_.shown();
  if (show) {
    notifications_.ShowManually();
  } else {
    notifications_.Hide();
  }
  if (notifications_.shown() != before) {
    host_.AgentNotificationsChanged();
  }
}

void AgentSpacesUi::OpenNotificationMenu(phi_framework::ShellId shell,
                                         int x,
                                         int y) {
  if (!host_.HasWindow(shell)) {
    return;
  }
  host_.Overlay().OpenMenu(
      shell, BuildNotificationMenu(notifications_.muted(), x, y),
      [this](const OverlayResult& result) {
        if (result.kind != OverlayResult::Kind::kChosen) {
          return;
        }
        if (result.id == menu_id::kNotificationPopup) {
          ChooseNotificationMute(false);
        } else if (result.id == menu_id::kNotificationMute) {
          ChooseNotificationMute(true);
        }
      });
}

void AgentSpacesUi::SetNotificationMute(bool muted,
                                        std::function<void(bool)> store) {
  store_notification_mute_ = std::move(store);
  notifications_.SetMuted(muted);
  // Before any card there is nothing to draw: the slice stays absent.
  if (!notifications_.cards().empty()) {
    host_.AgentNotificationsChanged();
  }
}

void AgentSpacesUi::ChooseNotificationMute(bool muted) {
  // Mac stores the mode even when it is the one already set
  // (setNotificationPopupMode, AccountUserDefaults.swift:379-386).
  if (store_notification_mute_) {
    store_notification_mute_(muted);
  }
  notifications_.SetMuted(muted);
  host_.AgentNotificationsChanged();
}

void AgentSpacesUi::NotificationsChanged(
    const std::vector<AgentNotificationResponse>& responses) {
  host_.AgentNotificationsChanged();
  // To the control connections of the card's capability alone (Mac
  // broadcastToAgent, :466-473). With no connection the decision is lost,
  // as on Mac.
  if (!observer_) {
    return;
  }
  for (const AgentNotificationResponse& response : responses) {
    observer_->OnAgentEvent(
        response.owner, "notification.response",
        AgentNotificationResponseJson(response.id, response.decision));
  }
}

void AgentSpacesUi::ArmNotificationClock() {
  const std::optional<int64_t> next = notifications_.NextExpiry();
  if (!next ||
      (!notification_wakes_.empty() && *notification_wakes_.begin() <= *next)) {
    return;
  }
  notification_wakes_.insert(*next);
  const int64_t delay = std::max<int64_t>(*next - Now(), 0);
  host_.PostTask(&AgentSpacesUi::RunNotificationClock, this,
                 static_cast<int32_t>(std::min<int64_t>(
                     delay, std::numeric_limits<int32_t>::max())));
}

// static
void AgentSpacesUi::RunNotificationClock(void* context) {
  auto* self = static_cast<AgentSpacesUi*>(context);
  if (!self->notification_wakes_.empty()) {
    self->notification_wakes_.erase(self->notification_wakes_.begin());
  }
  const std::vector<AgentNotificationResponse> expired =
      self->notifications_.Expire(self->Now());
  if (!expired.empty()) {
    self->NotificationsChanged(expired);
  }
  self->ArmNotificationClock();
}

}  // namespace phi_client
