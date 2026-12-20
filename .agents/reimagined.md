# Reimagined

What an agent needs to know before working on Reimagined, the experimental new look for levels. Read `REPO.md` first;
this file only covers Reimagined. Keep it current: a change to how Reimagined works updates this file in the same PR.

## What it is

An optional new look, drawn on top of the original renderer and **only when it is on**: with it off, every level must
look and play exactly as the original. So far two levels have one: **h001** (the front of Mystic Manor, first hub
area) and **h002** (the playground, second hub area). Both get:

- relighting: the solid scene lit again from an ambient light, the moon and point lights, with smooth normals and the
  original textures' blue partly taken out (`deblue`);
- a night sky (gradient, stars, the moon's disc with h001's moon texture); h002 also had mountains round the horizon,
  now off in both (`mountains 0`);
- moon shadows from a shadow map of the level;
- 1960s mercury-vapour post-top lamps in place of the game's lamp posts: their globes glow and feed the bloom, their
  light casts shadows from depth maps, the posts cast moon shadows;
- texture rules: textures hidden (the old lamps, their glow sprite, the blob shadows, the painted shadow decals),
  drawn solid (cypresses), clear glass (the hint pickups' magnifying-glass lens), glowing (lit windows);
- new trees as models: leafy cypresses, leafy crowns on the round-topped trees, a dark forest in place of the painted
  treeline (h002 also a lighter canopy forest behind it);
- ground cover: grass clumps, leaf piles and stone piles on the lawns and path edges (in place of the game's flat tuft
  cards and pebble patches), and short shell grass ("fuzz") grown on the lawn textures themselves;
- each Scooby snack on the ground starts its spin at its own angle.

h002 also has a 3D campfire (logs, rocks, a flame, embers, flickering light) in front of the groundskeeper, who is moved
there; its rocks block Scooby and its flames hurt him. h001 also has wall lanterns on the gate pillars, hanging and path
lanterns, its fountain's cherub, bushes and rose beds, modelled sea cliffs with a lighthouse (a turning `beacon`) and a
wrecked ship.

**Turning it on**: **F10 > Extras > Reimagined (experimental)** switches it at once and writes `[game] reimagined` to
`Config.toml`; the game reads that at start (`RuntimeConfigFile::Reimagined()`). RecompLauncher's settings screen has
the same setting (`recomplauncher.json`). The FrightWorks launcher is a shared submodule with no per-game option for it.
There is no hotkey, on purpose (the maintainer's rule). The dev menu's `reimagined 0|1` switches it for the run without
saving. A test run's `NO100F_REIMAGINED=<file>` turns it on and uses that file for every level.

## Where the code is

| Piece | File | What |
| --- | --- | --- |
| Light file, relighting, sky, moon, mountains, fire, props, lamps, shadows | `wiicompiled/aurora-main/lib/gfx/scene_stage.cpp` (+ `.hpp`) | Nearly everything. The keyword list is the comment block near the top |
| Frame wiring | `wiicompiled/aurora-main/lib/gfx/common.cpp` | `encode_moon_shadow`, `encode_lamp_shadows`, the sky insert, `scene_stage::encode` at the scene stage pass, the lamp globes' extra pass in `encode_bloom`; in `render_pass_impl`, a draw's grass shells right after it (`DrawData::fuzzLayers`) |
| Per-draw texture rules, snack spin | `wiicompiled/aurora-main/lib/gx/command_processor.cpp` | `hide`/`unlit`/`opaque`/`glass`/`emissive`/`fuzz`/`spin` per draw (extra pipelines hung on the draw: normal replay, glow, grass shells); the spun position matrix round `build_uniform` |
| Shader pieces for those rules | `wiicompiled/aurora-main/lib/gx/shader.cpp` | `ShaderConfig.normalOut`, `glass`, `emissive*`, `fuzz`/`fuzzHeight`/`fuzzGreen` (the grass shells' lift in the vertex shader, the blade test at the top of the fragment shader); `gx.hpp` holds the fields, `pipeline.hpp` the config version (29) |
| Shadow uniform copies | `wiicompiled/aurora-main/lib/gx/shader_info.cpp` | Each lit solid draw gets a uniform copy for the moon's map and one per lamp map; `pipeline.hpp` keeps their ranges on the draw |
| Public API | `wiicompiled/aurora-main/include/aurora/aurora.h`, `lib/aurora.cpp` | `aurora_set_reimagined(0/1/2 reload)`, `aurora_get_reimagined()` (-1 = no file for this level), `aurora_set_reimagined_file(path)`, `aurora_set_reimagined_quality(0 low / 1 medium / 2 high)` (the scene is read again at that level, at once), texture sources |
| Per-level file, entity moves, on/off, dev commands | `wiicompiled/runtime/src/no100f_devmenu.cpp` | `UpdateReimagined()` (runs every frame for everyone, at the top of `Draw()`, before the dev-tools check), `ReimaginedOn`/`SetReimagined` (this run's state: aurora's `-1` in a level with no file says nothing about on or off), `ReimaginedFileFor`, `move`/`shift`/`moontex`; `UpdateCampfire` (the `fire` line's rock ring and burns, from the guest's player state) |
| Setting | `wiicompiled/runtime/include/runtime_config.h`, `settings_table.h`, `recomplauncher.json` | `[game] reimagined` and `[game] reimagined_quality` (`"low"`, `"medium"`, `"high"`, the default); the table's rows (checked against RecompLauncher's by `no100f_settings_table_tests`) |
| F10 row | `wiicompiled/runtime/src/settings_overlay.cpp` | Extras > Reimagined and, under it, Reimagined quality: `no100f_devmenu::SetReimagined` / `SetReimaginedQuality` and `WriteSetting`; both change at once |
| Light files | `reimagined/<level>.txt`, `reimagined/common.txt` (repo root) | One per level, on top of the shared `common.txt`; `tools/stage-assets.py` copies them, and the `.obj` models beside them, into `Play/reimagined/` and the packages' `data/reimagined/` (Windows and Linux) |
| Models | `reimagined/*.obj`, made by `tools/models/make_<name>.py` | New models the light files stand in a level (`model`): made from numbers by a Blender script, never from the game's own models. `cherub.obj`: h001's fountain statue (`make_cherub.py`, run headless, deterministic). `shrub.obj` and `rosebush.obj`: h001's bushes (`make_shrubs.py`, plain Python with numpy and Pillow, no Blender, deterministic), textured with `shrub_leaves.png` and `rosebush_leaves.png` (the texture pack repo's generated hedge_leaves.png and rose_bush.png, resized). `cypress.obj`, `cypress_medium.obj`, `cypress_slim.obj`: h001's cypresses in three widths (`make_shrubs.py` too, with the shrubs' leaf picture); `cypress_squat.obj`: h002's small egg-shaped ones (the cypress squashed, stood at about scale 0.24). `forest_fir_a..d.obj`, `forest_snag_a..c.obj`, `forest_understory.obj`: h001's dark forest (`make_forest.py`, numpy only, untextured, deterministic); `willow.obj`: h001's weeping willows (`make_forest.py` too: a leaning trunk, lumpy leaf masses in a low dome, curtains of jagged strands as crossed ribbons; about 20k triangles); h002 uses the same trees with its own band behind them, `forest_understory_h002.obj`, and `forest_canopy_h002_1..8.obj` farther out (rows of broadleaf trees in lighter misty greens, their crowns leaf-clump cards textured with `canopy_leaves.png`, which the script draws; numpy and Pillow; one ring cut into 8 files by angle, so a view draws only the parts it can see). `shrub_lite.obj`, `rosebush_lite.obj`, `cypress*_lite.obj`: the same bushes and cypresses at about a quarter of the triangles (same clumps, 20-sided in place of 80-sided), which the game uses below high quality (`load_model` looks for `<name>_lite.obj` beside a model). `cliffs.obj`, `lighthouse.obj`, `ship.obj`: h001's sea cliffs, lighthouse and wrecked ship (`make_cliffs.py`, numpy only, untextured, deterministic). `grass_clump_a..f.obj` (untextured blades), `grass_clump_h001_a..f.obj` (the same, recoloured for h001's teal lawn), `leaf_pile_a..c.obj`, `leaf_scatter_a..b.obj` (textured with `leaves.png`, a leaf atlas drawn by the script), `stone_pile_a..c.obj`: the hubs' ground cover (`make_ground_cover.py`, numpy and Pillow, deterministic; it also rewrites the `# --- ground cover` block of model lines at the end of `h001.txt` and `h002.txt`) |
| Lamp post finder (dev) | `scene_stage.cpp` (`note_found_positions`, `found_posts_report`), `command_processor.cpp` (`find_note_vertices`) | The dev menu's `lampfind`: a texture's vertices in world space, gathered into posts |
| Player docs | `docs/playing.md` | "Reimagined (experimental)" |

## How a frame is drawn

The renderer's **scene stage** is the point where the solid scene is finished, before the game's see-through draws
(Scooby, footprints, particles) and the HUD. Order in a frame with Reimagined on:

1. The game's solid draws, with three changes: hidden textures skipped, lit draws lose their baked vertex colours,
   snacks spun (`command_processor.cpp`). Right after the game's frame clear the **sky** goes in (`encode_sky`: sky,
   then the props).
