// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_READER_OFFER_H_
#define CLIENT_READER_OFFER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace phi_client {

// How long a tab's page stays still before its "readable" is judged again:
// Mac's debounce (Tab.swift:294-305, "so a
// redirect chain judges once, at its destination").
inline constexpr int kReaderOfferDebounceMs = 300;

// Mac's URL gate (ReaderExtractionService.canOfferReader,
// ReaderExtractionService.swift:82-88): an address that is not empty, not one
// of the browser's own local pages (Mac String.isLocalUrlString,
// Tab.swift:1199-1205: the new tab page, the conversation and the skills
// pages; Linux adds Chromium's new tab page address, chrome://new-tab-page,
// which a Linux new tab commits), and whose path does not end in ".pdf" (any
// case).
bool ReaderAddressGate(const std::string& url);

// What the module needs of the process (LinuxShellController's adapter; a
// test's fake). UI thread.
class ReaderOfferPort {
 public:
  virtual ~ReaderOfferPort() = default;
  // Runs `task` on the UI thread after at least `delay_ms` (the shell host's
  // PostTask, shell header rule 7: it cannot be taken back and may never run
  // when the process ends).
  virtual void PostDelayed(int delay_ms, std::function<void()> task) = 0;
  // The "readable" of `tab`, a tab of the Browser `window`, changed.
  virtual void Changed(int64_t window, int32_t tab) = 0;
};

// One tab of a Browser's snapshot: its session id, the address it shows and
// whether it is loading.
struct OfferTab {
  int32_t id = 0;
  std::string url;
  bool loading = false;
};

// Whether the sidebar address bar offers Reader View for a tab (Mac
// Tab.isReaderOfferable, Tab.swift:133-140): only the button reads it, not the
// menu row, the shortcut or the page menu.
//
// Mac's rule, per tab:
// - A load finishing (the falling edge of loading) or the address changing
//   starts the wait again; once kReaderOfferDebounceMs passed with no other
//   such event the value is judged again (Tab.swift:294-305): the URL gate
//   and (Chromium's last verdict was "distillable", or the extension offered
//   exactly the address the tab shows) (Tab.swift:338-344).
// - Chromium's verdict is kept as it comes (Mac's wrapper keeps the last
//   value; the framework sends "no" when a new page commits,
//   tabs_proxy.cc PrimaryPageChanged); its rising edge judges again at once
//   while the tab is not readable (Tab.swift:460-473). A "no" alone changes
//   nothing at once.
// - The extension's reader.offerable with offerable true remembers the
//   address it names and makes the tab readable at once
//   (ReaderExtensionBridge.swift:91-111, Tab.swift:160-166); false is
//   ignored.
// A tab is known from the first snapshot that lists it, or from Chromium's
// verdict before that. A tab its Browser's snapshot no longer lists is held
// by no Browser until the next snapshot of any Browser: one that lists it
// takes it with its state (a moved tab), else it is forgotten (a closed
// tab). Every tab of a Browser that closes is forgotten. A tab no Browser
// holds is not judged and changes nobody's button.
class ReaderOffer {
 public:
  // `port` outlives the module.
  explicit ReaderOffer(ReaderOfferPort& port);
  // A wait still posted does nothing when it runs.
  ~ReaderOffer();
  ReaderOffer(const ReaderOffer&) = delete;
  ReaderOffer& operator=(const ReaderOffer&) = delete;

  // A snapshot of the Browser `window`: its tabs in strip order.
  void OnWindowTabs(int64_t window, const std::vector<OfferTab>& tabs);
  // The Browser `window` is closing.
  void OnBrowserClosing(int64_t window);
  // PhiFrameworkDelegate::OnTabDistillable for `tab`.
  void OnDistillable(int32_t tab, bool distillable);
  // A reader.offerable from Mirage (the channel checked the sender), its
  // payload as sent ({tabId, offerable, url}).
  void OnOfferable(const std::string& payload_json);

  // Whether `tab` is readable now (false for a tab not known).
  bool Readable(int32_t tab) const;
  // How many tabs the module keeps a record of.
  size_t RecordCount() const { return tabs_.size(); }

 private:
  struct Record {
    // The Browser that holds the tab; 0: none (see above).
    int64_t window = 0;
    std::string url;
    bool loading = false;
    bool distillable = false;
    // The address the extension last offered ("" for none).
    std::string offered_url;
    bool readable = false;
    // Raised by each load-finished or address event; a posted wait that
    // finds another number was overtaken (the host's task cannot be taken
    // back).
    uint64_t generation = 0;
  };

  // Starts `tab`'s wait again.
  void Wait(int32_t tab, Record& record);
  // Judges `tab` again by Mac's rule.
  void Judge(int32_t tab, Record& record);
  void Set(int32_t tab, Record& record, bool readable);

  ReaderOfferPort& port_;
  std::map<int32_t, Record> tabs_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace phi_client

#endif  // CLIENT_READER_OFFER_H_
