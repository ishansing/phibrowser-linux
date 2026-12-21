// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Loads libphi_client.so the way the framework's Linux loader does
// (phi_client_loader_linux.cc:95 on linux/m1: dlopen with RTLD_NOW |
// RTLD_LOCAL), resolves the two ABI entry points, checks the version against
// the framework header and calls PhiClientCreateDelegate; resolves the two
// Linux shell entry points, checks their version against
// phi_linux_shell_api.h and binds a host that records what the client does
// (the shell it opens must be created, shown and answer the page's ready with
// the state). No browser needed.
//
//   phi_load_test LIBRARY
//
// Exits 0 only when every step worked; says which step failed otherwise.

#include <dlfcn.h>

#include <stdlib.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "chrome/browser/phinomenon/phi_framework/phi_framework_api.h"
#include "chrome/browser/phinomenon/phi_framework/phi_ids.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"

namespace {

int Fail(const char* step, const char* detail) {
  std::fprintf(stderr, "phi_load_test: %s failed: %s\n", step, detail);
  return 1;
}

class Sink : public phi_framework::PhiStringSink {
 public:
  void Append(const char* data, size_t length) override {
    text.append(data, length);
  }
  std::string text;
};

// A host that opens one shell and keeps the last state posted to its page.
class RecordingHost : public phi_framework::PhiLinuxShellHost {
 public:
  phi_framework::ShellId CreateShell(int32_t, int32_t) override {
    ++created;
    return 7;
  }
  phi_framework::ShellId CreateShellOfKind(int32_t, int32_t, int32_t) override {
    ++created;
    return 7;
  }
  void GetCommandLineArguments(phi_framework::PhiStringSink*) override {}
  void RequestQuit() override {}
  const char* RecentVisitedPagesJson(int64_t) override { return "[]"; }
  void SetOverlayMargin(phi_framework::ShellId,
                        int32_t,
                        int32_t,
                        int32_t,
                        int32_t) override {}
  bool ChooseFolder(phi_framework::ShellId, const char*, const char*) override {
    return false;
  }
  phi_framework::ShellId CreateShellAt(int32_t,
                                       int32_t,
                                       int32_t,
                                       int32_t,
                                       int32_t) override {
    return 0;
  }
  bool ChooseFiles(phi_framework::ShellId, const char*, const char*) override {
    return false;
  }
  bool ShowItemInFolder(const char*) override { return false; }
  bool ShowPanel(phi_framework::ShellId, int64_t, bool) override {
    return false;
  }
  void HidePanel(phi_framework::ShellId, int64_t) override {}
  void FocusPanel(phi_framework::ShellId, int64_t) override {}
  int32_t CreatePagePanel(phi_framework::ShellId, const char*) override {
    return 0;
  }
  void DestroyPagePanel(phi_framework::ShellId, int32_t) override {}
  bool ShowPagePanel(phi_framework::ShellId,
                     int32_t,
                     int64_t,
                     phi_framework::TabId,
                     int32_t,
                     bool) override {
    return false;
  }
  void HidePagePanel(phi_framework::ShellId, int32_t) override {}
  void FocusPagePanel(phi_framework::ShellId, int32_t) override {}
  bool PostToPagePanel(phi_framework::ShellId, int32_t, const char*) override {
    return false;
  }
  bool ShowPanelAt(phi_framework::ShellId,
                   int64_t,
                   int32_t,
                   int32_t,
                   int32_t,
                   int32_t,
                   int32_t,
                   bool) override {
    return false;
  }
  int64_t QueryProfileDownloads(const char*) override { return 0; }
  bool ProfileDownloadAction(const char*, const char*, const char*) override {
    return false;
  }
  int32_t TabDialogState(int64_t, phi_framework::TabId) override {
    return phi_framework::kTabDialogNone;
  }
  bool TriggerExtensionActionInShell(phi_framework::ShellId,
                                     int64_t,
                                     const char*,
                                     int32_t,
                                     int32_t,
                                     int32_t,
                                     int32_t) override {
    return false;
  }
  bool ShowExtensionContextMenuInShell(phi_framework::ShellId,
                                       int64_t,
                                       const char*,
                                       int32_t,
                                       int32_t,
                                       uint64_t,
                                       void (*)(uint64_t)) override {
    return false;
  }
  void ShowShell(phi_framework::ShellId shell, bool) override { shown = shell; }
  void CloseShell(phi_framework::ShellId shell) override { closed = shell; }
  void RequestCloseShell(phi_framework::ShellId shell) override {
    close_requested = shell;
  }
  bool PostToShellPage(phi_framework::ShellId, const char* json) override {
    // Events follow the state: a dialog this start opens is told as one.
    if (std::strstr(json, "\"type\":\"state\"")) {
      std::snprintf(posted, sizeof(posted), "%s", json);
    }
    return true;
  }
  void SetReservedKeys(const phi_framework::PhiShellChord*, size_t) override {}
  void FocusShellPage(phi_framework::ShellId) override {}
  void FocusPresentedInstance(phi_framework::ShellId) override {}
  void UnpresentInstance(phi_framework::ShellId) override {}
  bool ShowOverlay(phi_framework::ShellId shell,
                   int32_t,
                   int32_t,
                   int32_t,
                   int32_t,
                   bool) override {
    overlay_shell = shell;
    return true;
  }
  void HideOverlay(phi_framework::ShellId) override {}
  void CloseInstanceWithoutUnload(phi_framework::ShellId, int64_t) override {}
  void ShellWindowAction(phi_framework::ShellId, int32_t) override {}
  void SetShellIslandColors(phi_framework::ShellId,
                            uint32_t,
                            uint32_t,
                            uint32_t) override {}
  void SetShellIslandEnabled(phi_framework::ShellId, bool) override {}
  bool GetMetricsReporting(phi_framework::PhiStringSink*) override {
    return false;
  }
  int64_t QueryStoredFavicon(int64_t, const char*) override { return 0; }
  void SetShellContentCover(phi_framework::ShellId, int32_t, int32_t) override {
  }
  void GetChromiumAccelerators(phi_framework::PhiStringSink*) override {}
  void MovePinnedExtension(int64_t, const char*, int32_t) override {}
  bool ShowOverlayWithRegions(phi_framework::ShellId,
                              const phi_framework::PhiOverlayPlacement*,
                              const phi_framework::PhiShellRect*,
                              size_t,
                              bool) override {
    return true;
  }
  void RequestShellAttention(phi_framework::ShellId, bool) override {}
  bool PostToOverlay(phi_framework::ShellId, const char*) override {
    return true;
  }
  void PostTask(phi_framework::ShellTask, void*, int32_t) override {}
  bool PostTaskFromAnyThread(phi_framework::ShellTask, void*) override {
    return true;
  }
  bool PresentInstance(phi_framework::ShellId shell,
                       int64_t window_id) override {
    presented_shell = shell;
    presented_window = window_id;
    return true;
  }
  void SetShellContentRect(phi_framework::ShellId shell,
                           int32_t x,
                           int32_t y,
                           int32_t width,
                           int32_t height) override {
    rect_shell = shell;
    rect[0] = x;
    rect[1] = y;
    rect[2] = width;
    rect[3] = height;
  }

