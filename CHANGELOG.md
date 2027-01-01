# Change history

## Unreleased

- The modern look described below is on by default, with clouds at High. Each part can be switched
  off in **F4 > Post-processing**; without **Modern lighting** the picture is that of the original
  game. A settings file that already names an option keeps its value. Only the first mission has been played
  with it; the opening, the demonstration flights and short flights in all 18 missions and on all maps for two players
  were looked at.
- New option **F4 > Post-processing > Modern lighting** (`[postfx] scene_lighting`): waves and ripples
  that move and mirror the sky on the sea, thinner haze, contact shadows, glow around bright areas and
  deeper contrast. It is applied to the 3D scene before the HUD is drawn.
  With it off, six captured scenes replay byte for byte as before.
- With modern lighting, sea and land reach to the horizon. The original draws its map only up to 12 km
  ahead, so islands popped up there. The rest of the map is now read from the game's memory and drawn behind
  it, and far away all of it sinks into one haze that has the colours of the sky.
- With modern lighting, the whole scene stands in the light of the mission's sun. Slopes that face it are warm and
  bright, others lie in cooler shade, and mountains throw shadows. Clouds throw theirs on land and sea, torn like the
  clouds themselves, and they drift with them; the original has none in some missions, and faint ones in most. Haze
  glows around a low sun, and a sky that the original paints white all over gets darker away from the sun, which was
  lost in it. Clouds are whiter, with grey undersides. The purple cast of sky and sea is gone, clear water is a deeper
  blue, and light and dark are further apart. Every aircraft gets darker in the shadow of a cloud. Dark ones stay as
  bright as the original shows them, and the light from all around draws a thin bright line on their edges, so they still
  stand out over the sea. Nights are as dark as before.
- With modern lighting, the ground is no longer a blur when you fly low. The original has one dot for three metres of
  it. Now woods have trees with boughs and leaves that stand up from the ground, as far away as single trees can be
  seen: one hides the next, the sun shines on them, and they throw shade on each other and on the meadow beside them.
  They stand out above the top of a hill and hide what is behind them, but vehicles and buildings have a clearing around
  them, so that no target is lost in a wood.
  In missions 1, 6, 11, 13, 16 and 17, where woods are olive, rusty or nearly blue, they stand up as well.
  Fields stay clear, with rows of trees where the original paints a hedge. Bare land has folds and stones, rock walls have
  crags, snow has drifts, and towns have lanes and roofs between their streets. From high up nothing changes.
  Right above the ground, on a very low pass or after a crash, you see what it is made of: grass with blades that stand up,
  soil with stones, rock, snow, and paving with cracks on runways and in towns, whose roofs and streets have sharp edges.
  On a flat pass tufts, bushes and stones stand up from it, where its dots were pressed into long stripes, and the trees
  beside you are higher than you are. In the harbour town of mission 6, in Farbanti and in the towns of missions 1 and 16
  the houses that the original only has in its aerial photograph stand up, with walls, windows and roofs, as far as 3 km
  away: one hides the next, and they shade the streets. Towards the edge of a town there are fewer, and single farms stand
  in the country around it. Quays, piers, bridges and motorways stay clear.
  Buildings, ships and bunkers are no longer a blur from close by either: houses have windows with panes and frames, walls
  have slabs, joints and stains, and the doors of hangars and the beams of towers have clear edges.
- With modern lighting, the sea and the ground no longer tremble. The original rounds the corners of its
  ground to a sixteenth of a pixel, which showed at higher resolutions as flickering patterns on the sea and
  as hair-thin gaps between tiles. They are now put where they belong.
