// Excitebike 64: Recompiled on RecompFrontend: its launcher (Load ROM, Start Game), settings menus, input and RT64
// render context. The natives the patches call are recomp_api.cpp, the settings config.cpp.

#include <cstdio>
#include "crash_report.h"
#include <cstring>
#include <cassert>
#include <vector>
#include <array>
#include <string>
#include <stdexcept>
#include <cinttypes>
#include <filesystem>
#include <chrono>
#include <atomic>

#ifndef __EMSCRIPTEN__
#include "nfd.h" // a browser has no native file dialogs; RecompFrontend asks the page instead
#endif

#include "ultramodern/ultra64.h"
#include "ultramodern/ultramodern.hpp"

// On Android SDL's activity loads libmain.so and calls SDL_main, which SDL_main.h makes of main below.
#ifndef __ANDROID__
#define SDL_MAIN_HANDLED
#endif
#ifdef _WIN32
#include "SDL.h"
#else
#include "SDL2/SDL.h"
#include "SDL2/SDL_syswm.h"
#undef None
#undef Status
#undef LockMask
#undef ControlMask
#undef Success
#undef Always
#endif

#include "recompui/recompui.h"
#include "recompui/program_config.h"
#include "recompui/renderer.h"
#include "recompui/config.h"
#include "util/file.h"
#ifdef __EMSCRIPTEN__
#include "audio_output.h"
#endif
#include "recompinput/input_events.h"
#include "recompinput/recompinput.h"
#include "recompinput/profiles.h"

#include "eb.h"
#include "librecomp/game.hpp"
#include "librecomp/mods.hpp"
#include "librecomp/helpers.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <timeapi.h>
#include "SDL_syswm.h"
#endif

#include "icon_bytes.h"
#if defined(__linux__) && !defined(__ANDROID__)
#include "window_icon_bmp.h"
#endif

const std::string version_string = "0.1.35";

template<typename... Ts>
void exit_error(const char* str, Ts ...args) {
    ((void)fprintf(stderr, str, args), ...);
    assert(false);
    ultramodern::error_handling::quick_exit(__FILE__, __LINE__, __FUNCTION__);
}

ultramodern::gfx_callbacks_t::gfx_data_t create_gfx() {
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

    // Emscripten's SDL2 is built without haptics, and asking for them there fails the whole call, gamepads with it.
#ifdef __EMSCRIPTEN__
    const Uint32 sdl_subsystems = SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK;
#else
    const Uint32 sdl_subsystems = SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC;
#endif
    if (SDL_Init(sdl_subsystems) < 0) {
        exit_error("Failed to initialize SDL2: %s\n", SDL_GetError());
    }

    fprintf(stdout, "SDL Video Driver: %s\n", SDL_GetCurrentVideoDriver());
    return {};
}

// A port has a controller when its player is assigned, or until players are assigned when it is port 1 or a connected
// pad's (RECOMPINPUT_PADS_IN_ORDER: the second pad connected plays port 2, and so on), as a console has a controller
// in each port a pad is plugged into: the game offers riders for those ports alone, up to four. Each has a Rumble Pak
// in it, which src/game/rumble_pak.cpp starts after the game's probe of the port with osPfsInitPak, with osMotorInit
// (the runtime's, to that port's pad): with no pak the runtime's osMotorInit answers PFS_ERR_NOPACK and the game never
// rumbles. The game keeps its save on the cartridge's EEPROM, and on a Controller Pak, port 1's (supported_games), only
// the ghosts and the tracks a player copies there. The strength is the General tab's.
ultramodern::input::connected_device_info_t get_connected_device_info(int controller_num) {
    bool unassigned = recompinput::players::get_number_of_assigned_players() == 0;
    if ((unassigned && (controller_num == 0 || (size_t)controller_num < recompinput::get_detected_controller_count())) ||
        recompinput::players::get_player_is_assigned(controller_num)) {
        return ultramodern::input::connected_device_info_t{
            .connected_device = ultramodern::input::Device::Controller,
            .connected_pak = ultramodern::input::Pak::RumblePak,
        };
    }

    return ultramodern::input::connected_device_info_t{
        .connected_device = ultramodern::input::Device::None,
        .connected_pak = ultramodern::input::Pak::None,
    };
}

