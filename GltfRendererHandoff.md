# JA2 1.13 tactical 3D characters • engineering handoff

Snapshot taken 16 December 2026 in the author's Windows checkout. This file is for the next coding assistant. Keep it with the source and game data. Start with sections 1–3, then follow the symbols for the problem at hand.

## 1. What to preserve

JA2 still chooses the soldier's state, animation surface, gameplay events, movement, facing, terrain and depth. The renderer samples a rigged character and its equipment, lights the complete pose, and turns it into small cached sprites for JA2's tactical blitter. The objective is a modular character that belongs alongside the original art, with no visible equipment loss or hitch when a squad turns or changes gear.

- Work directly in `I:\Modding\Jagged Alliance 2\Source`. The chat's default working directory may be unrelated. No isolated checkout, generated preview files or second deployment directory.
- The owner makes and exports meshes, rigs, actions and textures. Do not install Blender, edit their .blend, create placeholder art or overwrite exports unless specifically asked. Source and data integration, diagnostics and performance work are the coding assistant's role.
- Use **MSVC x86 Debug** for development and performance checks. Keep GPU acceleration optional and the CPU path functional. Preserve the vanilla and Logical Body Types fallbacks.
- Prefer the existing JA2 XML, INI and VFS conventions. Keep examples accurate in the active files. No separate skeleton file, mandatory conversion pipeline, PBR dependency or per-merc light rigs.
- Keep gameplay timing independent from visual sampling. Do not assign a rifle pose to empty hands to cover a missing animation.
- Check current files and Git before editing. Treat this as a dated snapshot. Preserve user edits, binary assets, configuration and save games. Do not commit or reset on the user's behalf without direction.

### Working tree at handoff

Branch `taro-3d-characters`. HEAD **`7bb0d2026`** (“Add fallback hand models for soldiers”) includes the recovery work in [GltfSoldier.cpp](TileEngine/GltfSoldier.cpp) and [CharacterModels.xml](gamedir/Data-1.13/TableData/CharacterModels.xml). Its parent `bdd38bcd2` adds sling rendering and stance animations. Git reported no divergence from the local origin tracking ref at inspection. The owner committed the fallbacks. Only `gamedir/Ja2.ini` and `gamedir/Data-1.13/Ja2_Options.INI` showed local edits before this document was created. Leave those alone.

For a new checkout verify that the fallback commit is present with `git merge-base --is-ancestor 7bb0d2026 HEAD` (exit 0 means present). Inspect `git show 7bb0d2026`, `HandDefaults`, `PlaceSling`, `FrameSpan::Pose`, the XML `hands` rules and the animation GLBs. This document may be transferred separately from the branch.

## 2. First ten minutes

Run from PowerShell. These are inspection commands.

```powershell
Set-Location -LiteralPath 'I:\Modding\Jagged Alliance 2\Source'
git status -sb
git log -1 --oneline
git diff -- TileEngine/GltfSoldier.cpp gamedir/Data-1.13/TableData/CharacterModels.xml
git diff --cached --stat
python tools/CheckGltfRig.py
Get-Content gamedir/GltfPreload.log -Tail 5
```

The Python checker reads the body and every mapped action, including nested sets. It passed **13 of 13** mappings for REGMALE at this snapshot, each with 183 animation targets. It checks hierarchy and clip selection. It cannot certify weights, actual skin deformation, item matching, material appearance or in-game behavior. For a new clip use `python tools/CheckGltfRig.py "gamedir/Data-1.13/ANIMS/Gltf/Animations/stand rifle walk.glb"`. Add `--clip "Exact Name"` for a named clip in a multi-action file.

### Build and run

The existing Ninja tree is `build/msvc-debug`. From the checkout root in PowerShell, use the installed Visual Studio environment in the same child shell as CMake.

```powershell
cmd.exe /d /c 'call "C:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\Auxiliary\Build\vcvarsall.bat" x64_x86 && cmake --build build/msvc-debug --target JA2'
```

If the tree is absent, run `cmake --preset msvc-debug` in that x86 developer environment first. Inspect [CMakePresets.json](CMakePresets.json) and the existing CMake cache before reconfiguring. The target writes `gamedir\JA2.exe`. Launch with `gamedir` as working directory. Check for a running game before linking and let the owner close it if necessary. Do not kill their process.

