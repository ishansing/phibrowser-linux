// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The entry points the framework's Linux loader looks up in libphi_client.so:
// the two of the shared framework ABI (phi_framework_api.h,
// "PhiClientCreateDelegate" and PhiClientAbiVersionFn) and the two of the
// Linux shell interface (phi_linux_shell_api.h, "PhiClientLinuxShellAbiVersion"
// and "PhiClientBindLinuxShell"). exports.map keeps every other symbol local.

#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/access_state.h"
#include "client/agent_capture_files.h"
#include "client/agent_channel.h"
#include "client/auth_wiring.h"
#include "client/client_delegate.h"
#include "client/curl_http_client.h"
#include "client/default_browser.h"
#include "client/exit_flush_guard.h"
#ifdef PHI_CLIENT_OVERLAY_DEMO
#include "client/demo/overlay_demo.h"
#endif
#include "client/about_window.h"
#include "client/framework_tab_backend.h"
#include "client/link_opener.h"
#include "client/linux_shell_controller.h"
#include "client/log_file.h"
#include "client/onboarding_window.h"
#include "client/reader_image_inliner.h"
#include "client/resources.h"
#include "client/settings_window.h"
#include "client/shell_ui_poster.h"
#include "client/skill_installer.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/telemetry_uploader.h"
#include "client/ui_channel.h"

namespace {

// The objects the framework is handed live until the process ends: the header
// says so, and the framework may call them during shutdown, after static
// destructors have run. So they are deliberately leaked heap objects held in
// constant-initialized pointers, never destroyed at exit; neither side deletes
// the other's object. The framework asks for each once; a second request (only
// a unit test makes one) replaces the first.
phi_client::ClientDelegate* g_delegate = nullptr;
phi_client::LinuxShellController* g_shell = nullptr;
phi_client::FrameworkTabBackend* g_tab_backend = nullptr;
phi_client::OnboardingWindow* g_onboarding = nullptr;
phi_client::SettingsWindow* g_settings = nullptr;
phi_client::AboutWindow* g_about = nullptr;
phi_client::AuthWiring* g_auth = nullptr;
phi_client::LinkOpener* g_links = nullptr;
phi_client::DefaultBrowser* g_default_browser = nullptr;
// Where the downloads page's file checks run: made at the first bind and
// never freed, as the channel and its poster (the default-browser card's
// reads do the same).
phi_client::OffUiThread* g_downloads_off_ui = nullptr;
// Where a saved article's images come from.
phi_client::CurlReaderImageFetcher* g_reader_images = nullptr;

// The browser's own command line, as the framework parsed it: each argument
// then a NUL (phi_linux_shell_api.h rule 39).
class CommandLineSink final : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

std::string ReadCommandLine(phi_framework::PhiLinuxShellHost* host) {
  CommandLineSink sink;
  host->GetCommandLineArguments(&sink);
  return sink.text;
}

// The framework tells the client nothing when the process is going away (its
// own AppTerminating callback, linux_shell_host.cc, is not forwarded through
// the Linux shell interface), so the library asks for the exit itself: a
// write the worker has not tried yet (a sign-out's remove) is finished first,
// so the token cannot outlive a sign-out. Bounded by the keyring client's
// per-call limit; it uses nothing of Chromium, only the worker's own D-Bus
// connection.
//
// Only in the process that registered it: a forked child that calls exit()
// would otherwise wait for a worker thread that does not exist in it.
pid_t g_exit_flush_pid = 0;

void FlushTokenWritesAtExit() {
  if (g_auth && phi_client::ShouldFlushAtExit(g_exit_flush_pid, getpid())) {
    g_auth->FlushTokenWrites();
  }
}

// The agent control channel. Never freed: its I/O thread may
// outlive a Stop that could not wait for it. At exit it closes its
// connections and removes its files; only in the process that registered
// the handler, so a forked child that calls exit() cannot remove the
// parent's socket. The wait for the I/O thread is bounded
// (AgentChannelOptions::stop_wait_ms).
phi_client::AgentChannel* g_agent = nullptr;
pid_t g_agent_exit_pid = 0;

void StopAgentChannelAtExit() {
  if (g_agent && phi_client::ShouldFlushAtExit(g_agent_exit_pid, getpid())) {
    g_agent->Stop();
    // The window pictures agents were handed.
    phi_client::RemoveRememberedAgentCaptures();
  }
}

// The browser's log file: from OnFrameworkReady on,
// the standard error also goes to <user data dir>/Phi/PhiLogs (Mac's
// directory, Logging.swift:149-154). Never freed: the framework may log
// during shutdown, after static destructors have run.
phi_client::LogFile* g_log_file = nullptr;
pid_t g_log_exit_pid = 0;

// At exit: what was written up to now reaches the file and the terminal.
// Registered before the library's other exit handlers, so it runs after them
// and their lines are in the file too. Only in the process that registered
// it: a forked child has no reader thread to wait for.
void StopLogFileAtExit() {
  if (g_log_file && phi_client::ShouldFlushAtExit(g_log_exit_pid, getpid())) {
    g_log_file->Stop();
  }
}

// The data core's interface version, from a call into it through the
// runtime kernel: the proof that the Rust code
// runs in this process. Logged once, by
// StartLogFile, so that the line is in the log file too.
void LogDataCoreVersion() {
  uint32_t major = 0;
  uint32_t minor = 0;
  if (phi_client::DataCoreAbiVersion(&major, &minor)) {
    std::fprintf(stderr, "[PhiClient] data core %u.%u\n", major, minor);
  } else {
    std::fprintf(stderr, "[PhiClient] data core: no version\n");
  }
}

// The analytics' queue: at exit it is
// written to its file once, with what is in flight, to be sent at the next
// start; no network, no wait. Only in the process that registered it, as
// its neighbours.
pid_t g_telemetry_exit_pid = 0;

void WriteTelemetrySpoolAtExit() {
  if (g_delegate &&
      phi_client::ShouldFlushAtExit(g_telemetry_exit_pid, getpid())) {
    g_delegate->WriteTelemetrySpoolAtExit();
  }
}

// The data core's mounts: at exit each is asked to
// close and the exit waits a bounded time for them
// (mount_source.h kDataCoreExitWaitMs). Only in the process that registered
// it, as its neighbours.
pid_t g_data_core_exit_pid = 0;

void CloseDataCoreAtExit() {
  if (phi_client::ShouldFlushAtExit(g_data_core_exit_pid, getpid())) {
    phi_client::CloseDataCoreMountsAtExit();
  }
}

void StartLogFile(const std::string& user_data_dir) {
  if (g_log_file) {
    return;
  }
  std::unique_ptr<phi_client::LogFile> log = phi_client::LogFile::Start(
      STDERR_FILENO, phi_client::PhiLogsDirectory(user_data_dir));
  if (log) {  // Else Start said why on the standard error.
    g_log_file = log.release();
    // The name only: the log goes into feedback reports, and the directories
    // of the path name the user.
    const std::string path = g_log_file->path();
    std::fprintf(stderr, "[PhiClient] log file: %s\n",
                 path.substr(path.rfind('/') + 1).c_str());
  }
  LogDataCoreVersion();
}

#ifdef PHI_CLIENT_OVERLAY_DEMO
phi_client::OverlayDemo* g_demo = nullptr;
#endif

}  // namespace

