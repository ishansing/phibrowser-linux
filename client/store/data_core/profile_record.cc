// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/store/data_core/profile_record.h"

#include <fcntl.h>
#include <linux/fs.h>
#include <linux/stat.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"

namespace phi_client::data_core {

namespace {

// The format of the file; a reader refuses another value
// (DataCoreProfileRecord.swift:36-37).
constexpr int kVersion = 1;
// The marker's bytes (the fallback identity).
constexpr size_t kMarkerBytes = 16;

std::string Hex(std::string_view bytes) {
  return base::HexEncodeLower(base::span<const uint8_t>(
      reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
}

std::optional<std::string> Unhex(std::string_view hex) {
  if (hex.size() % 2 != 0) {
    return std::nullopt;
  }
  std::string bytes;
  bytes.reserve(hex.size() / 2);
  for (size_t i = 0; i < hex.size(); i += 2) {
    unsigned value = 0;
    const char* end = hex.data() + i + 2;
    const std::from_chars_result parsed =
        std::from_chars(hex.data() + i, end, value, 16);
    if (parsed.ec != std::errc() || parsed.ptr != end) {
      return std::nullopt;
    }
    bytes.push_back(static_cast<char>(value));
  }
  return bytes;
}

template <typename T>
std::optional<T> Number(const std::string* text) {
  if (!text || text->empty()) {
    return std::nullopt;
  }
  T value{};
  const char* end = text->data() + text->size();
  const std::from_chars_result parsed =
      std::from_chars(text->data(), end, value);
  if (parsed.ec != std::errc() || parsed.ptr != end) {
    return std::nullopt;
  }
  return value;
}

// One entry of the file; nullopt when anything of it is missing or wrong.
std::optional<ProfileRecord::Profile> ProfileFrom(const base::Value& value) {
  if (!value.is_dict()) {
    return std::nullopt;
  }
  const base::Value::Dict& dict = value.GetDict();
  const std::string* basename = dict.FindString("basename");
  const std::optional<uint64_t> inode =
      Number<uint64_t>(dict.FindString("inode"));
  const std::optional<uint64_t> generation =
      Number<uint64_t>(dict.FindString("generation"));
  const std::optional<int64_t> birth =
      Number<int64_t>(dict.FindString("birth_ns"));
  const std::string* marker = dict.FindString("marker");
  const std::string* incarnation_hex = dict.FindString("incarnation");
  const std::optional<bool> gone = dict.FindBool("gone");
  if (!basename || basename->empty() || !inode || !generation || !birth ||
      !marker || !incarnation_hex || !gone) {
    return std::nullopt;
  }
  std::optional<std::string> incarnation = Unhex(*incarnation_hex);
  if (!incarnation || incarnation->size() != ProfileRecord::kIncarnationSize) {
    return std::nullopt;
  }
  ProfileRecord::Profile profile;
  profile.basename = *basename;
  profile.identity = {*inode, *generation, *birth, *marker};
  profile.incarnation = std::move(*incarnation);
  profile.gone = *gone;
  return profile;
}

// The kind and outcomes as Mac's raw values (DataCoreProfileRecord.swift:
// 49-62); Linux knows the creation's only.
constexpr char kCreation[] = "creation";
constexpr char kCreated[] = "created";
constexpr char kNotCreated[] = "notCreated";

// An optional string member: absent is fine, another type is not.
bool OptionalString(const base::Value::Dict& dict,
                    std::string_view key,
                    std::optional<std::string>* out) {
  const base::Value* value = dict.Find(key);
  if (!value) {
    return true;
  }
  if (!value->is_string()) {
    return false;
  }
  *out = value->GetString();
  return true;
}

// One work of the file; nullopt when anything of it is missing or wrong, or its
// kind or outcome is not one this build knows.
std::optional<ProfileRecord::Work> WorkFrom(const base::Value& value) {
  if (!value.is_dict()) {
    return std::nullopt;
  }
  const base::Value::Dict& dict = value.GetDict();
  const std::string* store_hex = dict.FindString("store");
  const std::string* operation_hex = dict.FindString("operation");
  const std::string* kind = dict.FindString("kind");
  const std::string* run = dict.FindString("run");
  if (!store_hex || !operation_hex || !kind || *kind != kCreation || !run) {
    return std::nullopt;
  }
  ProfileRecord::Work work;
  std::optional<std::string> store = Unhex(*store_hex);
  std::optional<std::string> operation = Unhex(*operation_hex);
  std::optional<std::string> incarnation_hex;
  std::optional<std::string> outcome;
  if (!store || !operation ||
      !OptionalString(dict, "basename", &work.basename) ||
      !OptionalString(dict, "incarnation", &incarnation_hex) ||
      !OptionalString(dict, "name", &work.name) ||
      !OptionalString(dict, "outcome", &outcome)) {
    return std::nullopt;
  }
  work.store = std::move(*store);
  work.operation = std::move(*operation);
  work.run = *run;
  if (incarnation_hex) {
    std::optional<std::string> incarnation = Unhex(*incarnation_hex);
    if (!incarnation ||
        incarnation->size() != ProfileRecord::kIncarnationSize) {
      return std::nullopt;
    }
    work.incarnation = std::move(*incarnation);
  }
  if (outcome == kCreated) {
    work.outcome = ProfileRecord::Work::Outcome::kCreated;
  } else if (outcome == kNotCreated) {
    work.outcome = ProfileRecord::Work::Outcome::kNotCreated;
  } else if (outcome) {
    return std::nullopt;
  }
  return work;
}

struct Contents {
  std::vector<ProfileRecord::Profile> profiles;
  std::vector<ProfileRecord::Work> works;
};

// The whole file; nullopt when it is not this format. A file without `works`
// (written by an earlier build) has none.
std::optional<Contents> Parse(const std::string& text) {
  const std::optional<base::Value> value =
      base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return std::nullopt;
  }
  const base::Value::Dict& root = value->GetDict();
  const std::optional<int> version = root.FindInt("version");
  const base::Value::List* list = root.FindList("profiles");
  if (version != kVersion || !list) {
    return std::nullopt;
  }
  Contents contents;
  for (const base::Value& entry : *list) {
    std::optional<ProfileRecord::Profile> profile = ProfileFrom(entry);
    if (!profile) {
      return std::nullopt;
    }
    contents.profiles.push_back(std::move(*profile));
  }
  if (const base::Value* works = root.Find("works")) {
    if (!works->is_list()) {
      return std::nullopt;
    }
    for (const base::Value& entry : works->GetList()) {
      std::optional<ProfileRecord::Work> work = WorkFrom(entry);
      if (!work) {
        return std::nullopt;
      }
      contents.works.push_back(std::move(*work));
    }
  }
  return contents;
}

std::optional<std::string> Serialize(
    const std::vector<ProfileRecord::Profile>& profiles,
    const std::vector<ProfileRecord::Work>& works) {
  base::Value::List list;
  for (const ProfileRecord::Profile& profile : profiles) {
    base::Value::Dict entry;
    entry.Set("basename", profile.basename);
    entry.Set("inode", std::to_string(profile.identity.inode));
    entry.Set("generation", std::to_string(profile.identity.generation));
    entry.Set("birth_ns", std::to_string(profile.identity.birth_ns));
    entry.Set("marker", profile.identity.marker);
    entry.Set("incarnation", Hex(profile.incarnation));
    entry.Set("gone", profile.gone);
    list.Append(std::move(entry));
  }
  base::Value::Dict root;
  root.Set("version", kVersion);
  root.Set("profiles", std::move(list));
  // Left out while there is none: a record without creations stays as an
  // earlier build wrote it.
  if (!works.empty()) {
    base::Value::List work_list;
    for (const ProfileRecord::Work& work : works) {
      base::Value::Dict entry;
      entry.Set("store", Hex(work.store));
      entry.Set("operation", Hex(work.operation));
      entry.Set("kind", kCreation);
      if (work.basename) {
        entry.Set("basename", *work.basename);
      }
      if (work.incarnation) {
        entry.Set("incarnation", Hex(*work.incarnation));
      }
      if (work.name) {
        entry.Set("name", *work.name);
      }
      entry.Set("run", work.run);
      if (work.outcome) {
        entry.Set("outcome",
                  *work.outcome == ProfileRecord::Work::Outcome::kCreated
                      ? kCreated
                      : kNotCreated);
      }
      work_list.Append(std::move(entry));
    }
    root.Set("works", std::move(work_list));
  }
  std::string json;
  if (!base::JSONWriter::Write(root, &json)) {
    return std::nullopt;
  }
  return json;
}

// The whole file |path|; nullopt when it cannot be read; "" with |*missing|
// when it does not exist.
std::optional<std::string> ReadWhole(const std::string& path, bool* missing) {
  *missing = false;
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    *missing = errno == ENOENT;
    return std::nullopt;
  }
  std::string text;
  char buffer[4096];
  for (;;) {
    const ssize_t got = ::read(fd, buffer, sizeof(buffer));
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got < 0) {
      ::close(fd);
      return std::nullopt;
    }
    if (got == 0) {
      break;
    }
    text.append(buffer, static_cast<size_t>(got));
  }
  ::close(fd);
  return text;
}

bool WriteAll(int fd, std::string_view data) {
  while (!data.empty()) {
    const ssize_t wrote = ::write(fd, data.data(), data.size());
    if (wrote < 0 && errno == EINTR) {
      continue;
    }
    if (wrote <= 0) {
      return false;
    }
    data.remove_prefix(static_cast<size_t>(wrote));
  }
  return true;
}

std::string DirectoryOf(const std::string& path) {
  const size_t slash = path.rfind('/');
  return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

// Writes |data| to |path| atomically: a temporary file in the same
// directory, fsync, rename, fsync of the directory
// (DataCoreProfileRecord.swift:235-275). |before_rename| (tests) may fail
// the write after the temporary file is written. The temporary file is
// removed when anything fails.
bool WriteAtomically(const std::string& path,
                     std::string_view data,
                     const std::function<bool()>& before_rename) {
  const std::string directory = DirectoryOf(path);
  std::string temporary = path + ".XXXXXX";
  const int fd = ::mkostemp(temporary.data(), O_CLOEXEC);
  if (fd < 0) {
    return false;
  }
  bool ok = WriteAll(fd, data) && ::fsync(fd) == 0;
  ok = (::close(fd) == 0) && ok;
  ok = ok && (!before_rename || before_rename());
  ok = ok && ::rename(temporary.c_str(), path.c_str()) == 0;
  if (!ok) {
    ::unlink(temporary.c_str());
    return false;
  }
  // The rename itself is durable once the directory is.
  const int dir_fd =
      ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dir_fd >= 0) {
    ::fsync(dir_fd);
    ::close(dir_fd);
  }
  return true;
}

// The marker of the directory |path| (the fallback identity): read, or
// made when missing.
std::optional<std::string> Marker(const std::string& path) {
  const std::string file = path + "/" + kProfileMarkerName;
  bool missing = false;
  std::optional<std::string> text = ReadWhole(file, &missing);
  if (text && !text->empty()) {
    return text;
  }
  if (!missing && !text) {
    return std::nullopt;
  }
  const std::optional<std::string> bytes = SecureRandomBytes(kMarkerBytes);
  if (!bytes) {
    return std::nullopt;
  }
  std::string marker = Hex(*bytes);
  if (!WriteAtomically(file, marker, nullptr)) {
    return std::nullopt;
  }
  return marker;
}

// A basename names a directory of the profiles' directory, never a path.
bool IsBasename(const std::string& name) {
  return !name.empty() && name != "." && name != ".." &&
         name.find('/') == std::string::npos &&
         name.find('\0') == std::string::npos;
}

}  // namespace