The active `gamedir/Ja2.ini` selected `vfs_config.JA2113.ini`. Data paths below are relative to `gamedir/Data-1.13`. Verify VFS priorities if a change appears ignored. Mods can replace entire XML tables. Restart the game after changing GLBs, textures, XML or item data. The INI has its own reload path.

### Reading order

| Resource | Purpose |
|---|---|
| [GltfSoldierGuide.md](GltfSoldierGuide.md) | Existing artist and modder guide. Predates some sling, transition and fallback changes. Check live code for differences. |
| [Interactive state and surface browser](AnimationStateSurfaceReference.html) and [text reference](AnimationStateSurfaceReference.md) | Look up JA2 state/surface combinations. A base table entry is a candidate before item, water and other substitutions. |
| [MercenaryAnimationCoverage.md](MercenaryAnimationCoverage.md) | Production checklist and Photobooth candidates. Historical coverage estimates are not a live list of implemented clips. |
| [CharacterModels.xml](gamedir/Data-1.13/TableData/CharacterModels.xml) | Bodies, materials, gear, model families, selection rules, defaults, filters and variants. Supersedes the old separate mesh and equipment tables. |
| [CharacterEquipmentAssignments.xml](gamedir/Data-1.13/TableData/CharacterEquipmentAssignments.xml) | Optional per-mod compatibility groups. The shipping examples here are commented out. |
| [CharacterAnimations.xml](gamedir/Data-1.13/TableData/CharacterAnimations.xml) | Set inheritance, overrides, timing, offsets and state/surface bindings. Count active elements, not examples in comments. |
| [CharacterRenderSettings.ini](gamedir/Data-1.13/ANIMS/Gltf/CharacterRenderSettings.ini) | Camera, sling, appearance, lighting, backend, performance and debug polling. Replaces Soldiers.txt. |
| [CheckGltfRig.py](tools/CheckGltfRig.py) and [ExportCharacterAnimations.py](Utils/ExportCharacterAnimations.py) | Read-only Python rig check and optional Blender batch helper. The exporter currently iterates direct root Animation children. The live mappings are nested under AnimationSet. Audit that mismatch and multi-clip destinations before recommending batch export. |

## 3. Latest work and immediate next steps

The owner reported that Shadow carrying item **608** lost his vest and helmet when the AK export lacked its rig. The file parsed, so the file-level fallback considered it usable. Later, mesh preparation found no compatible skinned geometry and aborted the entire pose. The current implementation separates these failures.

1. `Config::IndexEquipment` builds slot-specific candidates. `Equipped` prefers the first available or pending file. A completed load failure allows another binding. A failed hand binding can still supply an action set when no model loads.
2. `HandDefaults` reads the real hand slots, `IC_GUN`, weapon class and `ItemIsTwoHanded`. It interns ready fallback lists. Pending assets are reconsidered. `MakeSpriteKey` leaves unavailable attachments out of worker snapshots. A later load produces a distinct key.
3. `PrepareFrame` tries each attachment independently. On failure it removes just the parts appended by that attempt. A failed variant cannot hide a body mesh. The renderer fills each unoccupied hand from its compatible defaults, prepares the body, then restores body-first depth tie order. An invalid body or animation still fails the whole 3D pose.
4. `SpriteKey::Base()` drops individual gear and keeps the hand defaults. Those defaults participate in equality, hashing, preload deduplication and worker asset capture. A cached shared pose can therefore display a generic item without baking each merc's outfit. The base is a temporary substitute, separate from a successfully recovered dressed frame.

Current final rules in CharacterModels.xml are

```xml
<Rule hands="2" family="GenericRifle" />
<Rule hands="1" family="DefaultPistol" />
<Rule hands="1" family="DefaultPistolLeft" />
```

Two-handed defaults try class rules first. RIFLECLASS and MGCLASS use GenericRifle (FN-FAL), SMGCLASS uses MP5 and SHOTGUNCLASS uses GenericShotgun. The final two-hand backup is GenericRifle. The one-hand emergency lists are independent of class, including for one-handed SMGs. Normal specific and class bindings may still win before emergency recovery. Offhand recovery checks the second slot and excludes a two-handed main item. Empty hands should stay empty.

**Open asset dependency.** The owner will supply `ANIMS/Gltf/Meshes/default pistol.glb`. This file is intentionally absent. Both configured families reference that one rigid, socket-local model through `weapon.r` and `weapon.l`. Confirm the author's export convention before integrating it. For weighted exports remove the explicit socket and provide appropriate hand-specific bindings. A right-hand weighted mesh will not automatically switch hands. There are no dedicated pistol actions in the active XML. A fallback model cannot create a missing clip or surface mapping.

