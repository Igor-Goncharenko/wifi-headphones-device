#ifndef DEVICE_PROTOCOL_H
#define DEVICE_PROTOCOL_H

#include <stdint.h>

/*
 * htonl/htons/ntohl/ntohs live in <arpa/inet.h> on POSIX systems and in
 * <winsock2.h> on Windows.
 */
#if defined(_WIN32)
#  include <winsock2.h>
#else
#  include <arpa/inet.h>
#endif

/*
 * Wire format is big-endian (network byte order). The *_pack / *_unpack
 * helpers below convert between host and network byte order.
 *
 * PROTOCOL_PACKED guarantees a padding-free layout:
 *   - GCC/Clang understand __attribute__((packed));
 *   - MSVC needs a #pragma pack region instead.
 */
#if defined(_MSC_VER)
#  define PROTOCOL_PACKED
#  pragma pack(push, 1)
#elif defined(__GNUC__) || defined(__clang__)
#  define PROTOCOL_PACKED __attribute__((packed))
#else
#  error "device-protocol.h: no known way to pack structures"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define PROTOCOL_MAGIC 0xDEADBEEFU
#define PROTOCOL_VERSION 0x0000U /* 0.0 (in development) */

/**
 * @brief Universal header for all protocol packets (except RTP)
 *
 * This header MUST be the first field of every protocol structure.
 * It ensures extensibility and provides basic validation.
 */
typedef struct {
    uint32_t magic;                 /**< Must be PROTOCOL_MAGIC (0xDEADBEEF) */
    uint16_t version;               /**< Protocol version */
    uint16_t length;                /**< Total packet length in bytes (including this header) */
} PROTOCOL_PACKED protocol_header_t;

/* ============================================================================
 * DISCOVERY
 * ============================================================================ */

/**
 * @brief Discovery request - broadcast by daemon to find devices
 *
 * Sent as UDP broadcast. All fields after the header are reserved for future use.
 */
typedef struct {
    protocol_header_t header;       /**< length = sizeof(discovery_request_t) */
    uint8_t reserved[16];           /**< Reserved for future extensions (zero-filled) */
} PROTOCOL_PACKED discovery_request_t;

typedef enum {
    DISCOVERY_RESPONSE_IS_IPV6 = (1 << 0),
} discovery_response_flags_t;

/**
 * @brief Discovery response - sent by device to advertise its capabilities
 */
typedef struct {
    protocol_header_t header;       /**< length = sizeof(discovery_response_t) */

    /* Device identification */
    char name[64];                  /**< Human-readable device name (null-terminated) */
    uint8_t mac[6];                 /**< Device MAC address */
    uint8_t ip[16];                 /**< IPv4 or IPv6 address (binary format) */
    uint8_t flags;                  /**< see `discovery_response_flags_t` */
    uint16_t handshake_port;        /**< TCP port for handshake phase */

    uint8_t reserved[31];           /**< Reserved for future extensions (zero-filled) */
} PROTOCOL_PACKED discovery_response_t;

/* ============================================================================
 * HANDSHAKE
 * ============================================================================ */

/**
 * @brief Handshake request - client negotiates session parameters
 * From Host to Device
 */
typedef struct {
    protocol_header_t header;       /**< length = sizeof(handshake_phase1_t) */
    uint8_t reserved[16];           /**< Reserved for future extensions (zero-filled) */
} PROTOCOL_PACKED handshake_phase1_t;

/**
 * @brief Handshake response - device assigns ports and confirms session
 * From Device to Host
 * Response for host connection request.
 */
typedef struct {
    protocol_header_t header;       /**< length = sizeof(handshake_phase2_t) */

    /* Assigned ports */
    struct {
        uint16_t rtp_port;          /**< UDP port for RTP audio stream */
        uint16_t commands_port;     /**< TCP port for command exchange */
        uint8_t reserved[4];        /**< Padding */
    } network;

    /* Negotiated audio parameters */
    struct {
        uint16_t sample_rate;       /**< Audio sample rate in Hz (e.g. 44100, 48000) */
        uint8_t channels;           /**< Audio channel count (1, 2, 4) */
        uint8_t bit_width;          /**< Audio bit depth (16, 24, 32) */
        uint8_t reserved[4];        /**< Padding */
    } audio;

    uint8_t reserved[16];           /**< Reserved for future extensions (zero-filled) */
} PROTOCOL_PACKED handshake_phase2_t;

