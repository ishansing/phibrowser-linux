// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_PROFILE_RECORD_H_
#define CLIENT_STORE_DATA_CORE_PROFILE_RECORD_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The record of this machine's physical profiles and their incarnations: the 32
// bytes that the data core asks of the host for a profile (phi_host.proto
// ProfilePresent.incarnation, DeleteProfile.incarnation: "32 bytes that name
// this one physical Profile for as long as it lives"). As Mac keeps it
// (phibrowser-mac integration/phi-data-core 84ad0715, Sources/DataCore/
// DataCoreProfileRecord.swift): one file per device beside the browser's own
// data, shared by every account's core (:31-34); one entry per physical
// profile, kept after it is gone (:39-47); 32 random bytes minted at the first
// observation (DataCoreProfiles.swift:136-146); a directory of another identity
// under a basename is another physical profile: the old entry is marked gone
// and a new incarnation is minted (:124-139).

namespace phi_client::data_core {

// What tells two directories apart (DataCoreProfileRecord.swift:9-16: the file
// number and the birth time). Linux: statx's inode, the inode's generation and
// the birth time where the filesystem reports one; where it does not, the inode
// and the text of a marker file that the client keeps inside the directory (a
// directory made again has no marker, so another one; the core author's
// fallback).
struct DirectoryIdentity {
  uint64_t inode = 0;
  // The inode's generation (FS_IOC_GETVERSION; 0 where the filesystem has
  // none). A file's times come from the kernel's coarse clock, so a
  // directory removed and made again within one tick can get the same
  // inode and the same birth time; ext4 gives a reused inode another
  // generation (seen in the unit test, 2026-12-12).
  uint64_t generation = 0;
  // Nanoseconds since 1970; 0 when |marker| is used.
  int64_t birth_ns = 0;
  // Empty when the birth time is used.
  std::string marker;

  bool operator==(const DirectoryIdentity&) const = default;
};

// The name of the marker file inside a profile directory (the fallback
// above).
inline constexpr char kProfileMarkerName[] = ".phi-profile-identity";

// The identity of the directory |path|; nullopt when it is no directory,
// cannot be read, or its marker can neither be read nor made.
// |birth_time| false takes the marker even where a birth time is reported
// (tests only).
std::optional<DirectoryIdentity> ReadDirectoryIdentity(const std::string& path,
                                                       bool birth_time = true);

// |count| bytes of the kernel's random source (getrandom, as the client's
// other random values); nullopt when it fails.
std::optional<std::string> SecureRandomBytes(size_t count);

// "The ID of this process run, a random value per launch"
// (DataCoreProfileRecord.swift:180-181): 16 random bytes as hex, the same
// for every record of the process ("" when the random source failed).
const std::string& ProcessRun();

class ProfileRecord {
 public:
  // The file's name, Mac's (DataCoreProfileRecord.swift:178), in
  // <user data dir>/Phi/.
  static constexpr char kFileName[] = "Phi Native Profiles.json";
  static constexpr size_t kIncarnationSize = 32;

  struct Profile {
    std::string basename;
    DirectoryIdentity identity;
    std::string incarnation;  // kIncarnationSize bytes.
    // The native list no longer holds this physical profile.
    bool gone = false;
  };

  // One creation that the data core asked for (create_profile), under its store
  // and operation (Mac DataCoreProfileRecord.swift:64-78). Mac's member names
  // and meanings; Linux keeps the kind `creation` only (no receipts for
  // deletions), so the kind has no field. "The intent is written before the
  // bridge call, the outcome after it."
  struct Work {
    enum class Outcome { kCreated, kNotCreated };
    std::string store;      // Bytes (MountReady.store).
    std::string operation;  // Bytes (CreateProfile.creation).
    std::optional<std::string> basename;
    std::optional<std::string> incarnation;  // kIncarnationSize bytes.
    // The name the framework was asked for.
    std::optional<std::string> name;
    // The process run that wrote the intent (ProcessRun()).
    std::string run;
    std::optional<Outcome> outcome;

    bool operator==(const Work&) const = default;
  };

  struct Options {
    // The record file.
    std::string path;
    // The directory that holds the profile directories (the user data
    // directory).
    std::string profiles_dir;
    std::function<std::optional<std::string>(size_t)> random =
        SecureRandomBytes;
    std::function<std::optional<DirectoryIdentity>(const std::string& path)>
        identity =
            [](const std::string& path) { return ReadDirectoryIdentity(path); };
    // The run written into a new work.
    std::string run = ProcessRun();
    // Tests only: runs after the temporary file is written, before the
    // rename; false fails the write there.
    std::function<bool()> before_rename_for_testing;
  };

  explicit ProfileRecord(Options options);
  // UI thread: the one record of |options.path| in this process while any
  // holder keeps it, else a new one (read at its first use). Mac keeps one
  // record per device for every account's core (DataCoreProfileRecord.
  // swift:31-34, 169-174, one actor): two mounts, or a creation answered after
  // its mount ended, never write over each other's changes from an older copy.
  static std::shared_ptr<ProfileRecord> Shared(Options options);
  ProfileRecord(const ProfileRecord&) = delete;
  ProfileRecord& operator=(const ProfileRecord&) = delete;

  // The incarnation of the physical profile that the listed basename
  // |basename| names now, minted and written at its first observation.
  // nullopt ("cannot tell") when the basename names no directory of
  // |profiles_dir|, the directory's identity cannot be read, the record
  // cannot be read, or a change cannot be written (nothing is taken then).
  std::optional<std::string> Incarnation(const std::string& basename);
  // The incarnation of the last physical profile the record holds for
  // |basename|, gone or not; nullopt when it holds none or cannot be read.
  std::optional<std::string> Latest(const std::string& basename);
  // Marks gone the physical profile of |basename| that is not gone
  // (DataCoreProfileRecord.swift:141-149). False when nothing changed or
  // the change could not be written.
  bool MarkGone(const std::string& basename);
  // For a basename the native list does not hold (Mac
  // DataCoreProfiles.swift:257-266): marks its physical profile gone and gives
  // the incarnation of the last entry the record holds for it, gone or not, as
  // the proof that it is absent. nullopt when the record holds none, cannot be
  // read, or the mark cannot be written (Mac :267-268).
  std::optional<std::string> MarkGoneForProof(const std::string& basename);

  // The record as it stands; nullopt when the file cannot be read.
  std::optional<std::vector<Profile>> Read();
  // Whether the file can be read (it is read at the first use, once).
  bool Readable() { return Load(); }

  // The works as they stand; nullopt when the file cannot be read.
  std::optional<std::vector<Work>> Works();
  // The work under |store| and |operation| (DataCoreProfileRecord.swift:
  // 95-97); nullopt when there is none or the file cannot be read (ask
  // Readable() to tell them apart).
  std::optional<Work> FindWork(const std::string& store,
                               const std::string& operation);
  // Replaces the work of the same store and operation, or adds it (:151-
  // 157), and writes the record. False when the file cannot be read or the
  // write fails: nothing is taken then (:199-210).
  bool PutWork(const Work& work);
  const std::string& run() const { return options_.run; }

 private:
  // Reads the file at the first use, once. False when it cannot be read.
  bool Load();
  bool Write(const std::vector<Profile>& profiles,
             const std::vector<Work>& works);
  // The entry of |basename| in |profiles| that is not gone, if any.
  static Profile* FindLive(std::vector<Profile>& profiles,
                           const std::string& basename);

  Options options_;
  bool loaded_ = false;
  bool faulted_ = false;
  std::vector<Profile> profiles_;
  std::vector<Work> works_;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_PROFILE_RECORD_H_