**Next useful validation.** Test the current Debug executable in a real save. Verify Shadow's corrected AK, vest and helmet, then test a missing or invalid specific model with an isolated in-memory test fixture. Avoid damaging the author's GLBs. Try a broken class default as well. Validate the returned parts or pixels, since a cached key by itself cannot prove all attachments rendered. Add a repeatable regression test if continuing this work.

Prior temporary C++ checks sampled three times in each of 13 actions. They exercised missing assets, removed skinning, malformed indices after partial preparation, preserved vest/helmet, distinct shared defaults and one/two-hand socket attachment using an in-memory substitute. All 39 pose cases passed. Earlier sling testing exercised 312 combinations of four models, 13 actions, three times and two offsets. These were temporary harnesses with test doubles, not a committed suite or an in-game visual pass. The Debug build linked successfully after the recovery changes. The owner has tested earlier GPU movement and gear changes. Do not claim full gameplay validation of the latest recovery or one-handed art.

## 4. Runtime map

Most implementation lives in [TileEngine/GltfSoldier.cpp](TileEngine/GltfSoldier.cpp). Search by symbol. Line numbers move frequently. The public interface is [GltfSoldier.h](TileEngine/GltfSoldier.h).

| Entry point | What happens |
|---|---|
| [Strategic/strategicmap.cpp](Strategic/strategicmap.cpp) and [Ja2/SaveLoadGame.cpp](Ja2/SaveLoadGame.cpp) | Call `PreloadGltfMovement` on sector entry and save load. |
| [Ja2/gameloop.cpp](Ja2/gameloop.cpp) | Poll settings before tactical drawing and call `ServiceGltfWarmup` after presentation. Publish asset changes between frames. |
| [Tactical/Animation Control.cpp](Tactical/Animation%20Control.cpp) | `DetermineSoldierAnimationSurface` resolves the actual surface. Inspect item substitutions, water, stance, body and direction here. |
| [TileEngine/renderworld.cpp](TileEngine/renderworld.cpp) | Calls `DrawGltfSoldier` for eligible visible dynamic mercs, including supported multi-tile draws. A false result leaves the existing Logical Body Types or STI path available. |
| [TileEngine/GltfGpu.inl](TileEngine/GltfGpu.inl) and [GltfSpriteShader.inl](TileEngine/GltfSpriteShader.inl) | Offscreen D3D11 resources, instancing, shaders, readback and GPU failure handling. Included by the renderer. |

### From a request to a pixel

1. `SoldierConfig()` and `SoldierRenderer()` own the long-lived configuration, loaders and rendering services. `DrawGltfSoldier` resolves equipment, clip, clock, surface frame range, sample time and direction. Bounds and draw passes must observe the same clock, assets and settings.
2. `SelectAnimation` selects a clip. `MakeSpriteKey` ties it to a body, ready gear and hand defaults. No ready body or clip means the tactical caller can still render the original sprite.
3. `FacingRenderer::RequestDraw` checks the exact cache entry and schedules visible and upcoming work. On misses it looks for compatible prior/recent views, the first pose of the same appearance, then shared base poses. Synchronous demand is available when asynchronous rendering or caching is disabled.
4. `MakePose` copies body nodes, remaps parents and samples named channels. `PrepareMesh` resolves weighted joints or a rigid transform. `PrepareFrame` assembles a complete `PosedFrame` shared by all requested facings. Body and equipment participate together in depth, lighting and occlusion.
5. The GPU or CPU rasterizes small orthographic views. `SpriteRaster::Finish` applies grading, fractional pixelation and outline, then crops body and ground shadow separately. The internal view is 256 × 256, anchored at 128. Extreme scale or offsets can clip the result.
6. The blitter combines the two layers with JA2's 16-bit surfaces. Ground coverage darkens existing pixels. The body resolves profile colors and respects Z testing, Z writes, obscured drawing, clipping and multi-tile depth strips anchored to the original STI. Dirty bounds include the shadow. Preserve `measureOnly` behavior and call ordering when extending it.

## 5. Animation contract

The only active body mapping is REGMALE → `Photobooth_RGM.glb`. The current `ak`, `smg` and `shotgun` sets inherit `rifle-standard`. They can override individual states. They do not yet have distinct full action libraries. The table below lists active state rows, including the owner's current speed choices.

