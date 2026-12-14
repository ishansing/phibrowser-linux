// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_READ_ACCESS_H_
#define CLIENT_STORE_DATA_CORE_READ_ACCESS_H_

#include <set>
#include <string>

#include "datacore/model/owner.h"
#include "datacore/model/read_model.h"

// What the data core's read-only stores share: the account's read model and the
// refusal of every write, which says so once per call. Each family's store
// (spaces_source.h, pins_source.h, bookmarks_source.h, rules_source.h) maps the
// model's views to the client's types; each family's writes are in that
// family's file alone.

namespace phi_client::data_core {

namespace model = phi_datacore::model;

// The id the client gives the default Space, which the core's own first
// rows give it too (DC crates/phi-core/src/commands.rs:104-109, the
// client core's store::kDefaultSpaceId). Under it the core keeps the
// Profile's default tree (SpaceRef.default_space; DC
// crates/phi-store/src/data_read.rs:531-538).
inline constexpr char kDataCoreDefaultSpaceId[] = "default-space";

class ReadAccess {
 public:
  explicit ReadAccess(const model::ReadModel& model) : model_(model) {}
  ReadAccess(const ReadAccess&) = delete;
  ReadAccess& operator=(const ReadAccess&) = delete;

  const model::ReadModel& model() const { return model_; }
  // The first load is done: the stores read the model. Until then, and for
  // good when it failed, they are those of a store that did not open (no
  // records, every write refused without a line), as the client core's.
  bool usable() const { return usable_; }
  void set_usable(bool usable) { usable_ = usable; }
  // Writes one stderr line the first time |call| is refused on a usable store.
  void Refuse(const char* call);

 private:
  const model::ReadModel& model_;
  bool usable_ = false;
  std::set<std::string> refused_;
};

// The owner of the (profile, Space) a caller names, in the core's terms.
model::OwnerKey SpaceOwnerOf(const std::string& profile_id,
                             const std::string& space_id);
// The client's (profile, Space) of an owner: "" for a level it does not
// name; the default tree is kDataCoreDefaultSpaceId.
void OwnerIds(const model::OwnerKey& owner,
              std::string* profile_id,
              std::string* space_id);

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_READ_ACCESS_H_
