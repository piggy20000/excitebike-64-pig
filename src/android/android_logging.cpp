#include "android_logging.h"

#if defined(__ANDROID__)

#include <android/log.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <jni.h>
#include <signal.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/prctl.h>
#include <ucontext.h>
#include <unwind.h>
#include <cstdint>
#include <initializer_list>
#include <chrono>
#include <cstdlib>
#include <thread>

namespace {
constexpr const char* kLogTag = "EB64Native";

char log_path[512] = "/sdcard/Excitebike64.log";
char crash_path[512] = "/sdcard/Excitebike64_crash.txt";
bool crash_handlers_installed = false;

void copy_path(char* destination, size_t destination_size, const char* source) {
    if (source == nullptr || source[0] == '\0' || destination_size == 0) {
        return;
    }

    std::strncpy(destination, source, destination_size - 1);
    destination[destination_size - 1] = '\0';
}

void write_all(int fd, const char* text) {
    if (text == nullptr) {
        return;
    }

    const char* cursor = text;
    size_t remaining = std::strlen(text);
    while (remaining > 0) {
        ssize_t written = write(fd, cursor, remaining);
        if (written <= 0) {
            break;
        }
        cursor += written;
        remaining -= static_cast<size_t>(written);
    }
}

// The frames of a crash, from the signal's own context: the faulting pc and lr first (an unwinder may not get past
// recompiled code without frame info), then what _Unwind_Backtrace finds from the handler. Each as <module>+<offset>,
// for llvm-symbolizer on the unstripped libmain.so of the same build.
struct UnwindState {
    char* out;
    size_t size;
    size_t used;
    int depth;
};

void append_frame(char* out, size_t size, size_t& used, const char* label, uintptr_t pc) {
    Dl_info info{};
    if (pc != 0 && dladdr(reinterpret_cast<void*>(pc), &info) && info.dli_fname != nullptr) {
        const char* base = std::strrchr(info.dli_fname, '/');
        used += std::snprintf(out + used, used < size ? size - used : 0, "  %s %s+0x%lx (%s)\n", label,
            base != nullptr ? base + 1 : info.dli_fname, (unsigned long)(pc - reinterpret_cast<uintptr_t>(info.dli_fbase)),
            info.dli_sname != nullptr ? info.dli_sname : "?");
    }
    else {
        used += std::snprintf(out + used, used < size ? size - used : 0, "  %s 0x%lx\n", label, (unsigned long)pc);
    }
}

_Unwind_Reason_Code unwind_frame(struct _Unwind_Context* context, void* arg) {
    UnwindState* state = static_cast<UnwindState*>(arg);
    uintptr_t pc = _Unwind_GetIP(context);
    if (pc == 0 || state->depth >= 48 || state->used >= state->size - 128) {
        return _URC_END_OF_STACK;
    }
    char label[16];
    std::snprintf(label, sizeof(label), "#%02d", state->depth++);
    append_frame(state->out, state->size, state->used, label, pc);
    return _URC_NO_REASON;
}

char crash_text[16384];

void signal_handler(int signal_number, siginfo_t* info, void* ucontext_raw) {
    size_t used = 0;
    char thread_name[32] = {};
    prctl(PR_GET_NAME, thread_name, 0, 0, 0);
    used += std::snprintf(crash_text + used, sizeof(crash_text) - used,
        "Native crash signal %d (%s) code %d at address %p, thread %d '%s'\n", signal_number, strsignal(signal_number),
        info != nullptr ? info->si_code : 0, info != nullptr ? info->si_addr : nullptr, (int)gettid(), thread_name);
#if defined(__aarch64__)
    if (ucontext_raw != nullptr) {
        const ucontext_t* uc = static_cast<const ucontext_t*>(ucontext_raw);
        append_frame(crash_text, sizeof(crash_text), used, "pc ", (uintptr_t)uc->uc_mcontext.pc);
        append_frame(crash_text, sizeof(crash_text), used, "lr ", (uintptr_t)uc->uc_mcontext.regs[30]);
        used += std::snprintf(crash_text + used, sizeof(crash_text) - used, "  sp 0x%lx fp 0x%lx\n",
            (unsigned long)uc->uc_mcontext.sp, (unsigned long)uc->uc_mcontext.regs[29]);
        for (int r = 0; r < 31 && used < sizeof(crash_text) - 64; r++) {
            used += std::snprintf(crash_text + used, sizeof(crash_text) - used, "  x%-2d 0x%016lx%s", r,
                (unsigned long)uc->uc_mcontext.regs[r], (r % 3 == 2) ? "\n" : "");
        }
        used += std::snprintf(crash_text + used, sizeof(crash_text) - used, "\n");
    }
#endif
    used += std::snprintf(crash_text + used, sizeof(crash_text) - used, "backtrace:\n");
    UnwindState state{ crash_text, sizeof(crash_text), used, 0 };
    _Unwind_Backtrace(unwind_frame, &state);
    eb64::android::write_crash_file(crash_text);
    __android_log_write(ANDROID_LOG_FATAL, kLogTag, crash_text);
    signal(signal_number, SIG_DFL);
    raise(signal_number);
}

void terminate_handler() {
    const char* message = "Native terminate";
    try {
        std::exception_ptr exception = std::current_exception();
        if (exception) {
            std::rethrow_exception(exception);
        }
    } catch (const std::exception& exception) {
        eb64::android::append_log("Native terminate: %s", exception.what());
        eb64::android::write_crash_file(exception.what());
        _exit(EXIT_FAILURE);
    } catch (...) {
        message = "Native terminate: unknown exception";
    }

    eb64::android::append_log("%s", message);
    eb64::android::write_crash_file(message);
    _exit(EXIT_FAILURE);
}
}

