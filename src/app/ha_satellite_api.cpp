#include "ha_satellite_api.h"

#if HAS_HA_ASSIST_SATELLITE
#include "ha_satellite_proto.h"
#include "MacropadNoise.h"
#include <string.h>

namespace ha_satellite_api {
namespace proto = ha_satellite_proto;

namespace {
constexpr size_t inner_header_size = 4;
constexpr size_t payload_offset = frame_header_size + inner_header_size;
constexpr char prologue_prefix[] = "NoiseAPIInit";
constexpr size_t prologue_prefix_size = sizeof(prologue_prefix) - 1;
constexpr uint8_t marker_ok = 0x00;
constexpr uint8_t marker_error = 0x01;
} // namespace

bool Connection::begin(const uint8_t* psk, const Identity& identity, Handler& handler, Transport& transport,
                       uint8_t* rx, size_t rx_capacity, uint8_t* tx, size_t tx_capacity) {
    end();
    if (!psk || !rx || rx_capacity < receive_buffer_size || !tx ||
        tx_capacity < payload_offset + mac_size + 64)
        return false;
    memcpy(psk_, psk, psk_size);
    identity_ = &identity;
    handler_ = &handler;
    transport_ = &transport;
    rx_ = rx;
    rx_capacity_ = rx_capacity;
    tx_ = tx;
    tx_capacity_ = tx_capacity;
    rx_size_ = 0;
    hello_ = false;
    close_ = Close::None;
    state_ = State::Hello;
    return true;
}

void Connection::end() {
    if (handshake_) noise_handshakestate_free(handshake_);
    if (send_cipher_) noise_cipherstate_free(send_cipher_);
    if (receive_cipher_) noise_cipherstate_free(receive_cipher_);
    handshake_ = nullptr;
    send_cipher_ = receive_cipher_ = nullptr;
    // Clear the key and any decrypted plaintext that may remain in the buffers.
    volatile uint8_t* key = psk_;
    for (size_t i = 0; i < psk_size; ++i) key[i] = 0;
    if (rx_) memset(rx_, 0, rx_capacity_);
    if (tx_) memset(tx_, 0, tx_capacity_);
    rx_size_ = 0;
    hello_ = false;
    if (state_ != State::Idle) state_ = State::Closed;
}

bool Connection::fail(Close reason) {
    if (close_ == Close::None) close_ = reason;
    state_ = State::Closed;
    return false;
}

size_t Connection::payload_capacity() const {
    return tx_capacity_ > payload_offset + mac_size ? tx_capacity_ - payload_offset - mac_size : 0;
}

uint8_t* Connection::payload_buffer() { return tx_ ? tx_ + payload_offset : nullptr; }

bool Connection::write_frame(uint8_t marker, const uint8_t* payload, size_t size) {
    if (size + 1 > max_frame_size || frame_header_size + 1 + size > tx_capacity_) return fail(Close::Protocol);
    const size_t length = size + 1;
    tx_[0] = 0x01;
    tx_[1] = static_cast<uint8_t>(length >> 8);
    tx_[2] = static_cast<uint8_t>(length);
    tx_[3] = marker;
    if (size) memmove(tx_ + 4, payload, size);
    return transport_->write(tx_, frame_header_size + length) || fail(Close::Write);
}

bool Connection::send(uint16_t type, const uint8_t* payload, size_t size) {
    if (state_ != State::Ready || !send_cipher_) return false;
    if (size > payload_capacity() || size > 0xffff) return fail(Close::TooLarge);
    uint8_t* body = tx_ + frame_header_size;
    if (size && payload != body + inner_header_size) memmove(body + inner_header_size, payload, size);
    body[0] = static_cast<uint8_t>(type >> 8);
    body[1] = static_cast<uint8_t>(type);
    body[2] = static_cast<uint8_t>(size >> 8);
    body[3] = static_cast<uint8_t>(size);
    NoiseBuffer buffer;
    noise_buffer_set_inout(buffer, body, inner_header_size + size, tx_capacity_ - frame_header_size);
    if (noise_cipherstate_encrypt(send_cipher_, &buffer) != NOISE_ERROR_NONE) return fail(Close::Protocol);
    tx_[0] = 0x01;
    tx_[1] = static_cast<uint8_t>(buffer.size >> 8);
    tx_[2] = static_cast<uint8_t>(buffer.size);
    return transport_->write(tx_, frame_header_size + buffer.size) || fail(Close::Write);
}

bool Connection::send_media_player_state() {
    size_t size = 0;
    return proto::encode_media_player_state(payload_buffer(), payload_capacity(), size, media_player_key,
                                            handler_->media_player_state(), handler_->media_player_volume()) &&
        send(proto::MediaPlayerStateResponse, payload_buffer(), size);
}

bool Connection::receive(const uint8_t* data, size_t size) {
    if (state_ == State::Idle || state_ == State::Closed) return false;
    while (size) {
        const size_t room = rx_capacity_ - rx_size_;
        const size_t take = size < room ? size : room;
        memcpy(rx_ + rx_size_, data, take);
        rx_size_ += take;
        data += take;
        size -= take;
        while (rx_size_ >= frame_header_size) {
            if (rx_[0] != 0x01) {
                if (state_ == State::Hello && rx_[0] == 0x00) {
                    // Plaintext client: answer with an encrypted-protocol marker so it asks for a key.
                    static const uint8_t requires_encryption[] = {0x01, 0x00, 0x00};
                    transport_->write(requires_encryption, sizeof(requires_encryption));
                    return fail(Close::Plaintext);
                }
                return fail(Close::BadFrame);
            }
            const size_t length = (static_cast<size_t>(rx_[1]) << 8) | rx_[2];
            if (length > max_frame_size || (state_ == State::Hello && length > max_hello_size))
                return fail(Close::TooLarge);
            if (rx_size_ < frame_header_size + length) break;
            if (!frame(rx_ + frame_header_size, length)) return false;
            if (state_ == State::Closed) return false;
            const size_t consumed = frame_header_size + length;
            memmove(rx_, rx_ + consumed, rx_size_ - consumed);
            rx_size_ -= consumed;
        }
        if (rx_size_ == rx_capacity_) return fail(Close::TooLarge);
    }
    return true;
}

bool Connection::frame(const uint8_t* payload, size_t size) {
    switch (state_) {
    case State::Hello: return on_hello(payload, size);
    case State::Handshake: return on_handshake(payload, size);
    case State::Ready: return on_message(const_cast<uint8_t*>(payload), size);
    default: return false;
    }
}

bool Connection::on_hello(const uint8_t* payload, size_t size) {
    // The client's first frame and its length bytes are bound into the prologue.
    uint8_t prologue[prologue_prefix_size + 2 + max_hello_size];
    memcpy(prologue, prologue_prefix, prologue_prefix_size);
    prologue[prologue_prefix_size] = static_cast<uint8_t>(size >> 8);
    prologue[prologue_prefix_size + 1] = static_cast<uint8_t>(size);
    if (size) memcpy(prologue + prologue_prefix_size + 2, payload, size);
    if (noise_handshakestate_new_by_name(&handshake_, "Noise_NNpsk0_25519_ChaChaPoly_SHA256",
                                         NOISE_ROLE_RESPONDER) != NOISE_ERROR_NONE)
        return fail(Close::Memory);
    if (noise_handshakestate_set_prologue(handshake_, prologue, prologue_prefix_size + 2 + size) ||
        noise_handshakestate_set_pre_shared_key(handshake_, psk_, psk_size) ||
        noise_handshakestate_start(handshake_))
        return fail(Close::Handshake);
    // Server hello: protocol 1, then NUL-terminated name and MAC.
    const size_t name_size = strlen(identity_->name);
    const size_t mac_size_text = strlen(identity_->mac_compact);
    const size_t length = 1 + name_size + 1 + mac_size_text + 1;
    if (frame_header_size + length > tx_capacity_) return fail(Close::Protocol);
    tx_[0] = 0x01;
    tx_[1] = static_cast<uint8_t>(length >> 8);
    tx_[2] = static_cast<uint8_t>(length);
    tx_[3] = 0x01;
    memcpy(tx_ + 4, identity_->name, name_size + 1);
    memcpy(tx_ + 4 + name_size + 1, identity_->mac_compact, mac_size_text + 1);
    if (!transport_->write(tx_, frame_header_size + length)) return fail(Close::Write);
    state_ = State::Handshake;
    return true;
}

bool Connection::on_handshake(const uint8_t* payload, size_t size) {
    if (!size || payload[0] != marker_ok) return fail(Close::Handshake);
    NoiseBuffer message;
    noise_buffer_set_input(message, const_cast<uint8_t*>(payload + 1), size - 1);
    const int read = noise_handshakestate_read_message(handshake_, &message, nullptr);
    if (read != NOISE_ERROR_NONE) {
        static const char mac_failure[] = "Handshake MAC failure";
        static const char handshake_error[] = "Handshake error";
        const bool wrong_key = read == NOISE_ERROR_MAC_FAILURE;
        const char* text = wrong_key ? mac_failure : handshake_error;
        write_frame(marker_error, reinterpret_cast<const uint8_t*>(text), strlen(text));
        return fail(wrong_key ? Close::WrongKey : Close::Handshake);
    }
    uint8_t* response = tx_ + frame_header_size + 1;
    NoiseBuffer out;
    noise_buffer_set_output(out, response, tx_capacity_ - frame_header_size - 1);
    if (noise_handshakestate_get_action(handshake_) != NOISE_ACTION_WRITE_MESSAGE ||
        noise_handshakestate_write_message(handshake_, &out, nullptr) != NOISE_ERROR_NONE ||
        noise_handshakestate_get_action(handshake_) != NOISE_ACTION_SPLIT ||
        noise_handshakestate_split(handshake_, &send_cipher_, &receive_cipher_) != NOISE_ERROR_NONE)
        return fail(Close::Handshake);
    noise_handshakestate_free(handshake_);
    handshake_ = nullptr;
    if (!write_frame(marker_ok, response, out.size)) return false;
    state_ = State::Ready;
    return true;
}

bool Connection::on_message(uint8_t* payload, size_t size) {
    if (size < inner_header_size + mac_size) return fail(Close::BadFrame);
    NoiseBuffer buffer;
    noise_buffer_set_inout(buffer, payload, size, size);
    if (noise_cipherstate_decrypt(receive_cipher_, &buffer) != NOISE_ERROR_NONE) return fail(Close::Decrypt);
    const uint16_t type = static_cast<uint16_t>((payload[0] << 8) | payload[1]);
    const size_t length = (static_cast<size_t>(payload[2]) << 8) | payload[3];
    if (length != buffer.size - inner_header_size) return fail(Close::BadFrame);
    return dispatch(type, payload + inner_header_size, length);
}

bool Connection::reply(uint16_t type, bool (*encode)(Connection&, uint8_t*, size_t, size_t&)) {
    size_t size = 0;
    if (!encode(*this, payload_buffer(), payload_capacity(), size)) return fail(Close::Protocol);
    return send(type, payload_buffer(), size);
}

bool Connection::dispatch(uint16_t type, const uint8_t* payload, size_t size) {
    if (type == proto::DisconnectRequest) {
        send(proto::DisconnectResponse, nullptr, 0);
        return fail(Close::Disconnect);
    }
    if (type == proto::DisconnectResponse) return fail(Close::Disconnect);
    if (type == proto::PingRequest) return send(proto::PingResponse, nullptr, 0);
    if (type == proto::PingResponse) return true;
    if (!hello_) {
        proto::Hello hello;
        if (type != proto::HelloRequest || !proto::decode_hello(payload, size, hello) ||
            hello.major != proto::api_version_major)
            return fail(Close::Protocol);
        hello_ = true;
        return reply(proto::HelloResponse, [](Connection& c, uint8_t* out, size_t capacity, size_t& n) {
            return proto::encode_hello_response(out, capacity, n, c.identity_->server_info, c.identity_->name);
        });
    }
    switch (type) {
    case proto::DeviceInfoRequest:
        return reply(proto::DeviceInfoResponse, [](Connection& c, uint8_t* out, size_t capacity, size_t& n) {
            const Identity& id = *c.identity_;
            const proto::DeviceInfo info{id.name, id.friendly_name, id.mac_pretty, id.version,
                                         id.compilation_time, id.model, id.manufacturer};
            return proto::encode_device_info(out, capacity, n, info, c.handler_->allow_start_conversation());
        });
    case proto::ListEntitiesRequest:
        return reply(proto::ListEntitiesMediaPlayerResponse,
                     [](Connection&, uint8_t* out, size_t capacity, size_t& n) {
                         return proto::encode_media_player_info(out, capacity, n, media_player_key,
                                                                "assist_speaker", "Assist speaker");
                     }) &&
            send(proto::ListEntitiesDoneResponse, nullptr, 0);
    case proto::SubscribeStatesRequest:
        return send_media_player_state();
    case proto::SubscribeVoiceAssistantRequest: {
        proto::VoiceSubscription subscription;
        if (!proto::decode_voice_subscription(payload, size, subscription)) return fail(Close::Protocol);
        handler_->on_voice_subscription(subscription.subscribe,
                                        (subscription.flags & proto::subscribe_flag_api_audio) != 0);
        return true;
    }
    case proto::VoiceAssistantResponse: {
        proto::VoiceResponse response;
        if (!proto::decode_voice_response(payload, size, response)) return fail(Close::Protocol);
        handler_->on_voice_response(response.error);
        return true;
    }
    case proto::VoiceAssistantEventResponse:
        handler_->on_voice_event(payload, size);
        return true;
    case proto::VoiceAssistantAnnounceRequest:
        handler_->on_announcement(payload, size);
        return true;
    case proto::MediaPlayerCommandRequest:
        handler_->on_media_command(payload, size);
        return true;
    case proto::VoiceAssistantConfigurationRequest: {
        proto::Reader reader(payload, size);
        proto::Field field;
        while (reader.next(field)) {}
        if (reader.error()) return fail(Close::Protocol);
        return send(proto::VoiceAssistantConfigurationResponse, nullptr, 0);
    }
    default:
        // Requests for unadvertised features (logs and HA states/actions) are ignored.
        return true;
    }
}

} // namespace ha_satellite_api
#endif
