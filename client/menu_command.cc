// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/menu_command.h"

#include <optional>
#include <string>

#include "client/menu_specs.h"

namespace phi_client {

namespace {

bool StartsWith(const std::string& text, const char* prefix) {
  return text.rfind(prefix, 0) == 0;
}

MenuCommand Of(MenuCommand::Kind kind) {
  MenuCommand command;
  command.kind = kind;
  return command;
}

}  // namespace

std::optional<MenuCommand> SpaceActionRow(const std::string& id,
                                          const std::string& space) {
  MenuCommand command;
  if (id == menu_id::kRenameSpace) {
    command.kind = MenuCommand::Kind::kRenameSpace;
  } else if (id == menu_id::kChangeIcon) {
    command.kind = MenuCommand::Kind::kChangeIcon;
  } else if (id == menu_id::kEditTheme) {
    command.kind = MenuCommand::Kind::kEditTheme;
  } else if (id == menu_id::kDeleteSpace) {
    command.kind = MenuCommand::Kind::kDeleteSpace;
  } else if (StartsWith(id, menu_id::kChangeProfilePrefix)) {
    command.kind = MenuCommand::Kind::kChangeProfile;
    command.profile =
        id.substr(std::string(menu_id::kChangeProfilePrefix).size());
  } else {
    return std::nullopt;
  }
  command.space = space;
  return command;
}

std::optional<MenuCommand> SpaceListRow(const std::string& id) {
  if (id == menu_id::kNewSpace) {
    return Of(MenuCommand::Kind::kNewSpace);
  }
  if (StartsWith(id, menu_id::kSpacePrefix)) {
    MenuCommand command = Of(MenuCommand::Kind::kSelectSpace);
    command.space = id.substr(std::string(menu_id::kSpacePrefix).size());
    return command;
  }
  return std::nullopt;
}

}  // namespace phi_client