| State | Surface | File under ANIMS/Gltf/Animations | Mode and speed |
|---|---|---|---|
| STANDING | RGMSTANDING | stand rifle idle.glb | independent 0.6, forward −2.2 |
| WALKING | RGMBASICWALKING | stand rifle walk.glb | normalized 1 |
| RUNNING | RGMRUNNING | stand rifle run.glb | normalized 1 |
| KNEEL_DOWN | RGMCROUCHING | stand to crouch.glb | normalized 1, once |
| KNEEL_UP | RGMCROUCHING | crouch to stand.glb | normalized 1, once |
| CROUCHING | RGMCROUCHING | crouch rifle idle.glb | independent 0.3 |
| START_SWAT | RGMSNEAKING | crouch rifle walk start.glb | normalized 1, once |
| SWATTING | RGMSNEAKING | crouch rifle walk.glb | normalized 0.9 |
| END_SWAT | RGMSNEAKING | crouch rifle walk end.glb | normalized 1, once |
| PRONE_DOWN | RGMPRONE | crouch to prone.glb | normalized 0.6, once |
| PRONE_UP | RGMPRONE | prone to crouch.glb | normalized 0.6, once |
| PRONE | RGMPRONE | prone rifle idle.glb | independent 0.2 |
| CRAWLING | RGMPRONE | prone rifle crawl.glb | normalized 1 |

**Selection.** `FindClip` checks profile plus main-hand item, item alone, profile alone, conditional variants, normal gear sets and global rows. Main hand has priority within the gear passes. Sling never selects a clip. Within a set the exact state/surface wins over the state-only row, then the parent set is consulted. Prefer exact surfaces where hands or stance matter. An explicit `clip` must match one unique GLB animation name. With no clip or `clip="*"`, a single action is automatic. Multiple actions require an exact unique `action` match. Separate files and multi-action GLBs are supported.

**Timing.** Start defaults to the earliest input key unless `start` is set in seconds. Legacy uses frame/fps and requires positive fps. A speed attribute on legacy rejects the row. Normalized maps JA2 frame progress onto clip duration. Loops exclude the repeated end pose. One-shots use count minus one intervals and clamp. Independent uses elapsed game time, speed and fps-quantized samples. Non-legacy fps defaults to 24. `PlaybackClock` tracks clip and soldier identity, pause, and loop crossings for scaled normalized playback.

**Shared surfaces.** `PlaybackFrames` inspects scripted frame codes for special ranges. Rising states can walk a vanilla sheet backwards. `FrameSpan::Pose` lets the dedicated exported clip play forwards. Preserve separate start/stop and rise/lower actions even when their frames resemble reversals. Check transitions at speeds below 1. A one-shot can leave its JA2 state before reaching the GLB endpoint. Also check fractional loop speeds over several cycles. The preload audit counts scheduled samples and cannot establish every later fractional phase is warm.

## 6. Geometry, equipment and texture rules

