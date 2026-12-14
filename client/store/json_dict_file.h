// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_JSON_DICT_FILE_H_
#define CLIENT_STORE_JSON_DICT_FILE_H_

#include <string>

#include "base/values.h"

namespace phi_client {

// One JSON object in one file, read once and written whole. Members the
// owner does not touch are written back as they were (Windows PhiStore keeps
// unknown top-level keys: phi_store.h:280-289).
//
// A file that is not a JSON object is renamed aside as
// <file>.corrupt-<milliseconds since the epoch> and read as empty (Windows
// PhiReadJsonFile; the same rule core_space_source.cc applies to the
// account defaults). A file that exists but cannot be read is left alone and
// turns saving off for the session.
class JsonDictFile {
 public:
  explicit JsonDictFile(std::string path);

  // Reads the file. Absent is empty; see above for the other cases.
  void Load();
  const base::DictValue& dict() const { return dict_; }
  bool saving_blocked() const { return blocked_; }

  // Writes `next` as the whole file (temp file, fsync, rename) and takes it
  // as the copy only when that worked. False when saving is blocked or the
  // write failed.
  bool Save(base::DictValue next);

 private:
  std::string path_;
  base::DictValue dict_;
  bool blocked_ = false;
};

}  // namespace phi_client

#endif  // CLIENT_STORE_JSON_DICT_FILE_H_