SDL_Window* window;
#ifdef __ANDROID__
static int log_input_event(void*, SDL_Event* event);
#endif
// --window <w>x<h>: the size the window opens at.
static int window_width = 1600;
static int window_height = 1200;

ultramodern::renderer::WindowHandle create_window(ultramodern::gfx_callbacks_t::gfx_data_t) {
    uint32_t flags = SDL_WINDOW_RESIZABLE;

#if defined(__APPLE__)
    flags |= SDL_WINDOW_METAL;
#elif defined(RT64_SDL_WINDOW_VULKAN)
    flags |= SDL_WINDOW_VULKAN;
#endif
#if defined(__ANDROID__)
    // Android: the window is the whole screen (the TV's), whatever size is asked for.
    flags |= SDL_WINDOW_FULLSCREEN;
#endif

    window = SDL_CreateWindow(std::string{ eb::program_name }.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        window_width, window_height, flags);
    if (window == nullptr) {
        exit_error("Failed to create window: %s\n", SDL_GetError());
    }

#if defined(__linux__) && !defined(__ANDROID__)
    // On Windows SDL gives the window the executable's icon (icons/app.rc). Elsewhere the window has none until it is
    // given one: icons/icon.bmp, built in (CMakeLists.txt; tools/icon.py makes it).
    if (SDL_Surface* icon = SDL_LoadBMP_RW(SDL_RWFromConstMem(window_icon_bmp, (int)window_icon_bmp_size), 1)) {
        SDL_SetWindowIcon(window, icon);
        SDL_FreeSurface(icon);
    }
#endif

#if defined(__ANDROID__)
    // The log (Android/data/<package>/files/Excitebike64.log) gets each controller as SDL opens it and each of its
    // button presses and releases, and the keys a pad's buttons may also send: to see why a button seemed not to hold.
    SDL_AddEventWatch(log_input_event, nullptr);
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        char guid[64] = {};
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guid, sizeof(guid));
        char* mapping = SDL_GameControllerMappingForDeviceIndex(i);
        printf("input: joystick %d '%s' guid %s gamecontroller %d mapping %s\n", i, SDL_JoystickNameForIndex(i), guid,
            SDL_IsGameController(i) ? 1 : 0, (mapping != nullptr) ? mapping : "(none)");
        SDL_free(mapping);
    }
#endif

    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    SDL_GetWindowWMInfo(window, &wmInfo);

#if defined(_WIN32)
    return ultramodern::renderer::WindowHandle{ wmInfo.info.win.window, GetCurrentThreadId() };
#elif defined(__linux__) || defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    // In a browser the window is the page's canvas, sized by the page.
    return ultramodern::renderer::WindowHandle{ window };
#elif defined(__APPLE__)
    SDL_MetalView view = SDL_Metal_CreateView(window);
    return ultramodern::renderer::WindowHandle{ wmInfo.info.cocoa.window, SDL_Metal_GetLayer(view) };
#else
    static_assert(false && "Unimplemented");
#endif
}

void update_gfx(void*) {
    recompinput::handle_events();
}

static SDL_AudioCVT audio_convert;
static SDL_AudioDeviceID audio_device = 0;

// Samples come in at the game's rate and go out at the device's, both stereo floats.
static uint32_t sample_rate = 48000;
static uint32_t output_sample_rate = 48000;
constexpr uint32_t input_channels = 2;
static uint32_t output_channels = 2;

// A few frames of each buffer are repeated at the start of the next, so the resampler has context across buffers,
// and the frames they turn into are dropped again.
constexpr uint32_t duplicated_input_frames = 4;
static uint32_t discarded_output_frames;
// The last buffer queued, in the device's frames (eb_ai_status).
static std::atomic<uint64_t> last_buffer_output_frames{0};

// How much sound eb_ai_status keeps queued past the last buffer, and from how much queue_samples' catch-up drops
// samples. The game mixes once a game frame (snd_service), so the queue has to outlast its longest frame. On the
// desktop that is two retraces, the slack get_frames_remaining allows, under a catch-up from 100 ms. A page's frames
// stall for longer where the browser's thread is busy (in Chrome at twice the canvas's size on a busy host, 1821 frame
// gaps over 50 ms in four minutes and the longest 218 ms), and with the desktop's slack its sound ran short through
// them, so a page keeps 200 ms, as it did when the game made too much, and catches up from 300 ms.
#ifdef __EMSCRIPTEN__
constexpr uint32_t queue_slack_ms = 200;
constexpr uint64_t catch_up_from_us = 300000;
#else
constexpr uint32_t queue_slack_ms = 33;
constexpr uint64_t catch_up_from_us = 100000;
#endif

