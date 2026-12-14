// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_TEST_FAKE_URL_RULE_STORE_H_
#define CLIENT_TEST_FAKE_URL_RULE_STORE_H_

#include <algorithm>
#include <string>
#include <vector>

#include "client/url_rule_store.h"

namespace phi_client {

// A UrlRuleStore over a list; it can be closed and can refuse writes.
class FakeUrlRuleStore : public UrlRuleStore {
 public:
  bool Usable() const override { return usable; }
  std::vector<UrlRule> Rules() override {
    return usable ? rules : std::vector<UrlRule>();
  }
  bool ApplyEdits(const std::vector<UrlRuleEdit>& upserts,
                  const std::vector<std::string>& deleted_ids) override {
    ++writes;
    if (!usable || refuses) {
      return false;
    }
    std::erase_if(rules, [&](const UrlRule& rule) {
      return std::find(deleted_ids.begin(), deleted_ids.end(), rule.id) !=
             deleted_ids.end();
    });
    for (const UrlRuleEdit& edit : upserts) {
      UrlRule rule;
      rule.id = edit.id.empty() ? "rule-" + std::to_string(++made) : edit.id;
      rule.space_id = edit.space_id;
      rule.host = edit.host;
      rule.path_prefix = edit.path_prefix;
      rule.ask = edit.ask;
      std::erase_if(rules, [&](const UrlRule& r) { return r.id == rule.id; });
      rules.push_back(rule);
    }
    return true;
  }
  std::vector<UrlRule> rules;
  bool usable = true;
  bool refuses = false;
  int writes = 0;
  int made = 0;
};

}  // namespace phi_client

#endif  // CLIENT_TEST_FAKE_URL_RULE_STORE_H_