std::optional<DirectoryIdentity> ReadDirectoryIdentity(const std::string& path,
                                                       bool birth_time) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) {
    return std::nullopt;
  }
  struct statx info = {};
  const bool stated = ::statx(fd, "", AT_EMPTY_PATH | AT_STATX_SYNC_AS_STAT,
                              STATX_TYPE | STATX_INO | STATX_BTIME, &info) == 0;
  // Not every filesystem keeps a generation: 0 then.
  int generation = 0;
  if (::ioctl(fd, FS_IOC_GETVERSION, &generation) != 0) {
    generation = 0;
  }
  ::close(fd);
  if (!stated || !(info.stx_mask & STATX_TYPE) || !S_ISDIR(info.stx_mode) ||
      !(info.stx_mask & STATX_INO)) {
    return std::nullopt;
  }
  DirectoryIdentity identity;
  identity.inode = info.stx_ino;
  identity.generation = static_cast<uint32_t>(generation);
  // Where the filesystem reports a birth time (stx_mask), the inode and the
  // birth time; otherwise the inode and the marker.
  if (birth_time && (info.stx_mask & STATX_BTIME)) {
    identity.birth_ns =
        static_cast<int64_t>(info.stx_btime.tv_sec) * 1'000'000'000 +
        info.stx_btime.tv_nsec;
    return identity;
  }
  std::optional<std::string> marker = Marker(path);
  if (!marker) {
    return std::nullopt;
  }
  identity.marker = std::move(*marker);
  return identity;
}

