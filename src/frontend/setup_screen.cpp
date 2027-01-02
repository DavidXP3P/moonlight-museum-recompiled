#include "frontend/setup_screen.hpp"

#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <vector>

#include "frontend/game_files.hpp"
#include "runtime/rom_patch.hpp"
#include "runtime/sdl2_platform.hpp"

// Last: windows.h defines macros (far, near, min, max ...) that names above would collide with.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif
#ifdef __ANDROID__
#include <jni.h>
#endif

namespace mmr {
namespace {

constexpr SDL_Color kTitle{255, 214, 90, 255}, kText{230, 230, 240, 255}, kDim{150, 160, 190, 255},
                    kGood{120, 230, 140, 255}, kBad{255, 110, 100, 255}, kWarn{255, 190, 90, 255};

// The overlay font has no comma or apostrophe; file names are shortened to fit.
std::string shown_name(const std::filesystem::path& p) {
    std::string s = utf8_string(p.filename());
    for (char& c : s)
        if (c == ',' || c == '\'' || static_cast<unsigned char>(c) >= 0x80) c = '_';
    return s.size() > 40 ? s.substr(0, 37) + "..." : s;
}

#ifndef _WIN32
// The first line a command prints, without the newline.
std::string run_dialog(const std::string& command) {
    FILE* p = popen(command.c_str(), "r");
    if (!p) return {};
    std::string out;
    char buf[4096];
    if (std::fgets(buf, sizeof buf, p)) out = buf;
    pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

bool have(const char* tool) {
    return std::system((std::string("command -v ") + tool + " >/dev/null 2>&1").c_str()) == 0;
}
#endif

}  // namespace

std::filesystem::path browse_for_file(const std::string& title, const std::string& filter_name,
                                      const std::vector<std::string>& extensions) {
#if defined(__ANDROID__)
    // Android's file picker (MoonlightActivity.pickFile): RecompLauncher offers the player's copy
    // there.  The file is copied into the app's own folder and that path comes back.
    (void)filter_name;
    (void)extensions;
    auto* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    std::filesystem::path out;
    if (!env || !activity) return out;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = cls ? env->GetStaticMethodID(cls, "pickFile", "(Ljava/lang/String;)Ljava/lang/String;") : nullptr;
    if (m) {
        jstring jtitle = env->NewStringUTF(title.c_str());
        auto picked = static_cast<jstring>(env->CallStaticObjectMethod(cls, m, jtitle));
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            picked = nullptr;
        }
        if (picked) {
            if (const char* c = env->GetStringUTFChars(picked, nullptr)) {
                out = utf8_path(c);
                env->ReleaseStringUTFChars(picked, c);
            }
            env->DeleteLocalRef(picked);
        }
        env->DeleteLocalRef(jtitle);
    }
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return out;
#elif defined(_WIN32)
    std::wstring filter;
    auto widen = [](const std::string& s) { return std::wstring(s.begin(), s.end()); };
    filter += widen(filter_name);
    filter.push_back(L'\0');
    for (std::size_t i = 0; i < extensions.size(); ++i) filter += (i ? L";*" : L"*") + widen(extensions[i]);
    filter.push_back(L'\0');
    filter += L"All files";
    filter.push_back(L'\0');
    filter += L"*.*";
    filter.push_back(L'\0');
    std::wstring wtitle = widen(title);
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = DWORD(std::size(file));
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return {};
    return std::filesystem::path(file);
#else
    // Only fixed text goes into these commands; the result is a path the player picked.
    std::string patterns;
    for (const auto& e : extensions) patterns += (patterns.empty() ? "*" : " *") + e;
#ifdef __APPLE__
    (void)filter_name;
    return utf8_path(run_dialog("osascript -e 'POSIX path of (choose file with prompt \"" + title + "\")' 2>/dev/null"));
#else
    if (have("zenity"))
        return utf8_path(run_dialog("zenity --file-selection --title='" + title + "' --file-filter='" + filter_name + " | " +
                          patterns + "' --file-filter='All files | *' 2>/dev/null"));
    if (have("kdialog"))
        return utf8_path(run_dialog("kdialog --title '" + title + "' --getopenfilename \"$HOME\" '" + patterns + "|" +
                          filter_name + "' 2>/dev/null"));
    return {};
#endif
#endif
}

SetupChoice run_setup(Sdl2Platform& platform, const std::string& problem, bool swap) {
    const std::string yes = swap ? "B" : "A", no = swap ? "A" : "B";
    SetupChoice choice;
    std::vector<std::uint8_t> rom;
    std::string message, note;
    SDL_Color message_color = kBad;
    int step = 0;                        // 0 the ROM, 1 the patch

    auto take_rom = [&](const std::filesystem::path& path) {
        try {
            auto data = read_game_file(path, kRomExtensions);
            if (!rom_size_ok(data)) {
                message = check_rom(data);
                message_color = kBad;
                return;
            }
            note = check_rom(data);      // another checksum still runs, with a note
            rom = std::move(data);
            choice.rom = path;
            message.clear();
            step = 1;
        } catch (const std::exception& e) {
            message = e.what();
            message_color = kBad;
        }
    };
    auto take_patch = [&](const std::filesystem::path& path) {
        try {
            const auto result = apply_patch(rom, read_game_file(path, kPatchExtensions));
            if (!result.ok) {
                message = result.error;
                message_color = kBad;
                return;
            }
            choice.patch = path;
            choice.done = true;
        } catch (const std::exception& e) {
            message = e.what();
            message_color = kBad;
        }
    };

    // Touch screens: a tap on the lines chooses a file; in the second step the last line plays in
    // Japanese, and the back button goes back.
    int japanese_line = -1;
    while (!choice.done) {
        std::vector<SetupLine> lines{{"Moonlight Museum Recompiled", kTitle}, {"", kText}};
#ifdef __ANDROID__
        if (step == 0) {
            if (!problem.empty()) lines.push_back({problem, kBad});
            lines.push_back({"Tap here to choose your", kText});
            lines.push_back({"Kaze no Klonoa ROM", kText});
            lines.push_back({"(.ws or .zip - the Japanese cartridge)", kDim});
        } else {
            lines.push_back({"ROM: " + shown_name(choice.rom), kGood});
            if (!note.empty()) lines.push_back({"Note: " + note, kWarn});
            lines.push_back({"", kText});
            lines.push_back({"Tap here to choose a translation patch", kText});
            lines.push_back({"(.ips .bps .ups or .zip - e.g. Moonlight Museum 1.1)", kDim});
            lines.push_back({"", kText});
            japanese_line = int(lines.size());
            lines.push_back({"Or tap here to play in Japanese", kGood});
        }
        lines.push_back({"", kText});
        lines.push_back({message, message_color});
        const SetupEvent e = platform.setup_frame(lines);
        SetupKey key = e.key;
        if (key == SetupKey::Tap) key = step == 1 && e.line == japanese_line ? SetupKey::Space : SetupKey::Enter;
#else
        if (step == 0) {
            if (!problem.empty()) lines.push_back({problem, kBad});
            lines.push_back({"Drop your Kaze no Klonoa ROM on this window", kText});
            lines.push_back({"(.ws or .zip - the Japanese cartridge)", kDim});
            lines.push_back({"", kText});
            lines.push_back({"Enter / " + yes + ": choose file    Esc / " + no + ": quit", kDim});
        } else {
            lines.push_back({"ROM: " + shown_name(choice.rom), kGood});
            if (!note.empty()) lines.push_back({"Note: " + note, kWarn});
            lines.push_back({"", kText});
            lines.push_back({"Optional: drop a translation patch here", kText});
            lines.push_back({"(.ips .bps .ups or .zip - e.g. Moonlight Museum 1.1)", kDim});
            lines.push_back({"", kText});
            lines.push_back({"Enter / " + yes + ": choose file   Space / Y: play in Japanese   Esc / " + no + ": back", kDim});
        }
        lines.push_back({"", kText});
        lines.push_back({message, message_color});

        const SetupEvent e = platform.setup_frame(lines);
        const SetupKey key = e.key == SetupKey::Tap ? SetupKey::Enter : e.key;
#endif
        (void)japanese_line;
        switch (key) {
            case SetupKey::Quit: return {};
            case SetupKey::Drop:
                if (step == 0) take_rom(utf8_path(e.path));
                else take_patch(utf8_path(e.path));
                break;
            case SetupKey::Enter: {
                const auto picked = step == 0
                    ? browse_for_file("Kaze no Klonoa ROM", "WonderSwan ROM", {".ws", ".wsc", ".zip"})
                    : browse_for_file("Translation patch", "Patch", {".ips", ".bps", ".ups", ".zip"});
                if (picked.empty()) {
#ifdef __ANDROID__
                    message = "No file chosen";
#else
                    message = "No file chosen - you can also drop it on the window";
#endif
                    message_color = kWarn;
                } else if (step == 0) {
                    take_rom(picked);
                } else {
                    take_patch(picked);
                }
                break;
            }
            case SetupKey::Space:
                if (step == 1) choice.done = true;
                break;
            case SetupKey::Escape:
                if (step == 0) return {};
                step = 0;
                message.clear();
                break;
            default: break;
        }
    }
    return choice;
}

}  // namespace mmr
