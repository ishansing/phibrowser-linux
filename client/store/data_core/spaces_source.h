// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_SPACES_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_SPACES_SOURCE_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "client/space_model.h"
#include "client/store/account_defaults.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/read_model.h"
#include "datacore/model/spaces_view.h"

namespace phi_client::data_core {

// The Space members of the data core's SpaceSource (data_core_source.h) over
// the SPACES view, and its writes through the core: each waits for the core's
// answer and the re-read (write_channel.h), so LoadSpaces() shows the new state
// when a write returns true or an id; DeleteSpace too.
class SpacesSource {
 public:
  // |appearance|: the device's Color appearance now, as the preference
  // kUserAppearanceChoice names it (0 System, 1 Light, 2 Dark).
  SpacesSource(ReadAccess& access,
               AccountDefaults& defaults,
               const SpaceInfo& built_in,
               WriteChannel& channel,
               std::function<int64_t()> appearance)
      : access_(access),
        defaults_(defaults),
        built_in_(built_in),
        channel_(channel),
        appearance_(std::move(appearance)) {}

  // The title a new Space's bookmark root gets (DataCoreAccount.root_title,
  // the account's first rows' too).
  void set_root_title(const std::string& root_title) {
    root_title_ = root_title;
  }

  // The strip in the core's order (SpacesSnapshot: "the visible strip");
  // the built-in Space when it lists none. A Space's theme is its row's
  // (SpaceRow.appearance.theme, Mac DataCoreSpaceThemes.swift:41-58).
  std::vector<SpaceInfo> LoadSpaces() const;
  // The core's own answer (SpacesSnapshot.default_space).
  std::string DefaultSpace() const;

  // SpaceSource's members of the same names (space_host.h).
  std::string CreateSpace(const SpaceInfo& space,
                          const std::string& after_space_id);
  bool UpdateSpace(const std::string& space_id,
                   const std::optional<std::string>& name,
                   const std::optional<std::string>& icon);
  bool SetSpaceTheme(const std::string& space_id, const std::string& theme);
  // Sends the core the themes that the account defaults of an earlier build
  // hold, once per account. For the source's first load, before it is handed
  // out.
  void CarryThemesOver();
  // The core's DeleteSpace: the caller has taken every window off the Space
  // (space_host.h). Its operation is kept in the account defaults before the
  // submission and sent again by the next DeleteSpace of the Space until the
  // core no longer needs it. The core hands the default role over itself.
  bool DeleteSpace(const std::string& space_id);
  bool ChangeSpaceProfile(const std::string& space_id,
                          const std::string& profile_id);

  // The core asked the shell to take the windows off the Space of
  // |operation| (hide_space): the core has a record of that deletion.
  void NoteHide(const std::string& operation);

 private:
  // The Space as the SPACES view lists it; nullopt when it does not.
  std::optional<model::SpaceView> Listed(const std::string& space_id) const;
  // SetSpaceTheme of the core with the colour the theme resolves to in the
  // current appearance. |keep_palette|: the theme is not one the user
  // chooses now.
  bool PinTheme(const std::string& space_id,
                const std::string& theme,
                bool keep_palette);
  // Runs |command| through the channel, waiting for |reads|. The Outcome
  // when its kind is one of |success|; otherwise null after the line.
  std::optional<host_v1::Outcome> Write(const char* call,
                                        host_v1::Command command,
                                        const model::Families& reads,
                                        std::initializer_list<size_t> success);

  ReadAccess& access_;
  AccountDefaults& defaults_;
  const SpaceInfo built_in_;
  WriteChannel& channel_;
  const std::function<int64_t()> appearance_;
  std::string root_title_;
  // The operation of the deletion being waited for, and whether the core
  // asked for its hide meanwhile.
  std::string deleting_;
  bool hide_seen_ = false;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_SPACES_SOURCE_H_
