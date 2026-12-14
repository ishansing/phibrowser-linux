// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_SPACES_UI_H_
#define CLIENT_AGENT_SPACES_UI_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/agent_notifications.h"
#include "client/agent_profiles.h"
#include "client/agent_space_management.h"
#include "client/agent_task_host.h"
#include "client/agent_tasks.h"
#include "client/agent_user_space_open.h"
#include "client/agent_verbs.h"
#include "client/agent_window_capture.h"
#include "client/distiller_queue.h"
#include "client/overlay_content.h"
#include "client/profile_list.h"
#include "client/reader_channel.h"
#include "client/reader_image_inliner.h"
#include "client/reader_json.h"

namespace phi_client {

class AgentBookmarkHost;
class AgentPinnedTabHost;
class AgentUrlRuleHost;
class AgentUserSpaces;
class GlobalPreferences;
class ShellFeatureHost;

// What the agent tasks ask of the framework, and of the settings: the part
// of the shared ABI they use and the profiles the user switched off, so a
// unit test can stand in for both. UI thread.
class AgentBrowsers {
 public:
  virtual ~AgentBrowsers() = default;
  // PhiFramework::RequestBrowser for a kAgent Browser in the profile
  // `profile_id`, a basename of Profiles() (phi_framework_api.h:747-756);
  // 0 when it could not be started.
  virtual uint64_t RequestAgentBrowser(const std::string& profile_id) = 0;
  // The profiles as the framework lists them now (ListProfilesJson,
  // :954-956), in its order: the order the settings page shows. Read
  // afresh each time, as Mac refreshes before reading
  // (AgentSpaceRouter.swift:218-220) and Windows reads the list each time
  // (phi_verbs_lifecycle.cc:523-553).
  virtual std::vector<ProfileInfo> Profiles() = 0;
  // Settings > Developer > "Profiles agents can use": the ids switched off
  // (PhiAgentDisallowedProfileIds), as stored now.
  virtual std::vector<std::string> DisallowedProfiles() = 0;
  // PhiFramework::CloseBrowserWindow: the normal close path, unload
  // handlers included (:758-762).
  virtual void CloseBrowser(int64_t window) = 0;
  // PhiFramework::TabIdForCdpTarget: the stable tab id behind a DevTools
  // target, -1 for none (:1192-1196).
  virtual int32_t TabOfTarget(const std::string& target_id) = 0;
  // PhiFramework::JavaScriptDialogStateJson (phi_framework_api.h:1416): the
  // blocking dialog of the tab behind a DevTools target, as the framework's
  // JSON ({"found":..,"open":..,"type":..,"message":..}); "" without a
  // framework.
  virtual std::string JavaScriptDialogState(const std::string& target_id) = 0;
  // PhiFramework::HandleJavaScriptDialog (:1422-1425): false when the
  // framework has no such target or no dialog manager; `*handled` says
  // whether a dialog was closed.
  virtual bool HandleJavaScriptDialog(
      const std::string& target_id,
      bool accept,
      const std::optional<std::string>& prompt_text,
      bool* handled) = 0;
  // PhiFramework::SetAgentMode (phi_framework_api.h:741-744): whether the
  // agent drives the Browser `window`; off, the framework refuses the
  // agent's driving commands on its pages
  // (chrome_devtools_session_base.cc:50-55, :122-146).
  virtual void SetAgentMode(int64_t window, bool enabled) = 0;
  // PhiFramework::DownloadsJsonForAgent (phi_framework_api.h:1119-1128):
  // the downloads of the profile of the Browser `window`, newest first, as
  // the framework's JSON array; "" without a framework.
  virtual std::string DownloadsJson(int64_t window) = 0;
  // PhiFramework::DownloadActionByGuid (:1132-1138): "pause", "resume",
  // "cancel" or "remove" of one download of that profile; false when there
  // is no such download.
  virtual bool DownloadActionByGuid(int64_t window,
                                    const std::string& guid,
                                    const std::string& action) = 0;
  // The preferences that hold "Allow agents to operate your Spaces"
  // (AgentUserSpaceOperationsRefusal), read at each request; null: none,
  // which refuses.
  virtual const GlobalPreferences* Preferences() { return nullptr; }

