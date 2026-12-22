// Host server for the opt-in ESPHome native API interoperability check.
// Wraps the firmware's ha_native_api::Connection in a POSIX TCP listener.
#include "../../src/app/ha_native_api.h"
#include "../../src/app/ha_native_proto.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <string>
#include <vector>

extern "C" void noise_rand_bytes(void* bytes, size_t size) { randombytes_buf(bytes, size); }

namespace {
namespace api = ha_native_api;
namespace proto = ha_native_proto;

constexpr proto::TextSensorInfo epaper_refresh_result_sensor{
    0x45505253, "epaper_refresh_result", "E-paper refresh result",
    "mdi:monitor-dashboard", false, proto::entity_category_diagnostic, nullptr};

class SocketTransport : public api::Transport {
public:
    int fd = -1;
    bool write(const uint8_t* data, size_t size) override {
        while (size) {
            const ssize_t sent = ::send(fd, data, size, MSG_NOSIGNAL);
            if (sent <= 0) return false;
            data += sent;
            size -= static_cast<size_t>(sent);
        }
        return true;
    }
};

void print_pair(void*, const char* name, size_t name_size, const char* value, size_t value_size) {
    printf(" %.*s=%.*s", (int)name_size, name, (int)value_size, value);
}

class Harness : public api::Handler {
public:
    api::Connection* connection = nullptr;
    bool device_only = false;
    bool home_subscribed = false;
    bool run_voice = false;
    bool keyless = false;
    bool started = false;
    bool allow_start = true;
    uint32_t player_state = proto::media_player_state_idle;
    float player_volume = 0.5f;

    uint32_t voice_feature_flags() override {
        if (device_only) return 0;
        return proto::voice_feature_voice_assistant | proto::voice_feature_api_audio | proto::voice_feature_announce |
            (allow_start ? proto::voice_feature_start_conversation : 0);
    }

    bool list_entities(api::Connection& conn) override {
        if (device_only) {
            static const char* const screens[] = {"info", "pad_0", "pad_1"};
            return conn.send_encoded(proto::ListEntitiesSensorResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_sensor_info(out, cap, size, proto::wifi_signal_sensor);
                   }) &&
                   conn.send_encoded(proto::ListEntitiesSensorResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_sensor_info(out, cap, size, proto::internal_heap_sensor);
                   }) &&
                   conn.send_encoded(proto::ListEntitiesButtonResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_button_info(out, cap, size, proto::restart_button);
                   }) &&
                   conn.send_encoded(proto::ListEntitiesSwitchResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_switch_info(out, cap, size, proto::screen_on_switch);
                   }) &&
                   conn.send_encoded(proto::ListEntitiesSelectResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_select_info(out, cap, size, proto::active_screen_select, screens, 3);
                   }) &&
                   conn.send_encoded(proto::ListEntitiesTextSensorResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_text_sensor_info(out, cap, size, epaper_refresh_result_sensor);
                   }) &&
                   list_speaker(conn);
        }
        return list_speaker(conn);
    }

    bool send_states(api::Connection& conn) override {
        if (device_only) {
            return conn.send_encoded(proto::SensorStateResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_sensor_state(out, cap, size, proto::wifi_signal_sensor.key, -62, false);
                   }) &&
                   conn.send_encoded(proto::SensorStateResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_sensor_state(out, cap, size, proto::internal_heap_sensor.key, 0, true);
                   }) &&
                   send_screen_on(conn, true) && send_screen(conn, "pad_0") &&
                   conn.send_encoded(proto::TextSensorStateResponse, [](uint8_t* out, size_t cap, size_t& size) {
                       return proto::encode_text_sensor_state(out, cap, size,
                           epaper_refresh_result_sensor.key, "updated", false);
                   }) &&
                   send_speaker(conn);
        }
        return send_speaker(conn);
    }

    bool on_message(api::Connection& conn, uint16_t type, const uint8_t* payload, size_t size) override {
        if (type == proto::NoiseEncryptionSetKeyRequest) {
            char key_text[45]{};
            uint8_t key[api::psk_size]{};
            bool success = conn.encrypted() &&
                proto::decode_encryption_set_key_request(payload, size, key_text);
            if (success && keyless) {
                success = key_text[0] && proto::decode_key(key_text, key);
                uint8_t nonzero = 0;
                for (uint8_t byte : key) nonzero |= byte;
                success = success && nonzero;
            } else if (success) {
                success = !key_text[0];
            }
            sodium_memzero(key, sizeof(key));
            sodium_memzero(key_text, sizeof(key_text));

            uint8_t response[4]{};
            size_t response_size = 0;
            if (!proto::encode_encryption_set_key_response(
                    response, sizeof(response), response_size, success))
                return false;
            const bool sent = conn.send(proto::NoiseEncryptionSetKeyResponse, response, response_size);
            printf("KEY_REQUEST success=%d\n", success);
            fflush(stdout);
            return sent;
        }
        if (device_only && type != proto::MediaPlayerCommandRequest) return on_device_command(conn, type, payload, size);
        switch (type) {
        case proto::SubscribeVoiceAssistantRequest: {
            proto::VoiceSubscription sub;
            if (!proto::decode_voice_subscription(payload, size, sub)) return false;
            on_voice_subscription(sub.subscribe, sub.flags & proto::subscribe_flag_api_audio);
            break;
        }
        case proto::VoiceAssistantResponse: {
            proto::VoiceResponse response;
            if (!proto::decode_voice_response(payload, size, response)) return false;
            on_voice_response(response.error);
            break;
        }
        case proto::VoiceAssistantEventResponse: on_voice_event(payload, size); break;
        case proto::VoiceAssistantAnnounceRequest: on_announcement(payload, size); break;
        case proto::MediaPlayerCommandRequest: on_media_command(payload, size); break;
        case proto::VoiceAssistantConfigurationRequest:
            return conn.send(proto::VoiceAssistantConfigurationResponse, nullptr, 0);
        default: break;
        }
        return true;
    }

