#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <whisper.h>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <array>
#include <cstdio>
#include <unistd.h>

#ifdef USE_PULSEAUDIO
#include <pulse/simple.h>
#include <pulse/error.h>
#endif

#ifdef USE_ALSA
#include <alsa/asoundlib.h>
#endif

#ifdef USE_NOTIFICATIONS
#include <libnotify/notify.h>
#endif

constexpr int SAMPLE_RATE = 16000;
constexpr int FRAMES_PER_BUFFER = 1024;

class AudioCaptureBase {
public:
    virtual ~AudioCaptureBase() = default;
    virtual bool init(const std::string &device) = 0;
    virtual void start() = 0;
    virtual void read() = 0;
    virtual std::vector<float> stop() = 0;
};

#ifdef USE_PULSEAUDIO
class AudioCapturePulse : public AudioCaptureBase {
    pa_simple *stream = nullptr;
    std::vector<float> buffer;
    std::mutex mtx;
    std::atomic<bool> recording{false};

public:
    bool init(const std::string &device) override {
        (void)device;
        pa_sample_spec ss = {};
        ss.format = PA_SAMPLE_FLOAT32LE;
        ss.rate = SAMPLE_RATE;
        ss.channels = 1;

        int error;
        stream = pa_simple_new(nullptr, "voice-type", PA_STREAM_RECORD, nullptr,
                                "record", &ss, nullptr, nullptr, &error);
        if (!stream) {
            std::cerr << "PulseAudio: " << pa_strerror(error) << std::endl;
            return false;
        }
        std::cout << "Using PulseAudio" << std::endl;
        return true;
    }

    void start() override {
        std::lock_guard<std::mutex> lock(mtx);
        buffer.clear();
        recording = true;
    }

    void read() override {
        if (!recording || !stream) return;

        float temp[FRAMES_PER_BUFFER];
        int error;
        if (pa_simple_read(stream, temp, sizeof(temp), &error) < 0) {
            std::cerr << "pa_simple_read failed: " << pa_strerror(error) << std::endl;
            return;
        }

        std::lock_guard<std::mutex> lock(mtx);
        buffer.insert(buffer.end(), temp, temp + FRAMES_PER_BUFFER);
    }

    std::vector<float> stop() override {
        std::lock_guard<std::mutex> lock(mtx);
        recording = false;
        return std::move(buffer);
    }

    ~AudioCapturePulse() override {
        if (stream) pa_simple_free(stream);
    }
};
#endif