  // agentSpace.captureWindow. Not pure: a test that does not
  // capture need not stand in for them.
  // The DevTools targets of the Phi windows' shell pages
  // (DiscoverShellPages). OFF the UI thread only; none by default.
  virtual std::vector<std::string> DiscoverShellPages() { return {}; }
  // Reads the shell page among `targets` that `query` names
  // (ShellPageReader); `done` once, on the UI thread, unless
  // CancelShellPage(`request`) came first. Default: nothing found.
  virtual void ReadShellPage(uint64_t request,
                             const std::vector<std::string>& targets,
                             const ShellPageQuery& query,
                             std::function<void(const ShellPageReading&)> done);
  virtual void CancelShellPage(uint64_t request) {}
  // PhiFramework::TabContentBoundsById (phi_framework_api.h:1571-1582): the
  // rect the tab `tab` of the Browser `window` draws in, in the framework's
  // unit (screen DIPs on Linux); false when it is not on screen.
  virtual bool TabContentBounds(int64_t window,
                                int32_t tab,
                                PictureRect* bounds) {
    return false;
  }
  // Where the window pictures are written (agent_capture_files.h); "" for
  // nowhere.
  virtual std::string CaptureDirectory() { return ""; }
  // agentSpace.readerArticle and readerDocument: asks the
  // Reader extension for the article of the tab `tab` of the Browser
  // `window` (ReaderChannel::RequestArticle, settle on, as Mac's agent path,
  // ReaderExtractionService.swift:94, :120). `done` exactly once, maybe
  // before this returns (then ""); else the request's id, for
  // AbandonArticle. Default: nobody to ask, silence at once.
  virtual std::string RequestArticle(
      int64_t tab,
      int64_t window,
      std::function<void(const ReaderExtraction&)> done);
  // The caller is going away: `done` of request `id` is never called.
  virtual void AbandonArticle(const std::string& id) {}
  // PhiFramework::StartReaderExtraction (phi_framework_api.h:1553-1561):
  // distils the tab behind `target_id` (empty: the active tab of `window`);
  // the answer comes as AgentTaskHost::OnReaderArticleExtracted(request_id,
  // ..), maybe before this returns. False when there is no such tab
  // (nothing comes). Default: none.
  virtual bool StartReaderExtraction(int64_t window,
                                     const std::string& target_id,
                                     int request_id) {
    return false;
  }
  // Where a saved article's images come from (the client's
  // HTTP client); null: nowhere, every image keeps its address.
  virtual ReaderImageFetcher* ImageFetcher() { return nullptr; }
  // Runs `work` off the UI thread; default: at once.
  virtual void RunOffUiThread(std::function<void()> work) {
    const std::function<void()> run = std::move(work);
    run();
  }
};

// AgentBrowsers over the framework given to OnFrameworkReady; does nothing
// (refuses) while there is none.
class FrameworkAgentBrowsers final : public AgentBrowsers,
                                     public UserSpaceTabs {
 public:
  FrameworkAgentBrowsers();
  ~FrameworkAgentBrowsers() override;
  void set_framework(phi_framework::PhiFramework* framework);
  // Where the switched-off list is read; null: none is switched off.
  void set_preferences(const GlobalPreferences* preferences) {
    preferences_ = preferences;
  }
  uint64_t RequestAgentBrowser(const std::string& profile_id) override;
  std::vector<ProfileInfo> Profiles() override;
  std::vector<std::string> DisallowedProfiles() override;
  const GlobalPreferences* Preferences() override { return preferences_; }
  void CloseBrowser(int64_t window) override;
  int32_t TabOfTarget(const std::string& target_id) override;
  std::string JavaScriptDialogState(const std::string& target_id) override;
  bool HandleJavaScriptDialog(const std::string& target_id,
                              bool accept,
                              const std::optional<std::string>& prompt_text,
                              bool* handled) override;
  void SetAgentMode(int64_t window, bool enabled) override;
  std::string DownloadsJson(int64_t window) override;
  bool DownloadActionByGuid(int64_t window,
                            const std::string& guid,
                            const std::string& action) override;

  // agentSpace.captureWindow.
  void set_capture_directory(std::string directory) {
    capture_directory_ = std::move(directory);
  }
  std::vector<std::string> DiscoverShellPages() override;
  void ReadShellPage(
      uint64_t request,
      const std::vector<std::string>& targets,
      const ShellPageQuery& query,
      std::function<void(const ShellPageReading&)> done) override;
  void CancelShellPage(uint64_t request) override;
  bool TabContentBounds(int64_t window,
                        int32_t tab,
                        PictureRect* bounds) override;
  std::string CaptureDirectory() override { return capture_directory_; }
  void RunOffUiThread(std::function<void()> work) override;

  // The Reader extension channel (ClientDelegate's); null:
  // none (every reading is silence at once). It outlives its use here, or
  // is taken away first.
  void set_reader(ReaderChannel* reader) { reader_ = reader; }
  std::string RequestArticle(
      int64_t tab,
      int64_t window,
      std::function<void(const ReaderExtraction&)> done) override;
  void AbandonArticle(const std::string& id) override;
  bool StartReaderExtraction(int64_t window,
                             const std::string& target_id,
                             int request_id) override;
  // UserSpaceTabs: the switch is read from the
  // preferences given above (none: off).
  std::optional<AgentErrorCode> UserSpaceRefusal() override;
  void SetAgentDriveContext(const std::string& tag) override;
  void OpenTabBypassingRouting(int64_t browser,
                               const std::string& url) override;
  int32_t ActiveTab(int64_t browser) override;
  bool ActivateTab(int64_t browser, int32_t tab) override;
  // The images' fetcher; it outlives its use here.
  void set_image_fetcher(ReaderImageFetcher* images) { images_ = images; }
  ReaderImageFetcher* ImageFetcher() override { return images_; }

 private:
  phi_framework::PhiFramework* framework_ = nullptr;
  ReaderChannel* reader_ = nullptr;
  ReaderImageFetcher* images_ = nullptr;
  const GlobalPreferences* preferences_ = nullptr;
  // The channel's DevTools calls over the framework (made with
  // it, before any capture; read off the UI thread by DiscoverShellPages),
  // and the readings under way and the finished ones, destroyed at the next
  // reading (never inside their own callback).
  std::unique_ptr<AgentDevTools> devtools_;
  std::map<uint64_t, std::unique_ptr<ShellPageReader>> readers_;
  std::string capture_directory_;
};

// How the shell controller hands an agent Browser over.
enum class AgentClaim {
  kNone,       // Not a request of the agent tasks.
  kWanted,     // A task waits for it.
  kForgotten,  // Its task gave up (completed, timed out): close it.
};

// What the Space strip shows of one agent task: its pip.
struct AgentPip {
  std::string space_id;
  // "R<number>", or a persistent task's taskId (Mac AgentSpaceManager.swift:
  // 711-718).
  std::string name;
  std::string color;
  std::string badge;  // AgentBadge.
  // The agent's brand image (LabelForAgent) while the task is live, "" for
  // a kept completed task, which Mac draws no longer (its record is gone).
  std::string agent_image;
  std::string profile_id;
  int64_t window = 0;  // The task's Browser.
  // What Agent Autoview reads: the number of the task, whether
  // it is running (Mac status .running) and whether the user holds control.
  int number = 0;
  bool running = false;
  bool user_holds = false;
  // The agent holds control (not handed to the user): its page is fogged
  // and the window's browser commands are locked. Not for a
  // kept completed task, which nobody drives.
  bool agent_controls = true;
  // The pill (agent_pill.h), and whether it is a kept
  // completed task, which shows none.
  AgentPillSpec pill;
  bool finished = false;
  // The pending agentSpace.handoff (0: none) and its message,
  // which the handoff card shows.
  uint64_t handoff_serial = 0;
  std::string handoff_message;
};

// The agent tasks on the UI thread: a feature module of the
// Phi windows (shell_feature_host.h) that owns the task model, asks the
// framework for each task's hidden Browser, answers the task verbs the
// agent channel posts here (AgentTaskHost), tells the channel the scope of
// each capability, and ends a task whose Browser closed or whose agent
// went silent. The shell controller only hands it the Browsers that carry
// its tokens; it hosts them as hidden instances of the Phi window used last
// and never presents them (Mac AgentSpaceManager.swift:771-795).
class AgentSpacesUi : public AgentTaskHost {
 public:
  // How long a requested Browser may take (Windows kCreateTimeoutMs,
  // phi_profile_service.h:164), and how often the clocks are looked at
  // (Mac keepAliveSweepInterval, AgentSpaceManager.swift:398).
  static constexpr int kCreateTimeoutMs = 20 * 1000;
  static constexpr int kTickMs = 10 * 1000;
  // How long agentSpace.captureWindow waits for the shell page (measured:
  // 0.1 s, and captures that never came within 10 s).
  static constexpr int kCaptureTimeoutMs = 10 * 1000;
  // How often the UI thread looks for the work done off it, and how many
  // captures may be under way at once (each holds a few full-size pictures).
  static constexpr int kCapturePollMs = 20;
  static constexpr size_t kMaxCaptures = 4;
  // How long agentSpace.readerArticle may take from its arrival: the
  // extension's 15 s, the wait for the Distiller and its extraction
  // (Windows' kPendingReplyTimeoutMs,
  // phi_control_dispatcher.cc:80). readerDocument's is 110 s with its
  // images' downloads (Mac has none).
  static constexpr int kReaderArticleLimitMs = 40 * 1000;
  static constexpr int kReaderDocumentLimitMs = 110 * 1000;

