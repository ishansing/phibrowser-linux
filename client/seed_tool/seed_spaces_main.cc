// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A test-only tool, not part of the library: puts Spaces into an account's
// store so that a real-binary check can have several Spaces before the
// "create Space" UI exists. Usage and paths: seed_spaces.h.

#include <cstdio>
#include <string>
#include <vector>

#include "client/seed_tool/seed_spaces.h"

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  std::string out;
  std::string err;
  const int code = phi_client::seed_tool::RunSeedSpaces(args, &out, &err);
  std::fputs(out.c_str(), stdout);
  std::fputs(err.c_str(), stderr);
  return code;
}