- The body supplies the authoritative skeleton. Animation channels target unique node names with matching immediate parent names. Matrix-only targets, missing parents, ambiguous names, morph weights and cubic spline animation are failure points. Use compatible Rigify export settings across body and clips. Do not prescribe “deform only” without checking that the required named nodes survive.
- `Asset` uses bundled [cgltf](TileEngine/cgltf.h). Read limit is 32 MiB per file. One buffer at most, no required extensions. Binary GLB is the normal route. An external buffer path also exists. WIC decodes images. Triangle primitives, at most 65,536 positions and 393,216 indices per primitive, and the first four joint influences in JOINTS_0/WEIGHTS_0 are the relevant limits. Test actual scene cost before treating format ceilings as sensible art budgets.
- A skinned mesh normally uses the default socket marker `-`. Export the rig with weighted gear. Blender vertex groups alone do not provide runtime joints. Explicit `socket` takes rigid geometry in bone-local coordinates. `rigidFallback` moves an unskinned body-space mesh by the animated bone's rest-to-pose delta. These two coordinate conventions are different. Existing vest and pack fallbacks use DEF-spine.003, the helmet uses DEF-spine.006.
- DirectXMath uses row vectors. glTF coordinates for these exports are Blender (X, Z, −Y). Keep inverse bind × posed joint order. Normals use inverse transpose. Test rotations as well as standing still.
- The new-inventory sling is `GUNSLINGPOCKPOS`, slot 12. It uses explicit sling rows or reused hand candidates. The Empty `Shoulder weapon position` is parented to DEF-spine.003. `PlaceSling` treats the rest mesh as rigid, centers the full model along Blender Y, preserves lateral and vertical offsets relative to the rest `weapon.r`, then applies local offsets and the posed Empty. Missing Empty skips the sling. INI offsets are local meters, ±2, with 0.01 equal to 1 cm. This is separate from the hand fallback list.
- Matching order within a slot is direct Gear item, Items.xml VisualFamily, numeric mod assignment then numeric Rule, exact long/short/weapon names, longest prefix, class, then overall hands rules. `szLongItemName`, `szItemName` and `szWeaponName` support mod compatibility. Use families for common appearances. Inspect `EquipmentFilters::Compile` and `Evaluate` for set conditions, mesh substitution, extra mesh, body hiding and set overrides. Linked combat and full packs can collapse to one identical visual.
- The shared image mapping uses material `gradient palette` and `ANIMS/Gltf/Textures/gradient palette.png`. Preserve material names and UVs when exporting without images. Embedded base-color textures are also supported. Reuse shared external textures to avoid duplication.
- Untextured body material slots resolve pants, shirt/vest, skin/body/face and hair case-insensitively. A mapped texture or explicit material color bypasses profile recoloring. Gear never inherits the body's palette by accident. Inspect `BodySlot`, `MakePaletteRamp`, `ColorsFor` and `ResolveColor` before changing the packed pixel format. Recoloring happens during blit so different profiles can share geometry-derived sprites.

## 7. Rendering, tuning and performance

Camera projection is orthographic. Current scale 28.656716 pixels per model unit, north yaw 135.40665°, elevation 30°, direction step −45°, camera offsets 1.6 and 1.8 pixels. Increase SCALE to enlarge. Separate per-animation forward/right offsets rotate with facing. The original Blender reference was 60° X rotation and orthographic scale 6.7. Those numbers use a different convention from the in-game scale and elevation.

Light 1 is the Photobooth sun at Blender Euler (10, 5, −90) degrees. The rim lights use (37.6262, −4.21643, −80) and (37.6262, −4.21643, 190). Keep the primary light first for ground projection and self-shadowing. There is one shared lighting configuration. Body and equipment can have separate curves and grading while sharing depth and shadows. Ambient applies after the tone curve. Check both CPU and HLSL when changing illumination. Fractional PIXEL_SIZE and OUTLINE_WIDTH are supported. OUTLINE_STRENGTH is 0–1. Multiply is the default outline mode. Darken remains available.

`LIVE_RELOAD = TRUE` and `RELOAD_INTERVAL_MS = 500` are active. `SettingsWatch` watches the INI and optional `CharacterRenderSettings.Override`, waits for stable content and rejects malformed values or missing previously seen scalar keys. A valid change clears rendered caches and replans the sector. Reset values instead of deleting scalar lines while testing. Restart to re-enable polling after disabling it.

### Ownership and caches

- The game thread resolves VFS paths, soldier inventory, animation surfaces, asset publication and cache insertion. `ModelCache` queues reads and background parsing/decoding. Ready model storage must remain valid while jobs or keys reference it. `WarmSources` snapshots settings and references to ready models and textures. Never dereference live soldiers or call VFS from raster workers.
- `FacingRenderer` prioritizes visible requests, schedules upcoming frames and background movement, and collects completed jobs. One posed frame can serve eight directions. Identical appearances can reuse completed or in-flight sprites. Different outfits retain full geometry for occlusion. There is no general reuse of independently shaded vest or helmet sprites.
- `GltfGpu::Draw` uses a shared D3D11 immediate context under a mutex, instanced directional views and a separate row for ground coverage. Staging readback can yield the lock. The CPU path uses `DrawFacing`, `BuildSunDepth`, `RasterTriangle` and `RasterShadow`. AUTO prefers GPU. GPU can still fall back on failure. CPU forces software. Check the log for actual backend usage.
- `SpriteKey` includes body and animation identity, sample time, direction, canonical gear, default list and base flag. If adding a visual input, update canonicalization, equality, hashing, preload deduplication, worker capture and invalidation together. Otherwise two outfits may alias or a previous pose may leak into another state.
- The cropped sprite cache is 64 MiB in the active INI. The compiled default is 32 MiB. Protected base entries are capped at one quarter of the budget. This is a finite cache. The GPU texture cache has separate accounting, as do GLBs, decoded images, staging surfaces and worker scratch memory. The executable is 32-bit.