  explicit AgentSpacesUi(ShellFeatureHost& host);
  ~AgentSpacesUi() override;
  AgentSpacesUi(const AgentSpacesUi&) = delete;
  AgentSpacesUi& operator=(const AgentSpacesUi&) = delete;

  // The images being fetched through the browsers given
  // before are cancelled (their fetcher goes with them), unanswered.
  void set_browsers(AgentBrowsers* browsers);
  // agentSpace.spaces.openTab and activate go
  // there; null: nowhere (they are answered as unknown requests are). It
  // outlives this; the Spaces its openTab names are named here.
  void set_user_space_open(AgentUserSpaceOpen* open);
  // What agentSpace.spaces.list, focus and listTabs read of the user's
  // windows; null: they answer internal once the switch is on.
  void set_user_spaces(AgentUserSpaces* spaces) { user_spaces_ = spaces; }
  // The switch and the drive context of the tab group and split verbs'
  // spaceId path; null: that path is refused as with the switch
  // off. Outlives this.
  void set_user_space_tabs(UserSpaceTabs* tabs) { user_space_tabs_ = tabs; }
  // The user's Spaces agentSpace.spaces.create and .update
  // change; null: none (they answer internal). Outlives this.
  void set_space_management(AgentUserSpaceHost* spaces) {
    space_management_ = spaces;
  }
  // The profile list agentSpace.profiles.create and .rename
  // change; null: none (they answer internal). Outlives this.
  void set_agent_profiles(AgentProfileHost* profiles) {
    agent_profiles_ = profiles;
  }
  // The shell side of agentSpace.urlRules.*; null: no store.
  // Outlives this object.
  void set_url_rules(AgentUrlRuleHost* url_rules) { url_rules_ = url_rules; }
  // The user's bookmarks (agent_bookmarks.h).
  void set_bookmarks(AgentBookmarkHost* bookmarks) { bookmarks_ = bookmarks; }
  // The shell side of agentSpace.pinnedTabs.*; null: no store.
  // Outlives this object.
  void set_pinned_tabs(AgentPinnedTabHost* pinned) { pinned_tabs_ = pinned; }

