// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/read_access.h"

#include <cstdio>
#include <string>

#include "datacore/model/owner.h"

namespace phi_client::data_core {

void ReadAccess::Refuse(const char* call) {
  if (usable_ && refused_.insert(call).second) {
    std::fprintf(stderr,
                 "[PhiClient] data core: %s is refused: the data core does "
                 "not take this write yet\n",
                 call);
  }
}

model::OwnerKey SpaceOwnerOf(const std::string& profile_id,
                             const std::string& space_id) {
  return space_id == kDataCoreDefaultSpaceId
             ? model::OwnerKey::DefaultSpace(profile_id)
             : model::OwnerKey::Space(profile_id, space_id);
}

void OwnerIds(const model::OwnerKey& owner,
              std::string* profile_id,
              std::string* space_id) {
  profile_id->clear();
  space_id->clear();
  switch (owner.kind) {
    case model::OwnerKey::Kind::kApp:
      return;
    case model::OwnerKey::Kind::kProfile:
      *profile_id = owner.profile;
      return;
    case model::OwnerKey::Kind::kSpace:
      *profile_id = owner.profile;
      *space_id = owner.default_space ? kDataCoreDefaultSpaceId : owner.space;
      return;
  }
}

}  // namespace phi_client::data_core
