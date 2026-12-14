// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// NormalizedRuleValue (client/url_rule_editing.h). It sits in client/store
// because the core's normalization is compiled only with that directory's
// include roots.

#include "client/phi_url_rule_normalize.h"
#include "client/url_rule_editing.h"

namespace phi_client {

EncodedRuleValue NormalizedRuleValue(const EncodedRuleValue& value) {
  return {store::NormalizedRuleHost(value.host),
          store::NormalizedRulePathPrefix(value.path_prefix)};
}

}  // namespace phi_client
