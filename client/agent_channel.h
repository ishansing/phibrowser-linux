// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_CHANNEL_H_
#define CLIENT_AGENT_CHANNEL_H_

#include <sys/types.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "client/access_controller.h"
#include "client/agent_access_host.h"
#include "client/agent_socket_files.h"
#include "client/agent_task_host.h"
#include "client/ui_channel.h"

namespace phi_client {

class ProcessTable;

// The framework's in-process DevTools transport as the channel uses it
// (phi_framework_api.h:1708-1717, contract at :1978-2036): the four calls
// are legal on ANY thread, the PhiDevToolsClient callbacks arrive on the UI
// thread, and a client object may be freed only after CloseSession for its
// session has returned. A seam so a unit test needs no framework.
class AgentDevTools {
 public:
  virtual ~AgentDevTools() = default;
  virtual uint64_t OpenSession(const char* target_id,
                               phi_framework::PhiDevToolsClient* client) = 0;
  virtual void SendMessage(uint64_t session,
                           const char* json,
                           size_t length) = 0;
  virtual void CloseSession(uint64_t session) = 0;
  // The discovery document for `path` in `out`; false when the framework
  // has none (or timed out). Never on the UI thread.
  virtual bool DiscoveryJson(const char* path, std::string* out) = 0;
  // Restricts what the session reaches to the targets of `windows`
  // (PhiFramework::SetDevToolsSessionScope, phi_framework_api.h:1687-1706;
  // any thread; `count` 0 sees nothing but the browser target).
  virtual void SetSessionScope(uint64_t session,
                               const int64_t* windows,
                               int count) = 0;
};

// The real one, over PhiFramework.
std::unique_ptr<AgentDevTools> FrameworkAgentDevTools(
    phi_framework::PhiFramework* framework);

// The master switch of agent control: both keys of PhiPreferences.json,
// both off by default (Mac needs both, AgentCDPListener.swift:20-26; the
// key names Mac's UserDefaults names, Windows phi_app_model.cc:154,
// :192-196). Turning Developer mode off turns the switch off.
inline constexpr BoolSettingKey kDeveloperModeEnabled{"PhiDeveloperModeEnabled",
                                                      false};
inline constexpr BoolSettingKey kCDPAgentAccessEnabled{
    "PhiCDPAgentAccessEnabled", false};
// "Profiles agents can use": the ids of the profiles agents may NOT use
// (Mac PhiPreferences.swift:549; Windows phi_app_model.h:317). Shown and
// stored by the settings window; agentSpace.create and listProfiles read it
// (AgentBrowsers::DisallowedProfiles).
inline constexpr StringListSettingKey kAgentDisallowedProfileIds{
    "PhiAgentDisallowedProfileIds"};
bool AgentControlSwitchOn(const GlobalPreferences& preferences);

struct AgentChannelOptions {
  // Concurrent connections; the next gets 429 (Windows
  // phi_control_server.cc:59).
  int max_connections = 16;
  // The request head: its size and the time a peer has to send it
  // (Windows :70-73, :735-755).
  size_t max_head_bytes = 1u << 20;
  int head_timeout_ms = 10000;
  // One WebSocket message; output queued for a peer that does not read
  // (Windows :61-64).
  size_t max_message_bytes = 16u << 20;
  size_t max_queued_bytes = 64u << 20;
  // How long Stop waits for the I/O thread before leaving it behind.
  int stop_wait_ms = 2000;
  // How long an answer from the UI thread may take before the I/O thread
  // answers `timeout` itself (a verb) or takes every target as invisible
  // (Windows kUiCallTimeoutMs, phi_control_dispatcher.cc:71-74), and how
  // long agentSpace.create's may (Windows kPendingReplyTimeoutMs, :76-80:
  // past the UI side's own 20 s create_timeout).
  int ui_call_timeout_ms = 180 * 1000;
  int create_timeout_ms = 40 * 1000;
  // How long a connection waits for the user's answer to "Agent access
  // request": the skill's own wait for its first request
  // (CONSENT_WAIT_MS, cdp.mjs:51-53; Windows WaitUiCall, :145-146, :324-326).
  int consent_timeout_ms = 180 * 1000;
  // How long after an agent's Page.captureScreenshot the channel sends its
  // own on the same session (16 to 200
  // ms release the agent's in about 0.22 s, the same instant does not).
  int capture_follow_up_ms = 50;
  // While an agent's capture is not answered the channel sends another one
  // this often, for at most this long after it forwarded the agent's. The
  // interval is longer than a hidden page's ordinary capture takes (about
  // 1.1 s); the limit is the skill's own wait for a screenshot (helpers.mjs,
  // 30 s).
  int capture_repeat_ms = 2000;
  int capture_repeat_limit_ms = 30000;
  // The clock of the captures above, for a test to move. Null:
  // std::chrono::steady_clock.
  std::function<std::chrono::steady_clock::time_point()> now;
  // The uid a peer must have (SO_PEERCRED); Phi's own.
  uid_t peer_uid = static_cast<uid_t>(-1);  // -1: geteuid().
  // Fills a buffer with random bytes; false when there is no working
  // random source (then nothing is served, Windows :785-797). Null: the
  // kernel's (getrandom).
  std::function<bool(uint8_t* data, size_t size)> random;
  // What the agent walk behind a /phi-agent connection reads,
  // on a thread of its own. Null: /proc.
  std::shared_ptr<const ProcessTable> process_table;
};

// The agent control channel: a Unix socket the CLIENT owns through which a
// local AI agent drives the browser (Mac AgentCDPListener, a Unix socket;
// Windows PhiControlServer, a named pipe). It is up for the whole run,
// switch on or off ("a doorbell, not the door", AgentCDPListener.swift:
// 20-26); every connection passes, in this order, the connection cap
// (429), the peer's uid (closed), the launch token (403) and the master
// switch (403) (Windows :969-997), and then reaches /json/version, a
// /json/list cut down to the pages of its agent tasks, a CDP session (the
// browser target, or one of those pages) whose scope is its tasks'
// Browsers, or the client's own /phi-agent verbs.
//
// Threads: every method on the UI thread. One I/O thread polls the listening
// socket and every connection; the DevTools callbacks only queue a copy and
// wake it, and never wait for it. What needs the UI thread (a task verb,
// which targets a capability may see) is posted through a UiChannel, which
// polls while the switch is on, and answered when the UI thread is done: the
// I/O thread never waits for it. The agent behind a /phi-agent upgrade is
// walked for on one more thread, one upgrade at a time, and the 101 written
// when it is found: a walk that hangs holds up the later
// upgrades only, and Stop does not wait for it.
class AgentChannel : public AgentTaskObserver {
 public:
  explicit AgentChannel(AgentChannelOptions options = {});
  ~AgentChannel() override;  // Stop().
  AgentChannel(const AgentChannel&) = delete;
  AgentChannel& operator=(const AgentChannel&) = delete;

