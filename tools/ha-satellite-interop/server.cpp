// Host server for the opt-in ESPHome native API interoperability check.
// Wraps the firmware's ha_satellite_api::Connection in a POSIX TCP listener.
#include "../../src/app/ha_satellite_api.h"
#include "../../src/app/ha_satellite_proto.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

extern "C" void noise_rand_bytes(void* bytes, size_t size) { randombytes_buf(bytes, size); }

namespace {
namespace api = ha_satellite_api;
namespace proto = ha_satellite_proto;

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
    bool run_voice = false;
    bool started = false;
    bool allow_start = true;
    uint32_t player_state = proto::media_player_state_idle;
    float player_volume = 0.5f;

    void on_voice_subscription(bool subscribed, bool api_audio) override {
        printf("VOICE_SUBSCRIBED subscribe=%d api_audio=%d\n", subscribed, api_audio);
        if (!subscribed || !run_voice || started) return;
        started = true;
        size_t size = 0;
        proto::encode_voice_start(connection->payload_buffer(), connection->payload_capacity(), size, "conv-1");
        printf("SEND_START ok=%d\n", connection->send(proto::VoiceAssistantRequest, connection->payload_buffer(), size));
    }

    void on_voice_response(bool error) override {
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

    void on_voice_event(const uint8_t* payload, size_t size) override {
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

    void on_announcement(const uint8_t* payload, size_t size) override {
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

    void on_media_command(const uint8_t* payload, size_t size) override {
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
        if (valid) connection->send_media_player_state();
    }

    bool allow_start_conversation() const override { return allow_start; }

    uint32_t media_player_state() override { return player_state; }
    float media_player_volume() override { return player_volume; }
};
} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s PORT BASE64_KEY [--voice|--no-start]\n", argv[0]);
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
    const api::Identity identity{"macropad-test", "Macropad Test", "aabbccddeeff", "AA:BB:CC:DD:EE:FF",
                                 "1.54.0", "Dec 19 2026, 09:00:00", "esp32-p4-lcd4b-sd", "ESP32 Macropad",
                                 "ESP32 Macropad 1.54.0"};
    for (;;) {
        const int fd = accept(listener, nullptr, nullptr);
        if (fd < 0) break;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        SocketTransport transport;
        transport.fd = fd;
        Harness harness;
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
            if (!connection.receive(buffer, static_cast<size_t>(got))) {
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