- With modern lighting, **Clouds** (`[postfx] scene_clouds`, 0 to 3) draws the game's clouds as volumes: lit by the
  mission's sun in its own cloud colours, and solid enough to fly into and out of. They are where the original's own
  map has them, and drift with its wind. The original draws them as flat pictures that fade away 2.5 km to 400 m
  before the aircraft and a few kilometres out; now they go on from right around it to the horizon, and tower up where
  they are thickest. They cover as much of the sky as the briefing of the mission says, which the original's do not: its
  clouds shrink or grow for that, and new ones come where it has too few. So the night over San Salvacion (mission 15) is
  nearly clear now, with 10 % instead of 69 %, and over Crowne Beach (mission 9) the sky is
  closed. A closed sky is as bright as the one that the original paints, brighter where it is thin and darker where it is
  thick, the ground below gets its light from all over the sky, and the star of the sun does not shine through. In
  missions 1, 2, 6, 9, 12, 15 and 18, and on two maps for two players, the clouds lie lower than in the original, where
  one fights: there they were up to 2 km above all aircraft. Missions 5, 7, 14, 16 and 17 have none in the original but
  those painted on the sky, and their briefings promise a few thin ones high up: now there are streaks of ice that one can
  fly up to, as many and as high as the briefing says. In missions 4, 6, 11, 12 and 15 the original's race along at 170 to
  1000 m/s; here no wind is stronger than 70 m/s. They stand still in a pause and are the same in the replay. Smoke, missile trails,
  explosions, afterburners and falling meteors in or behind a cloud are hidden by as much of it as lies in front of them.
  Mission 13, where one has to find airships that no frame shows, keeps the weather that was made for the search: low clouds
  over the three ravines only, with airships under and in them, and mist as thick as the original's, before which they stand out
  dark. Around an airship that hangs in the clouds these have a gap, so that none begins where nobody could find it. New
  there are snow showers that drift over the land: they hide what is behind them, and flakes fly past inside.
  **Modern explosions and smoke**
  (`scene_effects`) gives fire a white-hot core that cools to red, and lights smoke and missile trails. It also draws
  each afterburner as one slender flame that can be seen through, instead of a row of glowing discs; from straight
  behind one looks at the ring of flames that burns deep in the nozzle. It lights
  up, streams and goes out, and follows the nozzle as that opens and closes, up to the edge of the picture, where the
  original's vanishes all at once. The F-22 and the F-15S/MTD have
  flat nozzles: there the light goes from wall to wall, and the flame behind them is a flat sheet, as wide as
  the nozzle.
  The original's shimmer of hot air behind the engines is left out: at higher resolutions it blurred the
  flame, doubled the edges of the wings, and drew bands and flickering hair lines over the sea.
- With modern lighting, **Modern aircraft lighting** (`[postfx] scene_aircraft`)
  lights every pixel of an aircraft instead of its corners: smooth curves, reflections of the sky and
  the sun that follow panel lines and rivets, and shadows of its own wings and tail.
- With modern lighting, **Aircraft break apart** (`[postfx] scene_wrecks`): an aircraft that is shot down no longer
  vanishes in its explosion or falls in one piece. Its own model tears along ragged lines. A wing comes off at once,
  others, fins, the tail or the nose within seconds; they tumble away, burn at the tears, show ribs, spars and pipes
  there, and trail smoke. The wreck itself draws a wide black trail that can be seen from miles away, goes on until it
  is down and is lost in clouds. Sheets of skin fly around, and oil streams from the tears and off the rear edges of
  wings and tail in long threads that the air tears into dashes and drops. In place of the original's ball of fire and
  column of smoke, which hid all that, flames shoot out on all sides and swell into white and orange billows that turn
  red and black, with burning fragments that trail smoke. Sparks fly out too, yellow in the middle and red at the edge; right in
  front of the camera they are out of focus, as on film. Whoever flies through it gets oil on the lens, which the wind
  blows off in streaks after some seconds. This holds for all aircraft in the air, the own one too; those that stand on
  the ground or on a ship explode as they always did. A pause holds it still, and
  the replay shows the same wreck again. In split screen both players see the same one, and oil only on the lens that
  came near it. All other explosions, and all points, are those of the game.
- Where such an aircraft comes down, it explodes once more, and sparks fly ahead of its fire on all sides. In the sea
  it throws up a column of water, spikes and sheets that burst into drops, and spray that hangs in the air; then the
  water closes over it, and a ring of torn foam and threads of bubbles spreads and dissolves. On land earth and dust
  fly up in the colour of the ground, and the wreck burns on below a column of smoke. A wing or a tail that comes down
  makes a small one of these. Each has a sound, which arrives later the farther away it is. The original's flat white
  disc and its ring of dust are left out there; weapons keep them. It is the same for an aircraft that flies into the
  ground without having been hit.
- When your own aircraft is lost, the camera stays near it, 40 to 115 m away, and goes around it. The original's begins
  590 m away and leaves it behind; the replay looked down from 640 m, and now does as the flight.
