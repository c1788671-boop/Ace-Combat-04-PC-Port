# Recordings of the modern sound effects

These files replace the game's own effects while **F4 > Quick > Modern sound effects** is on.
None of them comes from a game.

All but `hit-*` (bullets on metal), which `tools/make_sounds.py` makes itself, are cut from the sound effects
libraries of the USC School of Cinematic Arts and Sunset
Editorial, which were digitised and provided by Craig Smith of USC. The Internet Archive offers
them under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) (public domain):
<https://archive.org/details/usc-sound-effect-archive>. Credit is not required; it is given with thanks.
The cut files are under CC0 as well.

| Files | Recordings |
|---|---|
| `loop-idle` | G08-26 Jet Idles |
| `loop-body` | G10-08 Constant Jet Noise, Interior |
| `loop-roar` | G08-23 Constant Jet Noise; G10-08; Titan missile launch (ground rumble) |
| `loop-burner` | G08-20 Constant Jet Noise; Multiple rocket takeoffs; G10-08; Titan missile launch |
| `loop-seat`, `loop-wind` | G10-05, G10-06 Constant Jet Noise, Interior |
| `loop-near`, `loop-whine`, `loop-far`, `loop-distant` | G08-22 Constant Jet Noise; G10-04 F-105 Jet Constant Whine; G08-20; R02-46 Large Jet Soaring Through Air |
| `loop-prop`, `loop-prop-near` | G07-06 B-17 Ambience; G07-17 DC-4 Starts and Takes Off |
| `loop-cloud`, `loop-snow` (what the pilot hears in a cloud of snow) | G56-18 Hurricane Wind |
| `loop-rain` (the spray of a cloud on the canopy) | R23-33 Raining from Inside |
| `loop-patter` (rain on the canopy) | R23-32 Rain Downpour |
| `loop-shower` (rain, in all other views) | R30-25a Steady Heavy Rain |
| `gun-start-*`, `loop-gun`, `gun-end` | R30-43 Rapid-Fire Machine Gun, single shots set to a dense roar with a sharp round 27 times a second; R29-59; the click and knocks at the start are made by `tools/make_sounds.py` |
| `blast-*` | R30-06 Big Crisp Explosions; R30-07 Big Explosions Some Debris; G43-14 25 Distant Explosions |
| `blast-far-*` | G33-32 Distant Bomb Explosion |
| `launch-*` | G08-13, G09-16 F-86 Fast Fly By; Multiple rocket takeoffs; R29-59 Three Large Explosions |
| `special-*` | Atlas missile launch; V2 rocket fires; Multiple rocket takeoffs; G43-14; the knocks before it are made by `tools/make_sounds.py` |
| `drop-*` (a bomb leaves its rack) | Elevator doors or large metal cabinet, latches; R18-37 Sliding Metal Door Closes; R08-55 Metal Clanks; R16-35 Metal Thump; the rush of air is made by `tools/make_sounds.py` |
| `bomb-*` (on land) | R09-48 Huge Explosion with Wood and Sand Debris; R30-07 Big Explosions Some Debris; Violent explosion and debris; G43-14; the crack, the push and some of the falling earth are made by `tools/make_sounds.py` |
| `bomb-far-*` (on land, two or three kilometres away) | G33-32 Distant Bomb Explosion |
| `bomb-sea-*` (in the water) | Heavy explosion with reverberation; Large explosion with debris; Single heavy explosions 1 and 2; G43-14; the water that falls back: G53-05 Heavy Wave Hits; G53-11 Big Surf on Rocks; R23-21 Thunderous Waves; R25-03 Four Big Ocean Waves; R27-12 Heavy Splashing in Water; Depth charge with water sounds |
| `pass-*` | G09-15, G09-16 F-86 Fast Fly By; G08-04 F100 Jet Passes; G08-05 F-100 Fly By |
| `burner-on`, `boom` | Napalm bomb explosion; G08-18 Aircraft, Sonic Boom |

`tools/make_sounds.py` cuts them: it filters out hum, evens out the loops, sets the balance between low and
high, and sets each to a loudness that follows from the sound it replaces. To use your own, put a file with the same name here: WAV, 48 kHz, one channel
for `loop-*` (two for `loop-patter`, `loop-shower` and `loop-snow`) and two for the rest, at a quarter of full loudness. `blast-`, `blast-far-`, `launch-`, `special-`, `drop-`,
`bomb-`, `bomb-far-`, `bomb-sea-`, `gun-start-`, `hit-` and `pass-` may have up to six numbered takes, of which the game picks one at random. All of the names must be
there, or the game's own effects stay.
