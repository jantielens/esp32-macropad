#pragma once

#include "board_config.h"

#if HAS_HOME_ASSISTANT
#include <stddef.h>
#include <stdint.h>

struct NoiseHandshakeState_s;
struct NoiseCipherState_s;

// One encrypted ESPHome native API connection (Noise_NNpsk0_25519_ChaChaPoly_SHA256).
// Portable: the caller supplies buffers, the byte transport, and serialization.
// receive() and send() must not run concurrently.
namespace ha_native_api {

constexpr size_t psk_size = 32;
constexpr size_t frame_header_size = 3;
constexpr size_t mac_size = 16;
constexpr size_t max_frame_size = HAS_PSRAM ? 32 * 1024 : 4 * 1024;
constexpr size_t receive_buffer_size = max_frame_size + 8;
constexpr size_t max_hello_size = 64;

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
    uint16_t webserver_port;   // 0 when the web portal is not continuously reachable.
    bool encryption_provisionable;
};

class Transport {
public:
    virtual ~Transport() = default;
    // Writes every byte or returns false.
    virtual bool write(const uint8_t* data, size_t size) = 0;
};

class Connection;

// Supplies entities and optional features. Return false to close the connection.
class Handler {
public:
    virtual ~Handler() = default;
    virtual uint32_t voice_feature_flags() = 0;
    // Sends one ListEntities*Response per entity; the connection sends the done message.
    virtual bool list_entities(Connection& connection) = 0;
    // Sends every entity's current state after Home Assistant subscribes.
    virtual bool send_states(Connection& connection) = 0;
    // Receives authenticated messages other than the core connection messages.
    virtual bool on_message(Connection& connection, uint16_t type, const uint8_t* payload, size_t size) = 0;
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
    // Encodes into payload_buffer() and sends; returns false if encoding or sending fails.
    template <typename Encode>
    bool send_encoded(uint16_t type, Encode encode) {
        size_t size = 0;
        return encode(payload_buffer(), payload_capacity(), size) && send(type, payload_buffer(), size);
    }
    bool ready() const { return (state_ == State::Ready || state_ == State::Plaintext) && hello_; }
    bool encrypted() const { return state_ != State::Plaintext; }
    bool states_subscribed() const { return states_subscribed_; }
    bool actions_subscribed() const { return actions_subscribed_; }
    // HA accepts entity state subscriptions from the device after this.
    bool home_states_subscribed() const { return home_states_subscribed_; }
    bool outgoing_connection_target() const { return outgoing_connection_target_; }
    Close close_reason() const { return close_; }
    // Space available for one send() payload.
    size_t payload_capacity() const;
    uint8_t* payload_buffer();

private:
    enum class State : uint8_t { Idle, Hello, Handshake, Ready, Plaintext, Closed };
    bool fail(Close reason);
    bool frame(const uint8_t* payload, size_t size);
    bool write_frame(uint8_t marker, const uint8_t* payload, size_t size);
    bool on_hello(const uint8_t* payload, size_t size);
    bool on_handshake(const uint8_t* payload, size_t size);
    bool on_message(uint8_t* payload, size_t size);
    bool write_plain_message(uint16_t type, const uint8_t* payload, size_t size);
    bool dispatch(uint16_t type, const uint8_t* payload, size_t size);
    bool reply(uint16_t type, bool (*encode)(Connection&, uint8_t*, size_t, size_t&));

    State state_ = State::Idle;
    Close close_ = Close::None;
    bool hello_ = false;
    bool states_subscribed_ = false;
    bool actions_subscribed_ = false;
    bool home_states_subscribed_ = false;
    bool outgoing_connection_target_ = false;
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

} // namespace ha_native_api
#endif
