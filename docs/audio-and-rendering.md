# Startup audio and downward-view follow-up

## Startup audio

A scripted 40-second startup (Start at fields 1500 and 1800) reproduced stale
VAG queue entries when menu music begins. These included nine sound-bank staging
transfers, 67584..196608 bytes, roughly 1500..1780 fields old. Their addresses
had subsequently been overwritten in IOP RAM. The records held addresses,
not owned copies, so playback could decode unrelated bank data or repeat newer
data.

Every new IOP read now spoils what lay in the buffers it touches, and only a
read that begins where a ring buffer does and fits it counts as a block of a
stream. (Until 28 December 2026 this was a queue of reads in their order; see
"Music without holes".)

Waveforms were captured through SDL's dummy audio driver, avoiding playback
through the speakers. On 2026-10-14 the user confirmed normal startup audio
through the normal playback device.

Normal shutdown stops the audio callback before video teardown and final
`_exit`, also finalizing diagnostic WAV headers. Optional `PS2_AUDIO_WAV=PATH`
plus `PS2_AUDIO_STEMS=1` writes cumulative stereo 48-kHz signed-16 raw taps:
`.spu2.s16` after SPU2, `.vag.s16` after adding VAG, `.adma.s16` after adding
AutoDMA. Local game audio is excluded from Git. `PS2_SPU2_TRACE=1` reports
keyed voices.

## Music without holes

Music and speech stopped for 30 to 40 ms every 2.6 s in menus and in flight, and
for 60 to 70 ms in films: at every change of a 64 KB buffer. Behind engines and
guns it was hardly heard, in a menu or a briefing clearly. A recording of the
program's output showed holes that were whole blocks of the sound card long, so
the stream did not run dry: it was paused.

The game sends the module a play-enable mask with every call. It clears a
channel's bit from the moment it asks the disc for the next block until that has
arrived, two of its frames later at best. The replacement took a cleared bit for
"stop". The module's `VagCtrl` turns it into "stop at the end of this buffer",
and takes that back when the bit returns; on a console the block always arrives
in time. `ps2_hle_ac4.c` now keeps the module's three states.

A second fault came to light in the same place. A tune that repeats is sent again
while its last blocks still play, and the module lets it wait for their end
(`next_vag_param`). The replacement began it at once: the end of the tune was cut
off and a piece of it repeated. Now it waits, and the two join without a gap.

A third fault came with the first repair, which let a voice wait for as long as its next
block is missing. The game reads whole sectors of 2048 bytes and rounds down when a
stream begins: if less than a sector is left over beyond a full buffer, it never sends that rest.
The module plays on and stops at the length it was told. The replacement waited for
ever, the game took it for a voice that was still talking, and nobody spoke until
the next pause. That happened with the first call on the radio in missions 8 and 9 (66,304 and
67,072 bytes). Now a buffer that is not full plays as silence, and the voice ends at its length.

`tools/test_ac4_audio.py` plays whole tunes to the real code with a model of the
game's music manager and its disc queue. Every ADPCM block has a number, so a
hole, a repeat or a jump shows. With the code from before, the same model gives
the holes of the recording.

## Movie sound pacing (#5)

Movies stream 16-bit PCM through the core 0 data input (AutoDMA): the game fills
one half of an IOP ring while the other half plays, and learns which half is
playing from the sound driver's reply once a field. The ring used to be read by
the audio callback on the device's clock. When the game ran behind real time
(dropped fields), or the device asked for a block larger than a half, the read
position passed the half the game had not refilled yet. Old audio played again
and new audio was cut short, which sounded like fast-forward.

`ps2_ac4_field_tick` now reads 800.8 frames of the ring (48000 / 59.94) at each
delivered field, on the game's thread, into a queue of up to 16384 frames. The
callback plays from the queue once it holds two fields, or the device's block
plus one field. If the game falls behind, the device gets silence and the queue
fills again before playing; a queue far ahead after a stall is trimmed. The
shutdown report logs both counts. `tools/test_ac4_movie_audio.py` simulates the
movie player and shows the old path repeating audio while the new one never
repeats or skips.

That alone did not stop the skipping in the intro. ryriboltti traced the real
cause with `PS2_TRACE_MPEG=1`: in 30 s the movie player loaded 27 blocks holding
54 s of sound. The movie tick at 002141E8 decodes one picture per call and the
game sets no limit of its own, so on a PC the video ran about 1.8 times too fast,
and the player reloaded a block buffer while its sound was still playing. The
entry hook `ps2_ac4_movie_tick` (in `config/ac4/hooks.json`) now holds that tick
to one picture every two fields, the 30 fps in the movie headers, for as long as
a movie is open. (At first only while AutoDMA sound was streaming, but the films of
a briefing have none: the voice is a VAG stream, and they ran ahead of it.) Its
deadline advances from the last one, so a slow picture is
made up, and the wait is bounded so a missing field can't hang the game. Their
test showed 5976 pictures over 199.4 s (29.97 fps), no dropped fields and no
queue gaps, and the skipping was gone. The shutdown report logs how many pictures
were held.

## Downward-view 4:3 remnants

The dive capture exposed a Z-zero PSMT8H haze/alpha-feedback sprite treated as
UI. Its first strip covers x0..44, y181.25..448.5 in a 512x448 framebuffer.
Its target lookup falls back to VRAM, so it lacks the direct render-target
binding that normally excludes feedback from layout changes. The widescreen
UI transform squeezed its coverage toward the center.

High-plane indexed framebuffer formats (PSMT8H, PSMT4HL and PSMT4HH), shuffle,
index-target and depth-copy passes now retain screen coverage. A test exercises
the recorded strip without a direct target binding. The corrected dive replay
changes the affected left-hand haze region and no longer transforms that pass
as UI. This is separate from the viewport black-bar guard and working seeker
diamond source-cell rule.

On 2026-10-14 the user also confirmed that looking down in chase view is
correct in normal play.