- With modern lighting, sea, land, clouds and light no longer fall back to the original's picture in the last half
  second above the ground, when hardly any of the map is in view.
- The opening has all of this too: sea, sunlight, and clouds behind the aircraft where the original has them.
- With clouds drawn as volumes, they no longer get lighter or darker all at once when you turn towards the sun or away from it.
- With modern lighting, the sky and the sea no longer have a pale band beside dark cockpit frames, nor a rim around aircraft.
- The modern look is there in every mission. In missions 5, 6, 9, 10, 12 and 15 to 18 the map, and the sky with
  it, ends nearer than in the others, and there the picture stayed that of the original game. The sea and the land
  beyond the edge of the map were missing in missions 9, 10 and 11 even then. In missions 14 and 18, where something
  shines in the sky, contact shadows were missing, and sea, land and aircraft hid the fire and smoke of wrecks.
  In replays the lines at the bottom were too bright, and smoke, clouds and oil on the lens covered them.
- With modern lighting, the lines of replays and demonstration flights have a dark edge around their letters. They are
  only light, and could not be read before a cloud, snow or a fire.
- At higher internal resolutions, films no longer show a faint line at every sixteenth column (with **UI texture
  filtering** on).
- The log no longer names your Windows account: your own folder is written as `~` in it.
- Aircraft are lit pixel by pixel in every mission. In missions 2, 8, 12 and 16 none were, and in some others only
  a part of them.
- The sun's path on the sea goes on to the horizon. It ended in a hard edge where the original's map ends. Dark
  squares no longer lie on the water below the aircraft in missions without cloud shadows.
- Sea, clouds and distant land no longer jump for a single picture when the game is slow for a moment: they were drawn
  with the camera of the picture before or after.
- A fine line down the middle of the picture is gone. It was there at higher internal resolutions, in all versions,
  with and without the modern look.
- So are the lines at the left and at the top edge, and the one between the two pictures of a split screen, where what
  lies behind the cockpit or the ground close by showed through, and the few equal rows and columns of pixels all around.
- In split screen each player has the modern look, with sea, clouds, land and light, and rain on glass of their own.
  After a crash all of a player's half goes dark; treetops on far hills stayed bright.
- On a wide screen the picture of the hangar is the same from side to side. The fine pattern and the band of light
  that the menu lays over it covered only the 4:3 middle, so the sides were lighter and bluer.
- With clouds drawn as volumes, **Clouds act on the aircraft** (`[postfx] scene_flight`): inside a cloud
  everything around is an even grey; in the cockpit, rain comes in gusts and water gathers on the canopy: it
  patters, the many small drops sit trembling, the larger ones creep away from a point below the nose, faster
  the farther out they are, soak away or gather water until they let go, a few shoot across with a thin line
  behind them, and at the sides the wind tears them off as threads. Towards the sun they glow as soft discs; the
  glass clears soon after the cloud; and a cloud before the sun darkens the aircraft and its cockpit. Seen from
  outside, or without the cockpit, the water is on the lens of the camera: many small drops, each with a tiny
  wide picture of what is around it, and a few large ones that break the light into colours and are blown
  outwards, and towards the sun soft eight-sided patches of light. It is gone two seconds after the cloud. Where
  it snows (Safe Return, and the two-player game on its map) canopy and lens stay dry: snowflakes fall past, and
  the pilot hears a soft rush of air instead of the patter.
- With it, rain looks and sounds like rain. It falls where the original lets it fall: over Crowne Beach (mission
  9) everywhere below the clouds, in the first mission below the thick ones, and wherever else these two maps
  are flown. The original draws thin lines there, and in the first mission small dots, which over the dark sea
  looked like flashing specks. Now threads of water fly past, pale before the sea and dark before a bright
  cloud, a little brighter on one side than on the other. In the cockpit, hundreds of small dark drops creep
  outwards over the windscreen; above and beside the seat they are larger and as clear as glass, with a dark
  lower edge, half of them rest, and now and then one shoots back and leaves a band of water. In the other views
  there are a few large drops on the lens of the camera, and once or twice a second a gush of water runs over
  it. In the cockpit it patters; everywhere else there is a steady rush.
