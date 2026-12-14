// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_MOUNT_REQUEST_H_
#define CLIENT_STORE_DATA_CORE_MOUNT_REQUEST_H_

#include <string>
#include <vector>

#include "client/store/data_core_host.h"
#include "datacore/codec/host_v1.h"

// What one account's mount asks of the data core: its identity and directory,
// and the first rows of an empty account.

namespace phi_client::data_core {

namespace host_v1 = phi_datacore::host_v1;

// The backend identity of the guest account, also the account before anybody
// signed in.
inline constexpr char kGuestBackend[] = "guest";
// The directory under the account directory that the data core owns:
// account.lock, control.sqlite* and the data file.
inline constexpr char kControlDirectoryName[] = "dataCore";
inline constexpr char kDataFile[] = "data.sqlite";
// The native Profile that owns the default Space (profile_list.h
// kDefaultProfileId).
inline constexpr char kOwnerProfile[] = "Default";

// The OpenRequest of |account|: storage id the raw id, backend |backend| for a
// signed-in account and kGuestBackend for the guest, the control directory
// <account dir>/dataCore, data.sqlite, no_legacy_source (every account starts
// empty), and start_over_requests when
// |start_over_requests| and the account is not the guest (Mac
// DataCoreMountOwner.swift:172).
host_v1::OpenRequest MountRequest(const DataCoreAccount& account,
                                  const std::string& backend,
                                  bool start_over_requests = false);

// Makes |directory| (mode 0700) unless it is there; its parent must be.
// False when it is not a directory afterwards. The data core creates no
// directory (DC crates/phi-store/src/locking.rs:45-48).
bool MakeControlDirectory(const std::string& directory);

// The first rows of an empty account (phi_host.proto InitializeAccount):
// |profiles| as listed, owner kOwnerProfile, |root_title|, and the eleven
// ordinary settings but PIN_SCOPE and DEFAULT_SPACE_ROLE: Linux's values
// from |settings|, Mac's defaults where Linux has none.
host_v1::InitializeAccount FirstRows(
    const std::vector<host_v1::NativeProfile>& profiles,
    const std::string& root_title,
    const DataCoreSettings& settings);

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_MOUNT_REQUEST_H_
