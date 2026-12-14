// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_DATA_CORE_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_DATA_CORE_SOURCE_H_

#include <memory>

#include "client/space_host.h"
#include "client/space_model.h"
#include "client/store/data_core/data_core_mount.h"
#include "client/store/data_core_host.h"

// The account's SpaceSource over the data core: the read model of the account's
// mount (datacore/model/read_model.h), mapped to the client's types by one
// store per family (spaces_source.h, pins_source.h, bookmarks_source.h,
// rules_source.h), read-only; the account defaults file keeps what the core has
// no place for, as the client core's source keeps it.

namespace phi_client::data_core {

// UI thread: waits, with no limit, until |mount| is ready and the account's six
// families are read, and returns the source that owns the mount (its
// destruction releases it). Never null. When the mount is unavailable or ends,
// when the first rows cannot come or a first read fails: the source of a store
// that did not open (the built-in Space alone, no records, every write refused,
// OpenFailure() kOther), after the stderr line of the old store's failure.
std::unique_ptr<SpaceSource> DataCoreSourceOver(
    const std::shared_ptr<DataCoreMount>& mount,
    const DataCoreAccount& account,
    const SpaceInfo& built_in);

// The source of an account whose mount could not be opened: the built-in
// Space alone, stores that are not usable, every write refused,
// OpenFailure() |failure|.
std::unique_ptr<SpaceSource> UnopenedDataCoreSource(const SpaceInfo& built_in,
                                                    StoreOpenFailure failure);

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_DATA_CORE_SOURCE_H_
