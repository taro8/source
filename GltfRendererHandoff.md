# JA2 1.13 tactical 3D characters • engineering handoff

Performance snapshot recorded 17 December 2026 after the 21:03 A9 run. Branch **`taro-3d-characters`**, implementation through **`0b2b65cf6`**. This document consolidates the earlier asset and animation guide with the later performance work. The snapshot is specific to the author's Windows checkout.

**Current position.** The instrumented x86 Debug build averaged **0.139 ms per game loop** for character drawing and bounds at 3.83 characters reaching drawing on average. The latest A9 preload produced 5,472 sprites in 641 ms. No tracked missing sprites, late predictions or missed equipment notifications were recorded in that run. Fourteen animation states from the latest run still need diagnosis, ten owner-supplied GLBs are absent, and large-battle, eviction-pressure and full-game Release results remain open.

| Need | Read |
|---|---|
| Start work, build, recover missing gear | Sections 1–3 |
| Source map, rig, animation timing, visual assets | Sections 4–6 |
| Rendering foundations, older measurements and regression checklist | Sections 7–8 |
| Current performance architecture, memory, scheduling and invalidation | Sections 9–10 |
| Logging recipe, measured history, unmapped states and tests | Sections 11–13 |
| Next decisions and diminishing returns | Section 14 |

**Key files** — [renderer](TileEngine/GltfSoldier.cpp), [GPU](TileEngine/GltfGpu.inl), [shader](TileEngine/GltfSpriteShader.hlsl), [settings](gamedir/Data-1.13/ANIMS/Gltf/CharacterRenderSettings.ini), [model bindings](gamedir/Data-1.13/TableData/CharacterModels.xml), [animation bindings](gamedir/Data-1.13/TableData/CharacterAnimations.xml).

## 1. What to preserve

JA2 still chooses the soldier's state, animation surface, gameplay events, movement, facing, terrain and depth. The renderer samples a rigged character and its equipment, lights the complete pose, and turns it into small cached sprites for JA2's tactical blitter. The objective is a modular character that belongs alongside the original art, with no visible equipment loss or hitch when a squad turns or changes gear.

- Work directly in `I:\Modding\Jagged Alliance 2\Source`. The chat's default working directory may be unrelated. No isolated checkout, generated preview files or second deployment directory.
- The owner makes and exports meshes, rigs, actions and textures. Do not install Blender, edit their .blend, create placeholder art or overwrite exports unless specifically asked. Source and data integration, diagnostics and performance work are the coding assistant's role.
- Use **MSVC x86 Debug** for development and performance checks. Keep GPU acceleration optional and the CPU path functional. Preserve the vanilla and Logical Body Types fallbacks.
- Prefer the existing JA2 XML, INI and VFS conventions. Keep examples accurate in the active files. No separate skeleton file, mandatory conversion pipeline, PBR dependency or per-merc light rigs.
- Keep gameplay timing independent from visual sampling. Do not assign a rifle pose to empty hands to cover a missing animation.
- Check current files and Git before editing. Treat this as a dated snapshot. Preserve user edits, binary assets, configuration and save games. Do not commit or reset on the user's behalf without direction.

### Working tree at handoff

Branch `taro-3d-characters`, verified through **`0b2b65cf6`**. Earlier reference points are `379b1d9f9` and `7e6bac8fa`. Before this documentation update the only working-tree changes were existing local edits in `gamedir/Ja2.ini` and `gamedir/Data-1.13/Ja2_Options.INI`. Leave them intact.

