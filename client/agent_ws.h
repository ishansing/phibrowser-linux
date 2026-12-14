// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#ifndef CLIENT_AGENT_WS_H_
#define CLIENT_AGENT_WS_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace phi_client {

// RFC 6455 framing for the agent control channel's WebSocket connections,
// server side (the Windows decoder, phibrowser-win
// client/phi_control_server.cc:300-505, rewritten). No I/O.

enum WsOpcode : int {
  kWsContinuation = 0,
  kWsText = 1,
  kWsBinary = 2,
  kWsClose = 8,
  kWsPing = 9,
  kWsPong = 10,
};

// One unmasked server-to-client frame holding all of `payload`.
std::string WsFrame(int opcode, std::string_view payload);
// A close frame with a status code (1001 going away, 1002 protocol error).
std::string WsCloseFrame(uint16_t code);

// Incremental decoder of client frames. Data frames are reassembled across
// continuations; control frames (close, ping, pong) are delivered the moment
// they arrive, also between the fragments of a message.
class WsDecoder {
 public:
  enum Result { kNeedMore, kMessage, kProtocolError };

  // `max_message`: the largest message (and frame) accepted; beyond it the
  // stream is a protocol error (Windows kMaxWsMessage, 16 MB).
  explicit WsDecoder(size_t max_message) : max_message_(max_message) {}

  // Consumes complete frames from the front of `buffer`. kMessage fills
  // `opcode` (text, binary, close, ping or pong) and `payload`. A protocol
  // error is final: an unmasked client frame (RFC 6455 section 5.1), a
  // reserved bit or opcode, a fragmented or oversized control frame, a
  // continuation of nothing, a new message inside a fragmented one, or a
  // frame or message over `max_message`.
  Result Next(std::string* buffer, int* opcode, std::string* payload);

 private:
  const size_t max_message_;
  int fragment_opcode_ = 0;
  std::string fragment_;
};

}  // namespace phi_client

#endif  // CLIENT_AGENT_WS_H_
