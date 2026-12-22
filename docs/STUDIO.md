# Arcglass Studio

The Windows package starts Solstice. Keep Studio.hlsl, Orbit.lua, Inter.ttf and the three GLBs beside ArcglassStudio.exe. The executable contains the Arcglass icon. Direct3D compiles the shaders at launch. Check studio-error.log in the working directory on startup failure.

## Five views of one frame

Press F6 or click Frame lab. Press Left or Right, click a numbered view or choose Next. Drag to stop the camera and compare the same pixel across views. With Shadows enabled, look for the telescope shadow on the deck. F5 opens GPU timings.

1. Base color displays the tinted texture before illumination.
2. Surface normals map the shading direction into RGB after normal mapping.
3. Sun and shadow displays the key light cosine multiplied by shadow visibility.
4. Material response adds the GGX surface, ambient response and emission.
5. Final composite resumes compute particles and blends the embers with depth testing.

These are diagnostic views of one forward renderer. They reuse mesh draws and switch shader outputs. The first two skip the shadow map. All four diagnostic views suspend ember simulation. Profiling a view does not isolate a single instruction or estimate its cost.

## Scene hierarchy

The startup tour assigns parent links by mesh name. Blue folders own children, amber circles identify emissive surfaces, teal hexagons identify other parts and grey rows inherit hidden status. Expand Dock, Bearing, Rotator and Primary barrel. Move the barrel and watch the lens and rings follow it.

Drag a row onto another part to assign its parent. Drop on Scene root to detach. Local offsets are preserved so an object can jump when changing parents. An inspector button navigates to the parent. Undo and redo include parenting. The forest rejects cycles, invalid indices and paths deeper than 32 links. The original glTF transforms remain baked. Importing an arbitrary GLB does not reconstruct an editable joint tree.

The default sky uses procedural ridges, lake reflections and aurora in the background shader. It is not navigable terrain. Use ARCGLASS > Alpine sky to toggle it. Loading a panorama takes priority over the procedural sky.

## Controls

Drag the scene to take over the camera, scroll to zoom and click a part to select it. Pause stops the camera. Stop in Lua studio also stops scripted motion. Toggle Gizmo and drag an axis tip with W for translation, E for rotation or R for scale. Ctrl+Z and Ctrl+Y traverse up to 100 part edits. The history excludes camera, scripts and global settings.

* F2 opens the asset browser at the executable directory. Click a file or drop a single supported file from Explorer on the window. Opening another model replaces the scene. Save before switching.
* F3 opens Lua studio. Edit and run the buffer or save a .lua file. Dropping a script loads text. Press Run to execute it.
* F4 opens a fixed GGX graph. Toggle the tint, roughness and emission paths and adjust values. The wiring is predefined. Save material exports factors, routing, normal gain, UV repetition and emission gain. Texture pixels belong to scenes.
* F5 shows the last 300 samples with per pass statistics. Reset after changing settings. Export CSV replaces %TEMP%/ArcglassStudio-profile.csv.

Save scene creates a version 4 .agscene snapshot with geometry, maps, camera, environment, animation samples, palette data, blend, transforms and effects. Version 4 includes editable parent links and the alpine environment toggle. The reader accepts versions 1 through 3. A staged file replaces the destination after the stream closes. The ARCGLASS menu can recover the single shared %TEMP%/ArcglassStudio-recovery.agscene checkpoint. Dirty edits trigger a snapshot at a 30 second interval during editing. Camera motion alone, transient particle state and Lua code are excluded. Save scripts separately.

## Lua

Orbit.lua runs with the bundled tour. Use trusted files. Studio exposes math and three commands. The first mesh matching a name receives the command. Each frame starts with authored state and restores it after recording the draw commands.

    function update(t, dt)
        move("Rotator", 0, 0.1 * math.sin(t), 0)
        rotate("Azimuth hoop 01", 0, math.cos(t) * 15, 0)
        glow("Power bus", 3 + math.sin(2*t))
    end

Time is in seconds, rotation in degrees. The VM loads text chunks only. Its limits are 8191 source bytes, 4 MiB of Lua allocations, 50000 VM instructions per call and 2048 part writes per frame. The host opens no file, package, OS or debug library. This is an in-process scripting tool. Do not treat it as isolation for hostile scripts.

## Scene data

Solstice has 210 parts and 31712 triangles. Meridian retains the original 39 parts. Regenerate with python scripts/meridian.py --showcase or omit the flag for Meridian. Generate the two joint fixture with python scripts/flex.py and the studio environment with python scripts/softbox.py Softbox.hdr.

glTF 2.0 triangle primitives support GLB, embedded base64 buffers and sibling .bin files. Positions and normals use baked node transforms. Hierarchy groups show named parents. Limits include 128 MiB input, 128 MiB declared buffers, six million expanded vertices, 100000 parts, 8192 pixels per image dimension and 24 Mi float4 atlas entries before prefiltering. PNG and JPEG use embedded views or sibling files. UV0 uses bilinear repeat filtering. Morphs, cubic splines, compressed meshes and translucent materials are unsupported.