private:
    static bool list_speaker(api::Connection& conn) {
        return conn.send_encoded(proto::ListEntitiesMediaPlayerResponse, [](uint8_t* out, size_t cap, size_t& size) {
            return proto::encode_media_player_info(out, cap, size, proto::speaker_media_player);
        });
    }

    bool send_speaker(api::Connection& conn) {
        return conn.send_encoded(proto::MediaPlayerStateResponse, [&](uint8_t* out, size_t cap, size_t& size) {
            return proto::encode_media_player_state(out, cap, size, proto::speaker_media_player.key, player_state,
                                                    player_volume);
        });
    }

    // Sends the action a pad button would send, as firmware does once HA subscribes to actions.
    static bool send_action(api::Connection& conn) {
        static const proto::ActionField fields[] = {{"entity_id", "light.kitchen", false},
                                                    {"effect", "rainbow", false},
                                                    {"brightness_pct", "75", true},
                                                    {"flash", "False", true}};
        const bool sent = conn.actions_subscribed() &&
            conn.send_encoded(proto::HomeassistantActionRequest, [](uint8_t* out, size_t cap, size_t& size) {
                return proto::encode_action_request(out, cap, size, "light.turn_on", fields, 4);
            });
        printf("SEND_ACTION ok=%d\n", sent);
        return sent;
    }

    static bool send_screen_on(api::Connection& conn, bool on) {
        return conn.send_encoded(proto::SwitchStateResponse, [on](uint8_t* out, size_t cap, size_t& size) {
            return proto::encode_switch_state(out, cap, size, proto::screen_on_switch.key, on);
        });
    }

    static bool send_screen(api::Connection& conn, const char* screen) {
        return conn.send_encoded(proto::SelectStateResponse, [screen](uint8_t* out, size_t cap, size_t& size) {
            return proto::encode_select_state(out, cap, size, proto::active_screen_select.key, screen);
        });
    }

public:
    // Subscribes to one state and one attribute once HA accepts subscriptions, as [ha:] bindings do.
    bool subscribe_home_states(api::Connection& conn) {
        if (!device_only || home_subscribed || !conn.home_states_subscribed()) return true;
        home_subscribed = true;
        static const char* const refs[][2] = {{"sensor.outdoor", ""}, {"light.kitchen", "brightness"}};
        for (const auto& ref : refs) {
            if (!conn.send_encoded(proto::SubscribeHomeAssistantStateResponse, [&](uint8_t* out, size_t cap, size_t& size) {
                    return proto::encode_state_subscription(out, cap, size, ref[0], ref[1]);
                }))
                return false;
        }
        return true;
    }