  // The controller's half. From OnBrowserNeedsShell: whose Browser the one
  // created for `token` is.
  AgentClaim Claim(uint64_t token);
  // A wanted Browser, `window`, was given a shell (true) or no Phi window
  // could take it (false: its task fails, create_failed).
  void OnBrowserHosted(uint64_t token, int64_t window, bool hosted);
  // From OnBrowserWindowCreated: the hosted Browser exists. Its task runs
  // and agentSpace.create is answered from a later task (the Browser gets
  // its first tab only after the announcement).
  void OnBrowserCreated(int64_t window);
  // From OnBrowserWindowClosing: the Browser is gone; its task ends.
  void OnBrowserClosed(int64_t window);
  // The pips of the tasks whose Browser came, in the order the tasks began
  // (Mac appends each agent Space at the end of its group). The controller
  // is told when they change (ShellFeatureHost::AgentSpacesChanged).
  std::vector<AgentPip> Pips() const;
  // The user showed the Space `space_id`: its unseen error and
  // completion are seen (Mac userDidSurface, AgentSpaceManager.swift:
  // 949-952).
  void OnSpaceShown(const std::string& space_id);
  // The pill's buttons in the Space `space_id`: Take control
  // gives the task to the user (Mac takeControl, AgentSpaceManager.swift:
  // 963-984), Hand back gives it to the agent with the inter-round grace
  // (Mac handBack, :1100-1125), Finish completes it as a success that keeps
  // a persistent task (Mac WebContentViewController.swift:484-497). Each
  // does nothing for a Space of no task, or one already in that state.
  void TakeControl(const std::string& space_id);
  // The user deleted the agent Space `space_id`: its task ends
  // as Finish ends a temporary one, a persistent one too (Mac
  // spaceWasDeleted, AgentSpaceManager.swift:1443-1466: the record goes).
  // Does nothing for a Space of no task.
  void EndSpace(const std::string& space_id);
  void HandBack(const std::string& space_id);
  void Finish(const std::string& space_id);

