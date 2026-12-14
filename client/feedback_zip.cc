// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/feedback_zip.h"

#include <time.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace phi_client {

namespace {

void Put16(std::string* out, uint32_t value) {
  out->push_back(static_cast<char>(value & 0xFF));
  out->push_back(static_cast<char>((value >> 8) & 0xFF));
}

void Put32(std::string* out, uint32_t value) {
  Put16(out, value & 0xFFFF);
  Put16(out, value >> 16);
}

// APPNOTE 4.4.6: MS-DOS time and date, local time; 1980 is the earliest.
void DosTimestamp(int64_t unix_time, uint32_t* dos_time, uint32_t* dos_date) {
  const time_t now = static_cast<time_t>(unix_time);
  struct tm local = {};
  localtime_r(&now, &local);
  const int year = local.tm_year + 1900;
  *dos_date = (static_cast<uint32_t>(year < 1980 ? 0 : year - 1980) << 9) |
              (static_cast<uint32_t>(local.tm_mon + 1) << 5) |
              static_cast<uint32_t>(local.tm_mday);
  *dos_time = (static_cast<uint32_t>(local.tm_hour) << 11) |
              (static_cast<uint32_t>(local.tm_min) << 5) |
              static_cast<uint32_t>(local.tm_sec / 2);
}

// CRC-32 of ISO 3309 (the PNG writer's Crc32, png_encode.h) eight bytes at
// a time ("slicing-by-8", the tables of the reflected polynomial
// 0xEDB88320): a 5 MB log is archived on the UI thread, where
// the byte-at-a-time table took about four times as long.
using CrcTables = std::array<std::array<uint32_t, 256>, 8>;

CrcTables MakeCrcTables() {
  CrcTables tables{};
  for (uint32_t n = 0; n < 256; ++n) {
    uint32_t c = n;
    for (int k = 0; k < 8; ++k) {
      c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    tables[0][n] = c;
  }
  for (uint32_t n = 0; n < 256; ++n) {
    for (size_t t = 1; t < 8; ++t) {
      tables[t][n] =
          (tables[t - 1][n] >> 8) ^ tables[0][tables[t - 1][n] & 0xFF];
    }
  }
  return tables;
}

uint32_t ZipCrc32(const std::string& data) {
  static const CrcTables kTables = MakeCrcTables();
  const auto* p = reinterpret_cast<const uint8_t*>(data.data());
  size_t size = data.size();
  uint32_t c = 0xFFFFFFFFu;
  while (size >= 8) {
    const uint32_t low =
        c ^
        (static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
         static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24);
    c = kTables[7][low & 0xFF] ^ kTables[6][(low >> 8) & 0xFF] ^
        kTables[5][(low >> 16) & 0xFF] ^ kTables[4][low >> 24] ^
        kTables[3][p[4]] ^ kTables[2][p[5]] ^ kTables[1][p[6]] ^
        kTables[0][p[7]];
    p += 8;
    size -= 8;
  }
  while (size-- > 0) {
    c = kTables[0][(c ^ *p++) & 0xFF] ^ (c >> 8);
  }
  return c ^ 0xFFFFFFFFu;
}

constexpr uint32_t kVersion = 20;       // 2.0: what a stored entry needs.
constexpr uint32_t kUtf8Flag = 0x0800;  // General purpose bit 11.

}  // namespace

std::string StoredZip(const std::vector<ZipEntry>& entries, int64_t unix_time) {
  constexpr uint64_t kMax = std::numeric_limits<uint32_t>::max();
  if (entries.size() > 0xFFFF) {
    return std::string();
  }
  uint32_t dos_time = 0;
  uint32_t dos_date = 0;
  DosTimestamp(unix_time, &dos_time, &dos_date);
  std::string zip;
  std::string central;
  for (const ZipEntry& entry : entries) {
    if (entry.data.size() > kMax || entry.name.size() > 0xFFFF ||
        zip.size() + 30 + entry.name.size() + entry.data.size() > kMax) {
      return std::string();
    }
    const uint32_t crc = ZipCrc32(entry.data);
    const auto size = static_cast<uint32_t>(entry.data.size());
    const auto offset = static_cast<uint32_t>(zip.size());
    // APPNOTE 4.3.7: the local file header.
    Put32(&zip, 0x04034b50);
    Put16(&zip, kVersion);
    Put16(&zip, kUtf8Flag);
    Put16(&zip, 0);  // Stored.
    Put16(&zip, dos_time);
    Put16(&zip, dos_date);
    Put32(&zip, crc);
    Put32(&zip, size);
    Put32(&zip, size);
    Put16(&zip, static_cast<uint32_t>(entry.name.size()));
    Put16(&zip, 0);  // No extra field.
    zip += entry.name;
    zip += entry.data;
    // APPNOTE 4.3.12: its central directory header.
    Put32(&central, 0x02014b50);
    Put16(&central, (3 << 8) | kVersion);  // Made by: UNIX, 2.0.
    Put16(&central, kVersion);
    Put16(&central, kUtf8Flag);
    Put16(&central, 0);
    Put16(&central, dos_time);
    Put16(&central, dos_date);
    Put32(&central, crc);
    Put32(&central, size);
    Put32(&central, size);
    Put16(&central, static_cast<uint32_t>(entry.name.size()));
    Put16(&central, 0);               // Extra field.
    Put16(&central, 0);               // Comment.
    Put16(&central, 0);               // Disk.
    Put16(&central, 0);               // Internal attributes.
    Put32(&central, 0100644u << 16);  // External: a regular file, rw-r--r--.
    Put32(&central, offset);
    central += entry.name;
  }
  if (zip.size() + central.size() > kMax) {
    return std::string();
  }
  const auto central_offset = static_cast<uint32_t>(zip.size());
  const auto central_size = static_cast<uint32_t>(central.size());
  zip += central;
  // APPNOTE 4.3.16: the end of central directory record.
  Put32(&zip, 0x06054b50);
  Put16(&zip, 0);
  Put16(&zip, 0);
  Put16(&zip, static_cast<uint32_t>(entries.size()));
  Put16(&zip, static_cast<uint32_t>(entries.size()));
  Put32(&zip, central_size);
  Put32(&zip, central_offset);
  Put16(&zip, 0);  // No comment.
  return zip;
}

}  // namespace phi_client
