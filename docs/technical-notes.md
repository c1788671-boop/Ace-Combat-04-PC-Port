# Ace Combat 04 PC Port - Technical Notes

This project builds **Ace Combat 04: Shattered Skies (USA, SLUS-20152)** as
`ac4.exe` for Windows. It runs independently of an Ace Combat 5 installation.

The recompiler and shared runtime originated in
[sal063's Ace Combat 5 static recompilation](https://github.com/sal063/Ace-Combat-5-Static-recompilation)
(commit 078662b). Original attribution and the Apache 2.0 license are retained.

For player-facing setup and the current support summary, see [README.md](../README.md).

## Building

Needs MSYS2 UCRT64 with `gcc` (15+), `sdl3`, `pkgconf`, `vulkan-headers`, `vulkan-loader`
and `shaderc`, plus CMake, Ninja and Python 3. Copy `SLUS_201.52` off the disc
(SHA-256 `38ECEBD6965C2F74EC8973F538781506BF3A2CFAD86F908DEB6C5D585D528301`), then:

```
bash tools/build_ac4.sh path/to/SLUS_201.52
```

That regenerates `generated/` and builds `build/gcc/ac4.exe`. To run from the tree:

```
build/gcc/ac4.exe --data generated --disc "path/to/Ace Combat 04 (USA).iso" --watchdog 0
```

## How the AC4 config was made (no IDA, no SDK)

AC5's config came from IDA and the PS2 SDK. AC4's was rebuilt from the executable alone:

| file | made by | what |
| --- | --- | --- |
| `config/ac4/seeds.json` | `tools/find_entries.py` | function entries: code after returns/tail calls, frame openers, code pointers in data |
| `config/ac4/ida_db.json` | `tools/find_switches.py` | `jr $reg` jump tables (131 of 134; the rest are `longjmp` and hand-written asm) |
| `config/ac4/sdk_symbols.json` | `tools/port_symbols.py` | SDK names carried over from AC5 (its ELF and sal063's `config/`) by masked-signature, fuzzy and call-graph matching |
| `config/ac4/manual_symbols.json` | by hand | libpad, the rest of libcdvd, functions the matcher can't place |
| `config/ac4/overrides.json` | | the SIF/CD overrides that exist in AC4, plus the old (SDK 2.x) libpad |

Coverage is 99.46% of `.text`. `tools/listing.py` (annotated disassembly, `--xref`,
`--summary`) and `tools/irx_dis.py` (IOP modules with their symbols) were the working tools.

## Runtime changes

AC4-specific (formerly `#ifdef PS2_GAME_AC4`, or AC4-only files):

- `ps2_hle_ac4.c` — native replacements for AC4's IOP sound modules, written from their own
  symbol tables:
  - **SOUND.IRX** (RPC 81000101): batched command protocol; sound-effect key-on/attributes/key-off
    on the SPU2 voices, bank uploads into SPU RAM, AutoDMA PCM streaming (movie soundtracks)
    and the transfer-status/voice-status replies the EE polls.
  - **VAG.IRX** (RPC 81000102): music and voice streaming. The EE reads blocks into IOP buffers;
    the native module decodes the ADPCM from IOP RAM and mixes it, advancing the buffer index
    that drives the EE's refills. A cleared bit of the play-enable mask stops a channel only at
    the end of its buffer, and a stream that begins while another plays waits for its end
    (`audio-and-rendering.md`, "Music without holes").
- `ps2_hle_pad.c` — the original libpad (state machine, modes, actuators, pressure mode).
- `ps2_game.h` — window title, settings/pipeline file names, serial for mods.
- AC5's native VU1 renderer (it implemented AC5's microcode) has been removed; everything is
  drawn through the emulated GS. `rn/rn_dump.c` remains: `PS2_RN_DUMP=<file>` with
  `PS2_RN_DUMP_FIELD=<n>` writes one field's VIF1 unpacks, XGKICKs and GS register writes.
- **16:9 widescreen** (F4 > Display, `[display] widescreen`; `ps2_hook.c` `vsm_before`,
  `ps2_gs.c` `ws_hud`, `ps2_vk_game_aspect` in `ps2_video.c`). AC5's camera patch targets
  SLUS-20851 and is never applied here; PCSX2's AC4 entry (one word at 0040DACC, 769.15 ->
  627.87) only shortens one camera's focal length. Every AC4 camera goes through
  `sceVu0ViewScreenMatrix` (00263718). The camera object keeps the size of its virtual
  screen at +352/+356 (640 x 480), focal length at +360, viewport at +392..+398 (512 x 448 in
  flight) and ax/ay = viewport / virtual size at +384/+388; the view cone that culls the world
  and clips the sea-glare fan is worked out from +352/+356 (sub_00102798). A hook before
  00263718 widens +352 for the on-screen cameras (called from 00102AC0, 00142200, 00246CE8;
  the matrix is camera + 96) to 640 x aspect / (4/3), 853.33 at 16:9, and scales this call's
  ax to match. Cameras copy these fields between each other, so a value the hook wrote is
  recognised and never widened twice; turning widescreen off writes 640 back. Widening only
  the ax argument left a jagged unlit band at the bottom corners (the sea-glare fan stayed
  clipped to the 4:3 cone). The self-shadow projection (called from 001146BC) is left alone.
  The HUD: 2D draws (not PATH1) into a display-sized target (at least 480 x 400) whose
  vertices all sit at Z max (flight HUD) or Z 0 (menus, captions, movies) with the depth test
  off (or ZTE 0) are pulled towards the centre by (4/3) / aspect, scissor included. Left
  alone: depth-tested draws (target boxes, their dotted trails and FRND/TGT labels are drawn
  with ZTST GREATER, even the parts at Z max, and were already placed by the widened camera),
  draws with real depth (sun flare, lens ghosts), full-width copies and non-UI draws, untextured full-height
  ones (fades and clears, drawn in 64-pixel strips), render-target copies and off-screen
  targets (the 512 x 128 cloud target). Movies and menus come out pillarboxed 4:3. With
  widescreen off nothing changes: the 12 captures replay pixel-identical. The lock-on arrow
  and seeker diamond are small untextured shapes placed at the target but drawn without the
  depth test; they are left in place when they touch a target box of this or the previous
  frame (the boxes come later in the frame), axis-aligned tape ticks excepted. HUD layout 2
  (`hud_layout = 2`, AC4's default, "corners at the screen edges") anchors the flight HUD's
  corner blocks to the sides instead of the centre: PTS/TGT and the radar (and the enlarged
  map, everything clipped to the radar's scissor at the left) left, TIME and the
  weapon/damage block right, recognised by position on the 512 x 448 layout (`ws_hud`; since the display's parts
  have notes, see below, that is left for the radar, the map and the picture of the aircraft);
  the speed/altitude tape numbers scroll into the radar's and weapon list's rows, so there
  only pieces the tapes never have count. The pitch ladder turns within ~150 px of the
  centre and never reaches a block. Captions, tapes, ladder and menus stay centred. `PS2_TRACE_VSM=1`
  logs the distinct calls of 00263718 and the on-screen cameras' fields; `PS2_VSM_SKIP=ra,...`
  leaves more callers (return addresses, hex) alone; `PS2_TRACE_WS=N[:M]` logs each primitive
  kept 4:3 in fields N..M. When the frame's squeezed Z-0 textured draws cover more than 35%
  of the target (a menu, briefing, hangar overlay or movie), the presentation scissors the
  picture to the 4:3 middle for that and the next 12 fields (`ps2_ws_pillar_frame`), so the
  sides show black instead of stretched leftovers and half-covered 3D.
  Z-zero menu highlights always use the menu transform, including red
  rectangles beside weapon cells; flight lock-cue exemptions do not apply to
  them. Far-plane flight HUD glyphs override the menu-coverage heuristic for
  the current and following field, so pausing and resuming does not crop the
  gameplay/HUD to the menu's middle. `tools/test_ac4_widescreen.py` exercises
  these cases against the actual C layout code. `gsreplay --widescreen` applies
  the layout to a capture taken with a widened camera; it does not widen an
  already recorded camera. `PS2_TRACE_WS_CUES=1` logs small target/cue draw
  coordinates every 30 fields for diagnosing marker projection.
  The textured seeker diamond is recognised by its HUD source cell, so it
  stays with its target when crossing captions, warnings or corner blocks;
  a screen-position exclusion must not squeeze that sprite like text.
  Pillarboxing is restricted to a displayed width of at least 640 columns:
  flight's 512-column viewport cannot trigger menu bars, even if HUD sprites
  disappear during camera changes or the 640-column backing target retains
  earlier menu coverage. The hangar's full-height line guides are
  transformed with its selector; copies, fades and clearing strips retain
  full coverage. Full-width indexed Z-zero UI sprites, including the objectives
  scan, use the centered transform and scissor even on a 512-column display.
  The hangar is a scene that goes on at the sides, and its menu lies over all of it: ten strips of a pattern of
  16 x 16 texels, which write only alpha, then a tint that is blended with that alpha and has always kept its full
  width, then a band of light that moves down. With the strips squeezed into the middle, the sides got all of the
  tint. So where something of a scene (path 1, with a real depth) was drawn beyond both sides of the middle in this
  field or the last (`ws_scene`), the strips, the band and the horizontal guides keep the full width too. The pattern's
  coordinates are changed so that it stays as fine as it was, and no pixel of the middle changes.
  See [the regression notes](widescreen.md) for recorded evidence.
- **Smaller flight display** (`ps2_hud.c`, `ps2_hle_hud.c`): AC4's flight HUD is drawn at 0.72 of its size
  (`PS2_HUD_SIZE`), as small as that of a modern game of the series: in pictures of both, the way from SPEED
  to ALT takes 67 % of the picture's height against 66 %, and the digits, the rows of the weapons and the
  captions are as high. `func_0015EAE0` draws the HUD, one function for each part, and `func_0010BD68` the
  captions of the radio. A hook in front of each part leaves a note in the draw lists it adds packets to, and
  one behind it ends that: a write to GS register 0x0F, which does nothing on the console, with the point
  that keeps its place, the column that does in a wide picture, and the size (`ps2_hud_write`). As the notes
  travel with the game's packets, the renderer (`hud_part` in `ps2_gs.c`) meets them in the right order and
  nothing has to be recognised by where it is drawn; `ws_hud` sees only what has no note, such as menus,
  films and old captures. What stands at an edge shrinks towards its corner, speed and altitude, the course and
  the warnings around the middle or the point the nose points to, and everything beside a target around the
  target, whose place is read from whoever asks for the packet (`points`). The pitch ladder has to stay on the
  horizon outside: its steps get shorter, not closer (`ps2_hud_rung`), and those above or below the ends
  of the scales are left out. The radar, the enlarged map, the picture of the aircraft and all menus keep
  their size, which is that of the modern game too. The GS draws a line one pixel thick, so that at higher
  internal resolutions it became a hair and as thick or thin as its direction had it; lines of the HUD are
  one of the 448 rows thick in every direction (`ps2_hud_line`). At the original resolution the smallest
  digits get hard to read. Up to 150 notes a frame take 7 KB of the megabyte the game has for its packets, of which
  it used 390 KB at most in the flights measured. `tools/test_hud.py` checks the sums and the notes in made-up lists.
  The game takes one sign from the wrong place in the HUD's font, the red TGT beside a target: from column 104 on
  instead of 107, which cut off an arm of its last letter. `sign` puts that right; all the others fit.
- **Frames around enemies** (`enemy_mark` in `ps2_gs.c`, `mark` in `gs.frag`): `func_00165AB8` draws a square around
  what flies and a hexagon around what stands on the ground, each from 16 x 16 dots of the HUD's font in two layers. They
  are half as strong as they could be, a quarter from 1665 m on and an eighth from 3330 m on, and only light, which is lost
  on a cloud. For enemies the shader now draws the line itself, 3 of 1440 rows thick, in light green or, for a locked
  one, red, nearly as strong from far away, and with a soft dark edge. They are as large as the game has them, 59 of 1440
  rows, as in a modern game of the series, not 0.72 of that, and what is written around them makes room (`aside`, `over`) and
  gets a soft shadow (`PS2_VK_LABEL_FIX`). A note says that a packet belongs to a target (`ps2_hud_note.target`).
  A frame is as far away as its target, so the ground before that hid its lower half: it is now taken for a third nearer.
  In front of the own aircraft and in the cockpit the depth test hid it as well. There it is off (`TARGET_FRAME`), and
  the shader looks the depth up: whatever is nearer than 60 m does not hide a frame, but a mountain still does. Without
  modern lighting there is no copy of the depth, and the test stays. Friends keep their frames.
  `tools/test_ac4_widescreen.py` checks places, sizes and room, `tools/test_hud.py` the notes.
- **The map** (`map_button` in `ps2_hle_hud.c`): the PlayStation 2's buttons feel how hard they are pressed, 0 to 255.
  While Square is held `func_0015EAE0` shows the map in place of the radar: a quarter of it around the aircraft up to
  80, half of it from 88 to 184, all of it above 192. Now a press goes one step on, radar, quarter, whole map, radar, and
  stays, as in a modern flight game: a hook in front of that function writes 0, 0x40 or 0xFF where it reads how hard the
  button is pressed. That place is filled anew for every picture, so nothing else sees it. Which button it is comes from
  the player's own key settings (`GAME_KEYS`). A press in the pause menu does nothing, and a mission begins with the
  radar. Two who fight each other see speed and altitude, the radar, and half the map: the game asks for these with the
  same three values.
- **Windows in the middle** (`PS2_HUD_WINDOW`): `func_0017EA08` draws the pause menu of every kind of flight with
  what opens from it, the menu after a lost mission, and that of the base. In a wide picture its pieces were sorted by
  where they stand: CEL of CANCEL and the right borders of the small boxes went to the edge with the weapons, and the
  red bar at Captions or HUD, 74 columns wide, was taken for a mark at a target and not drawn narrower at all. With all
  rows shown, the last box stands beside the picture of the aircraft, so no rule about places can tell them apart. In
  front of the menu there is now a mark in place of a note; until it ends, `ws_hud` draws everything towards the middle
  and guesses nothing. Size and 4:3 are as before. `tools/test_ac4_widescreen.py` has the recorded places.
- High and Ultra use bilinear sampling for enlarged screen-space UI art, which smooths map and HUD icons; original PS2 texture data remains native resolution unless a replacement-texture pack is enabled. For internal resolution that follows the window, pick Ultra and set Internal resolution to Auto (the smallest factor that covers the window, up to 8x).
- `sceSifSetDma` writes to IOP RAM; the first `sceMcGetInfo` reports a newly inserted card;
  the graphics machine stays on the EE thread by default (`PS2_ASYNC_GFX=1` brings the
  async thread back; see below).

General fixes that AC4 exposed:

- `sceCdReadIOPm` lands in IOP RAM, not EE RAM.
- toIPU chain DMA honours CHCR.TAG when resumed (libmpeg's per-picture suspend/resume used
  to run into stale tags, starving the decoder at chunk boundaries).
- scratchpad DMA interleave mode (D_SQWC) is implemented.
- the bad-DMA-tag check no longer writes a 50 MB state dump unless `PS2_DUMP_BADTAG` is set.
- **VU upper/lower pairs** (`ps2_vu.c`, and `tools/vurecomp/emit.py` to match): both halves
  of a pair read their sources in the same cycle, so when the lower instruction loads a VF
  register the upper one reads, the upper must still see the old value (AC4's model
  microcode does `MULAx ACC,VF22,VF09x | LQ VF22`). When both halves write the same register the whole lower
  instruction is dropped, LQI/LQD address update included (`--vu-test` covers both cases). Running the lower first made aircraft
  invisible and scattered black triangles over model views.
- **PSMCT24/PSMZ24 uploads** are unpacked at 3 bytes a pixel (16 pixels in 3 quadwords).
  AC4 uploads its font CLUTs as CT24 to keep their alpha bytes; read as 4 bytes a pixel
  the last 4 CLUT entries -- the stroke centres -- stayed black, giving hollow, smudged
  text, and the menu glow textures came out far too bright.
- **upscaled sprites**: a sprite (bilinear, or point-sampled under smoothed UI) carries the texel range it samples at native
  resolution (`PS2_VK_RUV_CLAMP`, `clamp_u`/`clamp_v`, vertex attribute 5) and gs.frag keeps
  upscaled sub-pixels inside it, so text boxes, subtitles and HUD labels no longer pick up
  neighbouring texels as thin lines along their edges (PCSX2 needs "round sprite" for this game).
  Native-resolution output is unchanged.
- **GIF Q reset per tag** (`ps2_hw.c` `gif_feed`): the GIF's internal Q (what a packed RGBA
  writes into RGBAQ.Q) is reset to 1.0 at every GIFtag. AC4's enlarged radar map (Square) is
  an STQ sprite with S,T in 0..1 sent without a Q of its own; the Q left over from the last
  3D packet (~2e-5) tiled its 128 x 128 map texture tens of thousands of times, so the map
  showed a dot pattern instead of the islands. The 12 captures replay pixel-identical.
- **no dropped fields** (`ps2_video.c`): a field the renderer had not started used to be
  replaced by the next one, so its draws never ran. AC4 carries render targets from field to
  field (the frame copy, haze and glow buffers), and the field after a drop flashed. The EE
  now waits (at most 100 ms) for the renderer instead; `PS2_DROP_FIELDS=1` restores dropping.
- **a program for each kind of draw** (`ps2_video.c` `get_pipeline`; `KIND`, `HAZY`, `PAST` and `WALLS` in
  gs.frag): gs.frag draws everything, from a letter to the ground. As one program for all of it, it was slow for a
  letter too: a card keeps room for the most that any part needs, also where that part is skipped. Now what is drawn is
  a constant of each program (a specialization constant) instead of a push constant, and the compiler leaves the rest
  out. At 4x that takes up to 0.9 ms off a picture of a flight, and 3 to 9 ms off one of the opening film, which did not
  keep 60 pictures per second where the gulls fly. Each new combination has to be built once, which takes a fifth of a
  second, and the ground nearly two. `pipe_warm_main` does that on a thread of its own while the game starts, first for
  the `usual` ones, in the order in which they are needed, then for those of earlier sessions (`ac4_pipelines.keys`), so
  that no flight stands still at its first explosion. Before, the renderer did it itself, and after an update the first
  pictures stood still six times for two seconds. The list was made from the `.keys` files of a first start and of a
  fight, a loss and its replay in each mission. One that is missing in it holds up one picture, once. The two large ones
  for towns come after all that the opening film needs: when they came first, the film stood still for 0.7 s.
- **CLUTs drawn by the GPU** (`ps2_gs.c`, gs.frag set 3 `clutrt`): when a texture's CLUT lies
  in a render target newer than VRAM (AC4 renders its sun-halo palette every field), the
  texture is decoded to CLUT indices and gs.frag reads the colours from that render target
  (frag flag bit 30, bit 31 for 4-bit; position in the `clut_xy` push constant). Two targets
  can lie over the same memory: the haze buffer (base `0x300000`) covers the palette's own
  (`0x320000`). Their epochs only tell them apart if something was uploaded between the two,
  as it is in the cockpit; seen from outside, the halo took its colours from the haze and had
  rings and hard edges. Of equals `rt_covering` now takes the one drawn last (`gs_rt_turn`).
  With modern lighting the halo also gets grain of half a level (gs.frag's `KIND` 7): it fades in
  steps of one level of 255, which the added contrast made visible as fine rings.
  `PS2_NO_CLUT_RT=1` turns it off. PCSX2 needs its "CPU sprite render" hack for the same draw.
- **presentation** (`ps2_video.c`): the submit signalled a "rendered" semaphore per frame in
  flight (3) for a 4-image MAILBOX swapchain, so under load the semaphore could be signalled
  again before the presentation engine had waited on it, and an image went to the screen
  before it was drawn -- one refresh of whatever that image held before (a picture 4-40
  presents old, its FPS overlay included; the reviewer's capture shows it every second or two
  in flight). The semaphore is now per swapchain image (`swap_rendered[]`), the swapchain
  image's layout change waits at colour-attachment output (the acquire wait stage) instead of
  top-of-pipe, and a SUBOPTIMAL acquire keeps its image and rebuilds the swapchain next time
  instead of acquiring again with a signalled semaphore. The renderer also takes the display
  buffer, offset and size with the field (`pub_present_*`) instead of reading the EE's live
  values, which could already belong to the next field -- AC4 flips between two display
  buffers in menus and the hangar.
- **depth clears through colour draws** (`ps2_gs.c` `zclear_rt`, `ps2_video.c` `zclear_draw`):
  AC4 clears the hangar's Z buffer (ZBP 0x6E000) with an untextured PSMCT32 sprite drawn
  into that address with alpha masked. Each render-target slot here has its own depth
  image, so the sprite only coloured a separate slot and the hangar kept the depth of
  earlier frames (black wedges on the floor, chunks of the aircraft and canopy missing).
  An untextured CT32/CT24/Z32/Z24 draw into memory that another slot's draws use as their
  Z buffer (and write) is now repeated as a depth-only draw on that slot, Z taken from the
  colour bits (R low byte, then G, B, and A for 32-bit). `PS2_NO_ZCLEAR=1` turns it off.
  Menus, flight, landing and the attract demo replay pixel-identical with it on.
- **mipmap level from Q** (`ps2_gs.c` `gs_prim_lod`, `gs_dyn_lod`): with TEX1.LCM=0 the GS
  picks the level per pixel, LOD = (log2(1/|Q|) << L) + K. The runtime only handled LCM=1
  and read level 0 otherwise. AC4's terrain (TEX0 0x2900, 512x512 PSMT8, MXL 3, MTBA,
  K -13.5) is a texture cache: near tiles own slots 0-63 by position, distant tiles get
  slots 64+ that alias the same squares and are uploaded only to levels 1-3 (0x2D00,
  0x2E00, 0x2E40), so level 0 showed a near tile's texture on the distant island.
  Triangles get the level per pixel (`gs_tri_mip_range`, `gs_dyn_mip`, ps2_vk_state.mip):
  Q is affine in screen space, so a triangle's LOD lies between its vertices' values. It is
  drawn once for each level that range touches (with 1/64 slack), with that level decoded as
  usual; gs.frag works LOD out per pixel from the interpolated Q, discards the pixels that
  belong to another level's draw (the two ends open), and for MMIN 3/5 blends towards the
  next level, decoded too and bound in set 3. AC4's terrain asks for MMIN 5 (trilinear).
  Every pixel is still written once with the triangle's own depth; batching is unchanged
  because the state depends only on the level. A per-triangle choice showed seams where
  neighbouring tiles landed on different levels. Sprites, lines and points keep the
  per-primitive mean (`gs_prim_lod`). `PS2_NO_MIP_BLEND=1` uses the nearest level per pixel,
  `PS2_NO_PIXEL_MIP=1` goes back to one level per triangle, `PS2_NO_DYN_MIP=1` turns
  both off. The native-resolution captures change by at most 4/255 (distant terrain only);
  real time at 6x stays at 60 fields/s.
- **mirrored terrain tiles** (`ps2_gs.c` `turn_sprite`): the map uses some 64x64 tiles mirrored (bits 0x400
  and 0x800 of an entry). Far away their texture positions are mirrored; nearer than about 4100 units
  plus twice the zoom, sub_0013B2F8 turns the tile itself: it uploads it to 0x3E00 as PSMT8H, draws it
  with a sprite of context 2 into 0x3D00, mirrored and with only alpha written, and copies the result
  into the cache with TRXDIR 2. The sprite was drawn by the video card and the copy read this side's
  memory, so the tile showed what had last been in the cache there, mostly black. A sprite of that kind (a CT32
  buffer 64 wide, FBMSK 0x00FFFFFF, DECAL) is now drawn in memory. `--gs-test` checks it, and the
  shutdown report counts the tiles.
- **pictures copied in strips** (`ps2_gs.c` `sprite_join_strips`): the game copies whole pictures with sprites of 64
  columns. A sprite is held inside of its own texels, so that the finer pixels of a higher internal resolution do not
  take up what lies beside it. At the edge of a strip this showed its last column twice, and a line ran down the
  picture. Where the next strip goes on, one texel more is allowed now.
- **films in strips** (`ps2_video.c` `join_film`): a film comes as upright strips of 16 columns, each a texture of its own, so
  nothing smooths between two of them, and at a higher internal resolution there was a faint line at each: steps of 1 to 5 of
  255, against 0.1 to 2 in between. Each strip now reaches to the middle of the first column of the next, and that one sets
  in over it, from nothing in the middle of the last column to all there is (`FILM_STRIP`). That is just what the filter
  does inside a strip. The blocks of 8 x 8 that the film was packed in are still there.
- **the pixel before the view** (`ps2_video.c` `cover_first_half`): the PS2 takes a pixel at its middle, and AC4 cuts
  off its view there, at 0.5 across and down. A higher internal resolution has finer pixels before that, at 4x two
  columns and two rows. The cockpit and the ground close by, which the game itself cuts off, left them open, and what
  lies behind showed as a line at the left, at the top, and where the second view of a split screen begins. The ground
  right before the camera, as after a crash, begins up to 3/8 of a pixel later still, which left a third column open
  at 4x. The copy that brings the finished picture to the display now repeats the first column and row there that lie
  7/8 of a pixel or more from the edge; nothing changes at 1x. For a while that was seen on a closer look: up to four
  columns and rows at the outer edge were the same, and two at the far side, where the game's view ends half a pixel early.
  They are no longer shown (`edges_repeated`): the rest is made larger by a few thousandths, which nobody sees.
  `tools/test_picture_edges.py` runs these functions on the strips of such a copy at 2x to 8x.
- **PSMT8H indices from a render target** (`ps2_gs.c` `index_rt`/`clut_palette_texture`,
  gs.frag `flags.y` bit 1): in flight AC4 remaps the back buffer's alpha through a CLUT
  (TEX0 tbp 0, PSMT8H, FBMSK 00FFFFFF; entries `0x80 - i` below 128) and then blends its
  haze/sea-detail layer by destination alpha. The indices are read from the target (a
  self-read snapshot) and looked up in a 256x1 palette texture bound in set 3. Targets
  track when their alpha was last written (`gs_rt_aepoch`): AC4 also packs the aircraft's
  PSMT8H texture into the display buffer's alpha bytes, which draws there mask, so VRAM
  stays the source for it. `PS2_NO_INDEX_RT=1` turns it off; `PS2_TRACE_INDEX_RT=1` logs
  each use; `PS2_LOG_CLUT=<cbp>` dumps a CLUT.
- **vibration** (`ps2_hle_pad.c` SetActAlign/SetActDirect, `ps2_video.c` `apply_rumble`):
  the EE side records the motor levels (small on/off, large 0..255, mapped by the align
  bytes; AC4 aligns 00 01 FF..), and the renderer thread, which owns the SDL gamepad,
  drives `SDL_RumbleGamepad`, renewing a running effect each second. `vibration = 0` in
  `[input]` (F4 > Vibration) turns it off; `vibration_strength` (0..1, default 0.65, F4 >
  Vibration strength) scales both motors; `PS2_TRACE_RUMBLE=1` logs the setup and changes.
- **review fixes**: the exit screenshot (`ps2_frame.ppm`) is only written for bounded runs
  (`--vblanks N`) or with `PS2_EXIT_SHOT=1`; the 2D overlay's empty-box sentinel survives a
  signed/unsigned compare; the CLUT-in-render-target lookup requires a PSMCT32/24 target;
  the VAG module no longer logs from the audio thread. Saving and loading were exercised
  (pre-mission SAVE, title LOAD -> CONTINUE).
- **settings/mod menu** uses AC4's navy and light-blue colours (`ps2_ui.cpp`).
- **channel shuffles**: the CT16-over-CT32 shuffle sprite is also recognised when its
  64-pixel strips end exactly on the boundary (AC5 ends them half a pixel short). AC4's
  aircraft self-shadow (shadow volumes counted into a half-size buffer, shuffled into
  alpha, then `Cd*(1-Ad)`) missed the match, so the whole aircraft was darkened to black.
- **replacement ("HD") textures** (`ps2_texpack.c`, `ps2_video.c` `texture_hd`/`hd_resolve`/
  `ps2_vk_texture_ext`, gs.frag `sample_hd`; started by reviewer Astra): a texture is
  identified by an FNV-1a hash of its decoded RGBA and size, never its VRAM address, and a
  pack is a folder of `<id>_<w>x<h>.pam` files at an integer scale (1-8x). AC4's terrain is
  matched per atlas window (the REGION_CLAMP/REPEAT rectangle of each 64x64 tile and its mip
  levels, which must be a power of two aligned to its size), everything else as the whole
  decode. Only recorded draws bind replacements; the GS keeps its own decode. The pack is
  indexed at start-up (`textures/hd`, subfolders after the files directly in it, so a
  hand-made file wins over `textures/hd/upscaled`); a replacement is read on a loader thread
  the first time it is drawn (the original stands in until then), kept for the session and
  bound without a copy (`ps2_vk_texture_ext`: full mip chain, recycled only among such
  textures, outside the 512 MB decode budget), up to `PS2_TEXTURE_PACK_MB` (4096). New
  uploads are limited to 48 MB a field. gs.frag samples a replacement in GS texel units for
  each bilinear tap (CLAMP, REGION_CLAMP and REGION_REPEAT as on the GS) and steps down its
  mip chain with the screen footprint, as far as the original's resolution, so the detail
  fades with distance instead of shimmering. The per-pixel mip blend binds the next level's
  replacement too. F4 > Rendering: "HD texture pack" (`[graphics] hd_textures`) and "Save
  textures for upscaling" (`textures/dump`, or `PS2_TEXTURE_DUMP=<dir>`): a picture is saved
  the first time it is drawn in a field after the one it appeared in (movie frames are not),
  with its wrap modes in `dump_info.tsv`. `tools/texture_pack.py upscale` runs Real-ESRGAN
  (ncnn Vulkan) over a dump: the general model for photographic textures, the anime model
  for few-colour art and for cut-out alpha (text, decals), borders padded the way the GS
  wraps or clamps, 4x up to 512 px and 2x up to 1024, skipping textures without detail to
  gain and the narrow strips AC4 decodes past their picture (64x1024). `MAKE_HD_TEXTURES.bat`
  wraps it. With no pack and dumping off, every capture replays pixel-identical.
- **Modern lighting** (F4, `[postfx] scene_lighting`, `gsreplay --lighting`): `light.frag` runs once
  a frame before the first HUD draw, or at the end of the list if there is no HUD. A flight's HUD lies at the
  nearest depth, the lines of a replay (blend 0x48, additive) at depth 0; nothing in a flight lies there but the
  sun's glint on the sea (0x58) and two passes of the cockpit (0x4a, 0x56), and nothing solid follows such lines in
  a menu or a hangar. The black cover of a fade lies there too (0x64, its strength in FIX). At the start of a mission it
  comes after the HUD, in a replay and a landing before the captions, so it counts as HUD: light on top of it would leave
  the haze in front of the black. The captions of a replay and of a demonstration are only added as light, and before a
  cloud or a fire there was nothing to be seen of them. `CAPTION` looks around each place, one of the game's pixels away on
  eight sides, and where letters are close by it takes up to 60 % of what is behind away. A letter has its own part of the
  font's picture, beyond which it must not look. A pass of its own binds pipelines without `VK_DYNAMIC_STATE_BLEND_CONSTANTS`, which sets
  the constants to 0; the next draw of the game has to set its FIX again even if that is the last one's, or a cover of
  full strength shows the whole scene for one picture (`FORGET_STATE`). AC4 stores depth
  as `z = A / distance - B` and its fog is linear in distance, so the haze can be thinned. A and B
  change with the lens and from mission to mission (5.71 and 8.65e-5 in mission 1, 1.0 and 1.4e-5 in
  the opening); `scene_depth_find` fits them to each picture's vertices, whose q is 1 / distance. The
  sky lies exactly where the game's map ends (`ps2_land_far`, +0xA4 of the map): 60000 units away in half of the
  missions, 35000 to 57000 in the others. It was looked for at 60000 only, and so in missions 5, 6, 9, 10, 12 and
  15 to 18 nothing of the modern look was ever drawn. (The byte at `0x29F377` is a map's number, not the
  mission's: 4 to 9 are missions 5 to 10, 10 is 12, 11 is 13, 12 to 15 are 15 to 18, 16 is 4, 17 is 11, 18 is 14.)
  A unit is 1 / 4.92 metre.
  In split screen both views share one picture and one depth buffer: the game draws all of the left half, with its
  display, and then all of the right, without a clear in between. So the list of draws is cut where the right half begins
  (`view_second`), and each part is recorded as if it were a picture (`render_view`). Each has its own camera, aircraft
  and seat, which the second player has 0x440 bytes further on in the game's memory, its own blocks for the shaders
  (`right_half`), and its own memory of the pictures before (`view_turn`). What is drawn over a whole picture ends at the
  border (`view_part`), with 4 pixels more where neighbours are read, and what reads the finished picture keeps to its
  half (`left`), as the blurs of the glow otherwise carry the brighter view across the line. The pieces of aircraft that
  are shot down go into both parts of the list, each with its own corners and puffs; those of the left part move the
  right one on (`view_before`, `view_after`). A model belongs to the view whose draws show it (`view_models`): with the
  other camera it would be somewhere else, now and then right where another aircraft is. The middle of a view is 128
  columns beside the 2048 of a whole picture. Time goes by once: the second view only looks at the
  wrecks of the first, and all it has of its own is the oil on its lens and how fast it moves (`ps2_wreck_view`).
  After a crash the game fades a player's half out with a black cover that is as wide as that half (`light_kind`). As long
  as only one over the whole picture counted, the light and the farthest treetops were drawn on top of it, and a net of
  bright trees was left on the dark hills.
  Contact shadows (`contact.frag`) are laid over the solid scene before clouds, smoke and fire are drawn: they
  read the depth, which has none of these in it, and showed through them as dots. In a cockpit, which comes
  last, `light.frag` adds them. They look at 12 pairs of places around each pixel. Turned at random from pixel
  to pixel, these left a fine hatching on sunlit slopes; now a block of four pixels shares 48 pairs that lie
  evenly (`one_of_48`), and each pixel takes the mean of the block (`of_four`).
  What is brighter or darker than its surroundings is made to stand out a little more (`LOCAL`). What is near must
  not count as surroundings of what lies far behind it: the sky beside a dark cockpit frame became 13 % brighter, in
  a band that was gone only after 6 % of the picture's height, and the sea beside a sunlit wing darker. So
  `around.frag` first sums up the brightness in squares of 8 of the game's pixels, eight times: without what is
  nearer than 2 km, 750 m, 280 m and so on to 5 m, and with all. Beside each sum stands how much of the square it is.
  A pixel takes the one that leaves out what is at less than a third of its own distance; the sky takes the first.
  What is hidden passes for as bright as the pixel itself, so nothing is ever divided by a small rest, and the effect
  fades out along the edge. The squares are read like the blurs of the glow, from two smaller sizes and with four
  taps, so where nothing is near the picture is the same as without all this. Looking at 48 to 160 places of the
  depth around each pixel instead, as before, cost as much, had to leave the cockpit out, and left smudges at wing
  tips, which so few places hit or miss. The four taps stay a whole pixel of their level away from the edges of what
  a player sees: at three quarters the next smaller level brought in what lies unused beside the picture, and its
  last 5 % on the right were a little too bright.
  The game's wings are as thin as paper. A real one has round edges, on which a thin line shines in the light from all
  around; without it a dark aircraft was lost in the haze over the sea. `on_edges` finds them in the depth, from the cockpit
  to 70 metres away: where it jumps within less than half of one of the game's pixels, a pixel takes on some of the light
  and of the mirrored sky from the side it faces there. It only ever gets brighter. This comes after the smoke of a
  wreck, through which it showed as a wire frame: with such smoke in the picture (`smoked`) an edge that is as dark as
  what is right behind it gets no line.
  The light comes before the display. It also comes before the opening's titles, which it made bold, and before two things
  that cover the whole picture and stand for light themselves: the white flash of an explosion, and the white cloud through
  which the opening passes from one scene to the next. They turned grey in it, and what lies behind them stood out.
  The sea (`sea.glsl`, `sea.frag`) needs the camera, which the GS never sees. The game's own is in its memory
  (below). That is read when a picture is shown, and by then the game has gone on by a step or two, or by none when
  it is slow and its last picture is shown once more. So the last five states that differ are kept (`game_state`:
  the camera, the aircraft and the scene's clock). Which of them belongs to a picture is found from the corners of the
  ground, which lie on whole places of the map: the right one puts all of them there to 0.1 of the game's
  pixels, except where the game cut a tile off, and another next to none (`ps2_land_fits`). Only the count
  tells: low over hills nearly all corners are cut ones, and their mean says nothing. In the last half second above
  the ground or the water every tile is a cut one, and no corner is on the map; each still lies on the ground, and so
  the camera is checked against its height at those places (`ps2_land_lies`). Where no ground is in view,
  the aircraft tell (`ps2_wreck_fits`). The game may have made two steps between two readings and show the one in
  between, or a camera may be read while it is being written: if fewer corners fit than usual, places between two
  states are tried (`game_between`). With the last three readings instead, one picture in 500 had none that fitted,
  and one in 15 when the game was slow. The game's picture sits
  exactly half a pixel to the right and down. If none fits for five pictures, as in a replay, which has the
  memory of its first field only, `ps2_sea.c` solves the camera from the cloud shadow layer over the
  ground, whose texture positions are fixed to the map (one repeat = 131072 units); too few tiles in view, or
  hills, then give none. Water is the part of a ground tile with half alpha. Far tiles take a region of the
  terrain texture (WMS 2), those near the aircraft clamp (WMS 1), and the game draws each just before its cloud
  shadow with the same corners (`sea_ground`). Some missions have no such shadows; there the near ones are known by
  the colour of the others, or they lie on the sea as dark squares. In missions 13 and 17 each corner of the ground has a
  colour of its own besides. There a near tile is known by the far ones that the game draws right before or after it, and
  when none of those is in view, as in a third of all pictures of a dive, because its corners lie on the map
  (`ground_find`). Taken for something else, such tiles were a blur beside sharp ones, with a dotted line along the seam,
  where only the neighbour's corners were put right. The distant land takes the mean colour of all far corners.
  `tools/test_ground_tiles.py` runs these functions on a made-up map. The sun's reflection is a picture of a round
  glow that the game adds to its tiles, and it ends where they do. It is left out (`sea_sun`): only its colour is
  taken from it (`ps2_sea_glow`), and `sea.glsl` mirrors the sun itself, as much of it as there are waves that throw
  it to the eye, up to the horizon. The colour of deep water is that of the game's tiles, texture
  times vertex colour, which is the same in every view; the sky below the horizon, used at first, is black at
  its lowest. The waves are noise in triangles (`sea_wave`), as the squares of the other kind showed as a grid.
  They end at 9 m, and from less than 100 m above the water it looked smooth and blurred. So 39 ripples from 9 m down to
  16 cm lie on them (`sea_ripples`): plain waves, each in groups, as endless straight crests that cross look like cloth;
  each is bent by the longer ones and pushes the shorter ones to and fro, which sharpens crests. What is too short for a
  pixel is left out, and how much it would have tilted the water spreads the sun's reflection instead. A side of a wave
  that is turned away from the eye is hidden behind its crest, so no slope counts for more than the eye can see of it.
  Whitecaps (`sea_caps`): the pattern of the foam (`sea_torn`) lies still on the water, six layers of
  noise from 1.4 m down to 5 cm, each turned against the one before, as their grid would show otherwise. What moves is how
  much of it comes through: the height of four of the waves together (`BREAKS`) and two layers of gusts. So a
  whitecap goes with the crests that made it, its outline changes all the time, and at the end only the thickest
  flecks are left. A layer that is finer than the pixels is left out, and the edge gets as much softer as it would
  have torn it: the mean stays the same, and nothing flashes. About 1.5 % of the sea has some foam on it, and
  0.6 % is clearly white.
  The end of the log counts lit scenes, those with the whole map (next point), those whose camera was solved, and
  those without any. `tools/test_sea.py` checks the solver. The water's constants were measured in mission 1.
- **Land to the horizon** (`ps2_land.c`, `land.vert`, `land.frag`; with modern lighting): AC4 draws its map only
  up to a certain distance, 60000 units (12.2 km) in half of the missions and as little as 35000 in the others (at
  +0xA4 of the map, whose address is at `0x410694`), and its fog hides the
  edge. In thinner haze islands popped up there. The whole map is in memory all the time: 256 x 256 tiles of 2048
  units, in 16 x 16 blocks that name their heights (32 x 32 bytes, steps of 80 units) and their tiles, and a
  picture of 16 x 16 texels in 256 colours for each kind of tile, as the game shows it far away; beyond the
  edge the outermost blocks repeat. `ps2_land_read` makes one instance of each tile that is not flat water, and an
  array of all pictures, whenever the map is another one (`ps2_land_sign`). They are drawn over the sky and
  the sea and behind everything else, at depths between the two, the nearest first in a pass of its own. From
  0.85 to 0.95 of its reach the game's ground, with all that stands on it, thins out over it (`gs.frag`, `HAZY`),
  as it has finer pictures. One haze lies over sea, land and objects (`clear_after`: a third is left after 18 km,
  less where the game ends its ground nearer), and its colours are exactly those the sky has at the same height
  in that picture (`ps2_sea_haze`), so that nothing stands out from it at the horizon. The sky's corners lie in rings a
  few degrees apart, so a height takes its colour from the two rings next to it.
  The game rounds the corners of its ground to 1/16 of a pixel, each on its own. At four times the resolution
  that is a quarter of a pixel: the pattern on the water trembled, and hair-thin gaps opened and closed between
  tiles. `ps2_land_settle` finds the place on the map a corner is meant to be and puts it exactly there.
  `tools/test_land.py` checks the reading, the
  search for what is in view, and the corners, on a made-up map. `ps2_land_at` tells what lies at one place: how high,
  which way it faces, its colour, and whether it is water. Close by the game draws four squares for each tile, with
  heights in between that the distant land does without, and cuts each from the middle of the tile to its corner.
- **The ground close by** (`ground.glsl`, in `gs.frag`; with modern lighting): one dot of the game's pictures of the
  ground is 3.25 m wide near the aircraft and 6.5 m farther out, which is a blur from low above. `close_ground` adds
  what is smaller, and goes by the colour alone, without the mission's light. `grows_at` looks at five dots, one and
  four about it. Woods are dark in the game's pictures: they keep below 0.24 of full brightness, fields begin at 0.31.
  In mission 4 the sun lies on some and makes them as bright as a field, but they are not as green, and they are
  uneven all over: at least three of the four differ from the first dot, while in a field, and beside a path or a
  hedge, two or more are like it (`second`). A dark dot between fields is a tree of its own, or one of a row. Leaves
  are greener than 0.065 to 0.10 (`greenness`); rock and dry ground, which are a little green too, are not. The bare
  or shaded trees of mission 4 are not either, and dot by dot nothing tells them from the dry plain of mission 7. The
  whole picture does: of all dots 14 to 33 % are clearly green in mission 4, less than 10 % on that plain. So
  `green_in` counts them, once for each of the ground's pictures, and in country with woods (`sea.shine.w`) what is dark
  and brownish is wood too. Dark water is blue: there is none of it in the dark dots of mission 4, and nothing else in
  those of mission 8. A stretch of the river in mission 10 is painted brown, but far more so than any wood: red and blue
  are 0.5 to 0.7 of the brightest colour apart there, in woods 0.4 at most (`dark_brown`). Six more maps have woods
  without any of this, see **Woods that are not green** below. Water has no trees. Each pixel asks for some ten trees
  whether they are there, so every picture of the ground gets a second one with the answers, once (`grown_make`,
  `grow.frag`): over a wood that saves 1.4 to 1.8 ms at 4x. A picture holds 8 x 8 tiles that lie far apart on the map,
  so nothing may look beyond the edge of its own (`dots_within`, `tile_part`); around the camera there is another
  picture for that, see **All tiles around the camera** below. Where a texture pack has a picture for a tile, that one
  is up to eight times as fine and holds this tile alone. All of this counts in the game's dots, not in those of the
  picture (`dots_all`, `dots_level`). At first it did not, and on such
  tiles the trees followed a corner of the picture, four times as large, up to a straight edge on every side. How far it is
  to a tree is counted in dots from the middle of the tile (`v_craft`): counted from the corner of all 8 x 8, a number has
  no room left for the small step from one pixel to the next close by, and a tree on the brink had a shadow in one block
  of four pixels and none in the next.
  Trees stand on the ground, up to 11 m high, with a crown of seven boughs (`bough`), as long as a pixel
  covers less than 1.6 to 3.2 m, which is to the horizon from low above. `trees_met` follows the line from the camera
  to the ground from square to square, one tree for each, and works out where it first meets a bough; then once more
  from there to the sun for the shade, where a ball for each crown will do. On a meadow such a ball threw a shadow like a
  coin, so there each takes only part of the light, less towards its edge, which is uneven; and when the sun is low, and
  most light comes from the sky, the shadow is paler. Whether a tree is there is up to the
  ground it stands on and not to that behind it: `dots_per_metre` says how far that is from the place at hand in the
  game's picture. The slope of the ground that this takes comes from the q of its corners (`v_corner`), as the depth is
  too coarse for it. So the trees at the edge of a wood are whole, hide the meadow behind them and throw their shadow on
  it. The camera never gets into one: up to 20 m from it they stay 6 m lower than it is, so that no leaves lie over the
  wings of the own aircraft either, and from 38 m on they are as high as they are (`room_for`). At first all of them got
  lower where the camera came closer to the ground than 16 m, and a low pass through a clearing led through bushes. A bright
  dot that is not green is part of a track, which stays clear. Lumps in the air (`lumps`) make the boughs
  uneven and tear their outlines; leaves, each of which looks its own way (`leaves_at`), are as fine as the pixels
  allow, down to 6 cm: 2 to 4 pixels each, as finer ones, or ones with more contrast, shimmer when the camera moves.
  From less than about 150 m one sees that they grow in bunches (`bunches`): small domes, no two
  as large, with dark between them, and that a crown ends in single leaves. The leaves are looked up where the bough would
  be without its bunches (`leaves_on`): their steep sides cut through layer after layer of leaves, which showed as rings,
  like a fingerprint. The first version had a smooth egg for each crown, and however that was painted, it
  looked like a boulder with moss on it. A crown is as bright on average as the game's picture is there (`BRIGHT`, measured over
  missions 2, 4 and 10): brighter with the sun behind the camera, darker towards it, and the smaller the sun's part in
  the mission's light, the less so. Where a tree has few pixels its light and dark sides come closer to that average,
  which keeps the distance calm. A simpler crown for far away was slower than seven boughs everywhere: choosing
  between the two costs more than it saves. Right before the camera and very far away crowns are painted on the
  ground, as are the bushes of a meadow (`trees`). Where it is bare there are folds and stones (`folds`); on snow,
  which is known by its white, or by its blue in shade and at night, drifts, and ripples across the wind. Down a steep
  side the pattern runs on instead of being drawn out. All of it stays where it is on the map. It is made of layers
  from 11 m down to 30 cm, each turned against the one before, as their grid would show otherwise, and a layer that is
  finer than the pixels is left out, so that nothing glitters. Level ground that is not green and where hardly two
  dots are alike is a town: folds would make dirt of its roofs and streets, so it has none. But a town looks much the
  same on a smaller scale. So its own picture is laid over it again, 2.3, 5.3 and 17 times as fine (`again`), and gives it
  the lanes, yards and roofs for which it is too coarse, along the streets that are there. Sharper edges alone made blobs
  of the roofs. Where a pixel covers 2 to 4 m all of that fades out. It costs 0.3 to 0.45 ms at 4x, near the ground only, and over a wood up to 4 ms more.
  Random numbers were the dearest part of that: graphics cards take four times as long to multiply large whole
  numbers, so `any_one` and `any_of` make do with one or two.
- **What the ground is made of** (`close.frag`; `near_ground` in `ground.glsl`): from below 25 m a pixel covers 2 cm and
  less, while the game's picture has one dot for 3 to 6 m and the folds above end at 30 cm. All of that was a blur, on
  each low pass and after each crash. Now the game's picture only says which colour it is there, and grass, soil with
  stones, rock, snow or paving is what has that colour. The card makes a picture of each, once, with the program's first
  picture, as it takes 50 to 80 ms: 1024 x 1024 dots for 4 x 4 m, which go on into themselves on all sides, in eleven
  sizes, with the slope, the brightness (1 on the whole) and the height of each place. Side by side they looked like a
  woven cloth from 30 m up. So `laid_out` lays the ground out in patches some metres wide, each from another corner of
  the square, and every second one turned by 53 degrees: with the sides of a triangle of 3, 4 and 5 it still fits after
  640 m, and `l_place` counts to that, as a whole map has no room left for a centimetre in its numbers. Snow is what is
  bright in the game's picture and has as much blue as red, there and around it (`snowy`); steeper than 37 to 52 degrees
  it is rock; what is green is grass, and dry, yellow country has tufts of it; the rest is soil. At first sand passed
  for snow, as it lies as smooth. Then half of the pale plain in mission 12 stayed a blur, and single grey dots on it
  looked like puddles. Where two of them meet, the higher one covers the other, so stones look out of the snow and grass
  stands on soil. Up to 5 to 9 cm for each pixel the line of sight goes down through the heights, step by step, and once
  more towards the sun for the shade. Where one kind gives way to another this depth begins sooner for what is high: the
  same everywhere, all blades stood in one row there, like a curtain. Blades are finer than a pixel, and the first
  version would have glittered: 63 to 95 % of the picture's contrast was gone or came anew when the same was drawn with
  four times as many pixels. Now only what is several pixels wide stands up, the picture of the grass is a little
  blurred, and it is 2 to 20 %, in the woods 14 to 25 %. The colours of the game's picture go over into each other for
  metres: `one_or_other` makes it the one or the other, with an uneven border, up to 750 m away. A track keeps clean
  sides. No ground is quite black (`not_black`): from close by a black dot looks like a hole.
- **Towns from close by** (`ps2_land_built`; `built_over`, `blocks` and `roofs` in `ground.glsl`): the first version
  turned the streets of the harbour town in mission 6 into a meadow. What tells a town from a field by its picture did
  not hold: patchy fields and rocks are as uneven, and all rules by contrast and straight lines missed runways or found
  forest edges. The maps never change, so the towns, harbours and airfields of eleven maps were read off them as they
  look from above, as rectangles of tiles (`built_over`, 416 m a tile). Around Farbanti (mission 17) suburbs and woods
  take turns all over the map; there the woods are the darker pictures. The shader gets the 16 x 16 tiles around the
  camera. In a town the dots of the picture are roofs, yards and streets: `blocks` draws them as squares with sharp
  edges, but lets those go over into each other that differ only a little, or it looks like a quilt. Where the streets do
  not run along the rows of dots, squares would be stairs, and edges that follow the colours look like puddles. So
  `street_way` finds out how far they are turned: the edges of a town face four ways at right angles, and four times that
  angle is the same for all of them, which gives it to within 3 degrees; and the squares are turned as far. The town's
  own picture is laid over it five times, 2.3 to 73 times as fine, down to some 5 cm. In missions 5 and 15 it is night,
  and what is bright on the ground is the light of lamps, which has no edges. At 4x all of this costs 0.1 to 0.8 ms close
  above the ground and nothing from higher up. What is bright and not green in a town is concrete (`concrete`): it has no
  folds, as soil has, and where it is all of one colour hardly any of those finer pictures, which made a maze of a quay.
  `tools/test_land.py` checks the tiles and the angles on a made-up map.
- **Looking along the ground** (`rough_ground` in `ground.glsl`): on a flat pass one looks almost along the ground, and
  there the game's dots, metres wide, were pressed into stripes. Out in the open that does not happen, as tufts, bushes
  and stones stand up. So where a line of sight comes less than 25 to 40 cm nearer to the ground with each metre, it now
  goes down through such a relief, in 28 steps: the same patterns as close by, 8 and 32 times as large and as high as
  some three pixels, but at least 40 cm. What is dark in the game's picture grows or lies on the ground, and is higher.
  What the line meets has the colour that the picture has below it: so a dark bush stands before the pale ground behind
  it, and is no longer a stripe on it. It begins 25 to 50 m from the camera and fades out at 700 m to 1.4 km; ending it
  sooner brought the stripes back. Only what is several pixels wide stands up, and nothing finer than the way from one
  step to the next, or it would glitter: 3 to 11 % of the contrast is too fine for its pixels, about as much as before,
  and 18 instead of 9 % far out on the dry plain of mission 16. From one patch of the pattern to the next its height
  goes over (`high_over`): with a step there, thin lines ran over snow and pale ground. It costs 0.6 to 1.6 ms at 4x,
  where the ground fills most of the picture.
- **Towns from the side** (`house_met`, `town_seen` in `ground.glsl`; `house_of` in `grow.frag`): a town is an aerial
  photograph on the ground, and on a flat pass its roofs, gardens and streets were pressed into stripes as well. There
  are no bushes to stand up there, but houses. So each bright dot of the photograph, 6.5 m wide, is a roof now, and the
  line of sight goes from dot to dot down to the first wall or roof in its way. What is a sixth brighter than the 45 m
  around it is a roof, and so is what is as bright as no street: that makes one long flat building of a warehouse. It
  has one or two storeys; a row that is one dot wide gets a pitched roof. `any_woods` has room for all of this, as it
  covers the tiles around the camera anyway. Walls have windows, a second line towards the sun tells whether another
  house stands in its light, and a house on the quay hides the water behind it (`behind_house`). The houses stand in
  rows along the streets, which each tile has its own of (`ps2_land_built`, in the picture or mirrored, as it lies
  there): where a line comes into the next tile it goes on in the rows of that, and there is none on the last 5 m before
  it, or it would be cut in two. The harbour town of mission 6 and Farbanti have them, the town south of the airfield in
  mission 1, and the one in the north of mission 16 (`has_houses`). In the last two the ground is as bright as many a
  roof, so a roof has to be brighter there (`ps2_land_roofs`), and beside it there has to be something dark, a shadow or a
  garden. The other places are runways, hangars and works, and in San Salvacion and at the refinery what is bright on the
  ground is light. None stands where a building of the game's own does, or within 18 m of a target (`taken`), and none is
  higher than 8.4 m. Right before the camera they are lower than it is, as trees are.
  A town does not end as its tiles do, in a straight line: on its last 140 m more and more houses are missing
  (`any_house`), and in the country up to three tiles away a bright dot that stands out by itself is a farm, with a ridge
  and trees around it (`farm_of`). Around Farbanti there are none, as all between its suburbs is wood, and in mission 1
  neither: its woods come right up to the town, and there they took 1 to 2.5 ms for hardly anything to see.
  They stand up to where a pixel covers 2.2 m, which is some 3 km away, and get lower from 1.5 m on. In the first version
  they ended at 1.4 km, and were only drawn on the ground, so what stood behind a house was not hidden by it. Now how near
  it is goes into the depth, and the last twelve bits of that say that it is a house (`of_house`), as with trees: contact
  shadows look no farther than 5 m there, or houses far away were a grain on each other. But with a depth of its own a
  pixel has to be worked out even where something hides it. So this ground has a program of its own, `gs_town.frag`, which
  is the same source with `TOWN`, and it is used only for tiles with houses or farms on them, as far as those are seen
  (`houses_end`). With it for all ground, pictures took 1 to 3 ms longer where no house was in view.
  Where an edge is finer than a pixel it would glitter: there four lines of sight share a pixel, or two, if they agree.
  Of the contrast 5 to 15 % is too fine for its pixels, and far out a quarter to a third, about as much as in the plain
  picture of the ground. At 4x the heaviest views of a town that were found take 12 to 14.8 ms in all on a fast card of
  2020, 2 to 7 ms more than when houses and woods ended at 1.4 km.
- **Quays and motorways** (`paved` in `grow.frag`): a quay, a pier and a motorway are as bright as a roof, and at first
  houses stood on all of them. The quay of mission 6, where the ships lie, was a plateau as high as a house, with walls and
  windows around every darker spot. Their size does not tell them from roofs: a railway shed is longer than many a quay. But
  whichever way one goes from a roof, there is soon a shadow, a garden or a lane. So 16 directions are tried from each
  bright dot, and it is no roof if one comes to the water over ground that is at least 0.6 times as bright, or gets along
  for 50 dots, more than 300 m, over ground 0.75 times as bright; one darker spot on the way is forgiven.
  Between water on both sides, 13 dots apart at most, it is a bridge. And a dot is none either if nearly half of the 25 around
  it are like that, or single houses were left over on a motorway. In the desert of mission 16 all is that bright, so there
  none of this is asked. What it takes wrongly is a shed 500 m long at the station of Farbanti. In a town no tree stands
  within two dots of the water: the edge of a quay is as dark as a wood, and bushes grew on the breakwaters.
- **Walls from close by** (`wall.glsl`): one dot of a building's picture is as wide as a door, or as a whole house
  front, and from close by it was a blur. Now each of them is a square with sharp edges. Dark ones between bright ones
  are windows (`house_front`), with panes of some 1.3 by 1.7 m, frames, and here and there a blind. The rest is
  concrete: slabs of some 3 m with joints between them, stains, streaks that the rain has left, and pores. All of it is
  counted in dots of the picture, so it stays where it is on a ship that sails. The houses of a mission share one large
  picture, and nobody shoots at them. What is a target has a small one of its own: hangars, ships, cranes, guns, towers
  of girders. There squares would be stairs, and windows wrong. So it gets the plates and the stains, and what is painted
  on it, the frame of a door or a beam, gets sharp outlines of its own shape (`outlined`): each place becomes the
  darkest or the brightest of the dots around it, whichever its soft colour is nearer to. The two are means in which a
  dot counts by how far it is from the average and by how near it is, or the choice would jump from dot to dot. Six
  tenths of it are taken, as all of it looked cut out of paper, and none on level ground, where soft shadows are painted.
  A camouflage net, which is green, is no house either. What differs only a little goes over into each other as before,
  or a wall in the shade looks like a quilt. It costs up to 1.2 ms at 4x with a building right before the camera.
- **Woods that are not green** (`ps2_land_wooded`; `leafy` in `ground.glsl`): around the harbour town of mission 6 and
  Farbanti, in the mountains of mission 11, the ravines of mission 13 and on the dry land of mission 16 woods are olive,
  brown or as red as rust, and in mission 1 as blue as they are green. `green_in` finds hardly any green there, and
  the woods stayed a flat photograph between meadows, while other missions had trees. Dot by dot nothing tells them
  from dry ground, rock or the dark side of a hill. So which maps have them was read off the maps, as with the towns.
  There all that is dark and brownish is wood, and of its sunny side what is a little greener than dry ground; in
  mission 1 it is what is blue-green and darker than a street. But the runways there are as blue, so in its airfields
  only green counts (`ps2_land_bare`, for 32 x 32 tiles around the camera). Such a tree has the colour of the picture,
  a little less yellow, or olive would be gold in the evening sun.
  In the gardens of a town trees are 0.6 times as high as in a wood (`gardens`, `TREES_LOW`).
- **Rocks** (`crags`, `too_steep` in `ground.glsl`): a steep side is drawn out on the game's picture, which was taken from
  above. So the rock that is seen close by is laid on it once more, twenty times and five times as large, and lit like it:
  crags and gullies. The steeper a side is, the fewer trees stand on it, and there are none from about 56 degrees on.
  Thin lines of dots between some tiles are in the game's pictures themselves: of the borders between two tiles 15 to 18 %
  do not fit in missions 6 and 11, 9 % in mission 18, and less than 3 % on most other maps.
- **All tiles around the camera** (`ps2_land_ground`, `woods_follow`, `woods_make`): as a tile knew nothing of its
  neighbours, trees were cut in two where it ended, the shade of a tree stopped there, a wood became a meadow, and the
  relief above broke off, all of it along one straight line. Now the 16 x 16 tiles around the camera, up to 3.1 km from
  it, lie side by side in one picture, read from the game's memory as the ground close by has them. Each tile of the map
  has its place in it, and one that comes into view on one side takes that of one that has gone out of it on the other.
  One of the 256 is read again with each picture, as it may still have been on its way from the disc. From this
  `grow.frag` makes a second one, with what grows there. `dot_of` and `grown_there` look there for all that lies beyond
  their own tile; a tile from a texture pack is the same there as the game's own, as coarse as that is. In split screen each
  player has such pictures of their own.
  On a low pass a row of tiles comes in every second or two. Only those are copied to the card, and drawn again with the
  tiles beside them, as what stands on a dot is up to those around it, 53 dots away at most. That takes 0.5 to 1 ms at 4x in
  that picture; all of it took 2.3 to 4.7, enough for a picture to come late. A map that has come together from such
  pieces gives the same picture, dot for dot, as one that was drawn at once; without the tiles beside them up to 15 % of
  the dots were others.
  A third one saves time: it only says whether a tree may stand at a dot or up to three dots from it (`any_woods`).
  Before that, every line of sight over open country asked two or three trees every 7 m. Now one look for each 27 m
  tells it that there are none (`any_near`), and where there are some, they are only looked up from the first such place
  to the last (`any_from_to`). On the plain of mission 12 that took 2 ms off a picture at 4x. Asking at each step of
  the way was faster in a meadow with single trees, and slower in a wood. With it and without it 191 recorded scenes are
  the same.
  `tools/test_land.py` checks how a tile is read from the memory, mirrored ones and those beyond the edge of the map
  too, and that the program and its shaders agree on how far the trees, the tiles and that third picture reach.
- **Trees above the ground** (`trees.vert`, `trees.frag`, `tree_tops`): all that is drawn on the ground itself, so a
  wood ended at the top of a hill as if it were cut, and what stands on the ground was drawn over the trees before it.
  And where one triangle meets the next, each guessed at the other's trees and crowns were cut in two. So up to 500 m
  (`OWN`) no tree is drawn on the ground any more. Every triangle of it gets a wall on each side, as high as the highest
  trees. A line of sight ends on the triangle or leaves through one of its walls; either way it is looked up in
  `trees_met`, where only trees that stand on that triangle count, and how far away a tree is goes into the depth. All
  of this comes before the ground itself (`trees_first`), so that no time is lost with ground that is hidden behind
  trees. The nearest triangles come first (`tree_order`), and no tree is nearer than its wall (`depth_less`): so the
  card leaves out what is hidden behind other trees before it is worked out. In the first version the ground still drew
  those in front of itself, without a depth of their own, and the dust of a crash, which looks at that, was cut off
  along straight lines. A roof over the tiles alone, which came before that, did not see what comes in from the side:
  rows of crowns floated over the tops of hills. Below the crowns there are trunks, and in a wood what grows between
  them, or the sky would show through. That is level, and at the edge of a wood it would be seen from the side like a
  table top: it needs wood on all sides, 7 m around. And less than 60 m away one sees the floor of the wood instead;
  from there to 140 m it comes up (`young_at`). Farther away the ground still draws all that is in the way, and only
  what stands out above it is added, when all that is solid is in the picture; and there, through a roof on the walls,
  those that hide a vehicle or a building. But where one looks almost along the ground, 7 cm down for each metre or less
  (`FLAT`), they all are drawn in this way up to 1500 m: on the ground itself the line of sight skipped whole trees from
  one pixel to the next, and a wood seen from the side was cut into slices. The last ones get lower and take on the colour
  of the picture behind them, or they would stand there like strings of beads.
  Lower than the trees one looks up to their tops. A step along the line of sight is a metre down; where it hardly
  falls, or rises, it is a longer way instead (`rise`).
  Two triangles that are halves of one square have the same picture, and each also draws those trees of the other whose
  crowns reach over its side. Where squares meet, the next one has another picture. There each has only the trees that
  stand on it, and its walls are as much farther out as a crown reaches, 6.12 m; otherwise crowns were cut off along the
  edge. At the edge of the picture the game cuts its ground off, and leaves slivers 3 m wide and 100 m long. So little
  of it says nothing about how high the ground is beside it: trees stood in the air where such a needle pointed, and
  showed as a dark block at the edge. Now a triangle has none farther beside it than it is wide itself, and only as far
  beyond the edge of the picture as they can still be seen (`still_seen`).
  Close by one looks at the side of a wood that lies in the shade. It was nearly black, half as bright as in a modern
  flight game; now the sky lights it a little more.
  Contact shadows would take a tree for a thing that lies on the ground before it, and laid dark bands along every tile.
  So the depth of a tree says in its last twelve bits that it is one (`of_tree`). Nothing grows where something stands
  (`taken_prepare`): one bit for each square of 8 m, 1 km around the camera. The corners of all that is drawn, solid,
  and less than 6 m above the ground say where that is, with 8 m around them, and the game's table of objects says where
  its targets are, which get 18 m; so do wrecks. A quarter of the draws is looked at with each picture that shows a
  scene: often every second one does not, and when those counted too, the same draws were left out every time. The edge
  of such a clearing would be as straight as that of the squares. So each tree is asked for up to 4 m beside where it
  stands (`felled`), and what grows between the trees gets lower towards the meadow over some 10 m, unevenly
  (`cleared`).
  Together with the second picture of the ground it costs 0.2 to 0.5 ms at 4x, and 2 to 4 ms close above a wood. The
  heaviest view that was found, 8 m above the ground between trees, takes 15.4 ms on a fast card of 2020; flights along
  woods and four crashes into them ran at 60 pictures per second without a late one.
  Two things were left as they are. Trees and houses right before the camera stay lower than it is, or leaves would fill
  the picture. And whoever flies lower than the treetops and pitches up by 22 to 28 degrees sees them vanish a tenth of a
  second early: when no ground is in view any more, the game draws none, and there is nothing that they could stand on.
- **Sunlight and shade** (`ps2_light.c`, the names with `l_` in `sea.glsl`; with modern lighting): AC4 paints light
  into its colours. Ground, sky and clouds have their own for each mission; lit are only aircraft and what stands on
  the ground, by a sun, a second light and one from everywhere (`0x2A2AF0`, +0x10 and +0x40, the direction at
  `0x2A2A60`). From these three the light on all the rest is made now. Its square root is what the screen shows, and
  sun and sky together give 1, so the ground stays about as bright as it was painted.
  `ps2_light_land` turns the heights of the map (`ps2_land_shape`, 512 x 512 places 208 m apart) into a picture of how
  much sun each place gets, with the shadows of mountains, and of how much of the sky it sees. Many of the game's
  pictures of the ground have such light in them already, from the same side: on a slope of 45 degrees towards the sun
  they are up to twice as bright as on flat ground. How much it is gets measured, and the more there is, the less is
  added. A sun lower than 20 degrees passes for one of 20, as nearly all ground would lie in shade otherwise, in
  colours that were not made for it.
  `past_clouds` goes from a place towards the sun up to the middle of the layer of clouds, and reads how thick it is
  there from the same map that the clouds are made from, torn by two finer copies of its second value. The game's own
  shadows of clouds are left out then (`sea_shadow`). Some missions draw such shadows, but no clouds: there ours are
  soft and half as strong. In dim light all of them are fainter. Ground, distant land, all that stands on it and the
  sea read the same two pictures (`in_the_light`), so nothing gives away where one ends.
  In the haze the sun is seen as a glow (`sun_in_haze` in `light.frag`), as strong as the depth says there is haze.
  When one looks towards the sun, the game makes the whole sky brighter, in missions 17 and 18 up to plain white, and
  the sun is lost in it. `beside_sun` (`sky.glsl`) darkens such a sky with the angle from the sun; sky, haze, mirrored
  sky and far clouds all go through it, or their edges would show. Below 9 degrees the sun gathers the light around itself,
  above that less and less, up to 20 degrees: how bright the sky can be at most follows from the angle, as measured in a
  still of such an evening, and the whiter the game paints it high up, the more of this there is. What is much darker stays
  as it is. The sky's colours change so slowly that each of the
  256 steps is seen as a line; half a step of noise hides them (`grain`).
  Sand in the sun went white: its red came to its end first, and with the other two still growing the clearings of
  mission 4 turned from sand to bone. So from 0.55 on sand gets brighter more and more slowly, all three colours alike
  (`not_bleached`). There the original has 146, 128, 103 of 255; it was 201, 165, 120 and is 187, 155, 119. Snow stays white.
  At the end the picture is developed (`developed`): white is made neutral against a green sky, purple turns blue and
  pink sandy, unless it is as strong as paint or fire, and contrast and colour grow with the daylight. That would
  leave dark paint black, so aircraft and what breaks off them get it back beforehand (`before_light` in `gs.frag`),
  and the cockpit is left out. The game's second pass over aircraft, a shine that modern aircraft lighting does
  without, made dark paint a good deal brighter. `with_sheen` gives it that back by day, or a dark blue aircraft could
  hardly be told from the sea. The shade of a cloud lies on every aircraft where it is itself (`craft_shade`), looked up
  as for the ground; what stands in it keeps 42 % of its light.
  The game has painted a mission below closed clouds in dim light already: its sun is a quarter as bright in mission 9 as in
  others, half as bright in 13. The shade of these clouds on top would darken it twice. So from half covered to closed
  (`ps2_light_closed`), more and more of the light that the clouds hold back comes from all over the sky instead: to the
  ground, to what stands on it, to aircraft from above, and the sea and the cockpit keep theirs.
  Such clouds leave nothing of the sun's glitter on the sea. And the star that the game lays over the finished picture where
  the sun is asks only its depth buffer whether something hides it (`sun_star`): it goes out behind clouds now, in all
  missions, by how much of the sun they let through to the camera.
  The colours of the clouds, of deep water and of the light on aircraft are set for this in `ps2_light_clouds`,
  `ps2_light_water` and `ps2_light_craft`. All of it was compared with stills from a modern flight game, by the
  brightness and tint of sky, sunlit and shaded cloud, sand, trees, snow and sea. What is known of the light stays
  while no sky is in view. `tools/test_light.py` checks slopes, shadows, day and night.
- **Clouds** (`scene_clouds`, `gsreplay --clouds N`): AC4 paints a cloud into a 128x128 target and draws that as cards
  facing the camera. `func_001152D8` scatters up to 400 of them over a square of 65536 units, which repeats, each as
  solid as a map of the clouds says for its place: 256 x 256 bytes (`0x4104EC`), one for every 2048 units, rows from
  north to south, which repeat too. The clouds' shadows on the ground come from the same map. A card fades out between
  2.5 km and 400 m, before the player reaches it, and again from half of the distance to which the game looks. Each
  covers a good part of its neighbours, so together they are one layer with the shape of the map. `ps2_cloud.c` takes
  that layer from the game's memory (`ps2_cloud_layer_read`), and it is drawn near and far. Its height is at +0xC4 of
  what `0x4104D4` points to; how far it reaches up and down and how wide its billows are follows from the size
  (+0x134) and the spread (+0x138) of the cards; where the 2 is missing in +0xC0, the mission has none: 3, 5, 7, 14, 16
  and 17 only have high clouds in the picture of the sky. In seven missions the game has the layer far above its fights:
  its underside is 3.4 to 3.8 km up in missions 1 and 2, whose enemies fly at 1.8 to 2 km. There, and in two maps for two
  players, it is lower (`how_high`), measured with an autopilot that hunts whatever is in the air:

  | Mission | Map | Game | Here | The enemies fly at |
  |---|---|---|---|---|
  | 1 | 1 | 3377 m | 1900 m | 2030 m |
  | 2 | 2 | 3809 m | 1750 m | 1830 m; one begins at 1630 m |
  | 6 | 5 | 2043 m | 1500 m | 1420 to 2130 m |
  | 9 | 8 | 2727 m | 1300 m | 810 to 1420 m |
  | 12 | 10 | 2058 m | 1450 m | on the ground; one begins at 1630 m |
  | 15 | 12 | 1545 m | 1300 m | 1220 to 2030 m |
  | 18 | 15 | 3137 m | 2150 m | 1670 to 2030 m; one begins at 2030 m |

  In missions 2 and 18 any lower layer would have the first seconds inside of a cloud. (All 18 briefings say how
  high the clouds are, see below; missions 1, 6, 12 and 15 come within 90 m of that.) The rain of missions 1 and 9
  begins below the new height (`ps2_cloud_game_rain`). The game's own number stays as it is, and so does the original look. It drifts as
  the game's does (+0x20 and +0x28 of what `0x4104D0` points to), and its billows rise by the steps of the scene
  (`0x4D15E0`): in a pause they stand still, and in the replay they are the same again. The wind blows at up to 25 m/s in most
  missions, but at 168 to 305 in missions 4, 6, 12 and 15 and at 1004 in 11, where light and shade sweep over the mountains. The game's own clouds
  fade out close by, but clouds that are seen as far as the horizon raced. So no wind is stronger than a storm of 70 m/s:
  the way they have drifted is made shorter in the same proportion (`drifted`). `ps2_cloud_map` makes the map
  smooth and twice as fine, in smaller and smaller sizes for the distance, with a second value that says how high the
  layer swells up there. Where both are high it towers up to 3.2 times as high as elsewhere (`TALL`, `within`). A tower is
  filled less, so that its outline is that of its billows and not that of a smooth cone.
  The game's maps do not keep to the briefings, which say how much of the sky the clouds cover (see High clouds). So
  `covered` first turns the map into an order of the places: how thick the clouds are there, how thick within 2 km
  around, and noise with clouds of 4 km in it (`ps2_cloud_more`), for where the game has none or all is alike. The places that
  come first get clouds, up to a limit that leaves as many of them as the briefing says: the limit of each place comes from
  the 17 km around it and to three tenths from the whole map, as some maps are empty or full for miles. So where there are too
  many clouds, the middle of the largest are left, where there are too few they grow, and what is new has the same size.
  Seen from 24 places in the area of each mission, from 10 degrees up:

  | Mission | Briefing | The game's map | Here |
  |---|---|---|---|
  | 1 | 25 % | 39 % | 22 % |
  | 2 | 80 % | 68 % | 77 % |
  | 4 | 15 % | 44 % | 17 % |
  | 6 | 30 % | 12 % | 24 % |
  | 8 | 20 % | 48 % | 19 % |
  | 9 | 100 % | 71 % | 100 % |
  | 10 | 30 % | 27 % | 34 % |
  | 11 | 55 % | 30 % | 61 % |
  | 12 | 30 % | 31 % | 22 % |
  | 15 | 10 % | 69 % | 8 % |
  | 18 | 90 % | 65 % | 93 % |

  Maps without a briefing, for two players, in training and in the opening, stay as the game has them, and so does that of
  mission 13, although its briefing says 100 % (see The search in mission 13). In mission 9
  nothing may be open: there the layer is at least half as thick everywhere as it can be, and below its billows the noise can
  leave no hole (`filled`; 1 of 1000 places still lets half of the light through). Its underside is ragged and begins
  gradually, or a mountain that stands in it would end in a line as straight as a ruler. From below such a layer was one even
  grey. So light comes through it (`ps2_light_through`), more where it is thin: on the whole as much as makes it as bright as
  the sky that the game has painted for the mission. The finished picture's contrast with the surroundings (`LOCAL` in
  `light.frag`) counts less for it: next to dark rock it was so bright that peaks in the clouds seemed to have snow on them.
  In mission 13 the map is made of blocks with borders as straight as a ruler, a ceiling over each of its three ravines;
  the game's clouds fade out before such a border is seen. `made_of_blocks` knows such a map by how much of its borders
  goes straight on, and `bent` bends and frays them. The opening has 100 cards where the missions have 196 to 400, single
  clouds far behind the aircraft. For such a layer (`few`) the map counts only where it is thick, no cloud is nearer to
  the camera than 1.5 to 2.5 km, and none throws a shadow.
  `cloud_body.glsl` tells how dense a cloud is at a place: noise against a limit that falls from the bounds of the
  layer to its middle. The noise is a cube of 64 values a side for 2.7 to 4.9 km, and close by this grid showed as
  straight, upright edges; so its own finer parts bend it. They also push the upper bound down between the billows, as
  whatever reached it ended in a plain white dome, and they eat into the edges. Within 450 m of the camera the finest
  are left out and the light gets more even: whoever flies through a cloud sees veils and no edges.
  `cloud.frag` walks through the layer at up to four pixels per game pixel, whatever the internal resolution, in steps
  that grow with the distance, and five at once where the map has no cloud. From each place it looks five times
  towards the sun, which gives lit and shaded sides; thin veils throw back less light than a thick cloud. Far away the
  clouds sink into the same haze as sea and land, in the colours of the sky there (`scene_air`, `scene_reach`). In
  front of the sky that haze is the sky itself, as it is drawn: those colours differ from it by up to 34 of 255
  levels, and that showed as thin lines along far clouds. But the meteors of the last mission are drawn into the sky
  too, and shone through every cloud with some haze before it. The game draws them right after the sky, so before the
  first `sky_keep` makes a copy of it, and what comes into the sky later, the game's highest clouds and the sun, is
  drawn into the copy as well (`sky_too`). Where the two differ is a meteor, and there the haze of a cloud takes the
  copy (`meteor` in `cloud.frag`). Looking for thin bright lines in the picture instead, as at first, left traces of up
  to 18 of 255 levels in thick clouds.
  The sun's star and the pale streaks of the highest clouds shone through in the same way. A cloud that is not yet lost
  in the haze takes the sky around instead (`sky_about`): the mean of ten pairs of places that lie opposite each other,
  so light that grows evenly towards one side stays as it is. A pair counts only where both are sky, away from the edges
  of the picture and from the middle of a split screen. The picture is not all of its target: the menus need one that is
  twice as high, it stays so for the flight, and below the picture it is black. So those edges are reckoned from the
  lens. In split screen it goes on beyond the second player's half, too, and the clouds over Allenfort had dark upright
  stripes at the right edge: so the shader is told how wide a player's view is. Before that, distant clouds near the
  lower edge had dark bands with straight ends, and the outline of an aircraft that hid one of the two. A single scene
  that is replayed does not show such a fault, as its target is never that high. Four pixels that lie together begin
  their steps at different places; `cloud_mix.frag` lays the result over the scene and blends exactly these four,
  whatever the scale, so that nothing is left of their pattern: one part in 255 of it is not seen, but a film of the
  game showed upright stripes. In the game the camera comes from its view matrix at `0x4D0050` (one frame ahead of the
  picture; focal lengths at `0x4D0090` and `0x4D00A4`) and the sun from `0x2A2A60`, both with y down. That matrix is
  checked against the camera solved over the sea whenever there is one. A replay has all this when its capture holds the
  game's memory (`--capture` does); without, it uses the solved camera and a fixed sun, and keeps the game's cards.
  `tools/test_cloud.py` checks the layer, where its clouds are, how the map and the noise are made, and a flight through
  them. The colours are the mission's own, middle, shadow and light, three bytes each at +0x120 of what `0x4104D4`
  points to. The game fills a cloud's picture with a mixture of them, lighter the more the sun is behind you, and paints
  light and shadow over it as the way you look asks for; what would not be seen it leaves out. Taken from that picture,
  as at first, the colour of the lit side jumped when one of the two was left out. Smoke, trails and fire of the game
  (far away mere lines and points), the flames of engines and the smoke of wrecks are drawn after the clouds, and would
  show as if there were none. So `cloud_way.frag` walks along the line of sight of each of the game's pixels once more,
  without light and past everything solid, as far as the farthest of these things (`farthest_effect`). How much is left
  of a thing the farther away it is, it keeps as five points with straight lines between them; of six, that one goes
  which the line misses least. Each has 12 bits for the root of its distance and 8 for what is hidden from one to the
  next. `clouds_before` (`cloud_way.glsl`) reads the four pixels around a place, each by itself, as they may look
  through different clouds, and gives what is left there of a thing so far away, and the light of the clouds in front of
  it, which it takes from the picture of `cloud.frag` wherever nothing solid hides them. Smoke takes on that light and
  covers what is behind it as before: if it only got thinner, many layers of it behind a thin cloud would still cover
  everything. Light that is added is only dimmed. With fire and trails in clouds this is off by 3 of 255 levels on
  average, and by less than 14 in 95 of 100 places, against a walk with sixteen times as many steps; the flash of a hit
  deep in a cloud, much brighter than the picture can show, by up to 60. It costs 0.2 to 0.5 ms at 4x, and nothing where
  no cloud can be in front of any of it (`cloud_near`). The number of steps is limited, or a step lost in rounding would
  keep it from ever ending. Points in an array came out wrong with a driver, so `note` works on whole vectors. The game
  draws its explosions nearer than they are, so that no aircraft hides its own: `func_001F1678` leaves a stored depth
  (24 bits) as it is up to 4000, adds a quarter to it from 10000 on, and in between `z * (z - 4000) / 24000`; with the
  cameras 3 and 24 (the byte 0x62594 after what `0x4106B4` points to) it adds half. At 1500 m that makes 270 m, and a
  cloud right before an explosion did not hide it. For the clouds `drawn_nearer` and `depth_before` take it back, for
  all that is on the sheet of pictures at block 0x3000 of the video memory. The dust that a hit raises from the ground
  is moved as well, but shares its sheet, and its draws, with smoke that is not. There it is taken back only for what
  shows the picture of the dust, a square of 32 texels (`in_dust`).
- **High clouds**: beside the second map of every briefing the game shows the weather, under CONDITION: how much of the
  sky the clouds cover, how high they are, and of what kind. The texts stay in its memory. At `0x3A5330` there are five
  pointers for each mission, in the order of the missions: date, place, operation, coordinates, condition
  ("CLOUD 025%", "06000ft", "(Cu)"); `ps2_cloud_briefing_read` finds the mission by the number of the map. The six
  missions without a layer of their own are those whose briefing speaks of cirrus, or of a clear sky:

  | Mission | Cover | Height | Seen here |
  |---|---|---|---|
  | 3 | none | | clear, as before |
  | 5, 14 | 10 % | 14000 ft | 11 % |
  | 7 | 10 % | 15000 ft | 12 % |
  | 16 | 5 % | 12000 ft | 5 % |
  | 17 | 20 % | 12000 ft | 25 % |

  The last column is a mean over 24 places in each mission's area, of the sky from 10 degrees up: where at least 3.5 % of
  the light behind is lost. For these five `ps2_cloud_ice_read` makes up a layer, 350 m thick, that begins at the height of
  the briefing, and the same passes draw it as all others, with `threads` in `cloud_body.glsl` for its density.
  `ps2_cloud_ice` makes one map for all of them, of noise that is longer than wide: groups of 8 by 5 km, streaks of 7 and
  4 km in them. The shader adds it up in three sizes, 1, 5 and 17 times as fine, with the usual smaller copies for the
  distance, so that streaks are torn everywhere and do not flicker. What exceeds a limit is cloud, and
  `ps2_cloud_ice_limit` counts through the whole map which limit covers as much of it as the briefing says. The places are
  bent by two waves first (`place`): with straight streaks, one saw them burst from one point like fireworks when looking
  along them. They go from west-north-west to east-south-east, away from where the sun stands in these missions. The lower a
  place is in the layer, the farther it lags behind, by ten times its height: these are the long threads of falling ice.
  Within 14 km the noise of the other clouds roughens them, as the finest dot of the map is 12 m long there and drawn out by
  the threads. Seen from its own height the layer would be a white wall, so it gets thinner with the distance. From straight
  below, the thickest streaks hold back a quarter of the light. Their colour is that of the mission's sun and sky (`ps2_light_ice`), as the game has
  none for clouds that it does not draw: golden in the evening, pale under the moon. Light that is bounced only a little
  aside, the glow around the sun, is the same wherever on the way it was bounced, so it is added at the end. These clouds are
  too thin to wet, shake or shade an aircraft and to throw a shadow. Compared with a recording of a modern flight game:
  soft streaks, up to 25 of 255 levels brighter than a blue sky. How the game's own layers are made to keep to their briefings
  is told above.
- **The search in mission 13** (Safe Return): one has to find airships that jam the radar, so the game shows no frames around
  them, and its weather is made for that. Its map of the clouds has nothing but three bands, right over the three ravines, and
  the wind is 0, so they stay there: 39 of the 158 airships hang under or in them, none above. The other 119 float over the
  plateau, before a haze that takes all of the light after 11.6 km. With the thinner haze that all missions have here
  (`scene_reach`), dark airships were lost before dark mountains, and a closed layer after the briefing hid half of them for
  good. So on this map (11, `RAVINES`)
  - the clouds stay where the game's map has them (`ps2_cloud_layer_read`), from 1300 m on, as a sheet of 400 m without
    towers (`flat`), so that one is through within seconds;
  - the haze is 0.4 times as long (`MIST`): a third is left after 6.7 km. That is what it takes for the land to fade as fast as in
    the original picture; by the numbers alone it would be 7.3 km. The contrast with the surroundings (`LOCAL`) counts less for
    such a mist, or it glowed beside dark ridges;
  - snow falls in showers, 1 to 4 km wide, from 2450 m to the ground (`snowing` in `cloud_body.glsl` and in `ps2_cloud.c`): where the map
    of the swells is high, in its fourth size, with edges that billows make uneven. They slant, and drift at 10 m/s by the mission's
    clock, so that the mission always begins with the same ones: clear at first, with showers from 5 km on. In a modern flight game
    rain far away is as broad and even, with soft edges; with finer threads in it, the gaps looked smeared.
    `cloud.frag` follows the snow along each line of sight in steps of 90 m and more, and adds it up in between the pieces of cloud, as
    they come. `cloud_way.frag` does the same, so that smoke and fire fade in it like everything else;
  - in a shower, flakes fly past (`snow_air` in `rain.glsl`), as many as it snows there. The game's own go on everywhere;
  - the sheet has a gap around each airship that hangs in it or right beside it (`ps2_cloud_gaps`): nothing up to 700 m, all
    of it from 1150 m on, with an uneven edge. Before, five were in the middle of the cloud, where nobody would ever find
    them; the few flat cards of the original hide none. They stand still, so each gap is made once, with the map. From
    below it is a bright opening with something dark in it.

  How many airships can be made out, wherever no mountain is in the way, calculated for 24 lines of sight to each and three heights:

  | | From 1 km | 2 km | 3 km |
  |---|---|---|---|
  | With the game's haze alone | 100 % | 100 % | 100 % |
  | A closed layer from 1380 m on | 56 % | 54 % | 53 % |
  | Without the gaps | 86 % | 72 % | 61 % |
  | As it is | 91 % | 76 % | 64 % |

  Each airship is worth 100 points and the mission needs 1300 within seven minutes. A model of a pilot, who sees only what is ahead, flies to
  the nearest airship in sight and otherwise searches, has 13 of them within 3:34 in half of the flights with the game's haze and
  within 3:53 with this weather, and in time in 97 and 94 of 100. With snow a third thicker it was 5:11 and 81. The gaps change
  nothing of that.

- **The weather** is one function of the game (`func_0019FFF0`) and goes by the number of the map, the byte at
  `0x29F377`. On 8 (Crowne Beach, mission 9) and 28 it draws 280 lines of rain around the camera, all in one command
  (`falling_rain`); they fade out between 0.8 and 1.0 times the height of the clouds, which is at +0xC4 of what
  `0x4104D4` points to. On 1 (the first mission) and 31 it is rain as well, but drawn as up to 90 small puffs, 20 to
  250 m ahead (`falling_flakes`): as many as the clouds are thick there, by their map, which drifts with the wind. The
  puffs fade out between 0.9 and 1.0 times the clouds' height. On 11 (Safe Return) and 20 the same puffs are snow and
  fall everywhere. All other maps are dry; the three with snow on the ground (3 The Northern Eye, 18 Breaking Arrows,
  23 Goose Hunt) have no clouds at all. With the camera held still, the puffs sink straight down by 0.84 m in each of
  the game's frames. In flight each is in another place in every picture, by 50 pixels and more: lined up on the
  water, 11 of 10,000 pixels of the sea flashed by more than 10 levels with the puffs, none without. With
  `scene_flight` both kinds of rain are left out, `ps2_cloud_game_rain` says by the same rule how hard it rains (but in the
  first mission never where the clouds that are drawn leave the sky open), and
  what is seen of it is drawn as below. The snow stays the game's (`snow_map`), and mission 13 has showers besides.
- **Clouds and the aircraft** (`scene_flight`, `gsreplay --flight`): `ps2_cloud_fly` looks up the same
  clouds as the shader, where the camera is and, without their finer parts, on 24 steps through the layer towards
  the sun. That gives how wet the glass is, how far the wind has pushed the water, and how much sun
  arrives. `glass.glsl` (in `light.frag`) places the drops by the direction they are seen in, in axes fixed
  to the aircraft, so they stay on the glass when the pilot looks around; the attitude is at `0x4CFF90` (x,
  y, z, 1, pitch, yaw, roll of the aircraft flown or watched), and the view matrix of the same frame gives
  the rest. How the water moves was measured in a player's own recording of a modern flight game, by
  following thousands of drops from picture to picture. Where rain hits, a mark is there at once. Most rest
  (`resting`): the larger they are, the longer, some for as long as it rains, and in between it patters for
  hundredths of a second. Many are so faint that they are hardly seen one by one, but with too few of the
  larger ones all of the glass seems to slide. The others creep away from a point 0.39 rad below the nose
  (`creeping`), at 0.243 times their distance to it to the power of 1.62 a second whatever the airspeed,
  neighbours nearly in step, on ways that rise near the nose and sink farther out (`way`). Seven of ten soak
  away within half a second, the others are gone at once; some instead begin as a point, gather water, and
  let go after one to three seconds. A few start near the nose and shoot across along the same ways at
  almost four times that pace (`shooting`), as a slim dark head with a line behind it or as a pale band. The
  rain comes in gusts (`gust`), and each drop asks for the one it fell in, so that nothing on the glass
  changes when the next comes. All of it trembles ten times a second, each drop on its own: without that it
  looks painted on. Beside the seat the wind tears off threads (`torn`). `keep` gives the outline, flat
  along the wind as the glass leans back; no two are alike in width, bend and how torn their edge is. Inside
  a cloud a drop is a grey flake with darker strokes, dark on one side and running out on the other (a small
  one has a dark spot), and some of the large ones are even, with a dark rim; in the sun it shows the
  picture upside down inside a dark edge, darkest away from the light. Drops need at least three parts of a
  cockpit in the picture (`scene_seat`). The game lights a cockpit
  at its corners, so `flight_shade` scales those colours. In all other views the water is on the lens of the
  camera (`lens.glsl`): it lies on the picture and hardly moves. This
  too was measured in a player's recording. A small drop is there at once, stays for a third of a second to a
  second, and fades. Inside it is a small, wide, upright view of the picture around it, wider towards its
  edge, with a dark crescent along its lower side and nothing else: so it hardly shows in an even cloud, and
  stands out at the edge of one. Some have two or three round parts, each with a view of its own. Large ones are
  jumbles of a few pieces with coloured edges; about half of them are blown outwards after 0.36 s. The lens is
  wet at once in a cloud, stays so for 1.2 s after it, and is dry 0.8 s later (`flight.lens`). A cloud of
  snow (`flight.snow`) wets neither the glass nor the lens.
  **Rain** below the clouds (`flight.shower`) was measured in the same way in another of the player's
  recordings. There are 250 to 300 threads in a picture, as many and as long at 400 km/h as at 1800, half of
  them a little paler and half a little darker than what is behind them. `rain_air` (`rain.glsl`, in
  `light.frag`) looks for them in rings around the way the drops come from, which is that of the flight and a
  little from above, as they fall at 9 m/s (`flight.toward`): up to 11 m away, 1.7 in a cubic metre, each 0.4 to
  1 m long. A thread shows what is behind it from a little nearer to that way, with the light of the whole
  picture mixed in. In a pause they hang in the air (`flight.held`). On the canopy rain leaves far fewer drops
  than spray, but up to six times as large (`plump`), with a sharp outline: through each there is a wide view of
  what is around it, the right way up, with a dark crescent along its lower side (`clear_drop`). On the
  windscreen, up to some 0.7 rad off that point below the nose (`ahead_`), they are three times as dense, 700 in
  a million pixels, but small, as the glass leans far back there 2.5 times as wide as high, and most are dark
  all over; nearly all of them creep, and are gone after half a second. Beside the seat half of them rest
  (`landed`), and a few shoot back at 1.1 rad a second, with a trail as wide as they are. From 0.9 rad off that
  point below the nose on, drops keep their pace instead of growing faster still (`EVEN`): so it is in that
  recording, and now for the spray too. On the lens there are some 20 drops in a million pixels, mostly 12 to 25
  pixels wide, each with a pale and a dark side and a rim of colours (`lens_two_sides`), and once or twice a
  second a gush of water of two to four lumps runs outwards for a quarter of a second: it bends what is behind
  it towards where it is thicker, so that it is seen upside down, out of focus and without a hard edge
  (`lens_film`). `tools/test_cloud.py` checks where it rains, and how glass and lens get wet and dry again.
  Towards the sun there are patches of light as well (`lens_light`), 52 to 88 pixels wide in a picture with
  1432 lines: eight-sided, always at the same places, none in the middle of the picture, a third of them with
  the colours of a thin film, and half as bright 23 degrees away from the sun. How strong they are follows the
  mission's sunlight (`0x2A2AF0`), so that a moon leaves next to none.
  `light.frag` also reads the picture of the clouds, to clear the haze only from what they leave to be seen,
  and in a cockpit it runs before the canopy glass is drawn, whose tint is no haze either.
- **Cameras** (`ps2_camera.c`, `ps2_hle_camera.c`): `func_0010CB80` fills one view of 0x440 bytes for each
  player in every frame and `func_0010D760` works out two cameras from it: +0xB0 for the world and the HUD,
  +0x270 for the cockpit or the own aircraft. A hook before that changes what the outside view adds to the
  aircraft (+0x30 offset, +0x50 boom, +0x60 turn) and where the look angle goes; a second one, before
  `func_001029E0` makes the matrices, bends both cameras for the pilot's head, the cockpit and the shaking. The
  game turned the outside camera by 6, 12 and 3 frames of pitch, yaw and roll, moved it by the throttle, and
  added a new random angle of up to 2.9 degrees in every frame while the controller rumbled (`func_00257360`,
  which now answers 0; the rumble itself stays). The new numbers were measured in recordings of a modern game of
  the series: the world, the aircraft or the cockpit, and the HUD were tracked separately from picture to
  picture, and the camera's place was solved from points on the aircraft. Outside, the camera keeps looking
  along the nose and is left behind by 0.183 degrees for each degree of turn, with 2.1 s to catch up (in a hard
  turn the aircraft sinks by 10 degrees); it rolls 0.066 s late. The degrees are those of the lens from the
  seat; outside the game's lens is longer (627.87 against 571.26, more in split screen) and the movements
  smaller by as much, so that they look the same. The aircraft sits at most 10.5 degrees below the middle; a few
  of the game's own settings, such as the F-4E's, were lower. A look to the side or at the target takes 0.245 s
  (time constant) instead of 0.125 s, except in the cockpit. From the seat the head gives way by up to 2.5
  degrees while the turn rate changes, out in 0.9 s and back in 0.9 s; the cockpit leans by up to 9 degrees and
  moves by up to 2.5 degrees to the side of a roll, while the HUD stays upright. The pilot also moves along the
  aircraft's axis, and the outside camera with the same rule nearer and further away, by what the thrust lever
  does (+0x240 of the pilot's data, 0.5 idle, less the air brake) and not by the change of speed: at full power
  the pilot goes 2.5 cm back and the aircraft 16 % ahead (time constant 0.34 s, twice); while the afterburner
  burns (the game's event 1) both move to a place of their own, the pilot 2.1 cm further forward than at rest,
  the camera 10 % closer, there in 4.5 s and back in 2.2 s. In five stretches of the recordings from the cockpit
  this rule gives the size of the HUD's frame to within 0.3 to 0.7 %, in four from outside the distance to
  within 1 to 5 % (measured in steps of 2.5 %). The brake throws the pilot 2.8 cm forward; that rests on two
  short moments, which the rule meets only roughly, and the 18 % by which the outside camera then comes closer
  are taken over from there. The game draws its cockpits ten times as large as they are, with the HUD's frame 24
  to 45 units away. Clouds shake at 9 to 10 Hz, mostly sideways, the cockpit twice as much as the world, a thin
  veil nearly as much as a thick cloud; an explosion shakes up and down at 7.5 Hz for 0.4 s when its wave
  arrives, up to 2.5 km away; passing the speed of sound shakes a little for two seconds. The cannon, launches,
  the afterburner, the air brake, hard turns and top speed do not. No recording shows a hit, a stall, wheels on
  the ground or the far blasts of missions 6 and 9: those use the game's own events (`func_002576C8`) with
  smooth shaking of the same kind. Recordings without a cockpit show straight flight only, so that view moves
  like the cockpit's. The special views (events 0x14, 0x19, 0x1B, end of the mission) are left alone, but for that of
  an aircraft that is lost (kind 4, its time at +0x430, its direction at +0x434). It begins 590 m away and stays behind,
  and the replay's (kind 0x1A, worked out elsewhere) looks down from 640 m: too far to see a wreck.
  `ps2_camera_lost` begins at 40 m, or at 65 m after a steep dive, whose fire would reach the camera, and after a second
  moves out to 115 m, then slowly around and higher; `lost` takes it over what the land has in between, and while the
  aircraft still falls to 75 m and aside, out of its smoke. With **Aircraft break apart** off it is the game's.
  `tools/test_camera.py` checks all of it on made-up flights.
- **Modern sound effects** (`[audio] modern_sound`, `ps2_sfx.c`): recordings (`runtime/sounds`, read by
  `ps2_sfx_load.c` on its own thread) stand in for waveforms of the game, voice by voice. The table
  `stand_in` knows a waveform by a hash of its first 256 bytes (`PS2_SPU2_TRACE=1` prints it at each key-on)
  and holds the pitch at which the recording plays unchanged; volume, side, pitch and envelope stay the
  game's. A replaced voice still runs through its own waveform, silently, so that the game sees it end as
  always. The game numbers its sounds by bank and tone (at +12 and +24 of a key-on). Bank 10 has the
  effects; a weapon has three tones there, for the view without a cockpit, the cockpit and the view from
  outside, with pitches or even waveforms of their own. Banks 1 to 9 and 12 are engines, one for each group
  of aircraft: tones 0 to 3 are loops that the game blends by throttle (idle, body, roar, afterburner), 8 is
  what is heard of it in the seat. Each bank has its own waveforms, so the player's engine goes by bank and
  tone, always on voices 0 to 4; bank 12, the F-117, has no afterburner and the roar in its place. Thrust
  and view are read from how the loops are blended. Speed and load come from the aircraft's place at
  `0x4CFF90` once a field, clouds from `ps2_cloud_fly`. `AA93399C` is an aircraft that explodes within 800
  m, `B6D343B3` one farther away (shells use it three octaves lower, which stays); `DEFEA05C` is a bullet
  that hits; `8CD72039`, which swells for three seconds, is an aircraft passing close. `215E516A` is every
  light missile, lower in the cockpit, and `A0E4F019` the same from outside; the QAAM shares both and is
  known by its tones (29 to 31). A heavy missile (XMAA, XLAA, LASM) has two sounds: `523AABF3` when it is
  let go, and 59 fields later, when its motor lights, that of the standard missile or, of several at once,
  the QAAM's. Each recording for it holds both, so the first sound plays it up to its silence and the second
  the rest (`missile`; `lights` finds the one that has fallen longest). A QAAM does not fall: its flame
  shows three fields after its only sound begins, so the two parts follow that closely (`LEAVES`).
  `E5339EA4` and `1E7355FB` are bombs leaving their rack, `325BFF2C` the explosion, `17E4387F` a second
  layer within 200 m, which is silenced. The game has one explosion for bombs. Whether it is on land comes
  from the lists in which sounds with a place wait for their turn (`snd_kind` in `ps2_hle_ac4.c`; the table
  at `0x34E640` holds the tones of each kind for three distances), the usual pitch of what has no place,
  such as a launch, from the key-on itself (`snd_usual_pitch`); `ps2_sfx_about` passes both on, and
  `PS2_SPU2_TRACE=1` prints them. For a sound with a place the pitch in the key-on does not hold: in the
  same call the game sets the waveform's own, a semitone lower for every 260 metres (`func_00219330`,
  `func_0021A0F0`). A bomb that is near would play an octave too high, so a fifth of that is kept
  (`ps2_sfx_play`). It turns no bomb down for being far away, though it knows how far each is (`+0x70` of the
  entry in those lists; 30,000 units, six kilometres, is the most). So a bomb on land has its crack up to
  `CRACKS` metres; from `THUMPS` metres on `bomb-far-*` thumps in its place, half as loud at twice the way. The
  bombers of the first mission drop two a second, the first five kilometres and the rest 1.7 to 2.5 from a
  player who flies with them. With the crack that was heard as a gun; with a long roll for each they ran
  together into one rumble, so each swells within a tenth of a second and dies away quickly. Shots of one kind within 60 ms, a salvo, are turned down so that they add up to one
  launch. The spray in a cloud follows how dense it is there, and lies mostly in the difference between left
  and right. In a cloud of snow the pilot alone hears `loop-snow` instead, as loud as the spray: in a player's
  recording of a modern flight game such clouds sound like a rush of air in the cockpit, with the colour of
  the spray but none of its knocks, and like nothing from outside. Rain below the clouds has two sounds, as in such
  a recording: in the cockpit `loop-patter`, dull single drops with little above 2 kHz, about 2 dB below the
  spray, and in all other views `loop-shower`, an even rush with much more above it. The drops knock around
  1 kHz; below and above that `make_sounds.py` holds them back (`drops`), or they sound hollow or crackle.
  The speed changes neither sound. Rain is as loud as it gets from five eighths of the most on, and a quarter of
  it two thirds as loud, or music and radio would cover the light rain of the first mission. Two things are not
  the game's: the player's engine is brought to a loudness that depends on the thrust alone (`COAST`, `THRUST`;
  `loudness` weighs the recordings as the ear does, so that any set of them comes out alike, and
  `[audio] engine_volume` scales it), and the engines of
  other aircraft are turned down (`BESIDE`), as the game plays ten of them at once in formation. Several
  explosions at once are turned down together by a limiter that knows the whole stretch (`limit`), instead
  of bending their bass. The cannon is three recordings joined on one beat (`cannon`): one of its starts, a
  loop while the voice sounds and the fade; the shortest burst holds for about a fifth of a second; its
  shots fall every `BEAT` frames, which the loop's length must be a multiple of. At full power the engine
  would cover it, so it leaves a quarter of its loudness to the cannon while that fires (`ASIDE`). Bullets
  that hit (`strike`): the game takes 3 dB off them for every 100 m and plays them faster the closer they are,
  while the own cannon stays as loud, so that from 500 m on nothing was heard of a hit and nearby only a
  tick. While the own cannon fires, a hit is as loud as the cannon asks for at 400 m (`STRIKES`; the recordings are
  12 dB louder than the cannon between 2.6 and 12 kHz) and loses 3.3 dB each time the distance doubles; it is
  played as recorded. The game reports up to 15 a second; each is heard, but one that follows closely on
  another is quieter, so that together they stay as loud. Bullets of others are played 2.3 times as loud as
  the game asks (`STRIKE`). The loader cuts each file to the length in its `fact` chunk, as the last packed
  block is filled up with silence that a loop would play. The balance of each sound (`POWER`, `BANG` and so
  on in `make_sounds.py`) was set from octave levels measured in a player's own recording of a modern flight
  game; no sound was taken from it. The files hold a quarter of the loudness to leave room for peaks.
  `tools/make_sounds.py` cuts them, `tools/test_sfx.py` checks the player and the set. The waveforms were
  named in the first mission.
- **Explosions and smoke** (`scene_effects`, `gsreplay --effects`): sprites with clamped textures at
  depth 1B (`tested_only`) after the solid scene. `gs.frag` redraws them as its `KIND` says: 2 dark smoke, 3 trail,
  4 fire. `scene_depth.frag` copies the depth first, so that they can thin out in front of things.
  1B is "only what is nearer", without writing. The game sets that once, but what gleams on a model of its own accord is
  drawn with "nearer or as near" (1A), which then goes for all that follows. In mission 7 the solar panels do that: as soon
  as one was in view, all flames, fire, smoke and hot air were those of the original. Both count now, but not such a gleam.
- **Afterburners** (`scene_effects`, `ps2_flame.c`, `flame.vert`, `flame.frag`): the game shows one as a glowing
  disc in the nozzle and soft sprites in a row behind it, seven for most aircraft, all facing the camera. They are left
  out, and a cone is drawn instead, right after the disc's draw. The game keeps a record of each engine of the
  players' (`func_001E43D8` fills it, `func_001E45C8` moves it on, `func_001E4798` draws it): 64 bytes from +0x22C30 of
  what `0x4106B4` points to, eight at most, and at +0x200 of them a bit for each in use. It holds the place, the turn, how
  strong the glow is, how strong the flame was in the last four steps, and the type of the aircraft, for which a table
  (`0x2B8530`) has the length, the width and how solid it is. `ps2_flame_read` takes them together with the camera, so
  the flame no longer depends on its sprites: the game leaves out every sprite whose middle is not in the picture, also
  when half of it still would be. `ps2_flame_sprite` tells which sprites are an engine's, and these are taken out.
  Memory may be read while the game is between its camera and its aircraft, and then the engines are a step off: of the last
  readings, the one that most sprites fit is taken (`flame_prepare`). As the game
  shows no flames in some views, one is drawn only if its sprites were there the last time they had to be (`shown`). If
  the picture has none of its sprites, it is drawn after the last effect behind it, or right after the solid scene
  (`flame_place`, `flames_alone`). For each pixel `flame.frag` finds where the
  line of sight enters and leaves it, and adds up the light on the way, first in the nozzle, then behind it: soft and
  blue towards its edge, and fainter and fainter over 7.6 radii behind the nozzle. The cone is as dense from every
  side, but not lengthwise. Seen from straight behind, all of that light would lie on one spot, a pink ball in the
  nozzle; so whoever looks along it looks through it, at what burns deep inside (`burner`): a ring of flames that
  flicker outwards, uneven, with a dark middle and blue around it. From the side a few soft dark spots lie along the
  axis; from behind they would be rings, so there they fade. `ps2_flame_box` has to reach as far as the flame, or its
  tail ends in a straight edge. Where the
  nozzle ends and how wide it is differs between aircraft, and it opens with the afterburner, so it is measured in
  every picture that has all of it from the last ring of the aircraft's corners around the flame (`ps2_flame_nozzle`), and
  remembered by the aircraft's type for when it is far away or only partly in the picture. The game puts all of the
  sprites there at once; the flame grows in 0.35 s and dies down in 0.3 s.
  The F-22 and the F-15S/MTD have flat nozzles, a box between two flaps, which has no such ring. `ps2_flame_flat` looks
  for one first, in the aircraft's triangles: up is where the nearest wall is, as far behind the disc as that is wide,
  and in planes beside the axis it then measures how far the walls are apart and how far back the flaps reach, in the
  middle and near the sides, as those of the F-22 are pointed. It is a round one if it is nearly as high as wide, or if
  there is no flap near its sides. The disc says little about the size, as it is up to a third smaller from the side. Of
  the 19 aircraft with an afterburner exactly these two come out flat. `flame.frag` gets the shape in one number
  (`flame_shape`) and scales what is across the axis by the height, so that the same cone holds a sheet; its outline goes
  over from a box to an oval (`boxed`). In the nozzle the line of sight is cut off at the walls, at the far end and at the
  edges of the flaps, so that no light falls on the outside of those. What burns at the far end is round there too, with
  streaks outwards, and whoever looks at a wall sees a gleam of it. Behind it soft clouds drift along the sheet instead of
  the dark spots, over ten halves of its width. If a nozzle cannot be measured in a picture, its wide side is that towards
  the other engine. `tools/test_flame.py` checks reading the records, telling the sprites and measuring the nozzles.
  The hot air (`hot_air`, up to 24 patches of the picture copied onto itself, shifted by less than one of the
  game's pixels, 1.6 % lighter, through a mask of wavy lines) is left out. In the outside view the nearest
  patches cover the wings and the sea around them, and a patch may be half a pixel wider than its mask, so that a
  thin light line flashed there. The masks themselves are still drawn, as they go into the target's alpha.
- **Aircraft** (`scene_aircraft`, `gsreplay --aircraft`): AC4 lights solid objects at their corners
  and sends only the colours: ambient (`0x2A2B30`) + sun (`0x2A2AF0`) + a second light (`0x2A2B00`,
  direction `0x2A2A70`), 128 = the paint as it is. `ps2_craft.c` works out again from the triangles
  which way each corner faces. A detailed aircraft is drawn part by part, each followed by the same
  triangles with a 128x128 picture of a dim sun, added by the paint's alpha; where that is looked up
  is the artists' own direction (s = 0.5 + 0.5 east, t = 0.5 - 0.5 north), so it is used instead and
  that second pass is left out. `gs.frag` (`KIND` 5 and 6) then lights every pixel: sun with a
  2048x2048 shadow map around the nearest object, light from the sky and from the ground, reflections
  as strong as the paint's alpha, which holds panel lines and rivets. Cockpits seen from the seat and
  models in menus keep the game's light, and it returns far off. A solid draw is known by its state (`craft_solid`);
  while blending is off, the blend factors are only what an earlier draw has left there, and not the same in every
  mission. `tools/test_craft.py` checks the
  directions and the shadow map on made-up bodies.
- **Aircraft that are shot down** (`scene_wrecks`, `ps2_model.c`, `ps2_wreck.c`, `wreck.glsl`, `puff.vert`, `puff.frag`,
  `oil.glsl`; with modern lighting): AC4 takes an aircraft away in the moment a missile hits it, or lets it fall in
  one piece. Here its own model breaks apart.
  What reaches the GS has been cut at the edges of the picture and rounded, so the models are taken from what VU1 is
  given. Its two programs for them read the same data, in quadwords: 0 to 3 the matrix that puts a corner on the
  screen, 8 to 10 the model's axes in the world, 22 the GIF tag, 23 the number of corners, and from 32 on four for each
  corner (S and T in 4.12, colour, place, normal in 4.12). `ps2_model_strip_begin` notes each strip before it runs,
  together with the draw that shows it, and with that its texture.
  The game's objects lie one after the other, 0xA0 bytes each (pointer at `0x2A1F70`): place, angles (+0x10), speed for
  each step (+0x20), state (+0x4C, bit 24: in use; +0x54, bit 17: shot down and falling), hit points (+0x5E), type
  (+0x69) and kind (+0x6A: 0 flown by a player, 1 another aircraft). A model belongs to the object at whose place it is
  drawn. While one flies, its models are put together and kept (`note`). When its hit points are gone, `begin` makes a
  wreck of them. `measure` finds the wings and the fuselage from the shape alone, and `plan` chooses up to seven cuts
  through wings, fin, tail or nose; the largest hit comes at once, the others within seconds. `carve` lays each cut
  through the triangles, finds what hangs together beyond it, and gives every triangle to its piece. Those a cut runs
  through belong to both pieces, and for each pixel `wreck.glsl` leaves out what is on the other side of a ragged line
  (`tear`, the same in both places). It is made of steps, as skin tears along its rivets, and winds over some metres
  (`bend`): without that, a wing looks cut with scissors from afar. `dress` puts ribs, spars, pipes and bent skin into
  the tears; the shader adds holes, soot and embers. These are laid on from the sides the skin faces, up to three at
  once (`wreck_skin`): from a single slanted side they ran around a thick fuselage as rings.
  The body stays with the game's own object as long as that falls, as its camera, marks and last explosion do. After
  that, and all the time for the other pieces, the wreck moves by itself: speed, spin, the push of the air on its
  largest side. Time is the scene's clock at `0x4D15E0`, one for each step of the game: it stands still in a pause and
  goes back for another try, for the replay, and with each round of that. (The mission's own clock stops for good when
  the mission is over.) Chance depends only on the object and its place, so that a replay shows the same wreck. While
  the memory is read, that clock may be a step ahead of the aircraft or behind them, so `ps2_wreck_read` counts how far
  they have come. In a replay the hit points are those of the end; there the bits for falling and in use tell. An aircraft
  that is falling when a round of the replay begins has not been seen whole; it is shown whole for five readings and then
  breaks apart (`UNSEEN`). One that is slower than 30 m/s and less than 40 m up is parked or on a ship, and
  stays in one piece (`flies`).
  The pieces are drawn after the last solid thing of the scene, and what the game still draws of the aircraft is left
  out. Fire, smoke, oil and sparks come just before the game's own sprites of smoke and fire. Two missions draw something
  in the sky just like those sprites, before sea, land and aircraft: 18 its meteors, 14 a glow. So a sprite counts only
  once something solid has been drawn (`light_solid`), or fire and smoke lie beneath the whole scene. A ball of fire or
  smoke is a body whose folds, from 3D noise, are fixed to it; `puff.frag` finds where the line of sight goes in and
  out. What trails behind a piece cools from outside, and its lumps before the cracks between them.
  The explosion itself (`fireball`) is made of 33 such balls in five rings: a few large ones in the middle, ever more
  and smaller ones further out, which cool sooner. They are thrown out, all but there after 0.2 s, and reach some three
  lengths of a fighter across. Their lumps are white where they are thick, orange and red towards the dark gaps between
  them (`fire`), and as they cool the gaps grow, until after some two seconds black smoke is left. In the first moment
  18 flames shoot out on all sides and light up the air (`flash`), and burning fragments fly off with a thin dark trail
  each (`brand`). Close to the eye smoke is thinned out: from inside it would be a flat colour with hard edges. Fire
  that is thinned out looks like coloured glass; it is torn open along its folds instead (`torn`), until none is left.
  Flames at the tears are made of the same cells, drawn out by the wind and torn into shreds towards their tips. A flame is
  flat and turns its broad side to the camera, so one that comes straight at it would be seen as rings around the point it
  comes from: close by it fades the more one looks along it (`askew`).
  In a trail each one is drawn out until the next: by the way the tear moves on without it, spin included (`aside`), and
  by the way it still goes until the air has stopped it (`along`). Without the first, the trail of a wing that spins
  fast is a row of ovals; without both, one behind an aircraft at three times the speed of sound has gaps. It ends where
  the tear is, not half of its length ahead. For the same reason each step first moves what is in the air, then the
  pieces, and only then new things come from them: the other way round, smoke began 16 m ahead of the fastest. A small
  trail leaves from the same two places of its tear. Those may lie on what another cut takes away later, so
  `share_edges` finds the piece that has each place of an edge. A trail winds a little (`winding`) and widens, and as it
  does it thins out, gets grey, and falls apart. How dense it is at its beginning decides how it looks: with an optical
  depth of 14, as at first, the faintest rag of its edge was black, and it looked like a rope; 5 is smoke. What leaves
  in the first tenths of a second burns together with the ball of fire, before which it would stand like a black hole.
  One tear has the great fire (`fire` = 1). Its trail grows to some 27 m across behind a fighter and lasts up to 5.4 s,
  so that a falling aircraft can be followed from miles away. It leaves from all of the tear, from a wide one as up to
  four trails side by side: single puffs from places taken at random flew beside it as dark ovals. It burns until the
  wreck is down (`burns`), and it stays with the body (`great_fire`): the next cut often takes most of the first tear
  along, and then the smoke came from the tail, far above what fell. Every other puff of a trail lives 1.1 s only
  (`brief`); by then the trail is so wide that those before and behind stand in for it, which saves up to a third of the
  drawn area. Whoever flies behind a wreck looks along its trail and would see nothing else: puffs seen along
  their length are thinner there, and `ps2_wreck_puffs` adds up how much of its own smoke lies before a wreck, more than
  25 m before it, and thins that until it hides a third at most. From ahead, from the side and for everything else behind
  it the trail stays as black as it is.
  Clouds hide it like the game's own smoke and fire (`clouds_before`, see Clouds).
  None is drawn thinner than two pixels, and folds finer than a pixel give way to their mean, or a trail far away falls
  apart into dots. Oil runs from the tears and holes and off the rear edges of wings and tail (`rear_of`), where no
  smoke hides it: bunches of a few broad strands, more thin ones and some like a hair, up to 28 m long on a fighter
  (`new_bunch`). It comes in spurts, and no strand is even: where there is more of it, it gathers into a knot, where
  there is less, it gets ever thinner until it tears (`thick_at`), so within half a second a strand is a row of dashes and
  then drops. A single chain of links with a wave in it, as it was before, looked like tentacles from behind. The air
  holds oil back by so much more than the piece it runs from (`tick_oil`): that is slowed too, and a light one was
  overtaken by its own oil. Half of what draws a strand out acts at once, or it would stand out sideways first; so does
  most of the turning of a wing that spins, whose oil flew in rings 50 m wide. A jerk tears it, or all strands of a piece
  that breaks off have the same sharp bend. From more than 35 m away it is drawn broader than it is, 2.7 times at
  140 m, or it would be lost there. Each piece that holds together is one cord: its links meet on the line that halves the
  angle between them (`cord`), and all of it is drawn before or behind a flame, which else cuts it in two. Close by
  each link is up to four, no two as thick. It begins at the piece its place belongs to by now (`root_of`): one that is
  still part of another has no place of its own yet. Chance has numbers of its own for the oil, so that a change to it
  does not change how an aircraft breaks. Whoever flies through oil, or past an aircraft that breaks apart at up to
  55 m, has it on the lens: it holds on for a second or two, then the wind blows it off as streaks, ever faster. Sparks
  and drops are drawn out by how fast they pass the camera (`watch`), sparks by no more than a sixteenth of how far away
  they are, or one right before the eye is a beam.
  A spark is light (`spark`): as on film, `1 - exp(-light)` of each colour is added to what is behind it, so it is yellow
  or white in the middle and red at its edge, orange before a dark sea and pale before a bright cloud. That takes a factor
  for each colour, which the shader hands over as a second output; with a single one a yellow spark darkened a white
  fire. Within 20 m it goes out of focus (`put_spark`): the same light is spread over more, until it is a faint disc.
  Where an aircraft comes down, 150 more of them fly out ahead of its fire. The clock may be a step ahead of the camera,
  so its speed is smoothed. Where the camera jumps, it is taken to go with the nearest wreck until two pictures in a
  row say the same: else all streaks point one way, as long as the jump.
  The game's own explosion of such an aircraft is left out (`ps2_hle_wreck.c`): its ball of fire hid the wreck in the
  moment it broke apart. Explosions lie in a pool of 64, 0x40 bytes each (pointer at `0x4106B4`, 0x30700 bytes on;
  0x1000 after the first of them a bit for each in use): place, age in steps (+0x20), kind (+0x28) and a random number
  (+0x2C). Kinds 0x80 to 0x83 are those of aircraft, with 0x40 for burning fragments that fly off; these lie in a second
  pool (0x31710, 0x1B0 bytes each). `func_001F09C8` fills an explosion, `func_001F13D0` and `func_001F3D38` put it and
  its fragments on the list of what is drawn; only these two are skipped. Whether an aircraft breaks apart is known a
  step or two after the explosion of a missile begins, since that comes before the hit points are taken off: until then
  nothing is drawn (`ps2_wreck_takes`). If the aircraft survives, if its shape was never seen, on the ground, on ships
  and with the setting off, the game's explosion is drawn as ever. Where the game explodes once more at
  a wreck, the wreck does too, and what was still to come off comes off (`burst_again`). The sounds, the points and the
  shake of the camera stay the game's.
  The game draws a column of dark smoke behind some of the aircraft that fall, and behind a player's own: bit 1 of the
  halfword at +0x56 of the object says which, and `func_0018AC00` adds to it once a step. Seen from behind it is a grey
  ball that hides the wreck and its oil, so it is left out too, for aircraft that break apart and only for those
  (`ps2_wreck_torn`).
  Where a piece comes down (`comes_down`), `ps2_land_at` tells what is there. The body explodes once more (`fireball`,
  all of it upwards), and what is thrown up hangs on its size: on water one tall spire, a crown of spikes, sheets that burst
  into drops, and spray (`water_up`), and after 1.7 s, when the water closes over it, a last heap (`water_back`); on land
  columns, spikes and a skirt of dust that rolls on the way the aircraft came (`earth_up`). Close to the camera `puff.frag`
  tears each drop of water with five layers of noise, or it would be a chequered square. They are the puffs, flames and
  drops of the fire, with what they are made of in bits 25 and 26 of their number; dust has the ground's colour, a little
  greyer. Foam is drawn by the sea (`sea_wound`), from up to 16 places at the end of its uniform block: a web of threads
  that is drawn outwards, for 8.5 s, and 6.5 s for what is torn off. The web only says how much foam there is: `sea_torn`
  tears it like a whitecap, the thickest of it is as white as those, and the rest is bubbles in the water, which have some
  of its colour. On land it burns under a column of smoke, 30 s with the
  last of that. The game's own explosion there (kinds 0xB5 and 0xB6), its splash (`func_00196760`) and its ring of dust
  (`func_001FC6C0`) are left out where such an aircraft comes down, and only there.
  The game tests the tip of the nose: what has flown into the ground stops with its middle 1.7 to 14.7 m above it, the
  steeper the higher (`in_ground`), while one that was shot down before falls on. In a replay the last step is as short as
  what was left of the way, and only some steps later the aircraft is gone; so its speed is kept for a second (`flew`).
  The game has no sound for any of this but for the player's own crash, so `ps2_wreck_heard` tells `ps2_sfx.c` which can be
  heard by now: at 1050 m/s, three times the speed of sound, as the game does with its explosions.
  A wreck lasts 32 seconds, or until 4 seconds after the last of its pieces is down, which from high up is later: the game
  takes its own aircraft away sooner, and wrecks ended in the air.
  Where it had to make room for another one, the aircraft stays hidden and without that smoke: it does not get whole again.
  Up to 8 wrecks of 8 pieces are kept. One whose body is down makes room first, then the oldest. There are places for 8192
  puffs, and a new one takes a free place; eight wrecks at one time need 5600. With six bombers shot down at once, or with
  the camera in the middle of the fire, a fast graphics card of 2020 needs up to 3 ms more for a picture at 4x.
  `tools/test_wreck.py` checks reading the game's objects and explosions, the clock, the cuts, the fireball, the trails, the
  sparks, the replay, and what is left out of the game's own, on made-up aircraft.

Debug switches added: `PS2_SNAP_AT=<field>` (state snapshot at a field), `PS2_TRACE_DMA4`,
`PS2_TRACE_MC`, `PS2_IPU_STATS`, `PS2_TRACE_AT_FIELD=<field,...>` (draw trace of the frame
presented at those fields, now with fog and STQ), `PS2_SKIP_DRAWS=<i,...>` and
`PS2_SKIP_KEY=<blend hex>[:<frag flags hex>]` (drop draws from the replayed list),
`PS2_DUMP_TEX_IDX=<n>` (write each texture decoded into Vulkan slot n, with its TEX0/CLUT),
`PS2_PAD_STICK=from-to:LY=0,...` (hold an analog axis on port 0 for a field range),
`PS2_SHOT_FROM=<present>` (first screenshot for `PS2_SHOT_EVERY`),
`PS2_TRACE_TRX_RANGE=lo:hi` (log host->local transfers by destination address),
`PS2_VU_WATCH_VF=16,20,...` (extra VF registers for `PS2_VU_WATCH`, which needs `PS2_CENSUS=1`),
`PS2_SKIP_KEY=blend:flags:texrt`,
`PS2_TRACE_STALE=1` (thumbnail every presented picture on the GPU and log one that repeats a
picture shown 2-96 presents earlier), `PS2_TRACE_REPEAT=1` (log a field whose vertex stream
equals an earlier field's), `PS2_TRACE_RT_MISS=1` (log draws that address a render target
but fall back to VRAM), `PS2_TRACE_VERTS=<draw>` (every vertex of that draw in a
`PS2_TRACE_FRAME` trace), `PS2_TRACE_TRXREGS=1` (BITBLTBUF/TRXPOS/TRXREG/TRXDIR writes),
`PS2_TRACE_TEXCACHE=<n>` (hook on AC4's terrain texture cache sub_0013B2F8: slot
counter and entries before/after n calls), TEX1 and MIPTBP1 in `PS2_TRACE_GSREGS`,
and `PS2_TRACE_GSREGS=<n>` with `PS2_GS_STATE_MEMO=0` (every distinct GS draw state of the
n-th field). `gsreplay` now writes the `PS2_VU_CENSUS` program dump on exit, so
`tools/vurecomp` can be fed from a capture (`--capture-at FIELD --capture-level dma`).

## VU1 microprograms

The build runs `tools/vurecomp --image generated/ps2_image.bin`, which finds the MPG packets in
the game's memory image and writes each microprogram as C to `<build>/vu1/ps2_vu1_progs.inc`.
`ps2_vu.c` includes it and runs a program when the resident micro memory matches its signature (a
hash; the file holds no raw microcode); anything else is interpreted. The exit log says how many
runs were compiled and how many interpreted. `PS2_VU_RECOMP=0` interprets everything,
`PS2_VU_VERIFY=1` runs both and logs any difference, `-DPS2_VU1_RECOMP=OFF` leaves it out.

Issue #9 is why it matters. The graphics machine runs on the EE thread, so a frame's game code,
VU1, GS and texture work must fit in one 16.7 ms field. When it does not, the game waits for the
next blank and runs in slow motion, while the field clock, the presented FPS and the audio stay
normal. Over Mission 01's island, the HUD-only view took about 10 ms of that on a Ryzen 9 9950X3D,
the cockpit 14 and the chase view 15: they draw the aircraft or cockpit model as well (about twice
the VU1 instructions). They now take about 9 and 10. `PS2_GAME_TIMINGS=<csv>` measures this
(`work_ms` per game frame; `fields` above 1 is a frame that missed a blank).

## Status

Verified start to finish: boot, memory card detection, opening FMV, title, menus, story movie
with sound, Mission 01 briefing, and Mission 01 in flight with HUD, radio, music, voices and
sound effects at full speed -- cockpit, HUD-only and external views, with the player's and
the wingmen's aircraft textured and self-shadowed -- at native resolution and at internal
resolution 6. Saving (pre-mission menu) and loading (title menu) are verified. Left at the title,
the game cycles its DEMONSTRATION flights, recorded in later missions (snowy mountains with a radar
dome, an F-14 in cloud, a bridge, a low pass between a city's towers, the cockpit view, a bomb
camera over a base); ten minutes of them rendered correctly. Not yet played: later missions.

`PS2_ASYNC_GFX=1` (graphics machine on its own thread) was re-tested after the VU pair fix:
Mission 01 flight at full speed, 1,470 consecutive fields and 1,000 fields sampled every 6th
over 6,000, checked for single-frame outliers against their neighbours, showed none of the
stray triangles seen before, which were most likely that bug. `PS2_TRAP_VU1_EE=1` (leaves
VU1's memory unmapped for the EE and logs every access) found no EE access to VU1 memory from
boot through flight, and the interrupt status the graphics thread raises VIF interrupts into is
now updated atomically. AC4 still defaults to synchronous: the EE thread holds full speed at
6x on a current CPU, and async is the thing to try on a slower one.
