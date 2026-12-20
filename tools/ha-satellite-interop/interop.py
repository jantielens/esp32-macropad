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
    InvalidEncryptionKeyAPIError,
    MediaPlayerCommand,
    MediaPlayerEntityFeature,
    MediaPlayerFormatPurpose,
    MediaPlayerInfo,
    MediaPlayerState,
    RequiresEncryptionAPIError,
    VoiceAssistantEventType,
    VoiceAssistantFeature,
)

SERVER = sys.argv[1]
PORT = 16053
KEY = base64.b64encode(bytes(range(32))).decode()
WRONG_KEY = base64.b64encode(bytes(32)).decode()


def start_server(*extra):
    process = subprocess.Popen(
        [SERVER, str(PORT), KEY, *extra], stdout=subprocess.PIPE, text=True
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


async def check_wrong_key():
    try:
        await connect(WRONG_KEY)
    except InvalidEncryptionKeyAPIError:
        print("wrong key rejected: ok")
        return
    raise AssertionError("wrong key was accepted")


async def check_plaintext():
    try:
        await connect(None)
    except RequiresEncryptionAPIError:
        print("plaintext rejected as encryption required: ok")
        return
    raise AssertionError("plaintext client was accepted")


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
    print("server transcript: ok")


if __name__ == "__main__":
    os.environ.setdefault("PYTHONUNBUFFERED", "1")
    asyncio.run(main())