- New option **F4 > Quick > Modern sound effects** (`[audio] modern_sound`, on by default). The game's own
  effects are recorded at 8 to 22 kHz, and its engines are loops of one or two seconds. Recordings of real
  jets, propeller aircraft, explosions, rockets and guns now take their place one for one; the game still
  decides what sounds when, how loud and from which side. Explosions, launches and passing aircraft vary,
  far explosions differ from near ones, heavy missiles are heard twice, when they are let go and when their
  motor lights, bombs have a release of their own and go off differently on land (a crack, a push, falling
  earth; far away only a dull thump, quieter with the distance) and in the water (a column of water that
  takes three seconds to fall back), the turbine follows the throttle, the afterburner lights with a thump,
  the cannon starts a little differently each time, fires 27
  sharp rounds a second for as long as the trigger is held, and fades out within a quarter of a second, and
  bullets that hit a target tear into its metal, ring and now and then whine off, and are heard through the
  cannon as far as it reaches, for as long as they strike. All views and all 21 aircraft have them, and
  **Engine loudness** (`engine_volume`, 0 to 200 %) sets the own engine against the rest. New are wind that
  grows with speed and shakes in hard turns, a bang at the speed of sound, and inside a cloud spray rattling
  along the canopy, or in snow a rush of air. The mix follows modern flight games: a dark, even engine that
  gets quieter as the throttle closes, the rest of the formation in the background, and sharp weapons and
  explosions with deep bass on top. Several explosions at once no longer clip. The recordings are public domain
  (`runtime/sounds/README.md`). Off, the original mix is used unchanged. Checked in the first mission only;
  an effect of a later mission that is not known yet keeps the game's sound.
- The flight display is as small as that of a modern flight game, about three quarters of its former size, and
  leaves more of the picture free: speed, altitude, course and pitch ladder, points, time, weapons, warnings,
  the marks beside targets, the sights and the radio's captions. Each part keeps its place at the edge, in
  the middle or at its target. The radar, the map, the picture of the aircraft and all menus are as large as
  before. Its lines are equally thick in all directions and at all internal resolutions.
- Enemies are easy to see. The square around an aircraft and the hexagon around a target on the ground are clear lines in
  light green, or red when locked, with a soft dark edge, so that they stand out before clouds and snow too, and far away ones
  are nearly as bright as near ones. The original's fade to an eighth beyond 3.3 km. They lie over your own aircraft
  and the cockpit, and the ground before a target no longer hides their lower half; behind a mountain they are hidden as before.
- Over the solar panels of mission 7, afterburners, fire, smoke and the shimmer of hot air no longer fall back to the original's.
- Nobody on the radio falls silent any more. In missions 8 and 9 the first call never came to its end, and all others waited
  for it until the next pause.
- In widescreen the pause menu is whole. When it asks whether to quit, the letters CEL of CANCEL stood at the edge of
  the picture among the weapons, as did the right border of every box that opens from it, and the red bar at
  Captions and HUD was too wide for its box and beside it. At the base, a piece of the border was missing at the
  third weapon. This was so since widescreen came with 2.2.0-beta; in 4:3 nothing changes.
- The red TGT beside a target is whole. The original takes it three columns too far to the left out of
  its font, so that the last letter lost an arm and it read TG1.
- The cameras move like those of a modern flight game. Outside, the aircraft sinks and shows its back in a
  hard turn, so that there is more to see of where it goes, runs ahead of the camera at full power until the
  afterburner burns and the camera closes up, and comes closer when it brakes; a look around or at the
  target swings instead of jumping. In the cockpit the head gives way at the start and the end of a turn,
  and the cockpit leans in a roll while the HUD stays upright; full power presses the pilot back, the air
  brake throws the pilot forward, and while the afterburner burns the pilot sits a little further forward.
  The magnifier of the view without cockpit opens and closes smoothly. The picture no longer jumps about at
  random whenever the controller rumbles: clouds, explosions nearby (when their wave arrives), the speed of
  sound, a stall, hits and the ground shake it, each in its own way; the cannon, missile launches, the
  afterburner, the air brake and hard turns leave it alone. Tested in the first mission with all 21
  aircraft, in the tutorial and in split screen.