typedef enum {
    HANDSHAKE_PHASE3_READY = (1 << 0),
    HANDSHAKE_PHASE3_UNSUPPORTED_AUDIO = (1 << 1),
} handshake_phase3_flags_t;

/**
 * @brief Handshake response accepted.
 * From Host to Device.
 * Host got device parameters and ready or not for connection
 */
typedef struct {
    protocol_header_t header;       /**< length = sizeof(handshake_phase3_t) */
    uint8_t flags;                  /**< see `handshake_phase3_flags_t` */
    uint8_t reserved[15];           /**< Reserved for future extensions (zero-filled) */
} PROTOCOL_PACKED handshake_phase3_t;

/* ============================================================================
 * COMMANDS
 *
 * The command exchange is bidirectional and runs over one persistent,
 * full-duplex TCP connection (handshake_phase2_t::network.commands_port).
 * Both the host (daemon) and the device MAY send REQUEST and EVENT packets.
 * Every REQUEST and EVENT MUST be answered by a RESPONSE from the receiver.
 * ============================================================================ */

/**
 * @brief Command packet types
 */
typedef enum {
    COMMAND_PACKET_REQUEST  = 0x00, /**< Command request; expects RESPONSE with result */
    COMMAND_PACKET_RESPONSE = 0x01, /**< Response to a REQUEST or EVENT */
    COMMAND_PACKET_EVENT    = 0x02, /**< Notification; expects RESPONSE with CMD_ACCEPTED */
} command_packet_type_t;

/**
 * @brief Command and event IDs
 *
 * Valid direction is given in the comments:
 *   Host->Device: sent by the daemon to the edge device
 *   Device->Host: sent by the edge device to the daemon
 */
typedef enum {
    /* System commands */
    CMD_NOP = 0x00,                 /**< No operation (test connectivity) */
    CMD_PING = 0x01,                /**< Ping request (expects CMD_OK) */
    CMD_DISCONNECT = 0x02,          /**< Gracefully terminate session */
    CMD_GET_STATUS = 0x03,          /**< Host->Device: request full device status */
    CMD_RESTART = 0x04,             /**< Host->Device: restart device */

    /* Device audio control (Host->Device) */
    CMD_VOLUME_SET = 0x20,          /**< Host->Device: set device volume (0-100) */
    CMD_VOLUME_GET = 0x21,          /**< Host->Device: get device volume */

    /* Host audio control (Device->Host) */
    CMD_HOST_VOLUME_SET = 0x22,     /**< Device->Host: set host volume (0-100) */
    CMD_HOST_VOLUME_GET = 0x23,     /**< Device->Host: get host volume */

    /* Device info (Host->Device) */
    CMD_BATTERY_GET = 0x40,         /**< Host->Device: get battery level (0-100) */
    CMD_FIRMWARE_VERSION = 0x41,    /**< Host->Device: get firmware api version (uint16_t) */

    /* Media transport (Device->Host), typically triggered by device buttons */
    CMD_PLAY = 0x60,                /**< Device->Host: start/resume playback */
    CMD_PAUSE = 0x61,               /**< Device->Host: pause playback */
    CMD_PLAY_PAUSE = 0x62,          /**< Device->Host: toggle play/pause */
    CMD_NEXT_TRACK = 0x63,          /**< Device->Host: skip to next track */
    CMD_PREVIOUS_TRACK = 0x64,      /**< Device->Host: skip to previous track */
    CMD_STOP = 0x65,                /**< Device->Host: stop playback */

    /* Events (packet type COMMAND_PACKET_EVENT), answered with CMD_ACCEPTED */
    EVT_HOST_VOLUME_CHANGED = 0x80, /**< Host->Device: payload volume_level (0-100) */
    EVT_PLAYBACK_STATE_CHANGED = 0x81, /**< Host->Device: payload playback_state */
    EVT_BATTERY_CHANGED = 0x82,     /**< Device->Host: payload battery_level (0-100) */
    EVT_CHARGING_CHANGED = 0x83,    /**< Device->Host: payload charging (0/1) */
    EVT_DEVICE_VOLUME_CHANGED = 0x84, /**< Device->Host: payload volume_level (0-100) */
} command_id_t;

