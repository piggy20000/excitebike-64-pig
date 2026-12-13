# Android (Android TV / Nvidia Shield)

The game as an arm64-v8a APK for Android 9 and up with Vulkan, aimed at Android TV boxes such as the Nvidia Shield:
it shows on the TV's home screen (a leanback launcher entry and banner), plays with a game controller and needs no
touchscreen. It is the desktop build's game, menus and options, cross-compiled with the NDK and started by SDL's
Android activity.

## What is where

- `android/`: the Gradle project. `nl.piggy.excitebike64.EB64Activity` sets the folders the native side reads
  (`APP_PROGRAM_PATH`, where it extracts `assets/` and `recompcontrollerdb.txt` from the APK, and `APP_FOLDER_PATH`,
  `Android/data/nl.piggy.excitebike64/files`, the saves, settings and the imported ROM), answers the launcher's ROM
  picker with the Storage Access Framework (`RomImporter` copies the ROM into `roms/` and puts it in .z64 byte
  order), keeps the Back key from closing the app (`SDL_ANDROID_TRAP_BACK_BUTTON`; Home leaves it), and pauses the
  sound while the app is in the background. `org/libsdl/app` is SDL 2.32.10's Java side: `SDLControllerManager`
  takes only real controllers as joysticks, not a TV remote or the Shield's virtual input devices, which would
  otherwise take player 1's port; a remote's D-pad still drives the menus as arrow keys. `SDLActivity` drops a controller's
  key release Android cancelled (`FLAG_CANCELED`): a Stadia controller's triggers make Android cancel the button held
  then, which stays held, and its real release comes later.
- Kept between runs in the app's data folder: `vulkan_pipeline_cache.bin` (the driver's pipeline cache) and
  `rt64_shaders.bin` (the shaders the game asked for), so a shader the game drew before is built behind the menus from
  the driver's cache instead of compiled mid-race (`runtime-patches/` README).
- `src/android/`: the JNI side of the activity (surface, sound, file picker, the log in
  `Android/data/nl.piggy.excitebike64/files/Excitebike64.log`) and a stub nativefiledialog.
- `CMakeLists.txt`'s `ANDROID` branches: the game as `libmain.so`, RecompiledPatches/ as the desktop build wrote it,
  and RT64 binding textures per draw (`RT64_PER_DRAW_TEXTURES`), not through one array of the whole texture cache.
- A crash writes `Excitebike64_crash.txt` beside the log: the signal, the thread, the registers and the frames as
  `libmain.so+<offset>`, for `llvm-symbolizer` on the unstripped `libmain.so` of the same build.
- `runtime-patches/*-android.patch`: the changes to rt64, plume, N64ModernRuntime and RecompFrontend (its README).
- Credit: the Android layer follows Harvest Moon 64: Recompiled's Android port (igawa6/HarvestMoon64Recomp, GPL-3.0).

## Building

`tools/build_android.sh`, where the ROM is (its header says what it needs). The ROM is read at build time only, as for
the desktop build; the app asks for it again on the device, in the launcher's ROM picker.
