// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The fixture of the Incognito Space controller tests: the controller with the
// fake framework, a store that fails a test when it is given an Incognito
// Space, and the helpers that drive and read it. In a namespace of its own:
// other tests have fakes of the same names.

#ifndef CLIENT_TEST_INCOGNITO_SPACE_FIXTURE_H_
#define CLIENT_TEST_INCOGNITO_SPACE_FIXTURE_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/values.h"
#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/linux_shell_controller.h"
#include "client/profile_list.h"
#include "client/space_model.h"
#include "client/test/fake_command_host.h"
#include "client/test/fake_overlay_port.h"
#include "client/test/fake_shell_host.h"
#include "client/test/fake_space_host.h"
#include "client/test/fake_tab_backend.h"
#include "client/test/framework_driver.h"
#include "client/test/overlay_message.h"
#include "client/test/state_message.h"
#include "gtest/gtest.h"

namespace phi_client::incognito_space_test {

using phi_framework::ShellId;

constexpr uint32_t kCtrl = phi_framework::kShellKeyCtrl;
constexpr uint32_t kAlt = phi_framework::kShellKeyAlt;
constexpr int32_t kVkN = 0x4E;
constexpr int32_t kVk1 = 0x31;
constexpr int32_t kVkRight = 0x27;
constexpr int32_t kVkLeft = 0x25;

constexpr char kFirst[] = "space.incognito.1";
constexpr char kSecond[] = "space.incognito.2";

// The store side must never see an Incognito Space: any id with the prefix
// reaching it fails the test.
class GuardedSource : public FakeSpaceSource {
 public:
  void SaveLastActiveSpace(const std::string& space_id) override {
    Guard("SaveLastActiveSpace", space_id);
    FakeSpaceSource::SaveLastActiveSpace(space_id);
  }
  std::string CreateSpace(const SpaceInfo& space,
                          const std::string& after_space_id) override {
    Guard("CreateSpace", after_space_id);
    return FakeSpaceSource::CreateSpace(space, after_space_id);
  }
  bool UpdateSpace(const std::string& space_id,
                   const std::optional<std::string>& name,
                   const std::optional<std::string>& icon) override {
    Guard("UpdateSpace", space_id);
    return FakeSpaceSource::UpdateSpace(space_id, name, icon);
  }
  bool SetSpaceTheme(const std::string& space_id,
                     const std::string& theme) override {
    Guard("SetSpaceTheme", space_id);
    return FakeSpaceSource::SetSpaceTheme(space_id, theme);
  }
  bool DeleteSpace(const std::string& space_id,
                   const std::string& new_default_space) override {
    Guard("DeleteSpace", space_id);
    Guard("DeleteSpace", new_default_space);
    return FakeSpaceSource::DeleteSpace(space_id, new_default_space);
  }
  bool ChangeSpaceProfile(const std::string& space_id,
                          const std::string& profile_id) override {
    Guard("ChangeSpaceProfile", space_id);
    return FakeSpaceSource::ChangeSpaceProfile(space_id, profile_id);
  }

 private:
  static void Guard(const char* call, const std::string& id) {
    if (IsIncognitoSpaceId(id)) {
      ADD_FAILURE() << call << " was given the Incognito Space " << id;
    }
  }
};

class FakeGate : public AccessGate {
 public:
  bool CanOpenPhiWindow() const override { return open; }
  bool open = true;
};

class IncognitoSpaceTest : public testing::Test {
 protected:
  IncognitoSpaceTest() : controller_(&host_, &NoResource, 10, 21) {
    source_.spaces = {StyledSpace("default-space"), StyledSpace("s2"),
                      StyledSpace("s3")};
    controller_.SetSpaces(&source_, &instances_);
    ProfileInfo profile;
    profile.id = "Default";
    profile.name = "Your Phi";
    controller_.SetProfiles({profile});
    controller_.SetTabBackend(&tabs_);
    controller_.SetCommandHost(&commands_);
    controller_.SetOverlayPort(&port_);
    controller_.SetAccessGate(&gate_);
  }
  void TearDown() override { host_.RunTasks(); }

