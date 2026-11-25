#pragma once
#include <Arduino.h>
static constexpr uint32_t MAGIC = 0x574d5231;
enum : uint8_t { BEACON = 1, READING = 2, ACK = 3 };
struct __attribute__((packed)) Packet { uint32_t magic; uint8_t version, type; uint32_t seq; float z; uint8_t valid; };
struct Received { uint8_t mac[6]; Packet packet; };
static const uint8_t BASE_MAC[6] = {0x30,0xae,0xa4,0x8b,0x98,0x58};
static const uint8_t SENSOR_MAC[6] = {0xd8,0xa0,0x1d,0x59,0xbd,0xcc};
static const uint8_t BROADCAST[6] = {0xff,0xff,0xff,0xff,0xff,0xff};