- The modern sea stays in the picture. Close to the water, or with the nose well down, the old sea
  came back for a moment, the tiles nearest to the aircraft lay on it as a dark patch, and all of the
  water grew darker or lighter as the nose moved. Near tiles are now recognised as well, a picture that
  shows too little ground to work out the camera from uses the game's own, and the water has the
  colour that the mission's artists gave it.
- Whitecaps are small torn flecks and threads of foam, in loose groups where waves meet in a gust. They change
  all the time, break apart and are gone after a few seconds, white in the sun and grey under a dull sky. Before,
  they were flat, even patches that slid along with the waves. Far away they fade instead of flashing.
- Land close to the aircraft is no longer black where the map uses a tile mirrored, as on the hill of
  the island in the first mission. This was so in all versions, with and without the modern look.
- The sun's halo is smooth from outside and without the cockpit too. It took its colours from the picture's
  haze there, which left hard rings and blots around the sun. This was so in all versions, with and
  without the modern look. With modern lighting its last fine rings are gone as well.
- Modern lighting in split screen: the left picture no longer has a bright strip at its right edge, and the
  right one is lit as well. Nor do clouds there have dark upright stripes at its right edge.
- Controllers: thrust and brakes (R1, L1) are on the triggers by default and follow how far they are
  pressed, as with the console's pressure-sensitive buttons; the rudder (L2, R2) is on the shoulder
  buttons. A settings file from an earlier version keeps its bindings.
- The map in flight goes one step on with each press of Square: the radar, the map around the aircraft, the whole map,
  the radar again. It stays as it is until the next press. The original shows the map only while Square is held, and more
  of it the harder it is pressed; other controllers and the keyboard only had the radar and the whole map.
- Release packages include all shaders again, not only those of the first release.
- The sea and islands behind a cloud no longer show through it as an outline and a line across the
  picture, and that line is gone from high cockpit views too: the clearing of the haze now leaves
  clouds and canopy glass alone.
- Modern lighting, sea and clouds read the depth scale from each picture instead of using that of
  the first mission. Missions with another scale, zoomed views and the cockpit view got a weaker
  picture or none of it, and clouds in the opening changed shape from frame to frame.
- Modern lighting stays on when only the sky is in view, and no longer takes the sun's glint on the
  sea for the HUD, which left explosions out of the lighting in some frames.
- With modern lighting, a replay or a landing begins in black and fades in evenly. Before, its first picture could
  flash up at full brightness, and the haze lay on top of the black.
- The card has less to do, as each thing is drawn by a program of its own that holds only what it needs: the opening keeps
  60 pictures a second at four times the resolution, also where the gulls fly. These programs are built beside the game
  while it starts, so the first pictures after an update no longer stand still for some seconds.
- Music and speech no longer stop for a moment every 2.6 seconds. The game marks a channel while it reads its next
  block from the disc, and that mark was taken for a pause: a gap of 30 to 70 ms at every block, in menus, flights and
  briefings. A tune that repeats now joins its beginning without a gap; before, its end was cut off.