Use `git merge-base --is-ancestor 0b2b65cf6 HEAD` to check lineage and `git log --oneline 7e6bac8fa..0b2b65cf6` to review the performance series. A different checkout may contain newer fixes or different assets.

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
| [GltfSoldierGuide.md](GltfSoldierGuide.md) | Updated 18 December. Start with the [player walkthrough](GltfSoldierGuide.md#just-want-to-play) or [performance and preload](GltfSoldierGuide.md#10-performance-and-preload). The modder sections cover export checks, palette preservation, equipment recovery, muzzle flashes and inventory slots. |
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
2. `HandDefaults` reads the real hand slots, `IC_GUN`, weapon class and `ItemIsTwoHanded`. It interns ready fallback lists. Pending assets are reconsidered. `AppearanceFor` leaves unavailable attachments out of worker snapshots. A later load produces a distinct key.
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

### Inventory and XML reference (20 December 2026)

The [modder guide, section 7](GltfSoldierGuide.md#inventory-slot-reference) lists all 55 soldier slots, engine constants, XML values, pocket owners, local indices and classic inventory availability. This documentation update adds no gameplay measurements or renderer changes.

| IDs | Meaning | Accepted XML names in ID order |
|---|---|---|
| 0-2 | Helmet, body armour, leg armour | `helmet`, `vest`, `legs` |
| 3-4 | Face gear | Numeric only |
| 5-6 | Main and secondary hands | `hand`, `offhand` |
| 7-9 | Load-bearing vest and thigh rigs | `lbevest`, `leftholster`, `rightholster` |
| 10-12 | Combat pack, backpack and slung gun | `combatpack`, `backpack`, `sling` |
| 13 | Knife | Numeric only |
| 14-20, 21-24, 25-54 | Big, medium and small pocket contents respectively | Numeric only |

[Item Types.h](Tactical/Item%20Types.h) defines `INVENTORY_SLOT`. Use `icLBE` for the carrier, `icPocket` for its zero-based pocket index and `oldInv` for the 19 classic positions (0-6, 14-17 and 25-32). For example, slot 11 selects the backpack itself and slot 17 selects its first big pocket in the new inventory system.

In [GltfSoldier.cpp](TileEngine/GltfSoldier.cpp), `EquipmentFilters::ParseSlot` accepts 11 aliases and unsigned numeric IDs. Equipment lookup skips out-of-range slots and skips the sling in classic mode for both equipped items and attachments. A slot on an `EquipmentFamily` filter must agree with the family definition. `placement="equipped"` checks the slot item by default, `attachment` searches its attachments and `both` checks both. The socket or skin determines where the model appears.

**Optional follow-up.** `face1`, `face2` and `knife` were suggested as aliases. They remain unimplemented. Use `slot="3"`, `slot="4"` and `slot="13"` today. If adding aliases, check numeric equivalence in family definitions and filters, then update both guides.

## 4. Runtime map

Most implementation lives in [TileEngine/GltfSoldier.cpp](TileEngine/GltfSoldier.cpp). Search by symbol. Line numbers move frequently. The public interface is [GltfSoldier.h](TileEngine/GltfSoldier.h).

| Entry point | What happens |
|---|---|
| [Strategic/strategicmap.cpp](Strategic/strategicmap.cpp) and [Ja2/SaveLoadGame.cpp](Ja2/SaveLoadGame.cpp) | Call `PreloadGltfMovement` on sector entry and save load. |
| [Ja2/gameloop.cpp](Ja2/gameloop.cpp) | Service early at tactical loop entry, poll settings after drawing before presentation and call ServiceGltfWarmup after presentation. Publish assets between frames. See section 9. |
| [Tactical/Animation Control.cpp](Tactical/Animation%20Control.cpp) | `DetermineSoldierAnimationSurface` resolves the actual surface. Inspect item substitutions, water, stance, body and direction here. |
| [TileEngine/renderworld.cpp](TileEngine/renderworld.cpp) | Calls `DrawGltfSoldier` for eligible visible dynamic mercs, including supported multi-tile draws. A false result leaves the existing Logical Body Types or STI path available. |
| [Soldier Control](Tactical/Soldier%20Control.cpp) and [Soldier Ani](Tactical/Soldier%20Ani.cpp) | Restart firing visuals on ANIM_FIRE and notify the renderer of individual shot events. See section 5. |
| [TileEngine/GltfGpu.inl](TileEngine/GltfGpu.inl) and [GltfSpriteShader.hlsl](TileEngine/GltfSpriteShader.hlsl) | Offscreen D3D11 resources, instancing, shaders, readback and GPU failure handling. The GltfShaders target uses Windows SDK FXC to regenerate six embedded headers when the HLSL changes. Set JA2_FXC to the compiler path if detection fails. |

### From a request to a pixel

1. `SoldierConfig()` and `SoldierRenderer()` own the long-lived configuration, loaders and rendering services. `DrawGltfSoldier` resolves equipment, clip, clock, surface frame range, sample time and direction. Bounds and draw passes must observe the same clock, assets and settings.
2. `AppearanceFor` resolves or reuses worn gear, canonical meshes, body and hand defaults. `ClipFor` selects a binding and `KeyFor` caches `SelectAnimation` results. A missing body or clip permits original sprite fallback.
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
- `COMPRESS_SPRITES = TRUE` enables lossless scanline runs after cropping. `CompressedBody` draws compressed body runs directly. `CroppedLayer::Visit` handles raw bodies and shadow masks. Body words keep palette and coverage metadata, including black. Shadow runs represent binary coverage. Each layer retains raw storage if smaller. Worker completion compresses before publication, synchronous draws before insertion. `spriteSavedKiB` measures current savings, not cumulative throughput.

### Renderer changes by commit

| Commits | Behavior and maintenance notes |
|---|---|
| `d6f19117a`, `dd62fb274`, `f37b5c2c3` | Shot hooks and billboards, nested attachments, partial body replacement, burst playback and fallback/cache updates. See sections 3–6. |
| `bde2eaf1a`, `fd9801a42`, `15092b8e0` | Runtime and character diagnostics, outfit-aware eviction, weighted visibility and action priorities, deadline-based predictions, reserved worker capacity. |
| `2488bc5cf`, `b4357f052` | Start GPU setup during load alongside asset I/O. Pipeline staging readbacks with DXGI completion events and polling fallback. A reading worker frees a preparation lane but retains its staging texture until collection. |
| `3cc71f3af`, `9d0f37da0` | Shared skeleton poses, geometry, detailed profiling and precomputed bindings. See below. |
| `36f66bd8d`, `4e5d3cd43`, `d65983026` | Compute skinning, sheet-wide GPU post-processing and packing, adaptive canvas sizing. |
| `ed28565a0`, `9719534ac`, `23e023e21` | Persistent mesh buffers, multi-pose prediction and full-cycle preload sheets, compressed cache. |
| `7e6bac8fa` | Historical INI tuning. Live reload disabled, player waiting enabled, 500 ms preload, 32 MiB poses, Multiply outline strength 0.6, skin brightness 4 and body TONE_BLACK 0.5. |

### Shared preparation and GPU pipeline

1. `SharedPreparation` lasts one sector/settings generation. Workers retain their generation while finishing. `PreparationCache::Get` shares in-flight builds via call_once, using separate LRU budgets for skeleton poses and geometry (64 and 32 MiB respectively in this INI). Skeleton keys include body, clip and sample time. Geometry keys include the asset and binding. Bind geometry can omit pose time, CPU transformed geometry cannot.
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

1. Joint transform reuse has shipped. Preserve inverse-bind variants and validate normals, sling placement and joint order after changes.
2. Readback pacing and collection changes have shipped. Prioritize large-battle and eviction stress tests and whole-engine profiling. See section 14.
3. Validate pistol sockets, dual wielding, body replacements, LBE, attachment families and owner-supplied burst and hip exports. Check repeated shots and muzzle timing. Keep gameplay projectile coordinates independent.
4. Expand state/body coverage and audit the nested-set export helper. Wading, swimming, wakes, animation-bound blood and pools remain open. World blood is separate. The proposed corpse path caches unequipped poses in eight directions, supports head variants and leaves rotten bodies vanilla. No disk cache is assumed.

For each change, report the files touched, the exact build and tests run, what still needs the owner's art or a real game session, and any assumptions. Keep the existing guide and XML examples consistent when the user-facing contract changes.

## 9. Performance implementation through 0b2b65cf6

Use the symbols below to locate code. Line numbers move frequently. The performance work below is implemented. The experiments in section 13 and the priorities in section 14 are separate.

| Commit | Change and entry points |
|---|---|
| `c751ef484`, `b398a6e6d` | GPU material residency, sampling and decoded texture leases. Inspect `GltfGpu::Material`, `PinOversized`, `Texture::Pin` and the model loader. |
| `0f9b2b33d` | Joint reuse via `JointTable::Resolve` and `PosedFrame::BuildPalette`. |
| `a54c0463b`, `af012ac56` | Overlap preparation and readback, improve collection and precompute muzzle information. |
| `7b1fb68a8` | Multi-pose cycle scheduling and build-time shaders. |
| `409badcee`, `a79452d1b` | Pace readbacks, adaptive notification watchdogs and limit concurrent heavy sheets. |
| `ee4fcf0d7`, `6f519c2cb` | Early tactical service, collection measurements, reserve sprite maps, duplicate-safe publication. |
| `af82edfd1` | Draw-stage profiling, early depth rejection, palette references, exact-hit reuse and stock shadows. |
| `79a5679d1` | Event-driven appearances, equipment audit, reusable sprite keys, forecast invalidation. |
| `0b2b65cf6` | Direct compressed body runs, specialized Z and obscured modes, unclipped path and run counters. |

### Active settings and memory

Values below are from the checked-in [CharacterRenderSettings.ini](gamedir/Data-1.13/ANIMS/Gltf/CharacterRenderSettings.ini). Check the active VFS and overrides on another installation. The tested game is a 32-bit process. Account for address space, transient allocations, map metadata, pinned leases and other game systems before increasing budgets. GPU resource limits and process RAM are different measurements.

| Pool or setting | Snapshot | Meaning |
|---|---:|---|
| MAX_TEXTURE_RESOLUTION | 512 | WIC accepts nonzero source dimensions through 4096 per side. Normal downscaling uses the configured limit. |
| CPU_TEXTURE_CACHE_MB / SOFTWARE_TEXTURE_CACHE_MB | 16 / 128 | Decoded pixels retained for GPU use or software rendering respectively. Compressed sources support reload. Active users pin pixels, and oversize images can bypass retention. |
| GPU_TEXTURE_CACHE_MB | 128 | Texture LRU replaces the old all-at-once clear. Mip chains use additional storage. Upload traffic excludes GPU-generated levels. |
| GPU_MESH_CACHE_MB | 32 | Resident geometry. Zero selects streaming and affects batching eligibility. |
| POSE_CACHE_MB / JOINT_CACHE_MB / GEOMETRY_CACHE_MB | 64 / 16 / 32 | Separate shared preparation pools. Joint transforms include normal handling and inverse-bind variants. |
| SPRITE_CACHE_MB | 256 | Final CPU sprites including protected shared bases. Reserve estimates and node allowances are included. |
| GPU_POSES_PER_BATCH / GPU_HEAVY_BACKGROUND_BATCHES | 4 / 1 | Pose ceiling and concurrent runtime heavy-sheet ceiling. These control different things. |
| RENDER_WORKERS / RESERVED_WORKERS / GPU_READBACK_SLOTS | 4 / 1 / 2 | Preparation lanes, lane reserved for visible demand and permitted readback overlap. |
| PRELOAD_WORKERS / PRELOAD_BUDGET_MS / PREDICT_FRAMES | 4 / 500 / 3 | Blocking player warmup, soft budget and lookahead. |
| EQUIPMENT_AUDIT_MS | 500 | Periodic validation on appearance access. Zero disables audits. Keep enabled during coverage testing. |

**Gradient palette.** The owner handles this image. [CharacterModels.xml](gamedir/Data-1.13/TableData/CharacterModels.xml) maps material `gradient palette` to `ANIMS\Gltf\Textures\gradient palette.png` with `preserve="true"`. This bypasses automatic scaling and mipmapping and uses exact level-zero point sampling. Leave the image and mapping intact unless requested. Ordinary textures use GENERATE_MIPMAPS and LINEAR_FILTERING, both enabled. This texture is separate from the four JA2 profile color tables. CPU pixels are still required for software fallback, uploads and flash sampling. A pure GPU-only texture lifetime would break these paths.

**Joints and muzzle.** Cache world transforms once per node of the evaluated pose. Each different inverse bind on that node needs its own final skin and normal matrices. Keep the contiguous offsets expected by streamed and resident geometry. Do not retain references across growth of the variant vector. `FindMuzzleTip` computes a local tip at asset preparation. `WeaponAnchor` still transforms it for the current skeleton pose and facing. A static screen position would be wrong. Keep gameplay projectile logic independent of the billboard.

**Shader build.** [TileEngine/CMakeLists.txt](TileEngine/CMakeLists.txt) finds Windows SDK FXC and builds VS, PS, DepthPS, SkinCS, BoundsCS and PackCS at shader model 5.0. The source and compiler are dependencies of the six generated headers. The root target depends on GltfShaders. Use the normal section 2 build after HLSL edits. Check `JA2_FXC` in the CMake cache if configuration fails. Never maintain the generated bytecode by hand. Early setup measurements around 0.8–0.9 seconds fell to roughly 0.09–0.11 seconds in recent runs. Driver and machine state also affect initialization.

### GPU scheduling and failure handling

- `GltfGpu::MapCopy` queues a DXGI completion event when supported. Submission and Map use the shared immediate-context guard. Workers release the guard for the wait. No separate immediate contexts or unbounded worker increases were introduced.
- `ReadbackSlot::Watchdog` maintains independent per-worker estimates for single and multi-pose jobs, initially 4 and 8 ms. The target is 1.5 times the observed remaining wait plus 1 ms, clamped to 3–16 ms. It follows rises faster than falls. The event wakes the worker immediately. After a timed-out busy probe, the interval doubles to at most 16 ms for that copy. Adaptation uses a steady clock even without logging. Late signals are consumed or the handle is retired before reuse. Preserve nonblocking checks, paced retries, device errors and fallback when events are unavailable.
- `Occupied` accounts for valid futures. Only eligible reading slots free preparation lanes. Promoted or discarded heavy jobs can still occupy capacity until collection. `Worker::HeavyBatch` identifies grouped eight-direction jobs, normally 16–32 views with current settings, up to 64 at the maximum. `NextLight` permits smaller jobs to pass deferred full cycles. Visible work, forecasts, single-facing rows and blocking preload retain separate behavior. Heavy limit zero disables the restriction. Keep the limit at one for the present baseline.
- Automatic pressure-based batch sizing was investigated and deferred. Normal batches already use roughly 97% of the four-pose ceiling. If revisited, measure sustained readback pressure by job kind, use hysteresis and preserve deferred samples. Reducing a heavy cycle to one pose currently changes its classification and could defeat the concurrency cap.
- The packed ceiling **remains 16 KiB per cell**. PackCS checks `8 + pixels + (shadow + 3) / 4 > 4096`. The suggested 32 KiB change was never adopted. Check oversizedBatches and full retries before considering it. A change must coordinate shader bounds, packetRows, dispatch, staging sizes and CPU decoding. Distinguish packet overflow from a clipped 128-pixel canvas.

### Game-loop service and publication

| Point | Game-thread work |
|---|---|
| `ServiceGltfEarly` in [gameloop.cpp](Ja2/gameloop.cpp) | Collect at tactical loop entry, then attempt at most one dispatch before simulation. Skip dispatch during pending planning, disabled async or zero cache. |
| `CollectGltfBeforeDraw` in [renderworld.cpp](TileEngine/renderworld.cpp) | Collect before the world pass. Keep sprite identity stable between dirty bounds and blitting. |
| `PollGltfRenderSettings` | After tactical rendering, check live settings and dispatch visible or upcoming requests before presentation. |
| `ServiceGltfWarmup` after presentation | Collect, record RuntimeTick, publish assets and process applicable planning. |
| Background pass at end of warmup | Collect again and schedule eligible work under normal limits. |

`Collect` tests future readiness without blocking. A finished task holds its slot until collection. Waiting for pickup is different from time on the game thread inserting results. The early hook captured 86.8% of steady-state jobs in the 18:09 run, but early-to-draw averaged only 0.161 ms. Steady collection averaged 3.72 ms before and 4.01 ms afterward. Do not claim a latency win. Consider the early launch opportunity separately. Avoid publishing between measurement and blit or letting workers mutate live caches.

`SpriteCache::Reserve` targets one personalized entry per 2048 budget bytes and one shared base per 8192. At 256 MiB this produced 131,072 and 32,768 buckets, 1,280 KiB of estimated initial MSVC x86 bucket storage. No pixel buffers are preallocated. `Store` uses try_emplace and updates LRU, timeline and memory only for new entries. The capacity-pressure path checks duplicates before evicting. `Collect` assigns a multi-pose key once per change of pose and derives each facing from its original direction. Keep compatible fallback deterministic. Eviction considers up to 48 candidates per victim. Recent A9 runs recorded no evictions, so stressed eviction behavior remains unverified.

## 10. Event-driven appearance cache and drawing contract

### Invalidation and identity

1. `NotifyGltfEquipmentChanged` in [GltfSoldier.h](TileEngine/GltfSoldier.h) advances per-slot revisions. Null or untracked owners advance a global revision. Notifications only record changes or attempted operations. They do not reconstruct an appearance, serialize extra soldier fields or initialize rendering. Use the game thread.
2. [Weapons.cpp](Tactical/Weapons.cpp) covers HandleTacticalEffectsOfEquipmentChange, including inventory UI and strategic transfers. [Items.cpp](Tactical/Items.cpp) covers soldier swaps, reloads, OAS/NAS attachment changes, item transformations, placement, removals and hand changes. [Interface Panels.cpp](Tactical/Interface%20Panels.cpp) covers backpack status. [Handle Items.cpp](Tactical/Handle%20Items.cpp) covers pickups, drops, throws, giving items, construction and equipment templates. Some calls are conservative and can notify before an operation fails.
3. `AppearanceFor` validates the slot's unique soldier identity, body, profile, main and off-hand IDs, equipment and asset revisions. It reuses resolved gear on hits. The hand checks guard direct writes. A 500 ms audit checks actual worn gear and defaults on access, at most once per cycle. A missed non-hand mutation may stay stale until the next eligible audit. Zero recorded mismatches only covers observed checks.
4. Keep original worn pointers for animation family selection and canonical ready visuals for sprite keys. `ModelCache::Dependencies` advances assetRevision at the publication barrier including failures. This lets a pending mesh appear later or a failed family fall back. The global asset generation can rebuild unrelated appearances. Sector and settings resets clear appearance and animation caches.
5. `ClipFor` remembers state and surface per appearance. `KeyFor` caches clip-to-animation bindings, including pending results until asset publication. It updates the reusable key for direction and time. Planning and queued work must copy that mutable key before reuse. `RequestDraw` borrows it and passes the exact-hit result to RequestVisible. Bounds and draw share preparation and clock, not the result of a permanently frozen animation sample.
6. `CancelRequests`, background revision checks and plan replacement remove stale owner-specific requests, forecasts and warmup work. Predict keeps overlapping forecasts and updates deadlines. Its scratch key reuses vector capacity. Do not purge old outfit sprites on equipment changes. Switching back can reuse a previous key. Existing workers own snapshots and may finish useful work.

### Blitting and palettes

- `ColorsFor` caches four table references by soldier identity and palette IDs. [Soldier Control.cpp](Tactical/Soldier%20Control.cpp) advances generation on palette load/deletion. Each table caches three outline states × 512 light levels. Keep black distinct from unresolved. Missing palettes use the material's own tint without poisoning a shared table.
- Body depth rejection precedes palette evaluation. Hidden pixels only survive the even screen-coordinate checkerboard when obscured rendering is enabled. Never update Z for those pixels. Equal body depth passes. Ground shadow depth uses a strict comparison. DARKNESS and OPACITY both equal one in this setup, selecting the stock ShadeTable. Custom blends remain available.
- `CompressedBody` walks 32-bit run headers followed by literal body pixels. Low byte is length minus one, next byte is source X and upper 16 bits are Y. A full body rectangle skips per-run clipping. The clipped branch advances over every original run and adjusts the source for left clipping. Dispatch selects no-Z, test/write, obscured and depth-strip modes. Keep the strip coordinate relative to the original sprite origin.
- `CroppedLayer::Visit` remains for raw bodies and shadow masks. Raw storage is used when compression cannot improve size. The binary mask uses three-byte runs and no literal color data. The latest optimization did not add SIMD, change the encoding, inline the palette fast path or alter the flash pass.

## 11. Profiling and reproducible comparisons

The two append-only files are `gamedir/GltfPreload.log` and `gamedir/GltfRuntime.log`. They may be absent from another checkout. The latest measured save was A9, level 0, on 17 December 2026. Runtime rows use time of day. Preserve file order and group by the actual launch, accounting for midnight, repeated clock times and appended prior days. A preload row includes a date. A matching clock time alone does not establish a session.

The current INI enables RUNTIME_LOG at 2000 ms intervals, PROFILE_POSES, PROFILE_SPRITE_CACHE and PROFILE_SPRITE_DRAW. LIVE_RELOAD is off. Detailed timing and pixel counts add overhead. For owner-approved distribution builds disable profiling and runtime logging after collecting a baseline. Never compare a profiled Debug session with an unprofiled Release session as if one code change explained the difference.

| Question | Fields and interpretation |
|---|---|
| Did loading complete? | elapsed, gpuSetupMs, sprites added, shared base, player movement/action views, assets pending, active batches and pending queues. The player barrier can finish while optional work continues. |
| Are mapped requests covered? | hits / (hits + misses). Break misses into compatible, base, vanilla and syncBuilt. Inspect unmapped and assetUnavailable separately. Per-merc missing and differentPose are separate measures. |
| Are workers blocked? | launch, preparePose, gpuLock, gpuSubmit, mapWait, signalWait, afterSignal, unpackFinish, worker, awaitCollect and awaitDemanded. Several timings overlap. Avoid summing nested timings. |
| Are notifications healthy? | eventWaits, avgWatchdogMs, eventProbes, mapEarly, mapBusy, mapParks and eventFallbacks. A busy nonblocking Map is a retry, not a lost sprite. |
| Are jobs being scheduled? | earlyStarts, presentStarts, overlapStarts, peakReadbacks, heavyPeak, heavyDeferrals, heavyBlockedReady, predictionsStarted and lateStarts. Deferrals count passes, not unique jobs. heavyBlockedReady only sees jobs ready at the deferral. |
| Where did collection happen? | collectEarly, collectBeforeDraw, collectBeforePresent, collectAfterPresent and collectBackground. Compare loopToDraw, serviceGap, readyWorkers, heavyReadyWait and publishTime. Isolate post-load/exit gaps and report both full-session and steady results. |
| Is the sprite cache growing efficiently? | spriteEntries, baseEntries, spriteBuckets, baseBuckets, reservedBucketKiB, cacheKiB, spriteSavedKiB, evictions, staleEvictions and rejected. hashInsertMs includes rehashMs. poseIndexMs, lruInsertMs and evictionMs are interval totals. |
| Did invalidation work? | equipmentNotifications, appearanceHits, appearanceRebuilds, equipmentAudits, missedNotifications, assetInvalidations, identityInvalidations and cancelledPredictions. preparationHits/Misses describe last state/surface binding reuse. assetLookupMs, animationLookupMs and canonicalizationMs include planning and can overlap drawing. |
| Where does draw time go? | drawCalls, boundsCalls, drawFrames, visibleCharacters, drawAvgUs, boundsAvgUs, rendererFrameMs and rendererFrameMaxMs. Stage totals include equipmentMs, clipLookupMs, spriteKeyMs, cacheLookupMs, predictionMs, requestMs, depthSetupMs, paletteSetupMs, bodyDrawMs, shadowDrawMs and flashDrawMs. Draw CPU time excludes worker generation, publication, most scheduling and the rest of JA2. |
| Which pixels count? | bodyPixels before depth, depthRejectedPixels skipped, palettePixels and fixedColorPixels written. Their identity is bodyPixels = rejected + palette + fixed. paletteMisses includes missing-palette fallback. Run categories describe clipped segments before Z. fullyVisibleDraws means the body rectangle fits, independent of actual visibility. |
| Is there texture pressure? | texCpuKiB and texGpuKiB are gauges. Inspect changes in cumulative reload, bypass, mip upload, eviction and failure counters. Do not sum successive cumulative snapshots. |

For a metric printed as average/maximum/count, use sum(average × count) / sum(count) and the largest individual maximum. Never average interval peaks for a worst case. Logs round values. For active sessions with idle gaps, summed interval_ms represents reported intervals. Estimate total character CPU milliseconds from the two microsecond averages weighted by their respective calls. Divide by summed drawFrames. Compute throughput as total views divided by elapsed seconds, and peak interval throughput using that interval's actual duration. Worker wall times are concurrent. None of these is a whole-engine FPS measurement.

### Read-only example for the most recent recorded run

Run from the checkout root in PowerShell. This selects the known 75-row segment by its first and last clock labels and the new counter. For another session change the boundaries, check the selected rows and adjust the assertion. This example does not need third-party packages.

```powershell
@'
import re
from pathlib import Path
lines = Path("gamedir/GltfRuntime.log").read_text(errors="replace").splitlines()
rows = [line for line in lines if " compressedDraws=" in line]
start = max(i for i, line in enumerate(rows) if line.startswith("21:03:53 "))
stop = next(i for i in range(start, len(rows)) if rows[i].startswith("21:06:22 "))
r = [dict(re.findall(r"(\w+)=([^\s|]+)", line)) for line in rows[start:stop+1]]
assert len(r) == 75
def total(key):
    return sum(float(row[key]) for row in r)
def weighted(key, weight):
    return sum(float(row[key])*float(row[weight]) for row in r)
us = weighted("drawAvgUs", "drawCalls") + weighted("boundsAvgUs", "boundsCalls")
print("ms/frame", us/1000/total("drawFrames"))
print("ns/body pixel", total("bodyDrawMs")*1e6/total("bodyPixels"))
print("exact hit %", 100*total("hits")/(total("hits")+total("misses")))
print("runtime views/s", total("gpuViews")*1000/total("interval_ms"))
print("peak interval views/s", max(float(i["gpuViews"])*1000/float(i["interval_ms"]) for i in r))
for k in ("mapWait","worker","publishTime","awaitDemanded"):
    samples = [list(map(float, i[k].split("/"))) for i in r if k in i]
    if samples:
        print(k, sum(a*n for a,m,n in samples)/sum(n for a,m,n in samples),
              max(m for a,m,n in samples))
'@ | python -
```

## 12. Historical record and current baseline

### A9 preload progression

All times below are local log labels. Each line is a separate observed run. Elapsed includes setup and the load barrier. Changes to required coverage, optional sprites, equipment and driver state affect the comparisons.

| Date and time | Sprites added | Elapsed ms | GPU setup ms | Context |
|---|---:|---:|---:|---|
| Dec 15 13:51:28 | 1,216 | 13,634.1 | — | Original CPU, 1,152 required views, cache 6.93/64 MiB |
| Dec 15 14:43:53 | 1,216 | 1,291.1 | — | Early GPU. Other comparable runs took 1,228.5 and 1,303.6 ms. Historical shorthand was ~1.25 s. |
| Dec 17 09:31:38 | 4,480 | 1,745.7 | 898.1 | Pre-embedded-shader baseline |
| Dec 17 16:54:33 | 4,480 | 811.5 | 97.4 | Joint sharing, shader build and batching |
| Dec 17 17:50:01 | 4,480 | 809.8 | 102.1 | Readback and heavy cap |
| Dec 17 18:09:39 | 4,480 | 795.8 | 88.8 | Early collection and dispatch |
| Dec 17 18:29:17 | 4,480 | 884.8 | 105.8 | Sprite map reservation and profiling |
| Dec 17 18:53:28 | 4,480 | 807.7 | 94.9 | Draw profiling and palette cache |
| Dec 17 20:06:44 | 5,632 | 645.6 | 97.5 | Event-driven appearances, 1,152 shared bases |
| Dec 17 21:03:51 | 5,472 | 641.0 | 91.9 | Current compressed drawing, 992 shared bases |

Latest effective preload rate was 8,537 views/s vs 89.2 for the original CPU run, approximately 95.7 times the observed throughput while generating 4.5 times as many sprites. The 20:06 run reached 8,724/s. Do not describe this as a 96× FPS improvement or a controlled same-workload speedup. Single-request latency cannot be inferred by dividing preload wall time by sprite count. The original CPU build lacks comparable per-frame draw instrumentation.

Estimated cache usage went from 5.84 KiB per sprite to 2.48 KiB for the latest mix after subtracting the 1,280 KiB reservation. Estimated capacity rose from roughly 11,200 to 105,000 sprites with the larger budget and lower bytes per view. This is a projection. Sprite size, base quotas and real allocation overhead vary.

### Runtime checkpoints on December 17

| Start | Main observations |
|---|---|
| 09:17 | 27,307 runtime GPU views, historical peak about 2,062/s. See section 7 for scope. |
| 16:54 | 32,297 runtime views, 1,617 event waits, 464 fallbacks, 6,949,274 busy Maps. Mean/max mapWait 6.01/42.73 ms. |
| 17:50 | 29,081 views, 1,690 event waits, zero fallbacks, 1,666 busy Maps. Mean/max mapWait 3.00/14.66 ms. Heavy peak 1, 1,057 deferrals. Initial 5,472 views in 2.002 s reached 2,733/s. |
| 18:09 | 22,524 views. Early service started 573 jobs. Publication peaked at 4.36 and 8.72 ms in separate intervals without evictions. Isolated hash growth reproduced comparable spikes. |
| 18:29 | 39,671 views. 44,151 cached sprites, 109.2 MiB. No runtime rehashes. Maximum publication 0.79 ms. Ordered pose indexing used 269.42 ms out of ~577.91 ms total publication. |
| 18:53 | 17,963 views. Equipment, clip and key preparation consumed ~64.3% of measured draw CPU. Bounds consumed 41.1% of the same total and overlap those stages. |
| 20:06 | 24,934 views. Preparation fell from ~4,021 to ~205 ms over similar sessions. 32 notifications, 20 rebuilds, 1,197 audits, zero detected misses. |
| 21:03 | 25,260 views. Current baseline below. |

| Draw measurement | 18:53 | 20:06 | 21:03 |
|---|---:|---:|---:|
| Game-loop samples | 15,188 | 15,165 | 14,966 |
| Draw calls / bounds calls | 59,882 / 59,750 | 59,260 / 59,196 | 59,729 / 59,728 |
| Mean characters reaching drawing | 3.57 | 3.72 | 3.83 |
| Mean / maximum character CPU ms per frame | 0.412 / 1.03 | 0.1465 / 0.73 | 0.1390 / 0.67 |
| Mean draw / bounds µs | 61.59 / 42.98 | 29.43 / 8.05 | 26.60 / 8.23 |
| Body drawing total ms | 777.74 | 789.51 | 596.77 |
| Visited body pixels | 26,871,470 | 27,815,070 | 28,461,538 |
| Unmapped requests | 5,686 | 2,803 | 2,338 |

### Latest session in detail, 21:03:51–21:06:22

- 75 intervals totaling 150.634 s. Runtime generation averaged ~168 views/s including quiet periods. The busiest interval reported 4,320 in 2.006 s, ~2,154/s. Preload plus logged runtime views total 30,732. The final cache snapshot reports **30,892 entries**, 27,532 personalized plus 3,360 base, using 78,012 KiB. These counters cover different boundaries. Five batches were still active at the preload snapshot. Do not force the counts to agree or assume a proven explanation for the 160-view difference.
- 57,391 mapped requests, 57,325 exact hits (99.885%), 53 compatible and 13 base substitutions. Zero vanilla substitutions on mapped misses, synchronous builds, tracked missing sprites, empty jobs, CPU-rendered jobs, event failures, split sheets, evictions, rehashes and rejected insertions. There were 57 different-pose draws. 873 prediction starts and none late. A declined unmapped request is outside the mapped hit ratio.
- 710 background sheets, 2,764 poses, 97.3% average occupancy of the four-pose ceiling. 979 heavy deferrals, five heavyBlockedReady, 681 early launches, 91 watchdog probes, 1,979 busy Maps, zero timer parks and zero oversized batches. Mean/max ms for mapWait 3.06/12.98, worker 4.02/14.71, publishTime 0.184/0.72, awaitDemanded 3.76/6.13. Final texture gauges were 1,274 KiB CPU and 506 KiB GPU with one upload and no mip uploads. This offers little evidence about multi-texture memory pressure.
- 52 equipment notifications, 121,849 hits, 32 rebuilds, 1,180 audits, 119,119 clip reuse hits, 338 misses. Zero observed missed notifications, asset or identity invalidations or cancelled predictions. Across the two latest sessions there were 2,377 audits, 84 notifications and 52 rebuilds. An unexercised counter is not proof of correct behavior.
- 57,390 nonempty body draws, all compressed, fully inside the clip rectangle and enabled for obscured rendering. 6,661 used depth strips. Fully inside the clip does not imply unobstructed. Of 28,461,538 visited pixels, 1,652,151 were rejected, 15,393,691 were palette-controlled writes and 11,415,696 fixed writes. Four palette refreshes, 1,899 uncached color computations and 10,227,398 visited shadow pixels.
- 3,281,489 runs, 57.18 per body and 8.67 pixels per run. Short 651,455 (19.85%), medium 1,075,691 (32.78%), long 1,554,343 (47.37%). Fixed only 1,147,208 (34.96%), palette only 1,032,541 (31.47%), mixed 1,101,740 (33.57%). The counters do not cross-tabulate length and color type.
- Body cost fell from 28.38 to 20.97 ns per visited pixel, a 26.1% reduction. Whole measured character CPU fell 5.1% vs the preceding run and 66.3% vs 18:53. The final implementation's measured body savings were below the synthetic target. Different visibility, pixel composition and profiling affect direct comparisons.

| Latest measured draw stage | Interval totals summed, ms | Share of character CPU |
|---|---:|---:|
| Body pixels | 596.77 | 28.69% |
| Remaining work and measurement overhead | 348.46 | 16.75% |
| Prediction management | 297.52 | 14.30% |
| Cache lookup | 245.90 | 11.82% |
| Ground shadows | 187.12 | 9.00% |
| Visible requests | 139.50 | 6.71% |
| Sprite key | 104.49 | 5.02% |
| Equipment | 86.12 | 4.14% |
| Clip lookup | 25.96 | 1.25% |
| Palette setup | 21.65 | 1.04% |
| Depth setup | 13.88 | 0.67% |
| Muzzle flash | 12.89 | 0.62% |

### Animation coverage diagnostics

Cross-check `unmappedByState` against [Animation Control.h](Tactical/Animation%20Control.h), resolved surface, body type, profile, item overrides, set inheritance and frame count. These are draw requests, not unique animation events. No clip or a zero frames-per-direction surface is recorded here. Failed loaded-asset resolution uses assetUnavailable. Do not infer a missing GLB from the state ID alone.

| State | 20:06 requests | 21:03 requests |
|---|---:|---:|
| 133 FEM_LOOK | 866 | 511 |
| 14 END_RIFLE_STAND | 233 | 437 |
| 137 REG_SPIT | 0 | 286 |
| 136 REG_PULL | 198 | 198 |
| 279 DROP_ADJACENT_OBJECT | 93 | 143 |
| 102 RAISE_RIFLE | 105 | 140 |
| 103 LOWER_RIFLE | 140 | 140 |
| 88 PICKUP_ITEM | 0 | 90 |
| 89 DROP_ITEM | 0 | 90 |
| 27 AIM_RIFLE_CROUCH | 50 | 84 |
| 26 READY_RIFLE_CROUCH | 150 | 75 |
| 331 WALKING_WEAPON_RDY | 383 | 70 |
| 28 SHOOT_RIFLE_CROUCH | 120 | 40 |
| 29 END_RIFLE_CROUCH | 97 | 34 |
| 135 REG_SQUISH | 346 | 0 |
| 174 FIRE_LOW_STAND | 22 | 0 |
| Total | 2,803 | 2,338 |

## 13. Validation history and limits

Earlier temporary MSVC x86 harnesses extracted code from the working tree. These were isolated checks, not a committed regression suite. The Release numbers below are optimized microbenchmarks. No full-game Release baseline has been established.

- **Readback** — hardware and WARP copy checks, missing/disabled notification paths and watchdog bounds. Simulated lost notifications recovered on both drivers. Under a heavy synthetic comparison, adaptive waits cut probes 2,350 → 1,624 and busy calls 2,640 → 1,913 across 300 jobs per version. Total wall time rose 6.66 → 7.34 s. The lighter hardware case added 16 probes in 800 copies. Do not equate fewer probes with faster rendering.
- **Scheduling** — simulated worker caps 0, 1, 2 and 8, overlap, discarded jobs, visible priority, preload exemption, early one-attempt behavior, reserved capacity, pending sector and disabled async. Full game tests still matter for timing and reentrancy.
- **Publication** — 65,536 synthetic entries in batches of 32. Debug worst batch fell from 14.11 to 0.98 ms after reservation and insertion changes. Ordinary averages stayed around 0.44 ms, ~0.47 with profiling. Duplicate base/personalized entries, full budget, LRU, compatible lookup, reset and zero budget tested. Release reservation prototype peak 3.44 → 0.21 ms.
- **Drawing** — earlier 128 comparisons covered clipping, depth and checkerboard. All 65,536 input colors were compared for the stock shadow path using a test shade table. Palette IDs, owner changes, generation and request cleanup tested. The appearance harness reused one resolution/selection for 1,000 repeats and exercised switch-back, missed events, pending assets, identity reuse and forecast removal.
- **Compressed drawing** — 6,144 Debug and 3,072 optimized synthetic comparisons against the previous loop, including raw bodies, negative origins, fully clipped rectangles, equal depth, checkerboard, different Z modes, strips, counters, maximal runs and mixed colors. Median instrumented Debug time for contiguous runs fell from 9.37 to 4.68 µs and fragmented runs from 12.17 to 6.92 µs. Optimized unprofiled results were 2.85 → 1.18 and 3.50 → 1.55 µs. Synthetic fallback colors do not validate actual material art. The A9 run did not exercise clipped or raw bodies.
- **Asset check at handoff** — the current CheckGltfRig.py run again returned 16 PASS and 10 FAIL. The failures are the ten missing files in section 5. This is separate from the gameplay unmapped table. Do not create substitute exports or change the owner's GLBs to turn the checker green.

## 14. Next work and stopping criteria

The owner explicitly raised diminishing returns. Ordinary character drawing is already inexpensive on the tested machine. Mean 0.139 ms per ~10 ms game loop represents about 1.39% of that interval for the measured drawing and bounds path. Halving body drawing again would save about **0.020 ms/frame**. Halving prediction work would save about 0.010 ms/frame. These are potential savings, not FPS predictions. One bounds plus one draw averaged 34.83 µs. A linear 64-character projection is ~2.23 ms, unverified under real load.

1. **Establish whole-engine context.** Instrument tactical simulation, AI, pathfinding, line of sight, animation updates, world and structure blits, lights, dirty rectangles, UI, presentation, scheduling and idle intervals. Use non-overlapping boundaries and report separate wall time and CPU time where possible. Measure actual frame distributions including p95/p99 and peaks. The existing aggregate averages and maxima cannot reconstruct percentiles. Keep an uninstrumented comparison.
2. **Stress the actual failure modes.** Repeat the same A9 save and route, then try 32–64 visible actors, unique outfits, simultaneous movement/firing, multi-tile soldiers, camera edges and occlusion. Exercise player and AI swaps, nested attachments, clothing, sling, dropped packs, give/pickup, scripted edits, slot reuse, sector reload and pending/failed assets. Check muzzle flashes and fallback visually. Correlate screenshots or user observations with timestamps and missedNotifications.
3. **Exercise memory pressure.** Try a reproducible large workload or a temporary lower budget on a test configuration. Record process memory, pool gauges, eviction counts/times, staleEvictions, rejected, rehashes, publishTime, oversize packets and demand misses. Separately test multi-texture GLBs, mip levels and software fallback. Verify protected bases and previously used outfits remain sensible. Restore prior settings. Do not assume the 256 MiB budget was stressed by a 76 MiB run.
4. **Compare full-game Release and Debug.** Inspect available presets and build outputs first. Keep the known Debug deployment recoverable. Use identical assets, saves, camera, loadouts, cold/warm conditions and logging. Repeat runs and record adapter, driver, build revision and active INIs. Separate time to first playable frame from background population. A newer maximum throughput result alone is insufficient.
5. **Only then optimize narrower paths.** Consider forecast reuse if timings show repeated work with unchanged samples. Preserve urgency, due dates, direction, asset completion and retries after eviction or failure. Consider immutable outfit identities if hashes and ordered pose indexing remain expensive. Consider cross-tabulating length with color class before SIMD or header changes. Direct cached-palette lookup was inconsistent on fragmented optimized workloads. Leave automatic batch sizing, independent publication queues, persistent workers, a larger packet and further shader changes deferred absent evidence.
6. **Parallel content backlog.** Section 5 lists missing exports. Resolve the real frame count, clip set and surface behind unmapped counts before requesting art. Validate held-weapon walking, crouched rifle transitions, raising/lowering, pickup/drop and idles. Preserve the remaining animation, equipment, water, blood and corpse work in section 8.

**Suggested starting point for the next session.** Ask which goal the owner wants next if no task is specified. For performance work, the strongest next evidence would come from whole-engine profiling and a stress run. Treat this document as historical context. The live checkout, active mod data and the owner's current request govern the next change.