private:
    // Echoes a forwarded HA state as an action so the client can check the decoded fields.
    static bool on_home_state(api::Connection& conn, const uint8_t* payload, size_t size) {
        proto::HomeAssistantState state;
        if (!proto::decode_home_assistant_state(payload, size, state)) return false;
        const std::string entity(state.entity, state.entity_size), value(state.state, state.state_size),
            attribute(state.attribute, state.attribute_size);
        const proto::ActionField fields[] = {{"entity_id", entity.c_str(), false},
                                             {"attribute", attribute.c_str(), false},
                                             {"state", value.c_str(), false}};
        return conn.send_encoded(proto::HomeassistantActionRequest, [&](uint8_t* out, size_t cap, size_t& n) {
            return proto::encode_action_request(out, cap, n, "test.ha_state", fields, 3);
        });
    }

    // Echoes accepted commands as device-reported state, as the firmware does after applying them.
    static bool on_device_command(api::Connection& conn, uint16_t type, const uint8_t* payload, size_t size) {
        if (type == proto::HomeAssistantStateResponse) return on_home_state(conn, payload, size);
        if (type != proto::ButtonCommandRequest && type != proto::SwitchCommandRequest &&
            type != proto::SelectCommandRequest)
            return true;
        proto::EntityCommand command;
        if (!proto::decode_entity_command(payload, size, command)) return false;
        printf("COMMAND type=%u key=%08x state=%d option=%s\n", type, command.key, command.state, command.option);
        fflush(stdout);
        if (type == proto::SwitchCommandRequest) return send_screen_on(conn, command.state);
        if (type == proto::SelectCommandRequest) return send_screen(conn, command.option);
        return send_action(conn);
    }

    void on_voice_subscription(bool subscribed, bool api_audio) {
        printf("VOICE_SUBSCRIBED subscribe=%d api_audio=%d\n", subscribed, api_audio);
        if (!subscribed || !run_voice || started) return;
        started = true;
        size_t size = 0;
        proto::encode_voice_start(connection->payload_buffer(), connection->payload_capacity(), size, "conv-1");
        printf("SEND_START ok=%d\n", connection->send(proto::VoiceAssistantRequest, connection->payload_buffer(), size));
    }

    void on_voice_response(bool error) {
        printf("VOICE_RESPONSE error=%d\n", error);
        if (error) return;
        std::vector<uint8_t> pcm(960);
        for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = static_cast<uint8_t>(i);
        size_t size = 0;
        for (int chunk = 0; chunk < 3; ++chunk) {
            proto::encode_voice_audio(connection->payload_buffer(), connection->payload_capacity(), size,
                                      pcm.data(), pcm.size(), false);
            connection->send(proto::VoiceAssistantAudio, connection->payload_buffer(), size);
        }
        proto::encode_voice_audio(connection->payload_buffer(), connection->payload_capacity(), size, nullptr, 0,
                                  true);
        printf("SEND_AUDIO_END ok=%d\n",
               connection->send(proto::VoiceAssistantAudio, connection->payload_buffer(), size));
    }

    void on_voice_event(const uint8_t* payload, size_t size) {
        uint32_t type = 0;
        printf("VOICE_EVENT");
        const bool ok = proto::decode_voice_event(payload, size, type, print_pair, nullptr);
        printf(" type=%u ok=%d\n", type, ok);
        if (type == proto::EventRunEnd) {
            size_t n = 0;
            proto::encode_announce_finished(connection->payload_buffer(), connection->payload_capacity(), n, true);
            printf("SEND_ANNOUNCE_FINISHED ok=%d\n",
                   connection->send(proto::VoiceAssistantAnnounceFinished, connection->payload_buffer(), n));
        }
    }

    void on_announcement(const uint8_t* payload, size_t size) {
        proto::Announcement request;
        const bool valid = proto::decode_announcement(payload, size, request);
        const bool success = valid && strcmp(request.media_id, "/fail.mp3") &&
            (!request.start_conversation || allow_start);
        printf("ANNOUNCEMENT valid=%d media=%s text=%s pre=%s start=%d success=%d\n",
               valid, request.media_id, request.text, request.preannounce_media_id,
               request.start_conversation, success);
        size_t n = 0;
        proto::encode_announce_finished(connection->payload_buffer(), connection->payload_capacity(), n, success);
        connection->send(proto::VoiceAssistantAnnounceFinished, connection->payload_buffer(), n);
        if (success && request.start_conversation) {
            proto::encode_voice_start(connection->payload_buffer(), connection->payload_capacity(), n, "");
            connection->send(proto::VoiceAssistantRequest, connection->payload_buffer(), n);
        }
    }

    void on_media_command(const uint8_t* payload, size_t size) {
        proto::MediaPlayerCommand command{};
        const bool valid = proto::decode_media_player_command(payload, size, command);
        if (valid) {
            if (command.has_media_url) player_state = proto::media_player_state_playing;
            if (command.has_command && command.command == proto::media_player_command_stop)
                player_state = proto::media_player_state_idle;
            if (command.has_volume) player_volume = command.volume;
        }
        printf("MEDIA_COMMAND valid=%d key=%u command=%d:%u volume=%d:%.2f url=%d announcement=%d:%d\n",
               valid, command.key, command.has_command, command.command, command.has_volume, command.volume,
               command.has_media_url, command.has_announcement, command.announcement);
        if (valid) send_states(*connection);
    }
};
} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s PORT BASE64_KEY [--voice|--no-start|--device|--keyless]\n", argv[0]);
        return 2;
    }
    if (sodium_init() < 0) return 1;
    uint8_t psk[api::psk_size];
    size_t key_size = 0;
    if (sodium_base642bin(psk, sizeof(psk), argv[2], strlen(argv[2]), nullptr, &key_size, nullptr,
                          sodium_base64_VARIANT_ORIGINAL) || key_size != sizeof(psk)) {
        fprintf(stderr, "key must be base64 for 32 bytes\n");
        return 2;
    }
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    const int one = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<uint16_t>(atoi(argv[1])));
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) || listen(listener, 1)) {
        perror("listen");
        return 1;
    }
    printf("LISTENING\n");
    fflush(stdout);
    static uint8_t rx[api::receive_buffer_size];
    static uint8_t tx[4096];
    // --keyless models a device that has no key yet and accepts provisioning.
    const bool keyless = argc > 3 && !strcmp(argv[3], "--keyless");
    const api::Identity identity{"macropad-test", "Macropad Test", "aabbccddeeff", "AA:BB:CC:DD:EE:FF",
                                 "1.54.0", "Dec 19 2026, 09:00:00", "esp32-p4-lcd4b-sd", "ESP32 Macropad",
                                 "ESP32 Macropad 1.54.0", 0, keyless};
    for (;;) {
        const int fd = accept(listener, nullptr, nullptr);
        if (fd < 0) break;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        SocketTransport transport;
        transport.fd = fd;
        Harness harness;
        harness.keyless = keyless;
        harness.device_only = argc > 3 && !strcmp(argv[3], "--device");
        harness.run_voice = argc > 3 && !strcmp(argv[3], "--voice");
        harness.allow_start = !(argc > 3 && !strcmp(argv[3], "--no-start"));
        api::Connection connection;
        harness.connection = &connection;
        connection.begin(psk, identity, harness, transport, rx, sizeof(rx), tx, sizeof(tx));
        uint8_t buffer[1500];
        for (;;) {
            const ssize_t got = recv(fd, buffer, sizeof(buffer), 0);
            if (got <= 0) {
                printf("CLOSED peer\n");
                break;
            }
            if (!connection.receive(buffer, static_cast<size_t>(got)) ||
                (connection.ready() && !harness.subscribe_home_states(connection))) {
                printf("CLOSED reason=%u\n", static_cast<unsigned>(connection.close_reason()));
                break;
            }
        }
        fflush(stdout);
        connection.end();
        close(fd);
    }
    return 0;
}