/**
 * @brief Playback states for EVT_PLAYBACK_STATE_CHANGED
 */
typedef enum {
    PLAYBACK_STATE_STOPPED = 0,
    PLAYBACK_STATE_PLAYING = 1,
    PLAYBACK_STATE_PAUSED  = 2,
} playback_state_t;

/**
 * @brief Response codes (command_packet_t::status for RESPONSE packets)
 */
typedef enum {
    CMD_OK = 0x00,                  /**< Command executed successfully */
    CMD_ERROR_UNKNOWN = 0x01,       /**< Unknown or unsupported command */
    CMD_INVALID = 0x02,             /**< Invalid parameters */
    CMD_ACCEPTED = 0x03,            /**< EVENT accepted for processing (no result payload) */
} command_response_type_t;

/**
 * @brief Generic command/response/event packet
 *
 * One packet type is used in both directions:
 *   - REQUEST:  command is a REQUEST ID; status = 0; receiver answers RESPONSE.
 *   - RESPONSE: echoes command, sequence and timestamp of the REQUEST/EVENT;
 *               status is command_response_type_t; payload is the result
 *               (empty/zero-filled for responses to EVENT).
 *   - EVENT:    command is an EVT_* ID; status = 0; receiver validates it and
 *               answers RESPONSE with status = CMD_ACCEPTED (no payload), or
 *               an error status (CMD_ERROR_UNKNOWN / CMD_INVALID).
 *
 * Each side maintains its own independent monotonic 16-bit sequence counter
 * for outgoing REQUEST/EVENT packets. A sequence number MUST NOT be reused
 * while the corresponding RESPONSE is still pending.
 */
typedef struct {
    protocol_header_t header;       /**< length = sizeof(command_packet_t) */
    uint32_t timestamp;             /**< Sender timestamp (ms since epoch) */
    uint16_t sequence;              /**< Per-sender monotonic sequence number */
    uint8_t  type;                  /**< command_packet_type_t */
    uint8_t  command;               /**< command_id_t */
    uint8_t  status;                /**< command_response_type_t, 0 unless RESPONSE */
    uint8_t  flags;                 /**< Reserved (MUST be 0) */

    union {
        uint8_t  volume_level;      /**< CMD_*_VOLUME_SET/GET, EVT_*_VOLUME_CHANGED: 0-100 */
        uint8_t  battery_level;     /**< CMD_BATTERY_GET, EVT_BATTERY_CHANGED: 0-100 */
        uint8_t  playback_state;    /**< EVT_PLAYBACK_STATE_CHANGED: playback_state_t */
        uint8_t  charging;          /**< EVT_CHARGING_CHANGED: 0 = not charging, 1 = charging */
        uint16_t version;           /**< CMD_FIRMWARE_VERSION: see payload version helpers */

        uint8_t  raw[64];           /**< Generic payload for future commands */
    } payload;

    uint8_t reserved[14];           /**< Reserved for future extensions (zero-filled) */
} PROTOCOL_PACKED command_packet_t;

/* ============================================================================
 * RTP HEADER
 * ============================================================================ */

/**
 * @brief RTP header for audio streaming
 *
 * Complies with RFC 3550. Payload follows immediately after the header.
 *
 * Bitfields are replaced with plain bytes to guarantee a well-defined
 * memory layout across compilers and architectures. Use the inline
 * accessors below (or the bit masks) to read/write the individual fields.
 *
 * Byte layout (12 bytes total):
 *   byte  0: V(2) | P(1) | X(1) | CC(4)   -> ver_p_x_cc
 *   byte  1: M(1) | PT(7)                 -> m_pt
 *   bytes 2-3:  sequence   (uint16_t, network byte order)
 *   bytes 4-7:  timestamp  (uint32_t, network byte order)
 *   bytes 8-11: ssrc       (uint32_t, network byte order)
 */
