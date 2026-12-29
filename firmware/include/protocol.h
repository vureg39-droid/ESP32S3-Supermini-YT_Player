#pragma once
#include <stdint.h>

#define PROTO_MAGIC 0x5954  // 'YT' (little-endian: 0x54, 0x59)

enum PacketType : uint8_t {
    // Server -> ESP32
    PKT_VIDEO_FRAME   = 0x01,
    PKT_AUDIO_PCM     = 0x02,
    PKT_STREAM_START  = 0x03,
    PKT_STREAM_END    = 0x04,
    PKT_SEARCH_RESULT = 0x05,
    PKT_HISTORY_DATA  = 0x06,
    PKT_SETTINGS      = 0x07,
    PKT_CONTROL       = 0x08,
    PKT_PING          = 0x09,
    PKT_SUGGEST_DATA  = 0x0A,
    PKT_RECOMMEND_DATA = 0x0B,
    PKT_WEATHER_DATA  = 0x0C,
    PKT_FAVORITES_DATA = 0x0D,
    PKT_RADIO_DATA    = 0x0E,
    PKT_THUMB_DATA    = 0x0F,
    PKT_PC_STATS_DATA = 0x10,
    PKT_PC_APPS_DATA  = 0x11,
    PKT_PC_ACTION_RESP = 0x12,
    PKT_PC_QUICK_DATA = 0x13,
    PKT_TTS_PCM       = 0x14,
    PKT_TIKTOK_DATA   = 0x15,
    PKT_AIRPLAY_META  = 0x16,   // Internal: N16R8 AirPlay track title/artist/vol update

    // ESP32 -> Server
    PKT_HELLO         = 0x80,
    PKT_SEARCH_REQ    = 0x81,
    PKT_PLAY_REQ      = 0x82,
    PKT_HISTORY_REQ   = 0x83,
    PKT_STOP_REQ      = 0x84,
    PKT_TELEMETRY     = 0x85,
    PKT_PONG          = 0x86,
    PKT_VOLUME_SET    = 0x87,
    PKT_SEEK_REQ      = 0x88,
    PKT_SUGGEST_REQ   = 0x89,
    PKT_RECOMMEND_REQ = 0x8A,
    PKT_WEATHER_REQ   = 0x8B,
    PKT_FAVORITES_REQ = 0x8C,
    PKT_FAV_TOGGLE    = 0x8D,
    PKT_RADIO_REQ     = 0x8E,
    PKT_SETTING_UPDATE = 0x8F,
    PKT_PC_STATS_REQ  = 0x90,
    PKT_PC_APPS_REQ   = 0x91,
    PKT_PC_APP_EXEC   = 0x92,
    PKT_PC_QUICK_CMD  = 0x93,
    PKT_PC_QUICK_REQ  = 0x94,
    PKT_TTS_REQ       = 0x95,
    PKT_TIKTOK_REQ    = 0x96
};

#pragma pack(push, 1)
struct PacketHeader {
    uint16_t magic;    // PROTO_MAGIC
    uint8_t  type;     // PacketType
    uint8_t  flags;    // Reserved / flags
    uint32_t pts_ms;   // Presentation timestamp (ms)
    uint32_t length;   // Payload byte length
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 12, "PacketHeader must be 12 bytes");

#define UDP_VIDEO_MAGIC 0x5644  // 'VD'

#pragma pack(push, 1)
struct UdpVideoHeader {
    uint16_t magic;      // UDP_VIDEO_MAGIC
    uint16_t frame_id;   // Rolling frame ID
    uint32_t pts_ms;     // Presentation timestamp (ms)
    uint16_t total_len;  // Full JPEG length (<= VIDEO_MAX_FRAME_SZ)
    uint16_t offset;     // Byte offset of this chunk
};
#pragma pack(pop)

static_assert(sizeof(UdpVideoHeader) == 12, "UdpVideoHeader must be 12 bytes");