constexpr uint32_t bytes_per_frame = input_channels * sizeof(float);

// The page plays through N64Recomp-browser's audio output (frontend/audio_output.h), not SDL's queue: Emscripten's
// SDL2 plays from the page's thread, where WebGPU's work runs, and its sound broke up whenever that thread was busy.
// Both take and count whole output frames.
#ifdef __EMSCRIPTEN__
static uint64_t get_queued_audio_bytes() {
    return uint64_t(n64recomp_browser::audio::queued_frames()) * output_channels * sizeof(float);
}

static void queue_audio(const float* samples, uint32_t byte_count) {
    n64recomp_browser::audio::queue(samples, byte_count / (output_channels * sizeof(float)));
}
#else
static uint64_t get_queued_audio_bytes() {
    return SDL_GetQueuedAudioSize(audio_device);
}

static void queue_audio(const float* samples, uint32_t byte_count) {
    SDL_QueueAudio(audio_device, samples, byte_count);
}
#endif

void queue_samples(int16_t* audio_data, size_t sample_count) {
    static std::vector<float> swap_buffer;
    static std::array<float, duplicated_input_frames * input_channels> duplicated_sample_buffer;

    size_t resampled_sample_count = sample_count + duplicated_input_frames * input_channels;
    size_t max_sample_count = std::max(resampled_sample_count, resampled_sample_count * audio_convert.len_mult);
    if (max_sample_count > swap_buffer.size()) {
        swap_buffer.resize(max_sample_count);
    }

    for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
        swap_buffer[i] = duplicated_sample_buffer[i];
    }

    // The game's samples are 16-bit, its channels in order; the Sound tab's main volume scales them.
    float cur_main_volume = recompui::config::sound::get_main_volume() / 100.0f;
    for (size_t i = 0; i < sample_count; i += input_channels) {
        swap_buffer[i + 0 + duplicated_input_frames * input_channels] = audio_data[i + 0] * (1.0f / 32768.0f) * cur_main_volume;
        swap_buffer[i + 1 + duplicated_input_frames * input_channels] = audio_data[i + 1] * (1.0f / 32768.0f) * cur_main_volume;
    }

    assert(sample_count > duplicated_input_frames * input_channels);
    for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
        duplicated_sample_buffer[i] = swap_buffer[i + sample_count];
    }

    audio_convert.buf = reinterpret_cast<Uint8*>(swap_buffer.data());
    audio_convert.len = (sample_count + duplicated_input_frames * input_channels) * sizeof(swap_buffer[0]);

    if (SDL_ConvertAudio(&audio_convert) < 0) {
        printf("Error using SDL audio converter: %s\n", SDL_GetError());
        throw std::runtime_error("Error using SDL audio converter");
    }

    uint64_t cur_queued_microseconds = get_queued_audio_bytes() / (output_channels * sizeof(float)) * 1000000 / output_sample_rate;
    uint32_t num_bytes_to_queue = audio_convert.len_cvt - output_channels * discarded_output_frames * sizeof(swap_buffer[0]);
    float* samples_to_queue = swap_buffer.data() + output_channels * discarded_output_frames / 2;

    // With more than catch_up_from_us queued (the window was dragged, a slow boot), drop samples to catch up, whole
    // frames only: SDL's queue is a byte stream, so a part of one would put every sample queued after it out of step,
    // read as noise.
    uint32_t skip_factor = cur_queued_microseconds / catch_up_from_us;
    if (skip_factor != 0) {
        uint32_t skip_ratio = 1 << skip_factor;
        uint32_t output_frame_bytes = output_channels * sizeof(swap_buffer[0]);
        num_bytes_to_queue = num_bytes_to_queue / skip_ratio / output_frame_bytes * output_frame_bytes;
        for (size_t i = 0; i < num_bytes_to_queue / (output_channels * sizeof(swap_buffer[0])); i++) {
            samples_to_queue[2 * i + 0] = samples_to_queue[2 * skip_ratio * i + 0];
            samples_to_queue[2 * i + 1] = samples_to_queue[2 * skip_ratio * i + 1];
        }
    }

    queue_audio(samples_to_queue, num_bytes_to_queue);
    last_buffer_output_frames = uint64_t(sample_count / input_channels) * output_sample_rate / sample_rate;
}

