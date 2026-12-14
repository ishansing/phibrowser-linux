// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_STORE_DATA_CORE_RULES_SOURCE_H_
#define CLIENT_STORE_DATA_CORE_RULES_SOURCE_H_

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "client/store/data_core/read_access.h"
#include "client/store/data_core/write_channel.h"
#include "client/url_rule_store.h"
#include "datacore/codec/host_v1.h"

namespace phi_client::data_core {

// The account's Space URL rules from the data core's RULES view, and their one
// write through the core: it waits for the core's answer and the re-read
// (write_channel.h), so Rules() shows the batch when ApplyEdits returns true.
class RulesSource final : public UrlRuleStore {
 public:
  // |wrote| runs after every write the channel carried: the source then
  // delivers, from a later task, what the observer was not told meanwhile
  // (data_core_source.cc WakeForHeld).
  RulesSource(ReadAccess& access,
              WriteChannel& channel,
              std::function<void()> wrote)
      : access_(access), channel_(channel), wrote_(std::move(wrote)) {}

  bool Usable() const override;
  // In the client core's order, the target's id, then the position in its
  // target (the settings page keeps its order).
  std::vector<UrlRule> Rules() override;
  bool ApplyEdits(const std::vector<UrlRuleEdit>& upserts,
                  const std::vector<std::string>& deleted_ids) override;

 private:
  // Runs |command| through the channel, waiting for RULES: true when the
  // core answered Changed, Unchanged or RulesCreated; otherwise false after
  // the one line.
  bool Write(host_v1::Command command);

  ReadAccess& access_;
  WriteChannel& channel_;
  const std::function<void()> wrote_;
};

}  // namespace phi_client::data_core

#endif  // CLIENT_STORE_DATA_CORE_RULES_SOURCE_H_