typedef struct {
    uint8_t  ver_p_x_cc;   /**< (ver << 6) | (p << 5) | (x << 4) | cc */
    uint8_t  m_pt;         /**< (m << 7) | pt */
    uint16_t sequence;     /**< Incrementing sequence number */
    uint32_t timestamp;    /**< RTP timestamp */
    uint32_t ssrc;         /**< Synchronization source ID (unique per stream) */
} PROTOCOL_PACKED rtp_header_t;

#if defined(_MSC_VER)
#  pragma pack(pop)
#endif

/* Bit masks for rtp_header_t.ver_p_x_cc */
#define RTP_CC_MASK   0x0F  /**< CSRC count      (bits 0-3) */
#define RTP_X_MASK    0x10  /**< Extension flag  (bit 4)   */
#define RTP_P_MASK    0x20  /**< Padding flag    (bit 5)   */
#define RTP_VER_MASK  0xC0  /**< Version         (bits 6-7) */
#define RTP_VER_SHIFT 6

/* Bit masks for rtp_header_t.m_pt */
#define RTP_PT_MASK   0x7F  /**< Payload type    (bits 0-6) */
#define RTP_M_MASK    0x80  /**< Marker bit      (bit 7)    */

/* --- Accessors for ver_p_x_cc --- */

static inline uint8_t rtp_get_version(const rtp_header_t *h) {
    return (h->ver_p_x_cc & RTP_VER_MASK) >> RTP_VER_SHIFT;
}
static inline void rtp_set_version(rtp_header_t *h, uint8_t ver) {
    h->ver_p_x_cc = (h->ver_p_x_cc & ~RTP_VER_MASK) |
                    ((ver << RTP_VER_SHIFT) & RTP_VER_MASK);
}

static inline uint8_t rtp_get_padding(const rtp_header_t *h) {
    return (h->ver_p_x_cc & RTP_P_MASK) ? 1 : 0;
}
static inline void rtp_set_padding(rtp_header_t *h, uint8_t p) {
    h->ver_p_x_cc = (h->ver_p_x_cc & ~RTP_P_MASK) | (p ? RTP_P_MASK : 0);
}

static inline uint8_t rtp_get_extension(const rtp_header_t *h) {
    return (h->ver_p_x_cc & RTP_X_MASK) ? 1 : 0;
}
static inline void rtp_set_extension(rtp_header_t *h, uint8_t x) {
    h->ver_p_x_cc = (h->ver_p_x_cc & ~RTP_X_MASK) | (x ? RTP_X_MASK : 0);
}

static inline uint8_t rtp_get_cc(const rtp_header_t *h) {
    return h->ver_p_x_cc & RTP_CC_MASK;
}
static inline void rtp_set_cc(rtp_header_t *h, uint8_t cc) {
    h->ver_p_x_cc = (h->ver_p_x_cc & ~RTP_CC_MASK) | (cc & RTP_CC_MASK);
}

/* --- Accessors for m_pt --- */

static inline uint8_t rtp_get_marker(const rtp_header_t *h) {
    return (h->m_pt & RTP_M_MASK) ? 1 : 0;
}
static inline void rtp_set_marker(rtp_header_t *h, uint8_t m) {
    h->m_pt = (h->m_pt & ~RTP_M_MASK) | (m ? RTP_M_MASK : 0);
}

static inline uint8_t rtp_get_payload_type(const rtp_header_t *h) {
    return h->m_pt & RTP_PT_MASK;
}
static inline void rtp_set_payload_type(rtp_header_t *h, uint8_t pt) {
    h->m_pt = (h->m_pt & ~RTP_PT_MASK) | (pt & RTP_PT_MASK);
}