// The audio interface's FIFO full (osAiGetStatus's AI_STATUS_FIFO_FULL, bit 31) as the game's sound reads it. Both of
// its sound loops, the races' and menus' (n64snd_update) and the NES games' (nes_audio_update), mix and queue another
// buffer whenever the bit is clear, and leave their pace to it: on a console the FIFO holds two buffers, the one
// playing and the next, so they make what plays. The runtime's FIFO is never full, so they made several times what
// plays, the queue stayed at 300 ms and queue_samples' catch-up above thinned every buffer to a quarter. us.toml hooks
// the status each reads: full while more than the last buffer queued is still queued, with queue_slack_ms more, so on
// the desktop a buffer goes on with 33-74 ms queued in a race and nothing is dropped.
extern "C" void eb_ai_status(uint8_t* rdram, recomp_context* ctx) {
    const uint64_t queued = get_queued_audio_bytes() / (output_channels * sizeof(float));
    const uint64_t slack = uint64_t(queue_slack_ms) * output_sample_rate / 1000;
    if (last_buffer_output_frames != 0 && queued >= last_buffer_output_frames + slack) {
        ctx->r2 = (gpr)(int32_t)(uint32_t(ctx->r2) | 0x80000000u);
    }
}

// What osAiGetLength reads: the frames queued, less two retraces' worth, so that the game makes enough to cover a late
// one.
size_t get_frames_remaining() {
    constexpr float buffer_offset_frames = 2.0f;
    uint64_t buffered_byte_count = get_queued_audio_bytes();
    buffered_byte_count = buffered_byte_count * 2 * sample_rate / output_sample_rate / output_channels;
    uint32_t frames_per_vi = (sample_rate / 60);
    if (buffered_byte_count > (buffer_offset_frames * bytes_per_frame * frames_per_vi)) {
        buffered_byte_count -= (buffer_offset_frames * bytes_per_frame * frames_per_vi);
    }
    else {
        buffered_byte_count = 0;
    }
    return static_cast<uint32_t>(buffered_byte_count / bytes_per_frame);
}

void update_audio_converter() {
    if (SDL_BuildAudioCVT(&audio_convert, AUDIO_F32, input_channels, sample_rate, AUDIO_F32, output_channels, output_sample_rate) < 0) {
        printf("Error creating SDL audio converter: %s\n", SDL_GetError());
        throw std::runtime_error("Error creating SDL audio converter");
    }
    discarded_output_frames = duplicated_input_frames * output_sample_rate / sample_rate;
}

void set_frequency(uint32_t freq) {
    sample_rate = freq;
    update_audio_converter();
}

void reset_audio(uint32_t output_freq) {
#ifdef __EMSCRIPTEN__
    output_freq = n64recomp_browser::audio::open(output_channels);
#else
    SDL_AudioSpec spec_desired{
        .freq = (int)output_freq,
        .format = AUDIO_F32,
        .channels = (Uint8)output_channels,
        .silence = 0,
#ifdef __ANDROID__
        .samples = 0x400, // Android's audio paths (AAudio/OpenSL ES on a TV box) underrun on SDL's smaller buffers
#else
        .samples = 0x100, // small, for the latency of SDL's own buffering
#endif
        .padding = 0,
        .size = 0,
        .callback = nullptr,
        .userdata = nullptr
    };

    audio_device = SDL_OpenAudioDevice(nullptr, false, &spec_desired, nullptr, 0);
    if (audio_device == 0) {
        // Said in a message box too: the release is a windowed program, with no console for stderr, so without one it
        // would close without a word on a system with no audio device.
        std::string message = std::string("No audio device could be found. Please make sure an audio device is "
            "available.\nError opening audio device: ") + SDL_GetError();
        ultramodern::error_handling::message_box(message.c_str());
        exit_error("SDL error opening audio device: %s\n", SDL_GetError());
    }
    SDL_PauseAudioDevice(audio_device, 0);
#endif

    output_sample_rate = output_freq;
    update_audio_converter();
}