- Movie sound no longer skips and repeats in the intro and story cutscenes (#5). It was read by
  the audio device on the PC's clock, so when the game fell behind real time, or the device
  asked for a large block at once, playback ran into the part the game had not refilled yet. It
  is now read once a field on the game's clock and queued for the device, as on the console.
  A game that falls behind gives a short silence instead, and the log counts these waits.
- Movies play at their own 30 frames a second (#5). The game's
  movie tick decodes one picture per call with no limit of its own, and on a PC that often fit
  in one field, so the video ran about 1.8 times too fast and loaded new movie blocks over sound
  that had not played yet. An entry hook now holds it to one picture every two fields. Found and
  tested on Windows with a Radeon RX 9070 XT by ryriboltti. The films of a briefing, whose sound
  comes another way, are held to it too: they ran ahead of the voice.
- Widescreen: the cloud layers in the opening cover the whole picture. They were pulled to 4:3 like
  menu artwork, which left a lighter box in the middle of the screen, and their two halves could be
  treated differently, which left long pale wedges along the seam.

## 2.2.5 Beta

[Release and installer](https://github.com/PresidentRaptor/Ace-Combat-04-PC-Port/releases/tag/v2.2.5-beta)

- No more black screen at launch when frames reach the display slightly slower than the game
  makes them (#10): the vertical-blank loop delivered blanks until none were waiting, so it never
  returned to the game. It now delivers those already waiting, keeps one late blank and counts
  the rest as missed.
- Fewer antivirus false positives on the installer (#7, #11): its embedded runtime
  is stored uncompressed so scanners can inspect it, the desktop shortcut uses the
  shell's IShellLinkW interface instead of `WScript.Shell` scripting, and `ac4.exe`,
  the launcher and setup carry full version information. The installer is larger.
- Private vulnerability reports go through the Security tab's Report a vulnerability
  form. See [antivirus and VirusTotal warnings](docs/antivirus.md).
- A GPU that stops drawing (device lost, or a hang where no frame reaches the window for 15
  seconds) no longer leaves a black window with the game running behind it: the log names
  the failing step and the GPU, an error message is shown and the game exits (#10).
- The log records the GPU's vendor, device id and driver version, and when the first frame
  reached the screen, so black-screen reports can be told apart (#10).
- Mission 01 no longer drops into slow motion in the cockpit and chase views with the large
  island on screen (#9). The game's VU1 microprograms are now compiled into the build instead
  of interpreted, and 8-bit texture uploads and decodes work a block at a time. The picture is
  unchanged.
- `PS2_GAME_TIMINGS=<csv>` logs the work in each game frame and how many fields it took.

## 2.2.4 Beta

[Release and installer](https://github.com/PresidentRaptor/Ace-Combat-04-PC-Port/releases/tag/v2.2.4-beta)

- The app, launcher and installer use an original blue "04" icon instead of a redrawn ISAF
  emblem, so the project ships no artwork from the game (#12). Editable source:
  `runtime/ac4-icon.svg`.

## 2.2.3 Beta

[Release and installer](https://github.com/PresidentRaptor/Ace-Combat-04-PC-Port/releases/tag/v2.2.3-beta)

- The renderer checks every GPU (Vulkan 1.3, dynamic rendering, synchronization2, dual-source
  blending, swapchain, a queue that can draw to the window), prefers a usable discrete one and
  falls back to any usable one; each GPU is logged. `PS2_GPU=<n>` forces one (#6).
- A failed graphics start shows an error and exits instead of running headless (#6).

## 2.2.2 Beta

[Release and installer](https://github.com/PresidentRaptor/Ace-Combat-04-PC-Port/releases/tag/v2.2.2-beta)

- Anisotropic filtering no longer corrupts textures on some GPUs (AMD): texture gradients
  are taken before any pixel is discarded, its reach stays inside clamped texture regions,
  and the final picture and render targets are never anisotropically filtered (#4).
- The swapchain is rebuilt only when the window size really changes; drivers that report
  it as suboptimal on every frame no longer force a GPU wait per frame, a likely cause of
  picture and audio stutter on AMD (#5). Rebuilds are now logged.

## 2.2.1 Beta

[Release and installer](https://github.com/PresidentRaptor/Ace-Combat-04-PC-Port/releases/tag/v2.2.1-beta)

- Updated the Windows installer from current `main`; player packages use the EXE launcher.
- Added visual regression checks, frame-timing analysis and opt-in runtime profiling tools.
- Retains the 2.2.0 rendering/audio fixes, ISO import, clean settings and license notices.
- Full campaign validation remains incomplete; this is a public beta.


- Organized developer documentation under `docs/` and removed retired experiments.
- Added contribution, conduct, security and support guidance, issue/PR templates,
  a compatibility checklist and game-data-free source checks for CI.

## 2.2.0 Beta

[Release and installer](https://github.com/PresidentRaptor/Ace-Combat-04-PC-Port/releases/tag/v2.2.0-beta)
— tagged commit `acb3843`.

- Windows folder-based installer verifies the USA executable inside the user's
  ISO, imports the disc, generates its memory image locally and offers a desktop shortcut.
- Included runtime DLLs/shaders, clean High/3x defaults, widescreen, FXAA and UI smoothing.
- Includes target-diamond, hangar-guide, objectives-scan, downward-view and startup-audio fixes.
- Uses AC4 mod API names with legacy compatibility aliases.
- Installer and SHA-256 checksums published without ISO or extracted game data.
- Mission 01 completed in live play; full campaign coverage remains incomplete.

The earlier AC5 version tags belong to the upstream project's history, not AC4
releases. Detailed implementation evidence is retained in the [development notes](docs/README.md).