## Animation

Load Flex.glb and drag Blend between the two normalized clips. The importer samples linear or step TRS channels at about 30 Hz. Four joint influences per vertex feed a vertex shader for mesh and shadow positions. The CPU interpolates palette matrices and mirrors positions for ray picking. Normals still follow the first baked clip. Linear matrix blending can shrink joints. Playback keeps the CPU cache, so this implementation does not claim a CPU speedup. The first timeline controls both clips. Limits include 120 seconds, six million cached vertices and two million palette matrices per clip.

## Frame pipeline

The single direct queue runs a dependency graph of five callbacks. Simulation feeds embers, shadows feed sky and opaque shading, and embers composite after geometry. Passes record explicit barriers. Resource aliasing and asynchronous queues are outside this implementation. Parallel STL processes independent part bounds and HDR rows. The runtime decides the worker count.

The key light uses two 2048 square regions in a 4096 by 2048 shadow atlas with 3 by 3 comparison filtering. A camera relative near volume falls back to the wider scene projection. The split can be visible and large edits may exceed coverage. The rim light has no shadow.

Open Softbox.hdr to exercise three GGX roughness levels and a diffuse convolution with 96 samples per output texel. The shader interpolates levels. This is a reduced resolution approximation. Ember simulation uses a D3D12 compute dispatch in groups of 64 with up to 4096 persistent particles, gravity, lifetime and floor collision. Mesh collisions are unsupported. The Dust option affects the backdrop separately.

## GPU measurements

Run ArcglassStudio.exe --capture-tour from a writable directory to produce solstice.csv. Leave the 1440 by 900 window untouched. After 60 warmup frames it records 300 frames with animated camera, Lua, dust, 640 embers, shadows and the analytical sky. No HDR file is loaded. On the local GTX 1660 SUPER, i3 13100F Windows machine, clocks and other desktop workloads were uncontrolled.

| Interval in milliseconds | Median | p95 |
| --- | ---: | ---: |
| Scene GPU | 2.156 | 2.864 |
| Particle compute | 0.025 | 0.037 |
| Shadow atlas | 0.532 | 0.545 |
| Sky and lake | 1.211 | 1.556 |
| Geometry | 0.433 | 0.745 |
| Ember draw | 0.002 | 0.004 |
| CPU pose preparation | 0.095 | 0.179 |
| Present and fence wait | 15.983 | 16.886 |
| Frame interval | 16.662 | 17.999 |

Six D3D12 timestamps delimit five intervals. The first interval includes setup and the depth clear. UI, presentation, recording copies and CPU waits are outside the GPU total. The CPU pose timer excludes Lua and UI. Frame interval comes from ImGui DeltaTime. Synchronized presentation and a per frame fence serialize work. Percentiles use rank 285 of 300. Per-pass medians are independent. Raw samples are in [solstice.csv](measurements/solstice.csv). Earlier studio-gpu files describe an older Meridian build.

## Reproduction

Run in the package directory.

    .\ArcglassStudio.exe --verify-tree
    .\ArcglassStudio.exe --verify-ui
    .\ArcglassStudio.exe --verify-lua
    .\ArcglassStudio.exe --verify-studio Meridian.glb
    .\ArcglassStudio.exe --verify-studio Solstice.glb
    .\ArcglassStudio.exe --verify-studio Flex.glb
    .\ArcglassStudio.exe --inspect

The tree check covers inherited translation, rotation, scaling and visibility, detach, history, file round trips and rejection of a cyclic replacement. UI verification injects ImGui events for X translation, rotation, scaling, selection, Copper, undo and redo at default dimensions. It bypasses OS dialogs. Lua verification checks 5000 calls and interruption of an endless loop. Scene checks cover material and snapshot round trips, malformed inputs and movement when animated. Flex also checks that changing blend changes mirrored positions. The checks do not compare GPU pixels with a numerical reference.

To record 360 RGBA frames at a fixed 24 Hz, use a fresh filename and allow 1.87 GB for the intermediate file. The recorder steps through Frame lab after three seconds and returns to the full scene. Its timing values describe recording conditions.

    .\ArcglassStudio.exe --record tour.rgba
    ffmpeg -f rawvideo -pix_fmt rgba -s 1440x900 -r 24 -i tour.rgba -c:v libx264 -pix_fmt yuv420p tour.mp4

For the second clip, use the same encoder settings with the following commands. The camera and controls are sequenced by the recorder. It changes the dock material, displays Lua and the profiler, then loads Flex and blends two clips.

    .\ArcglassStudio.exe --record-tools tools.rgba
    ffmpeg -f rawvideo -pix_fmt rgba -s 1440x900 -r 24 -i tools.rgba -c:v libx264 -pix_fmt yuv420p tools.mp4

Third party dependencies include Lua 5.4.8 (core and math), stb_image 21866938, Dear ImGui v1.90.9, cgltf v1.15 and Inter. The distribution includes license notices.
