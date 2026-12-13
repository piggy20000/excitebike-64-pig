package nl.piggy.excitebike64;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * Excitebike 64: Recompiled for Android, aimed at Android TV (Nvidia Shield).
 *
 * SDL runs the game in libmain.so. This activity sets up the folders the native side
 * reads (APP_PROGRAM_PATH, APP_FOLDER_PATH), shows the Storage Access Framework picker
 * when the launcher asks for the ROM, and keeps SDL from quitting on the Back button,
 * which a Shield controller sends for its own back key.
 */
public class EB64Activity extends SDLActivity {
    private static final String TAG = "EB64Activity";
    private static final int REQUEST_OPEN_FILE = 0x5A64;
    private static final int REQUEST_OPEN_MOD_FILES = 0x5A66;
    private static final String PREFS_NAME = "nl.piggy.excitebike64.prefs";
    // Package-private: DeviceLog's crash handler needs the live activity.
    static EB64Activity currentActivity;

    public static native void nativeSetAndroidSurfaceReady(boolean ready);
    // Pause/clear the SDL audio device around backgrounding. See onPause.
    public static native void nativeSetAppAudioActive(boolean active);
    // Package-private: RomImporter invokes these from its worker thread.
    static native void nativeOnFileDialogResult(boolean success, String path);
    static native void nativeOnFileDialogMultipleResult(boolean success, String[] paths);
    // Package-private: DeviceLog owns the log/crash file paths.
    static native void nativeSetLogPaths(String logPath, String crashPath);

    // Package-private: shared by the collaborators below.
    SharedPreferences preferences;
    boolean activityResumed;
    final Handler mainHandler = new Handler(Looper.getMainLooper());

    private RomImporter romImporter;
    private final DeviceLog deviceLog = new DeviceLog(this);
    private final RomStorage romStorage = new RomStorage(this);
    private final DisplayPolicy displayPolicy = new DisplayPolicy(this);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        Log.i(TAG, "onCreate begin");
        currentActivity = this;
        displayPolicy.lockLandscape();
        preferences = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        DeviceLog.installJavaCrashHandler();

        romStorage.resolveDataDirs();
        File programDir = romStorage.getProgramDir();
        File appDataDir = romStorage.getAppDataDir();
        deviceLog.setupPersistentLogs(appDataDir);
        romImporter = new RomImporter(this, appDataDir);
        romStorage.createProgramAndModDirs();
        File nativeModLibDir = romStorage.getNativeModLibDir();
        romStorage.extractProgramAssets();

        DeviceLog.append("Calling SDLActivity.onCreate");
        try {
            super.onCreate(savedInstanceState);
        } catch (Throwable throwable) {
            DeviceLog.writeCrash("Crash during SDLActivity.onCreate", throwable);
            throw throwable;
        }
        DeviceLog.append("SDLActivity.onCreate returned");
        deviceLog.configureNativeLogging();

        displayPolicy.lockLandscape();
        displayPolicy.applyImmersiveFullscreen();
        displayPolicy.requestHighRefreshRate();
        limitSurfaceTo1080p();

        nativeSetenv("APP_PROGRAM_PATH", programDir.getAbsolutePath());
        nativeSetenv("APP_FOLDER_PATH", appDataDir.getAbsolutePath());
        nativeSetenv("APP_NATIVE_LIBS_PATH", nativeModLibDir.getAbsolutePath());
        // Kept between runs so shaders aren't compiled again each time (a hitch on the Shield's CPU each time a new
        // one is drawn): the driver's pipeline cache (plume) and the list of shaders the game asked for (RT64).
        nativeSetenv("PLUME_PIPELINE_CACHE", new File(appDataDir, "vulkan_pipeline_cache.bin").getAbsolutePath());
        nativeSetenv("RT64_SHADER_LIST", new File(appDataDir, "rt64_shaders.bin").getAbsolutePath());
        // The Back key (a Shield controller's back button, the remote's back) reaches the
        // game as a key instead of closing the app. Leave with Home.
        nativeSetenv("SDL_ANDROID_TRAP_BACK_BUTTON", "1");
        // Keep the game running while a controller reconnects or the remote is used.
        nativeSetenv("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        DeviceLog.append("APP_PROGRAM_PATH=" + programDir.getAbsolutePath());
        DeviceLog.append("APP_FOLDER_PATH=" + appDataDir.getAbsolutePath());

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    // A 4K TV (a Shield on a 4K set) would give SDL's surface 3840x2160, and RT64's Auto resolution renders every
    // framebuffer at that size: more than the Shield's GPU and its 3 GB shared with the system hold for long. The
    // surface stays at most 1080 lines high and the display's scaler upscales it, at no cost to the game.
    private void limitSurfaceTo1080p() {
        try {
            android.util.DisplayMetrics metrics = new android.util.DisplayMetrics();
            getWindowManager().getDefaultDisplay().getRealMetrics(metrics);
            int width = Math.max(metrics.widthPixels, metrics.heightPixels);
            int height = Math.min(metrics.widthPixels, metrics.heightPixels);
            if (height > 1080 && mSurface != null) {
                int fixedWidth = Math.round(width * 1080.0f / height);
                mSurface.getHolder().setFixedSize(fixedWidth, 1080);
                DeviceLog.append("Surface limited to " + fixedWidth + "x1080 (display " + width + "x" + height + ")");
            }
        } catch (Exception e) {
            DeviceLog.append("Could not limit the surface size", e);
        }
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "main" };
    }