const std::string& ProcessRun() {
  static const std::string* const kRun = [] {
    const std::optional<std::string> bytes = SecureRandomBytes(16);
    return new std::string(bytes ? Hex(*bytes) : std::string());
  }();
  return *kRun;
}

std::optional<std::string> SecureRandomBytes(size_t count) {
  std::string bytes(count, '\0');
  size_t done = 0;
  while (done < bytes.size()) {
    const ssize_t got = getrandom(bytes.data() + done, bytes.size() - done, 0);
    if (got < 0 && errno == EINTR) {
      continue;
    }
    if (got <= 0) {
      return std::nullopt;
    }
    done += static_cast<size_t>(got);
  }
  return bytes;
}

ProfileRecord::ProfileRecord(Options options) : options_(std::move(options)) {}

std::shared_ptr<ProfileRecord> ProfileRecord::Shared(Options options) {
  // Never destroyed: other records may be asked for until the process ends.
  static auto* const kRecords =
      new std::map<std::string, std::weak_ptr<ProfileRecord>>();
  std::weak_ptr<ProfileRecord>& slot = (*kRecords)[options.path];
  if (std::shared_ptr<ProfileRecord> held = slot.lock()) {
    return held;
  }
  auto made = std::make_shared<ProfileRecord>(std::move(options));
  slot = made;
  return made;
}