  // Makes the launch token and capability, the socket directory, the
  // socket and the pointer file, and starts the I/O thread. False (and
  // nothing served, nothing left on disk) when any of it fails or the
  // channel was started before. The I/O thread shares `devtools`, so a
  // thread Stop had to leave behind never outlives it.
  bool Start(std::shared_ptr<AgentDevTools> devtools,
             const std::string& user_data_dir,
             std::string_view xdg_runtime_dir);

  // The master switch's current value (AgentControlSwitchOn), pushed by the
  // UI thread whenever the settings change; it may come before Start. Off
  // until the first push.
  void SetSwitch(bool on);
  bool switch_on() const { return switch_on_; }
  // Cuts every connection that was let in or is held for the user's answer,
  // whatever the switch says: Developer mode turned off is a kill switch
  // even when the agents' switch was off already (Mac
  // AppController+Settings.swift:54-90).
  void Sever();

  // Closes every connection and its DevTools session, removes the pointer
  // file, the socket and its directory. Waits at most
  // `options.stop_wait_ms` for the I/O thread. Idempotent.
  void Stop();

  // Where it listens; empty before a successful Start.
  const AgentSocketPaths& paths() const { return paths_; }

  // How the I/O thread reaches the UI thread: a UiChannel over `poster`,
  // retained while the switch is on. Before Start; `poster` outlives the
  // channel. Without one, a task verb answers `internal`.
  void SetUiPoster(UiPoster* poster);
  // Who answers the task verbs and which targets a capability sees; it
  // outlives the channel. Null: nobody (task verbs answer `internal`, no
  // page is visible).
  void SetTaskHost(AgentTaskHost* host);
  // Who asks the user when a connection comes while the switch is off;
  // set before Start, and it outlives the channel. Null: nobody
  // (such a connection is refused, 403).
  void SetAccessHost(AgentAccessHost* host);

  // AgentTaskObserver: the scope and the tasks per capability, as the UI
  // thread has them now.
  void OnAgentTasksChanged(const AgentTaskSnapshot& snapshot) override;
  // AgentTaskObserver: pushed to the control connections of `owner`.
  void OnAgentEvent(const std::string& owner,
                    const std::string& type,
                    const std::string& payload_json) override;

  struct Core;

 private:
  void HoldUi(bool hold);

  const AgentChannelOptions options_;
  AgentSocketPaths paths_;
  bool switch_on_ = false;
  std::shared_ptr<UiChannel> ui_;
  bool ui_held_ = false;
  AgentTaskHost* host_ = nullptr;
  AgentAccessHost* access_host_ = nullptr;
  AgentTaskSnapshot snapshot_;
  std::shared_ptr<Core> core_;
  std::thread thread_;
  // The agent walks of /phi-agent upgrades.
  std::thread resolver_thread_;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_CHANNEL_H_