    @Override
    protected String getMainFunction() {
        return "SDL_main";
    }

    @Override
    protected void onResume() {
        super.onResume();
        displayPolicy.lockLandscape();
        displayPolicy.resetImmersiveRehideAttempts();
        displayPolicy.applyImmersiveFullscreen();
        displayPolicy.requestHighRefreshRate();
        activityResumed = true;
        nativeSetAppAudioActive(true);
    }

    @Override
    protected void onPause() {
        activityResumed = false;
        // Before super.onPause(), so the audio device is stopped while the game thread is
        // still alive: otherwise the AudioTrack starves and repeats its last buffer, heard
        // as a hiss when the app comes back.
        nativeSetAppAudioActive(false);
        super.onPause();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        if (hasFocus) {
            displayPolicy.resetImmersiveRehideAttempts();
            displayPolicy.applyImmersiveFullscreen();
            displayPolicy.requestHighRefreshRate();
        }
        super.onWindowFocusChanged(hasFocus);
    }

    @Override
    protected void onDestroy() {
        if (currentActivity == this) {
            currentActivity = null;
        }
        DeviceLog.append("onDestroy");
        if (romImporter != null) {
            // Before super.onDestroy() joins the SDL thread: an import worker can still be
            // copying, and its completion callback must not reach a torn-down native side.
            romImporter.shutdown();
        }
        super.onDestroy();
    }

    public static void openFileDialog() {
        EB64Activity activity = currentActivity;
        if (activity == null) {
            Log.w(TAG, "openFileDialog requested without an active activity");
            nativeOnFileDialogResult(false, "");
            return;
        }

        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");
                activity.startActivityForResult(intent, REQUEST_OPEN_FILE);
            } catch (Exception e) {
                // Some Android TV builds have no document picker: fall back to the
                // older GET_CONTENT, which file managers (X-plore, FX, ...) answer.
                try {
                    Intent intent = new Intent(Intent.ACTION_GET_CONTENT);
                    intent.addCategory(Intent.CATEGORY_OPENABLE);
                    intent.setType("*/*");
                    activity.startActivityForResult(Intent.createChooser(intent, "Kies de Excitebike 64 ROM"), REQUEST_OPEN_FILE);
                } catch (Exception e2) {
                    Log.e(TAG, "Failed to launch file picker", e2);
                    DeviceLog.append("Failed to launch file picker", e2);
                    nativeOnFileDialogResult(false, "");
                }
            }
        });
    }

    public static void openModFileDialog() {
        EB64Activity activity = currentActivity;
        if (activity == null) {
            nativeOnFileDialogMultipleResult(false, new String[0]);
            return;
        }

        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");
                intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                activity.startActivityForResult(intent, REQUEST_OPEN_MOD_FILES);
            } catch (Exception e) {
                Log.e(TAG, "Failed to launch mod file picker", e);
                DeviceLog.append("Failed to launch mod file picker", e);
                nativeOnFileDialogMultipleResult(false, new String[0]);
            }
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == REQUEST_OPEN_FILE) {
            if (resultCode == Activity.RESULT_OK && data != null && data.getData() != null) {
                // Copy and byte-order fix run on RomImporter's worker thread.
                romImporter.importRom(data.getData());
            } else {
                nativeOnFileDialogResult(false, "");
            }
            return;
        }

        if (requestCode == REQUEST_OPEN_MOD_FILES) {
            if (resultCode == Activity.RESULT_OK && data != null) {
                romImporter.importMods(data);
            } else {
                nativeOnFileDialogMultipleResult(false, new String[0]);
            }
            return;
        }

        super.onActivityResult(requestCode, resultCode, data);
    }

    // SDLActivity logs a controller's raw key events through this.
    public static void logInput(String message) {
        DeviceLog.append("input(java): " + message);
    }

    // Package-private: DeviceLog stamps it into the crash report.
    String getAndroidVersionName() {
        try {
            PackageInfo packageInfo = getPackageManager().getPackageInfo(getPackageName(), 0);
            if (packageInfo.versionName != null) {
                return packageInfo.versionName;
            }
        } catch (PackageManager.NameNotFoundException e) {
            Log.w(TAG, "Failed to read package version", e);
        }
        return "0.1.0";
    }
}
