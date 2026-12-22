// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_PINS_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_PINS_SOURCE_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "client/pin_store.h"
#include "client/pinned_tabs.h"
#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/tab_backend.h"
#include "datacore/codec/host_v1.h"
#include "datacore/model/pins_view.h"
#include "datacore/model/read_model.h"

namespace phi_client::data_core {

class ProfilesSource;

// The account's pinned records from the data core's PINS view and their writes
// through the core: each waits for the core's answer and the re-read
// (write_channel.h), so Pins() shows the new state when a write returns true or
// an id. The favicons of Pins and bookmarks are the rows' device-local images,
// kept here by row revision. SaveProfileNames goes to the profile rows. A
// change of scope gives the Pins new ids; the source keeps the map of the last
// conversion (phi_host.proto PinIdChanges) for ResolvePin and Variants.
class PinsSource final : public PinStore {
 public:
  // |wrote| runs after every write the channel carried: the source then
  // delivers, from a later task, what the observer was not told meanwhile
  // (data_core_source.cc WakeForHeld). |profiles| null: SaveProfileNames is
  // false.
  PinsSource(ReadAccess& access,
             WriteChannel& channel,
             std::function<void()> wrote,
             ProfilesSource* profiles = nullptr)
      : access_(access),
        channel_(channel),
        wrote_(std::move(wrote)),
        profiles_(profiles) {}

  bool Usable() const override;
  std::vector<PinRecord> Pins(const std::string& profile_id,
                              const std::string& space_id) override;
  std::string CreatePin(const std::string& profile_id,
                        const std::string& space_id,
                        const std::string& url,
                        const std::string& title) override;
  // The core's limit (phi_host.proto NewPin.panes).
  size_t MaxPinUnitPanes() const override { return 4; }
  std::vector<std::string> CreatePinUnit(const std::string& profile_id,
                                         const std::string& space_id,
                                         const std::vector<PinPane>& panes,
                                         const std::string& layout,
                                         std::optional<size_t> index) override;
  bool RemovePinUnit(const std::string& guid,
                     const std::string& profile_id,
                     const std::string& space_id) override;
  bool MovePinUnit(const std::string& guid,
                   const std::string& before,
                   const std::string& profile_id,
                   const std::string& space_id) override;
  bool RemovePin(const std::string& guid,
                 const std::string& profile_id,
                 const std::string& space_id) override;
  bool SetPinUnitLayout(const std::string& guid,
                        const std::string& layout) override;
  bool UpdatePinUrl(const std::string& guid, const std::string& url) override;
  bool UpdatePin(const std::string& guid,
                 const std::string& url,
                 const std::string& title) override;
  bool UpdatePinIcon(const std::string& guid, const std::string& icon) override;
  bool Favicon(const std::string& guid, FaviconBitmap* out) override;
  bool SetFavicon(const std::string& guid,
                  const FaviconBitmap& bitmap) override;
  bool SetLastSeen(const std::string& guid) override;
  PinnedTabScope Scope() const override;
  PinScopeChange ChangeScope(PinnedTabScope scope,
                             const std::string& preferred_profile_id,
                             const std::string& preferred_space_id) override;
  bool SaveProfileNames(
      const std::map<std::string, std::string>& names) override;
  bool ForgetProfile(const std::string& profile_id) override;
  std::vector<PinVariant> Variants(const std::string& profile_id,
                                   const std::string& space_id) override;
  std::string ResolvePin(const std::string& guid,
                         const std::string& profile_id,
                         const std::string& space_id) override;
  std::optional<std::map<std::string, std::string>> ScopeIdChanges(
      const std::string& profile_id,
      const std::string& space_id) override;
  std::optional<ActivePinRecord> ActivePin(const std::string& guid) override;

