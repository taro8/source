# JA2 1.13 | 3D tactical characters

**Player and modder guide | 18 December 2026**

JA2 chooses the action, facing, position and gameplay events. This renderer builds the corresponding character from a posed body and equipment, lights it, renders it into a small image and draws that image into the tactical scene. The result behaves like a sprite. An artist supplies one 3D action for all eight directions.

## Just want to play?

Use the JA2 executable supplied with the character pack and its matching data files. Keep the original game artwork installed. You can play without Blender, Python or configuration edits.

1. Load a tactical save. Pick a healthy regular male merc with a rifle, stand on dry ground, walk a few tiles and turn around.
2. Swap rifles or remove a helmet. Watch the character after closing inventory. The game updates the outfit automatically. A generic weapon may appear briefly while the correct model loads.
3. Try another body type or put the rifle away. This pack covers only some characters and actions. Switching back to original artwork for an unsupported action is expected. A generic gun image does not change which gun the merc carries.

**If everything looks like classic JA2**, check the executable and active mod first. **If a character looks wrong**, see [common problems](#11-diagnosis). For a report, include a screenshot, save, game build, mod name, merc, exact items, stance and steps to repeat it. Mention whether the problem disappears after a few seconds or a full restart.

**If loading feels slow**, see [performance settings](#10-performance-and-preload). Leave automatic graphics selection on for normal play. You can stop here if the test works.

### Making a mod?

Start with [the first test](#1-first-test) and [a shotgun walk override](#2-first-edit). Artists can jump to [Blender export](#3-blender-export), [playback](#5-playback) or [textures](#6-bodies-and-materials). For item packs see [equipment](#7-equipment) and [variants](#8-filters-and-variants). The [coverage matrix](MercenaryAnimationCoverage.md#engine-state-and-surface-matrix) lists candidate actions. The [engineering handoff](GltfRendererHandoff.md) covers implementation, benchmarks and diagnostics.

## 1. First test

Use a build of this branch containing [GltfSoldier.cpp](TileEngine/GltfSoldier.cpp), a working JA2 1.13 installation and the corresponding data pack. A stock executable does not implement these mappings. Blender is needed for authoring only. Python is optional for validation. No conversion tool or preview export is required.

All paths below start at the checkout root unless marked **data-relative**. In this checkout launch `gamedir\JA2.exe` and use `gamedir\Data-1.13` as the data root. A mod may replace files via JA2's virtual file system (VFS). Check which profile is active and which copy of each file it supplies. A higher-priority copy of an XML file should contain the complete table you want loaded. Do not rely on merging individual XML rows.

| File under the data root | Responsibility |
|---|---|
| [TableData/CharacterAnimations.xml](gamedir/Data-1.13/TableData/CharacterAnimations.xml) | Game state and surface to action file, timing, offsets and set inheritance |
| [TableData/CharacterModels.xml](gamedir/Data-1.13/TableData/CharacterModels.xml) | Bodies, textures, meshes, gear, families, fallback rules, filters and variants |
| [TableData/CharacterEquipmentAssignments.xml](gamedir/Data-1.13/TableData/CharacterEquipmentAssignments.xml) | Mod-specific item numbers and exact names |
| [ANIMS/Gltf/CharacterRenderSettings.ini](gamedir/Data-1.13/ANIMS/Gltf/CharacterRenderSettings.ini) | Camera, lighting, stylization, cache and preload |
| `ANIMS\Gltf\Meshes\` | Skinned body and separate equipment GLBs |
| `ANIMS\Gltf\Animations\` | One GLB per action by convention |
| `ANIMS\Gltf\Textures\` | Shared artwork such as `gradient palette.png` |

**Baseline in this checkout.** Only `REGMALE` is mapped. Its `regular-male` mesh is `Photobooth_RGM.glb`. Start with `stand rifle walk.glb` and `stand rifle idle.glb`. There are also crouch, prone and weapon actions. The older `walk.glb` and `rifle-idle.glb` use a different hierarchy. Leave those out of a fresh pack unless a separate compatible rig needs them. Filenames alone never register an action.

1. With the game closed, verify the files above exist. Run [the rig check](#4-check-the-export) if available.
2. Start the game and load a tactical save with a healthy regular male on dry, level ground. Equip an item mapped to `GenericRifle` in the main hand. Use the normal standing pose and ordinary walking mode.
3. Watch idle, take several steps, stop and turn. Both actions should show the same body, palette and equipment. Look at the feet relative to the selected tile and the ground shadow.
4. Empty the main hand and walk again. The baseline uses the original sprite here. Injured movement, water and other unmapped actions can also switch to sprites. This is expected during incremental production.
5. Exit JA2 completely after changing XML, models, textures or animations and relaunch. Render settings can be edited live as described in [section 9](#9-camera-and-appearance). The configuration, loaded assets and failed lookups can persist for the process lifetime. Reloading a save is insufficient. Data edits require no C++ build.

## 2. First edit

**Goal** — Give the shotgun family a distinct walk while retaining the shared idle. This example introduces a new file. Export it before enabling the mapping.

1. Animate an in-place cycle using the same rig as the body. Export `ANIMS\Gltf\Animations\stand shotgun walk.glb` using [section 3](#3-blender-export). Test the file with the checker.
2. Open `CharacterAnimations.xml`. Find `<AnimationSet id="shotgun" inherits="rifle-standard" />` and **replace that one element** with the following block inside `<CharacterAnimations>`.

```xml
<AnimationSet id="shotgun" inherits="rifle-standard">
  <Animation state="WALKING" surface="RGMBASICWALKING"
             playback="normalized" speed="1" loop="true"
             action="Standing - Shotgun - Walk"
             file="ANIMS\Gltf\Animations\stand shotgun walk.glb" />
</AnimationSet>
```

3. Leave `rifle-standard` and the model table intact. The existing `GenericShotgun` family selects `shotgun`. Keep the rifle walk inside `rifle-standard`. A top-level `WALKING` entry without a surface can also match empty hands, injury and water.
4. Restart. Compare two regular males on the same terrain or change one character's equipment. The shotgun should use the new walk and inherited idle. The generic rifle should retain its original walk. Empty hands should still use the original walking sprite.
5. To roll back, restore the original self-closing set and restart. To add a dedicated idle later, add a second row in the same set for `STANDING` and `RGMSTANDING`.

**Why this works.** A state is what JA2 is doing. A surface is the original sprite sheet JA2 chose for that state and situation. An animation set selects an equipment-specific performance of that same action. Two families can use the same state and surface with different GLBs. Conversely, one sheet can supply several states.

## 3. Blender export

### Preserve one rig contract

Get the editable Blender file that produced the active body, its linked resources and the saved export settings from the artist. The old Photobooth is useful for visual reference. Check the rig before reusing its actions. Use one canonical armature for the body, equipment and actions. There is **no separate skeleton file**. The body GLB carries the hierarchy, rest transforms and skin. Each animation supplies local transforms by node name. Each weighted accessory carries its own skin and inverse bind matrices.

Keep the production rig and its controls in Blender. Work on a copy or use export options to evaluate modifiers. Do not permanently apply a Mirror modifier just to export both sides. Check that the exported mesh still has a skin. Preserve scale, origin, facing, rest pose, axis conversion and armature object settings across exports. If you rebuild Rigify or change bone parenting, recheck every dependent action and accessory.

| Setting | Body or weighted gear | Action |
|---|---|---|
| Format | glTF 2.0 binary, `.glb` | Same |
| Selection | Intended mesh objects and their armature | Animated armature with the intended actions selected for export |
| Armature | Use rest position for the bind pose, retain every required joint, parent and socket | Same exported hierarchy, bake evaluated motion |
| Remove armature object | Preserve the wrapper used by the baseline rig, `Human.rigify` | Match the body exactly |
| Flatten hierarchy / add leaf bones | Off | Off |
| Skinning | On, normalized weights, at most four effective influences per vertex | Mesh and skin data unnecessary |
| Animations | Off | On, one or more clips per file |
| Materials, normals, UVs | Export named materials, normals and UVs. Images None for shared textures | Unnecessary |
| Compression and shape keys | Disable Draco, Meshopt and morph targets | No morph-weight tracks |

Exporter labels vary. Verify the resulting file even when the checkboxes look right. Keep custom attachment bones in the exported hierarchy. With deform-only export, mark required custom bones as deforming and check that they survive. The current body includes `weapon.l` and `weapon.r`. Preserve spelling and case.

### Body or clothing

1. Fit the mesh to the canonical rest pose. Bind it to the armature. Use vertex groups named after its deform bones. Normalize weights and eliminate unweighted vertices. Keep a clean ground contact at the origin.
2. Split parts that may be hidden into separately named mesh objects. A material boundary alone cannot hide an object. Assign [material names](#6-bodies-and-materials) deliberately.
3. Export the selected mesh and rig together with animations disabled. Use Apply Modifiers in the exporter for procedural geometry such as the mirrored half. Check both sides, normals, UVs and weights.
4. Register the GLB in `CharacterModels.xml`. Use a body binding for a character or a family for wearable gear. A vest can use the same shoulder and torso groups as the body. No special group named after the item is required.

### Action

1. Pose with the Blender controls. Bake or sample the evaluated deform-bone transforms so constraints and IK are represented in the exported keys. JA2 does not run Rigify.
2. Export a complete in-place cycle for movement. Keep planted feet consistent with game translation. Repeat the first pose at the final key for looping clips. For a one-shot, finish on the intended last pose.
3. Check the range of each exported action. Check for stray NLA strips or tracks extending the duration. Use LINEAR or STEP interpolation. A clip may animate a subset of nodes. Every animated target must resolve.
4. Export to its final path. Keep names stable when revising an existing animation. Add or update the XML row only if the mapping or timing changes.
5. Validate, restart JA2 and observe transitions at normal game scale. If asset size jumps unexpectedly, look for embedded images, unrelated actions, extra mesh data or a full control rig.

### Format limits

Use ordinary triangle primitives. The renderer accepts up to 65,536 positions and 393,216 indices per primitive, with a multiple of three indices. These are rejection limits, not recommended production budgets. UV seams and split normals can increase exported vertex counts. Only `JOINTS_0` and `WEIGHTS_0` are used. Morph targets and cubic spline animation samplers are rejected. Export translation, rotation and scale channels. A body animation target with a matrix transform is unsupported.

The loader accepts at most one buffer and no required glTF extensions. It validates with cgltf. A separate glTF file with a relative binary buffer is possible, but GLB is the working convention. Keep each file read by the renderer within 32 MiB. Relative image and buffer URIs resolve from the asset's directory within `ANIMS\Gltf`. Use local files. XML paths instead start at the data root. Spaces in quoted XML paths work.

## 4. Check the export

The optional [CheckGltfRig.py](tools/CheckGltfRig.py) needs Python 3.8+ and no packages. Run from the checkout root in PowerShell. Use `py -3` in place of `python` if appropriate.

```powershell
# Compare every mapped GLB action with the configured REGMALE body.
python tools/CheckGltfRig.py

# Check an unpublished action before editing the XML.
python tools/CheckGltfRig.py "gamedir\Data-1.13\ANIMS\Gltf\Animations\stand shotgun walk.glb"
```

Use `--data "path\to\Data-1.13"` for a complete alternative data tree, `--body REGFEMALE` for another registered body, or `--clip "Name"` with an explicit multi-clip GLB. The checker reads physical files. It cannot combine VFS layers. By default it checks **all** XML actions against one body, so select explicit files when rigs intentionally differ.

Check walk and idle first. In the 17 December development checkout, 16 checks passed and 10 mapped exports were missing (three burst and seven hip-fire files). Check paths and pack contents before altering the rig. Recheck your own distribution.

A failure returns exit code 1 and prints up to eight example issues per action. Compare the first unexpected parent. For example, `DEF-spine` parented to `root` in an old clip and `Human.rigify` in the current body indicates different exported hierarchies. Re-export from the same armature preset. Renaming a file or removing the parent check cannot convert local coordinates.

A pass checks the selected clip, target names, direct parents and supported channel types and interpolation. It does not evaluate binary key values, skin weights, equipment, bind-pose alignment, XML selection at runtime or visual quality. Always do the game test.

## 5. Playback

Write XML as UTF-8, use decimal points and preserve capitalization. Escape `&` as `&amp;` in values. Keep a single `CharacterAnimations` root with direct `Animation` and `AnimationSet` children. Put set-specific `Animation` rows one level inside that set. Reference parents by `inherits`, never by nesting sets.

### Choose the key

Look up the state in [Animation Control.h](Tactical/Animation%20Control.h) and the resolved surface in [the matrix](MercenaryAnimationCoverage.md#engine-state-and-surface-matrix). Cross-check substitutions in [Animation Control.cpp](Tactical/Animation%20Control.cpp) and sprite filenames in [Animation Data.cpp](Tactical/Animation%20Data.cpp). The XML parser uses the names registered in [BodyTypeDB.cpp](Tactical/LogicalBodyTypes/BodyTypeDB.cpp).

| Regular male example | State | Surface |
|---|---|---|
| Ordinary long-gun walk | `WALKING` | `RGMBASICWALKING` |
| Empty or other hand substitution | `WALKING` | `RGMNOTHING_WALK` |
| Injured walk | `WALKING` | `RGMHURTWALKINGR` or `RGMHURTWALKINGN` |
| Wading | `WALKING` | `RGMWATER_R_WALK` or `RGMWATER_N_WALK` |
| Standing idle | `STANDING` | `RGMSTANDING` |
| Empty-hand idle | `STANDING` | `RGMNOTHING_STD` |
| Ordinary run | `RUNNING` | `RGMRUNNING` |
| Crawl | `CRAWLING` | `RGMPRONE` |

A surface called `NOTHING` may also cover other hand items. To add an empty-hand walk, put a top-level row for `WALKING` plus `RGMNOTHING_WALK` only if all users of that surface should share it. Define more specific equipment overrides when needed. There is no automatic `unarmed` set. A state may use only part of a sheet. Verify actual frame ranges for transitions such as `PRONE_DOWN` and `CRAWLING`.

### Selection order

1. JA2 resolves the body, current state and surface. The renderer collects the equipped visuals and evaluates variants.
2. Check conditional animation sets first, main hand before other slots. Then check ordinary sets, again main hand first. A variant can override one state and leave the underlying family set available for others.
3. Within each set, try **state plus exact surface**, then **state alone**, then the parent in the same order. A generic child row can therefore mask an exact parent row. Avoid missing parents and inheritance loops.
4. Finally try top-level global mappings, exact before generic. Duplicate rows for the same key in one scope overwrite earlier rows. Use one explicit definition per key.
5. If nothing matches, JA2 continues through its existing sprite path. If a row matches but its file cannot be used, the renderer also falls back to sprites. It does **not** retry a parent after a selected GLB fails. Omit unfinished rows.

### Animation attributes

| Attribute | Meaning |
|---|---|
| `state`, `file` | Required registered state and data-relative asset path |
| `surface` | Optional exact surface. Omit only when every substitution should use that pose |
| `action` | Blender action name. For a multi-animation GLB, JA2 uses this exact name unless you specify a named `clip` |
| `clip` | Exact internal animation name, overriding `action`. Omit or use `*` for automatic selection. A single animation is selected regardless of its name. Named matches must be unique and case-sensitive |
| `start` | Optional nonnegative time in seconds. By default the earliest input key across channels supplies the start and the latest supplies the end. No need to enter `0.041666667` manually |
| `playback` | `normalized`, `independent` or `legacy`. Omission selects legacy |
| `syncDuration` | Default false. For a linear, non-looping independent clip, set true to time JA2's frame steps to the clip duration divided by speed. This changes when gameplay events occur in single player. Use only for transitions with a fixed frame sequence. Missing assets and network games retain stock timing. |
| `speed` | Positive multiplier, default 1 for normalized and independent. Omit for legacy or the row is skipped |
| `fps` | Positive value. Required for legacy. Defaults to 24 for independent. Normalized ignores it for timing |
| `loop` | `true` by default for normalized and independent. Use `false` for a single progression. Legacy uses JA2's frame directly |
| `forward`, `right` | Optional facing-relative ground offsets in native pixels. Negative moves backward or left. Each defaults to 0. Keep absolute values at most 128 |

**Normalized** follows the current JA2 frame within its direction. At speed 1, frame `i` of `N` samples fraction `i/N` for a loop, so the repeated last pose is skipped. A non-looping clip uses `i/(N-1)` to reach the final key. A speed of 0.8 advances four visual cycles in five JA2 cycles. Changing the clip length alone does not slow normalized movement. Check foot sliding before adjusting speed.

**Independent** uses elapsed game time multiplied by speed and quantized to `fps`. Use it for breathing or other continuous idle animation. For example, a 2-second source loop at 0.5 takes 4 seconds. A non-looping clip holds its final pose. Changing the selected clip or soldier identity resets the clock. Paused animation stops accumulating time.

**Legacy** samples `start + directionalFrame/fps`. Use this when keys correspond to the existing sheet's frame numbering. JA2 still controls state transitions, movement, action points and events in all modes. Inspect event frames and transitions in game before accepting a new action. Independent playback is a poor choice for a pose that must coincide with a specific JA2 event.

## 6. Bodies and materials

For one item, add a single row in `CharacterModels.xml`. The live Red Beret example is `<Gear item="288" slot="helmet" file="ANIMS\Gltf\Meshes\helmet red beret.glb" />`. For a shared model, use `file` directly on a `Family` and assign items to its exact ID. See the [complete inventory slot list](#inventory-slot-reference) for numeric IDs and XML names.

For a body with its own file, use `<Body type="BIGMALE" file="ANIMS\Gltf\Meshes\large male.glb" />`. For reusable mesh IDs, define each file once in `CharacterModels.xml` and bind it by ID. These existing rows illustrate the syntax. Do not duplicate them.

```xml
<Mesh id="regular-male" file="ANIMS\Gltf\Meshes\Photobooth_RGM.glb" />
<Body type="REGMALE" mesh="regular-male" />
<Texture material="gradient palette" file="ANIMS\Gltf\Textures\gradient palette.png" />
```

To add another body, register a new mesh ID, bind it to `BIGMALE`, `STOCKYMALE` or `REGFEMALE`, then add rows for that body's surfaces. Test all shared gear and clips against it. The animation key has no independent body-type attribute. Regular and stocky male can resolve to the same surface. Plan for a common rig and compatible poses in that case.

### Choose how a part gets its color

| Desired appearance | Authoring rule |
|---|---|
| Profile pants | Untextured body material `pants`. Uses the pants palette ramp when available |
| Profile shirt | Untextured body material `shirt` or `vest` |
| Profile skin | Untextured body material `skin`, `body` or `face` |
| Profile hair | Untextured body material `hair` |
| Shared palette or fabric | Give all participating materials the same exact name and UVs, then add one `Texture` mapping |
| Fixed solid color | Use an untextured material and `[Material Colors]` in CharacterRenderSettings.ini, or its exported base color |

The profile aliases ignore case and apply to the body. Separate equipment does not automatically inherit those colors. Shared texture keys and fixed material overrides use exact names. Watch for Blender suffixes such as `.001`. A node name and a material name serve different purposes. On the active mesh, the `tshirt` node uses material `shirt`, the head and arms use `body`, and both belt and boots use `gradient palette`. Changing `COLOR_1 = boots 62 48 16` will not recolor a textured object named boots.

**Shared texture workflow.** Export Materials = Export, Images = None and UVs enabled. Preserve the material name. Use the first UV map when no texture slot exists. Put the PNG or JPEG under `ANIMS\Gltf\Textures`. Images may be up to 4096 × 4096. Reuse the same path for shared images. An embedded base-color image or a relative image URI also works.

With usable UVs, the shared image takes priority, followed by the asset's base-color texture. Without a usable texture the renderer checks `[Material Colors]`, the body palette, then the material base color. Vertex colors can modulate the result where no fixed or profile override applies. Export normals for directional lighting. Use simple base colors and alpha masks. Do not depend on Blender shader graphs, normal maps, metallic reflections or translucent layering. A `Texture` mapping is global to its material name. For different artwork per family, use distinct exported material names and mesh bindings. There is no per-family texture attribute.

### Keep textures small and palette colors precise

For ordinary clothing and weapons, start with a 512-pixel longest edge. Share images across meshes. A 4096 x 4096 RGBA image takes 64 MiB decoded, even if its PNG is tiny. A 512 x 512 version takes 1 MiB before mipmaps. Several unique images on a single outfit add up quickly.

In `[Texture Management]`, `MAX_TEXTURE_RESOLUTION = 512` reduces larger ordinary images at load time while keeping their proportions. Source files stay intact. `GENERATE_MIPMAPS = TRUE` lets the GPU use smaller copies for fine detail. Restart after changing texture settings.

For a grid of exact color swatches, filtering can mix adjacent colors. The supplied palette already has this exception in CharacterModels.xml. Edit the existing row if needed.

```xml
  <Texture material="gradient palette" file="ANIMS\Gltf\Textures\gradient palette.png" preserve="true" />
```

`preserve="true"` keeps the original size, skips mipmaps and samples individual pixels on the GPU. Keep this image compact yourself. Place UVs inside each swatch and check boots and belt in several directions. The exception does not disable lighting or tinting.
## 7. Equipment

### Inventory slot reference

JA2 defines 55 soldier inventory positions (0 through 54). Use the XML value below in `CharacterModels.xml`. Numbers work for every slot. The engine constants are for reading source code. The Old column marks slots used by the classic inventory layout.

| ID | Position | XML attribute | Engine constant | Old |
|---:|---|---|---|:---:|
| 0 | Helmet | `slot="helmet"` | `HELMETPOS` | Yes |
| 1 | Body armour | `slot="vest"` | `VESTPOS` | Yes |
| 2 | Leg armour | `slot="legs"` | `LEGPOS` | Yes |
| 3 | Face gear 1 | `slot="3"` | `HEAD1POS` | Yes |
| 4 | Face gear 2 | `slot="4"` | `HEAD2POS` | Yes |
| 5 | Main hand | `slot="hand"` | `HANDPOS` | Yes |
| 6 | Off hand | `slot="offhand"` | `SECONDHANDPOS` | Yes |
| 7 | Load-bearing vest | `slot="lbevest"` | `VESTPOCKPOS` | No |
| 8 | Left thigh rig | `slot="leftholster"` | `LTHIGHPOCKPOS` | No |
| 9 | Right thigh rig | `slot="rightholster"` | `RTHIGHPOCKPOS` | No |
| 10 | Combat pack | `slot="combatpack"` | `CPACKPOCKPOS` | No |
| 11 | Backpack | `slot="backpack"` | `BPACKPOCKPOS` | No |
| 12 | Gun sling | `slot="sling"` | `GUNSLINGPOCKPOS` | No |
| 13 | Knife | `slot="13"` | `KNIFEPOCKPOS` | No |

#### Storage pockets

These IDs refer to the contents of a pocket. The carrier and its local pocket index describe the new inventory layout. Which pockets are usable depends on the equipped load-bearing equipment (LBE). The index is zero-based within that carrier.

| ID | Pocket | XML attribute | Engine constant | Carrier (slot) | Local index | Old |
|---:|---|---|---|---|---:|:---:|
| 14 | Big 1 | `slot="14"` | `BIGPOCK1POS` | Combat pack (10) | 4 | Yes |
| 15 | Big 2 | `slot="15"` | `BIGPOCK2POS` | Combat pack (10) | 5 | Yes |
| 16 | Big 3 | `slot="16"` | `BIGPOCK3POS` | Combat pack (10) | 6 | Yes |
| 17 | Big 4 | `slot="17"` | `BIGPOCK4POS` | Backpack (11) | 8 | Yes |
| 18 | Big 5 | `slot="18"` | `BIGPOCK5POS` | Backpack (11) | 9 | No |
| 19 | Big 6 | `slot="19"` | `BIGPOCK6POS` | Backpack (11) | 10 | No |
| 20 | Big 7 | `slot="20"` | `BIGPOCK7POS` | Backpack (11) | 11 | No |
| 21 | Med 1 | `slot="21"` | `MEDPOCK1POS` | Load-bearing vest (7) | 10 | No |
| 22 | Med 2 | `slot="22"` | `MEDPOCK2POS` | Load-bearing vest (7) | 11 | No |
| 23 | Med 3 | `slot="23"` | `MEDPOCK3POS` | Left thigh rig (8) | 4 | No |
| 24 | Med 4 | `slot="24"` | `MEDPOCK4POS` | Right thigh rig (9) | 4 | No |
| 25 | Small 1 | `slot="25"` | `SMALLPOCK1POS` | Load-bearing vest (7) | 0 | Yes |
| 26 | Small 2 | `slot="26"` | `SMALLPOCK2POS` | Load-bearing vest (7) | 1 | Yes |
| 27 | Small 3 | `slot="27"` | `SMALLPOCK3POS` | Load-bearing vest (7) | 2 | Yes |
| 28 | Small 4 | `slot="28"` | `SMALLPOCK4POS` | Load-bearing vest (7) | 3 | Yes |
| 29 | Small 5 | `slot="29"` | `SMALLPOCK5POS` | Load-bearing vest (7) | 4 | Yes |
| 30 | Small 6 | `slot="30"` | `SMALLPOCK6POS` | Load-bearing vest (7) | 5 | Yes |
| 31 | Small 7 | `slot="31"` | `SMALLPOCK7POS` | Load-bearing vest (7) | 6 | Yes |
| 32 | Small 8 | `slot="32"` | `SMALLPOCK8POS` | Load-bearing vest (7) | 7 | Yes |
| 33 | Small 9 | `slot="33"` | `SMALLPOCK9POS` | Load-bearing vest (7) | 8 | No |
| 34 | Small 10 | `slot="34"` | `SMALLPOCK10POS` | Load-bearing vest (7) | 9 | No |
| 35 | Small 11 | `slot="35"` | `SMALLPOCK11POS` | Left thigh rig (8) | 0 | No |
| 36 | Small 12 | `slot="36"` | `SMALLPOCK12POS` | Left thigh rig (8) | 1 | No |
| 37 | Small 13 | `slot="37"` | `SMALLPOCK13POS` | Left thigh rig (8) | 2 | No |
| 38 | Small 14 | `slot="38"` | `SMALLPOCK14POS` | Left thigh rig (8) | 3 | No |
| 39 | Small 15 | `slot="39"` | `SMALLPOCK15POS` | Right thigh rig (9) | 0 | No |
| 40 | Small 16 | `slot="40"` | `SMALLPOCK16POS` | Right thigh rig (9) | 1 | No |
| 41 | Small 17 | `slot="41"` | `SMALLPOCK17POS` | Right thigh rig (9) | 2 | No |
| 42 | Small 18 | `slot="42"` | `SMALLPOCK18POS` | Right thigh rig (9) | 3 | No |
| 43 | Small 19 | `slot="43"` | `SMALLPOCK19POS` | Combat pack (10) | 0 | No |
| 44 | Small 20 | `slot="44"` | `SMALLPOCK20POS` | Combat pack (10) | 1 | No |
| 45 | Small 21 | `slot="45"` | `SMALLPOCK21POS` | Combat pack (10) | 2 | No |
| 46 | Small 22 | `slot="46"` | `SMALLPOCK22POS` | Combat pack (10) | 3 | No |
| 47 | Small 23 | `slot="47"` | `SMALLPOCK23POS` | Backpack (11) | 0 | No |
| 48 | Small 24 | `slot="48"` | `SMALLPOCK24POS` | Backpack (11) | 1 | No |
| 49 | Small 25 | `slot="49"` | `SMALLPOCK25POS` | Backpack (11) | 2 | No |
| 50 | Small 26 | `slot="50"` | `SMALLPOCK26POS` | Backpack (11) | 3 | No |
| 51 | Small 27 | `slot="51"` | `SMALLPOCK27POS` | Backpack (11) | 4 | No |
| 52 | Small 28 | `slot="52"` | `SMALLPOCK28POS` | Backpack (11) | 5 | No |
| 53 | Small 29 | `slot="53"` | `SMALLPOCK29POS` | Backpack (11) | 6 | No |
| 54 | Small 30 | `slot="54"` | `SMALLPOCK30POS` | Backpack (11) | 7 | No |

#### Choosing the right slot

- Use `slot="vest"` for body armour and `slot="lbevest"` for the rig worn over it. To show a backpack use `slot="backpack"`. Slot 17 checks the first big pocket inside it.
- Use `slot="3"` or `slot="4"` for face gear and `slot="13"` for a knife. These have no named aliases. The renderer skips `sling` in classic inventory mode.
- `placement="equipped"` (default) checks the item itself. `placement="attachment"` checks items attached to it. `placement="both"` checks both. For example, a scope on a held rifle uses the hand slot with attachment placement. The slot determines where to look for an item. A socket or skin determines where the model appears.
- A filter such as `<EquipmentFamily slot="hand">AK</EquipmentFamily>` must match the slot declared by that family. Mapping a slot does not make an item legal to equip there.

Sources: [inventory definitions and pocket tables](Tactical/Item%20Types.h) and [renderer slot parsing and equipment selection](TileEngine/GltfSoldier.cpp).

A **mesh** identifies geometry. A **family** associates a visual with an inventory slot and optionally an animation set. A **rule** or **assignment** maps game items to that family. The game still owns item stats. Many item IDs can share the same family and rendered sprites.

| Current family | Mesh ID | Slot | Animation set |
|---|---|---|---|
| `GenericRifle` | `fn-fal` | 5 | `rifle-standard` |
| `AK` | `ak47` | 5 | `ak` |
| `MP5` | `MP5` | 5 | `smg` |
| `GenericShotgun` | `shotgun` | 5 | `shotgun` |
| `GenericVest` | `kevlar-vest` | 1 | None |
| `GenericHelmet` | `kevlar-helmet` | 0 | None |
| `GenericCombatPack` | `combat-backpack` | combatpack | None |
| `GenericBackpack` | `big-backpack` | backpack | None |

The three child sets currently inherit `rifle-standard`. The base rules map rifle and MG classes to `GenericRifle`, SMGs to `MP5`, shotguns to `GenericShotgun` and vest armour to `GenericVest`. The `AK` and `Krinkov` prefixes select `AK` ahead of class rules. Use explicit assignments for exceptions.

### When an item is missing or looks generic

A bad attachment can be omitted while the body and other gear still draw. A failed replacement should leave the body part visible. For a missing two-handed gun, the renderer tries the class model and then the generic rifle. One-handed backups use `DefaultPistol` and `DefaultPistolLeft` independently. Keep the offhand clear for a two-handed weapon. Empty hands should stay empty. Test your specific weapon after loading finishes, since a temporary shared pose can also display a generic gun.

### Line up a muzzle flash

Put one Empty named `muzzle flash position` at the barrel tip in the weapon export. Verify it survives export. Missing or ambiguous markers make the renderer estimate the tip from triangles toward glTF +Z. In CharacterAnimations.xml, copy a working firing row and retain its `flashFile`. For example, `flashStart="2"` and `flashEnd="4"` show the flash on frames 2 through 4 inclusive, counting from 1. Keep the flash plane's origin, UVs and PNG transparency. Check repeated shots and bursts facing both ways. The global `[Muzzle Flash] SCALE` and item `flashScale` multiply together. Zero in either hides the flash.

### Add a wearable

For a new skinned helmet, edit the existing helmet family in `CharacterModels.xml`. This example uses a shared mesh ID. You can also put `file` directly on `Family` and omit the mesh registration. Named and numeric slots are supported. See [Item Types.h](Tactical/Item%20Types.h) for inventory constants.

```xml
<Mesh id="cloth-cap" file="ANIMS\Gltf\Meshes\cloth cap.glb" />
<Family id="GenericHelmet" mesh="cloth-cap" slot="0" socket="-" />
<Rule armourClass="ARMOURCLASS_HELMET" family="GenericHelmet" />
```

This example affects the whole helmet class. For a single item, omit the class rule and assign one ID. Armour rules support `ARMOURCLASS_HELMET`, `ARMOURCLASS_VEST` and `ARMOURCLASS_LEGGINGS`. Use just one selector per rule, such as `item`, `armourClass`, `weaponClass` or `namePrefix`.

- **Weighted** — Omit `socket` or set it to `-`. Export with the rig. The renderer resolves weighted joints by name on the posed body and uses the accessory's inverse bind matrices. Share the same rest pose and units.
- **Rigid** — Export an unskinned mesh with its offset authored relative to the socket, then set `socket` to the exact body node name. Its local transform is applied with that node's posed world transform.
- **Body-space fallback** — For a mesh already placed in body rest space, use `socket="-" rigidFallback="DEF-spine.003"` as in the vest. Only when the asset has no skins does JA2 apply the bone's change from rest. A skinned replacement uses weights. A wrong socket or an incompatible skin can leave the item missing or misplaced.

### Match items by name

Use one selector per row. These alternatives illustrate different scopes. Remove the active numeric Gear for 288 before trying a name override for that item.

```xml
<Gear szLongItemName="Red Beret" slot="helmet" file="ANIMS\Gltf\Meshes\helmet red beret.glb" />
<Rule szItemName="Beret" family="GenericHelmet" />
```

The first targets the full name. The second matches every item with the short name Beret, including the green and blue versions. Both fields use the active localized item names. A translated game or another mod can change those names. Choose a numeric ID when several items share both names. To assign a family by name in a mod, put `<Item szLongItemName="Red Beret" />` or `<Item szItemName="Beret" />` inside its `Group` in `CharacterEquipmentAssignments.xml`. These attributes also work on `Gear` and `Rule`, as does `szWeaponName` for guns. Escape an ampersand as `&amp;` in XML.

### Adapt to another mod

Prefer an assignment file in the mod's `TableData` directory. Keep the shared family definitions unchanged. Read local `uiIndex` values from `TableData\Items\Items.xml` and exact `szWeaponName` strings from `TableData\Items\Weapons.xml`. These numbers and names are examples only.

```xml
<Assignments>
  <Group family="AK">
    <Items>1001, 1002, 1003</Items>
    <Item id="1004" />
    <Item szWeaponName="Example Model" />
  </Group>
</Assignments>
```

Use commas, including across lines. Exact names ignore outer whitespace and ASCII case, preserve punctuation and can match more than one item. The last assignment for a repeated ID or name wins. An author maintaining Items.xml can instead add `<VisualFamily>AK</VisualFamily>` inside the item's `ITEM` element.

**Priority within a slot** runs from highest to lowest.

1. Direct item binding in CharacterModels.xml, for example `<Gear item="1001" slot="5" mesh="ak47" animationSet="ak" />`.
2. Inline `VisualFamily` in Items.xml.
3. Assignment by numeric ID, then an item-specific family `Rule`.
4. Exact `szLongItemName`, then `szItemName`, then `szWeaponName` for a gun. Within a field, assignments from the mod table precede model rows in file order.
5. Longest matching case-insensitive `namePrefix` (alias `weaponNamePrefix`). This uses the short game field, limited to 20 bytes in this build. Avoid broad prefixes.
6. Matching class rule.

The first candidate with a loadable mesh wins per slot. This does not guarantee that its skin will pose correctly. Direct `Gear` bypasses family identity. Give it its own `animationSet` if necessary. Use family assignments when filters should recognize the item. Missing equipment can also remove the animation set that would have selected the action.

## 8. Filters and variants

Put these elements directly inside `CharacterModels`. This illustrative rule hides the entire `tshirt` node when the vest and one of two hand families are present. Only enable it if the vest covers the hidden geometry.

```xml
<Filter name="WearingVest">
  <EquipmentFamily slot="vest">GenericVest</EquipmentFamily>
</Filter>
<Filter name="VestAndLongGun">
  <AND>
    <FilterRef name="WearingVest" />
    <OR>
      <EquipmentFamily slot="hand">GenericRifle</EquipmentFamily>
      <EquipmentFamily slot="hand">AK</EquipmentFamily>
    </OR>
  </AND>
</Filter>
<Variant family="GenericVest" filter="VestAndLongGun" hideBody="tshirt" />
```

Filters see the original resolved equipment before any changes. Adjacent children of `Filter` imply AND. Use `AND`, `OR` and single-child `NOT`. A `FilterRef` may refer to a definition later in the same file. Unknown families, invalid references, cycles and invalid slot combinations disable the affected variant, including inside `NOT`. Keep names unique.

The optional `EquipmentFamily` slot may be numeric or `helmet` (0), `vest` (1), `legs` (2), `hand` (5), `offhand` (6) or `backpack` (11). Omitting it tests the family's configured slot. A variant requires its target family to be equipped. The first valid matching variant per family wins. Put specific conditions first.

| Optional variant attribute | Effect |
|---|---|
| `mesh` | Replace the target's mesh while retaining its socket and rigid fallback |
| `animationSet` | Try a conditional action set before ordinary family actions |
| `hideBody` | Hide one exact mesh node on the copied body pose. Other characters keep their own geometry |
| `extraMesh` | Add one registered mesh to the pose |
| `extraSocket` | Attach the extra mesh to a named node. Defaults to weighted mode |

Define every referenced ID in its own table. Include all desired effects in the winning variant. Test both outcomes by removing one of the required items.

## 9. Camera and appearance

Edit [CharacterRenderSettings.ini](gamedir/Data-1.13/ANIMS/Gltf/CharacterRenderSettings.ini). **Live reload is off in this checkout.** Close JA2 before editing and restart afterward. For repeated appearance tests, enable the following before launch. The steps below assume polling is enabled.

```ini
[Debug]
LIVE_RELOAD = TRUE
RELOAD_INTERVAL_MS = 500
```

1. Launch the updated executable and load a tactical scene with a visible GLB character. Edit the active data profile's file. Try `PIXEL_SIZE = 1.5` in `[Appearance]` as a visible test, then restore it to 1.
2. Save the file. The game checks every 500 ms by default (range 100–60000 ms) and waits another 75 ms for stable contents. A valid edit refreshes the tactical view, including the outline and camera-relative animation offsets. An editor that pauses the game in the background may require switching back to JA2 first.
3. The first draw rebuilds visible sprites on demand. JA2 clears the rendered cache and pending work. Restart for backend or texture changes.
4. For local adjustments, place an optional `ANIMS\Gltf\CharacterRenderSettings.Override` alongside the INI before starting JA2. It uses the same keys and takes priority. Edit either file while playing. Restart if you add an override that the active VFS profile has not indexed.

Use a semicolon at the start of comment lines. Keep existing scalar keys, including the debug section, and edit their values in place. Malformed numbers, invalid booleans, out-of-range values and missing previously loaded scalar keys can cause the edit to be rejected. The last valid settings stay active. Correct the file and save again. Numbered light and material rows can be added or removed. XML mappings and GLB or image changes still require a restart.

Set `LIVE_RELOAD = FALSE` for distribution. Once polling is off, re-enabling it requires saving TRUE and restarting JA2. The supplied INI enables per-pixel lighting and self-shadowing.

### Start with one change

For a subtle stepped sprite look, try this in CharacterRenderSettings.Override. Leave the other values at their shipped settings.

```ini
[Lighting]
SHADING_STEPS = 8
SHADING_BLEND = 0.5
```

| If you see… | Try first |
|---|---|
| Entire character too dim | Increase `[Color] EXPOSURE` by 0.25 stops |
| Dark fabric loses folds | Raise `[Tone] TONE_SHADOW` from 0.17333 to 0.22, then check `TONE_DARK` |
| Lit areas look washed out | Lower `TONE_HIGHLIGHT` and `TONE_WHITE` |
| Skin alone is too dark | Increase `[Appearance] SKIN_BRIGHTNESS` |
| Face too dark under a hat | Reduce `[Self Shadows] STRENGTH` or increase `[Lighting] AMBIENT` slightly |
| Speckles on a lit surface | Raise `[Self Shadows] BIAS` a little. Lower it if cast shadows detach |
| Movement stutters on a cold cache | Compare `MAP_SIZE = 64` with 128 or disable self shadows for a timing comparison |

### Camera and position

- **Camera** uses orthographic projection. In `[Camera]` increase `SCALE` to zoom in. For 5% larger characters try 30.08955 instead of 28.656716. `NORTH_YAW`, `ELEVATION` and `DIRECTION_STEP` are degrees. The Photobooth reference uses Blender X rotation 60° and orthographic scale 6.7. JA2 uses 30° elevation above the ground. Positive `OFFSET_X` goes right and positive `OFFSET_Y` goes down in native screen pixels.
- **Alignment** starts with the model origin and feet. Check four opposite-facing pairs. A constant screen displacement suggests a camera anchor issue. A displacement that turns with the actor suggests the pose origin or `forward` and `right` on that clip. These offsets move body and shadow together. The existing idle has `forward="-2.2"` and the walk has no offset. Check the first step before changing every action. Oversized poses can clip against the 256 × 256 native render area.

### Equipment lighting

Set `[Equipment Lighting] ENABLED = TRUE` to tune all equipped meshes independently, including variant extras. Clothing exported as part of the body GLB still uses the body settings. Older INIs without this section keep the original shared lighting.

1. To check a palette, set `LIGHTING_STRENGTH = 0` and keep `[Equipment Color]` neutral (exposure 0, contrast, gamma and saturation 1). The material is unlit. JA2 still applies texture or material tint, 16-bit color conversion, pixelation and outlines. Compare interior pixels against an unlit Blender view.
2. Raise `LIGHTING_STRENGTH` toward 1 to restore shading. The supplied 0.65 mixes 65% of the equipment lighting with 35% unlit color in linear space. Adjust `[Equipment Tone]` and the equipment `AMBIENT` and `SHADOW_STRENGTH` controls as for the body.
3. `SELF_SHADOW_STRENGTH` controls direct sun blocked on gear. The body uses `[Self Shadows] STRENGTH`. Both share the master self-shadow switch, map, light directions and shading steps. Even unlit gear casts shadows. Ground shadows are independent.
4. Save the INI with live reload active to refresh cached sprites. Toggle `[Equipment Lighting] ENABLED` to compare against the original shared settings.

### Light and color

1. **[Lights]** lists `LIGHT_1` through `LIGHT_32` in order. Each value gives Blender XYZ Euler angles in degrees and a positive strength. The first active light supplies the sun direction for both shadow passes. Later lights remain unshadowed. Keep the sun above the ground. Export mesh normals for lighting.
2. **[Lighting]** adds `AMBIENT` to the linear brightness after the tone curve and shadow strength. It leaves the curve input unchanged. Start at 0.05 for a subtle lift. A value of 1 adds a full unit of brightness and can wash out highlights. `SHADOW_STRENGTH` controls how far the darker values lie below the midtone. Zero lifts them to the midpoint, 1 preserves them and 2 deepens them. `SHADING_STEPS` at 0 leaves the lighting smooth. Choose 2–64 levels and use `SHADING_BLEND` from 0 to 1 to blend toward fully stepped shading.
3. **[Tone]** maps light to linear brightness. The seven keys run from `TONE_BLACK` through `TONE_SHADOW`, `TONE_DARK`, `TONE_MIDTONE`, `TONE_LIGHT` and `TONE_HIGHLIGHT` to `TONE_WHITE`. The renderer compresses the directional light sum L (excluding ambient) to `L / (1 + L)` and spaces the points evenly along that range. At L = 1 the midpoint applies. Keep multipliers ascending for a natural progression. The game builds a lookup table once when loading.
4. **[Color]** grades the body before pixelation and outlining. Gear shares this grade when separate equipment lighting is disabled. `EXPOSURE` uses stops, with 0 neutral. `CONTRAST` pivots around middle gray. Higher `GAMMA` lifts midtones. `SATURATION` at 0 removes color. All three default to 1. These adjustments leave terrain alone.
5. **[Appearance]** controls `SKIN_BRIGHTNESS` in linear light, `PIXEL_SIZE` from 1 to 256 including decimals such as 1.2, `OUTLINE_WIDTH` in native pixels and `OUTLINE_STRENGTH` from 0 to 1. Set width or strength to 0 to disable outlines. **[Material Colors]** entries `COLOR_1` through `COLOR_128` take an exact untextured material name and three 0–255 sRGB bytes. Quote names containing spaces.

### Two separate shadows

**[Self Shadows]** uses a temporary depth map of the whole pose from the sun, including visible gear and texture cutouts. A nearer surface can block direct sunlight on another part of the same character. `ENABLED = FALSE` skips this pass. `STRENGTH` controls the fraction of direct sun blocked. `SHADOW_SOFTNESS` blends from a hard comparison at 0 to a 3 × 3 filter at 1. `MAP_SIZE` sets the square map resolution from 32 to 256. `BIAS` is a depth offset in map texels. The map is reused as scratch space. A cached sprite already contains the result. Other characters and scenery do not participate.

**[Ground Shadow]** projects the pose onto the ground and shades the existing terrain at soldier level 0. `DARKNESS` ranges from 0 to 2 with 1 using JA2's stock shade. `OPACITY` ranges from 0 to 1. Either value at zero disables the ground shadow independently of self-shadowing.

Compare the same soldier, gear, facing, terrain and animation frame at normal game scale. Change one value at a time and keep the old screenshot for comparison.

## 10. Performance and preload

JA2 makes a small picture for each pose, direction and outfit, then reuses it as the merc moves around the map. This is why the first turn or equipment change can take longer than repeating it.

### What should I change?

Start with the supplied settings. To experiment, close JA2, back up `Data-1.13\ANIMS\Gltf\CharacterRenderSettings.ini` in your active profile and change one existing line. Restart and try the same save. Restore the backup with the game closed to undo your changes. Check for an override file if changes seem to do nothing.

| What you notice | What to try | Trade-off |
|---|---|---|
| Sector entry takes too long | In `[Performance]` try `WAIT_FOR_PLAYER_MOVEMENT = FALSE` | More poses may be prepared as you start playing |
| First steps look uneven | Restore `WAIT_FOR_PLAYER_MOVEMENT = TRUE` and keep `BACKGROUND_MOVEMENT = TRUE` | Loading can exceed the 500 ms target while the game prepares player movement, weapon actions and first idle poses |
| Graphical glitches on one PC | In `[Rendering Backend]` compare `BACKEND = CPU` with `BACKEND = AUTO` | CPU still renders the models and can take longer. AUTO tries Direct3D 11 and can fall back to software. Restore AUTO after the test |
| Memory pressure with many outfits | Try `SPRITE_CACHE_MB = 128` instead of 256 | Fewer finished pictures fit, so JA2 may repeat work |
| Artwork looks blurry | Check the original image, UVs and texture limit in [section 6](#6-bodies-and-materials) | Raising the global limit affects every ordinary large texture. Test one outfit first |

### For pack authors

These values describe the development INI. A distributed mod can supply different settings.

- **Loading.** `PRELOAD_BUDGET_MS = 500` is a soft target. Zero defers sprite generation, though graphics setup may still run. `PRELOAD_WORKERS = 4` applies during blocking preload. Only mapped actions with usable assets can be prepared.
- **During play.** `ASYNC_RENDERING = TRUE` lets workers prepare missing views. `RENDER_WORKERS = 4`, `RESERVED_WORKERS = 1` and `PREDICT_FRAMES = 3` leave room for visible requests while anticipating upcoming poses. `RENDER_ALL_DIRECTIONS = TRUE` also prepares other facings. Switching it off saves work but can make first turns slower.
- **Equipment.** Inventory events refresh the outfit. `EQUIPMENT_AUDIT_MS = 500` periodically checks for missed changes. Keep this safety check on when testing a mod. Zero disables the check. XML and model edits still need a restart.
- **Finished pictures.** `COMPRESS_SPRITES = TRUE` skips transparent stretches where that saves space. The 256 MiB sprite budget covers finished pictures only. Zero disables reuse and preload.
- **Textures.** AUTO uses a 16 MiB decoded image cache (`CPU_TEXTURE_CACHE_MB`) even during software fallback. Explicit CPU mode uses `SOFTWARE_TEXTURE_CACHE_MB = 128`. The separate `GPU_TEXTURE_CACHE_MB = 128` includes mipmaps. Older, unused images are removed first and can be loaded again. These budgets do not cap total game memory.

### What to send with a bug report

Open `GltfPreload.log` beside the executable for loading results. With `RUNTIME_LOG = TRUE`, `GltfRuntime.log` records gameplay intervals. Include the relevant lines and the test time. A view is one picture of a pose from one direction. Hundreds of views can belong to a handful of mercs. A short loading time alone says little about how smoothly the first turn plays.

For a reproducible comparison, restart the process, load the same save, note the newest log line, then move and turn the same group. If preload jobs remain and there is cache space, try a larger budget. If the cache fills, increasing time alone cannot help. Test more cache or fewer speculative turns. If cold rendering is slow, inspect vertex counts, rig size, texture dimensions and the number of distinct appearances. Compare cold and warm runs separately.

## 11. Diagnosis

Work from the narrowest failing case. Keep one known-good action unchanged as a control.

| Symptom | First checks |
|---|---|
| Everything is vanilla | Confirm executable, active data layer, `REGMALE` body mapping, parseable XML and files. Restart the process |
| Idle works, walk fails | Verify `WALKING`, actual surface, family and inherited set. Run the rig check on the specific walk. Check the selected file has one clip or a unique matching `action` or `clip` |
| Walk appears with empty hands | Remove unintended generic global `WALKING` entries. Scope the action to the family and appropriate surface |
| One action fails after editing speed | Check decimal point, positive speed, explicit normalized or independent playback. Legacy rejects a speed attribute |
| Only one equipped item breaks the body | Remove it and retest. Check weighted versus rigid mode, exact bone names, bind pose, missing joints and unused exported objects |
| Item missing but body present | Verify actual slot, item ID, direct override, family, mesh path and filter. A higher-priority mapping may win |
| Wrong colors or pale accessories | Check exported material names, actual UV set, shared image, material suffix and palette precedence. A missing image can leave only the base factor |
| Body jumps on transition | Compare first and last poses, root placement and per-action offsets in opposite directions |
| Half a body or missing part | Inspect exported modifiers, skin data, variant `hideBody` and clipping against the render area |
| All mappings disappear after editing | Check XML syntax, closing tags and escaped ampersands. Unknown enum names or invalid values can silently drop a single row |
| Checker passes but the sprite still falls back | Inspect mesh primitives, key data, equipment and the real VFS selection. Use the debugger sequence below |

Quick syntax check from the checkout root in PowerShell. This only tests well-formed XML.

```powershell
foreach ($name in 'CharacterAnimations','CharacterModels','CharacterEquipmentAssignments') {
    $file = "gamedir\Data-1.13\TableData\$name.xml"
    $xml = [xml](Get-Content -Raw -Encoding UTF8 -ErrorAction Stop $file)
    "$name -> $($xml.DocumentElement.Name)"
}
```

## 12. Maintainer reference and release checklist

[renderworld.cpp](TileEngine/renderworld.cpp) attempts `DrawGltfSoldier` during tactical dynamic merc passes, including bounds measurement. When it declines, Logical Body Types may draw if enabled, followed by the normal sprite path. Enabling Logical Body Types is not required for GLB rendering. The renderer uses its enum registry for XML names.

For debugging, break in [GltfSoldier.cpp](TileEngine/GltfSoldier.cpp) and follow one soldier.

1. `DrawGltfSoldier` — inspect body type, `usAnimState`, numeric surface, frames per direction and facing. Confirm the tactical draw hook ran.
2. `Config::Equipped` and `FindClip` — inspect resolved slots, mesh paths, family variants and selected row. If absent, inspect `AnimationXml::Start`, `LoadMeshMappings` and `IndexEquipment` at startup.
3. `MakeSpriteKey`, `ModelCache::Load` and `ModelCache::PumpAssets` — check cgltf validation, selected animation and asset paths. `Config::Range` and `SampleTime` choose the sampled time.
4. `FacingRenderer::RequestDraw`, `FacingRenderer::Submit`, `PrepareFrame`, `MakePose` and `PrepareMesh` — check cache misses, parents, sampler return values, body and each accessory separately. Check failed attachments separately from body or clip failures.
5. `DrawFacing` and `FacingRenderer::Render` — inspect projected bounds, normals, textures, pixelation and contour. The final draw combines cropped layers with terrain, clipping, obscuration and the JA2 depth buffer.

[Sector entry](Strategic/strategicmap.cpp) and [save load](Ja2/SaveLoadGame.cpp) call `PreloadGltfMovement`. The [game loop](Ja2/gameloop.cpp) calls `ServiceGltfWarmup` after tactical frames. [GltfSoldier.h](TileEngine/GltfSoldier.h) exposes the integration points. For a renderer change, rebuild the JA2 target using the project's configured build tree. In this checkout the existing MSVC developer environment uses `cmake --build build\msvc-debug --target JA2 --parallel 8`.

**Scope boundaries.** The system draws tactical characters. Original animation instructions, sprite metadata and fallback assets remain necessary. Special sprite artwork such as water wakes or animated blood pools is not automatically extracted into the new render. Corpse rendering, portraits and shop previews are separate paths. Preserve the vanilla action where an effect is essential and no replacement exists.

### Before handing off a pack

- [ ] Test AUTO and CPU with the same save. Swap weapons, remove a helmet, check both hands and fire twice. Verify the palette and muzzle flash after turning. Disable live reload and unnecessary profiling for distribution.

- [ ] Include the compatible executable or branch revision, data profile name, CharacterModels.xml, CharacterAnimations.xml, any custom CharacterEquipmentAssignments.xml, CharacterRenderSettings.ini, referenced GLBs, external images and any external binary buffers. Preserve relative paths. Verify the actual archive or clean checkout, since local assets can be untracked or ignored.
- [ ] Supply the editable Blender rig, actions, linked textures, export preset and Blender version separately for artists. Record any custom bones, nonstandard offsets and intentionally shared actions.
- [ ] Parse the XML and run the rig check. Test a new game or sector entry and a save load. Check all eight facings, starts, stops, turns, idle transitions, gear swaps and two different profile palettes.
- [ ] Check an unmapped action, empty hands, a different body, injury, water, roof level and partial occlusion. Record which cases intentionally use original sprites.
- [ ] Compare cold and warm movement with several distinct characters. Include the last preload line and screenshots for any unresolved issue.
- [ ] Document new state/surface combinations in the team's coverage notes. Keep the last working data pack so a bad export can be rolled back together with its mappings.
