# JA2 1.13 tactical 3D characters • engineering handoff

Snapshot taken 17 December 2026 in the author's Windows checkout. This file is for the next coding assistant. Keep it with the source and game data. Start with sections 1–3, then follow the symbols for the problem at hand.

## 1. What to preserve

JA2 still chooses the soldier's state, animation surface, gameplay events, movement, facing, terrain and depth. The renderer samples a rigged character and its equipment, lights the complete pose, and turns it into small cached sprites for JA2's tactical blitter. The objective is a modular character that belongs alongside the original art, with no visible equipment loss or hitch when a squad turns or changes gear.

- Work directly in `I:\Modding\Jagged Alliance 2\Source`. The chat's default working directory may be unrelated. No isolated checkout, generated preview files or second deployment directory.
- The owner makes and exports meshes, rigs, actions and textures. Do not install Blender, edit their .blend, create placeholder art or overwrite exports unless specifically asked. Source and data integration, diagnostics and performance work are the coding assistant's role.
- Use **MSVC x86 Debug** for development and performance checks. Keep GPU acceleration optional and the CPU path functional. Preserve the vanilla and Logical Body Types fallbacks.
- Prefer the existing JA2 XML, INI and VFS conventions. Keep examples accurate in the active files. No separate skeleton file, mandatory conversion pipeline, PBR dependency or per-merc light rigs.
- Keep gameplay timing independent from visual sampling. Do not assign a rifle pose to empty hands to cover a missing animation.
- Check current files and Git before editing. Treat this as a dated snapshot. Preserve user edits, binary assets, configuration and save games. Do not commit or reset on the user's behalf without direction.

### Working tree at handoff

Branch `taro-3d-characters`, reviewed through **`7e6bac8fa`**. The previous handoff landed in `379b1d9f9`. Review `git diff 379b1d9f9..7e6bac8fa` for the intervening engine, shader, asset and data changes. Existing local edits to `gamedir/Ja2.ini` and `gamedir/Data-1.13/Ja2_Options.INI` are unrelated. Leave them alone.

