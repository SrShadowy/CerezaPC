/* nn::audio (AudioOut: raw PCM output) on Windows waveOut, and nn::codec::HardwareOpusDecoder.
 *
 * How a game drives AudioOut (upstream read it off Smash's code; the handlers rely only on this):
 *   InitializeAudioOutParameter(&p); p.sampleRate (u32 at +0) = 48000; p.channelCount (u16 at +4) = n;
 *   OpenDefaultAudioOut(&audioOut, &systemEvent, p) -> Result (0 = ok); then GetAudioOutChannelCount / SampleRate /
 *   SampleFormat. N buffers (2..16) of 512 frames, each SetAudioOutBufferInfo(buf, data, capacity, dataSize) and
 *   AppendAudioOutBuffer; the AudioOutBuffer array has a stride of 0x28 bytes. An update thread StartAudioOut, then
 *   forever: b = GetReleasedAudioOutBuffer(); if null, TimedWaitSystemEvent(&systemEvent, ...) and retry; else mix
 *   into GetAudioOutBufferDataPointer(b) and AppendAudioOutBuffer(b). The event is waited on at the SystemEvent's own
 *   address, so SystemEventType is its first member. AcquireAudioDeviceNotificationForOutput(&event) and
 *   GetActiveAudioDeviceName(char name[0x100]) (a C string) follow output changes.
 *
 * AudioOutBuffer is only touched through these functions, so the field order inside its 0x28 bytes is ours
 * (the same as in the public SDK headers): +0 next, +8 data, +0x10 capacity, +0x18 data size, +0x20 data offset.
 *
 * Host side: every appended buffer is copied (6 channels are mixed down to stereo) and handed to waveOut at once.
 * A buffer is "released" when the device has finished playing its copy, in the order it was appended; the
 * guest's event is signalled then. Without an output device the buffers are released by the clock instead.
 *
 * Environment: WT_WAV=<file>          write the first 30 s of what is played to a WAV file
 *              WT_AUDIO_CHANNELS=6    grant 6 channels when the game asks for them (default: stereo, the game
 *                                       then does its own mix-down, as on a console set to stereo output)
 *              WT_AUDIO_LOG=1         print the statistics every second instead of every 10 s
 *              WT_AUDIO_MUTE=1        no host device (clock-driven)
 *              WT_AUDIO_LEAD=<n>      the most buffers the host lead may grow to (default 16, 0 = never; see g_lead)
 *              WT_AUDIO_TONE=1        add a quiet 440 Hz test tone to the first second (checks the host path)
 *              WT_OPUS_DLL=<file>     libopus DLL for the Opus decoder (default libopus-0.dll, then MSYS2's)
 *
 * HardwareOpusDecoder: the game only imports the constructor; everything else goes through the object's
 * virtual table: +0x00 destructor, +0x10 GetWorkBufferSize(sampleRate, channels),
 * +0x20 Initialize(sampleRate, channels, buffer, size) -> 0 = ok, +0x28 Finalize,
 * +0x48 DecodeInterleaved(size_t *consumed, int *sampleCount, int16_t *out, size_t outBytes, in, inBytes) -> 0 = ok.
 * Each input packet starts with an 8-byte header (big-endian u32 payload length, u32 final range) as in the
 * public descriptions of the console's Opus service. Decoding is done by libopus, loaded at run time; without
 * it the decoder produces silence.
 *
 * This file only registers the imports; the work is in nnaudio_out.c, nnaudio_pcm.c, nnaudio_device.c and
 * nncodec_opus.c (nnaudio_internal.h). */
#include "nnaudio_internal.h"

void register_audio_imports(void) {
    nnaudio_out_init();                       /* lock, clock, audio thread: before any guest call */
    nnaudio_register_out_imports();           /* AudioOut */
    nnaudio_register_device_imports();        /* device names, volume, notification */
    nncodec_register_opus_imports();          /* HardwareOpusDecoder */
}