#ifdef __ANDROID__
static int log_input_event(void*, SDL_Event* event) {
    switch (event->type) {
    case SDL_CONTROLLERDEVICEADDED: {
        char guid[64] = {};
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(event->cdevice.which), guid, sizeof(guid));
        char* mapping = SDL_GameControllerMappingForDeviceIndex(event->cdevice.which);
        printf("input: controller %d '%s' guid %s mapping %s\n", event->cdevice.which,
            SDL_GameControllerNameForIndex(event->cdevice.which), guid, (mapping != nullptr) ? mapping : "(none)");
        SDL_free(mapping);
        break;
    }
    case SDL_CONTROLLERDEVICEREMOVED:
        printf("input: controller instance %d removed\n", event->cdevice.which);
        break;
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
        printf("input: %u ms pad %d %s %s\n", event->cbutton.timestamp, event->cbutton.which,
            SDL_GameControllerGetStringForButton((SDL_GameControllerButton)event->cbutton.button),
            (event->type == SDL_CONTROLLERBUTTONDOWN) ? "down" : "up");
        break;
    case SDL_CONTROLLERAXISMOTION:
        // Only the triggers, and only as they cross halfway.
        if (event->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || event->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            static bool pressed[2] = {};
            const int t = (event->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) ? 0 : 1;
            const bool now = event->caxis.value > 16384;
            if (now != pressed[t]) {
                pressed[t] = now;
                printf("input: %u ms pad %d %s %s\n", event->caxis.timestamp, event->caxis.which,
                    t == 0 ? "lefttrigger" : "righttrigger", now ? "down" : "up");
            }
        }
        break;
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        if (event->key.repeat == 0) {
            printf("input: %u ms key %s %s\n", event->key.timestamp, SDL_GetScancodeName(event->key.keysym.scancode),
                (event->type == SDL_KEYDOWN) ? "down" : "up");
        }
        break;
    default:
        break;
    }
    return 1;
}

// Android (src/android/android_lifecycle.cpp, from EB64Activity's onPause/onResume): the device is paused and emptied
// while the app is in the background, or the AudioTrack starves and repeats its last buffer, a hiss on coming back.
extern "C" void eb_audio_set_active(bool active) {
    if (audio_device == 0) {
        return;
    }
    if (active) {
        SDL_ClearQueuedAudio(audio_device);
        SDL_PauseAudioDevice(audio_device, 0);
    }
    else {
        SDL_PauseAudioDevice(audio_device, 1);
        SDL_ClearQueuedAudio(audio_device);
    }
}
#endif

// The RSP tasks the runtime runs itself: none, since the game mixes its sound on the CPU. Graphics tasks go to RT64.
RspUcodeFunc* get_rsp_microcode(const OSTask* task) {
    fprintf(stderr, "Unknown task: %" PRIu32 "\n", task->t.type);
    return nullptr;
}

// The game's entry: src/game/boot.cpp unpacks the game image as its boot loader does, then runs the game's own.
extern "C" void eb_entrypoint(uint8_t* rdram, recomp_context* ctx);
gpr get_entrypoint_address();

std::vector<recomp::GameEntry> supported_games = {
    {
        // XXH3 of Excitebike 64 (USA) (Rev 1), the 16 MB cartridge (SHA-1 c2fac422af135409c1b38569b309f9d452c81c35):
        // the one the decomp matches byte for byte.
        .rom_hash = 0x8ffe7d3eec5235f6ULL,
        .internal_name = "EXCITEBIKE64",
        .display_name = "Excitebike 64",
        .game_id = u8"excitebike64.n64.us.1.1",
        .mod_game_id = "eb64",
        // The cartridge's 16 Kbit EEPROM: the records, the season, the options and the user track.
        .save_type = recomp::SaveType::Eep16k,
        .thumbnail_bytes = std::span<const char>(icon_bytes),
        .is_enabled = true,
        // A Controller Pak in port 1, for the Time Trial ghosts and the tracks a player copies there:
        // saves/controllerpak_1.mpk (the runtime's librecomp/src/pak.cpp). Its Rumble Pak stays beside it
        // (src/game/rumble_pak.cpp).
        .controller_pak_ports = 0b0001,
        .entrypoint_address = get_entrypoint_address(),
        .entrypoint = eb_entrypoint,
    },
};

