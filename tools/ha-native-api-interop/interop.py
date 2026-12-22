"""Opt-in interoperability check against a standard aioesphomeapi client.

Run through run.sh, which builds server.cpp and pins aioesphomeapi to the
version required by Home Assistant 2026.12.2.
"""

import asyncio
import base64
import os
import subprocess
import sys

from aioesphomeapi import (
    APIClient,
    ButtonInfo,
    InvalidEncryptionKeyAPIError,
    MediaPlayerCommand,
    MediaPlayerEntityFeature,
    MediaPlayerFormatPurpose,
    MediaPlayerInfo,
    MediaPlayerState,
    RequiresEncryptionAPIError,
    SelectInfo,
    SelectState,
    SensorInfo,
    SensorState,
    SwitchInfo,
    SwitchState,
    TextSensorInfo,
    TextSensorState,
    ZERO_NOISE_PSK,
    VoiceAssistantEventType,
    VoiceAssistantFeature,
)

SERVER = sys.argv[1]
PORT = 16053
KEY = base64.b64encode(bytes(range(32))).decode()
WRONG_KEY = base64.b64encode(bytes(32)).decode()


def start_server(*extra):
    key = ZERO_NOISE_PSK if "--keyless" in extra else KEY
    process = subprocess.Popen(
        [SERVER, str(PORT), key, *extra], stdout=subprocess.PIPE, text=True
    )
    assert process.stdout.readline().strip() == "LISTENING"
    return process


def stop_server(process):
    process.terminate()
    output, _ = process.communicate(timeout=5)
    return output


async def connect(key):
    client = APIClient("127.0.0.1", PORT, None, noise_psk=key, client_info="interop")
    await asyncio.wait_for(client.connect(login=False), 10)
    return client


async def check_identity():
    client = await connect(KEY)
    info = await client.device_info()
    assert info.name == "macropad-test", info
    assert info.mac_address == "AA:BB:CC:DD:EE:FF", info
    assert info.api_encryption_supported, info
    flags = info.voice_assistant_feature_flags_compat(client.api_version)
    assert flags == (VoiceAssistantFeature.VOICE_ASSISTANT | VoiceAssistantFeature.API_AUDIO |
                     VoiceAssistantFeature.ANNOUNCE | VoiceAssistantFeature.START_CONVERSATION), flags
    config = await client.get_voice_assistant_configuration(5)
    assert not config.available_wake_words and not config.active_wake_words, config
    assert (client.api_version.major, client.api_version.minor) == (1, 14)
    entities, services = await client.list_entities_services()
    assert not services
    players = [entity for entity in entities if isinstance(entity, MediaPlayerInfo)]
    assert len(players) == 1, entities
    player = players[0]
    assert (player.object_id, player.name) == ("speaker", "Speaker"), player
    expected_features = (
        MediaPlayerEntityFeature.VOLUME_SET
        | MediaPlayerEntityFeature.PLAY_MEDIA
        | MediaPlayerEntityFeature.STOP
        | MediaPlayerEntityFeature.BROWSE_MEDIA
        | MediaPlayerEntityFeature.MEDIA_ANNOUNCE
    )
    assert player.feature_flags_compat(client.api_version) == expected_features
    assert not player.disabled_by_default
    formats = player.supported_formats
    assert len(formats) == 2 and all(fmt.format == "mp3" for fmt in formats), formats
    assert [fmt.purpose for fmt in formats] == [
        MediaPlayerFormatPurpose.DEFAULT, MediaPlayerFormatPurpose.ANNOUNCEMENT
    ], formats
    states = []
    client.subscribe_states(states.append)
    for _ in range(50):
        if states:
            break
        await asyncio.sleep(0.05)
    assert states and states[0].key == player.key, states
    client.media_player_command(player.key, media_url="http://ha:8123/proxy.mp3", announcement=True)
    client.media_player_command(player.key, volume=0.25)
    client.media_player_command(player.key, command=MediaPlayerCommand.STOP)
    for _ in range(50):
        if len(states) >= 4:
            break
        await asyncio.sleep(0.05)
    assert [state.state for state in states[:4]] == [
        MediaPlayerState.IDLE, MediaPlayerState.PLAYING,
        MediaPlayerState.PLAYING, MediaPlayerState.IDLE,
    ], states
    assert [state.volume for state in states[:4]] == [0.5, 0.5, 0.25, 0.25], states
    assert all(not state.muted for state in states[:4]), states
    await client.disconnect()
    print("identity, entities, and media player state: ok")