  // AgentTaskHost.
  void RunAgentVerb(const AgentPrincipal& principal,
                    const std::string& type,
                    const std::string& payload_json,
                    Reply reply) override;
  std::vector<bool> AgentTargetsVisible(
      const std::string& owner,
      const std::vector<AgentTargetRef>& targets) override;
  void SetAgentTaskObserver(AgentTaskObserver* observer) override;
  void OnReaderArticleExtracted(int request_id,
                                const std::string& json) override;

  // The last point the agent of the task of `space_id` reported its cursor
  // at, null for none.
  const std::pair<double, double>* CursorOf(const std::string& space_id) const;

  // The agents' notification cards, which every Phi window's
  // sidebar draws; the controller is told when they change
  // (ShellFeatureHost::AgentNotificationsChanged).
  const AgentNotifications& notifications() const { return notifications_; }
  // The user's press on the card `id` in any Phi window: its main button
  // (accept) or its close box (reject) (Mac SidebarViewController.swift:
  // 537-547). Nothing for a card that is gone.
  void DecideNotification(const std::string& id, bool accept);
  // The card's pager, one for every window (Mac showNext, showPrevious).
  void PageNotifications(bool next);
  // The card head's hide button (false; Mac hideCard,
  // SidebarViewController.swift:542-544) and the bulb (true; Mac
  // showManually, :1618-1621), for every window; nothing reaches an agent.
  void ShowNotifications(bool show);
  // The card head's menu at (x, y) of `shell` (Mac NotificationCardMenuButton,
  // NotificationMessageCardView.swift:359-421): Pop up / Mute; the choice
  // applies to every window at once and is stored.
  void OpenNotificationMenu(phi_framework::ShellId shell, int x, int y);
  // The stored popup mode (`muted`) and where a new choice is stored.
  void SetNotificationMute(bool muted, std::function<void(bool)> store);

  // The agents' debugging scope is computed again
  // and, when it changed, told to the channel. The controller calls it when
  // the settings changed (the switch "Allow agents to operate your Spaces")
  // and when a Browser came or went in a Phi window (AgentScopeRefresh).
  void RefreshScope();

  // For tests: the model as it stands.
  const AgentTasks& tasks() const { return tasks_; }

