// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

#include "client/agent_ws.h"

#include <cstddef>
#include <cstdint>
#include <string>

#include "gtest/gtest.h"

namespace phi_client {
namespace {

// A client frame, as a peer sends it: masked unless `masked` is false.
std::string ClientFrame(int opcode,
                        const std::string& payload,
                        bool fin = true,
                        bool masked = true) {
  std::string frame;
  frame.push_back(static_cast<char>((fin ? 0x80 : 0) | opcode));
  const uint8_t mask_bit = masked ? 0x80 : 0;
  const size_t len = payload.size();
  if (len < 126) {
    frame.push_back(static_cast<char>(mask_bit | len));
  } else if (len < 65536) {
    frame.push_back(static_cast<char>(mask_bit | 126));
    frame.push_back(static_cast<char>(len >> 8));
    frame.push_back(static_cast<char>(len & 0xff));
  } else {
    frame.push_back(static_cast<char>(mask_bit | 127));
    for (int shift = 56; shift >= 0; shift -= 8) {
      frame.push_back(static_cast<char>((len >> shift) & 0xff));
    }
  }
  const char mask[4] = {0x12, 0x34, 0x56, 0x78};
  if (masked) {
    frame.append(mask, 4);
  }
  for (size_t i = 0; i < len; ++i) {
    frame.push_back(masked ? static_cast<char>(payload[i] ^ mask[i % 4])
                           : payload[i]);
  }
  return frame;
}

TEST(AgentWsTest, AServerFrameIsUnmaskedWithItsLength) {
  EXPECT_EQ(std::string("\x81\x02hi", 4), WsFrame(kWsText, "hi"));
  const std::string medium = WsFrame(kWsText, std::string(200, 'x'));
  EXPECT_EQ(std::string("\x81\x7e\x00\xc8", 4), medium.substr(0, 4));
  EXPECT_EQ(204u, medium.size());
  const std::string large = WsFrame(kWsBinary, std::string(70000, 'x'));
  EXPECT_EQ(std::string("\x82\x7f\x00\x00\x00\x00\x00\x01\x11\x70", 10),
            large.substr(0, 10));
  EXPECT_EQ(std::string("\x88\x02\x03\xe9", 4), WsCloseFrame(1001));
}

TEST(AgentWsTest, AMaskedTextFrameIsAMessage) {
  WsDecoder decoder(1 << 20);
  std::string buffer = ClientFrame(kWsText, "{\"id\":1}") + "rest";
  int opcode = 0;
  std::string payload;
  ASSERT_EQ(WsDecoder::kMessage, decoder.Next(&buffer, &opcode, &payload));
  EXPECT_EQ(kWsText, opcode);
  EXPECT_EQ("{\"id\":1}", payload);
  EXPECT_EQ("rest", buffer);
}

TEST(AgentWsTest, PartsOfAFrameNeedMore) {
  WsDecoder decoder(1 << 20);
  const std::string frame = ClientFrame(kWsText, std::string(300, 'a'));
  std::string buffer = frame.substr(0, 3);
  int opcode = 0;
  std::string payload;
  EXPECT_EQ(WsDecoder::kNeedMore, decoder.Next(&buffer, &opcode, &payload));
  buffer = frame.substr(0, frame.size() - 1);
  EXPECT_EQ(WsDecoder::kNeedMore, decoder.Next(&buffer, &opcode, &payload));
  buffer = frame;
  EXPECT_EQ(WsDecoder::kMessage, decoder.Next(&buffer, &opcode, &payload));
  EXPECT_EQ(std::string(300, 'a'), payload);
}

TEST(AgentWsTest, AnUnmaskedClientFrameIsAProtocolError) {
  WsDecoder decoder(1 << 20);
  std::string buffer = ClientFrame(kWsText, "x", true, /*masked=*/false);
  int opcode = 0;
  std::string payload;
  EXPECT_EQ(WsDecoder::kProtocolError,
            decoder.Next(&buffer, &opcode, &payload));
}

TEST(AgentWsTest, FragmentsAreJoinedAndControlFramesComeBetween) {
  WsDecoder decoder(1 << 20);
  std::string buffer = ClientFrame(kWsText, "ab", /*fin=*/false) +
                       ClientFrame(kWsPing, "p") +
                       ClientFrame(kWsContinuation, "cd");
  int opcode = 0;
  std::string payload;
  ASSERT_EQ(WsDecoder::kMessage, decoder.Next(&buffer, &opcode, &payload));
  EXPECT_EQ(kWsPing, opcode);
  EXPECT_EQ("p", payload);
  ASSERT_EQ(WsDecoder::kMessage, decoder.Next(&buffer, &opcode, &payload));
  EXPECT_EQ(kWsText, opcode);
  EXPECT_EQ("abcd", payload);
  EXPECT_TRUE(buffer.empty());
}

TEST(AgentWsTest, CloseAndPongAreDelivered) {
  WsDecoder decoder(1 << 20);
  std::string buffer = ClientFrame(kWsClose, std::string("\x03\xe8", 2)) +
                       ClientFrame(kWsPong, "");
  int opcode = 0;
  std::string payload;
  ASSERT_EQ(WsDecoder::kMessage, decoder.Next(&buffer, &opcode, &payload));
  EXPECT_EQ(kWsClose, opcode);
  EXPECT_EQ(std::string("\x03\xe8", 2), payload);
  ASSERT_EQ(WsDecoder::kMessage, decoder.Next(&buffer, &opcode, &payload));
  EXPECT_EQ(kWsPong, opcode);
}

TEST(AgentWsTest, BrokenSequencesAreProtocolErrors) {
  int opcode = 0;
  std::string payload;
  {
    WsDecoder decoder(1 << 20);
    std::string buffer = ClientFrame(kWsContinuation, "x");
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
  {
    WsDecoder decoder(1 << 20);
    std::string buffer =
        ClientFrame(kWsText, "a", /*fin=*/false) + ClientFrame(kWsText, "b");
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
  {
    WsDecoder decoder(1 << 20);
    std::string buffer = ClientFrame(kWsPing, "a", /*fin=*/false);
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
  {
    WsDecoder decoder(1 << 20);
    std::string buffer = ClientFrame(kWsPing, std::string(126, 'a'));
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
  {
    WsDecoder decoder(1 << 20);
    std::string buffer = ClientFrame(3, "a");  // Reserved opcode.
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
  {
    WsDecoder decoder(1 << 20);
    std::string buffer = ClientFrame(kWsText, "a");
    buffer[0] = static_cast<char>(buffer[0] | 0x40);  // RSV1, no extension.
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
}

TEST(AgentWsTest, AFrameOrMessageOverTheCapIsAProtocolError) {
  int opcode = 0;
  std::string payload;
  {
    WsDecoder decoder(100);
    // Only the header has arrived: the length alone is enough to refuse.
    std::string buffer =
        ClientFrame(kWsText, std::string(101, 'a')).substr(0, 8);
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
  {
    WsDecoder decoder(100);
    std::string buffer = ClientFrame(kWsText, std::string(60, 'a'), false) +
                         ClientFrame(kWsContinuation, std::string(60, 'a'));
    EXPECT_EQ(WsDecoder::kProtocolError,
              decoder.Next(&buffer, &opcode, &payload));
  }
  {
    WsDecoder decoder(100);
    std::string buffer = ClientFrame(kWsText, std::string(100, 'a'));
    EXPECT_EQ(WsDecoder::kMessage, decoder.Next(&buffer, &opcode, &payload));
  }
}

}  // namespace
}  // namespace phi_client
