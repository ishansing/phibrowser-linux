// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// The data core (phi-data-core, datacore.lock) linked into the client: its
// C interface answers through client/store/data_core, and
// its bundled SQLite is a copy of its own, apart from the client core's.
// PHI_DATACORE_ABI_MAJOR, PHI_DATACORE_ABI_MINOR (the lock's "abi") and
// PHI_DATACORE_SQLITE_VERSION (the vendored SQLite's header) come from the
// build (build-client.py).

#include "client/store/data_core/core_abi.h"

#include <cstdint>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "phi_core.h"
#include "third_party/sqlite/sqlite3.h"

// The data core's SQLite, renamed in its archive (tools/datacore_build.py);
// the names are the rename's, not ours to choose.
// NOLINTBEGIN(readability-identifier-naming)
extern "C" const char* phidc_sqlite3_libversion(void);
extern "C" int phidc_sqlite3_compileoption_used(const char* option);
// NOLINTEND(readability-identifier-naming)

namespace phi_client::data_core {
namespace {

TEST(DataCoreTest, InfoAnswersTheLockedInterfaceVersion) {
  const CoreAbi& core = RealCoreAbi();
  PhiBuffer info = {};
  ASSERT_EQ(PHI_CORE_OK, core.info(&info));
  ASSERT_NE(nullptr, info.data);
  // CoreInfo: field 1 (abi_major) and field 2 (abi_minor), one-byte
  // varints (DC tests/bindings/runtime_probe.cc:257).
  ASSERT_GT(info.len, 4u);
  const std::vector<uint8_t> bytes(info.data, info.data + 4);
  EXPECT_EQ((std::vector<uint8_t>{0x08, PHI_DATACORE_ABI_MAJOR, 0x10,
                                  PHI_DATACORE_ABI_MINOR}),
            bytes);
  // The data core's own free; it zeroes the descriptor (phi_core.h).
  core.buffer_free(&info);
  EXPECT_EQ(nullptr, info.data);
  EXPECT_EQ(0u, info.len);
}

TEST(DataCoreTest, TheTwoSqliteCopiesAreTwo) {
  // Each copy answers the version its own source states.
  EXPECT_EQ(std::string(SQLITE_VERSION), sqlite3_libversion());
  EXPECT_EQ(std::string(PHI_DATACORE_SQLITE_VERSION),
            phidc_sqlite3_libversion());
  EXPECT_NE(std::string(sqlite3_libversion()), phidc_sqlite3_libversion());
}

TEST(DataCoreTest, EachSqliteCopyHasItsOwnCompileOptions) {
  // Only the client core's build omits extension loading
  // (phi-client-core/build/build.py SQLITE_DEFINES); only the data core's
  // enables FTS5 (libsqlite3-sys build.rs).
  EXPECT_EQ(1, sqlite3_compileoption_used("OMIT_LOAD_EXTENSION"));
  EXPECT_EQ(0, phidc_sqlite3_compileoption_used("OMIT_LOAD_EXTENSION"));
  EXPECT_EQ(1, phidc_sqlite3_compileoption_used("ENABLE_FTS5"));
  EXPECT_EQ(0, sqlite3_compileoption_used("ENABLE_FTS5"));
}

}  // namespace
}  // namespace phi_client::data_core