#ifdef USE_ALSA
class AudioCaptureAlsa : public AudioCaptureBase {
    snd_pcm_t *pcm = nullptr;
    std::vector<float> buffer;
    std::mutex mtx;
    std::atomic<bool> recording{false};

public:
    bool init(const std::string &device) override {
        int err = snd_pcm_open(&pcm, device.c_str(), SND_PCM_STREAM_CAPTURE, 0);
        if (err < 0) {
            std::cerr << "ALSA: " << snd_strerror(err) << std::endl;
            return false;
        }

        snd_pcm_hw_params_t *hw_params;
        snd_pcm_hw_params_alloca(&hw_params);
        snd_pcm_hw_params_any(pcm, hw_params);

        unsigned int rate = SAMPLE_RATE;
        snd_pcm_uframes_t frames = FRAMES_PER_BUFFER;

        if ((err = snd_pcm_hw_params_set_access(pcm, hw_params, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0 ||
            (err = snd_pcm_hw_params_set_format(pcm, hw_params, SND_PCM_FORMAT_FLOAT_LE)) < 0 ||
            (err = snd_pcm_hw_params_set_channels(pcm, hw_params, 1)) < 0 ||
            (err = snd_pcm_hw_params_set_rate_near(pcm, hw_params, &rate, nullptr)) < 0 ||
            (err = snd_pcm_hw_params_set_buffer_size_near(pcm, hw_params, &frames)) < 0 ||
            (err = snd_pcm_hw_params(pcm, hw_params)) < 0) {
            std::cerr << "ALSA init failed: " << snd_strerror(err) << std::endl;
            snd_pcm_close(pcm);
            pcm = nullptr;
            return false;
        }

        std::cout << "Using ALSA (device: " << device << ")" << std::endl;
        return true;
    }

    void start() override {
        std::lock_guard<std::mutex> lock(mtx);
        buffer.clear();
        recording = true;
        if (pcm) snd_pcm_prepare(pcm);
    }

    void read() override {
        if (!recording || !pcm) return;

        float temp[FRAMES_PER_BUFFER];
        snd_pcm_sframes_t frames = snd_pcm_readi(pcm, temp, FRAMES_PER_BUFFER);

        if (frames < 0) {
            if (frames == -EPIPE) snd_pcm_prepare(pcm);
            return;
        }

        std::lock_guard<std::mutex> lock(mtx);
        buffer.insert(buffer.end(), temp, temp + frames);
    }

    std::vector<float> stop() override {
        std::lock_guard<std::mutex> lock(mtx);
        recording = false;
        if (pcm) snd_pcm_drop(pcm);
        return std::move(buffer);
    }

    ~AudioCaptureAlsa() override {
        if (pcm) snd_pcm_close(pcm);
    }
};
#endif

std::unique_ptr<AudioCaptureBase> createAudioCapture(const std::string &device) {
#if defined(USE_PULSEAUDIO) && defined(USE_ALSA)
    auto pulse = std::make_unique<AudioCapturePulse>();
    if (pulse->init(device)) return pulse;

    auto alsa = std::make_unique<AudioCaptureAlsa>();
    if (alsa->init(device)) return alsa;

    std::cerr << "Failed to initialize any audio backend" << std::endl;
    return nullptr;
#elif defined(USE_PULSEAUDIO)
    auto pulse = std::make_unique<AudioCapturePulse>();
    if (pulse->init(device)) return pulse;
    return nullptr;
#elif defined(USE_ALSA)
    auto alsa = std::make_unique<AudioCaptureAlsa>();
    if (alsa->init(device)) return alsa;
    return nullptr;
#else
    std::cerr << "No audio backend compiled in" << std::endl;
    return nullptr;
#endif
}

class KeystrokeSender {
    enum class Backend { WTYPE, YDOTOOL, XTEST };
    Backend backend = Backend::XTEST;
    Display *display = nullptr;

    static bool commandExists(const std::string &cmd) {
        std::string check = "which " + cmd + " > /dev/null 2>&1";
        return system(check.c_str()) == 0;
    }

    static std::string escapeShell(const std::string &s) {
        std::string result;
        for (char c : s) {
            if (c == '\'') {
                result += "'\\''";
            } else {
                result += c;
            }
        }
        return result;
    }

public:
    bool init() {
        if (commandExists("wtype")) {
            backend = Backend::WTYPE;
            std::cout << "Using wtype for keyboard input" << std::endl;
            return true;
        }
        if (commandExists("ydotool")) {
            backend = Backend::YDOTOOL;
            std::cout << "Using ydotool for keyboard input" << std::endl;
            return true;
        }

        display = XOpenDisplay(nullptr);
        if (display) {
            backend = Backend::XTEST;
            std::cout << "Using XTest for keyboard input" << std::endl;
            return true;
        }

        std::cerr << "No keyboard backend available. Install wtype or ydotool." << std::endl;
        return false;
    }

    void sendText(const std::string &text) {
        if (text.empty()) return;

        switch (backend) {
            case Backend::WTYPE:
                sendViaWtype(text);
                break;
            case Backend::YDOTOOL:
                sendViaYdotool(text);
                break;
            case Backend::XTEST:
                sendViaXtest(text);
                break;
        }
    }

    ~KeystrokeSender() {
        if (display) XCloseDisplay(display);
    }

private:
    void sendViaWtype(const std::string &text) {
        std::string cmd = "wtype '" + escapeShell(text) + "'";
        system(cmd.c_str());
    }

    void sendViaYdotool(const std::string &text) {
        std::string cmd = "ydotool type '" + escapeShell(text) + "'";
        system(cmd.c_str());
    }

    void sendViaXtest(const std::string &text) {
        for (char c : text) {
            if (c == ' ') {
                sendKey(XK_space);
            } else if (c == '\n') {
                sendKey(XK_Return);
            } else if (c >= 'a' && c <= 'z') {
                sendKey(XK_a + (c - 'a'));
            } else if (c >= 'A' && c <= 'Z') {
                sendKey(XK_A + (c - 'A'), true);
            } else if (c >= '0' && c <= '9') {
                sendKey(XK_0 + (c - '0'));
            } else if (c == '.') {
                sendKey(XK_period);
            } else if (c == ',') {
                sendKey(XK_comma);
            } else if (c == '?') {
                sendKey(XK_question);
            } else if (c == '!') {
                sendKey(XK_exclam);
            } else if (c == '\'') {
                sendKey(XK_apostrophe);
            } else if (c == '"') {
                sendKey(XK_quotedbl, true);
            } else if (c == '-') {
                sendKey(XK_minus);
            } else if (c == '_') {
                sendKey(XK_underscore, true);
            } else if (c == ':') {
                sendKey(XK_colon, true);
            } else if (c == ';') {
                sendKey(XK_semicolon);
            } else if (c == '(') {
                sendKey(XK_parenleft, true);
            } else if (c == ')') {
                sendKey(XK_parenright, true);
            }
            XFlush(display);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    void sendKey(KeySym keysym, bool shift = false) {
        KeyCode keycode = XKeysymToKeycode(display, keysym);
        if (shift) XTestFakeKeyEvent(display, XKeysymToKeycode(display, XK_Shift_L), True, CurrentTime);
        XTestFakeKeyEvent(display, keycode, True, CurrentTime);
        XTestFakeKeyEvent(display, keycode, False, CurrentTime);
        if (shift) XTestFakeKeyEvent(display, XKeysymToKeycode(display, XK_Shift_L), False, CurrentTime);
    }
};

class WhisperSTT {
    whisper_context *ctx = nullptr;

public:
    bool init(const std::string &model) {
        whisper_context_params params = whisper_context_default_params();
#ifdef WHISPER_USE_HIP
        params.use_gpu = true;
        std::cout << "Using HIP/ROCm GPU acceleration" << std::endl;
#endif

        ctx = whisper_init_from_file_with_params(model.c_str(), params);
        if (!ctx) {
            std::cerr << "Failed to load whisper model: " << model << std::endl;
            return false;
        }
        return true;
    }

    std::string transcribe(const std::vector<float> &audio) {
        if (audio.empty()) return "";

        whisper_full_params wparams = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        wparams.language = "en";
        wparams.translate = false;
        wparams.no_context = true;
        wparams.single_segment = false;

        if (whisper_full(ctx, wparams, audio.data(), audio.size()) != 0) {
            std::cerr << "Whisper transcription failed" << std::endl;
            return "";
        }

        std::string result;
        int n_segments = whisper_full_n_segments(ctx);
        for (int i = 0; i < n_segments; i++) {
            const char *text = whisper_full_get_segment_text(ctx, i);
            if (text) result += text;
        }
        return result;
    }

    ~WhisperSTT() {
        if (ctx) whisper_free(ctx);
    }
};

class FeedbackManager {
    bool initialized = false;
    std::string soundStart;
    std::string soundStop;

    static bool commandExists(const std::string &cmd) {
        std::string check = "which " + cmd + " > /dev/null 2>&1";
        return system(check.c_str()) == 0;
    }

    static std::string getExeDir() {
        char path[1024];
        ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
        if (len == -1) return "";
        path[len] = '\0';
        std::string exePath(path);
        size_t pos = exePath.rfind('/');
        if (pos == std::string::npos) return "";
        return exePath.substr(0, pos);
    }

    static std::string findSoundFile(const std::string &filename) {
        std::string exeDir = getExeDir();
        if (exeDir.empty()) return "";

        std::string path = exeDir + "/" + filename;
        if (std::ifstream(path).good()) return path;

        size_t pos = exeDir.rfind('/');
        if (pos != std::string::npos) {
            std::string parentDir = exeDir.substr(0, pos);
            path = parentDir + "/" + filename;
            if (std::ifstream(path).good()) return path;
        }

        return "";
    }

    void playSound(const std::string &path) {
        if (path.empty()) return;
        std::string cmd;
        if (commandExists("paplay")) {
            cmd = "paplay '" + path + "' &";
        } else if (commandExists("aplay")) {
            cmd = "aplay -q '" + path + "' &";
        } else {
            return;
        }
        system(cmd.c_str());
    }

public:
    bool init() {
#ifdef USE_NOTIFICATIONS
        if (!notify_init("simple-voice-typer")) {
            std::cerr << "Failed to initialize libnotify" << std::endl;
        } else {
            initialized = true;
            std::cout << "Desktop notifications enabled" << std::endl;
        }
#else
        std::cout << "Notifications disabled (compile with USE_NOTIFICATIONS)" << std::endl;
#endif

        std::string exeDir = getExeDir();
        soundStart = findSoundFile("start.wav");
        soundStop = findSoundFile("stop.wav");

        return true;
    }

    void showRecording() {
#ifdef USE_NOTIFICATIONS
        if (initialized) {
            NotifyNotification *n = notify_notification_new(
                "Simple Voice Typer",
                "Recording... Press Ctrl+Super to stop",
                "media-record"
            );
            notify_notification_set_timeout(n, 2000);
            notify_notification_show(n, nullptr);
            g_object_unref(n);
        }
#endif
        playSound(soundStart);
    }

    void showProcessing() {
#ifdef USE_NOTIFICATIONS
        if (initialized) {
            NotifyNotification *n = notify_notification_new(
                "Simple Voice Typer",
                "Transcribing...",
                "document-edit"
            );
            notify_notification_set_timeout(n, 1500);
            notify_notification_show(n, nullptr);
            g_object_unref(n);
        }
#endif
        playSound(soundStop);
    }

    void showResult(const std::string &text) {
#ifdef USE_NOTIFICATIONS
        if (initialized && !text.empty()) {
            NotifyNotification *n = notify_notification_new(
                "Simple Voice Typer",
                ("Typed: " + text).c_str(),
                "dialog-information"
            );
            notify_notification_set_timeout(n, 2000);
            notify_notification_show(n, nullptr);
            g_object_unref(n);
        }
#endif
    }

    ~FeedbackManager() {
#ifdef USE_NOTIFICATIONS
        if (initialized) notify_uninit();
#endif
    }
};

class HotkeyListener {
    Display *display = nullptr;
    Window root;
    std::atomic<bool> running{false};
    std::function<void()> onActivate;
    std::function<void()> onDeactivate;
    std::atomic<bool> active{false};
    std::vector<KeyCode> grabbedKeys;
    unsigned int modmask = 0;

    void grabKey(KeyCode keycode, unsigned int modifiers) {
        unsigned int numlock = Mod2Mask;
        unsigned int capslock = LockMask;
        unsigned int scrolllock = Mod5Mask;

        unsigned int mods[] = {
            modifiers,
            modifiers | numlock,
            modifiers | capslock,
            modifiers | scrolllock,
            modifiers | numlock | capslock,
            modifiers | numlock | scrolllock,
            modifiers | capslock | scrolllock,
            modifiers | numlock | capslock | scrolllock
        };

        for (auto m : mods) {
            XGrabKey(display, keycode, m, root, True, GrabModeAsync, GrabModeAsync);
        }
        grabbedKeys.push_back(keycode);
    }

    void ungrabKey(KeyCode keycode) {
        unsigned int numlock = Mod2Mask;
        unsigned int capslock = LockMask;
        unsigned int scrolllock = Mod5Mask;

        unsigned int mods[] = {
            modmask,
            modmask | numlock,
            modmask | capslock,
            modmask | scrolllock,
            modmask | numlock | capslock,
            modmask | numlock | scrolllock,
            modmask | capslock | scrolllock,
            modmask | numlock | capslock | scrolllock
        };

        for (auto m : mods) {
            XUngrabKey(display, keycode, m, root);
        }
    }

public:
    bool init(KeySym keysym, unsigned int modifiers,
              std::function<void()> activate, std::function<void()> deactivate) {
        display = XOpenDisplay(nullptr);
        if (!display) {
            std::cerr << "Cannot open X display" << std::endl;
            return false;
        }

        root = DefaultRootWindow(display);
        onActivate = std::move(activate);
        onDeactivate = std::move(deactivate);
        modmask = modifiers;

        KeyCode superL = XKeysymToKeycode(display, XK_Super_L);
        KeyCode superR = XKeysymToKeycode(display, XK_Super_R);

        grabKey(superL, modifiers);
        grabKey(superR, modifiers);

        XSync(display, False);

        std::cout << "Hotkey registered: Ctrl+Super (both left and right)" << std::endl;
        std::cout << "Super_L keycode: " << (int)superL << std::endl;
        std::cout << "Super_R keycode: " << (int)superR << std::endl;

        return true;
    }

    void run() {
        running = true;
        XEvent event;

        while (running) {
            XNextEvent(display, &event);
            if (event.type == KeyPress) {
                std::cout << "KeyPress event received!" << std::endl;
                if (!active) {
                    active = true;
                    if (onActivate) onActivate();
                } else {
                    active = false;
                    if (onDeactivate) onDeactivate();
                }
            }
        }
    }

    void stop() {
        running = false;
        if (display) {
            for (auto keycode : grabbedKeys) {
                ungrabKey(keycode);
            }
            XCloseDisplay(display);
        }
    }
};

std::string getModelPath() {
    const char *home = getenv("HOME");
    if (!home) return "";

    std::vector<std::string> paths = {
        std::string(home) + "/.local/share/voice-type/ggml-small.en.bin",
        std::string(home) + "/.local/share/voice-type/ggml-base.en.bin",
        "/usr/share/voice-type/ggml-small.en.bin",
        "/usr/share/voice-type/ggml-base.en.bin",
    };

    for (const auto &p : paths) {
        if (std::ifstream(p).good()) return p;
    }
    return "";
}

void downloadModel() {
    const char *home = getenv("HOME");
    std::string dir = std::string(home) + "/.local/share/voice-type";

    std::string cmd = "mkdir -p " + dir;
    system(cmd.c_str());

    std::cout << "Downloading Whisper base.en model..." << std::endl;
    cmd = "curl -L -o " + dir + "/ggml-base.en.bin "
          "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin";
    system(cmd.c_str());
}

void printUsage(const char *prog) {
    std::cerr << "Usage: " << prog << " [options]\n"
              << "Options:\n"
              << "  -m <model>       Path to whisper model\n"
              << "  -D <device>      Audio device (number -> plughw:N, or full name like hw:0)\n"
              << "  --download-model Download base.en model\n"
              << "  -h, --help       Show this help\n";
}

int main(int argc, char *argv[]) {
    std::string modelPath;
    std::string audioDevice = "default";

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "-m" && i + 1 < argc) {
            modelPath = argv[++i];
        } else if (arg == "-D" && i + 1 < argc) {
            audioDevice = argv[++i];
            bool isNumber = !audioDevice.empty();
            for (char c : audioDevice) {
                if (!std::isdigit(c)) { isNumber = false; break; }
            }
            if (isNumber) audioDevice = "plughw:" + audioDevice;
        } else if (arg == "--download-model") {
            downloadModel();
            return 0;
        } else if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        }
    }

    if (modelPath.empty()) {
        modelPath = getModelPath();
        if (modelPath.empty()) {
            std::cerr << "No model found. Run with --download-model or use -m <path>" << std::endl;
            return 1;
        }
    }

    std::cout << "Using model: " << modelPath << std::endl;

    WhisperSTT stt;
    if (!stt.init(modelPath)) return 1;

    auto audio = createAudioCapture(audioDevice);
    if (!audio) return 1;

    KeystrokeSender sender;
    if (!sender.init()) return 1;

    FeedbackManager feedback;
    if (!feedback.init()) return 1;

    std::atomic<bool> processing{false};
    std::thread audioThread;

    HotkeyListener hotkey;
    if (!hotkey.init(XK_Super_L, ControlMask,
        [&]() {
            std::cout << "\n[Recording... Press Ctrl+Super to stop]" << std::endl;
            feedback.showRecording();
            audio->start();
            audioThread = std::thread([&]() {
                while (!processing) {
                    audio->read();
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            });
        },
        [&]() {
            std::cout << "\n[Processing...]" << std::endl;
            feedback.showProcessing();
            processing = true;
            if (audioThread.joinable()) audioThread.join();

            auto recorded = audio->stop();
            std::cout << "Captured " << recorded.size() << " samples" << std::endl;

            std::string text = stt.transcribe(recorded);
            if (!text.empty()) {
                std::cout << "Result: " << text << std::endl;
                feedback.showResult(text);
                sender.sendText(text);
            } else {
                std::cout << "No speech detected" << std::endl;
            }

            processing = false;
        }
    )) return 1;

    std::cout << "Voice-Type ready. Press Ctrl+Super to start/stop recording." << std::endl;

    hotkey.run();
    hotkey.stop();

    return 0;
}