Check `git merge-base --is-ancestor 7e6bac8fa HEAD` before assuming the features below are available. Section 5 covers new content and missing exports. Section 7 covers the renderer, diagnostics and measured results. Section 8 lists next steps.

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
Get-Content gamedir/GltfRuntime.log -Tail 12
```

The Python checker reads the body and every mapped action, including nested sets. On 17 December it reported **16 PASS and 10 FAIL** for REGMALE. All ten failures were missing files listed in section 5. Expect a nonzero exit until those exports arrive. It checks hierarchy and clip selection. It cannot certify weights, actual skin deformation, item matching, material appearance or in-game behavior. For a new clip use `python tools/CheckGltfRig.py "gamedir/Data-1.13/ANIMS/Gltf/Animations/stand rifle walk.glb"`. Add `--clip "Exact Name"` for a named clip in a multi-action file.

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

## 3. Equipment recovery and shared defaults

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

**Pistol asset present.** `ANIMS/Gltf/Meshes/default pistol.glb` is tracked. DefaultPistol and DefaultPistolLeft share it through `weapon.r` and `weapon.l`. Verify socket alignment in both hands. A fallback model cannot supply missing pistol actions or surface mappings.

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
| [Soldier Control](Tactical/Soldier%20Control.cpp) and [Soldier Ani](Tactical/Soldier%20Ani.cpp) | Restart firing visuals on ANIM_FIRE and notify the renderer of individual shot events. See section 5. |
| [TileEngine/GltfGpu.inl](TileEngine/GltfGpu.inl) and [GltfSpriteShader.hlsl](TileEngine/GltfSpriteShader.hlsl) | Offscreen D3D11 resources, instancing, shaders, readback and GPU failure handling. The GltfShaders target uses Windows SDK FXC to regenerate six embedded headers when the HLSL changes. Set JA2_FXC to the compiler path if detection fails. |

### From a request to a pixel

1. `SoldierConfig()` and `SoldierRenderer()` own the long-lived configuration, loaders and rendering services. `DrawGltfSoldier` resolves equipment, clip, clock, surface frame range, sample time and direction. Bounds and draw passes must observe the same clock, assets and settings.
2. `SelectAnimation` selects a clip. `MakeSpriteKey` ties it to a body, ready gear and hand defaults. No ready body or clip means the tactical caller can still render the original sprite.
3. `FacingRenderer::RequestDraw` checks the exact cache entry and schedules visible and upcoming work. On misses it looks for compatible prior/recent views, the first pose of the same appearance, then shared base poses. Synchronous demand is available when asynchronous rendering or caching is disabled.
4. `SharedPreparation::Evaluate` obtains body and clip bindings. `MakePose` copies rest nodes, remaps parents and samples indexed channels. `PrepareFrame` assembles body and valid gear, applies replacement and hide rules, and builds the GPU joint palette when enabled. All pieces participate together in depth, lighting and occlusion.
5. The logical image remains 256 × 256 with origin 128. Physical rendering defaults to 128 × 128 with expansion on overflow. GPU compute normally grades, outlines, pixelates, crops and packs the sheet. CPU finishing uses `SpriteRaster::Finish`. Extreme offsets can exceed even the full canvas.
6. The blitter combines the two layers with JA2's 16-bit surfaces. Ground coverage darkens existing pixels. The body resolves profile colors and respects Z testing, Z writes, obscured drawing, clipping and multi-tile depth strips anchored to the original STI. Dirty bounds include the shadow. Preserve `measureOnly` behavior and call ordering when extending it. The main-hand flash is composited separately and contributes to dirty bounds.

## 5. Animation contract

The only active body mapping is REGMALE → `Photobooth_RGM.glb`. The current `ak`, `smg` and `shotgun` sets inherit `rifle-standard`. They can override individual states. They do not yet have distinct full action libraries. The table below lists rows with available files, including the owner's current speed choices.

| State | Surface | File under ANIMS/Gltf/Animations | Mode and speed |
|---|---|---|---|
| STANDING | RGMSTANDING | stand rifle idle.glb | independent 0.6, forward −2.2 |
| WALKING | RGMBASICWALKING | stand rifle walk.glb | normalized 0.9 |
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
| READY_RIFLE_STAND | RGMSTANDAIM | stand rifle ready.glb | independent 1.3, once |
| AIM_RIFLE_STAND | RGMSTANDAIM | stand rifle aim.glb | independent 0.3, loop |
| SHOOT_RIFLE_STAND | RGMSTANDAIM | stand rifle fire.glb | independent 4, once |

The XML repeats the same RUNNING/RGMRUNNING row twice. It appears once here. Keep both definitions consistent or remove the duplicate when editing that table.

### Fire, bursts and muzzle flash

The three standing rows share the vanilla surface but use distinct exports at 24 fps and `forward="-2.2"`. The owner confirmed the corrected aim and fire exports and transparent flash in game. The ready GLB and FN-FAL export have also changed since the old snapshot.

`EVENT_InitNewSoldierAnim` calls `RestartGltfFireAnimation` on entry to ANIM_FIRE. `NotifyGltfShot` passes soldier slot and unique ID. Preserve both hooks when changing rapid repeated shots. For `perShot="true"` export one recoil and recovery returning to the same pose, use independent playback and `loop="false"`. Each shot retriggers the visual. Keep JA2's actual rate of fire, bullet origin and hit logic independent.

**Expected missing exports** under `ANIMS/Gltf/Animations`. XML already provides 11 rows for these ten files. Missing clips use the normal sprite fallback.

| Surface | States | Files (.glb) |
|---|---|---|
| RGMSTANDAIM | STANDING_BURST, FIRE_STAND_BURST_SPREAD | stand rifle burst (shared) |
| RGMCROUCHAIM, RGMPRONE | CROUCHED_BURST, PRONE_BURST | crouch rifle burst, prone rifle burst |
| RGM_HIP_AIM | READY, AIM, SHOOT, BURST and UNREADY with suffix `_ALTERNATIVE_STAND` | stand rifle hip ready, aim, fire, burst, unready (repeat the prefix) |
| RGM_HIP_LOW | LOW_SHOT_ALTERNATIVE_STAND, LOW_BURST_ALTERNATIVE_STAND | stand rifle hip low fire, stand rifle hip low burst |

`flashFile` points to `ANIMS/Gltf/Meshes/muzzle flash rifle.glb`. `flashStart="2" flashEnd="4"` is a **one-based inclusive** clip-frame window, scaled with playback speed. Preserve the plane's intentional origin inset, local X/Z rectangle, full UVs and PNG alpha. The camera-facing plane uses `[Muzzle Flash] SCALE` × hand Family/Gear `flashScale` (each 0–10, default 1, zero disables). `WeaponAnchor` prefers an Empty named `muzzle flash position` case-insensitively. A unique decorated name such as `Muzzle flash Position - FN-FAL` works. Missing or ambiguous markers use a triangle-based estimate toward glTF +Z. Loose vertices are ignored. Check `needsAnchor`, `ShowFlash`, `FlashBillboard` and the per-cell anchor on cache hits, repeated singles, bursts and clipping. Test multiple shots without a pause.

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
### Worn items, attachments and replacement meshes

`CharacterModels.xml` accepts `placement="equipped"` (default), `"attachment"` or `"both"` on Family/Gear. Match the child's own ID or name under the slot occupied by its parent. Nested attachments work even without a parent model. Each matching family draws once. Inventory legality is still JA2's responsibility. Key slots include `vest` for armor, `legs`, `lbevest` (7), `leftholster` (8), `rightholster` (9), `combatpack` (10) and `backpack` (11). Holsters accept thigh packs. Check linked packs for duplicate visuals.

The KneePads, ElbowPads and UniformJacket families cover direct wear and attachments. `WearingKneePads` selects a Variant with `replaceBody="pants" bodyMesh="pants-kneepads"`. Match the exact body node and a declared Mesh ID. Export a weighted replacement with untextured `pants` material for profile colors and body lighting. Pads retain equipment lighting. Avoid a simultaneous hideBody rule. A failed replacement leaves original pants visible. The current Meshes folder lacks `knee pads.glb`, `elbow pads.glb`, `uniform jacket.glb` and `pants kneepads.glb`. These rules still need art and validation.

## 7. Rendering, tuning and performance

Camera projection is orthographic. Current scale 28.656716 pixels per model unit, north yaw 135.40665°, elevation 30°, direction step −45°, camera offsets 1.6 and 1.8 pixels. Increase SCALE to enlarge. Separate per-animation forward/right offsets rotate with facing. The original Blender reference was 60° X rotation and orthographic scale 6.7. Those numbers use a different convention from the in-game scale and elevation.

Light 1 is the Photobooth sun at Blender Euler (10, 5, −90) degrees. The rim lights use (37.6262, −4.21643, −80) and (37.6262, −4.21643, 190). Keep the primary light first for ground projection and self-shadowing. There is one shared lighting configuration. Body and equipment can have separate curves and grading while sharing depth and shadows. Ambient applies after the tone curve. Check both CPU and HLSL when changing illumination. Fractional PIXEL_SIZE and OUTLINE_WIDTH are supported. OUTLINE_STRENGTH is 0–1. Multiply is the default outline mode. Darken remains available.

`LIVE_RELOAD = FALSE` and `RELOAD_INTERVAL_MS = 500` are configured. Restart for INI changes while polling is off. `SettingsWatch` when enabled watches the INI and optional `CharacterRenderSettings.Override`, waits for stable content and rejects malformed values or missing previously seen scalar keys. A valid change clears rendered caches and replans the sector. Reset values instead of deleting scalar lines while testing. Restart to re-enable polling after disabling it.

### Ownership and caches

- The game thread resolves VFS paths, soldier inventory, animation surfaces, asset publication and cache insertion. `ModelCache` queues reads and background parsing/decoding. Ready model storage must remain valid while jobs or keys reference it. `WarmSources` snapshots settings and references to ready models and textures. Never dereference live soldiers or call VFS from raster workers.
- `FacingRenderer` prioritizes visible requests, schedules upcoming frames and background movement, and collects completed jobs. One posed frame can serve eight directions. Identical appearances can reuse completed or in-flight sprites. Different outfits retain full geometry for occlusion. There is no general reuse of independently shaded vest or helmet sprites.
- `GltfGpu::Draw` uses a shared D3D11 immediate context under a mutex, instanced directional views and a separate row for ground coverage. Staging readback can yield the lock. The CPU path uses `DrawFacing`, `BuildSunDepth`, `RasterTriangle` and `RasterShadow`. AUTO prefers GPU. GPU can still fall back on failure. CPU forces software. Check the log for actual backend usage.
- `SpriteKey` includes body and animation identity, sample time, direction, canonical gear, default list base flag and muzzle-anchor requirement. If adding a visual input, update canonicalization, equality, hashing, preload deduplication, worker capture and invalidation together. Otherwise two outfits may alias or a previous pose may leak into another state.
- `SPRITE_CACHE_MB = 256` (compiled default also 256). Shared bases have a quarter-budget cap. Eviction weighs age, use, recent demand and stale outfits, accounting for empty hands. Visible and concrete predicted work can reclaim cold entries. Broad warmup avoids churning a full cache. All memory pools share a 32-bit process.
- `COMPRESS_SPRITES = TRUE` enables lossless scanline runs after cropping. `CroppedLayer::Visit` clips and draws runs directly. Body words keep palette and coverage metadata, including black. Shadow runs represent binary coverage. Each layer retains raw storage if smaller. Worker completion compresses before publication, synchronous draws before insertion. `spriteSavedKiB` measures current savings, not cumulative throughput.

### Renderer changes by commit

| Commits | Behavior and maintenance notes |
|---|---|
| `d6f19117a`, `dd62fb274`, `f37b5c2c3` | Shot hooks and billboards, nested attachments, partial body replacement, burst playback and fallback/cache updates. See sections 3–6. |
| `bde2eaf1a`, `fd9801a42`, `15092b8e0` | Runtime and character diagnostics, outfit-aware eviction, weighted visibility and action priorities, deadline-based predictions, reserved worker capacity. |
| `2488bc5cf`, `b4357f052` | Start GPU setup during load alongside asset I/O. Pipeline staging readbacks with DXGI completion events and polling fallback. A reading worker frees a preparation lane but retains its staging texture until collection. |
| `3cc71f3af`, `9d0f37da0` | Shared skeleton poses, geometry, detailed profiling and precomputed bindings. See below. |
| `36f66bd8d`, `4e5d3cd43`, `d65983026` | Compute skinning, sheet-wide GPU post-processing and packing, adaptive canvas sizing. |
| `ed28565a0`, `9719534ac`, `23e023e21` | Persistent mesh buffers, multi-pose prediction and full-cycle preload sheets, compressed cache. |
| `7e6bac8fa` | Current INI tuning. Polling disabled, player waiting enabled, 500 ms preload, 32 MiB poses, Multiply outline strength 0.6, skin brightness 4 and body TONE_BLACK 0.5. |

### Shared preparation and GPU pipeline

1. `SharedPreparation` lasts one sector/settings generation. Workers retain their generation while finishing. `PreparationCache::Get` shares in-flight builds via call_once, using separate LRU budgets for skeleton poses and geometry (32 MiB each in this INI). Skeleton keys include body, clip and sample time. Geometry keys include the asset and binding. Bind geometry can omit pose time, CPU transformed geometry cannot.
2. `BodyBindings::Index` builds one bone-name index per body. `AnimationBinding::Bind` validates each body/clip combination once and retains sampler pointers, target indices and paths. Keep loaded GLBs alive and immutable. `MakePose` uses private node copies and remapped parents. Failed bindings remain invalid in the generation. The binding maps are outside poseKiB.
3. `GPU_SKINNING = TRUE` uses `BuildPalette` and SkinCS. Rigid sockets and slings use single-joint influences. `ResolveMeshes` retains immutable primitive vertex and index buffers under stable upload IDs, with a 32 MiB GPU LRU. `GPU_MESH_CACHE_MB = 0` streams instead. The palette and posed output ranges vary per draw. Preserve assembly order, joint offsets and per-cell sun bounds. GPU texture storage has its own accounting.
4. `GPU_POST_PROCESSING = TRUE` uses BoundsCS and PackCS. Each packed cell is 256 × 16 words with body and shadow bounds followed by pixels and mask. Packet overflow retries raw readback. Compact overflow checks actual posed vertices and displaced shadows. A clipped single pose retries at 256. Preserve independent retry flags. Compare CPU and HLSL output after material or outline changes.
5. `GPU_POSES_PER_BATCH = 4` (1 disables, up to 8). Runtime packs existing predictions for the same actor, appearance, clip and direction. It does not delay a demanded frame to fill space. Sector warmup can pack consecutive complete unclaimed eight-facing poses at 128px, normally 32 sprites and at most 64. Each pose has a distinct viewport, palette, anchor and shadow limits. Camera and sun matrices repeat every eight cells. A failed sheet retries the other samples individually, preserving sample times. Partial masks stay separate. `poseRows/poseViews` describe multi-pose work. `preloadSheets/batchedPoses/splitSheets` describe sector sheets.


### Loading and diagnosis

Active settings enable ASYNC_RENDERING, RENDER_ALL_DIRECTIONS, BACKGROUND_MOVEMENT and WAIT_FOR_PLAYER_MOVEMENT. There are four render workers, one reserved worker, four preload workers, two GPU readback slots and three predicted frames. `[Priorities]` weights selection, player team, on-screen visibility, acting, active turn, queued orders, current state, first sample, aging and deadlines. Visible misses precede predictions. Loading uses its own ordering.

`PRELOAD_BUDGET_MS = 500` is a soft budget. A positive budget with waiting enabled permits player coverage and asset loading to exceed it. Zero still initializes D3D11 but skips the sprite barrier. `Preparing character sprites...` is the load status. Check `gpuSetupMs`, `assets pending`, required/covered counts and remaining queues before interpreting elapsed time.

`PlanSector` uses `cycleStates` for movement, stance changes, weapon raise/lower, ready/aim/fire/end in standing, crouch and prone, dual, hip, low, spread and weapon-ready movement where mappings exist. `idleStates` covers standing, crouching and prone. `WarmUntil` audits player cycles and first idle poses. Other work can finish asynchronously. `ServiceGltfWarmup` revisits player equipment roughly every 250 ms. Test hand swaps, empty hands, weapon classes, shared defaults, direction changes and interrupted actions. A planned state still needs valid art and an exact mapping.

### Reading the logs

`RUNTIME_LOG = TRUE`, `RUNTIME_LOG_INTERVAL_MS = 2000` and `PROFILE_POSES = TRUE` are enabled. Logs append beside JA2.exe. Match runtime clock times to dated preload entries. Separate sessions and settings. Do not sum cache occupancy or memory savings across intervals.

- `GltfPreload.log` records setup and barrier coverage. `GltfRuntime.log` records mapped hits, compatible/base/vanilla fallbacks, separate unavailable/unmapped requests, queue pressure, prediction starts, cache churn, mesh reuse and per-merc rows. Compare animation delay and tiles/sec with requested/shown changes before blaming a soldier's speed on rendering.
- Batch timings use average/maximum/count in milliseconds. Weight interval averages by count. `mapWait` includes GPU backlog and lock reacquisition. `awaitCollect` measures completed jobs waiting for the game thread. Neither directly measures a frame stall. `eventFallbacks` counts switches to polling, not software rendering.
- `poseProfileUs` reports sum/average/maximum/participating pose count in microseconds. `total` covers one PrepareFrame attempt. Other stages are exclusive. Parallel sums can exceed wall time. Compare nodeMap, bindChannels, bindWait, poseCopy, channels, cache management, poseWait/meshWait/cacheLock, assembly, equipment, body/gear/replacement builds, anchor and palette. Counts reset at report boundaries. One batch can contain several poses.

### Measured baselines, A9 save loads

| Date and local time | Observed result |
|---|---|
| Dec 15 13:51:28 | Pre-D3D11 implementation, 1,216 sprites in 13.634 s, movement 1,152/1,152. Early GPU runs with the same counts took roughly 1.23–1.30 s. |
| Dec 16 18:03 and 21:20 | Earlier GPU loads, 4,480 sprites in 3.149 and 3.441 s. |
| Dec 17 09:17:47 | Zero budget, 811 ms including 776.5 ms GPU setup. Zero sprites at load. This run measures background population. |
| Dec 17 09:31:38 | **500 ms budget, 1.746 s elapsed including 898.1 ms setup.** 4,480 GPU views, 0 CPU, 4,416/4,416 required player views, 132 sheets covering 524 poses, zero splits. Cache 10.94 MiB, 14,073 KiB saved. Assets ready, 12 preload and 48 base jobs pending. |

The 09:17:49–09:20:15 runtime sample covered Red, Shadow, Ice and Bob. 27,307 GPU views, zero CPU views, zero failed jobs or sprite evictions. 55,176 exact hits in 55,292 mapped lookups (99.79%). The 116 misses used 84 compatible, 10 base and 22 vanilla fallbacks. All 22 vanilla misses and 263 separate asset-unavailable requests occurred in the first interval. Another 2,959 requests were unmapped. Final cache 66.03 MiB, savings 79.65 MiB. Mesh hits 46,488 against 19 uploads. One late prediction start out of 763. The old 8 MiB pose cache evicted 737 entries. Recheck under the new 32 MiB setting.

In that run palette generation accounted for about 67% of total preparation time across 4,238 attempts. Average worker time was 2.77 ms including 1.85 ms mapWait. Collection lag averaged 6.57 ms. 509 of 4,153 event waits fell back to polling. Compare identical saves, loadouts, builds and budgets before attributing changes to one optimization. Peak runtime throughput is not a controlled comparison with the CPU loader.

Temporary x86 Debug harnesses compared 37,056 node transforms across 192 poses against the old binding path, 4,480 batched views against individual poses and 4,616 compressed sprites against raw traversal. All matched. Eight concurrent distinct poses shared one index and binding. These harnesses were not committed. Reproduce key cases before changing the pipeline.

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

**Roadmap, subject to the owner’s priorities**

1. Profile repeated world and normal matrix evaluation in `PosedFrame::BuildPalette`. Reuse per-node world transforms within a pose. Respect distinct inverse binds across primitives and validate normals, sling placement and joint order.
2. Investigate GPU event fallback and game-thread collection latency. Repeat group movement and equipment swaps in larger battles. Compare the new pose budget with the old run. Preserve CPU fallback and full-pose occlusion.
3. Validate pistol sockets, dual wielding, body replacements, LBE, attachment families and owner-supplied burst and hip exports. Check repeated shots and muzzle timing. Keep gameplay projectile coordinates independent.
4. Expand state/body coverage and audit the nested-set export helper. Wading, swimming, wakes, animation-bound blood and pools remain open. World blood is separate. The proposed corpse path caches unequipped poses in eight directions, supports head variants and leaves rotten bodies vanilla. No disk cache is assumed.

For each change, report the files touched, the exact build and tests run, what still needs the owner's art or a real game session, and any assumptions. Keep the existing guide and XML examples consistent when the user-facing contract changes.
