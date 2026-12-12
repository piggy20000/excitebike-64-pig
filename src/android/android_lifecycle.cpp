// Android lifecycle hooks EB64Activity calls through JNI: the Vulkan surface's coming and going (plume) and the audio
// device around backgrounding (src/main/main.cpp's eb_audio_set_active).
#include <android/log.h>
#include <jni.h>

namespace {
constexpr const char* kLogTag = "EB64Activity";
}

// Provided by plume (built with __ANDROID__ && PLUME_SDL_VULKAN_ENABLED): gates swapchain creation/resize on the
// Android surface actually existing, and bumps a generation counter that triggers surface recreation on resume.
// ready=0 blocks the caller until the render thread is out of every Vulkan call that touches the surface (bounded to
// half a second), which is what lets surfaceDestroyed() honor its contract without risking an ANR.
extern "C" void plume_set_android_surface_ready(int ready);

extern "C" __attribute__((visibility("default"))) void Java_nl_piggy_excitebike64_EB64Activity_nativeSetAndroidSurfaceReady(
    JNIEnv*, jclass, jboolean ready) {
    __android_log_print(ANDROID_LOG_VERBOSE, kLogTag, "surface ready=%d", ready ? 1 : 0);
    plume_set_android_surface_ready(ready ? 1 : 0);
}

extern "C" void eb_audio_set_active(bool active);

extern "C" __attribute__((visibility("default"))) void Java_nl_piggy_excitebike64_EB64Activity_nativeSetAppAudioActive(
    JNIEnv*, jclass, jboolean active) {
    eb_audio_set_active(active != JNI_FALSE);
}