/* ============================================================================
 * Pack/Unpack macros
 *
 * Wire format is big-endian (network byte order).
 * Macros with `_pack` suffix convert fields from host byte order to network
 * byte order before sending.
 * Macros with `_unpack` suffix convert fields from network byte order back to
 * host byte order after receiving.
 *
 * NOTE: these macros modify the structure in place and are NOT idempotent.
 * Call `_pack` once before sending and `_unpack` once after receiving.
 * ============================================================================ */

#define protocol_header_t_pack(s) do {      \
    (s)->magic   = htonl((s)->magic);       \
    (s)->version = htons((s)->version);     \
    (s)->length  = htons((s)->length);      \
} while (0)

#define protocol_header_t_unpack(s) do {    \
    (s)->magic   = ntohl((s)->magic);       \
    (s)->version = ntohs((s)->version);     \
    (s)->length  = ntohs((s)->length);      \
} while (0)

/* ----------------------------------------------------------------------------
 * DISCOVERY
 * -------------------------------------------------------------------------- */

/* discovery_request_t: only the header has multi-byte fields. */
#define discovery_request_t_pack(s)   do { protocol_header_t_pack(&(s)->header); } while (0)
#define discovery_request_t_unpack(s) do { protocol_header_t_unpack(&(s)->header); } while (0)

/*
 * discovery_response_t:
 *   - name[] is null-terminated string (no conversion needed)
 *   - mac[] holds a binary mac address (no conversion)
 *   - ip[] holds a binary IPv4/IPv6 address in network byte order (no conversion)
 *   - flags is a single byte (no conversion)
 *   - handshake_port is uint16_t -> needs htons/ntohs
 */
#define discovery_response_t_pack(s) do {   \
    protocol_header_t_pack(&(s)->header);   \
    (s)->handshake_port = htons((s)->handshake_port); \
} while (0)

#define discovery_response_t_unpack(s) do { \
    protocol_header_t_unpack(&(s)->header); \
    (s)->handshake_port = ntohs((s)->handshake_port); \
} while (0)

/* ----------------------------------------------------------------------------
 * HANDSHAKE
 * -------------------------------------------------------------------------- */

/* handshake_phase1_t: only the header has multi-byte fields. */
#define handshake_phase1_t_pack(s)   do { protocol_header_t_pack(&(s)->header); } while (0)
#define handshake_phase1_t_unpack(s) do { protocol_header_t_unpack(&(s)->header); } while (0)

/*
 * handshake_phase2_t:
 *   - network.rtp_port and network.commands_port are uint16_t
 *   - audio.sample_rate is uint16_t
 *   - audio.channels and audio.bit_width are single bytes
 */
#define handshake_phase2_t_pack(s) do {     \
    protocol_header_t_pack(&(s)->header);   \
    (s)->network.rtp_port      = htons((s)->network.rtp_port);      \
    (s)->network.commands_port = htons((s)->network.commands_port); \
    (s)->audio.sample_rate     = htons((s)->audio.sample_rate);     \
} while (0)

#define handshake_phase2_t_unpack(s) do {   \
    protocol_header_t_unpack(&(s)->header); \
    (s)->network.rtp_port      = ntohs((s)->network.rtp_port);      \
    (s)->network.commands_port = ntohs((s)->network.commands_port); \
    (s)->audio.sample_rate     = ntohs((s)->audio.sample_rate);     \
} while (0)

/* handshake_phase3_t: only the header has multi-byte fields. */
#define handshake_phase3_t_pack(s)   do { protocol_header_t_pack(&(s)->header); } while (0)
#define handshake_phase3_t_unpack(s) do { protocol_header_t_unpack(&(s)->header); } while (0)

/* ----------------------------------------------------------------------------
 * COMMANDS
 * -------------------------------------------------------------------------- */

/*
 * command_packet_t:
 *   - timestamp is uint32_t -> htonl/ntohl
 *   - sequence is uint16_t  -> htons/ntohs
 *   - header: htonl/htons
 *   - type, command, status, flags are uint8_t (no conversion)
 *   - payload union: volume_level/battery_level/playback_state/charging are
 *     uint8_t and raw[] is opaque bytes (no conversion). `version` is
 *     uint16_t; convert it explicitly with command_packet_t_payload_version_*
 *     when command == CMD_FIRMWARE_VERSION.
 */
