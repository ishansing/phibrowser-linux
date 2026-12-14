// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_SHELL_UI_POSTER_H_
#define CLIENT_SHELL_UI_POSTER_H_

#include "chrome/browser/phinomenon/phi_framework/phi_linux_shell_api.h"
#include "client/ui_channel.h"

namespace phi_client {

// The UiChannel's poster over the Linux shell interface: PostTask, which the
// framework runs on the UI thread, outside every callback (rule 7), and may
// never run at shutdown. `host` lives until the process ends (the interface
// says so).
class ShellUiPoster : public UiPoster {
 public:
  explicit ShellUiPoster(phi_framework::PhiLinuxShellHost* host)
      : host_(host) {}

  void PostToUi(void (*task)(void*), void* context, int delay_ms) override {
    host_->PostTask(task, context, delay_ms);
  }

 private:
  phi_framework::PhiLinuxShellHost* host_;
};

}  // namespace phi_client

#endif  // CLIENT_SHELL_UI_POSTER_H_
