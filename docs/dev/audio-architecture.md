---
title: Audio Architecture
description: Audio workers, output drivers, I2S framing, resampling, and diagnostics.
---

The audio subsystem produces beeps and MP3 playback through a board-selected
output driver. It keeps command handling, decode work, and hardware I/O in
separate layers so output hardware can vary without changing callers.

## Architecture And Data Flow

`audio.cpp` owns the asynchronous audio worker, command queue, volume state,
and output-starvation timing. `sound_player.cpp` owns MP3 decode, source-rate
conversion, and transfer of interleaved PCM frames to the selected output
driver. `AudioOutputDriver` provides the hardware boundary used by both paths.

```mermaid
flowchart TD
    Actions[Beep actions and playback commands] --> Audio["audio.cpp\nworker and command queue"]
    Storage["LittleFS sound files"] --> Player["sound_player.cpp\nMP3 decode and resampling"]
    Audio --> Driver["AudioOutputDriver"]
    Player --> Driver
    Driver --> Hardware["I2S output or native PWM tone hardware"]
```

`audio_output_drivers.cpp` includes exactly one concrete driver selected by
`AUDIO_OUTPUT_DRIVER`. New output hardware must implement `AudioOutputDriver`
rather than adding hardware-specific behavior to callers.

### Output Lifecycle Contract

`AudioOutputDriver` requires explicit availability, mute, volume, and teardown
implementations. `begin()` prepares a usable transport but leaves any external
amplifier muted. Repeated initialization must not allocate another transport.
The driver owns codec programming, clock settling, and any silence priming;
the manager must not impose an ES8311 sequence on a PCM510xA DAC.

The manager sets initial volume, checks availability, allocates its queues and
semaphore, then creates the worker with the amplifier still muted. The worker
unmutes before the first PCM write and allows `audio_wake_delay_ms` for output
settling (default 120 ms, range 0-1000 ms).
This conservative wake allowance preserves short tap tones on hardware that
suppresses the initial output after amplifier enable. It adds latency only
when waking from a muted state, including startup and recovery after OTA.
After alerts, music, and feedback are inactive, it waits the configured DMA
buffer duration plus a 100 ms idle grace period before muting. Paused music is
idle; silence gaps within an active tone pattern are not. Rapid feedback can
reuse the enabled amplifier during the grace period. OTA entry mutes immediately.
Codec power and I2S clocks remain active while idle, including the PCM510xA
clock configuration. This policy applies to PCM output drivers.

Native-tone drivers use the same parsed segments and audio worker but do not
render PCM or use amplifier wake delays and DMA starvation accounting. The
worker carries absolute monotonic deadlines across segments and uses waits of
at most 10 ms (subject to RTOS tick resolution). Scheduler lateness skips expired
segments rather than extending the pattern. It silences gaps and discards
feedback while an alert is active. The Sticky board's GPIO48 LEDC
driver scales PWM duty for volume and quieter feedback; it does not expose
physical amplifier controls or MP3 playback. OTA, stop, errors, and reboot
cleanup silence the output. If a silence write fails, the driver attempts LEDC
detach and GPIO-low cleanup. The worker logs the failure, disables native
playback until reboot, and retries failed teardown at 100 ms intervals. A
successful detach establishes silence even if clearing duty failed; failed
detach retains ownership for another cleanup attempt.

Drivers can opt into `needsContinuousIdleOutput()`; the default is false.
With idle amplifier muting disabled, the worker continues sending silent PCM
blocks to these drivers between sounds. Blocking driver writes pace the feed;
a failed write backs off for 10 ms. The feed stops when idle muting is enabled,
OTA takes ownership, or reboot shutdown is requested. Active music retains its
existing ownership of PCM output.

The Volume fragment's Amplifier section persists `audio_idle_mute` (default
true) and `audio_wake_delay_ms` in NVS. Disabling idle muting keeps the
amplifier enabled between sounds, reducing repeated wake latency but allowing
idle hiss. The worker also enables it while idle after startup or OTA recovery,
honoring the saved wake delay. Forced OTA muting and driver failure handling
remain active regardless of this preference. The 100 ms idle grace period is
not configurable. Reducing the wake delay can clip the beginning of short tones;
zero skips the wait.

`audio_set_amplifier_policy()` publishes both settings as one atomic snapshot;
only the audio worker performs runtime hardware transitions. Config saves apply
without reboot and do not interrupt an in-progress settling wait. The section
is visible only when `AudioOutputDriver::supportsMute()` reports a board mute
callback, including board-specific control factories. The portal uses
`GET /api/config`'s `caps.audio_amplifier_mute`; `GET /api/info` also advertises
`has_audio_amplifier_mute`. The delay input is disabled while idle muting is
off, and partial saves retain its stored value.