 private:
  struct Pending {
    std::string task_id;
    Reply reply;
    int64_t deadline_ms = 0;
    int64_t window = 0;
  };

  void Create(const AgentPrincipal& principal,
              const std::string& payload_json,
              Reply reply);
  void End(const std::string& task_id);
  // agentSpace.complete and the pill's Finish: a persistent task with
  // `keep` whose Browser came is kept, any other ends.
  void Complete(const std::string& task_id,
                bool keep,
                bool success,
                const std::string& message);
  // Gives the task to `ownership`: the model, the framework's agent mode,
  // the driver's event and the pips (Mac takeControl, handBack,
  // resumeAgentControl; Windows NoteAgentDriving, PushOwnershipChanged).
  // `ttl_seconds` > 0 sets the agent's clock exactly (the takeover's
  // round); else the model's grace applies.
  void SetControl(const std::string& task_id,
                  AgentOwnership ownership,
                  int ttl_seconds = 0);
  // The task of the agent Space `space_id`; null for none.
  const AgentTask* TaskOfSpace(const std::string& space_id) const;
  // agentSpace.resolveTabIds: the tab ids of the caller's own pages.
  AgentVerbResult ResolveTabIds(const AgentPrincipal& principal,
                                const std::string& payload_json);
  // agentSpace.getJavaScriptDialogState and agentSpace.handleJavaScriptDialog:
  // the caller's own pages only.
  AgentVerbResult DialogVerb(const AgentPrincipal& principal,
                             const std::string& type,
                             const std::string& payload_json);
  // Mac withLayoutWindow (AgentSpaceRouter+Management.swift:918-951): the
  // Browser a tab group or split verb acts on, into `*window`. With
  // `space_id`: the switch, then that user Space's normal
  // window (`window_id` narrows; space_not_open, window_not_open); else the
  // caller's own task, kept alive (unknown_task). The refusal, or nullopt.
  std::optional<AgentVerbResult> LayoutWindow(
      const AgentPrincipal& principal,
      const std::optional<std::string>& space_id,
      std::optional<int64_t> window_id,
      const std::optional<std::string>& task_id,
      int64_t* window);
  // agentSpace.tabGroups.*: the tab groups of the caller's own task, or of a
  // user Space's window.
  AgentVerbResult TabGroupVerb(const AgentPrincipal& principal,
                               const std::string& type,
                               const std::string& payload_json);
  // agentSpace.splitView.*: the splits of two panes of the caller's own task
  // or of a user Space's window.
  AgentVerbResult SplitViewVerb(const AgentPrincipal& principal,
                                const std::string& type,
                                const std::string& payload_json);
  // agentSpace.downloads.*: the downloads of the profile of the caller's own
  // task.
  AgentVerbResult DownloadVerb(const AgentPrincipal& principal,
                               const std::string& type,
                               const std::string& payload_json);
  // agentSpace.captureWindow: the picture of the window of
  // the caller's own task; answered later.
  void CaptureWindow(const AgentPrincipal& principal,
                     const std::string& payload_json,
                     Reply reply);
  void OnShellPageRead(uint64_t request, const ShellPageReading& reading);
  // agentSpace.readerArticle and agentSpace.readerDocument: a
  // page of the caller's own task read through the Reader extension;
  // answered when the extension has answered (or stayed silent).
  void ReaderVerb(const AgentPrincipal& principal,
                  const std::string& type,
                  const std::string& payload_json,
                  Reply reply);
  void OnArticle(uint64_t reading, const ReaderExtraction& result);
  // The extension stayed silent: the reading waits for its
  // turn with the framework's Distiller.
  void FallBackToDistiller(uint64_t reading);
  // Its turn came: the page is looked for again (the framework would read
  // the active tab in its place) and handed to the Distiller.
  bool StartDistilling(uint64_t reading, int request_id);
  void OnDistilled(uint64_t reading, const Distilled& result);
  // A readerDocument whose article came: its images are put
  // in before it is answered (Mac ReaderExportService.swift:68-79), within
  // what is left of its limit.
  // `window` and `tab`: the task's Browser and the page that was read;
  // `deadline_ms`: the reading's (the whole answer's limit).
  void InlineImages(uint64_t reading,
                    Reply reply,
                    int64_t window,
                    int32_t tab,
                    int64_t deadline_ms,
                    ReaderDocumentParts parts);
  void OnInlined(uint64_t reading, std::string document);
  // The readings' limits: a wake at the next one, as the
  // cards' clock does; and a posted task for each step of the queue.
  void ArmReaderClock();
  static void RunReaderClock(void* context);
  void ArmReaderTurn();
  static void RunReaderTurn(void* context);
  // The rect of the task's page in its window's shell page (DIPs): the
  // content area, or the active pane's part of it in a split.
  PictureRect PageArea(int64_t window, const PictureRect& content);
  void ArmCapturePoll();
  static void RunCapturePoll(void* context);
  // agentSpace.panelSize for `task`.
  AgentVerbResult PanelSize(const AgentTask& task);
  // agentSpace.cursor and agentSpace.effect: cosmetic, answered
  // at once, drawn by the window that shows the task's Space.
  AgentVerbResult CursorVerb(const AgentPrincipal& principal,
                             const std::string& type,
                             const std::string& payload_json);
  // agentSpace.openTab for a task whose Browser is `window`.
  AgentVerbResult OpenBackgroundTab(int64_t window, const std::string& url);
  // A verb of `capability` that carries the user Space
  // `space_id` as its scope passed its checks. It is named (kept until the
  // browser quits) when it is a user Space with a Browser in a normal Phi
  // window now (Windows GrantSpace after a valid scope,
  // phi_control_dispatcher.cc:1013-1015, :1051-1053, :819-829); a first
  // naming publishes the scope before the verb is answered.
  void NameSpace(const std::string& capability, const std::string& space_id);
  // What the sessions of `owner` may reach (Windows VisibleWindows,
  // :1059-1107): its tasks' Browsers, and while the switch is on the
  // Browsers of the Spaces it named in every normal Phi window; never an
  // incognito one.
  std::vector<int64_t> ScopeOf(const std::string& owner) const;
  // One answer per target: whether it is a page of a tab of `windows`.
  std::vector<bool> TargetsIn(const std::vector<int64_t>& windows,
                              const std::vector<AgentTargetRef>& targets) const;
  AgentTaskSnapshot Snapshot() const;
  void Publish();
  // Tells the controller the pips may have changed.
  void NotifyPipsChanged();
  // A moment Agent Autoview evaluates its rule; `settle`: after
  // its settling time.
  void NotifyRunState(bool settle);
  void ArmTick();
  static void RunTick(void* context);
  // notification.show (Mac NotificationCardManager.handleAgentRequest,
  // NotificationCardManager.swift:233-260).
  void ShowNotification(const AgentPrincipal& principal,
                        const std::string& payload_json,
                        const Reply& reply);
  // The cards changed: tells the controller, and sends each decision of
  // `responses` (none when a card only came) to its card's owner.
  void NotificationsChanged(
      const std::vector<AgentNotificationResponse>& responses);
  // Wakes the cards' clock at the next expiry, unless a wake at or before
  // it is posted already.
  void ArmNotificationClock();
  // The user chose a popup mode in the card's menu: stored, and applied.
  void ChooseNotificationMute(bool muted);
  static void RunNotificationClock(void* context);
  static void RunAnswers(void* context);
  int64_t Now() const;