  // The first Phi window, showing default-space with Browser 100.
  ShellId Start() {
    tabs_.windows[100] = ThreeTabs();
    controller_.OnProfileLoaded();
    first_ = host_.shows.empty() ? 0 : host_.shows[0];
    controller_.OnOverlayReady(first_);
    framework_.ChromiumBrowser(100);
    host_.RunTasks();
    controller_.OnShellPageReady(first_);
    host_.RunTasks();
    return first_;
  }
  void Key(ShellId shell, int64_t window, int32_t vk, uint32_t modifiers) {
    bool handled = false;
    controller_.OnShellKey(shell, window, vk, modifiers, &handled);
    EXPECT_TRUE(handled);
    host_.RunTasks();
  }
  // Ctrl+Alt+N in `shell`, whose presented Browser is `window`.
  void NewIncognitoSpace(ShellId shell, int64_t window) {
    Key(shell, window, kVkN, kCtrl | kAlt);
  }
  // The Browser the last request asked for arrives as `window`.
  void Arrives(int64_t window) {
    tabs_.windows[window] = ThreeTabs();
    framework_.RequestedBrowser(window, instances_.next_token - 1);
    host_.RunTasks();
  }
  void Page(ShellId shell, const std::string& json) {
    controller_.OnShellPageMessage(shell, json.c_str());
    host_.RunTasks();
  }
  // The last spaces slice posted to `shell`'s page; nullopt for none.
  std::optional<base::Value> LastSpacesSlice(ShellId shell) {
    for (size_t i = host_.posts.size(); i-- > 0;) {
      if (host_.posts[i].shell != shell) {
        continue;
      }
      std::optional<base::Value> slice =
          StateSlice(host_.posts[i].json, "spaces");
      if (slice) {
        return slice;
      }
    }
    return std::nullopt;
  }
  // That slice as compact JSON with sorted keys, "" for none.
  std::string LastSpaces(ShellId shell) {
    const std::optional<base::Value> slice = LastSpacesSlice(shell);
    return slice ? Canonical(*slice) : "";
  }
  // The ids of its items, in order.
  std::vector<std::string> SpaceIds(ShellId shell) {
    std::vector<std::string> ids;
    const std::optional<base::Value> slice = LastSpacesSlice(shell);
    const base::ListValue* items = slice && slice->is_dict()
                                       ? slice->GetDict().FindList("items")
                                       : nullptr;
    if (items) {
      for (const base::Value& item : *items) {
        const std::string* id =
            item.is_dict() ? item.GetDict().FindString("id") : nullptr;
        ids.push_back(id ? *id : "<no id>");
      }
    }
    return ids;
  }
  // Its item of `space_id` as compact JSON with sorted keys, "" for none.
  std::string SpaceItem(ShellId shell, const std::string& space_id) {
    const std::optional<base::Value> slice = LastSpacesSlice(shell);
    const base::ListValue* items = slice && slice->is_dict()
                                       ? slice->GetDict().FindList("items")
                                       : nullptr;
    if (items) {
      for (const base::Value& item : *items) {
        const std::string* id =
            item.is_dict() ? item.GetDict().FindString("id") : nullptr;
        if (id && *id == space_id) {
          return Canonical(item);
        }
      }
    }
    return "";
  }
  std::string CurrentOf(ShellId shell) {
    const std::optional<base::Value> slice = LastSpacesSlice(shell);
    const std::string* current = slice && slice->is_dict()
                                     ? slice->GetDict().FindString("current")
                                     : nullptr;
    return current ? *current : "<none>";
  }
  int64_t PresentedIn(ShellId shell) {
    for (size_t i = host_.presents.size(); i-- > 0;) {
      if (host_.presents[i].shell == shell) {
        return host_.presents[i].window;
      }
    }
    return 0;
  }
  void OpenAppMenu(ShellId shell) {
    Page(shell,
         "{\"v\":1,\"type\":\"app_menu\",\"x\":250,\"y\":32,\"width\":24,"
         "\"height\":24}");
  }
  void OpenAreaMenu(ShellId shell) {
    Page(shell, "{\"v\":1,\"type\":\"area_menu\",\"x\":50,\"y\":600}");
  }
  std::string LastMenu(ShellId shell) {
    for (size_t i = port_.posts.size(); i-- > 0;) {
      const std::string& json = port_.posts[i].json;
      if (port_.posts[i].shell == shell &&
          json.find("\"type\":\"open\"") != std::string::npos &&
          json.find("\"kind\":\"menu\"") != std::string::npos) {
        return json;
      }
    }
    return "";
  }
  void ChooseIn(ShellId shell, const char* item) {
    const std::string open = LastMenu(shell);
    ASSERT_FALSE(open.empty());
    const std::string id = std::to_string(OverlayId(open));
    controller_.OnOverlayMessage(
        shell, ("{\"v\":1,\"type\":\"choose\",\"id\":" + id + ",\"item\":\"" +
                item + "\"}")
                   .c_str());
    host_.RunTasks();
  }
  static bool HasItem(const std::string& menu, const char* id) {
    return menu.find(std::string("\"id\":\"") + id + "\"") != std::string::npos;
  }
  // Whether the row `id` of `menu` is there and enabled (a row without
  // "enabled" is enabled; the row's own members end at its first "}" for
  // a row without a submenu).
  static std::optional<bool> RowEnabled(const std::string& menu,
                                        const char* id) {
    const std::string row = OverlayMenuRow(menu, id);
    if (row.empty()) {
      return std::nullopt;
    }
    return row.find("\"enabled\":false") == std::string::npos;
  }

  FakeShellHost host_;
  GuardedSource source_;
  FakeInstanceHost instances_;
  FakeCommandHost commands_;
  FakeTabBackend tabs_;
  FakeOverlayPort port_;
  FakeGate gate_;
  LinuxShellController controller_;
  FrameworkDriver framework_{&controller_, &host_};
  ShellId first_ = 0;
};

}  // namespace phi_client::incognito_space_test

#endif  // CLIENT_TEST_INCOGNITO_SPACE_FIXTURE_H_