### Loading and diagnosis

Current settings use ASYNC_RENDERING, RENDER_ALL_DIRECTIONS, BACKGROUND_MOVEMENT and WAIT_FOR_PLAYER_MOVEMENT enabled, 2 render workers, 4 preload workers and PRELOAD_BUDGET_MS 500. Worker settings accept 1–4. A 500 ms budget is **not a hard load-time limit**. With waiting enabled and a positive budget the loader can finish asset resolution, player movement cycles and first idle/aim poses beyond that time. Other idle frames, shared bases and turns can continue after loading. The tactical loading message is “Preparing character sprites...”.

`PlanSector` checks living active in-sector mercs with mapped bodies. The movement list includes walking, running, crawling, start/swat/end and all four stance transitions. Idle and aim candidates require matching mappings. `WarmUntil` audits required movement keys. `ServiceGltfWarmup` revisits player equipment roughly every 250 ms when background planning is enabled and capacity permits. Check `warmFull`, `baseFull`, eviction and pending queues if movement turns lose gear.

Historical sample from `gamedir/GltfPreload.log`, 16 December 08:02:31, A9 save load. Elapsed 2075.8 ms, 2592 GPU views, 0 CPU, 2496/2496 player movement views, 13.22/64 MiB, no pending assets, 13 pending base jobs and zero shared bases at the barrier. This illustrates deferred base work. It is not a benchmark of the latest commit. Compare identical saves, loadouts, INI and builds. Record cold and warm runs, time to usable movement, frame spikes, queue depth, cache pressure and GPU HRESULT.

## 8. Regression checklist and unfinished work

| Symptom or test | Inspect first | Expected behavior |
|---|---|---|
| Vanilla sprite unexpectedly | VFS, body type, actual state and surface, FindClip, clip names, MakePose, requested view | Unsupported cases still use the legacy path. A single bad attachment should not invalidate the body. |
| Correct body but missing item | Inventory slot, item flags, family resolution, path, skin attributes, sockets, weighted joint names, material alpha | Correct class or hand substitute where available. Other equipment stays. |
| Turn during group movement | A9 save with several REGMALE mercs and a vanilla female, all eight directions, run, walk and swap packs | No blocking raster work on the normal async draw path. Compare actual visibility against log coverage. |
| Stance pop or backwards motion | Shared surface range, descending steps, loop flag, clip endpoint, playback speed | Test both directions through stand, crouch and prone, plus crouch start and stop. |
| Wrong colors or bright pixels | UVs, decimation artifacts, material names, profile slots, palette image, CPU/GPU parity | Distinguish broken geometry from shading. Compare two profiles wearing identical gear. |
| Shadow trails or clipping | Dirty bounds, depth strips, obscured draws, offset, first light and shadow mask | Test near walls, fences, roof edges and prone multi-tile poses. |
| Reload appears ignored | Override file, VFS, stable full INI, validation, polling and cache reset | A small visible setting change should refresh without a restart. Restore the owner's values. |

**Roadmap, subject to the owner's priorities**

1. Finish one-handed content integration when the owner supplies assets. Test right, left, dual, switching to two hands, unarmed and absent files. Keep per-hand and shared-base tests reproducible.
2. Expand basic animation coverage with state-specific mappings and body types. Investigate non-unit normalized speeds across multiple cycles and the nested-set export helper. Avoid broad global mappings that steal unrelated states.
3. For aiming and firing, distinguish gameplay states even when the vanilla STI is shared. Preserve JA2 event timing. Camera-facing textured effects attached to exported nodes were discussed. No completed effect system is assumed.
4. Wading, swimming, wakes, animation-bound blood effects, expanding pools and corpse rendering remain design work. Existing world blood is separate. The owner proposed caching unequipped corpse poses in eight directions, handling head variants and keeping rotten bodies vanilla. No disk cache is assumed.
5. Measure Debug performance at larger unit counts before making further batching changes. Keep full-pose occlusion, profile colors, default hands, bounds and fallbacks in the acceptance criteria.

For each change, report the files touched, the exact build and tests run, what still needs the owner's art or a real game session, and any assumptions. Keep the existing guide and XML examples consistent when the user-facing contract changes.
