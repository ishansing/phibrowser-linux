// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/seed_tool/seed_spaces.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"
#include "client/phi_local_store.h"
#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/core_space_source.h"
#include "client/store/data_core/mount_source.h"
#include "client/store/data_core_host.h"
#include "client/url_rule_store.h"
#include "port/store/phi_store_files.h"

namespace phi_client::seed_tool {

namespace {

// ID:NAME:PROFILE, split at the first two colons (the profile is the rest).
struct SpaceArg {
  std::string alias;
  std::string name;
  std::string profile;
};
// --pin=PROFILE|SPACE|URL|TITLE: a pinned record with no favicon of its own
// (the real-binary check of the icon fetched by URL).
struct PinArg {
  std::string profile;
  std::string space;
  std::string url;
  std::string title;
};
// --rule=SPACE|HOST|PATH|ASK: a Space URL rule written as the editor writes
// one (the core's ApplyUrlRuleEdits). PATH "" is any path; ASK is 1 for "ask
// every time", else 0.
struct RuleArg {
  std::string space;
  std::string host;
  std::string path;
  bool ask = false;
};
// --scope=space|profile|app: the pinned tab scope from here on, with the
// records made so far migrated as the settings' change does (the
// pinned-tab-scope scenario).
struct ScopeArg {
  store::PinScope scope = store::PinScope::kProfile;
};
// --list-pins=PROFILE (data core only): after every
// write of the call, prints the pin scope and the title of each pin a
// Space-less window of PROFILE shows, read through the SpaceSource; writes
// nothing (the pinned-tab-scope scenario reads the store with it).
struct ListPinsArg {
  std::string profile;
};
// --rebind=SPACE|PROFILE and --delete=SPACE (data core only): the Space
// given to another profile, or deleted, through the core while no browser runs
// (the restore-discard scenario). SPACE is an alias of the call or a Space id.
struct RebindArg {
  std::string space;
  std::string profile;
};
struct DeleteArg {
  std::string space;
};
// --profile=PROFILE (data core only): a native profile the
// tool lists to the core besides the others, as the browser lists the
// profiles it has: the core rebinds or deletes a Space only while its
// profile is listed (DC phi-store data_space_content.rs plan_rebind,
// writable_owner).
struct ProfileArg {
  std::string profile;
};

// One argument after USER_DATA_DIR: what it asks for, and its text for the
// messages.
struct Item {
  std::variant<SpaceArg,
               PinArg,
               RuleArg,
               ScopeArg,
               ListPinsArg,
               RebindArg,
               DeleteArg,
               ProfileArg>
      what;
  std::string arg;
};

// The arguments after USER_DATA_DIR, in order, up to the first that is
// malformed; that one is |bad| (the old tool wrote what came before it).
struct Plan {
  std::vector<Item> items;
  std::optional<std::string> bad;
};

// The '|'-separated fields of `arg` after its `skip` characters.
std::vector<std::string> Fields(const std::string& arg, size_t skip) {
  std::vector<std::string> parts;
  size_t from = skip;
  for (size_t bar; (bar = arg.find('|', from)) != std::string::npos;
       from = bar + 1) {
    parts.push_back(arg.substr(from, bar - from));
  }
  parts.push_back(arg.substr(from));
  return parts;
}

std::optional<decltype(Item::what)> ParseItem(const std::string& arg) {
  if (arg.rfind("--pin=", 0) == 0) {
    const std::vector<std::string> parts = Fields(arg, 6);
    if (parts.size() != 4) {
      return std::nullopt;
    }
    return PinArg{parts[0], parts[1], parts[2], parts[3]};
  }
  if (arg.rfind("--rule=", 0) == 0) {
    const std::vector<std::string> parts = Fields(arg, 7);
    if (parts.size() != 4 || (parts[3] != "0" && parts[3] != "1")) {
      return std::nullopt;
    }
    return RuleArg{parts[0], parts[1], parts[2], parts[3] == "1"};
  }
  if (arg.rfind("--scope=", 0) == 0) {
    ScopeArg scope;
    if (!store::PinScopeFromName(arg.substr(8), &scope.scope)) {
      return std::nullopt;
    }
    return scope;
  }
  if (arg.rfind("--list-pins=", 0) == 0) {
    return ListPinsArg{arg.substr(12)};
  }
  if (arg.rfind("--rebind=", 0) == 0) {
    const std::vector<std::string> parts = Fields(arg, 9);
    if (parts.size() != 2 || parts[0].empty() || parts[1].empty()) {
      return std::nullopt;
    }
    return RebindArg{parts[0], parts[1]};
  }
  if (arg.rfind("--delete=", 0) == 0) {
    if (arg.size() == 9) {
      return std::nullopt;
    }
    return DeleteArg{arg.substr(9)};
  }
  if (arg.rfind("--profile=", 0) == 0) {
    if (arg.size() == 10) {
      return std::nullopt;
    }
    return ProfileArg{arg.substr(10)};
  }
  const size_t first = arg.find(':');
  const size_t second =
      first == std::string::npos ? first : arg.find(':', first + 1);
  if (second == std::string::npos) {
    return std::nullopt;
  }
  return SpaceArg{arg.substr(0, first),
                  arg.substr(first + 1, second - first - 1),
                  arg.substr(second + 1)};
}

Plan ParsePlan(const std::vector<std::string>& args) {
  Plan plan;
  for (size_t i = 1; i < args.size(); ++i) {
    std::optional<decltype(Item::what)> what = ParseItem(args[i]);
    if (!what) {
      plan.bad = args[i];
      break;
    }
    plan.items.push_back(Item{std::move(*what), args[i]});
  }
  return plan;
}

// The values every seeded Space gets (the tool's own).
constexpr char kSeedColor[] = "#FF8800";
constexpr char kSeedIcon[] = "phi:phi-icon-view-grid-add";

std::string SpaceLine(const std::string& alias, const std::string& id) {
  return "phi_seed_spaces: space " + alias + " -> " + id + "\n";
}

// The old store (PHI_LINUX_DATA_CORE=0): the guest account's under
// USER_DATA_DIR/Phi, opened through the core's OpenAccountStore. The default
// Space is made first; each argument is applied in order.
int RunOnOldStore(const std::string& user_data_dir,
                  const Plan& plan,
                  std::string* out,
                  std::string* err) {
  store::LocalStore store;
  if (port::OpenAccountStore(store, user_data_dir + "/Phi",
                             port::kGuestAccountId) !=
      store::LocalStore::OpenResult::kOk) {
    *err +=
        "phi_seed_spaces: cannot open the store: " + store.last_error() + "\n";
    return kWriteFailed;
  }
  store.EnsureDefaultSpace(store::kDefaultProfileId);
  // The old store keeps the ids given: every alias is its own id.
  SpaceAliases aliases;
  for (const auto& [item, arg] : plan.items) {
    if (std::holds_alternative<ListPinsArg>(item)) {
      *err +=
          "phi_seed_spaces: --list-pins is read through the data core "
          "only\n";
      return kBadArgument;
    }
    if (std::holds_alternative<RebindArg>(item) ||
        std::holds_alternative<DeleteArg>(item) ||
        std::holds_alternative<ProfileArg>(item)) {
      *err += "phi_seed_spaces: " + arg.substr(0, arg.find('=')) +
              " is for the data core only\n";
      return kBadArgument;
    }
    if (const auto* pin = std::get_if<PinArg>(&item)) {
      store::LocalStore::PinCreate create;
      create.profile_id = pin->profile;
      create.space_id = aliases.Resolve(pin->space);
      create.url = pin->url;
      create.title = pin->title;
      if (store.CreatePin(create).empty()) {
        *err += "phi_seed_spaces: cannot pin " + arg + "\n";
        return kWriteFailed;
      }
    } else if (const auto* rule = std::get_if<RuleArg>(&item)) {
      store::UrlRuleDraft draft;
      draft.space_id = aliases.Resolve(rule->space);
      draft.content = store::UrlRuleDraft::Content{
          rule->host,
          rule->path.empty() ? std::nullopt
                             : std::optional<std::string>(rule->path),
          rule->ask};
      if (store.ApplyUrlRuleEdits({draft}, {}) != store::WriteError::kNone) {
        *err += "phi_seed_spaces: cannot add " + arg + "\n";
        return kWriteFailed;
      }
    } else if (const auto* scope = std::get_if<ScopeArg>(&item)) {
      // Setting the scope the store has is no error.
      if (scope->scope != store.pin_scope() &&
          !store.ChangePinScope(scope->scope, std::string(), std::string())) {
        *err += "phi_seed_spaces: cannot set " + arg + "\n";
        return kWriteFailed;
      }
    } else {
      const SpaceArg& space = std::get<SpaceArg>(item);
      if (!store.CreateSpace(space.alias, space.profile, space.name, kSeedColor,
                             kSeedIcon)) {
        *err += "phi_seed_spaces: cannot create " + arg + "\n";
        return kWriteFailed;
      }
      aliases.Add(space.alias, space.alias);
      *out += SpaceLine(space.alias, space.alias);
    }
  }
  if (plan.bad) {
    *err += "phi_seed_spaces: bad argument " + *plan.bad + "\n";
    return kBadArgument;
  }
  *out += "phi_seed_spaces: " + std::to_string(store.Spaces().size()) +
          " spaces, " + std::to_string(store.UrlRules().size()) + " rules\n";
  return kOk;
}

// The profiles the call's arguments name, in argument order: a Space argument,
// a --pin, a --rebind or a --profile. The core takes a Space or a Pin only into
// a profile it lists as available (phi_host.proto CreateSpace, CreatePins
// UNAVAILABLE_OWNER). --list-pins adds nothing: the core follows the list at
// every mount, and a profile the user deleted must not be listed again.
std::vector<std::string> NamedProfiles(const Plan& plan) {
  std::vector<std::string> named;
  for (const Item& item : plan.items) {
    const auto* space = std::get_if<SpaceArg>(&item.what);
    const auto* pin = std::get_if<PinArg>(&item.what);
    const auto* rebind = std::get_if<RebindArg>(&item.what);
    const auto* extra = std::get_if<ProfileArg>(&item.what);
    const std::string* profile = space    ? &space->profile
                                 : pin    ? &pin->profile
                                 : rebind ? &rebind->profile
                                 : extra  ? &extra->profile
                                          : nullptr;
    if (profile) {
      named.push_back(*profile);
    }
  }
  return named;
}

// The tool's answer to the core's HideSpace during a --delete
// (data_core_source.cc OnHideSpace asks the source's observer): no browser
// runs while the tool does, so no Phi window holds any Space.
class NoWindows : public SpaceSourceObserver {
 public:
  void OnStoreChanged(const StoreChange& /*change*/) override {}
  SpaceHold Holds(const std::string& /*space_id*/) const override {
    return SpaceHold::kNone;
  }
};

// The data core (the default): the guest account opened as the browser opens it
// (OpenCoreSpaceSource), so that the browser's first start finds it
// initialized; the core chooses the Spaces' ids. Everything is refused before
// the open that the core cannot be given: a malformed argument and an alias
// given twice (the core would make two Spaces). Every Space of the call is made
// first, then each --rule in argument order, then each --pin and --scope in
// argument order (the old path's order), then each --rebind and --delete in
// argument order, then each --list-pins.
int RunOnDataCore(const std::string& user_data_dir,
                  const Plan& plan,
                  std::string* out,
                  std::string* err) {
  if (plan.bad) {
    *err += "phi_seed_spaces: bad argument " + *plan.bad + "\n";
    return kBadArgument;
  }
  std::set<std::string> seen;
  for (const auto& [what, arg] : plan.items) {
    const auto* space = std::get_if<SpaceArg>(&what);
    if (space && !seen.insert(space->alias).second) {
      *err +=
          "phi_seed_spaces: the Space " + space->alias + " is given twice\n";
      return kBadArgument;
    }
  }
  const std::optional<std::string> profiles =
      ProfileListJson(NamedProfiles(plan));
  if (!profiles) {
    *err += "phi_seed_spaces: a profile name is not UTF-8\n";
    return kBadArgument;
  }
  DataCoreHost host;
  host.list_profiles_json = [json = *profiles] { return json; };
  // No post_from_any_thread: the tool has no task loop, and every wait of
  // the source handles the mount's queue itself (DataCoreMount::WaitUntil).
  int code = kOk;
  NoWindows no_windows;
  {
    std::unique_ptr<SpaceSource> source =
        OpenCoreSpaceSource(user_data_dir, std::string(), &host);
    source->SetObserver(&no_windows);
    if (source->OpenFailure() != StoreOpenFailure::kNone) {
      *err += "phi_seed_spaces: cannot open the store (data core)\n";
      code = kWriteFailed;
    }
    SpaceAliases aliases;
    for (const Item& item : plan.items) {
      if (code != kOk) {
        break;
      }
      const auto* space_arg = std::get_if<SpaceArg>(&item.what);
      if (!space_arg) {
        continue;  // A rule: after every Space.
      }
      const SpaceArg& arg = *space_arg;
      SpaceInfo space;
      space.name = arg.name;
      space.color = kSeedColor;
      space.icon = kSeedIcon;
      space.profile_id = arg.profile;
      // No anchor: appended, in argument order, as the old store does.
      const std::string id = source->CreateSpace(space, std::string());
      if (id.empty()) {
        *err += "phi_seed_spaces: cannot create " + item.arg + "\n";
        code = kWriteFailed;
        break;
      }
      aliases.Add(arg.alias, id);
      *out += SpaceLine(arg.alias, id);
    }
    // One write per rule, as the old path writes them.
    for (const Item& item : plan.items) {
      if (code != kOk) {
        break;
      }
      const auto* rule = std::get_if<RuleArg>(&item.what);
      if (!rule) {
        continue;
      }
      UrlRuleEdit edit;
      edit.space_id = aliases.Resolve(rule->space);
      edit.host = rule->host;
      edit.path_prefix = rule->path.empty()
                             ? std::nullopt
                             : std::optional<std::string>(rule->path);
      edit.ask = rule->ask;
      if (!source->UrlRules()->ApplyEdits({edit}, {})) {
        *err += "phi_seed_spaces: cannot write " + item.arg + "\n";
        code = kWriteFailed;
      }
    }
    // Pins and scope changes, one write each, in argument order.
    for (const Item& item : plan.items) {
      if (code != kOk) {
        break;
      }
      if (const auto* pin = std::get_if<PinArg>(&item.what)) {
        if (source->Pins()
                ->CreatePin(pin->profile, aliases.Resolve(pin->space), pin->url,
                            pin->title)
                .empty()) {
          *err += "phi_seed_spaces: cannot pin " + item.arg + "\n";
          code = kWriteFailed;
        }
      } else if (const auto* scope = std::get_if<ScopeArg>(&item.what)) {
        // Setting the scope the store has is no error (kUnchanged).
        const PinScopeChange change = source->Pins()->ChangeScope(
            // The two enums have the same values (core_space_source.cc).
            static_cast<PinnedTabScope>(scope->scope), std::string(),
            std::string());
        if (change != PinScopeChange::kChanged &&
            change != PinScopeChange::kUnchanged) {
          *err += "phi_seed_spaces: cannot set " + item.arg + "\n";
          code = kWriteFailed;
        }
      }
    }
    // Space edits while no browser runs, one write each, in argument order.
    for (const Item& item : plan.items) {
      if (code != kOk) {
        break;
      }
      const auto* rebind = std::get_if<RebindArg>(&item.what);
      const auto* deletion = std::get_if<DeleteArg>(&item.what);
      if ((rebind && !source->ChangeSpaceProfile(aliases.Resolve(rebind->space),
                                                 rebind->profile)) ||
          (deletion && !source->DeleteSpace(aliases.Resolve(deletion->space),
                                            std::string()))) {
        *err += "phi_seed_spaces: cannot write " + item.arg + "\n";
        code = kWriteFailed;
      }
    }
    for (const Item& item : plan.items) {
      const auto* list = std::get_if<ListPinsArg>(&item.what);
      if (code != kOk || !list) {
        continue;
      }
      *out += std::string("phi_seed_spaces: scope ") +
              store::PinScopeName(
                  static_cast<store::PinScope>(source->Pins()->Scope())) +
              "\n";
      for (const PinRecord& record :
           source->Pins()->Pins(list->profile, std::string())) {
        *out += "phi_seed_spaces: pin " + record.title + "\n";
      }
    }
    if (code == kOk) {
      *out +=
          "phi_seed_spaces: " + std::to_string(source->LoadSpaces().size()) +
          " spaces, " + std::to_string(source->UrlRules()->Rules().size()) +
          " rules\n";
    }
  }
  // The data the core reported done is written by its worker, and the mount
  // holds the account's lock until it ends: the browser started next is another
  // process.
  WaitForDataCoreMountsClosed();
  return code;
}

}  // namespace

void SpaceAliases::Add(const std::string& alias, const std::string& id) {
  ids_[alias] = id;
}

std::string SpaceAliases::Resolve(const std::string& name) const {
  const auto found = ids_.find(name);
  return found == ids_.end() ? name : found->second;
}

std::optional<std::string> ProfileListJson(
    const std::vector<std::string>& named) {
  std::vector<std::string> profiles = {store::kDefaultProfileId};
  for (const std::string& profile : named) {
    if (std::find(profiles.begin(), profiles.end(), profile) ==
        profiles.end()) {
      profiles.push_back(profile);
    }
  }
  base::ListValue list;
  for (const std::string& profile : profiles) {
    list.Append(base::DictValue().Set("id", profile));
  }
  std::string json;
  if (!base::JSONWriter::Write(list, &json)) {
    return std::nullopt;
  }
  // The writer puts U+FFFD where a name is not UTF-8, which lists another
  // profile: only a list that reads back as it was built is the answer.
  const std::optional<base::Value> read =
      base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!read || !read->is_list() || !(read->GetList() == list)) {
    return std::nullopt;
  }
  return json;
}

int RunSeedSpaces(const std::vector<std::string>& args,
                  std::string* out,
                  std::string* err) {
  if (args.empty()) {
    *err += "usage: phi_seed_spaces USER_DATA_DIR ID:NAME:PROFILE...\n";
    return kBadArgument;
  }
  const Plan plan = ParsePlan(args);
  if (PhiDataCoreEnabled(std::getenv(kPhiDataCoreSwitch))) {
    return RunOnDataCore(args[0], plan, out, err);
  }
  return RunOnOldStore(args[0], plan, out, err);
}

}  // namespace phi_client::seed_tool