  ShellFeatureHost& host_;
  AgentBrowsers* browsers_ = nullptr;
  AgentUrlRuleHost* url_rules_ = nullptr;
  AgentBookmarkHost* bookmarks_ = nullptr;
  AgentPinnedTabHost* pinned_tabs_ = nullptr;
  AgentUserSpaceOpen* user_space_open_ = nullptr;
  AgentUserSpaces* user_spaces_ = nullptr;
  UserSpaceTabs* user_space_tabs_ = nullptr;
  AgentUserSpaceHost* space_management_ = nullptr;
  AgentProfileHost* agent_profiles_ = nullptr;
  AgentTaskObserver* observer_ = nullptr;
  // The user Spaces each capability named, and the snapshot the
  // observer was told last.
  std::map<std::string, std::set<std::string>> named_;
  AgentTaskSnapshot published_;
  AgentTasks tasks_;
  // The requests whose Browser has not been announced, by token.
  std::map<uint64_t, Pending> pending_;
  // Tokens of requests nobody waits for any more.
  std::vector<uint64_t> forgotten_;
  // Creates to answer from the next task: task id -> reply.
  std::map<std::string, Reply> answers_;
  bool answers_posted_ = false;
  bool tick_armed_ = false;
  // The captures under way, by request. Discovering and
  // composing run off the UI thread and leave their result in `work`; the
  // UI thread polls for it, so every answer is given there.
  struct CaptureWork {
    std::mutex mutex;
    bool done = false;
    std::vector<std::string> targets;
    std::optional<std::string> path;
  };
  enum class CaptureStage { kDiscovering, kReading, kComposing };
  struct PendingCapture {
    std::string task_id;
    std::string space_id;
    int64_t window = 0;
    phi_framework::ShellId shell = 0;
    bool watched = false;
    PictureRect content;
    PictureRect page;
    std::string web_path;
    int64_t deadline_ms = 0;
    CaptureStage stage = CaptureStage::kDiscovering;
    std::shared_ptr<CaptureWork> work;
    Reply reply;
  };
  std::map<uint64_t, PendingCapture> captures_;
  uint64_t next_capture_ = 1;
  bool capture_poll_armed_ = false;
  // The readings not answered yet, by serial.
  struct PendingReading {
    bool document = false;
    bool include_html = true;
    // The Reader channel's request ("" while RequestArticle runs, and once
    // the extension has answered).
    std::string request;
    Reply reply;
    // The whole reading's limit; the page as it was asked
    // for (the task's Browser, the tab, the target as given); the job in
    // the Distiller's queue (0: none yet).
    int64_t deadline_ms = 0;
    int64_t window = 0;
    int32_t tab = -1;
    std::string target_id;
    uint64_t job = 0;
    // The payload's inlineImages.
    bool inline_images = true;
  };
  std::map<uint64_t, PendingReading> readings_;
  // The documents whose images are being fetched, by the
  // reading's serial; and the fetcher when the browsers have none.
  struct PendingInlining {
    Reply reply;
    ReaderDocumentParts parts;
    int64_t window = 0;
    std::unique_ptr<ReaderImageInliner> inliner;
  };
  std::map<uint64_t, PendingInlining> inlinings_;
  struct NoImages final : ReaderImageFetcher {
    uint64_t Fetch(const std::string&,
                   std::function<void(HttpResponse)>) override {
      return 0;
    }
    void Cancel(uint64_t) override {}
  };
  NoImages no_images_;
  uint64_t next_reading_ = 1;
  // The Distiller's extractions, one at a time.
  DistillerQueue distiller_;
  // When the posted wakes of the readings' clock are due, and whether a
  // step of the queue is posted.
  std::multiset<int64_t> reader_wakes_;
  bool reader_turn_posted_ = false;
  AgentNotifications notifications_;
  // Stores the popup mode the user chose; may be empty.
  std::function<void(bool)> store_notification_mute_;
  // When the posted wakes of the cards' clock are due.
  std::multiset<int64_t> notification_wakes_;
};

// Calls AgentSpacesUi::RefreshScope when it goes, whichever way
// the scope it guards is left (the controller's Browser announcements, which
// return early in many places).
class AgentScopeRefresh {
 public:
  explicit AgentScopeRefresh(AgentSpacesUi& agents) : agents_(agents) {}
  ~AgentScopeRefresh() { agents_.RefreshScope(); }
  AgentScopeRefresh(const AgentScopeRefresh&) = delete;
  AgentScopeRefresh& operator=(const AgentScopeRefresh&) = delete;

 private:
  AgentSpacesUi& agents_;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_SPACES_UI_H_
