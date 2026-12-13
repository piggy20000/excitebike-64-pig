# runtime-patches

This game's own changes to the submodules, applied on top of N64Recomp-browser's patches, in order of name, by
`apply.cmake` here when `CMakeLists.txt` configures and when `tools/build_n64recomp.sh` runs. A new change is a new file
per submodule, `<submodule>-<n>-<what>.patch`, numbered after that submodule's highest, with a line here.

- `rt64-0001-frame-dump-shown-shape.patch`: `RT64_FRAME_DUMP` writes each frame at the shape it is shown, its target's
  columns averaged by its pixel's shape on the TV (rt64-web's `VI::pixelAspect()`), so a dump of the race in a 4:3
  window is 4:3 as the window is, not 2.13:1.
- `rt64-0002-original-present-slots.patch`: at Refresh Rate Original each present waits for a slot a game frame after the
  last one's (`PresentQueue::waitForOriginalSlot()`), not only for its frame to be drawn, so a frame drawn a few ms
  sooner or later than the one before stays on the screen as long. On Windows each slot sits in the middle of a
  refresh as DWM times them, and a frame drawn late moves the slots after it rather than being followed by a short one
  (#112, at 120 Hz: 33-103 frames of a race's first 25 s held 42 ms beside 25, 5-12 now).
- `rt64-0003-android.patch`, `plume-0001-android.patch`, `N64ModernRuntime-0001-android.patch`,
  `RecompFrontend-0001-android.patch`: the Android build (docs/android.md), carried over from Harvest Moon 64:
  Recompiled's Android port (its `submodule-patches/`, GPL-3.0) without its second-screen display. A window covering the
  whole display and the app's own data folder (`APP_FOLDER_PATH`), DXC and file_to_c run on the build host when
  cross-compiling, a texture cache of 1024 descriptors on Android, plume's Vulkan swap chain following the Android
  surface as it comes and goes (`plume_set_android_surface_ready`), the program's assets from `APP_PROGRAM_PATH`, the
  launcher's ROM picker answered by the activity's Storage Access Framework picker, and the runtime's event loop at 4 ms.
  `plume` is rt64's own submodule, `lib/rt64/src/contrib/plume` (`apply.cmake`'s `eb_patch_dir`).
- `RecompFrontend-0002-android-defaults.patch`: on Android the Graphics tab's defaults are Framerate Original and
  Resolution Original 2x. The drivers give plume no present timing, and RT64's frames interpolated to the display's
  rate flickered and juddered on an Nvidia Shield; at the screen's resolution (1080p) the Shield stalled whole
  minutes into play, races with several riders most of all, with memory to spare: by all signs its GPU overloaded.
- `rt64-0004-android-trim-workloads.patch`: `RT64_TRIM_WORKLOADS`, on for Android as well as the page: a reused
  workload trims its framebuffer pairs, projections and game calls (the page's `trimFramebufferPairs()`) and its draw
  data's vectors back to about their last use. Their capacity otherwise only ratchets up with play: on an Nvidia Shield
  the process grew from 0.6 to 1.1 GB in a race until the system ended it, and a desktop race's growth halved with it.
- `plume-0002-android-pipeline-cache.patch`: a Vulkan pipeline cache kept on disk at `PLUME_PIPELINE_CACHE`'s path,
  where that is set (the Android app sets it), saved every 8 new pipelines and at release: a pipeline built in an
  earlier run comes from the driver's cache instead of a compile.
- `rt64-0005-android-shader-list.patch`: the shaders a game asked for in earlier runs, kept at `RT64_SHADER_LIST`'s
  path where that is set (the Android app sets it), submitted again when the shader cache is set up so they are built
  behind the menus; each new one is added to the file. Together with the pipeline cache, what made the framerate
  hitch on an Nvidia Shield the first time something was drawn is done before the game draws it, from the second run.