#define command_packet_t_pack(s) do {        \
    protocol_header_t_pack(&(s)->header);   \
    (s)->timestamp = htonl((s)->timestamp); \
    (s)->sequence  = htons((s)->sequence);  \
} while (0)

#define command_packet_t_unpack(s) do {      \
    protocol_header_t_unpack(&(s)->header); \
    (s)->timestamp = ntohl((s)->timestamp); \
    (s)->sequence  = ntohs((s)->sequence);  \
} while (0)

/* Payload helper for the only multi-byte payload field (CMD_FIRMWARE_VERSION). */
static inline void command_packet_t_payload_version_pack(command_packet_t *s) {
    s->payload.version = htons(s->payload.version);
}
static inline void command_packet_t_payload_version_unpack(command_packet_t *s) {
    s->payload.version = ntohs(s->payload.version);
}

/* ----------------------------------------------------------------------------
 * RTP
 *
 * rtp_header_t layout (12 bytes, RFC 3550):
 *   byte 0: V/P/X/CC   (bitfields, single byte, no conversion)
 *   byte 1: M/PT       (bitfields, single byte, no conversion)
 *   bytes 2-3:  sequence   uint16_t
 *   bytes 4-7:  timestamp  uint32_t
 *   bytes 8-11: ssrc       uint32_t
 *
 * Only the three multi-byte fields need endianness conversion.
 * Note: RTP headers are transmitted in network byte order (big-endian).
 * -------------------------------------------------------------------------- */

#define rtp_header_t_pack(s) do {           \
    (s)->sequence  = htons((s)->sequence);  \
    (s)->timestamp = htonl((s)->timestamp); \
    (s)->ssrc      = htonl((s)->ssrc);      \
} while (0)

#define rtp_header_t_unpack(s) do {         \
    (s)->sequence  = ntohs((s)->sequence);  \
    (s)->timestamp = ntohl((s)->timestamp); \
    (s)->ssrc      = ntohl((s)->ssrc);      \
} while (0)

/* ----------------------------------------------------------------------------
 * Static Asserts
 * Check sizes
 * -------------------------------------------------------------------------- */

#if defined(__cplusplus)
#  define PROTOCOL_STATIC_ASSERT(c, m) static_assert(c, m)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#  define PROTOCOL_STATIC_ASSERT(c, m) _Static_assert(c, m)
#else
#  define PROTOCOL_STATIC_ASSERT_CAT_(a, b) a##b
#  define PROTOCOL_STATIC_ASSERT_CAT(a, b) PROTOCOL_STATIC_ASSERT_CAT_(a, b)
#  define PROTOCOL_STATIC_ASSERT(c, m) \
    typedef char PROTOCOL_STATIC_ASSERT_CAT(protocol_static_assert_, __LINE__)[(c) ? 1 : -1]
#endif

PROTOCOL_STATIC_ASSERT(sizeof(protocol_header_t)      == 8,   "header size");
PROTOCOL_STATIC_ASSERT(sizeof(discovery_request_t)    == 24,  "discovery_request size");
PROTOCOL_STATIC_ASSERT(sizeof(discovery_response_t)   == 128, "discovery_response size");
PROTOCOL_STATIC_ASSERT(sizeof(handshake_phase1_t)     == 24,  "handshake_phase1_t size");
PROTOCOL_STATIC_ASSERT(sizeof(handshake_phase2_t)     == 40,  "handshake_phase2_t size");
PROTOCOL_STATIC_ASSERT(sizeof(handshake_phase3_t)     == 24,  "handshake_phase3_t size");
PROTOCOL_STATIC_ASSERT(sizeof(command_packet_t)       == 96,  "command_packet size");
PROTOCOL_STATIC_ASSERT(sizeof(rtp_header_t)           == 12,  "rtp_header size");

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_PROTOCOL_H */