2. **Props** (campfire logs and rocks, lamp posts) are real geometry drawn in that pass with depth, so the game's draws
   hide them and the stage lights them.
3. At the scene stage: **moon shadow map** (the solid passes replayed from the moon with their shadow uniform copies,
   then the props), then the **lamp shadow maps** (the same per lamp, without that lamp's own post), then the
   **normal replay** (lit draws with vertex normals again, depth Equal, into an RGBA16F target: `encode_normals`).
4. `scene_stage::encode`: **relight** pass (`fs_relight`: ambient + moon x shadow + each point light x its lamp shadow,
   the campfire's scorch), the **flame** (`fs_fire`, added) and its core into the depth buffer (`fs_fire_depth`, so the
   late footprints behind it are hidden but Scooby in front still draws over it), the **lamp globes** (unlit, own pass
   with the scene depth), then AO and ink.
5. The game's see-through draws and HUD.
6. **Bloom**: its light-texture draws again over black, then the lamp globes again (extra last pass in `encode_bloom`,
   which then resolves), so the globes glow.

Conventions: reversed Z (depth compare GreaterEqual, clear 0, the viewport range mapped as `1 - zfar .. 1 - znear`);
GX matrices are used as `vec4f(p, 1) * proj`; the level is drawn in world space with the camera's view matrix, which
the stage finds by **votes** (the position matrix most solid perspective draws use, `note_world_matrix`).

## The light file

`reimagined/<level>.txt`, one item per line, `#` comments, world units (Scooby is about 1.3 tall). **`common.txt`**
beside it is read first: the look and the textures the whole game uses the same way (lamp posts, blob shadows,
pickups, cypresses). So a level's file holds only what is its own: its moon direction, its sky band and painted
backdrops, its lamp posts' places, anything made for that level. A level's line overrides a setting from `common.txt`;
texture rules and lamps add to its lists. Keep a rule in `common.txt` only when it is right for every level. Read by
aurora (`load_relight_scene`) and by the runtime (`LoadReimaginedMoves`: only `move`, `shift`, `moontex`); both read
`common.txt` first. Which file: the
runtime picks `reimagined/<level>.txt` beside the game when a new scene id appears (between levels the last one stays)
and passes it with `aurora_set_reimagined_file`; no file means the level is untouched and `aurora_get_reimagined()`
is -1. `NO100F_REIMAGINED` (or the older `NO100F_RELIGHT`) overrides that for every level.

| Item | Meaning |
| --- | --- |
| `ambient R G B` | Light everywhere |
| `moon DX DY DZ R G B` | Direction toward the moon, its colour |
| `light X Y Z RADIUS R G B` | A point light (up to 32 lights in all, lamps included; the last slot is kept for the fire) |
| `scale RADIUS_SCALE POINT_INTENSITY` | Scales every point light |
| `far NEAR FAR` | The new light fades out from NEAR to FAR units from the camera (backdrops stay as painted) |
| `deblue S` | 0..1: how much of the textures' blue (positive Cb) goes |
| `shadow RADIUS SIZE BIAS` | Moon shadow map: RADIUS units round the view, SIZE texels; RADIUS 0 = none |
| `moonshadow S` | How dark the moon's shadows are (1 = all its light blocked) |
| `lampshadow COUNT [SIZE [BIAS]]` | The COUNT (0..4) lamps nearest the view get shadow maps of SIZE texels |
| `unlit KEY` | Texture drawn as the game draws it |
| `hide KEY` | Texture not drawn |
| `opaque KEY` | Texture drawn solid, never blended (trees the game fades near the camera) |
| `glass KEY` | Clear glass: a relit, blended draw (source alpha over the scene) of this texture has its pale texels (lowest channel over about 0.79) made mostly see-through before the alpha test (`ShaderConfig.glass`: alpha 0.12, its highlight 0.42), then is drawn as a two-pass cut-out: the rest solid with depth write, the clear texels as the fringe, blended over the solid scene behind them after it is drawn, writing no depth, with no glow or normal replay. For the hint pickups' magnifying-glass lens (rim 0.58-0.71 and handle stay solid) |
| `fuzz KEY HEIGHT [LAYERS] [green]` | Shell grass on a texture's surfaces: a solid relit perspective draw sampling it is drawn again right after itself as LAYERS instances (default 12, at most 32; the hubs use 16) of its own pipeline with `ShaderConfig.fuzz` (common.cpp `render_pass_impl`; not into shadow maps or the bloom's light target). Instance i is lifted (i+1)/LAYERS of HEIGHT units up (the hubs use 0.08) and keeps only the cut-through of thin blades: one per cell of a 2.5 cm grid turned 35 degrees off the world's axes, anywhere in its cell, with its own height, lean and shade (darker low down). The blade test runs before the TEV samples anything, so the bare texels cost little (h001 and h002 hold 120 fps at 1440p); blades thin out from 10 to 30 units away. The shells test depth but don't write it: the ambient occlusion and the relighting read the depth, and the blades' steps made the occlusion darken the lawn up to Scooby's distance (a line just beyond him). So blades don't hide what is drawn after them (Scooby's paws). `green`: blades only where the lit texture is green (`(g - max(r, b)) / g` at least 0.04, `ShaderConfig.fuzzGreen`), for path tiles with grass painted round gravel; not for a plain lawn, whose olive texels sit near the cut so its mipmaps change how many blades pass at set distances |
| `emissive KEY STRENGTH [HALO [R G B]]` | Texture that glows: lit as usual, then STRENGTH (0..1) of its own colour added on top (drawn once more after the relighting, depth equal, no depth write). With HALO (0..1), that share of its colour is also blurred a short way (3 sizes, not the bloom's 6) and added round it: a thin halo. Needs the bloom on (any strength); the halo's own strength doesn't follow the slider. With R G B (0..1), the glow and halo take that colour at the texture's brightness (a bright texture needs a lower STRENGTH). Only on a model of its own: a draw right after a non-glowing relit draw on the same position matrix is a part of a bigger model and doesn't glow (`s_lastRelitDraw`, command_processor.cpp): the hint pickups' magnifying glass glows, the same glass in Scooby's paw (an idle animation, drawn right after his body on his matrix) doesn't |
| `warmglow KEY` | An `emissive` texture glows (and haloes) only from its warm texels: its colour scaled by `smoothstep(0.15, 0.35, (r - b) / r)` first (`ShaderConfig.emissiveWarm`). For lit windows: the yellow glass glows, the grey-green frame (r < b) and anything grey stays as lit |
| `spin KEY` | Models with this texture start their spin at an angle from where they stand |
| `sky ZR ZG ZB HR HG HB` | Night sky: zenith and horizon colours (hide the game's sky band) |
| `moondisc RADIUS_DEG R G B` | The moon in the sky at the moon's direction |
| `moontex KEY [FILE]` | The moon's picture: a texture name looked up like the game's (a pack wins); FILE = a disc level file whose textures are searched too (runtime) |
| `stars DENSITY` | 0 to about 0.1 |
| `mountains LOW_DEG HIGH_DEG R G B` | Ridges round the horizon between those heights. `mountains 0`: none (a level whose own scenery closes the horizon) |
| `fire X Y Z [SIZE [INTENSITY]]` | Campfire on the ground there (SIZE = scorch radius, default 0.6). The runtime reads it too (`UpdateCampfire` in `no100f_devmenu.cpp`, every game while Reimagined is on): the rock ring stops Scooby unless he jumps over it, and the flames hurt him through the game's own hurt (0x8005A310), which honours god mode and its own recovery time, so standing in the fire keeps hurting him |
| `beacon X Y Z [PERIOD [LENGTH [R G B]]]` | A lighthouse lamp there: a beam turning once per PERIOD s (default 6, negative the other way), seen in the air LENGTH units (default 60), lighting what it sweeps over (past the `far` fade too), a light in the lamp room. Drawn in the campfire's added-light pass |
| `firemask 0/1` | The flame core into the depth buffer (default 1) |
| `lamp X GROUND_Y Z` | A post-top lamp standing there (4.1 units tall unless `lampheight`; its light sits in the globe) |
| `lampheight H` | Every lamp's height, ground to finial tip (default 4.1): the pole stretches, the globe and cap keep their shape |
| `walllamp X Y Z YAW` | A wall lantern: the post-top's globe and cap at half size on an iron bracket. X Y Z on the wall at the light's height, YAW the way it faces (degrees, 0 = +z, 90 = +x). Its light: the lamps' colour, 0.6 of their radius, no shadow map. h001's gate pillars: along the wall from level front views, out from it from above (the two pillars' faces aren't in line) |
| `lampcolor R G B [RADIUS]` | Every lamp's light (default 0.5 0.85 1.0, radius 5) |
| `lantern X Y Z YAW [SIZE [REACH [DROP [SWING]]]]` | A hanging carriage lantern with warm glass. X Y Z the middle of its glass; SIZE scales it (1: glass 0.3 wide); DROP the chain above its roof (the ring's top is Y + 0.43 x SIZE). REACH > 0: an iron arm (backplate, brace) from a wall REACH behind it, YAW the way the arm points out (degrees, 0 = +z); 0: the chain ends in a ring. SWING > 0: it sways round the top of its chain, SWING degrees across the arm and half that along it (4.4 and 6.1 second beats), its light moving with the glass. Its light: `lanterncolor`, no shadow map |
| `boxlantern X Y Z YAW [SIZE [DROP [SWING]]]` | A hanging box lantern: square glass in a wire guard over a tapered font, a wide pagoda roof, 0.91 tall at SIZE 1 (ring top at Y + 0.43 x SIZE), hung by DROP of chain from a ring; YAW turns its faces. Light and SWING as `lantern` |
| `pathlantern X GROUND_Y Z [YAW]` | A short post (0.95 tall) with an octagonal warm lantern on top; its light at 0.72, half the lanterns' radius, no shadow map |
| `lanterncolor R G B [RADIUS]` | Both lanterns' light (default 1 0.7 0.35, radius 4.5) |
| `model FILE X Y Z YAW [SCALE [SWAY [PERIOD]]]` | A mesh from FILE beside the light file (`v x y z [r g b]` and `f a b c ...` lines: y up, facing +z, its origin at its foot), stood at X Y Z, turned YAW degrees (0 = +z, 90 = +x), scaled. Drawn and lit like the props, its vertices' colours as its own; casts moon and lamp shadows. With `hide` on the old model's texture it replaces one of the game's models (h001's cherub). Optionally textured: a `texture PNG` line (beside the file), `vt u v` lines (the picture's own coordinates, v down, repeating) and faces `f a/ta ...`: the picture times the vertex colours, alpha below 0.5 cut out. Pictures are resampled to 512 and become layers of one mipmapped texture array (`make_model_textures`); shadows stay solid. With SWAY the model sways in the wind: its top moves up to SWAY units (world), lower parts with the square of their height, over PERIOD seconds (default 3.6), mostly along x with a slower part along z, its phase hashed from X and Z. Done in the vertex shaders (`placed`, `sway_offset`; the stage clock in a uniform), the props' and the prop shadows' alike. A file is read once however often it is placed: see "Models" under "Notes by feature" |
| `quality LEVELS` | The lines after it, up to the next `quality` line or the file's end, are only for those quality levels: `low`, `medium` or `high`, with `+` for "and higher" or `-` for "and lower" (`quality medium+`), or `all`. `common.txt` holds what the levels change in general (shadow maps, `fuzzlayers`); the levels' own files leave out some models at low |
| `fuzzlayers SCALE` | Every `fuzz` line's layer count times SCALE; 0 = no shell grass |
| `move ID X Y Z [YAW]` | Runtime: entity ID (hex) moved there |
| `shift ID DX DY DZ` | Runtime: a trigger moved by an offset (its asset's position and box, and the entity's bound) |

Keys are the texture names the dev menu shows (`tex1_<w>x<h>_<hash>_<format>`). In h002's file each hide/unlit line
says what the texture is; keep doing that.

## Working on it

Read `docs/testing.md` first. Game runs follow `REPO.md`: short, muted, rumble off, never from your own `Play/`, and
the debug kit puts the player's setup back (`tools/debug/manual-session.ps1 stop`).

- **Build**: `tools/build-no100f.ps1` (add `-SkipTools -SkipTranslate` when only aurora or the runtime changed). It
  stages `reimagined/` into `Play/`.
- **Launch with a file**: set `NO100F_REIMAGINED` to the repo's `reimagined/h002.txt` and run
  `manual-session.ps1 start -Boot h002`. The log line `[devmenu] reimagined: <file> for h002` and
  `Reimagined: N lights, ...` confirm it. Pick the new log folder by creation time *after* the game has made it (the
  newest folder at launch is the previous run's).
- **Edit and reload without a rebuild**: change the light file, then the dev command `reimagined reload`. Without
  `NO100F_REIMAGINED` the game reads the staged copy in `Play/reimagined/`, so copy the edited file there first (a
  build stages it again).
- **Lining a new prop up with an old one**: `find <texture>` paints the old one magenta. Shoot straight down
  (`cam X Y Z 0 90`) with Reimagined off and on from the same pose, and compare the magenta centre with the new prop's.
  At 11 units over the ground, things about 4 units up move about 136 px per unit on a 2560-wide frame. Screen left is
  +x and screen up is +z. Everything sits about 22 px below the screen centre, so compare the two shots, never one
  shot against the centre. That's how the h002 lamps were placed.
- **Dev commands** (write one per line to `Play/devmenu.txt`; wait about a second between lines, two writes in a row
  can lose the first): `reimagined 0|1|reload`, `reimagined quality low|medium|high` (this run only), `cam X Y Z YAW PITCH` (free camera; yaw 180 looks toward -z, pitch > 0
  looks down) and `freecam off`, `tp X Y Z [yaw]`, `scene <level>`, `ents`, `stageview N`, `bloom <percent>`,
  `bloomview N`, `textures [all]`, `texhl [KEY]`, `where`, `perf` (frame times: avg, p95, jitter; at 120 fps the target is 8.33 ms), `ao PERCENT`.
- **Stage views** (`stageview`): 1 tint, 2 depth, 3 AO alone, 4 ink alone, 5 the new light alone, 6 the moon's shadow
  alone, 7 the full picture with the old depth (flat) normals, to compare with 0, 0 off.
- **A weak GPU to test on**: `AURORA_GFX_FLAGS=lowpower` asks for the power-saving adapter (`gpu.cpp`), which on a
  PC with a graphics card is the processor's integrated GPU. The log's `Device:` line says which one was used. Check
  that nothing else is using either GPU before trusting frame times, and turn frame interpolation off for the run
  (`frame_interpolation_fps = 0`): with it on, `perf` shows the presented rate.
- **What a frame costs**: there is no profiler. Take things out one at a time in a copy of the light file (the
  `model` lines, `fuzzlayers 0`, `lampshadow 0`, `shadow 0`), `reimagined reload`, and read `perf` from the same
  pose each time; the differences are the parts. `reimagined reload` keeps the scene it replaces, so restart the game
  after a dozen or so. `Reimagined: N models placed from M files: A triangles stored, B placed` in the log says what
  a level and quality load.
- **Bloom is 0% in test sessions**: `bloom 100` before judging the globes.
- **Screenshots**: `manual-session.ps1 shot -Label X`.
- **A/B diffs**: to prove an effect, shoot the same `cam` pose with it on and off (edit the file, `reimagined reload`)
  and diff the two images; mark the changed pixels in a copy. That's how the lamp shadows and the posts' moon shadows
  were checked.
- **h002 poses**: lamp 12 close `cam 35.5 3.0 8.2 180 -5`; lamps and fire mid view `cam 30 3 2 -150 -2`; fire
  `cam 24.7 1.6 -2.0 180 14`; above lamp 4 (shadows) `cam 11.8 10 15 180 55`.

### Finding a texture's key

1. `textures all` lists every key drawn this frame (to the dev menu log).
2. `texhl KEY` paints that texture magenta. Diff a shot against one without it to see where it is.
3. A **tinted sprite** (its colour from a tint, only its alpha from the texture, like the pickups' glow
   `tex1_32x32_f88f03b76eb01a39_6`) doesn't change when highlighted: try `hide KEY` in a copy of the file
   (`NO100F_REIMAGINED`), `reimagined reload` and diff, one candidate at a time (no depth write, few vertices).
4. When nothing turns magenta, it may be a **darkening (multiply) draw**, like the pickups' blob shadows: highlighted
   it turns into dark *squares*, not magenta. Sweep every listed key (a shot per key) and rank the region's change
   against the median of all shots instead of counting magenta pixels.
5. Highlighting a texture and seeing a darkening stay on top of it means the darkening is a separate draw (or the new
   light), not that texture.

## Notes by feature

- **Relighting** only touches solid perspective draws that write depth ("lit" draws, `ShaderInfo.relight`). The light
  fades out past `far`.
- **Smooth normals**: a depth-derived normal is flat per triangle, which made the characters' low-poly facets stand out
  under the new light. So each lit draw whose vertex format has normals (`GX_VA_NRM`) is replayed at the stage with
  `ShaderConfig.normalOut` (`DrawData::normalPipeline`, `normal_pipeline()` in `command_processor.cpp`): the vertex
  shader passes `mv_nrm` through, the fragment writes it normalised, depth Equal, no depth write. `fs_relight` reads it
  at binding 9 (`normal_tex`, `lit_normal`), flips it to face the camera, and falls back to the depth normal where
  nothing was written (Reimagined models, props, draws without normals). Pipeline config version 26.
- **Sky and props**: drawn right after the game's frame clear (the last colour clear before the stage). The sky is
  also what turns `encode_props` on, so `sky_wanted` includes fire and lamps.
- **Campfire**: flame and embers are a full-screen pass on a camera-facing sheet (`flame_hit`, `flame_shape`). Its
  depth core exists because the game draws footprints late, after the stage: without it they showed through the flame;
  drawing the flame after the scene pass instead covered Scooby.
- **Lamps**: `push_lamp_metal` (plinth, fluted pole, ring, collar, cap, finial; lit by the stage) and the globe
  (`push_lamp_globe`, own WGSL: hot core facing the camera, mercury blue-green rim, 16 ribs; unlit). A lamp's light
  is added after the file is read (`lamp` lines, `lampcolor`), flagged to cast shadows.
- **Moon shadow map**: orthographic box round a point ahead of the camera, snapped to texels; depth reversed. Each lit
  draw's uniform copy gets the moon's matrix written at the stage (`write_shadow_uniforms`).
- **Lamp shadow maps**: up to 4 (`kMaxLampShadows`), for the shadowing lights nearest the camera (within the moon
  shadow radius). Each looks straight down from the light (perspective, `kLampShadowTanHalf` 2.75 each way, near 0.3),
  depth stored as near/distance, compared in distance. Each lit draw gets one more uniform copy per slot (memory is
  fine: the uniform buffer is 24 MB). The maps are MSAA like the game's pipelines, so they can't be a texture array:
  four bindings (5 to 8) and a `switch` in `lamp_depth`.
- **Models** (`model` lines): each file is read once (`load_model_mesh`: its vertices, shared between triangles, and
  an index buffer; a ball round it), and each line is a `ModelInstance` (place, yaw, scale, sway, the ball in the
  world). `finish_models` sorts the instances by mesh. Every pass that draws them (the props pass, the moon's map,
  each lamp's map) picks the instances whose ball reaches inside its four side planes (`side_planes`,
  `models_in_view`; a lamp's map also only those within the lamp's light), writes their `ModelPlace`s into its own
  instance buffer (the first place changes nothing: the lamps and the campfire are in world space) and draws each
  mesh once, instanced (`DrawIndexed`). The vertex shaders place them (`placed`). Before this every placed copy was
  baked into one buffer and all of it drawn in every pass: 2.2M triangles in h002, four times a frame. A model that
  spans the level (a ring of trees) is never left out, so cut it into parts (`Mesh.sectors` in `make_forest.py`).
- **Quality** (`set_relight_quality`, `RelightScene::quality`): the light files are read again at the new level
  (`quality` lines; scenes are kept per file and level). High is everything. Medium: 2 lamp shadow maps, half the
  shell-grass layers, the lighter bushes and cypresses. Low: no lamp shadows, a 1024 moon map, no shell grass, the
  lighter models, half of h002's extra firs and about half the grass clumps. Measured on a desktop Ryzen's
  integrated Radeon at 720p (2026-12-20; h002 from its spawn, ms a frame): high 68, medium 56, low 30, Reimagined
  off 18; before the models were instanced, high was 80. What costs most there is per pixel (shadow lookups, shell
  grass), not the models. On an RTX 3090 at 3x every level holds 60 fps; the game's memory fell from 3.2 to 2.4 GB
  and its video memory from 1.17 GB to 0.73. That integrated GPU lost its device twice in testing (once before
  these changes), each time with a second game running on the PC: not seen on the 3090, not explained.
- **Snack spin**: `spin_angle` hashes the model's world x, z (from the voted view matrix) to an angle. It refuses
  models not upright in the level or drawn with another projection: the HUD's snack counter has its own camera and spun
  wildly before that check.
- **Entity moves**: the runtime moves the groundskeeper (`move`) and his talk trigger (`shift`) while Reimagined is
  on and puts them back when it is off.

## Gotchas

- WGSL reserves more words than you'd think: `from` broke a shader. Dawn aborts the game on a WGSL or bind group
  error; the message is in `console.log` (`WebGPU error`).
- The stage pipelines use auto layouts: bind only what that entry point uses (the flame doesn't use the moon map).
- Windows headers define `near` and `far` as macros: don't name C++ variables that.
- The scene stage replays the solid passes for every shadow map; a new draw type that should cast shadows needs its
  own shadow pass (see `encode_props_shadow`).
- Light file changes don't need a rebuild; shader and C++ changes do.
- Frame interpolation: an in-between image's draws use the interpolated camera, so the stage relights it with that
  image's own camera (`scene_stage::image_camera`, from the view interpolated at the seal), the shadow maps' matrices
  taken from its view space. With the frame's camera, positions were off by the camera's move (0.11 units in a jump),
  over the lamp maps' 0.05 bias: lamp pools went dark in every in-between image while the camera rose or fell (h002,
  Scooby jumping). F3 videos hold only the frame's own images, so check such things in the window.
- Never commit game data: texture keys and coordinates are fine; pictures, models or disc files are not
  (`tools/check-assets.py`).

## Open and known limits

- h001 and h002 have files. Other levels: follow "Adding a level", not their values (keys and positions are per level).
- `lampfind` is right for h002's posts (level geometry, within about 0.1 of the hand-measured spots) but wrong in h001:
  there it reports 4 short "posts" by the hedges where nothing stands. h001's two real posts (at the maze gate) were
  placed by hand instead, centring a straight-down camera on each old post (`find` paints it magenta). Not understood.
- h001's other old lamps, past the maze gate and the hedges, are flat cutouts drawn with the same texture, so common.txt
  hides them with the rest; h001.txt has a stand-in for each of the 16 (the user flew the free camera to the last one
  and saved a spot, `devmenu_spots.txt` in `Play/UserData`). They stand on raised scenery with no collision (0.65 at
  the front to 4.9 at the back; `tp` there drops Scooby out of the level). Measured, gate posts included, from level
  cameras 5 units off on four sides with the old lamp painted magenta (`find`): its offset from the frame's centre
  gives x (views along z) and z (views along x), its lowest pixel the foot; a second pass left 0.04 at most.
  Straight-down centring put every z about 0.15 short (x was right) and straight-down foot readings came out 1.5-2
  too high, so use the level views. The cutouts are fixed cards facing +-x (thin seen along z).
- Lamp shadows: only the 4 nearest lamps, so a lamp further away can switch its shadows on or off as you walk; each
  map sees about 70 degrees each way from straight down. The maps are kept from frame to frame and redrawn 2 a frame
  in turns (`plan_lamp_shadows`): drawing all 4 every frame, with 4 uniform copies of every draw, made frames late
  now and then. So a moving thing's lamp shadow updates every other frame, and a lamp new to a slot lights without
  shadows for the frame before its map is drawn. At medium quality only the 2 nearest lamps have maps, at low none
  (`lampshadow` under `quality` lines in common.txt).
- Lights: 32 at most (`kMaxRelightLights`), the last kept for the campfire, so 31 per level. h001 uses all 31 (18
  lamps, 2 wall lamps, 5 hanging lanterns, 6 path lanterns): a new light there means dropping one.
- Swaying lanterns are posed on the CPU each frame (`swung_lanterns`: the body, ring and chain turned round the chain's
  top) into small per-frame vertex buffers for the props, the glass and the shadow passes; their light follows the glass
  (`RelightLight::lantern`). The rest stays in the meshes built once per scene.
- h001's yellow lanterns: one texture (`tex1_64x64_fb59c4ebbdd03e0a_14`) draws ten of them, arms and chains included:
  the porch pair, a pair hanging off the bust plinths on the far gate's pillars, and six squat ones by the fence west of
  the house. A second texture is the dock lantern, hanging from the tip of a wooden post's slanted arm (a `boxlantern`
  now) and casting a faint yellow glow sprite on the water under it (`tex1_64x64_e91c71a1770773f0_5`, tinted, so
  `texhl` doesn't show it: found by hiding each alpha texture in turn and diffing). Of the old ones only the porch pair sways (filmed: the gate and dock ones are still), so only those two have a
  SWING. Both textures are hidden and stand-ins placed:
  `lampfind` is useless there, so each was found with `find` (Reimagined off, the magenta is bright), then two level
  views from sides 90 degrees apart, both aimed at the guess from the same distance; the magenta's offset in each view
  gives a ray, and the two rays cross at the axis (a guess off by a unit still converges in one more pass). Heights
  from the same views, scaled by the real depth over the aimed distance. The arms: a side view across them.
- h001's lit windows (three textures: arched, tall with a side panel, small square) are among the game's light
  textures, so the bloom glows from its own bright copy of them. Relit like walls they went dark brown, and with the
  bloom on that copy smeared orange over the dark glass. Now `emissive 0.7` plus `warmglow`: glass about as bright as
  the game had it, frames and the boards over the porch windows dark; checked at bloom 0 and 100. Found with a `texhl`
  sweep of every key at one pinned `cam`, ranking each key by its magenta over a mask of the lit-glass pixels.
- h001's bushes are new models: `shrub.obj` (a dark core under about 150 crinkled icosphere leaf clumps, baked
  occlusion; 12k triangles) and `rosebush.obj` (lower, with 18 red blooms; 10k). Three old textures are hidden: the
  round crowns (`fdd558`: potted topiaries, trees by the fence, the big trees at the back), the round shrubs (`16ac27`)
  and the rose bushes (`52848b`). The shrubs by the porch steps are not among them: they share the long hedges'
  texture (`b27aec`), so hiding them by key would hide the hedges. Places came from the old level geometry grouped
  into connected pieces (centre, bounds, rose footprints; numbers only): one model per piece on its lowest point,
  scaled to its size, a row of rose bushes along each long strip. 56 models, about 640k triangles in the props
  buffer; still 120 fps. The big crowns are scaled about 4x, so their clumps are coarse up close. Each clump carries a
  leaf picture projected along the way it faces; the vertex colours are the palette divided by the picture's mean
  colour (so they can go above 1), so the picture adds leaf detail while the overall colour stays the palette's: dark
  greyish greens close to the hedges (the first, purer greens looked too bright).
- h001's cypresses (`82bd14`, hidden in h001.txt only; common.txt still marks it `opaque`) are new models built to
  the old tree's outline (11.43 tall at scale 1, widest 1.25 at 4.81), in three widths. 22 of them: the six placed
  trees (SIMP TREE1-6, their places, yaws and scales from the level file) and 16 baked into the level mesh (centre,
  lowest point, height; the width nearest each one's footprint against its height). Only the six placed ones sway:
  filmed from above, their tips move and the baked ones' don't; filmed side-on against the sky, the old ones tilt
  from the foot, the tip about 2% of the height each way, over 3.14 s. The level file has no animation for them, so
  the game sways them itself. The new ones sway `0.022 x 11.43 x scale` over 3.14 s; their shadows sway with them.
  About 360k more triangles; still 120 fps.
- h001's flat tree cards: a weeping willow (`owwh0001`, `tex1_64x64_cf90f86eba636d7e_6`) and a bare tree (`osha0101`,
  `tex1_64x64_cbf1eeab8a69dedb_6`), single quads, three of each: by the west bushes (5 to 8 tall, in the level mesh)
  and far out east past the back row of lamps (18 to 27 tall, `h001_noCollide`). Their UVs run exactly 0 to 1 with
  wrap addressing and the pictures reach the top edge, so filtering pulled the trunk's bottom row in along their tops:
  a pale line against the sky. Hidden in h001.txt; a model stands at the foot of each card's middle, as tall as it:
  `willow.obj` for the willows, the forest's dead trees (`forest_snag_*`) for the bare ones, swaying a little. With
  Reimagined off the cards show as before. h002 hides the same two keys (its forest stands in their place).
- h001's far treeline (`d3e267`: 18 cards 90 tall in a ring 157 out, all round but over the sea, standing past the
  ground's edge) is hidden in h001.txt, and a dark forest stands in its place: 251 trees from `make_forest.py` (four
  firs, tiers of drooping jagged branches on a crooked trunk, some leaning or thin on one side; three bare dead
  trees), 760 to 2,250 triangles each, vertex colours only (near black), and a band of dark low treetops 168 out
  behind them so no backdrop shows between the trunks. Places: Poisson-disc spots 118 to 162 out in the cards' arc,
  each on the level's ground (from the level file's triangles: numbers only) or behind the ground's rim, the trunks
  going on 8 below the foot. They sway a little (1.2% of their height). No shadows reach that far (the moon's map
  covers a radius round the view) and the models get no fog, which suits a silhouette. Still 120 fps. With
  Reimagined off the texture pack's painted treeline shows as before.
- h001's painted cliff cards (`03ff224a..._5`, alpha, found with a hide sweep since `texhl` misses alpha textures;
  the lighthouse and the ship are painted on the same cards) are hidden in h001.txt, and modelled cliffs stand in
  their place: `cliffs.obj` from `make_cliffs.py` follows the old cards' runs (their corners from the level file:
  numbers only), a face of buttresses, gullies and strata leaning back, a mossy cap running back from the edge, a
  few lit windows on buttresses. The moon stands behind the cliffs, so the light is baked into the vertex colours
  (moonlight by the grid's own normals, sky light on what faces up, a pale rim on the top edges, haze with the
  distance): past `far` the game draws props unlit, so far off those colours are what shows. `lighthouse.obj`
  (islet, banded tower, lit lamp room, keeper's cottage) stands on the game's beam (LIGHTHOUSE LIGHT MECH, a PLAT,
  `69AB3BAD`, live at -63.78 14.53 119.62; entity 126 next to it in `ents` is the gate's FISH PADLOCK), the lamp at
  the beam's height. The far wall slopes down to the sea and stops short of it, so from the gate the lighthouse
  stands against the sky. `ship.obj` (hull, lit stern cabin, mast, torn sail; scale 1.3) is out in the cove at
  -42.4 115.5, about 88 out from the gate, where the sea has risen to 1.1 (it slopes up away from the shore, from the
  ocean triangles) so its hull shows over the shore from Scooby's camera; nearer in, the land hid it. h001.txt also
  says `mountains 0`: the sky's ridges stood above the cliffs as pale streaked walls. Still 120 fps.
- The game's own lighthouse beam (model `h001_lighthouse_light`, texture `light_beam_color_3`,
  `tex1_64x64_26cf906cb326693e_5`, turning 60 degrees a second) is hidden in h001.txt and `beacon` draws one in its
  place. The game's vanished whenever Scooby was past the Smuggler's Cove gate (z about 30 and on; seen at z 10 and
  nearer from any free camera), with or without Reimagined (REPO.md: same in Dolphin). Not a trigger: nothing in the
  level links to it or holds it, its visible flag stays set, and the light-partition volume doesn't match. Cause not
  found; ours doesn't depend on it. One of the game's cypresses stands in front of the tower from Scooby's camera
  at the gate.
- h002 has h001's trees too (h002.txt; the places worked out from the level file's numbers, as h001's):
  - Cypresses (`82bd14` hidden): the four placed TREE entities (TREE1, 10, 100, 1000; the same cypress as h001's,
    model `H001_cypresstree`, 11.6 tall) sway like h001's six; the 45 pieces baked into the level stand still, in
    the width nearest their own. Ten of those are small egg-shaped trees (squashed cypresses about 2.8 tall):
    `cypress_squat.obj`.
  - The round-topped trees' crowns (`otrg0003`, `fdd558`, hidden; the trunks, `otrg0001`, stay): 48 `shrub.obj`,
    sized to each crown, as h001's big trees.
  - The painted treeline band (`owae0407b`, `tex1_256x256_883098cda0e19e12_5`, three runs 62 to 74 out round all but
    the side towards h001) and the flat tree cards behind the west and north fences (`osha0101`, `owwh0001`:
    `tex1_64x64_cf90f86eba636d7e_6`, `tex1_64x64_cbf1eeab8a69dedb_6`, 24 single quads) are hidden. 133 forest trees
    stand in their place: one at each card, as tall as it, and the rest in the 13 in front of the band (mostly 13 to
    18 tall), kept 4.5 from the level's own trees; 82 of them are past the grass's edge, at -3. The understory band
    follows the old band 1 behind it (its top 5 to 9).
  - Behind that band stood a second, lighter painted treeline (`owae0407c`, `tex1_256x256_48a3b632592e82e4_5`: misty
    broadleaf woods in the bottom 43% of a ring of cards 66 to 78 out, so up to about 17; the top is transparent, so
    `texhl` paints the whole card and it looked like the mountains, which are the sky's own ridges). It is hidden too,
    and `forest_canopy_h002.obj` stands there: three rows of broadleaf trees (198), the front one 9 behind the old
    ring (`CANOPY_BACK`; the user asked for it farther back, 2026-12-12), tops 15 to 27. The old painted band only reached about 7, below the lighter one; the firs are kept low enough (most
    under 18) for the canopy to show over them in the same way. Each tree is a trunk forking into a limb per crown
    lobe, and a crown of 7 to 12 flattened lobes spread over its outline (round oaks, taller ones, a few wide ones;
    fewer, rounder lobes looked bulbous) covered in leaf clumps: textured cards with `canopy_leaves.png` (2 x 2
    clumps the script draws, alpha cut out: a dense core with sprays of big leaves reaching out, lit on top; with
    small leaves in round clumps the detail mipped away at that distance and each card read as a smooth blob), turned mostly towards the level's middle, a little up
    and out from their lobe and at random, shaded darker low down and deep in the crown, with an inner layer of
    darker clumps so the crown doesn't show through. The first canopy (2026-12-08) was clusters of untextured
    low-poly balls: models carry no normals, so the stage lights each triangle flat (from the depth), and they read as
    piles of faceted blue rocks. Leaf cards, also flat, read as leaves instead.
  - h002.txt says `mountains 0` (the user's call): no sky ridges. The side towards h001 (about 6 to 95 degrees, where
    neither painted treeline stood) now opens onto a bare horizon: the grass's edge against the sky.
  - More firs (2026-12-12, the user: the evergreen forest thicker): `more_firs` in `make_forest.py` rewrites a
    `# --- more firs` block at the end of h002.txt, 302 more firs and dead trees (Poisson-disc, 3.1 apart from each
    other and the 133 above) from 13 in front of the band to 7 behind it. In front, never nearer the middle than the
    trees already there at that angle, each as low as the lowest of its three nearest and about their size; behind,
    at -3, 17 to 22 tall. Kept 4.5 from the level's trees (its cypress and shrub lines), thinning at both ends.
  - At high quality h002 places 2.23M model triangles (728 models from 34 files, 181k triangles stored once; the
    cypresses 815k, the shrubs 591k, the firs 328k, the grass clumps 213k, the canopy 84k), h001 2.10M (152k stored).
    The game's own h002 is about 46k triangles (36k of level, 10k of models). At medium h002 places 1.16M, at low
    0.96M. Timings: "Quality" under "Notes by feature". While another game ran on the PC the timings jumped about
    even with no models at all, so time on an otherwise idle machine.
- Ground cover (`make_ground_cover.py`; its docstring has the full placement rules): grass clumps, leaf piles, loose
  leaves and stone piles stood on each hub's ground from the level file's own triangles (numbers only), kept clear of
  fences, lamps, the campfire and the trees. The game's flat tuft cards (`ogsh0002`, `tex1_64x64_eaa9190e2331f413_5`) and
  pebble patches (`odto2401`, `tex1_64x64_e5856a36751d84c2_5`; relit they turned into blue blobs) are hidden in the
  block, with a clump or a stone pile in each one's place; more clumps gather along fences, path edges, lamps and trees.
  The clumps sway (0.035). h002: 146 clumps, 16 stone piles, 20 leaf piles, 5 loose drifts; h001: 305 clumps, 30 stone
  piles, 57 leaf piles, 9 drifts. Rerunning the script rewrites the blocks (seeded, so the same places).
  - h001's clumps are their own set: its lawn is mostly `ogsh0000`, which draws teal (the texture pack's grade follows
    the original's), and the shared yellow-green blades stood out on it as olive-brown. Measured in game under the same
    light: the tufts at r/g 0.82, b/g 0.54, the lawn round them at r/g 0.47, b/g 0.94. `H001_GRASS` scales the green
    blades by red 0.57, blue 1.74 (dry ones part way); afterwards the tufts measured 0.077 0.141 0.130 against the lawn's
    0.065 0.137 0.130. Measured with the pilot texture pack on: if its `ogsh0000` grade changes, measure again.
- Shell grass (`fuzz` rules, both hubs): 8 cm, 16 layers on the lawn textures (`ogsh0000`
  `tex1_128x128_b39208d826410c1c_44009f5a60a33c02_9`, `oflg0002` `tex1_128x128_93a4b115142d80bb_14`), and with `green`
  on the path tiles that have grass painted round the gravel (h001: `ofle0101`, `end_path02`; h002: `end_path01/02`,
  `mix_path01/02`). Without the path tiles' rules a flat strip of painted grass showed between the blades and the
  gravel. How it got here, in order of what the user saw: rows (the grid was axis-aligned: now turned and jittered);
  stutter while moving (the blade test ran after the TEV: now first, `discard` before any texture is sampled, back to
  8.33 ms p95 under 8.5); a darker circle round the camera (shells skipped by distance: removed, every shell drawn);
  a line across the lawn just past Scooby (the shells wrote depth, and the AO read their 8 cm steps: now no depth
  write). The lawn rules have no `green`: a plain lawn's olive texels straddle the cut and its mipmaps changed the
  blade count at set distances, which also drew lines.
- With the texture pack (`no100f-texture-pack`, linked into `Play/UserData/texture_packs/00-pilot`): any pack file whose
  key a light file hides only shows with Reimagined off: today the round crowns, round shrubs and rose bushes (h001),
  the cypresses, the treeline cards and bands, the flat tree cards (h002), the tuft cards, the pebble patches, and h002's
  sky band. The `green` rules read the drawn colours, the
  pack's when it is on: a regrade of the path tiles' verges changes where blades grow (blades need
  `(g - max(r, b)) / g` of 0.04), and gravel must stay grey. The pack's level folders (`pack/h001/`) are a game change
  on this branch (b789be3).
- Quality (2026-12-20), what is left open:
  - F10 > Extras > Reimagined quality was used once by a person (2026-12-20: medium, low and high in h002, then
    h001; each change read the scene again at once and `reimagined_quality` was saved, no errors in the log). Beyond
    that it was checked through the dev command, the saved setting at startup and the settings-table test.
    RecompLauncher's side is only its entry in `recomplauncher.json`: not tried in the launcher.
  - What the levels leave out is a first pass, judged from screenshots of both hubs at 720p. Medium is still heavy on
    a weak GPU (56 ms a frame against low's 30 on the integrated Radeon): what is left there is per pixel. The moon's
    shadow lookup and each lamp's run for every lit pixel, and the shell grass draws the lawn once per layer. Next
    things to try, none tried: fewer moon-shadow taps at low and medium, the 2 lamp maps at 512 for medium (the run
    that would have timed it never finished), no shell grass at medium, a lower `far`.
  - At low the lamps cast no shadows at all and the lawn has no blades; the grass clumps and extra firs it drops are
    every second one, not chosen by where they stand.
  - h001's firs and h001's and h002's own forest lines have no `quality` marks: only h002's "more firs" block and
    both ground-cover blocks do (their scripts write the marks). A new level's file needs its own (see "Adding a
    level").
  - The lighter models (`*_lite.obj`) are used at medium and low alike; there is no third, lighter set, and the firs,
    grass clumps, leaf and stone piles have no lighter model.
  - Switching the level keeps every scene read so far (per file and level, a few MB each): never freed, as before.
  - The integrated Radeon lost its device twice while testing (`DXGI_ERROR_DEVICE_HUNG`), both times with another
    game running on the PC, once on the build before these changes and once with Reimagined just switched off. Not
    seen on the RTX 3090 or with the PC otherwise idle; not explained.
  - A release needs a line for the setting, and its package the new `*_lite.obj` and `forest_canopy_h002_*.obj`
    files (`stage-assets.py` copies every `.obj` in `reimagined/`; only `Play/` was run).
- Not checked yet: Scooby's footprints behind the fire in play; snacks spinning in motion; a release package and a
  Linux build with the light files; h002's grass clumps against its lawn (its upward ground is mostly `ogsh0000` too,
  so they likely stand out the way h001's did).
- Later, as discussed: the moon placed relative to the gate.

### Related: level geometry and texture research (2026-11-11 to 11-18, not ported)

Earlier research, on the since-deleted branch `research/level-textures`, looked at changing a level's own data so its
textures work differently: changing some of a level's geometry, and replacing textures inside the level file instead of
through a texture pack. It fits Reimagined's aim, but it can't be ported over as is: it edits level data, while
Reimagined is drawn on top of the original renderer and leaves the level files alone. Bringing it in means working out how the two
would combine first.

- What it found: a level is one `.HIP` holding three RenderWare world (BSP) assets (visible, visual-only, collision-only),
  64x64 tiles repeated across surfaces, baked vertex colours and no lightmaps; materials find textures by name hash,
  while texture packs key by the picture's bytes. Replacing a texture in place looked plausible (an h001 checkerboard
  test was written); replacing a level's geometry was untested, and h001's main BSP alone (2 MB) is over the 1 MiB patch
  budget.
- The only committed piece was `Hip.replace` in `tools/debug/game/hipedit.py` (swap an existing asset's bytes, keeping
  later offsets aligned); the maintainer keeps it as a patch with the research.
- The full report, the level exporter for Blender and the test scripts are the maintainer's local research (game data
  stays out of the repo). Ask for them before picking this up.

## Adding a level

1. Make `reimagined/<level>.txt` with just a `moon` line and copy it into `Play/reimagined/` (`common.txt` already gives
   the look, the sky, and the game-wide textures). Go to the level and turn Reimagined on.
2. Find the level's own keys (`textures all`, `texhl`): `hide` its sky band; mark painted backdrops `unlit`.
3. Lamp posts: `lampfind tex1_64x64_f3267f25b29cb776_14`, look round the whole level with the free camera (a sweep of
   straight-down poses works, since a post is only gathered while it is drawn), then `lampfind` writes one `lamp` line
   per post to `Play/devmenu_lamps.txt` (foot, ground, and how far the head leans). Paste them in, then check each one
   against the old post with Reimagined off and on: in h001 the finder was wrong (see the known limits). Where it is,
   centre a straight-down camera over each magenta old post (`find` on its texture) and use the camera's x z.
4. Point the `moon` where the level's painted moon was.
5. Check with the game as made: with Reimagined off the level must be unchanged.
6. Quality: what `common.txt` changes by level (shadow maps, shell grass, lighter models) applies to every level. If
   the file stands many models, put the ones the level can do without after a `quality medium+` line and end with
   `quality all`; give a heavy new model a `<name>_lite.obj` beside it. Look at all three levels
   (`reimagined quality low|medium|high`) and time them on a weak GPU ("Working on it").
7. Commit the file; `stage-assets.py` ships it. Update this file's list of levels and `docs/playing.md`.