  phi_framework::ShellId overlay_shell = 0;
  int created = 0;
  phi_framework::ShellId presented_shell = 0;
  int64_t presented_window = 0;
  phi_framework::ShellId rect_shell = 0;
  int32_t rect[4] = {};
  phi_framework::ShellId shown = 0;
  phi_framework::ShellId closed = 0;
  phi_framework::ShellId close_requested = 0;
  char posted[1024] = {};
};

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    return Fail("arguments", "usage: phi_load_test LIBRARY");
  }
  void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!library) {
    return Fail("dlopen", dlerror());
  }
  void* version_symbol = dlsym(library, "PhiClientAbiVersion");
  if (!version_symbol) {
    return Fail("dlsym PhiClientAbiVersion", dlerror());
  }
  void* create_symbol = dlsym(library, "PhiClientCreateDelegate");
  if (!create_symbol) {
    return Fail("dlsym PhiClientCreateDelegate", dlerror());
  }
  const uint32_t version =
      reinterpret_cast<phi_framework::PhiClientAbiVersionFn>(version_symbol)();
  if (version != phi_framework::kPhiFrameworkAbiVersion) {
    std::fprintf(stderr,
                 "phi_load_test: PhiClientAbiVersion() is %u, the framework "
                 "header says %u\n",
                 version,
                 static_cast<unsigned>(phi_framework::kPhiFrameworkAbiVersion));
    return 1;
  }
  phi_framework::PhiFrameworkDelegate* delegate =
      reinterpret_cast<phi_framework::PhiClientCreateDelegateFn>(
          create_symbol)();
  if (!delegate) {
    return Fail("PhiClientCreateDelegate", "returned null");
  }

  void* shell_version_symbol = dlsym(library, "PhiClientLinuxShellAbiVersion");
  if (!shell_version_symbol) {
    return Fail("dlsym PhiClientLinuxShellAbiVersion", dlerror());
  }
  void* bind_symbol = dlsym(library, "PhiClientBindLinuxShell");
  if (!bind_symbol) {
    return Fail("dlsym PhiClientBindLinuxShell", dlerror());
  }
  const uint32_t shell_version =
      reinterpret_cast<uint32_t (*)()>(shell_version_symbol)();
  if (shell_version != phi_framework::kPhiLinuxShellAbiVersion) {
    std::fprintf(
        stderr,
        "phi_load_test: PhiClientLinuxShellAbiVersion() is %u, the "
        "framework header says %u\n",
        shell_version,
        static_cast<unsigned>(phi_framework::kPhiLinuxShellAbiVersion));
    return 1;
  }

  // The loader's order: bind, OnFrameworkReady, OnProfileLoaded.
  RecordingHost host;
  phi_framework::PhiLinuxShellDelegate* shell =
      reinterpret_cast<phi_framework::PhiLinuxShellDelegate* (*)(
          phi_framework::PhiLinuxShellHost*)>(bind_symbol)(&host);
  if (!shell) {
    return Fail("PhiClientBindLinuxShell", "returned null");
  }
  // The library opens the account's store under the user data directory:
  // a directory of its own, removed at the end.
  char data_dir[] = "/tmp/phi_load_test_XXXXXX";
  if (!mkdtemp(data_dir)) {
    return Fail("mkdtemp", "no temporary user data directory");
  }
  struct Cleanup {
    const char* dir;
    ~Cleanup() {
      std::error_code ignored;
      std::filesystem::remove_all(dir, ignored);
    }
  } cleanup{data_dir};
  // The test drives a Phi window, so the data directory holds a saved guest
  // choice: no onboarding, whatever the build channel.
  const std::filesystem::path phi_dir = std::filesystem::path(data_dir) / "Phi";
  std::filesystem::create_directories(phi_dir);
  std::ofstream(phi_dir / "PhiPreferences.json")
      << R"({"schema":1,"guestModeEnabled":true})";
  delegate->OnFrameworkReady(nullptr, data_dir);
  delegate->OnProfileLoaded("Default");
  if (host.created != 1 || host.shown != 7) {
    return Fail("OnProfileLoaded", "did not create and show one shell");
  }
  // Space instances: the shell takes a Browser, presents it, claims its show
  // and follows the page's content rectangle.
  if (shell->OnBrowserNeedsShell(100) != 7) {
    return Fail("OnBrowserNeedsShell", "did not answer with the open shell");
  }
  phi_framework::WindowCreation creation;
  creation.window = phi_framework::WindowId{100};
  creation.kind = phi_framework::WindowKind::kUser;
  creation.profile_id = "Default";  // The default Space's profile.
  delegate->OnBrowserWindowCreated(creation);
  if (host.presented_shell != 7 || host.presented_window != 100) {
    return Fail("OnBrowserWindowCreated", "did not present the instance");
  }
  bool handled = false;
  delegate->OnHostedWindowShow(100, true, &handled);
  if (!handled) {
    return Fail("OnHostedWindowShow", "did not claim the presented instance");
  }
  shell->OnShellPageMessage(
      7,
      "{\"v\":1,\"type\":\"content_rect\",\"x\":240,\"y\":0,\"width\":1040,"
      "\"height\":800}");
  if (host.rect_shell != 7 || host.rect[0] != 240 || host.rect[2] != 1040) {
    return Fail("content_rect", "was not forwarded to SetShellContentRect");
  }
  delegate->OnBrowserWindowClosing(100);

  shell->OnShellPageReady(7);
  char expected[2048];
  // The client writes its JSON with sorted keys.
  std::snprintf(
      expected, sizeof(expected),
      "{\"state\":{\"bookmarks\":{\"expanded\":true,\"items\":[],"
      "\"shown\":false,\"title\":\"Default\"},"
      "\"download_indicator\":{\"active\":false,\"permille\":0,"
      "\"started\":0},\"extensions\":{\"items\":[]},"
      "\"footer_buttons\":{\"account\":\"guest\",\"avatar\":0,"
      "\"downloads\":true,\"feedback\":true,\"profile\":true},"
      "\"layout_mode\":\"balanced\","
      "\"nav\":{\"can_go_back\":false,\"can_go_forward\":false,"
      "\"copy_url\":\"\",\"loading\":false,\"not_secure\":\"\","
      "\"page_color\":\"\",\"progress\":1,"
      "\"reader\":false,\"title\":\"\",\"url\":\"\"},"
      "\"new_tabs_at_top\":false,\"pinned\":{\"items\":[]},"
      "\"placeholder\":{\"active\":false},\"sidebar\":{\"width\":240},"
      "\"spaces\":{\"current\":\"default-space\",\"items\":[{"
      "\"color\":\"#3A6FF8\",\"icon\":\"phi:phi-icon-view-grid-add\","
      "\"id\":\"default-space\",\"name\":\"Default\",\"profile\":\"\","
      "\"profile_id\":\"Default\",\"theme\":\"\"}],\"profiles\":[]},"
      "\"tab_indicators\":{\"open\":false,\"unloaded\":true},"
      "\"tabs\":{\"items\":[]},"
      "\"versions\":{\"framework_abi\":%u,\"shell_abi\":%u}},"
      "\"type\":\"state\",\"v\":1}",
      version, shell_version);
  if (std::strcmp(host.posted, expected) != 0) {
    std::fprintf(stderr, "phi_load_test: state sent %s, expected %s\n",
                 host.posted, expected);
    return 1;
  }
  // The overlay (TO-1): its page is served like the shell page, and the
  // events of its page are accepted.
  Sink overlay_page;
  bool found = false;
  shell->GetShellResource("/overlay.html", &overlay_page, &found);
  if (!found ||
      overlay_page.text.find("assets/overlay-") == std::string::npos) {
    return Fail("GetShellResource", "no /overlay.html page");
  }
  shell->OnOverlayReady(7);
  shell->OnOverlayMessage(7, "{\"t\":\"load-test\"}");
  shell->OnOverlayDismissed(7, 1);
  shell->OnShellCloseRequested(7);
  if (host.close_requested != 7 || host.closed != 0) {
    return Fail("OnShellCloseRequested", "did not request the close");
  }
  std::printf(
      "phi_load_test: %s loaded; ABI version %u; shell ABI version "
      "%u; state sent\n",
      argv[1], version, shell_version);
  dlclose(library);
  return 0;
}