// The game's threads (lib/excitebike64's docs/overview.md, Threads): its main thread, idle thread, scheduler and
// scheduler client, and libultra's managers.
static std::string game_thread_name(const OSThread* t) {
    std::string name = "[Game] ";

    switch (t->id) {
        case 0:
            name += t->priority == 150 ? "PIMGR" : t->priority == 254 ? "VIMGR" : "0";
            break;

        case 1:
            name += t->priority == 0 || t->priority == 8 ? "IDLE" : "SCHED";
            break;

        case 3:
            name += "MAIN";
            break;

        case 5:
            name += "SCHED_CLIENT";
            break;

        default:
            name += std::to_string(t->id);
            break;
    }

    return name;
}

// --input <file> (development): scripted port 1 input for unattended runs. Each line is "<seconds> <buttons hex> [x y]",
// seconds counted from the game's first input read, and the last line whose time has passed is held. Lines starting
// with # are comments.
struct ScriptedInput {
    double at;
    uint32_t buttons;
    float x, y;
};
static std::vector<ScriptedInput> input_script;

static void load_input_script(const char* path) {
    FILE* f = fopen(path, "r");
    if (f == nullptr) {
        fprintf(stderr, "--input: can't open %s\n", path);
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f) != nullptr) {
        ScriptedInput in{};
        if (line[0] != '#' && sscanf(line, "%lf %x %f %f", &in.at, &in.buttons, &in.x, &in.y) >= 2) {
            input_script.push_back(in);
        }
    }
    fclose(f);
}

static bool get_n64_input(int player_index, uint16_t* buttons_out, float* x_out, float* y_out) {
    bool ret = recompinput::profiles::get_n64_input(player_index, buttons_out, x_out, y_out);
    if (!input_script.empty() && player_index == 0) {
        static const auto start = std::chrono::steady_clock::now();
        double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        for (const ScriptedInput& in : input_script) {
            if (in.at <= now) {
                *buttons_out = (uint16_t)in.buttons;
                *x_out = in.x;
                *y_out = in.y;
                ret = true;
            }
        }
    }
    return ret;
}

// --boot (development): start the game on the launcher's first frame, as its Start Game option does, so a run
// needs nobody at the window. Needs the ROM already stored.
static bool autoboot = false;

void on_launcher_update(recompui::LauncherMenu*) {
    static bool done = false;
    if (!autoboot || done) {
        return;
    }
    done = true;
    std::u8string game_id = supported_games[0].game_id;
    if (!recomp::is_rom_valid(game_id)) {
        fprintf(stderr, "--boot: no valid stored ROM, staying in the launcher\n");
        return;
    }
    recomp::start_game(game_id, "");
    recompui::hide_all_contexts();
}

void on_launcher_init(recompui::LauncherMenu* menu) {
    const recomp::GameEntry& game = supported_games[0];
    auto game_options_menu = menu->init_game_options_menu(game.game_id, game.mod_game_id, game.display_name, game.thumbnail_bytes);
    game_options_menu->add_default_options();
}

void enable_texture_pack(recomp::mods::ModContext& context, const recomp::mods::ModHandle& mod) {
    recompui::renderer::enable_texture_pack(context, mod);
}

void disable_texture_pack(recomp::mods::ModContext&, const recomp::mods::ModHandle& mod) {
    recompui::renderer::disable_texture_pack(mod);
}

void reorder_texture_pack(recomp::mods::ModContext&) {
    recompui::renderer::trigger_texture_pack_update();
}

void install_crash_trace();
void start_stack_dumps(double seconds);

int main(int argc, char** argv) {
    install_crash_trace();
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--boot") == 0) {
            autoboot = true;
        }
        else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
            load_input_script(argv[++i]);
        }
        else if (strcmp(argv[i], "--stacks") == 0 && i + 1 < argc) {
            start_stack_dumps(atof(argv[++i]));
        }
        else if (strcmp(argv[i], "--window") == 0 && i + 1 < argc) {
            sscanf(argv[++i], "%dx%d", &window_width, &window_height);
        }
    }

    recomp::Version project_version{};
    if (!recomp::Version::from_string(version_string, project_version)) {
        ultramodern::error_handling::message_box(("Invalid version string: " + version_string).c_str());
        return EXIT_FAILURE;
    }

