// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_GLOBAL_PREFERENCES_FILE_H_
#define CLIENT_STORE_GLOBAL_PREFERENCES_FILE_H_

#include <memory>
#include <string>

#include "client/access_controller.h"

namespace phi_client {

// "This installation has written a session restore record": set once, when the
// shell controller's first record write lands, never cleared. A key of Linux's
// own, on neither Mac nor Windows: the first start of the version that brought
// session restore, which has no record yet, opens one Phi window and drops the
// old session's windows; once the mark is set a start without a record is Mac's
// full replay.
inline constexpr BoolSettingKey kRestoreRecordWritten{
    "linuxSessionRestoreRecordWritten", false};

// The device-wide preferences file: <user_data_dir>/Phi/PhiPreferences.json. It
// is a JSON object with the Windows client's key names and types
// (phibrowser-win phi_app_model.cc:262-266, :425-427):
//   "schema": 1                (Windows PhiStore stamps the schema)
//   "guestModeEnabled": bool   the persisted guest choice
//   "phiLoginPhase": int       the phase last written for any account
//   "analyticsEnabled": bool   the usage-metrics consent
// plus one key that exists only here, "accountLoginPhases": {sub: int}, the
// per-account onboarding phases. Windows keeps those in each account's defaults
// file (phi_preferences.cc:806-835); on Linux the account's open store holds
// its defaults file in memory and rewrites it whole, so a second writer there
// would be lost. The application settings (BoolSettingKey) are top-level keys
// under Mac's UserDefaults names, as Windows keeps them here. One more key
// exists only here: kRestoreRecordWritten above. The analytics' identity is two
// text keys of their own, "posthogAnonymousId" and "posthogDistinctId"
// (client/store/telemetry_uploader.h), written only when an analytics
// configuration is installed. Keys the file has that this class does not know
// are written back as they were.
//
// Read once at open; every setter writes the file at once and is a no-op for
// an unchanged value. A write that fails leaves the value as it was and is
// logged to stderr. UI thread only.
std::unique_ptr<GlobalPreferences> OpenGlobalPreferences(
    const std::string& user_data_dir);

}  // namespace phi_client

#endif  // CLIENT_STORE_GLOBAL_PREFERENCES_FILE_H_