  // The read of the ids a conversion under |operation| changed
  // (phi_host.proto ReadPinIdChanges).
  static host_v1::Submission IdChangesRead(const std::string& operation);
  // Keeps |changes|, the map of the conversion under |operation|, in place of
  // the one kept before (a PinScopeApplied the source read).
  void KeepIdChanges(const std::string& operation,
                     const host_v1::PinIdChanges& changes);
  // The operation whose map is kept ("" for none).
  const std::string& converted_by() const { return converted_by_; }
  // ChangeScope runs (its steps are several writes).
  bool changing_scope() const { return changing_scope_; }

 private:
  // ChangeScope's two steps and the id map, once the pre-checks passed.
  PinScopeChange RequestAndApply(const model::PinsView& view,
                                 PinnedTabScope scope,
                                 const std::string& preferred_profile_id,
                                 const std::string& preferred_space_id);
  // Reads the map of the last conversion and keeps it; false after its
  // line when it could not be read.
  bool ReadIdChanges();
  // Runs |work| through the channel with no family to wait for: its
  // Completed of kind |Index| when it came; the line otherwise.
  template <size_t Index>
  std::optional<
      std::variant_alternative_t<Index, decltype(host_v1::Completed::result)>>
  ReadForIds(host_v1::Submission work);
  // The lineages |id| carries: those of the Pins it came from in the last
  // conversion, else its own id (pinned_rebind.h PinVariant).
  std::vector<std::string> LineagesOf(const std::string& id) const;
  // Whether the PINS view lists the Pin |guid| (false when the store is not
  // usable).
  bool Has(const std::string& guid) const;
  // UpdatePinUrl and UpdatePin: an EditPin of |guid| with |url| and, when
  // set, |title|.
  bool Edit(const char* call,
            const std::string& guid,
            const std::string& url,
            const std::optional<std::string>& title);
  // What the image cache needs of a Pin or (not a folder) bookmark.
  struct ImageRowView {
    int64_t revision = 0;
    bool image = false;           // Its primary image flag.
    host_v1::Family family = {};  // The family that lists it.
  };
  // Nullopt when no view lists |id| (or the store is not usable).
  std::optional<ImageRowView> ImageRow(const std::string& id) const;
  // Keeps |bitmap| for |guid| under |revision|; first drops the kept images of
  // rows no view lists any more, when there are more of them than rows.
  void KeepImage(const std::string& guid,
                 int64_t revision,
                 std::optional<FaviconBitmap> bitmap);
  // The PINS view; null when the store is not usable.
  std::shared_ptr<const model::PinsView> View() const;
  // After the channel carried a write: wakes the held notice and, when
  // there is no answer, writes the line with |why|; the answer otherwise.
  std::optional<host_v1::Completed> Answered(
      const char* call,
      std::optional<host_v1::Completed> completed,
      const std::string& why);
  // Runs |command| through the channel, waiting for PINS. The Outcome when
  // its kind is one of |success|; otherwise nullopt after the line.
  std::optional<host_v1::Outcome> Write(const char* call,
                                        host_v1::Command command,
                                        std::initializer_list<size_t> success);
  // Runs |work| (a submission that is not a command) through the channel,
  // waiting for |reads|; the Completed, or nullopt after the line.
  std::optional<host_v1::Completed> Submit(const char* call,
                                           host_v1::Submission work,
                                           const model::Families& reads);

  ReadAccess& access_;
  WriteChannel& channel_;
  const std::function<void()> wrote_;
  ProfilesSource* const profiles_;
  bool changing_scope_ = false;
  // The last conversion: its operation, each owner's old id -> new id, and each
  // new id's lineages.
  std::string converted_by_;
  std::map<model::OwnerKey, std::map<std::string, std::string>> copies_;
  std::map<std::string, std::vector<std::string>> lineages_;
  // A row's image as last read or written: by row id, under the row's revision
  // then; nullopt for a row that has none this client can show.
  struct KeptImage {
    int64_t revision = 0;
    std::optional<FaviconBitmap> bitmap;
  };
  std::map<std::string, KeptImage> images_;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_PINS_SOURCE_H_