#if defined(__ANDROID__)
    // Android: the activity extracts assets/ and recompcontrollerdb.txt from the APK to APP_PROGRAM_PATH
    // (EB64Activity), which RecompFrontend's get_program_path() returns; work from there too.
    if (const char* program_path = getenv("APP_PROGRAM_PATH")) {
        std::error_code ec;
        std::filesystem::current_path(program_path, ec);
    }
#elif (defined(__linux__) || defined(_WIN32)) && !defined(__EMSCRIPTEN__)
    // RecompFrontend finds assets/ (and portable.txt) in the working directory, which a desktop launcher, a shortcut
    // or a shell elsewhere doesn't set to the release's folder: when assets/ isn't there, work from the program's own
    // folder. Without assets/ the launcher throws on its first frame and the program closes. A dev build run from the
    // repo's root keeps the root, which is where assets/ is.
    {
        std::error_code ec;
        if (!std::filesystem::is_directory("assets", ec)) {
#ifdef _WIN32
            wchar_t exe_path[MAX_PATH];
            DWORD exe_len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
            std::filesystem::path exe_dir = std::filesystem::path(std::wstring(exe_path, exe_len)).parent_path();
            // is_directory left its "not found" in ec.
            ec = exe_len == 0 || exe_len == MAX_PATH ? std::make_error_code(std::errc::filename_too_long) : std::error_code{};
#else
            std::filesystem::path exe_dir = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
            if (!ec && std::filesystem::is_directory(exe_dir / "assets", ec)) {
                std::filesystem::current_path(exe_dir, ec);
            }
        }
    }
#endif

#ifdef _WIN32
    timeBeginPeriod(1);
    SetConsoleOutputCP(CP_UTF8);
    // wasapi; directsound has had sample queueing issues. One already set wins, so a test can record the game's sound
    // with SDL's disk driver (SDL_AUDIODRIVER=disk, SDL_DISKAUDIOFILE) instead of playing it.
    SDL_setenv("SDL_AUDIODRIVER", "wasapi", false);
#endif

#ifndef __EMSCRIPTEN__
    NFD_Init();