async def check_device_entities():
    previous_keys = None
    for attempt in range(2):
        client = await connect(KEY)
        try:
            info = await client.device_info()
            assert info.mac_address == "AA:BB:CC:DD:EE:FF", info
            assert not info.voice_assistant_feature_flags_compat(client.api_version), info
            entities, services = await client.list_entities_services()
            assert not services, services
            by_id = {entity.object_id: entity for entity in entities}
            assert set(by_id) == {"wifi_signal", "internal_heap_free", "restart", "screen_on", "active_screen",
                                  "speaker", "epaper_refresh_result"}, entities
            assert isinstance(by_id["speaker"], MediaPlayerInfo), by_id["speaker"]
            wifi, heap = by_id["wifi_signal"], by_id["internal_heap_free"]
            assert isinstance(wifi, SensorInfo) and wifi.unit_of_measurement == "dBm", wifi
            assert wifi.device_class == "signal_strength" and wifi.entity_category.name == "DIAGNOSTIC", wifi
            assert not wifi.disabled_by_default, wifi
            assert isinstance(heap, SensorInfo) and heap.unit_of_measurement == "B", heap
            assert heap.device_class == "data_size" and heap.disabled_by_default, heap
            restart = by_id["restart"]
            assert isinstance(restart, ButtonInfo) and restart.device_class == "restart", restart
            assert restart.entity_category.name == "DIAGNOSTIC", restart
            screen_on = by_id["screen_on"]
            assert isinstance(screen_on, SwitchInfo) and screen_on.entity_category.name == "NONE", screen_on
            screen = by_id["active_screen"]
            assert isinstance(screen, SelectInfo) and screen.options == ["info", "pad_0", "pad_1"], screen
            refresh = by_id["epaper_refresh_result"]
            assert isinstance(refresh, TextSensorInfo) and refresh.name == "E-paper refresh result", refresh
            keys = {entity.object_id: entity.key for entity in entities}
            assert previous_keys is None or keys == previous_keys, (keys, previous_keys)
            previous_keys = keys

            states = {}
            changed = asyncio.Event()

            def on_state(state):
                states[state.key] = state
                changed.set()

            async def wait_for(predicate):
                while not predicate():
                    changed.clear()
                    await asyncio.wait_for(changed.wait(), 5)

            calls = []

            def on_action(call):
                calls.append(call)
                changed.set()

            subscriptions = set()

            def on_state_sub(entity_id, attribute):
                subscriptions.add((entity_id, attribute))
                changed.set()

            # Home Assistant subscribes to states and device actions together.
            client.subscribe_home_assistant_states_and_services(on_state, on_action, on_state_sub)
            await wait_for(lambda: len(states) == 6)  # Buttons have no state.
            assert states[by_id["speaker"].key].state == MediaPlayerState.IDLE, states
            assert isinstance(states[wifi.key], SensorState) and states[wifi.key].state == -62, states
            assert states[heap.key].missing_state, states
            assert isinstance(states[screen_on.key], SwitchState) and states[screen_on.key].state, states
            assert isinstance(states[screen.key], SelectState) and states[screen.key].state == "pad_0", states
            assert isinstance(states[refresh.key], TextSensorState) and states[refresh.key].state == "updated", states
            await wait_for(lambda: len(subscriptions) == 2)
            assert subscriptions == {("sensor.outdoor", ""), ("light.kitchen", "brightness")}, subscriptions
            client.send_home_assistant_state("light.kitchen", "brightness", "128")
            await wait_for(lambda: calls)
            call = calls.pop()
            assert call.service == "test.ha_state", call
            assert call.data == {"entity_id": "light.kitchen", "attribute": "brightness", "state": "128"}, call
            if attempt:
                continue
            client.switch_command(screen_on.key, False)
            await wait_for(lambda: not states[screen_on.key].state)
            client.select_command(screen.key, "pad_1")
            await wait_for(lambda: states[screen.key].state == "pad_1")
            client.button_command(restart.key)
            await wait_for(lambda: calls)
            call = calls[0]
            assert call.service == "light.turn_on" and not call.is_event, call
            assert call.data == {"entity_id": "light.kitchen", "effect": "rainbow"}, call
            assert call.data_template == {"brightness_pct": "75", "flash": "False"}, call
        finally:
            await client.disconnect()
    print("device identity, entity discovery, states, commands, actions, HA states, and reconnect: ok")