extern "C" __attribute__((visibility("default"))) uint32_t
PhiClientAbiVersion() {
  return phi_framework::kPhiFrameworkAbiVersion;
}

// The Windows client returns its coordinator's delegate here
// (phi_client_main_win.cc:91).
extern "C"
    __attribute__((visibility("default"))) phi_framework::PhiFrameworkDelegate*
    PhiClientCreateDelegate() {
  delete g_delegate;
  g_delegate = new phi_client::ClientDelegate();
  g_delegate->EnableSpaces();
  // The access state. The command line it reads --skip-onboarding
  // from comes from the framework at PhiClientBindLinuxShell, which is called
  // before OnFrameworkReady; with no shell interface there is no onboarding
  // window, and nothing is withheld.
  g_delegate->EnableAccess({});
  return g_delegate;
}

extern "C" __attribute__((visibility("default"))) uint32_t
PhiClientLinuxShellAbiVersion() {
  return phi_framework::kPhiLinuxShellAbiVersion;
}

// The header guarantees the order: this is called after PhiClientCreateDelegate
// returned a delegate and before its OnFrameworkReady (phi_linux_shell_api.h,
// comment at its top). The delegate is therefore there to receive the shell;
// a null one is only possible in a unit test that binds first.
extern "C"
    __attribute__((visibility("default"))) phi_framework::PhiLinuxShellDelegate*
    PhiClientBindLinuxShell(phi_framework::PhiLinuxShellHost* host) {
  // The agent channel outlives the controller that answers its task verbs:
  // it forgets it before it goes.
  if (g_agent) {
    g_agent->SetTaskHost(nullptr);
  }
  // The account's store outlives the controller: the delegate stops its
  // notices before the controller goes.
  if (g_delegate) {
    g_delegate->SetShell(nullptr);
  }
  delete g_shell;
  delete g_tab_backend;
  g_tab_backend = new phi_client::FrameworkTabBackend();
  g_tab_backend->SetShellHost(host);
  g_shell = new phi_client::LinuxShellController(
      host, &phi_client::FindEmbeddedResource,
      phi_framework::kPhiFrameworkAbiVersion,
      phi_framework::kPhiLinuxShellAbiVersion);
  g_shell->SetTabBackend(g_tab_backend);
  // The downloads page's file checks run on worker threads that answer
  // through a channel over this host, as the default-browser card's reads.
  if (!g_downloads_off_ui) {
    g_downloads_off_ui =
        new phi_client::OffUiThread(phi_client::WorkerThreadPostingTo(
            std::make_shared<phi_client::UiChannel>(
                new phi_client::ShellUiPoster(host))));
  }
  g_shell->SetDownloadsOffUiThread(*g_downloads_off_ui);
#ifdef PHI_CLIENT_OVERLAY_DEMO
  // Only in the development library of `build-client.py --overlay-demo`.
  delete g_demo;
  g_demo = new phi_client::OverlayDemo(g_shell);
  g_shell->SetExtraShortcuts(g_demo);
  g_demo->SetSignOut([] {
    if (g_delegate && g_delegate->access()) {
      g_delegate->access()->SignOut();
    }
  });
  g_demo->SetAutoArchiveScan([] {
    if (g_delegate) {
      g_delegate->DemoAutoArchiveScanSoon();
    }
  });
#endif
  delete g_onboarding;
  g_onboarding = new phi_client::OnboardingWindow(host);
  g_shell->SetOnboarding(g_onboarding);
  delete g_about;
  g_about = new phi_client::AboutWindow(host);
  g_shell->SetAbout(g_about);
  delete g_settings;
  g_settings = new phi_client::SettingsWindow(host);
  g_shell->SetSettings(g_settings);
  if (g_delegate) {
    g_delegate->SetShell(g_shell);
    g_delegate->SetTabBackend(g_tab_backend);
    g_delegate->SetOnboardingPresenter(g_onboarding);
    g_delegate->SetOnboardingWindow(g_onboarding);
    g_delegate->SetSettingsWindow(g_settings);
    g_delegate->SetAboutWindow(g_about);
    const std::vector<std::string> arguments =
        phi_client::SplitNulSeparated(ReadCommandLine(host));
    g_delegate->SetCommandLine(arguments);
    // The first of the library's exit handlers, so it runs last.
    g_log_exit_pid = getpid();
    static const int kLogRegistered = std::atexit(&StopLogFileAtExit);
    (void)kLogRegistered;
    g_delegate->SetLogFileStarter(&StartLogFile);
    // Registered after the log file's, so it runs before it.
    // The analytics configuration: beside the
    // executable, where the package puts it (tools/make_package.py
    // --telemetry-config), as the bundled skill directory is found.
    g_delegate->SetTelemetryConfigPath(
        phi_client::BesideExecutable(phi_client::kTelemetryConfigName));
    g_telemetry_exit_pid = getpid();
    static const int kTelemetryRegistered =
        std::atexit(&WriteTelemetrySpoolAtExit);
    (void)kTelemetryRegistered;
    // Registered after the log file's, so it runs before it and its line
    // reaches the file.
    g_data_core_exit_pid = getpid();
    static const int kDataCoreRegistered = std::atexit(&CloseDataCoreAtExit);
    (void)kDataCoreRegistered;
    // The sign-in: the HTTP client and the session, once there is a host to
    // post to. Never freed (the framework may call during shutdown).
    delete g_auth;
    g_auth = new phi_client::AuthWiring(host, arguments);
    g_exit_flush_pid = getpid();
    static const int kRegistered = std::atexit(&FlushTokenWritesAtExit);
    (void)kRegistered;
    g_delegate->SetAuthWiring(g_auth);
    delete g_links;
    g_links =
        new phi_client::LinkOpener(host, phi_client::LinkOpener::XdgOpen(),
                                   phi_client::LinkOpener::WaitNoHang());
    g_delegate->SetLinkOpener(g_links);
    // The settings window's default-browser card: the desktop
    // file name the launcher exports (tools/phi-browser.sh.in), read once;
    // its reads run on worker threads that answer through a channel over
    // this host. Never freed, as the channel and its poster.
    if (!g_default_browser) {
      const char* desktop = std::getenv("CHROME_DESKTOP");
      g_default_browser = new phi_client::DefaultBrowser(
          desktop ? desktop : "", phi_client::SpawnCommands(),
          phi_client::WorkerThreadPostingTo(
              std::make_shared<phi_client::UiChannel>(
                  new phi_client::ShellUiPoster(host))));
    }
    g_delegate->SetDefaultBrowser(g_default_browser);
    // The images of an article an agent saves: the
    // client's HTTP client with the images' limits, on its own
    // I/O thread, answering through a channel over this host. Never freed,
    // as the sign-in's client: nothing is joined at exit.
    if (!g_reader_images) {
      g_reader_images =
          new phi_client::CurlReaderImageFetcher(new phi_client::CurlHttpClient(
              new phi_client::UiChannel(new phi_client::ShellUiPoster(host)),
              phi_client::ReaderImageHttpOptions()));
    }
    g_delegate->SetReaderImageFetcher(g_reader_images);
    // Started by the delegate at OnFrameworkReady.
    if (!g_agent) {
      g_agent = new phi_client::AgentChannel();
      // How its I/O thread reaches the UI thread; never freed,
      // as the channel.
      g_agent->SetUiPoster(new phi_client::ShellUiPoster(host));
      g_agent_exit_pid = getpid();
      static const int kAgentRegistered = std::atexit(&StopAgentChannelAtExit);
      (void)kAgentRegistered;
    }
    g_delegate->SetAgentChannel(g_agent);
  }
  return g_shell;
}

static_assert(std::is_same_v<decltype(&PhiClientAbiVersion),
                             phi_framework::PhiClientAbiVersionFn>);
static_assert(std::is_same_v<decltype(&PhiClientCreateDelegate),
                             phi_framework::PhiClientCreateDelegateFn>);