#endif

    recompui::programconfig::set_program_name(std::string{ eb::program_name });
    recompui::programconfig::set_program_id(std::u8string{ eb::program_id });

    // From here a crash in a Windows build writes a report and a minidump into the config folder and names them in a
    // box (crash_report.cpp).
    crash_report::install(recompui::file::get_app_folder_path(),
        std::string{ eb::program_name } + " v" + version_string);

    SDL_InitSubSystem(SDL_INIT_AUDIO);
    reset_audio(48000);

    std::u8string controller_db_path = (recompui::file::get_program_path() / "recompcontrollerdb.txt").u8string();
    if (SDL_GameControllerAddMappingsFromFile(reinterpret_cast<const char*>(controller_db_path.c_str())) < 0) {
        fprintf(stderr, "Failed to load controller mappings: %s\n", SDL_GetError());
    }

    recompui::register_primary_font("ChiaroNormal.otf", "Chiaro");
    recompui::register_extra_font("ChiaroBold.otf");

    recomp::register_config_path(recompui::file::get_app_folder_path());

    for (const auto& game : supported_games) {
        recomp::register_game(game);
    }

    recompui::register_ui_exports();

    eb::register_overlays();
    eb::register_patches();

    // Up to four players, each assigned a pad (or the keyboard) on the controls page's Assign players, which is then
    // their own port (get_connected_device_info). Until players are assigned each pad plays a port of its own in the
    // order the pads were connected and the keyboard plays port 1, with RECOMPINPUT_SINGLE_PLAYER_UNTIL_ASSIGNED and
    // RECOMPINPUT_PADS_IN_ORDER (CMakeLists.txt).
    recompinput::players::set_single_player_mode(false);
    recompinput::players::set_player_count_range(1, 4);

    eb::init_config();

    recompui::register_launcher_init_callback(on_launcher_init);
    recompui::register_launcher_update_callback(on_launcher_update);

    recomp::rsp::callbacks_t rsp_callbacks{
        .get_rsp_microcode = get_rsp_microcode,
    };

    // Presented at the VI (Skip Buffering), not as soon as a task fills a framebuffer (Present Early), which shows a
    // frame drawn in several tasks before its last.
    //
    // Render to RAM, RT64's copy of each list's frame and Z buffer into RDRAM, a list late: after each race frame the
    // game reads the Z buffer back (main.c's SCHED_CLIENT_GFX_DONE), round each light on the track to judge how much of
    // it shows (sun.c's sun_check_occlusion), which sets the size of its glow and the strength of its hexagonal lens
    // flare, and to find the lowest row the sky shows down to (sky_scan_zbuffer, which patches/sky.c keeps at the
    // whole view for a wide window's sides). Without the copy it read whatever the load had left there: a stadium's
    // lights glowed through the hills in front of them, and only some flared. A frame one list old is what it needs,
    // so the copy lands late and no list waits for the GPU (N64Recomp-browser's docs/findings.md), and it is the Z
    // buffer alone: the game never reads its frames, and in a browser each framebuffer copied is a readback of its
    // own, which at a large canvas cost Chrome's page a quarter of its presents. The game also uses the framebuffer
    // it isn't drawing as scratch memory as a race loads (tubegfx.c's tube_build_dlists copies a track's models
    // there), which no copy writes over now.
    ultramodern::renderer::callbacks_t renderer_callbacks{
        .create_render_context = [](uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode) {
            recompui::renderer::set_render_to_ram(true);
            recompui::renderer::set_render_to_ram_late(true);
            recompui::renderer::set_render_to_ram_late_depth_only(true);
            return recompui::renderer::create_render_context(rdram, window_handle, ultramodern::renderer::PresentationMode::SkipBuffering, developer_mode);
        },
    };

    ultramodern::gfx_callbacks_t gfx_callbacks{
        .create_gfx = create_gfx,
        .create_window = create_window,
        .update_gfx = update_gfx,
    };

    ultramodern::audio_callbacks_t audio_callbacks{
        .queue_samples = queue_samples,
        .get_frames_remaining = get_frames_remaining,
        .set_frequency = set_frequency,
    };

    ultramodern::input::callbacks_t input_callbacks{
        .poll_input = recompinput::poll_inputs,
        .get_input = get_n64_input,
        .set_rumble = recompinput::set_rumble,
        .get_connected_device_info = get_connected_device_info,
    };

    ultramodern::events::callbacks_t thread_callbacks{
        .vi_callback = recompinput::update_rumble,
        .gfx_init_callback = nullptr,
    };

    ultramodern::error_handling::callbacks_t error_handling_callbacks{
        .message_box = recompui::message_box,
    };

    // Texture packs: an .rtz holding an rt64.json.
    recomp::mods::ModContentType texture_pack_content_type{
        .content_filename = "rt64.json",
        .allow_runtime_toggle = true,
        .on_enabled = enable_texture_pack,
        .on_disabled = disable_texture_pack,
        .on_reordered = reorder_texture_pack,
    };
    auto texture_pack_content_type_id = recomp::mods::register_mod_content_type(texture_pack_content_type);
    recomp::mods::register_mod_container_type("rtz", std::vector{ texture_pack_content_type_id }, false);

    // Value-initialized: the runtime calls create_window only while cfg.window_handle is empty.
    recomp::Configuration cfg{};
    cfg.project_version = project_version;
    cfg.rsp_callbacks = rsp_callbacks;
    cfg.renderer_callbacks = renderer_callbacks;
    cfg.audio_callbacks = audio_callbacks;
    cfg.input_callbacks = input_callbacks;
    cfg.gfx_callbacks = gfx_callbacks;
    cfg.events_callbacks = thread_callbacks;
    cfg.error_handling_callbacks = error_handling_callbacks;
    cfg.threads_callbacks = { .get_game_thread_name = game_thread_name };
    recomp::start(cfg);

#ifndef __EMSCRIPTEN__
    NFD_Quit();
#endif

#ifdef _WIN32
    timeEndPeriod(1);
#endif

    return EXIT_SUCCESS;
}