namespace eb64::android {
void append_log(const char* format, ...) {
    FILE* file = std::fopen(log_path, "a");
    if (file == nullptr) {
        return;
    }

    va_list args;
    va_start(args, format);
    std::vfprintf(file, format, args);
    va_end(args);
    std::fputc('\n', file);
    std::fflush(file);
    fsync(fileno(file));
    std::fclose(file);
}

void install_crash_handlers() {
    if (crash_handlers_installed) {
        return;
    }
    crash_handlers_installed = true;

    std::set_terminate(terminate_handler);
    // On a stack of its own, so a stack overflow's crash is reported too.
    static char alt_stack[1 << 16];
    stack_t ss{};
    ss.ss_sp = alt_stack;
    ss.ss_size = sizeof(alt_stack);
    sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_sigaction = signal_handler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int sig : { SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGSEGV }) {
        sigaction(sig, &sa, nullptr);
    }
}

void redirect_stdio_to_log() {
    if (log_path[0] == '\0') {
        return;
    }

    std::fflush(nullptr);
    FILE* stdout_file = std::freopen(log_path, "a", stdout);
    FILE* stderr_file = std::freopen(log_path, "a", stderr);
    if (stdout_file != nullptr) {
        setvbuf(stdout, nullptr, _IOLBF, 0);
    }
    if (stderr_file != nullptr) {
        setvbuf(stderr, nullptr, _IOLBF, 0);
    }
}

void write_crash_file(const char* message) {
    int fd = open(crash_path, O_CREAT | O_WRONLY | O_TRUNC, 0666);
    if (fd < 0) {
        __android_log_print(ANDROID_LOG_WARN, kLogTag, "Unable to write crash file: %s", crash_path);
        return;
    }

    write_all(fd, "Excitebike 64: Recompiled Android crash\n");
    write_all(fd, message);
    write_all(fd, "\n");
    close(fd);
}
}

namespace {
// Reads "<key> <number> kB" from a /proc file, in MB, or -1.
long proc_value_mb(const char* path, const char* key) {
    FILE* file = std::fopen(path, "r");
    if (file == nullptr) {
        return -1;
    }
    char line[256];
    long result = -1;
    const size_t key_length = std::strlen(key);
    while (std::fgets(line, sizeof(line), file) != nullptr) {
        if (std::strncmp(line, key, key_length) == 0) {
            result = std::strtol(line + key_length, nullptr, 10) / 1024;
            break;
        }
    }
    std::fclose(file);
    return result;
}

// Every 30 s the log gets the process's memory and the system's: a freeze that takes the whole device down (the
// Shield needed its power pulled) leaves the trend before it in the log, flushed to storage each time.
void start_health_log() {
    static bool started = false;
    if (started) {
        return;
    }
    started = true;
    std::thread([] {
        for (int minutes_x2 = 1;; minutes_x2++) {
            std::this_thread::sleep_for(std::chrono::seconds(30));
            eb64::android::append_log("health %d s: rss %ld MB (file-backed %ld MB), system available %ld MB of %ld MB",
                minutes_x2 * 30, proc_value_mb("/proc/self/status", "VmRSS:"),
                proc_value_mb("/proc/self/status", "RssFile:"),
                proc_value_mb("/proc/meminfo", "MemAvailable:"), proc_value_mb("/proc/meminfo", "MemTotal:"));
        }
    }).detach();
}
}

extern "C" __attribute__((visibility("default"))) void Java_nl_piggy_excitebike64_EB64Activity_nativeSetLogPaths(
    JNIEnv* env,
    jclass,
    jstring java_log_path,
    jstring java_crash_path) {
    const char* log_path_chars = java_log_path != nullptr ? env->GetStringUTFChars(java_log_path, nullptr) : nullptr;
    const char* crash_path_chars = java_crash_path != nullptr ? env->GetStringUTFChars(java_crash_path, nullptr) : nullptr;

    copy_path(log_path, sizeof(log_path), log_path_chars);
    copy_path(crash_path, sizeof(crash_path), crash_path_chars);

    if (log_path_chars != nullptr) {
        env->ReleaseStringUTFChars(java_log_path, log_path_chars);
    }
    if (crash_path_chars != nullptr) {
        env->ReleaseStringUTFChars(java_crash_path, crash_path_chars);
    }

    eb64::android::redirect_stdio_to_log();
    eb64::android::install_crash_handlers();
    eb64::android::append_log("Native log path ready");
    start_health_log();
}

#endif
