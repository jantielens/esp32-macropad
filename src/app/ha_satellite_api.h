#pragma once

#include "board_config.h"

#if HAS_HA_ASSIST_SATELLITE
#include <stddef.h>
#include <stdint.h>

struct NoiseHandshakeState_s;
struct NoiseCipherState_s;

// One encrypted ESPHome native API connection (Noise_NNpsk0_25519_ChaChaPoly_SHA256).
// Portable: the caller supplies buffers, the byte transport, and serialization.
// receive() and send() must not run concurrently.
namespace ha_satellite_api {

constexpr size_t psk_size = 32;
constexpr size_t frame_header_size = 3;
constexpr size_t mac_size = 16;
constexpr size_t max_frame_size = 32 * 1024;
constexpr size_t receive_buffer_size = frame_header_size + max_frame_size;
constexpr size_t max_hello_size = 64;
constexpr uint32_t media_player_key = 0x4d505331; // Stable entity key ("MPS1").

struct Identity {
    const char* name;          // Stable hostname-style name, at most 31 bytes.
    const char* friendly_name; // User-facing device name.
    const char* mac_compact;   // Lowercase hex without separators, for the Noise hello.
    const char* mac_pretty;    // AA:BB:CC:DD:EE:FF, for device info.
    const char* version;
    const char* compilation_time;
    const char* model;
    const char* manufacturer;
    const char* server_info;
};

class Transport {
public:
    virtual ~Transport() = default;
    // Writes every byte or returns false.
    virtual bool write(const uint8_t* data, size_t size) = 0;
};

class Handler {
public:
    virtual ~Handler() = default;
    virtual void on_voice_subscription(bool subscribed, bool api_audio) = 0;
    virtual void on_voice_response(bool error) = 0;
    virtual void on_voice_event(const uint8_t* payload, size_t size) = 0;
    virtual void on_announcement(const uint8_t* payload, size_t size) = 0;
    virtual void on_media_command(const uint8_t* payload, size_t size) = 0;
    virtual bool allow_start_conversation() const = 0;
    virtual uint32_t media_player_state() = 0;
    virtual float media_player_volume() = 0;
};

enum class Close : uint8_t {
    None, Plaintext, BadFrame, TooLarge, Handshake, WrongKey, Decrypt, Protocol, Disconnect, Write, Memory
};

class Connection {
public:
    ~Connection() { end(); }
    // rx needs receive_buffer_size bytes; tx needs frame_header_size + 4 + max payload + mac_size.
    bool begin(const uint8_t* psk, const Identity& identity, Handler& handler, Transport& transport,
               uint8_t* rx, size_t rx_capacity, uint8_t* tx, size_t tx_capacity);
    void end();
    // Returns false when the connection must close; see close_reason().
    bool receive(const uint8_t* data, size_t size);
    // Sends one encrypted message once the client has completed hello.
    bool send(uint16_t type, const uint8_t* payload, size_t size);
    bool send_media_player_state();
    bool ready() const { return state_ == State::Ready && hello_; }
    Close close_reason() const { return close_; }
    // Space available for one send() payload.
    size_t payload_capacity() const;
    uint8_t* payload_buffer();

private:
    enum class State : uint8_t { Idle, Hello, Handshake, Ready, Closed };
    bool fail(Close reason);
    bool frame(const uint8_t* payload, size_t size);
    bool write_frame(uint8_t marker, const uint8_t* payload, size_t size);
    bool on_hello(const uint8_t* payload, size_t size);
    bool on_handshake(const uint8_t* payload, size_t size);
    bool on_message(uint8_t* payload, size_t size);
    bool dispatch(uint16_t type, const uint8_t* payload, size_t size);
    bool reply(uint16_t type, bool (*encode)(Connection&, uint8_t*, size_t, size_t&));

    State state_ = State::Idle;
    Close close_ = Close::None;
    bool hello_ = false;
    uint8_t psk_[psk_size]{};
    const Identity* identity_ = nullptr;
    Handler* handler_ = nullptr;
    Transport* transport_ = nullptr;
    uint8_t* rx_ = nullptr;
    size_t rx_capacity_ = 0;
    size_t rx_size_ = 0;
    uint8_t* tx_ = nullptr;
    size_t tx_capacity_ = 0;
    NoiseHandshakeState_s* handshake_ = nullptr;
    NoiseCipherState_s* send_cipher_ = nullptr;
    NoiseCipherState_s* receive_cipher_ = nullptr;
};

} // namespace ha_satellite_api
#endif
