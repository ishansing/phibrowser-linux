// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_ws.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace phi_client {

std::string WsFrame(int opcode, std::string_view payload) {
  std::string frame;
  frame.push_back(static_cast<char>(0x80 | (opcode & 0x0f)));
  const size_t len = payload.size();
  if (len < 126) {
    frame.push_back(static_cast<char>(len));
  } else if (len < 65536) {
    frame.push_back(static_cast<char>(126));
    frame.push_back(static_cast<char>((len >> 8) & 0xff));
    frame.push_back(static_cast<char>(len & 0xff));
  } else {
    frame.push_back(static_cast<char>(127));
    for (int shift = 56; shift >= 0; shift -= 8) {
      frame.push_back(
          static_cast<char>((static_cast<uint64_t>(len) >> shift) & 0xff));
    }
  }
  frame.append(payload);
  return frame;
}

std::string WsCloseFrame(uint16_t code) {
  const std::array<char, 2> body = {static_cast<char>(code >> 8),
                                    static_cast<char>(code & 0xff)};
  return WsFrame(kWsClose, std::string_view(body.data(), body.size()));
}

WsDecoder::Result WsDecoder::Next(std::string* buffer,
                                  int* opcode,
                                  std::string* payload) {
  for (;;) {
    if (buffer->size() < 2) {
      return kNeedMore;
    }
    const auto byte = [buffer](size_t i) {
      return static_cast<uint8_t>((*buffer)[i]);
    };
    const bool fin = (byte(0) & 0x80) != 0;
    const int op = byte(0) & 0x0f;
    const bool masked = (byte(1) & 0x80) != 0;
    // No extension is ever negotiated, so a reserved bit is an error; a
    // client frame must be masked (RFC 6455 sections 5.1, 5.2).
    if ((byte(0) & 0x70) != 0 || !masked) {
      return kProtocolError;
    }
    uint64_t len = byte(1) & 0x7f;
    size_t offset = 2;
    if (len == 126) {
      if (buffer->size() < 4) {
        return kNeedMore;
      }
      len = (static_cast<uint64_t>(byte(2)) << 8) | byte(3);
      offset = 4;
    } else if (len == 127) {
      if (buffer->size() < 10) {
        return kNeedMore;
      }
      len = 0;
      for (size_t i = 2; i < 10; ++i) {
        len = (len << 8) | byte(i);
      }
      offset = 10;
    }
    if (len > max_message_) {
      return kProtocolError;
    }
    const size_t mask_at = offset;
    offset += 4;
    if (buffer->size() < offset + len) {
      return kNeedMore;
    }
    std::string data = buffer->substr(offset, static_cast<size_t>(len));
    for (size_t i = 0; i < data.size(); ++i) {
      data[i] = static_cast<char>(data[i] ^ (*buffer)[mask_at + (i % 4)]);
    }
    buffer->erase(0, offset + static_cast<size_t>(len));

    if (op >= kWsClose) {
      // Control frame: never fragmented, at most 125 bytes.
      if (!fin || len > 125 || op > kWsPong) {
        return kProtocolError;
      }
      *opcode = op;
      *payload = std::move(data);
      return kMessage;
    }
    if (op == kWsContinuation) {
      if (fragment_opcode_ == 0) {
        return kProtocolError;
      }
      fragment_ += data;
    } else if (op == kWsText || op == kWsBinary) {
      if (fragment_opcode_ != 0) {
        return kProtocolError;
      }
      fragment_opcode_ = op;
      fragment_ = std::move(data);
    } else {
      return kProtocolError;  // Reserved data opcode.
    }
    if (fragment_.size() > max_message_) {
      return kProtocolError;
    }
    if (fin) {
      *opcode = fragment_opcode_;
      *payload = std::move(fragment_);
      fragment_opcode_ = 0;
      fragment_.clear();
      return kMessage;
    }
  }
}

}  // namespace phi_client