async def check_announcements():
    client = await connect(KEY)
    started = asyncio.Event()

    async def handle_start(conversation_id, flags, audio_settings, wake_word_phrase):
        assert not conversation_id
        started.set()
        return 0

    async def handle_stop(abort):
        pass

    async def handle_audio(data, data2=None):
        pass

    client.subscribe_voice_assistant(
        handle_start=handle_start, handle_stop=handle_stop, handle_audio=handle_audio
    )
    result = await client.send_voice_assistant_announcement_await_response(
        "/speech.mp3", 5, "Hello", preannounce_media_id="/chime.mp3"
    )
    assert result.success, result
    result = await client.send_voice_assistant_announcement_await_response("/fail.mp3", 5)
    assert not result.success, result
    result = await client.send_voice_assistant_announcement_await_response(
        "/prompt.mp3", 5, "Listen", start_conversation=True
    )
    assert result.success, result
    await asyncio.wait_for(started.wait(), 5)
    await client.disconnect()
    print("announcements, failure, and start-conversation request: ok")


async def check_start_disabled():
    client = await connect(KEY)
    info = await client.device_info()
    flags = info.voice_assistant_feature_flags_compat(client.api_version)
    assert flags & VoiceAssistantFeature.ANNOUNCE
    assert not flags & VoiceAssistantFeature.START_CONVERSATION
    plain = await client.send_voice_assistant_announcement_await_response("/speech.mp3", 5)
    assert plain.success
    denied = await client.send_voice_assistant_announcement_await_response(
        "/prompt.mp3", 5, "Listen", start_conversation=True
    )
    assert not denied.success
    await client.disconnect()
    print("disabled start-conversation and plain announcement: ok")


async def check_voice():
    client = await connect(KEY)
    started = asyncio.Event()
    stopped = asyncio.Event()
    audio = []

    async def handle_start(conversation_id, flags, audio_settings, wake_word_phrase):
        assert conversation_id == "conv-1", conversation_id
        assert flags == 0, flags
        assert audio_settings.volume_multiplier == 1.0, audio_settings
        started.set()
        return 0

    async def handle_stop(abort):
        assert not abort
        stopped.set()

    async def handle_audio(data, data2=None):
        audio.append(data)

    client.subscribe_voice_assistant(
        handle_start=handle_start, handle_stop=handle_stop, handle_audio=handle_audio
    )
    await asyncio.wait_for(started.wait(), 5)
    await asyncio.wait_for(stopped.wait(), 5)
    assert len(audio) == 3 and all(len(chunk) == 960 for chunk in audio), [len(a) for a in audio]
    client.send_voice_assistant_event(
        VoiceAssistantEventType.VOICE_ASSISTANT_STT_END, {"text": "turn on the light"}
    )
    client.send_voice_assistant_event(
        VoiceAssistantEventType.VOICE_ASSISTANT_TTS_END, {"url": "http://ha.local:8123/api/tts_proxy/x.mp3"}
    )
    client.send_voice_assistant_event(VoiceAssistantEventType.VOICE_ASSISTANT_RUN_END, {})
    await asyncio.sleep(0.5)
    await client.disconnect()
    print("voice request, audio, end, and events: ok")


async def check_wrong_key(key=WRONG_KEY, label="wrong key"):
    try:
        await connect(key)
    except InvalidEncryptionKeyAPIError:
        print(f"{label} rejected: ok")
        return
    raise AssertionError(f"{label} was accepted")


