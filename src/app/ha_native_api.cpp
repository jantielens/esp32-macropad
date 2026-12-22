#include "ha_native_api.h"

#if HAS_HOME_ASSISTANT
#include "ha_native_proto.h"
#include "MacropadNoise.h"
#include <string.h>

namespace ha_native_api {
namespace proto = ha_native_proto;

namespace {
constexpr size_t inner_header_size = 4;
constexpr size_t payload_offset = frame_header_size + inner_header_size;
constexpr char prologue_prefix[] = "NoiseAPIInit";
constexpr size_t prologue_prefix_size = sizeof(prologue_prefix) - 1;
constexpr uint8_t marker_ok = 0x00;
constexpr uint8_t marker_error = 0x01;

enum class VarintResult : uint8_t { Complete, Incomplete, Invalid };

VarintResult read_varint(const uint8_t* data, size_t size, size_t& offset, uint32_t& value) {
    uint32_t decoded = 0;
    for (unsigned i = 0; i < 5; ++i) {
        if (offset + i >= size) return VarintResult::Incomplete;
        const uint8_t byte = data[offset + i];
        if (i == 4 && (byte & 0xf0)) return VarintResult::Invalid;
        decoded |= static_cast<uint32_t>(byte & 0x7f) << (7 * i);
        if (!(byte & 0x80)) {
            offset += i + 1;
            value = decoded;
            return VarintResult::Complete;
        }
    }
    return VarintResult::Invalid;
}

size_t write_varint(uint32_t value, uint8_t* out) {
    size_t size = 0;
    do {
        uint8_t byte = static_cast<uint8_t>(value & 0x7f);
        value >>= 7;
        if (value) byte |= 0x80;
        out[size++] = byte;
    } while (value);
    return size;
}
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
    states_subscribed_ = false;
    actions_subscribed_ = false;
    home_states_subscribed_ = false;
    outgoing_connection_target_ = false;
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
    rx_ = nullptr;
    tx_ = nullptr;
    rx_capacity_ = 0;
    tx_capacity_ = 0;
    rx_size_ = 0;
    hello_ = false;
    states_subscribed_ = false;
    actions_subscribed_ = false;
    home_states_subscribed_ = false;
    outgoing_connection_target_ = false;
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
    if (state_ == State::Plaintext) return write_plain_message(type, payload, size);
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

bool Connection::write_plain_message(uint16_t type, const uint8_t* payload, size_t size) {
    if (size > max_frame_size) return fail(Close::TooLarge);
    uint8_t header[1 + 5 + 3];
    header[0] = 0x00;
    size_t header_size = 1;
    header_size += write_varint(static_cast<uint32_t>(size), header + header_size);
    header_size += write_varint(type, header + header_size);
    if (header_size + size > tx_capacity_) return fail(Close::TooLarge);
    // The payload may already sit in tx_, so move it before writing the header.
    if (size) memmove(tx_ + header_size, payload, size);
    memcpy(tx_, header, header_size);
    return transport_->write(tx_, header_size + size) || fail(Close::Write);
}

bool Connection::receive(const uint8_t* data, size_t size) {
    if (state_ == State::Idle || state_ == State::Closed) return false;
    while (size) {
        const size_t room = rx_capacity_ - rx_size_;
        if (!room) return fail(Close::TooLarge);
        const size_t take = size < room ? size : room;
        memcpy(rx_ + rx_size_, data, take);
        rx_size_ += take;
        data += take;
        size -= take;
        while (rx_size_) {
            if (state_ == State::Plaintext) {
                if (rx_[0] != 0x00) return fail(Close::BadFrame);
                size_t offset = 1;
                uint32_t length = 0;
                VarintResult parsed = read_varint(rx_, rx_size_, offset, length);
                if (parsed == VarintResult::Incomplete) break;
                if (parsed == VarintResult::Invalid) return fail(Close::BadFrame);
                if (length > max_frame_size || (!hello_ && length > max_hello_size))
                    return fail(Close::TooLarge);
                // The length covers only the payload, which follows the message type.
                uint32_t type = 0;
                parsed = read_varint(rx_, rx_size_, offset, type);
                if (parsed == VarintResult::Incomplete) break;
                if (parsed == VarintResult::Invalid || type > 0xffff) return fail(Close::BadFrame);
                if (rx_size_ - offset < length) break;
                const size_t message_end = offset + length;
                const size_t consumed = message_end;
                if (!dispatch(static_cast<uint16_t>(type), rx_ + offset, message_end - offset))
                    return false;
                const size_t remaining = rx_size_ - consumed;
                memmove(rx_, rx_ + consumed, remaining);
                rx_size_ = remaining;
                if (state_ == State::Closed) return false;
                continue;
            }
            if (rx_[0] != 0x01) {
                if (state_ == State::Hello && rx_[0] == 0x00) {
                    if (!identity_->encryption_provisionable) {
                        // Keep the existing reply for plaintext clients when a key is configured.
                        static const uint8_t requires_encryption[] = {0x01, 0x00, 0x00};
                        transport_->write(requires_encryption, sizeof(requires_encryption));
                        return fail(Close::Plaintext);
                    }
                    state_ = State::Plaintext;
                    continue;
                }
                if (rx_size_ < frame_header_size) break;
                return fail(Close::BadFrame);
            }
            if (rx_size_ < frame_header_size) break;
            const size_t length = (static_cast<size_t>(rx_[1]) << 8) | rx_[2];
            if (length > max_frame_size || (state_ == State::Hello && length > max_hello_size))
                return fail(Close::TooLarge);
            if (rx_size_ < frame_header_size + length) break;
            if (!frame(rx_ + frame_header_size, length)) return false;
            if (state_ == State::Closed) return false;
            const size_t consumed = frame_header_size + length;
            const size_t remaining = rx_size_ - consumed;
            memmove(rx_, rx_ + consumed, remaining);
            rx_size_ = remaining;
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
        outgoing_connection_target_ = hello.outgoing_connection_target;
        hello_ = true;
        return reply(proto::HelloResponse, [](Connection& c, uint8_t* out, size_t capacity, size_t& n) {
            return proto::encode_hello_response(out, capacity, n, c.identity_->server_info, c.identity_->name, true);
        });
    }
    switch (type) {
    case proto::DeviceInfoRequest:
        return reply(proto::DeviceInfoResponse, [](Connection& c, uint8_t* out, size_t capacity, size_t& n) {
            const Identity& id = *c.identity_;
            const proto::DeviceInfo info{id.name, id.friendly_name, id.mac_pretty, id.version,
                                         id.compilation_time, id.model, id.manufacturer,
                                         id.webserver_port, id.encryption_provisionable};
            return proto::encode_device_info(out, capacity, n, info, c.handler_->voice_feature_flags());
        });
    case proto::ListEntitiesRequest:
        return (handler_->list_entities(*this) || fail(Close::Protocol)) &&
            send(proto::ListEntitiesDoneResponse, nullptr, 0);
    case proto::SubscribeStatesRequest:
        states_subscribed_ = true;
        return handler_->send_states(*this) || fail(Close::Protocol);
    case proto::SubscribeHomeassistantServicesRequest:
        actions_subscribed_ = true;
        return true;
    case proto::SubscribeHomeAssistantStatesRequest:
        home_states_subscribed_ = true;
        return true;
    default: {
        const bool handled = handler_->on_message(*this, type, payload, size);
        if (type == proto::NoiseEncryptionSetKeyRequest) {
            volatile uint8_t* bytes = const_cast<uint8_t*>(payload);
            for (size_t i = 0; i < size; ++i) bytes[i] = 0;
        }
        return handled || fail(Close::Protocol);
    }
    }
}

} // namespace ha_native_api
#endif
