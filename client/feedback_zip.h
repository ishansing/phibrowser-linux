// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_FEEDBACK_ZIP_H_
#define CLIENT_FEEDBACK_ZIP_H_

#include <cstdint>
#include <string>
#include <vector>

namespace phi_client {

// One file of a feedback archive (Mac FeedbackOutbox.swift ArchiveItem,
// :1862-1868): its bytes and its path in the archive ("system_logs.txt").
struct ZipEntry {
  std::string name;
  std::string data;
};

// A zip archive (PKWARE APPNOTE 6.3.x) of `entries`, in their order: stored
// entries (no compression: the client links no zlib), the CRC-32 and sizes in
// the local headers (no data descriptor), UTF-8 names (general purpose bit
// 11), every entry stamped with `unix_time` in local time, as the Windows
// client stamps "now" (phibrowser-win client/phi_feedback_zip.cc
// DosTimestamp). No zip64: "" when an entry or the archive would pass 4 GiB
// or there are more than 65535 entries. Mac makes the archive with
// /usr/bin/zip (:1172-1207); Windows with its own writer over zlib.
std::string StoredZip(const std::vector<ZipEntry>& entries, int64_t unix_time);

}  // namespace phi_client

#endif  // CLIENT_FEEDBACK_ZIP_H_