async def check_plaintext():
    try:
        await connect(None)
    except RequiresEncryptionAPIError:
        print("plaintext rejected as encryption required: ok")
        return
    raise AssertionError("plaintext client was accepted")


async def check_keyless():
    # Home Assistant adds a keyless device in plaintext, then provisions over the all-zeros key.
    for key in (None, ZERO_NOISE_PSK):
        client = await connect(key)
        info = await client.device_info()
        assert info.api_encryption_supported and info.api_encryption_provisionable, info
        entities, _ = await client.list_entities_services()
        assert entities, entities
        await client.disconnect()
    print("keyless plaintext and zero-key connections: ok")


async def check_set_key():
    client = await connect(None)
    try:
        info = await client.device_info()
        assert info.api_encryption_provisionable, info
    finally:
        await client.disconnect()

    client = await connect(ZERO_NOISE_PSK)
    try:
        assert await client.noise_encryption_set_key(KEY.encode("ascii"))
    finally:
        await client.disconnect()
    print("set encryption key over zero-key connection: ok")


async def check_clear_key():
    client = await connect(KEY)
    try:
        assert await client.noise_encryption_set_key(b"")
    finally:
        await client.disconnect()
    print("clear encryption key over keyed connection: ok")


async def main():
    server = start_server()
    try:
        await check_identity()
        await check_announcements()
        await check_wrong_key()
        await check_plaintext()
    finally:
        output = stop_server(server)
    assert "reason=5" in output, output  # Close::WrongKey
    assert "reason=1" in output, output  # Close::Plaintext
    assert "media=/speech.mp3 text=Hello pre=/chime.mp3 start=0 success=1" in output, output
    assert "media=/prompt.mp3 text=Listen pre= start=1 success=1" in output, output
    assert "command=0:0 volume=0:0.00 url=1 announcement=1:1" in output, output
    assert "command=0:0 volume=1:0.25 url=0 announcement=0:0" in output, output
    assert "command=1:2 volume=0:0.00 url=0 announcement=0:0" in output, output

    server = start_server("--no-start")
    try:
        await check_start_disabled()
    finally:
        output = stop_server(server)
    assert "media=/speech.mp3 text= pre= start=0 success=1" in output, output
    assert "media=/prompt.mp3 text=Listen pre= start=1 success=0" in output, output

    server = start_server("--voice")
    try:
        await check_voice()
    finally:
        output = stop_server(server)
    for expected in (
        "VOICE_SUBSCRIBED subscribe=1 api_audio=1",
        "VOICE_RESPONSE error=0",
        "SEND_AUDIO_END ok=1",
        "VOICE_EVENT text=turn on the light type=4 ok=1",
        "VOICE_EVENT url=http://ha.local:8123/api/tts_proxy/x.mp3 type=8 ok=1",
        "SEND_ANNOUNCE_FINISHED ok=1",
    ):
        assert expected in output, (expected, output)

    server = start_server("--device")
    try:
        await check_device_entities()
    finally:
        output = stop_server(server)
    for expected in (
        "COMMAND type=33 key=5343524e state=0 option=",
        "COMMAND type=54 key=50414745 state=0 option=pad_1",
        "COMMAND type=62 key=52535452 state=0 option=",
        "SEND_ACTION ok=1",
    ):
        assert expected in output, (expected, output)

    server = start_server("--keyless")
    try:
        await check_keyless()
        await check_set_key()
    finally:
        output = stop_server(server)
    assert "reason=1" not in output, output
    assert "KEY_REQUEST success=1" in output, output

    server = start_server()
    try:
        client = await connect(KEY)
        info = await client.device_info()
        assert not info.api_encryption_provisionable, info
        await client.disconnect()
        await check_clear_key()
    finally:
        output = stop_server(server)
    assert "KEY_REQUEST success=1" in output, output

    server = start_server("--keyless")
    try:
        await check_wrong_key(KEY, "cleared key")
        await check_keyless()
    finally:
        output = stop_server(server)
    assert "reason=5" in output, output
    assert "reason=1" not in output, output
    print("server transcript: ok")


if __name__ == "__main__":
    os.environ.setdefault("PYTHONUNBUFFERED", "1")
    asyncio.run(main())