Startup failure calls `end()` and releases those manager resources.
Volume and mute report control errors;
availability reflects actual initialized hardware rather than a default `true`.
`end()` attempts mute, releases owned I2S channels, and removes a controllable
rail. It reports failure, retains handles that could not be deleted for a
later cleanup attempt, and does not claim availability after teardown. Safe
electrical state is best-effort when bus or GPIO control itself fails.

`AudioBoardControl` injects only board-owned power and amplifier-mute callbacks.
The default factory uses the existing `AUDIO_PA_PIN` and polarity settings;
boards need no new files. A null power callback means an always-powered device.
ES8311 permits a null external-mute callback for hardware without that control,
but cannot promise physical amplifier silence in that configuration. PCM510xA
requires mute control. StopWatch selects its board-local factory through
`BOARD_AUDIO_CONTROL_FACTORY` and supplies declarations through
`BOARD_HARDWARE_HEADER`; neither driver knows which board supplied them.

Transport lifecycle operations are startup/cleanup operations, not a concurrent
runtime shutdown API. Runtime amplifier mute changes belong to the audio worker.
Callers must stop workers and capture owners before teardown.
The manager tears down during startup failure, before a worker exists; the
audio worker handles requested reboot shutdown. The microphone driver tracks
capture activation separately from TX
and makes repeated capture start/stop calls safe.

## Microphone Input

Boards with `HAS_AUDIO_INPUT` expose a board-neutral capture API in
`audio_input.h`. A caller reserves input with `audio_input_start_capture()`,
reads bounded native, interleaved PCM frames, and releases it with
`audio_input_stop_capture()`. Reads report timeout, failure, and overrun
separately. Pause stops capture while retaining the reservation; a failed stop
retains ownership until cleanup succeeds. A later start by the same owner retries
cleanup. Only one FreeRTOS task can own a capture session at a time. The input
layer does not resample, create WAV files, retain audio, or make network requests.