bool ProfileRecord::Load() {
  if (loaded_) {
    return true;
  }
  if (faulted_) {
    return false;
  }
  bool missing = false;
  const std::optional<std::string> text = ReadWhole(options_.path, &missing);
  if (missing) {
    // No file: an empty record (DataCoreProfileRecord.swift:215-219).
    loaded_ = true;
    return true;
  }
  std::optional<Contents> contents = text ? Parse(*text) : std::nullopt;
  if (!contents) {
    // Left as it is; every use cannot tell; said once, without contents and
    // without the directory (:212-233).
    faulted_ = true;
    std::fprintf(stderr,
                 "[PhiClient] data core: the native profile record cannot be "
                 "read (%s); it is left as it is\n",
                 kFileName);
    return false;
  }
  profiles_ = std::move(contents->profiles);
  works_ = std::move(contents->works);
  loaded_ = true;
  return true;
}

bool ProfileRecord::Write(const std::vector<Profile>& profiles,
                          const std::vector<Work>& works) {
  const std::optional<std::string> json = Serialize(profiles, works);
  // The record's directory (<user data dir>/Phi) is made when missing
  // (DataCoreProfileRecord.swift:244).
  const std::string directory = DirectoryOf(options_.path);
  const bool written =
      json && (::mkdir(directory.c_str(), 0700) == 0 || errno == EEXIST) &&
      WriteAtomically(options_.path, *json, options_.before_rename_for_testing);
  if (!written) {
    std::fprintf(stderr,
                 "[PhiClient] data core: the native profile record could not "
                 "be written (%s)\n",
                 kFileName);
  }
  return written;
}

