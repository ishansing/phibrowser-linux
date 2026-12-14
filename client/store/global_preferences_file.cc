// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/global_preferences_file.h"

#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/store/json_dict_file.h"

namespace phi_client {

namespace {

constexpr char kFileName[] = "/Phi/PhiPreferences.json";
constexpr char kSchemaKey[] = "schema";
constexpr int kSchema = 1;
constexpr char kGuestKey[] = "guestModeEnabled";
constexpr char kPhaseKey[] = "phiLoginPhase";
constexpr char kAnalyticsKey[] = "analyticsEnabled";
constexpr char kAccountPhasesKey[] = "accountLoginPhases";

class FileGlobalPreferences final : public GlobalPreferences {
 public:
  explicit FileGlobalPreferences(const std::string& user_data_dir)
      : file_(user_data_dir + kFileName) {
    file_.Load();
    // Windows keeps what a newer build wrote (the fields it knows, and every
    // key it does not) and stamps its own schema at the next save
    // (phi_store.h:239-245); the same, with a line in the log.
    if (file_.dict().FindInt(kSchemaKey).value_or(0) > kSchema) {
      std::fprintf(stderr,
                   "[PhiClient] PhiPreferences.json has schema %d, newer than "
                   "%d; its keys are kept\n",
                   file_.dict().FindInt(kSchemaKey).value_or(0), kSchema);
    }
  }

  bool GuestModeEnabled() const override {
    return file_.dict().FindBool(kGuestKey).value_or(false);
  }
  void SetGuestModeEnabled(bool enabled) override {
    if (GuestModeEnabled() == enabled && file_.dict().Find(kGuestKey)) {
      return;
    }
    Write(kGuestKey, base::Value(enabled));
  }
  int LoginPhase(const std::string& sub) const override {
    const base::DictValue* phases = file_.dict().FindDict(kAccountPhasesKey);
    if (!phases || sub.empty()) {
      return 0;
    }
    return phases->FindInt(sub).value_or(0);
  }
  void SetLoginPhase(const std::string& sub, int phase) override {
    if (sub.empty() || LoginPhase(sub) == phase) {
      return;
    }
    base::DictValue next = file_.dict().Clone();
    base::DictValue phases;
    if (const base::DictValue* old = file_.dict().FindDict(kAccountPhasesKey)) {
      phases = old->Clone();
    }
    phases.Set(sub, phase);
    next.Set(kAccountPhasesKey, std::move(phases));
    // Windows' app-level phiLoginPhase follows the account's
    // (phi_preferences.cc:832).
    next.Set(kPhaseKey, phase);
    Save(std::move(next));
  }
  void SetAnalyticsEnabled(bool enabled) override {
    if (file_.dict().FindBool(kAnalyticsKey) == enabled) {
      return;
    }
    Write(kAnalyticsKey, base::Value(enabled));
  }
  bool Setting(const BoolSettingKey& key) const override {
    return file_.dict().FindBool(key.name).value_or(key.fallback);
  }
  void SetSetting(const BoolSettingKey& key, bool value) override {
    if (file_.dict().FindBool(key.name) == value) {
      return;
    }
    Write(key.name, base::Value(value));
  }
  int IntSetting(const IntSettingKey& key) const override {
    const std::optional<int> value = file_.dict().FindInt(key.name);
    return value && *value >= key.min && *value <= key.max ? *value
                                                           : key.fallback;
  }
  void SetIntSetting(const IntSettingKey& key, int value) override {
    if (file_.dict().FindInt(key.name) == value) {
      return;
    }
    Write(key.name, base::Value(value));
  }
  std::vector<std::string> StringList(
      const StringListSettingKey& key) const override {
    std::vector<std::string> out;
    if (const base::ListValue* list = file_.dict().FindList(key.name)) {
      for (const base::Value& item : *list) {
        if (item.is_string()) {
          out.push_back(item.GetString());
        }
      }
    }
    return out;
  }
  void SetStringList(const StringListSettingKey& key,
                     const std::vector<std::string>& value) override {
    // Not a list at all (or absent) counts as empty, but only an existing
    // list that is equal makes this a no-op.
    if (file_.dict().FindList(key.name) && StringList(key) == value) {
      return;
    }
    base::ListValue list;
    for (const std::string& item : value) {
      list.Append(item);
    }
    Write(key.name, base::Value(std::move(list)));
  }
  std::string StringSetting(const StringSettingKey& key) const override {
    const std::string* value = file_.dict().FindString(key.name);
    return value ? *value : std::string();
  }
  void SetStringSetting(const StringSettingKey& key,
                        const std::string& value) override {
    const std::string* old = file_.dict().FindString(key.name);
    if (old && *old == value) {
      return;
    }
    Write(key.name, base::Value(value));
  }

 private:
  void Write(const char* key, base::Value value) {
    base::DictValue next = file_.dict().Clone();
    next.Set(key, std::move(value));
    Save(std::move(next));
  }
  void Save(base::DictValue next) {
    next.Set(kSchemaKey, kSchema);
    file_.Save(std::move(next));
  }

  JsonDictFile file_;
};

}  // namespace

std::unique_ptr<GlobalPreferences> OpenGlobalPreferences(
    const std::string& user_data_dir) {
  return std::make_unique<FileGlobalPreferences>(user_data_dir);
}

}  // namespace phi_client
