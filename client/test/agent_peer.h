// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// A peer of the agent channel over AF_UNIX for the channel's tests: HTTP
// requests, WebSocket frames, a timeout on every read.

#ifndef CLIENT_TEST_AGENT_PEER_H_
#define CLIENT_TEST_AGENT_PEER_H_

#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <thread>

#include "gtest/gtest.h"

namespace phi_client::agent_test {

using Clock = std::chrono::steady_clock;

// Polls `condition` every few milliseconds for at most `ms`.
template <typename Condition>
bool WaitFor(Condition condition, int ms = 3000) {
  const Clock::time_point deadline =
      Clock::now() + std::chrono::milliseconds(ms);
  while (!condition()) {
    if (Clock::now() > deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return true;
}

struct Frame {
  int opcode = -1;
  std::string payload;
};

struct Response {
  std::string head;  // Through the blank line.
  std::string body;
  std::string status() const { return head.substr(0, head.find("\r\n")); }
};

// One peer over AF_UNIX, with a timeout on every read.
class Peer {
 public:
  explicit Peer(const std::string& path) {
    fd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    path.copy(address.sun_path, path.size());
    connected_ = connect(fd_, reinterpret_cast<sockaddr*>(&address),
                         sizeof(address)) == 0;
  }
  ~Peer() { Close(); }
  Peer(const Peer&) = delete;
  Peer& operator=(const Peer&) = delete;

  bool connected() const { return connected_; }
  void Close() {
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
  }
  void Send(const std::string& bytes) {
    ASSERT_EQ(static_cast<ssize_t>(bytes.size()),
              send(fd_, bytes.data(), bytes.size(), MSG_NOSIGNAL));
  }
  // For bytes sent to a connection the channel is closing on purpose: the
  // send races with that close and may fail (EPIPE).
  void TrySend(const std::string& bytes) {
    (void)!send(fd_, bytes.data(), bytes.size(), MSG_NOSIGNAL);
  }
  // Reads one chunk into the buffer; false on EOF, error or timeout.
  bool ReadMore(int timeout_ms = 3000) {
    pollfd p = {fd_, POLLIN, 0};
    if (poll(&p, 1, timeout_ms) <= 0) {
      timed_out_ = true;
      return false;
    }
    char chunk[65536];
    const ssize_t n = recv(fd_, chunk, sizeof(chunk), 0);
    if (n <= 0) {
      eof_ = true;
      return false;
    }
    buffer_.append(chunk, static_cast<size_t>(n));
    return true;
  }
  // A response head and, unless it is a 101, its body; an empty head when
  // nothing whole arrived.
  Response ReadResponse() {
    size_t end = 0;
    while ((end = buffer_.find("\r\n\r\n")) == std::string::npos) {
      if (!ReadMore()) {
        return {};
      }
    }
    Response response;
    response.head = buffer_.substr(0, end + 4);
    buffer_.erase(0, end + 4);
    const size_t length_at = response.head.find("Content-Length: ");
    if (length_at != std::string::npos) {
      const size_t length =
          std::strtoul(response.head.c_str() + length_at + 16, nullptr, 10);
      while (buffer_.size() < length) {
        if (!ReadMore()) {
          return {};
        }
      }
      response.body = buffer_.substr(0, length);
      buffer_.erase(0, length);
    }
    return response;
  }
  // True when the server closed without sending another byte.
  bool ClosedSilently(int timeout_ms = 3000) {
    while (ReadMore(timeout_ms)) {
    }
    return eof_ && buffer_.empty();
  }
  bool SeesEof(int timeout_ms = 3000) {
    while (ReadMore(timeout_ms)) {
    }
    return eof_;
  }
  // One masked client frame.
  static std::string MaskedFrame(int opcode, const std::string& payload) {
    std::string frame;
    frame.push_back(static_cast<char>(0x80 | opcode));
    const size_t len = payload.size();
    if (len < 126) {
      frame.push_back(static_cast<char>(0x80 | len));
    } else {
      frame.push_back(static_cast<char>(0x80 | 126));
      frame.push_back(static_cast<char>(len >> 8));
      frame.push_back(static_cast<char>(len & 0xff));
    }
    const char mask[4] = {1, 2, 3, 4};
    frame.append(mask, 4);
    for (size_t i = 0; i < len; ++i) {
      frame.push_back(static_cast<char>(payload[i] ^ mask[i % 4]));
    }
    return frame;
  }
  void SendFrame(int opcode, const std::string& payload) {
    Send(MaskedFrame(opcode, payload));
  }
  // One unmasked server frame; opcode -1 when none arrived.
  Frame ReadFrame(int timeout_ms = 3000) {
    for (;;) {
      if (buffer_.size() >= 2) {
        const int opcode = static_cast<uint8_t>(buffer_[0]) & 0x0f;
        uint64_t len = static_cast<uint8_t>(buffer_[1]) & 0x7f;
        size_t offset = 2;
        if (len == 126 && buffer_.size() >= 4) {
          len = (static_cast<uint64_t>(static_cast<uint8_t>(buffer_[2])) << 8) |
                static_cast<uint8_t>(buffer_[3]);
          offset = 4;
        } else if (len == 127 && buffer_.size() >= 10) {
          len = 0;
          for (size_t i = 2; i < 10; ++i) {
            len = (len << 8) | static_cast<uint8_t>(buffer_[i]);
          }
          offset = 10;
        } else if (len >= 126) {
          offset = SIZE_MAX;
        }
        if (offset != SIZE_MAX && buffer_.size() >= offset + len) {
          Frame frame{opcode, buffer_.substr(offset, len)};
          buffer_.erase(0, offset + len);
          return frame;
        }
      }
      if (!ReadMore(timeout_ms)) {
        return {};
      }
    }
  }
  int fd() const { return fd_; }

 private:
  int fd_ = -1;
  bool connected_ = false;
  bool eof_ = false;
  bool timed_out_ = false;
  std::string buffer_;
};

inline std::string Get(const std::string& path, const std::string& headers) {
  return "GET " + path + " HTTP/1.1\r\nHost: phi\r\n" + headers + "\r\n";
}

inline std::string Upgrade(const std::string& path,
                           const std::string& headers) {
  return Get(path, headers +
                       "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                       "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                       "Sec-WebSocket-Version: 13\r\n");
}

}  // namespace phi_client::agent_test

#endif  // CLIENT_TEST_AGENT_PEER_H_