ProfileRecord::Profile* ProfileRecord::FindLive(std::vector<Profile>& profiles,
                                                const std::string& basename) {
  for (Profile& profile : std::views::reverse(profiles)) {
    if (profile.basename == basename && !profile.gone) {
      return &profile;
    }
  }
  return nullptr;
}

std::optional<std::string> ProfileRecord::Incarnation(
    const std::string& basename) {
  if (!IsBasename(basename) || options_.profiles_dir.empty() || !Load()) {
    return std::nullopt;
  }
  const std::optional<DirectoryIdentity> identity =
      options_.identity(options_.profiles_dir + "/" + basename);
  if (!identity) {
    return std::nullopt;
  }
  // DataCoreProfileContents.resolve (DataCoreProfileRecord.swift:128-139):
  // the current entry of the basename keeps its value while its directory
  // is the same; another directory marks it gone and mints a new one.
  std::vector<Profile> next = profiles_;
  if (Profile* live = FindLive(next, basename)) {
    if (live->identity == *identity) {
      return live->incarnation;
    }
    live->gone = true;
  }
  std::optional<std::string> minted = options_.random(kIncarnationSize);
  if (!minted || minted->size() != kIncarnationSize) {
    return std::nullopt;
  }
  next.push_back(Profile{basename, *identity, *minted, false});
  // Nothing is taken when the write fails (:199-210).
  if (!Write(next, works_)) {
    return std::nullopt;
  }
  profiles_ = std::move(next);
  return minted;
}

std::optional<std::string> ProfileRecord::Latest(const std::string& basename) {
  if (!Load()) {
    return std::nullopt;
  }
  for (const Profile& profile : std::views::reverse(profiles_)) {
    if (profile.basename == basename) {
      return profile.incarnation;
    }
  }
  return std::nullopt;
}

bool ProfileRecord::MarkGone(const std::string& basename) {
  if (!Load()) {
    return false;
  }
  std::vector<Profile> next = profiles_;
  Profile* live = FindLive(next, basename);
  if (!live) {
    return false;
  }
  live->gone = true;
  if (!Write(next, works_)) {
    return false;
  }
  profiles_ = std::move(next);
  return true;
}

std::optional<std::string> ProfileRecord::MarkGoneForProof(
    const std::string& basename) {
  std::optional<std::string> latest = Latest(basename);
  if (!latest) {
    return std::nullopt;
  }
  // DataCoreProfileContents.update (DataCoreProfileRecord.swift:201-210):
  // nothing to mark writes nothing; a mark that cannot be written is no
  // proof.
  std::vector<Profile> next = profiles_;
  if (Profile* live = FindLive(next, basename)) {
    live->gone = true;
    if (!Write(next, works_)) {
      return std::nullopt;
    }
    profiles_ = std::move(next);
  }
  return latest;
}

std::optional<std::vector<ProfileRecord::Profile>> ProfileRecord::Read() {
  if (!Load()) {
    return std::nullopt;
  }
  return profiles_;
}

std::optional<std::vector<ProfileRecord::Work>> ProfileRecord::Works() {
  if (!Load()) {
    return std::nullopt;
  }
  return works_;
}

std::optional<ProfileRecord::Work> ProfileRecord::FindWork(
    const std::string& store,
    const std::string& operation) {
  if (!Load()) {
    return std::nullopt;
  }
  for (const Work& work : works_) {
    if (work.store == store && work.operation == operation) {
      return work;
    }
  }
  return std::nullopt;
}

bool ProfileRecord::PutWork(const Work& work) {
  if (!Load()) {
    return false;
  }
  std::vector<Work> next = works_;
  const auto same = std::ranges::find_if(next, [&](const Work& kept) {
    return kept.store == work.store && kept.operation == work.operation;
  });
  if (same != next.end()) {
    *same = work;
  } else {
    next.push_back(work);
  }
  if (!Write(profiles_, next)) {
    return false;
  }
  works_ = std::move(next);
  return true;
}

}  // namespace phi_client::data_core