Shared input processing runs in place in the capture owner's read path: an
optional approximately 80 Hz low-cut filter, followed by digital gain and
16-bit saturation. Settings apply at audio-block boundaries to all consumers.
The filter keeps separate channel history; processing adds no task or PCM
buffer. Defaults of 0 dB and filter off preserve samples unchanged.
**Audio > Microphone** applies adjustments without saving; **Save settings**
persists them for restart. Runtime and saved settings are reported separately
by the [microphone API](web-portal.md#microphone-api).

`esp32-p4-lcd4b` combines the ES8311 output codec with an ES7210 microphone ADC
on the same 48 kHz I2S clock. The ES8311 driver owns both channels and exposes
the existing RX channel through `AudioInputDriver`; input capture neither
reconfigures the shared I2S transport nor interrupts playback.
RX DMA overrun detection is enabled for all ES8311 input builds, independently
of Voice Notes. An overrun remains latched until capture restarts.

HA Assist logs `overrun` separately from `driver-error` when a capture read
fails. On capture release, it logs the native sample rate and channel count,
elapsed capture time, successfully sent frames, and read timeout count
(including timeouts that returned partial audio). A second summary reports
maximum read-start-to-read-start spacing, read duration, WebSocket servicing
duration, and audio-send duration in milliseconds during listening. Compare
these timings with the DMA buffering budget when investigating stalls.
Summaries contain no audio, transcript, credentials, or speech URLs; nothing
is logged per frame. Capture failures still end the session without an
automatic mid-utterance restart.

Assist reuses the microphone meter task as its capture owner and keeps
WebSocket operations on the Assist worker. A bounded PSRAM queue holds up to
512 blocks of 480 mono frames, or 5.12 seconds at 48 kHz when reads are full.
If it fills, Assist stops capture and reports an error instead of sending
discontinuous speech. The queue and its session state are allocated in PSRAM;
no additional task or task stack is created for capture.

Wake-word detection also uses the meter task for capture while inference runs
on the detector task. A PSRAM queue holds 14,400 mono frames (300 ms at 48 kHz);
partial reads retain their order. A microphone overrun or full queue stops the
capture and resets the detector before retrying. Timing summaries include
capture read gaps and durations, detector processing and inference maxima,
queue high-water frames, overruns, and queue overflows. The queue and detector
scratch require PSRAM; wake-word detection reports an error and retries if
allocation fails. They are allocated on first enable and retained until reboot.
On a microphone overrun, the preceding read-start gap is broken down into the
previous read, queue push, and other elapsed time. These are wall-clock times,
including task preemption. Periodic timing summaries use debug logging.

HA Assist's listening cue, thinking cue, and reply volumes each default to
100% of master volume and accept 0-500%. Zero disables that item. Relative
percentages use 16-bit storage; the audio worker scales before narrowing and
caps the resulting output at 100%, without amplification above unity.
Tone and MP3 commands apply relative volume in the audio worker, so master
changes and mute remain effective during playback without modifying the saved
master volume.
Other audio commands retain their absolute volume override semantics.
Builds without MP3 output run Assist only through the conversation stage,
regardless of the configured reply volume.

HA Assist replies stream in both Direct and Satellite mode instead of
downloading fully first. The Assist worker writes the HTTP body into a 64 KB PSRAM
single-producer, single-consumer `AudioByteStream`, and
`audio_submit_mp3_stream()` gives the audio worker the consumer reference. The
player waits for two MP3 frames plus a header, 8 KB, or end of stream before
decoding, skips a leading ID3v2 tag, and reports a waiting step when the ring
is empty. The audio worker then sleeps 5 ms without ending playback. Streams
cannot restart. Stopping playback closes the consumer, so the producer stops
writing. A full ring applies backpressure to the download, during which the
worker keeps servicing playback and, in Satellite mode, HA events. A body
shorter than its `Content-Length` is reported as an incomplete download after
the received audio plays.

Satellite announcements use the same stream for the optional chime and then
the announcement, at 100% of master volume. They replace ordinary playback
and active Assist sessions, but do not interrupt alarms. A replacement
invalidates the previous announcement's playback owner and completion.
The HA FFmpeg MP3 proxy uses `application/octet-stream`; that content type is
accepted only for satellite announcements and media from its MP3 endpoint,
and the stream must produce decoded audio.
The microphone is not reserved for a plain announcement; a start-conversation
request reserves it after playback and uses the existing capture pipeline.
Cancellation, OTA, connection loss, and a busy microphone terminate the request.

`HAS_HA_MEDIA_PLAYER` exposes an ESPHome media player that is independent of
Assist and the microphone; `AUDIO_MP3_STREAMING` enables the shared network
MP3 path for Assist replies, the media player, or both. A separate
PSRAM-stack worker owns each download independently of an Assist run, feeding
the same audio worker through a 64 KB PSRAM ring. It supports fixed-length,
chunked, and connection-delimited MP3 responses, checks cancellation during
network reads and ring backpressure, and stops on a 15-second network stall.
It downloads any plain `http://` URL sent by the authenticated HA connection,
without redirects, credentials, or unsafe paths. A
generation guard invalidates replaced downloads and decoder commands; local
wake-word detection remains paused while a media request is active. On
satellite builds, a media-player announcement cancels an active Assist conversation on the media
worker, not the native API task, and waits for the Assist worker to finish
releasing the microphone before playback. A failed release or a five-second
timeout rejects the announcement. Native satellite announcements run on the
Assist worker after the previous session finishes and retain their own completion
lifecycle.

The Satellite server is a separate task with a 12 KB PSRAM stack. It holds one
authenticated ESPHome native API connection plus at most one newer connection
that must finish its encrypted handshake within 10 seconds before replacing it.
Each connection's 32 KB receive and 2 KB send buffers are allocated in PSRAM on
accept. Its first connection logs the stack
high-water mark. Resampling microphone audio to 16 kHz uses the same
`AudioDecimator` as wake-word detection.

The reTerminal Sticky selects an independent PDM input driver on I2S0. It
targets 16 kHz, mono, 16-bit PCM and powers the microphone only for capture.
Its PWM buzzer remains the output driver.

Pads can display these read-only microphone bindings:

* `[audio:input.rms]` returns the root-mean-square sound level from 0 to 100.
* `[audio:input.peak]` returns the peak sound level from 0 to 100.
* `[audio:input.active]` returns `true` while the meter is sampling and `false`
    after its short resolver-driven sampling lease expires.

The meter task remains asleep unless a binding or the portal microphone test
renews its sampling lease. It yields to another capture owner and during
firmware updates. Portal diagnostics can observe processed blocks from another
capture owner without opening a second session. Its task stack and sample
buffer prefer PSRAM, with internal RAM fallback.

## Local Voice Notes

`HAS_VOICE_NOTES` enables an independent local recorder, requires SD-primary
storage, and is mutually exclusive with `IS_VOICE_ASSISTANT`. One worker owns
capture, using a PSRAM-first stack. Another uses an internal stack to own the unfinished file and write
native 16-bit PCM through `Storage`.
They exchange bounded audio batches through a PSRAM-first queue, with an internal
RAM fallback. The storage worker publishes a finalized WAV only after indexed
registration. The microphone remains reserved while paused. The meter yields
to the capture owner.

The recorder reserves filesystem headroom and checks capacity during capture.
Overrun, input stall, write, and finalization failures are reported without
publishing an unfinished note. OTA, reboot, factory reset, and Sticky shutdown
request cancellation and wait or defer until both workers have stopped safely.
Boot cleanup removes stale temporary recordings. Portal readers stream indexed
notes with bounded buffers; an active reader makes deletion return busy.
The Sticky driver targets 16 kHz mono with 16 DMA buffers of 512 frames. The
queue holds 16 batches of 1024 frames, or 32 KiB at this format. A device
reported a 210 ms write and a 569 ms capacity check with the single-worker
design. Capture can now continue while the storage worker is blocked, but flash
cache stalls still require DMA buffering. Longer recordings, memory headroom,
and worst-case stalls need device validation.

Voice Notes transcription has its own single-job worker and settings; it does
not use the Voice Assistant. The worker holds a WAV reader lease while streaming
the recording to the configured Azure deployment over verified TLS. Transcript
JSON is stored separately through atomic replacement, leaving the WAV and any
previous transcript intact on failure. Recording and OTA checkpoints abandon
processing when they take priority. The worker uses an internal RAM stack for
storage access and PSRAM for job and transcript buffers.
Catalog and details responses use strict PSRAM-backed documents and stream JSON
without intermediate catalog strings. Details copies only the requested index
entry. The one-shot transcription connection is closed before response parsing
and the TCP close-settling delay.

## Voice Assistant

The `esp32-p4-lcd4b-voice` board variant enables the `voice_assistant` device
class. It reserves the same board-neutral microphone input from a background
worker, downsamples the 48 kHz input to 16 kHz mono PCM WAV in PSRAM, and sends
the recording to Azure AI Foundry for transcription. Recordings are discarded
after the request completes and are never persisted.

The worker is the sole capture owner while recording. `record_start` begins a
manual recording; `record_stop_transcribe` stops it and pauses any later
actions in that action array. `record_until_silence` begins an automatic
recording, detects speech from the same 0-100 RMS scale as `[audio:input.rms]`,
then stops after its configured trailing silence. Its action fields are
`silence_ms` (100-10000, default 1000) and `speech_threshold` (0-100, default
2). It waits for speech before counting silence and has the same 30-second cap
as manual recording. A successful transcription resumes later actions, so a
following action can use `[stt:text]` in a supported value template. During automatic
recording, a `record_stop_transcribe` action requests an immediate stop but the
original automatic action owns the resumed suffix. `record_cancel` discards an
active manual or automatic recording without transcribing or running later
actions. Failed and timed-out work discards the remaining actions.

The Azure API key, host, deployment name, and optional ISO 639-1 language code
are stored in NVS. An empty language code uses Azure auto-detection. The portal
accepts the API key as a write-only password field and only reports whether it
is configured; it never returns or logs the value. An empty input preserves a
stored key, while a replacement shows an orange pending-save state until saved.
The endpoint CA certificate is versioned in `voice_assistant/azure_ca.h`.
Home Assistant service actions can use `[stt:text]` after the transcription
continuation succeeds.

Pads can display `[stt:status]` (`idle`, `recording`, `listening`,
`transcribing`, `ready`, or `error`) and `[stt:text]` (the latest transcript or
error message).

The same device class can queue Azure Text-to-Speech MP3 responses. Its worker
downloads bounded MP3 data to PSRAM and transfers that buffer to the audio task;
it never writes a temporary sound file. The audio task owns the buffer after
queueing and frees it on successful completion, decoder errors, a stop request,
or queue flush. TTS action text is the one bindable action value; voice and
volume remain optional per-action overrides. Each request carries a generation
guard, so a newer request stops playback and prevents older HTTP responses from
starting later. TTS has independent Azure host, deployment, API key, optional
two-letter ISO 639-1 language, default voice, and optional instructions
settings. The language contributes speech guidance, while instructions are
passed verbatim to Azure for dialect, accent, or pronunciation guidance.

## Music CD Player

Audio-capable builds with the sound player enabled also provide a bounded Music
CD assembled from canonical MP3 paths discovered recursively under `/media`.
The audio worker owns the immutable catalog, CD-style transport, incremental
decoder session, and elapsed-time accounting. The catalog uses
two PSRAM-backed snapshots: the worker builds an inactive slot and publishes
it, while portal readers copy the active slot under a normal FreeRTOS mutex.
Catalog-sized copies never run under a `portMUX` critical section or on the
audio-task stack. The audio worker remains the only owner of decoder,
resampler, output driver, and I2S path.

Music transport supports Play/Pause, Next, Previous, and Stop. Playback starts
at the first sorted path, does not wrap, and returns to its home position after
Stop, a final track, or a playback failure. Before PCM is emitted for a track,
the decoder opens the file and begins incremental playback immediately. Catalog
discovery reads a bounded MP3 prefix to parse ID3 title, artist, album, and
track metadata plus Xing/Info, VBRI, or CBR-estimated duration. This avoids a
full-file decode before playback; elapsed time advances only after PCM output
is accepted.

The worker has one primary source, not a general mixer. Alarms and ordinary
alerts take priority over Music and ordinary Home Assistant media. Media-player
announcements replace ordinary playback and alerts, but not alarms. Ordinary alerts
replace ordinary alerts and are discarded during an alarm. TTS and sound
previews are ordinary alerts; alarms have priority over both. Music and Home
Assistant media stop one another on a new ordinary play request and do not
resume automatically. Assist and satellite announcements also stop Home
Assistant media. Both types of announcement pause local Music without automatic
resume. Only one MP3 decoder is allocated at a time. `HAS_AUDIO` gates all
playback, and `HAS_SOUND_PLAYER` separately gates MP3, TTS playback, and Music;
beep-only builds retain tones and feedback.

An interruption closes Music and remembers its canonical track path. On release,
Music restarts that track from the beginning only if its desired state is Playing.
Play/Pause changes that intent while interrupted; Next/Previous changes selection
without forcing Playing. A missing remembered file produces an error rather than
substituting another track. The binding status is `interrupted` while Playing
intent is blocked. Music files cannot be managed through the portal while Music
is playing, paused, or interrupted, or while an MP3 Alert is active.

Tap, long-press, and confirmation feedback uses `audio_feedback()` independently
of the primary source. It lasts at most 1 second, including silence gaps, and
never stops or ducks an alarm. Longer patterns are truncated at that limit.
The common PCM writer reserves fixed headroom (primary gain 0.75, feedback gain
0.15) before the
sole driver write. Alert volume overrides affect only that primary; master volume
changes made during an alert are retained afterward.

Before entering or leaving a different alert volume override, the worker waits
for the configured DMA buffer duration after the last output write. It continues
processing commands during that wait. Ordinary device-volume changes remain
immediate when no alert override is involved.

The `alarm_mp3` action submits an MP3 Alert with looping enabled. File-backed
playback reuses its decoder and output buffers, seeks to the beginning only
after a successful pass with accepted PCM, and checks stop, session-generation,
and OTA guards before restarting. Output failures and files with no decoded
audio terminate instead of repeating. Repetition is not guaranteed to be
gapless. `alarm_tone` uses the incremental repeating tone path; ordinary sound
alerts remain one-shot. Failed MP3 alarms attempt a bounded one-shot fallback
tone instead of retrying a broken decoder indefinitely. Failed ordinary alerts
restore eligible Music.

Music transport and catalog-refresh requests use a dedicated, bounded worker
queue. This keeps them independent from replaceable tone/alert requests, so an
alert cannot discard a pending refresh. Transport submission is non-blocking
and reports busy when the queue is full.

### Demand-Driven Music Analysis

On selected ESP32-P4 audio boards, `HAS_MUSIC_ANALYSIS` enables optional
pre-volume analysis of Music MP3 playback. The existing Music binding exposes
the values through `[music:analysis.*]`:

* `[music:analysis.rms]` and `[music:analysis.peak]` return integer levels from
    0 to 100.
* `[music:analysis.band.0]` through `[music:analysis.band.7]` return eight fixed
    logarithmic visualizer bands.

The feature has two guards. The compile-time flag removes the analyzer from
boards that do not support it. On enabled boards, the display task rebuilds a
demand mask from configured binding consumers. Music playback only reads this
mask when producing PCM and skips analysis when no analysis binding is present.

Spectrum analysis uses a bounded, PSRAM-first 2048-frame mono window and eight
fixed Goertzel filters. It is capped at 20 updates per second and does not add a
general FFT dependency. The small published snapshot is copied under a short
critical section; PCM buffers remain owned by the audio worker.

## Board And Driver Selection

Audio-capable boards select their driver and pin mapping in
`board_overrides.h`. The common defaults and driver identifiers live in
`board_config.h`.

| Board | Output hardware | Driver |
| --- | --- | --- |
| `esp32-p4-lcd4b` | ES8311 codec | `ES8311Driver` |
| `jc4880p433` | ES8311 codec | `ES8311Driver` |
| `jc4880p443-v3` (playback validation pending) | ES8311 codec | `ES8311Driver` |
| `jc4880p443-v3-sd` (playback validation pending) | ES8311 codec | `ES8311Driver` |
| `jc1060p470c` | ES8311 codec | `ES8311Driver` |
| `jc3636w518` | PCM510xA DAC | `PCM510xADriver` |
| `m5stack-stopwatch` (hardware validation pending) | ES8311 + AW8737A, M5IOE1 power/mute | `ES8311Driver` |
| `m5stack-tab5` / `m5stack-tab5-sd` (hardware validation pending) | ES8388 + expander-controlled amplifier | `ES8388AudioDriver` |

The audio sample rate is board-configurable. The current audio boards use
48 kHz output; update the I2S clocking and output-buffer timing together when
changing that rate.

Tab5 uses 16-bit stereo at 48 kHz with 256x MCLK. Its board callback controls
the amplifier through the shared I2C expander. The driver configures the codec
before starting I2S and shuts it down while I2S clocks are still running.
The ES7210 microphone uses the shared I2S clocks and a separately managed
receive channel. Its 48 kHz stereo input and the selected voice features require
physical validation on Tab5. Speaker playback and portal reboots have been
observed on Tab5; other restart paths and the SD variant remain unverified.

The ES8388 driver opts into continuous idle output and replaces exact-zero
samples with a one-LSB signal. Fully silent stereo frames repeat
`+1, +1, -1, -1` on both channels: a zero-mean 12 kHz pattern at 48 kHz.
Nonzero samples and caller buffers are unchanged. A bounded 1 KiB stack buffer
holds transformed PCM; phase persists across chunks and calls, advances by
accepted complete stereo frames, and resets on initialization.
This is an empirically verified workaround for silence-boundary pops, not a
claim about an undocumented ES8388 automatic mute function. It requires idle
amplifier muting to be disabled for continuous output between clips. Amplifier
switching can still pop; see the [Tab5 speaker settings](../../src/boards/m5stack-tab5/README.md#speaker-audio).

Intentional software restarts use a main-loop reboot service. It waits for
ongoing OTA or configuration writes, reserves the network transition, and
requests shutdown from the audio worker for drivers that opt in. Completed OTA
and setup-AP restarts retain their existing activity ownership. The worker
stops playback and closes the output; the service never calls the driver
directly. Duplicate requests keep the first response-grace deadline; the first
completed-OTA or setup-AP handoff may extend it once for its response.
On failure or after a one-second shutdown timeout, it logs the issue
and restarts anyway. Drivers without this requirement retain their previous
restart behavior. A stalled main loop can delay the restart or timeout, and
crashes, watchdogs, power loss, and other unexpected resets cannot guarantee
shutdown.

## ES8311 Output

The ES8311 driver configures both I2S transport and codec registers through
I2C. At 48 kHz, its master clock is 12.288 MHz, which is a 256x multiple of
the sample rate. Keep the codec configuration and I2S channel rate aligned.

ES8311 provides hardware volume control, so `setVolume()` programs the codec
rather than scaling each PCM sample in software.

### StopWatch Speaker Bring-Up

The StopWatch board enables `HAS_AUDIO` and derived MP3 playback support for
hardware validation; installer speaker capabilities remain unadvertised until
combined-load memory and speaker behavior have been validated. Its output path
reuses ES8311 at 48 kHz, with MCLK GPIO18, BCLK GPIO17, LRCK GPIO15, and TX
GPIO21. `AUDIO_PA_PIN=-1`: amplifier enable and codec power are **M5IOE1 IO10
and IO3**, respectively, not ESP32 GPIOs. Board initialization keeps both off;
the ES8311 hardware path owns enabling and muting them through the shared I2C
bus. Microphone capture uses the ES8311 ADC output on RX GPIO16, and Home
Assistant Voice Assistant selects the left input channel.

StopWatch startup keeps the amplifier muted through codec initialization,
initial volume programming, and a short silence write. Playback unmutes it;
idle muting leaves the audio rail and transport running.
Transport/control errors and audio queue/task allocation failures tear down
the output and attempt to leave the amplifier and audio rail off. The same
manager lifecycle applies to all audio boards; transport-specific sequencing
stays inside the selected driver.

MP3 scratch is PSRAM-backed, while I2S DMA and the flash-accessing audio task
remain in internal RAM. Check startup silence, volume, mute/shutdown, beep and
MP3 playback, and the largest internal/DMA-capable block during simultaneous
Wi-Fi/display activity before enabling audio in installer metadata. Power,
charging defaults, and the PMIC power-button behavior must remain independent
of audio playback. On 2026-10-10, user testing confirmed MP3 speaker playback
and volume changes. Logs showed successful 48 kHz codec initialization and
44.1 kHz stereo MP3 decoding, approximately 53 KB free internal RAM during
playback, and a 31,732-byte largest internal block after setup. These observations
precede the board-composition refactor and require hardware retesting. No audio
or allocation errors appeared in the supplied logs. Cold-start silence,
mute/shutdown, and worst-case display/network/OTA load remain unverified.

## PCM510xA Output

The PCM510xA has no I2C or SPI control interface. The driver creates a
TX-only I2S channel and controls the external mute pin through `AUDIO_PA_PIN`.

The DAC derives its clocks from BCK and LRCK. Its SCK input is held push-pull
LOW before I2S starts so the DAC PLL can lock. Do not leave SCK floating or
start and stop the clock while a stream is active.

Teardown asserts mute and waits at least 150 sample periods plus a guard while
BCK/LRCK still run, then disables/deletes TX and removes any controllable rail.
Failed setup uses that same cleanup path. The generic manager does not add
codec-specific silence writes or delays.

The PCM510xA path applies the shared Q15 gain table in `audio_gain.h` to each
16-bit PCM sample before DMA transfer. The table ranges from silence at volume
0 to unity at volume 100 and must not amplify above unity. Do not replace this
with floating-point gain in the output path.

The CrowPanel Advanced 9-inch revision 1.2 reuses this TX-only I2S path for
its digital speaker amplifier, with 16-bit slots, no MCLK pin, and active-low
amplifier control. Speaker output and mute have been verified on revision 1.2.

## I2S Frame Format

PCM samples are 16-bit values. The default I2S frame uses 32-bit slots;
direct digital amplifiers can select 16-bit slots. These width fields describe
different parts of the interface and must agree with that framing:

* `data_bit_width` describes the PCM value and DMA buffer format
* `slot_bit_width` controls the BCK clocks per channel slot
* `ws_width` controls the LRCK high and low duration

For 16-bit data in 32-bit slots, set both `slot_bit_width` and `ws_width` to
32 bits. Changing only the slot width produces an invalid channel frame and
can drop or misplace stereo data.

## Memory And Task Constraints

I2S DMA descriptors and buffers must reside in internal DMA-capable RAM.
PSRAM is not DMA-capable for this transfer path. At 48 kHz, the current TX DMA
payload is $6 \times 240 \times 4 = 5760$ bytes, excluding descriptors and
driver metadata.

MP3 decode and resampling buffers are transient. When PSRAM is present, the
player and all of its buffers are PSRAM-only: an allocation failure fails
playback rather than consuming roughly 40 KB of internal RAM. Boards without
PSRAM use internal RAM. Boards that
enable `AUDIO_MP3_SCRATCH_PSRAM` require PSRAM for decoder scratch space. Keep
large decode buffers out of task stacks, check allocations, and keep output
driver operations limited to I2S and hardware control.

The minimp3 per-frame scratch workspace is roughly 16 KB. Boards with a Music
player and a constrained internal audio stack, including `jc1060p470c`, enable
`AUDIO_MP3_SCRATCH_PSRAM` so decoding uses
`mp3dec_decode_frame_with_scratch()` instead of placing that workspace on the
audio-task stack.

The audio worker stack itself remains in internal RAM because it accesses
flash-backed storage.

`AUDIO_TASK_STACK_SIZE` defaults to 8192 bytes on classic ESP32 and ESP32-S3
when `HAS_SOUND_PLAYER` is false or `AUDIO_MP3_SCRATCH_PSRAM` is true. MP3
builds that keep decoder scratch on the stack retain 24576 bytes; other chip
families also retain that default. Explicit board overrides take precedence.
StopWatch inherits the 8 KB default with MP3 still enabled, saving 16 KB of
internal RAM. Hardware boot and MP3/tone tests with the reduced stack observed
a 3,896-byte peak and 4,296 bytes remaining, matching the earlier 24 KB peak.
Broader music playback, catalog, cancellation, and OTA workloads remain
unvalidated; check them using `GET /api/health?task=audio`.

The Music catalog is also PSRAM-backed. A catalog retains at most 32 stable,
lexicographically ordered paths; when more files exist, discovery continues,
publishes the first 32, and records overflow metadata. Failed filesystem
refreshes preserve the previously published catalog rather than clearing it.

## MP3 Decode And Resampling

MP3 frames can arrive at several supported source rates. `sound_player.cpp`
resamples interleaved stereo frames to `AUDIO_SAMPLE_RATE` while preserving
state across frame boundaries.

The output-frame capacity is derived from the lowest supported source rate and
the maximum MP3 frame size. It is an exact valid bound, not a warning
threshold. Do not add arbitrary headroom or treat an exact-capacity result as
truncation. When a call ends, carry the fractional position and required
source samples into the next call so adjacent decoded frames remain continuous.
Music uploads are published after path validation and storage completion; the
first decode occurs when the track is opened for playback.

## Alarm Tones And Cancellation

Sound alerts support `tone`, `mp3`, `stop`, and `stop_all` kinds.
A looping tone must contain a valid duration-bearing segment; empty patterns
use the existing default beep. Alarm-enabled builds also register dedicated
`alarm_tone` and `alarm_mp3` actions with fixed `tone_loop` and `mp3_loop` kinds.
Looping MP3 playback rewinds the open file and resets decoding after each
successful pass. It does not guarantee gapless playback. Empty or corrupt
files and output failures trigger bounded alarm fallback; cancellation and OTA
end playback without fallback.

Stop alerts (`stop`, `audio_stop()`) ends current and queued alert audio without
changing Music intent or dismissing a scheduled ringing session. Music Stop
clears Music intent without stopping alerts. Stop all audio (`stop_all`,
`audio_stop_all()`) also clears Music intent and feedback independently of queue
capacity and invalidates pending or active Home Assistant media. It does not
disable future scheduled alarms or dismiss a current scheduled ringing session.

A scheduled alarm retains primary ownership through silence after a one-shot
hook until dismissal, snooze, or timeout. A standalone loop retains ownership only
while its audio is active. Owner-scoped stops cannot cancel replacement audio.

Synchronous alarm dispatch supplies a session-generation guard to tone, MP3,
and music submissions. Workers check that guard before queued execution and at
playback checkpoints. Cancel, snooze, replacement, edits, and timezone changes
invalidate the previous session so stale work cannot restart its audio.
Submissions also carry the current OTA epoch. Active OTA discards queued audio
and music work, ends playback without automatic Music restart, and skips catalog refreshes. MP3 decoding checks
between frames and PCM output checks before writes; cancellation is cooperative.
Ordinary button submissions retain their existing unguarded session behavior,
while all audio work still honors OTA checkpoints.

## Diagnostics And Logging

`GET /api/health?task=audio` reports the worker's configured stack size and
lifetime minimum free stack in bytes, using the existing portal authentication.
The owner publishes the handle atomically only after task creation succeeds;
the worker remains alive until reboot. Disabled or unavailable audio returns
`503`. If worker deletion is introduced later, this getter must be updated to
synchronize sampling with deletion before that lifecycle change can ship.
The getter performs no lookup or scan of other tasks and is not used by normal
health polling. A requested watermark scan still has timing cost; sample after
a workload rather than polling during timing-sensitive playback tests.
This diagnostic does not change `HAS_SOUND_PLAYER` or `AUDIO_TASK_STACK_SIZE`.

`audio.cpp` reports output starvation from the time represented by queued DMA
frames. This metric identifies whether the output writer met its timing budget;
it does not establish MP3 decode or resampler correctness.

Only nonzero starvation is reported, at WARN. Resampler capacity clamps emit
one initial warning and a per-playback count at close. Output drivers own I2S
write failures, including short writes; the upper playback layer does not
repeat the same error. Codec register and gain details are opt-in `LOGT`
diagnostics rather than normal playback output.

Use one low-rate initialization or state-change log per event. Do not emit
logs from PCM sample loops, DMA write loops, or resampler inner loops. Follow
the project [logging guidelines](logging-guidelines.md) for severity and
formatting.
