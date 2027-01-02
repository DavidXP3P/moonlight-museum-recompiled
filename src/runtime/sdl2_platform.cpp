#include "sdl2_platform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <tuple>

#include "../formats/game_state.hpp"
#include "../formats/objects.hpp"
#include "../frontend/font.hpp"
#include "game_session.hpp"

#ifndef MMR_VERSION
#define MMR_VERSION "dev"
#endif

namespace mmr {

namespace {
constexpr std::uint16_t kActionBits[kActionCount] = {fmt::input::Up, fmt::input::Down, fmt::input::Left,
                                                     fmt::input::Right, fmt::input::A, fmt::input::B,
                                                     fmt::input::Start, 0, 0, 0, 0, 0};

std::runtime_error sdl_error(const char* what) { return std::runtime_error(std::string(what) + ": " + SDL_GetError()); }
}  // namespace

// The menu's colours: the Moonlight Museum at night, gold titles, Klonoa's cap blue, a dream stone.
namespace {
constexpr SDL_Color kNightTop{44, 34, 98, 255}, kNightBottom{12, 14, 44, 255}, kMoon{255, 228, 128, 255},
                    kCapTop{86, 138, 244, 240}, kCapBottom{44, 86, 200, 240}, kGemColor{104, 234, 182, 255},
                    kCream{244, 240, 252, 255}, kDim{150, 152, 200, 255}, kValue{178, 214, 255, 255},
                    kGold{242, 200, 104, 255}, kOn{92, 204, 134, 255}, kOff{64, 66, 102, 255},
                    kField{10, 12, 34, 255};

SDL_Color mix(SDL_Color a, SDL_Color b, float t) {
    auto m = [t](int x, int y) { return std::uint8_t(std::lround(x + (y - x) * t)); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}

std::uint32_t hash(std::uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}

int text_width(const std::string& t, int s) { return int(t.size()) * font::kCellW * s; }

std::string fit(const std::string& t, int max_chars) {
    if (int(t.size()) <= max_chars) return t;
    return max_chars > 1 ? t.substr(0, std::size_t(max_chars - 1)) + "." : t.substr(0, std::size_t(std::max(max_chars, 0)));
}

/// Breaks text at spaces (and at line breaks) into lines of at most `cols` characters.
std::vector<std::string> wrap(const std::string& text, int cols) {
    std::vector<std::string> out;
    const std::size_t most = std::size_t(std::max(cols, 8));
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        while (end - at > most) {
            std::size_t cut = text.rfind(' ', at + most);
            if (cut == std::string::npos || cut <= at) cut = at + most;
            out.push_back(text.substr(at, cut - at));
            at = cut + (text[cut] == ' ' ? 1 : 0);
        }
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}
}  // namespace

Sdl2Platform::Sdl2Platform(Settings& settings) : settings_(settings) {
#ifdef __ANDROID__
    // The phone turns freely: upright stages fill a phone held upright, as on the handheld.  The
    // back button opens the menu instead of leaving; touches are read as fingers (the menu also
    // gets them as mouse clicks).
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight Portrait");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) < 0) throw sdl_error("SDL_Init");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    const int scale = std::clamp(settings_.window_scale, 1, 8);
#ifdef __ANDROID__
    const Uint32 flags = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_RESIZABLE;   // no status or navigation bar
#else
    const Uint32 flags = SDL_WINDOW_RESIZABLE;
#endif
    window_ = SDL_CreateWindow("Moonlight Museum Recompiled", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               kLcdWidth * scale, kLcdHeight * scale, flags);
    // No vsync: the main loop paces at 75.47 Hz, which a 60 Hz display would otherwise slow down.
    if (window_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED);
    if (window_ && !renderer_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (renderer_) {
        ensure_texture(kLcdWidth, kLcdHeight);
        create_font();
    }
    if (!texture_ || !font_) {
        const auto e = sdl_error("window");
        if (renderer_) SDL_DestroyRenderer(renderer_);
        if (window_) SDL_DestroyWindow(window_);
        SDL_Quit();
        throw e;
    }
    open_controllers();
#ifdef __ANDROID__
    touch_mode_ = settings_.touch_controls && pads_.empty();
#endif
    apply_video();

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) open_audio();
    if (!audio_) std::fprintf(stderr, "No sound: %s\n", SDL_GetError());
}

void Sdl2Platform::open_audio() {
    SDL_AudioSpec want{}, got{};
    want.freq = settings_.sample_rate == 44100 ? 44100 : 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = std::uint16_t(buffer_samples(settings_.audio_buffer, want.freq));
    want.callback = audio_callback;
    want.userdata = this;
    // The device may pick its own rate; the game then renders at that one.
    audio_ = SDL_OpenAudioDevice(nullptr, 0, &want, &got, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!audio_) return;
    rate_ = got.freq;
    ring_.assign(std::size_t(rate_), 0);                        // 0.5 s of stereo
    ring_read_ = ring_count_ = 0;
    primed_ = false;
    prime_ = 2 * std::size_t(buffer_seconds(settings_.audio_buffer) * rate_);
    SDL_PauseAudioDevice(audio_, menu_.is_open() ? 1 : 0);
}

void Sdl2Platform::reopen_audio() {
    if (audio_) SDL_CloseAudioDevice(audio_);
    audio_ = 0;
    open_audio();
}

Sdl2Platform::~Sdl2Platform() {
    if (audio_) SDL_CloseAudioDevice(audio_);
    for (SDL_GameController* p : pads_) SDL_GameControllerClose(p);
    backdrop_.reset();
    if (bg_small_) SDL_DestroyTexture(bg_small_);
    if (bg_image_) SDL_DestroyTexture(bg_image_);
    for (const auto& [name, b] : badges_) {
        if (b.colour) SDL_DestroyTexture(b.colour);
        if (b.grey) SDL_DestroyTexture(b.grey);
    }
    SDL_DestroyTexture(font_);
    SDL_DestroyTexture(texture_);
    SDL_DestroyRenderer(renderer_);
    SDL_DestroyWindow(window_);
    SDL_Quit();
}

void Sdl2Platform::ensure_texture(int w, int h) {
    if (texture_ && w == tex_w_ && h == tex_h_) return;
    if (texture_) SDL_DestroyTexture(texture_);
    texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    tex_w_ = w;
    tex_h_ = h;
}

// The overlay font as one row of white glyphs on transparent cells.
void Sdl2Platform::create_font() {
    const int n = int(std::size(font::kGlyphs));
    std::vector<std::uint32_t> px(std::size_t(n * font::kCellW * font::kCellH), 0);
    for (int g = 0; g < n; ++g)
        for (int y = 0; y < font::kGlyphH; ++y)
            for (int x = 0; x < font::kGlyphW; ++x)
                if (font::kGlyphs[g].rows[y][x] == '#')
                    px[std::size_t((y + 1) * n * font::kCellW + g * font::kCellW + x)] = 0xFFFFFFFFu;
    font_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, n * font::kCellW,
                              font::kCellH);
    if (!font_) return;
    SDL_UpdateTexture(font_, nullptr, px.data(), n * font::kCellW * 4);
    SDL_SetTextureBlendMode(font_, SDL_BLENDMODE_BLEND);
}

void Sdl2Platform::apply_video() {
#ifdef __ANDROID__
    return;                                      // the whole screen, always
#endif
    SDL_SetWindowFullscreen(window_, settings_.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    if (!settings_.fullscreen && !(SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED)) {
        const int scale = std::clamp(settings_.window_scale, 1, 8);
        const int h = picture_height() * scale;
        const double aspect = aspect_ratio(settings_.aspect);
        const int w = aspect > 0 ? int(std::lround(h * aspect)) : picture_width() * scale;
        SDL_SetWindowSize(window_, std::max(w, picture_width() * scale), h);
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

void Sdl2Platform::set_vsync(bool on) { SDL_RenderSetVSync(renderer_, on ? 1 : 0); }

int Sdl2Platform::display_refresh() const {
    SDL_DisplayMode mode{};
    const int index = SDL_GetWindowDisplayIndex(window_);
    if (index < 0 || SDL_GetCurrentDisplayMode(index, &mode) != 0) return 0;
    return mode.refresh_rate;
}

void Sdl2Platform::rumble(float low, float high, int ms) {
    if (!pad_) return;
    auto level = [](float v) { return std::uint16_t(std::clamp(v, 0.0f, 1.0f) * 65535.0f); };
    SDL_GameControllerRumble(pad_, level(low), level(high), std::uint32_t(std::max(ms, 0)));
}

void Sdl2Platform::set_upright(bool upright) {
    if (upright == upright_) return;
    upright_ = upright;
#ifdef __ANDROID__
    // The handheld is turned here too: say so while the phone is held the other way.
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    if (upright && w > h) toast("Upright stage", "Turn your phone upright");
    else if (!upright && h > w) toast("Sideways again", "Turn your phone sideways");
#endif
    filter_.reset();
    apply_video();
}

// Every controller is opened, and the one last pressed (or pushed past the dead zone) is the one
// read.  So a second pad, or one a launcher adds (Steam's virtual pad), never leaves the stick of
// the pad in hand dead.
void Sdl2Platform::open_controllers() {
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (!SDL_IsGameController(i)) continue;
        const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        if (SDL_GameControllerFromInstanceID(id)) continue;                 // open already
        if (SDL_GameController* p = SDL_GameControllerOpen(i)) pads_.push_back(p);
    }
    if (!pad_ && !pads_.empty()) pad_ = pads_.front();
    menu_.set_pad_style(pad_style(pad_));
}

void Sdl2Platform::controller_event(const SDL_Event& e) {
    auto use = [&](SDL_JoystickID id) {
        SDL_GameController* p = SDL_GameControllerFromInstanceID(id);
        if (!p || p == pad_) return;
        pad_ = p;
        stick_ = Stick{};
        menu_.set_pad_style(pad_style(pad_));
    };
    switch (e.type) {
        case SDL_CONTROLLERDEVICEADDED: open_controllers(); break;
        case SDL_CONTROLLERDEVICEREMOVED:
            for (auto it = pads_.begin(); it != pads_.end(); ++it) {
                if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(*it)) != e.cdevice.which) continue;
                if (*it == pad_) pad_ = nullptr;
                SDL_GameControllerClose(*it);
                pads_.erase(it);
                break;
            }
            if (!pad_) stick_ = Stick{};
            open_controllers();
            break;
        case SDL_CONTROLLERBUTTONDOWN: use(e.cbutton.which); break;
        case SDL_CONTROLLERAXISMOTION:
            if (std::abs(int(e.caxis.value)) > Stick::kFull / 2) use(e.caxis.which);
            break;
        default: break;
    }
}

bool Sdl2Platform::take_settings_changed() {
    const bool c = settings_changed_;
    settings_changed_ = false;
    return c;
}

void Sdl2Platform::run(Menu::Command c) {
    settings_changed_ = true;
    switch (c) {
        case Menu::Command::Close:
            if (audio_) SDL_PauseAudioDevice(audio_, 0);
            previous_ = 0xFFFF;                  // buttons still down from the menu are not presses
            break;
        case Menu::Command::Quit: quit_ = true; break;
        case Menu::Command::ApplyVideo: apply_video(); break;
        case Menu::Command::ApplyAudio: reopen_audio(); break;
        case Menu::Command::ToggleCollision: debug_ = !debug_; break;
        case Menu::Command::Warp:
        case Menu::Command::SaveState:
        case Menu::Command::LoadState:
        case Menu::Command::Login:
        case Menu::Command::Logout:
        case Menu::Command::AchievementsToggle: pending_ = c; break;
        case Menu::Command::None: break;
    }
}

void Sdl2Platform::toast(std::string title, std::string text, std::string badge) {
    // A newer pop-up of the same kind (state saved, then loaded) replaces the older one; every
    // unlock keeps its own.
    if (badge.empty())
        toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [&](const ToastLine& t) { return t.title == title; }),
                      toasts_.end());
    std::uint32_t start = SDL_GetTicks();
    if (!toasts_.empty()) start = std::max(start, toasts_.back().until - 2500);     // queue them up
    toasts_.push_back({std::move(title), std::move(text), std::move(badge), start + 4000});
}

void Sdl2Platform::set_badge(const std::string& name, const Image& image) {
    if (image.rgba.empty() || badges_.count(name)) return;
    auto texture = [&](const std::vector<std::uint8_t>& px) {
        SDL_Texture* t = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, image.width, image.height);
        if (!t) return t;
        SDL_UpdateTexture(t, nullptr, px.data(), image.width * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
        return t;
    };
    auto grey = image.rgba;
    for (std::size_t i = 0; i + 3 < grey.size(); i += 4) {
        const int y = (grey[i] * 30 + grey[i + 1] * 59 + grey[i + 2] * 11) / 100;
        grey[i] = std::uint8_t(y * 5 / 10 + 14);              // dimmed, towards the night sky
        grey[i + 1] = std::uint8_t(y * 5 / 10 + 14);
        grey[i + 2] = std::uint8_t(y * 6 / 10 + 34);
    }
    badges_[name] = {texture(image.rgba), texture(grey)};
}

void Sdl2Platform::begin_typing() {
    if (!menu_.editing()) return;
    SDL_StartTextInput();
    if (pad_mode_) menu_.show_keyboard();
}

void Sdl2Platform::menu_direction(int dir) {
    if (menu_.capturing()) return;
    if (menu_.keyboard().shown) {
        menu_.keyboard_move(dir == 2 ? -1 : dir == 3 ? 1 : 0, dir == 0 ? -1 : dir == 1 ? 1 : 0);
        return;
    }
    if (menu_.editing()) return;
    switch (dir) {
        case 0: run(menu_.up(settings_)); break;
        case 1: run(menu_.down(settings_)); break;
        case 2: run(menu_.left(settings_)); break;
        case 3: run(menu_.right(settings_)); break;
        default: break;
    }
}

void Sdl2Platform::menu_pad_repeat() {
    const unsigned t = touch_mode_ ? touch_.held() : 0;
    if (!pad_ && !t) {
        menu_dir_ = menu_dir_ == 4 ? 4 : -1;
        return;
    }
    auto b = [&](SDL_GameControllerButton x) { return pad_ && SDL_GameControllerGetButton(pad_, x) != 0; };
    int dir = -1;
    if (t & touch_bit(TouchButton::Up)) dir = 0;
    else if (t & touch_bit(TouchButton::Down)) dir = 1;
    else if (t & touch_bit(TouchButton::Left)) dir = 2;
    else if (t & touch_bit(TouchButton::Right)) dir = 3;
    else if (b(SDL_CONTROLLER_BUTTON_DPAD_UP)) dir = 0;
    else if (b(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) dir = 1;
    else if (b(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) dir = 2;
    else if (b(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) dir = 3;
    else if (pad_) {
        const int ax = SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_LEFTX);
        const int ay = SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_LEFTY);
        const int far_out = std::max(20000, Stick::kFull * settings_.stick_dead_zone / 100);
        if (std::abs(ay) >= std::abs(ax)) dir = ay < -far_out ? 0 : ay > far_out ? 1 : -1;
        else dir = ax < -far_out ? 2 : ax > far_out ? 3 : -1;
    }
    const std::uint32_t now = SDL_GetTicks();
    if (dir < 0) {
        menu_dir_ = -1;
        return;
    }
    if (menu_dir_ == 4) return;                       // held since the menu opened
    pad_mode_ = true;
    if (menu_.capturing()) {                          // a D-pad press being bound is no move
        menu_dir_ = dir;
        menu_next_ = now + 400;
        return;
    }
    if (dir != menu_dir_) {
        menu_dir_ = dir;
        menu_next_ = now + 380;
        menu_direction(dir);
    } else if (std::int32_t(now - menu_next_) >= 0) {
        menu_next_ = now + (dir < 2 ? 85 : 55);
        menu_direction(dir);
    }
}

void Sdl2Platform::menu_mouse(const SDL_Event& e) {
    const int x = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x;
    const int y = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
    pad_mode_ = false;
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT) {
        if (menu_.editing()) menu_.edit_cancel();
        else if (menu_.capturing()) menu_.cancel_capture();
        else run(menu_.back());
        return;
    }
    const SDL_Point p{x, y};
    for (const auto& hit : menu_hits_) {
        if (!SDL_PointInRect(&p, &hit.r)) continue;
        if (e.type == SDL_MOUSEMOTION) {
            if (hit.kind == 0 && !menu_.editing() && !menu_.capturing()) menu_.hover(settings_, hit.index);
        } else if (e.button.button == SDL_BUTTON_LEFT) {
            if (hit.kind == 2) menu_.keyboard_click(settings_, hit.index / 100, hit.index % 100);
            else if (menu_.editing() || menu_.capturing()) break;
            else if (hit.kind == 1) menu_.select_tab(hit.index);
            else if (hit.kind == 3) run(hit.index < 0 ? menu_.up(settings_) : menu_.down(settings_));
            else {
                run(menu_.click(settings_, hit.index));
                begin_typing();
            }
            settings_changed_ = true;
        }
        break;
    }
}

void Sdl2Platform::menu_event(const SDL_Event& e) {
    if (e.type == SDL_KEYDOWN) pad_mode_ = false;
    if (e.type == SDL_CONTROLLERBUTTONDOWN) pad_mode_ = true;
    if (e.type == SDL_MOUSEBUTTONDOWN || (e.type == SDL_MOUSEMOTION && (e.motion.xrel || e.motion.yrel))) {
        menu_mouse(e);
        return;
    }
    if (e.type == SDL_MOUSEWHEEL) {
        if (!menu_.editing() && !menu_.capturing()) run(e.wheel.y > 0 ? menu_.up(settings_) : menu_.down(settings_));
        return;
    }
    if (menu_.editing()) {
        if (e.type == SDL_TEXTINPUT) {
            menu_.text_input(e.text.text);
        } else if (e.type == SDL_KEYDOWN) {
            menu_.edit_key(e.key.keysym.scancode, settings_);
        } else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
            if (!menu_.keyboard().shown) {
                menu_.show_keyboard();                 // a controller while typing brings up the keyboard
            } else {
                switch (menu_button(e.cbutton.button)) {
                    case SDL_CONTROLLER_BUTTON_A: menu_.keyboard_press(settings_); break;
                    case SDL_CONTROLLER_BUTTON_B: menu_.edit_backspace(); break;
                    case SDL_CONTROLLER_BUTTON_X: menu_.keyboard_shift(); break;
                    case SDL_CONTROLLER_BUTTON_Y: menu_.text_input(" "); break;
                    case SDL_CONTROLLER_BUTTON_START: menu_.edit_done(settings_); break;
                    case SDL_CONTROLLER_BUTTON_BACK: menu_.edit_cancel(); break;
                    default: break;
                }
            }
        }
        settings_changed_ = true;
        if (!menu_.editing()) SDL_StopTextInput();
        return;
    }
    if (menu_.capturing()) {
        if (menu_.capturing_keys() && e.type == SDL_KEYDOWN && !e.key.repeat) {
            if (e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) menu_.cancel_capture();
            else menu_.capture_key(e.key.keysym.scancode, settings_);
            settings_changed_ = true;
        } else if (!menu_.capturing_keys() && e.type == SDL_CONTROLLERBUTTONDOWN) {
            const auto b = SDL_GameControllerButton(e.cbutton.button);
            if (b == SDL_CONTROLLER_BUTTON_BACK) menu_.cancel_capture();
            else menu_.capture_pad(b, settings_);
            settings_changed_ = true;
        } else if (!menu_.capturing_keys() && e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
            menu_.cancel_capture();
        }
        return;
    }
    if (e.type == SDL_KEYDOWN) {
        const bool shift = (e.key.keysym.mod & KMOD_SHIFT) != 0;
        switch (e.key.keysym.scancode) {
            case SDL_SCANCODE_UP: case SDL_SCANCODE_W: menu_direction(0); break;
            case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: menu_direction(1); break;
            case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: menu_direction(2); break;
            case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: menu_direction(3); break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE:
                if (!e.key.repeat) run(menu_.accept(settings_));
                begin_typing();
                break;
            case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: case SDL_SCANCODE_F10: case SDL_SCANCODE_AC_BACK:
                if (!e.key.repeat) run(menu_.back());
                break;
            case SDL_SCANCODE_Q: case SDL_SCANCODE_PAGEUP: menu_.tab(-1); settings_changed_ = true; break;
            case SDL_SCANCODE_E: case SDL_SCANCODE_PAGEDOWN: menu_.tab(+1); settings_changed_ = true; break;
            case SDL_SCANCODE_TAB: menu_.tab(shift ? -1 : +1); settings_changed_ = true; break;
            default: break;
        }
    } else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
        switch (menu_button(e.cbutton.button)) {
            case SDL_CONTROLLER_BUTTON_A:
                run(menu_.accept(settings_));
                begin_typing();
                break;
            case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_BACK: run(menu_.back()); break;
            case SDL_CONTROLLER_BUTTON_START:
                menu_.close();
                run(Menu::Command::Close);
                break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: menu_.tab(-1); settings_changed_ = true; break;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: menu_.tab(+1); settings_changed_ = true; break;
            default: break;                            // the D-pad: menu_pad_repeat
        }
    }
}

PlatformInput Sdl2Platform::poll_input() {
    for (SDL_Event e; SDL_PollEvent(&e);) {
        if (e.type == SDL_QUIT) quit_ = true;
        if (e.type == SDL_DROPFILE) SDL_free(e.drop.file);
        controller_event(e);
        touch_event(e);
        // A controller or a key hides the on-screen buttons; the next touch brings them back.
        if (e.type == SDL_CONTROLLERBUTTONDOWN || (e.type == SDL_KEYDOWN && e.key.keysym.scancode != SDL_SCANCODE_AC_BACK) ||
            (e.type == SDL_CONTROLLERAXISMOTION && std::abs(int(e.caxis.value)) > Stick::kFull / 2))
            touch_mode_ = false;
        // Touches reach the menu as mouse clicks too, except those on the on-screen buttons.
        if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP || e.type == SDL_MOUSEMOTION) &&
            (e.type == SDL_MOUSEMOTION ? e.motion.which : e.button.which) == SDL_TOUCH_MOUSEID) {
            const int mx = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x;
            const int my = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
            if (touch_mode_ && (touch_mouse_blocked_ || touch_.on_button(float(mx), float(my)))) continue;
        }
        if (menu_.is_open()) {
            menu_event(e);
            continue;
        }
        const auto& menu_keys = settings_.keys[std::size_t(Action::Menu)];
        if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            const SDL_Scancode code = e.key.keysym.scancode;
            if (code == menu_keys[0] || code == menu_keys[1] || code == SDL_SCANCODE_AC_BACK) {
                menu_.open();
                pad_mode_ = false;
                menu_dir_ = 4;
                if (audio_) SDL_PauseAudioDevice(audio_, 1);
            } else if (code == settings_.keys[std::size_t(Action::SaveState)][0] ||
                       code == settings_.keys[std::size_t(Action::SaveState)][1]) {
                pending_ = Menu::Command::SaveState;
            } else if (code == settings_.keys[std::size_t(Action::LoadState)][0] ||
                       code == settings_.keys[std::size_t(Action::LoadState)][1]) {
                pending_ = Menu::Command::LoadState;
            } else if (code == settings_.keys[std::size_t(Action::FastForward)][0] ||
                       code == settings_.keys[std::size_t(Action::FastForward)][1]) {
                fast_on_ = !fast_on_;
            } else if (code == SDL_SCANCODE_F1) {
                debug_ = !debug_;
            } else if (code == SDL_SCANCODE_F2) {
                paused_ = !paused_;
            } else if (code == SDL_SCANCODE_F3) {
                if (paused_) ++steps_;
            } else if (code == SDL_SCANCODE_F11) {
                settings_.fullscreen = !settings_.fullscreen;
                settings_changed_ = true;
                apply_video();
            }
        } else if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == settings_.pad[std::size_t(Action::SaveState)]) {
            pending_ = Menu::Command::SaveState;
        } else if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == settings_.pad[std::size_t(Action::LoadState)]) {
            pending_ = Menu::Command::LoadState;
        } else if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == settings_.pad[std::size_t(Action::FastForward)]) {
            fast_on_ = !fast_on_;
        } else if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == settings_.pad[std::size_t(Action::Menu)]) {
            menu_.open();
            pad_mode_ = true;
            menu_dir_ = 4;                           // directions held now wait for a release
            if (audio_) SDL_PauseAudioDevice(audio_, 1);
        }
    }
    if (menu_.is_open()) {
        menu_pad_repeat();
        return {};
    }
    const std::uint8_t* k = SDL_GetKeyboardState(nullptr);
    auto button = [&](SDL_GameControllerButton b) {
        return pad_ && b != SDL_CONTROLLER_BUTTON_INVALID && SDL_GameControllerGetButton(pad_, b);
    };
    const int ax = pad_ ? SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_LEFTX) : 0;
    const int ay = pad_ ? SDL_GameControllerGetAxis(pad_, SDL_CONTROLLER_AXIS_LEFTY) : 0;
    std::uint16_t held = 0;
    for (int a = 0; a < kActionCount; ++a) {
        if (!kActionBits[a]) continue;
        bool on = button(settings_.pad[std::size_t(a)]);
        for (const SDL_Scancode c : settings_.keys[std::size_t(a)]) on |= c != SDL_SCANCODE_UNKNOWN && (k[c] || test_down_[std::size_t(c)]);
        if (on) held |= kActionBits[a];
    }
    const unsigned touch = touch_mode_ ? touch_.held() : 0;
    if (touch) {
        static constexpr std::pair<TouchButton, std::uint16_t> kTouchBits[] = {
            {TouchButton::Up, fmt::input::Up}, {TouchButton::Down, fmt::input::Down}, {TouchButton::Left, fmt::input::Left},
            {TouchButton::Right, fmt::input::Right}, {TouchButton::A, fmt::input::A}, {TouchButton::B, fmt::input::B},
            {TouchButton::Start, fmt::input::Start}};
        for (const auto& [t, bit] : kTouchBits)
            if (touch & touch_bit(t)) held |= bit;
    }
    held |= stick_.update(ax, ay, SDL_GetTicks(), settings_.stick_dead_zone);
    PlatformInput in{held, std::uint16_t(held & ~previous_)};
    previous_ = held;
    auto down = [&](Action a) {
        bool on = button(settings_.pad[std::size_t(a)]);
        for (const SDL_Scancode c : settings_.keys[std::size_t(a)]) on |= c != SDL_SCANCODE_UNKNOWN && (k[c] || test_down_[std::size_t(c)]);
        return on;
    };
    in.rewind = settings_.rewind_seconds > 0 && (down(Action::Rewind) || (touch & touch_bit(TouchButton::Rewind)));
    in.fast = settings_.fast_toggle ? fast_on_ : down(Action::FastForward) || (touch & touch_bit(TouchButton::Fast));
    if (!settings_.fast_toggle) fast_on_ = false;
    return in;
}

// Fingers on the on-screen buttons (touch_controls.hpp).  Presses act at once: A, B and Start in
// the menu, the menu button anywhere, fast forward switched on or off; held buttons are read in
// poll_input and menu_pad_repeat.
void Sdl2Platform::touch_event(const SDL_Event& e) {
    if (e.type != SDL_FINGERDOWN && e.type != SDL_FINGERMOTION && e.type != SDL_FINGERUP) return;
    const auto id = std::int64_t(e.tfinger.fingerId);
    if (e.type == SDL_FINGERUP) {
        touch_.finger_up(id);
        if (SDL_GetNumTouchFingers(e.tfinger.touchId) <= 1) touch_mouse_blocked_ = false;
        return;
    }
    if (!settings_.touch_controls) return;
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    const float x = e.tfinger.x * float(w), y = e.tfinger.y * float(h);
    if (e.type == SDL_FINGERDOWN && !touch_mode_) {
        touch_mode_ = true;                      // the first touch only brings the buttons back
        return;
    }
    if (e.type == SDL_FINGERDOWN && touch_.on_button(x, y)) touch_mouse_blocked_ = true;
    const unsigned pressed = e.type == SDL_FINGERDOWN ? touch_.finger_down(id, x, y) : touch_.finger_move(id, x, y);
    auto on = [&](TouchButton b) { return (pressed & touch_bit(b)) != 0; };
    if (menu_.is_open()) {
        if (menu_.editing() || menu_.capturing()) {
            if (on(TouchButton::Menu) || on(TouchButton::B)) {
                if (menu_.editing()) menu_.edit_cancel();
                else menu_.cancel_capture();
                SDL_StopTextInput();
            }
            return;
        }
        if (on(TouchButton::A)) {
            run(menu_.accept(settings_));
            begin_typing();
        }
        if (on(TouchButton::B) || on(TouchButton::Menu)) run(menu_.back());
        if (on(TouchButton::Start)) {
            menu_.close();
            run(Menu::Command::Close);
        }
        return;
    }
    if (on(TouchButton::Menu)) {
        menu_.open();
        pad_mode_ = true;
        menu_dir_ = 4;
        touch_.release_all();
        if (audio_) SDL_PauseAudioDevice(audio_, 1);
    }
    if (on(TouchButton::Fast)) fast_on_ = !fast_on_;
}

namespace {
// The on-screen buttons are drawn like the menu: a night-sky face in a gold rim, Klonoa's cap blue
// while pressed, gold lettering.  Shapes are rounded rectangles (a circle is a fully rounded
// square) built from triangles, so they stay smooth at any size.
struct Shape {
    float x, y, w, h, radius;
};
std::vector<SDL_FPoint> outline(const Shape& s, float inset) {
    const float r = std::max(0.f, std::min(s.radius, std::min(s.w, s.h) / 2) - inset);
    const float x0 = s.x + inset + r, x1 = s.x + s.w - inset - r, y0 = s.y + inset + r, y1 = s.y + s.h - inset - r;
    constexpr int kArc = 12;
    std::vector<SDL_FPoint> out;
    const float cx[4] = {x1, x0, x0, x1}, cy[4] = {y0, y0, y1, y1};
    for (int c = 0; c < 4; ++c)                          // upper right, upper left, lower left, lower right
        for (int i = 0; i <= kArc; ++i) {
            const float a = (float(c) + float(i) / kArc) * 1.5707963f;
            out.push_back({cx[c] + r * std::cos(a), cy[c] - r * std::sin(a)});
        }
    return out;
}
SDL_Color shade(SDL_Color top, SDL_Color bottom, const Shape& s, float y) {
    return mix(top, bottom, std::clamp((y - s.y) / std::max(s.h, 1.f), 0.f, 1.f));
}
void fill_shape(SDL_Renderer* r, const Shape& s, float inset, SDL_Color top, SDL_Color bottom) {
    const auto pts = outline(s, inset);
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    const float cy = s.y + s.h / 2;
    v.push_back({{s.x + s.w / 2, cy}, shade(top, bottom, s, cy), {0, 0}});
    for (const auto& p : pts) v.push_back({p, shade(top, bottom, s, p.y), {0, 0}});
    const int n = int(pts.size());
    for (int i = 0; i < n; ++i) {
        idx.push_back(0);
        idx.push_back(1 + i);
        idx.push_back(1 + (i + 1) % n);
    }
    SDL_RenderGeometry(r, nullptr, v.data(), int(v.size()), idx.data(), int(idx.size()));
}
void ring_shape(SDL_Renderer* r, const Shape& s, float width, SDL_Color c) {
    const auto out = outline(s, 0), in = outline(s, width);
    std::vector<SDL_Vertex> v;
    std::vector<int> idx;
    const int n = int(out.size());
    for (int i = 0; i < n; ++i) {
        v.push_back({out[std::size_t(i)], c, {0, 0}});
        v.push_back({in[std::size_t(i)], c, {0, 0}});
    }
    for (int i = 0; i < n; ++i) {
        const int a = 2 * i, b = 2 * ((i + 1) % n);
        idx.insert(idx.end(), {a, a + 1, b, b, a + 1, b + 1});
    }
    SDL_RenderGeometry(r, nullptr, v.data(), int(v.size()), idx.data(), int(idx.size()));
}
void triangle(SDL_Renderer* r, SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, SDL_Color col) {
    const SDL_Vertex v[3] = {{a, col, {0, 0}}, {b, col, {0, 0}}, {c, col, {0, 0}}};
    SDL_RenderGeometry(r, nullptr, v, 3, nullptr, 0);
}
}  // namespace

void Sdl2Platform::draw_touch() {
    const unsigned held = touch_.held();
    auto is = [&](TouchButton b) { return (held & touch_bit(b)) != 0; };
    auto fade = [](SDL_Color c, int a) { return SDL_Color{c.r, c.g, c.b, std::uint8_t(a)}; };
    constexpr int kFace = 215;                           // the game shows a little through the faces
    const SDL_Color night_top = fade(kNightTop, kFace), night_bottom = fade(kNightBottom, kFace);
    const SDL_Color cap_top = fade(kCapTop, 235), cap_bottom = fade(kCapBottom, 235), rim = fade(kGold, 235);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    // A button face: night, or cap blue while pressed, in a gold rim with a soft shadow below.
    auto button = [&](const Shape& sh, bool on) {
        const float edge = std::max(2.f, std::min(sh.w, sh.h) * 0.06f);
        fill_shape(renderer_, {sh.x, sh.y + edge, sh.w, sh.h, sh.radius}, 0, {0, 0, 16, 90}, {0, 0, 16, 90});
        ring_shape(renderer_, sh, edge, rim);
        fill_shape(renderer_, sh, edge, on ? cap_top : night_top, on ? cap_bottom : night_bottom);
        // A faint sheen along the top, as on the menu's panels.
        fill_shape(renderer_, {sh.x + edge, sh.y + edge, sh.w - 2 * edge, sh.h * 0.45f, sh.radius}, edge * 0.5f,
                   {255, 255, 255, std::uint8_t(on ? 46 : 26)}, {255, 255, 255, 0});
    };
    auto label = [&](const std::string& text, float cx, float cy, float height, bool on) {
        const int sc = std::max(1, int(height / float(font::kCellH) + 0.5f));
        const int tw = int(text.size()) * font::kCellW * sc;
        draw_label(text, int(cx) - tw / 2, int(cy) - font::kCellH * sc / 2, sc, on ? kCream : kGold);
    };

    // The D-pad: a round base, the cross on it with gold arrows, a dream stone in the middle.
    const auto& d = touch_.dpad();
    const Shape base{d.x - d.r, d.y - d.r, 2 * d.r, 2 * d.r, d.r};
    const float edge = std::max(2.f, d.r * 0.05f);
    fill_shape(renderer_, {base.x, base.y + edge, base.w, base.h, base.radius}, 0, {0, 0, 16, 80}, {0, 0, 16, 80});
    ring_shape(renderer_, base, edge, fade(kGold, 150));
    fill_shape(renderer_, base, edge, fade(kNightTop, 150), fade(kNightBottom, 150));
    const float arm = d.r * 0.42f, len = d.r * 0.8f;
    struct Arm {
        Shape shape;
        TouchButton button;
        float dx, dy;
    };
    const Arm arms[4] = {{{d.x - arm / 2, d.y - len, arm, len, arm * 0.3f}, TouchButton::Up, 0, -1},
                         {{d.x - arm / 2, d.y, arm, len, arm * 0.3f}, TouchButton::Down, 0, 1},
                         {{d.x - len, d.y - arm / 2, len, arm, arm * 0.3f}, TouchButton::Left, -1, 0},
                         {{d.x, d.y - arm / 2, len, arm, arm * 0.3f}, TouchButton::Right, 1, 0}};
    for (const auto& a : arms) {
        ring_shape(renderer_, a.shape, edge, rim);
        fill_shape(renderer_, a.shape, edge, is(a.button) ? cap_top : fade(kOff, 235), is(a.button) ? cap_bottom : night_bottom);
    }
    fill_shape(renderer_, {d.x - arm / 2 + edge, d.y - arm / 2 + edge, arm - 2 * edge, arm - 2 * edge, 0}, 0,
               fade(mix(kOff, kNightBottom, 0.5f), 235), night_bottom);
    for (const auto& a : arms) {
        const float tip = len * 0.82f, back = len * 0.5f, half = arm * 0.2f;
        const SDL_FPoint t{d.x + a.dx * tip, d.y + a.dy * tip};
        const SDL_FPoint b1{d.x + a.dx * back - a.dy * half, d.y + a.dy * back - a.dx * half};
        const SDL_FPoint b2{d.x + a.dx * back + a.dy * half, d.y + a.dy * back + a.dx * half};
        triangle(renderer_, t, b1, b2, is(a.button) ? kCream : kGold);
    }
    draw_gem(int(d.x), int(d.y), std::max(3, int(arm * 0.28f)));

    // A and B.
    for (const auto& [c, b, text] : {std::tuple{touch_.a(), TouchButton::A, "A"}, std::tuple{touch_.b(), TouchButton::B, "B"}}) {
        button({c.x - c.r, c.y - c.r, 2 * c.r, 2 * c.r, c.r}, is(b));
        label(text, c.x, c.y, c.r * 0.75f, is(b));
    }
    // MENU, <<, >> and START; fast forward switched on stays lit.
    for (int i = 0; i < TouchControls::kPills; ++i) {
        const auto& p = touch_.pill(i);
        const bool on = is(p.button) || (p.button == TouchButton::Fast && fast_on_);
        button({p.x, p.y, p.w, p.h, p.h / 2}, on);
        label(p.label, p.x + p.w / 2, p.y + p.h / 2, p.h * 0.42f, on);
    }
}

bool Sdl2Platform::framed() const {
    return settings_.background == Background::Museum && settings_.scale != ScaleMode::Stretch && lcd_w_ == kLcdWidth &&
           lcd_h_ == kLcdHeight;
}

SDL_Rect Sdl2Platform::picture_rect() const {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    const int pw = picture_width(), ph = picture_height();
    if (settings_.scale == ScaleMode::Stretch || pw <= 0 || ph <= 0) return {0, 0, w, h};
    const int wall = framed() ? 2 * (Backdrop::frame_width(w, h) * 3 / 2) : 0;
    double s = std::min(double(w - wall) / pw, double(h - wall) / ph);
    if (settings_.scale == ScaleMode::Integer) s = std::max(1.0, std::floor(s));
    const int dw = int(pw * s), dh = int(ph * s);
    // A phone held upright: the picture at the top, the on-screen buttons below it.
    if (touch_mode_ && h > w) return {(w - dw) / 2, wall / 2, dw, dh};
    return {(w - dw) / 2, (h - dh) / 2, dw, dh};
}

void Sdl2Platform::draw_text(const std::string& text, int x, int y, int scale, SDL_Color color) {
    SDL_SetTextureColorMod(font_, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(font_, color.a);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const SDL_Rect src{font::glyph_index(text[i]) * font::kCellW, 0, font::kCellW, font::kCellH};
        const SDL_Rect dst{x + int(i) * font::kCellW * scale, y, font::kCellW * scale, font::kCellH * scale};
        SDL_RenderCopy(renderer_, font_, &src, &dst);
    }
}

SetupEvent Sdl2Platform::setup_frame(const std::vector<SetupLine>& lines) {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    std::size_t longest = 1;
    for (const auto& l : lines) longest = std::max(longest, l.text.size());
    const int s = std::max(1, std::min(w / int(longest * font::kCellW + 4), h / int((lines.size() + 2) * (font::kCellH + 2))));
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    draw_night({0, 0, w, h}, 0, 90, std::max(1, s / 2));
    draw_moon(w - 24 * s, 22 * s, 11 * s, mix(kNightTop, kNightBottom, 22.f * float(s) / float(std::max(h, 1))));
    const int line_h = (font::kCellH + 2) * s;
    int y = (h - int(lines.size()) * line_h) / 2;
    setup_top_ = y;
    setup_line_h_ = line_h;
    for (const auto& l : lines) {
        const int x = (w - int(l.text.size()) * font::kCellW * s) / 2;
        draw_label(l.text, x, y, s, l.color);
        y += line_h;
    }
    // Testing: MMR_SETUP_DROPS="file|file" drops those files one per frame; MMR_SETUP_SHOT=x.bmp
    // saves the screen once they are used up and closes the window.
    if (const char* drops = std::getenv("MMR_SETUP_DROPS"); drops && *drops) {
        std::string list = drops;
        const auto bar = list.find('|');
        const std::string first = list.substr(0, bar);
        const std::string rest = bar == std::string::npos ? std::string() : list.substr(bar + 1);
        SDL_setenv("MMR_SETUP_DROPS", rest.c_str(), 1);
        SDL_RenderPresent(renderer_);
        return {SetupKey::Drop, first};
    }
    if (const char* shot = std::getenv("MMR_SETUP_SHOT"); shot && *shot) {
        if (SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888)) {
            SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ARGB8888, surf->pixels, surf->pitch);
            SDL_SaveBMP(surf, shot);
            SDL_FreeSurface(surf);
        }
        return {SetupKey::Quit, {}};
    }
    SDL_RenderPresent(renderer_);

    SDL_Event e;
    if (!SDL_WaitEventTimeout(&e, 50)) return {};
    switch (e.type) {
        case SDL_QUIT: return {SetupKey::Quit, {}};
        case SDL_DROPFILE: {
            SetupEvent r{SetupKey::Drop, e.drop.file ? e.drop.file : ""};
            SDL_free(e.drop.file);
            return r;
        }
        case SDL_CONTROLLERDEVICEADDED: case SDL_CONTROLLERDEVICEREMOVED: case SDL_CONTROLLERAXISMOTION:
            controller_event(e);
            return {};
        case SDL_KEYDOWN:
            if (e.key.repeat) return {};
            switch (e.key.keysym.scancode) {
                case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return {SetupKey::Enter, {}};
                case SDL_SCANCODE_SPACE: return {SetupKey::Space, {}};
                case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_AC_BACK: return {SetupKey::Escape, {}};
                case SDL_SCANCODE_F11:
                    settings_.fullscreen = !settings_.fullscreen;
                    apply_video();
                    return {};
                default: return {};
            }
        case SDL_FINGERDOWN: {
            // A tap: which line it hit (the screen lays out the same lines each frame).
            const int ty = int(e.tfinger.y * float(h));
            const int line = ty >= setup_top_ && setup_line_h_ > 0 ? (ty - setup_top_) / setup_line_h_ : -1;
            return {SetupKey::Tap, {}, line < int(lines.size()) ? line : -1};
        }
        case SDL_CONTROLLERBUTTONDOWN:
            controller_event(e);
            switch (menu_button(e.cbutton.button)) {
                case SDL_CONTROLLER_BUTTON_A: return {SetupKey::Enter, {}};
                case SDL_CONTROLLER_BUTTON_START: case SDL_CONTROLLER_BUTTON_Y: return {SetupKey::Space, {}};
                case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_BACK: return {SetupKey::Escape, {}};
                default: return {};
            }
        default: return {};
    }
}

void Sdl2Platform::draw_overlay(const SDL_Rect& picture) {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    if (settings_.show_fps && fps_ > 0) {
        const int s = std::max(1, h / 360);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.1f FPS", fps_);
        const SDL_Rect bg{picture.x, picture.y, int(std::string(buf).size()) * font::kCellW * s + 4 * s,
                          font::kCellH * s + 2 * s};
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 160);
        SDL_RenderFillRect(renderer_, &bg);
        draw_text(buf, picture.x + 2 * s, picture.y + s, s, {255, 255, 255, 255});
    }
    if (!mark_.empty()) {                          // rewind or fast forward, top right
        const int s = std::max(1, h / 240);
        const int tw = int(mark_.size()) * font::kCellW * s + 4 * s;
        const SDL_Rect bg{picture.x + picture.w - tw - 2 * s, picture.y + 2 * s, tw, font::kCellH * s + 3 * s};
        fill_round({bg.x - s, bg.y - s, bg.w + 2 * s, bg.h + 2 * s}, 3 * s, kGold, kGold);      // as the menu's panels
        fill_round(bg, 3 * s, kNightTop, kNightBottom);
        draw_label(mark_, bg.x + 2 * s, bg.y + s, s, kGold);
    }
    if (!info_.empty() || paused_) {
        const int s = std::max(1, h / 360);
        int y = picture.y + (settings_.show_fps ? font::kCellH * s + 3 * s : 0);
        std::vector<std::string> lines = info_;
        if (paused_) lines.insert(lines.begin(), "Paused   F2: go on   F3: one frame");
        for (const auto& line : lines) {
            const SDL_Rect bg{picture.x, y, int(line.size()) * font::kCellW * s + 4 * s, font::kCellH * s + 2 * s};
            SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 160);
            SDL_RenderFillRect(renderer_, &bg);
            draw_text(line, picture.x + 2 * s, y + s, s, {255, 255, 160, 255});
            y += font::kCellH * s + 2 * s;
        }
    }
    // Pop-ups: newest at the top, each for four seconds.
    const std::uint32_t now = SDL_GetTicks();
    toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [&](const ToastLine& t) { return t.until <= now; }),
                  toasts_.end());
    {
        const int s = std::max(1, h / 270);
        int y = 4 * s;
        for (const auto& t : toasts_) {
            if (t.until - 4000 > now) continue;              // queued, not shown yet
            const int cols = int(std::max(t.title.size(), t.text.size()));
            const bool icon = !t.badge.empty();
            const int left = (icon ? 34 : 18) * s, tall = 2 * font::kCellH * s + (icon ? 12 : 6) * s;
            const SDL_Rect box{(w - cols * font::kCellW * s - left - 6 * s) / 2, y, cols * font::kCellW * s + left + 6 * s, tall};
            fill_round({box.x - s, box.y - s, box.w + 2 * s, box.h + 2 * s}, 7 * s, kGold, {112, 88, 168, 255});
            fill_round(box, 6 * s, {44, 34, 98, 240}, {12, 14, 44, 240});
            if (icon) draw_badge(t.badge, true, {box.x + 5 * s, box.y + (box.h - 24 * s) / 2, 24 * s, 24 * s}, s);
            else draw_gem(box.x + 9 * s, box.y + box.h / 2, 4 * s);
            const int ty = y + (box.h - 2 * font::kCellH * s) / 2;
            draw_label(t.title, box.x + left, ty, s, kGold);
            draw_label(t.text, box.x + left, ty + font::kCellH * s, s, kCream);
            y += box.h + 3 * s;
        }
    }
    if (menu_.is_open()) draw_menu(w, h);
}

// ------------------------------------------------------------- menu look --
// The Moonlight Museum at night: an indigo sky with twinkling stars and the moon, gold for titles,
// Klonoa's cap blue for the selection and a dream stone as the cursor.


void Sdl2Platform::draw_label(const std::string& text, int x, int y, int scale, SDL_Color color) {
    draw_text(text, x, y + scale, scale, {0, 0, 16, std::uint8_t(color.a * 3 / 5)});
    draw_text(text, x, y, scale, color);
}

void Sdl2Platform::fill_round(const SDL_Rect& r, int radius, SDL_Color top, SDL_Color bottom) {
    radius = std::min({radius, r.w / 2, r.h / 2});
    for (int y = 0; y < r.h; ++y) {
        int inset = 0;
        const float d = y < radius ? float(radius - y) - 0.5f : y >= r.h - radius ? float(y - (r.h - radius)) + 0.5f : 0.f;
        if (d > 0) inset = radius - int(std::sqrt(std::max(0.f, float(radius * radius) - d * d)));
        const SDL_Color c = mix(top, bottom, r.h > 1 ? float(y) / float(r.h - 1) : 0.f);
        SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
        SDL_RenderDrawLine(renderer_, r.x + inset, r.y + y, r.x + r.w - 1 - inset, r.y + y);
    }
}

void Sdl2Platform::fill_circle(int cx, int cy, int radius, SDL_Color c) {
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    for (int dy = -radius; dy <= radius; ++dy) {
        const int half = int(std::sqrt(float(radius * radius - dy * dy)) + 0.5f);
        SDL_RenderDrawLine(renderer_, cx - half, cy + dy, cx + half, cy + dy);
    }
}

// A dream stone: a cut gem, lighter on the upper left.
void Sdl2Platform::draw_gem(int cx, int cy, int size) {
    for (int dy = -size; dy <= size; ++dy) {
        const int half = (size - std::abs(dy)) * 3 / 4;
        const SDL_Color left = dy < 0 ? mix(kGemColor, kCream, 0.55f) : kGemColor;
        const SDL_Color right = dy < 0 ? kGemColor : mix(kGemColor, {20, 60, 70, 255}, 0.45f);
        SDL_SetRenderDrawColor(renderer_, left.r, left.g, left.b, 255);
        SDL_RenderDrawLine(renderer_, cx - half, cy + dy, cx, cy + dy);
        SDL_SetRenderDrawColor(renderer_, right.r, right.g, right.b, 255);
        SDL_RenderDrawLine(renderer_, cx + 1, cy + dy, cx + half, cy + dy);
    }
    SDL_SetRenderDrawColor(renderer_, 255, 255, 255, 230);
    const int g = std::max(1, size / 4);
    const SDL_Rect glint{cx - size / 3, cy - size / 2, g, g};
    SDL_RenderFillRect(renderer_, &glint);
}

void Sdl2Platform::draw_moon(int cx, int cy, int radius, SDL_Color behind) {
    fill_circle(cx, cy, radius + std::max(1, radius / 5), {255, 228, 128, 40});   // halo
    fill_circle(cx, cy, radius, kMoon);
    fill_circle(cx + radius * 2 / 5, cy - radius / 3, radius * 4 / 5, behind);
}

void Sdl2Platform::draw_night(const SDL_Rect& r, int radius, int stars, int s) {
    fill_round(r, radius, kNightTop, kNightBottom);
    const std::uint32_t now = SDL_GetTicks();
    for (int i = 0; i < stars; ++i) {
        const std::uint32_t h = hash(std::uint32_t(i) * 2654435761U + 17);
        const int x = r.x + radius + int(h % std::uint32_t(std::max(1, r.w - 2 * radius)));
        const int y = r.y + radius + int((h >> 12) % std::uint32_t(std::max(1, r.h - 2 * radius)));
        const float tw = 0.5f + 0.5f * std::sin(float(now) * 0.0021f + float(h % 628) * 0.01f);
        const std::uint8_t a = std::uint8_t(40 + 150 * tw * (i % 3 == 0 ? 1.f : 0.6f));
        SDL_SetRenderDrawColor(renderer_, 230, 230, 255, a);
        const SDL_Rect dot{x, y, s, s};
        SDL_RenderFillRect(renderer_, &dot);
        if (i % 9 == 0) {                              // a few bigger ones twinkle as crosses
            const SDL_Rect hbar{x - s, y, 3 * s, s}, vbar{x, y - s, s, 3 * s};
            SDL_SetRenderDrawColor(renderer_, 255, 246, 200, std::uint8_t(a / 2));
            SDL_RenderFillRect(renderer_, &hbar);
            SDL_RenderFillRect(renderer_, &vbar);
        }
    }
}

int Sdl2Platform::draw_key_cap(const std::string& text, int x, int y, int s, bool draw) {
    const int w = text_width(text, s) + 6 * s;
    if (draw) {
        fill_round({x, y, w, 12 * s}, 3 * s, {226, 226, 240, 255}, {176, 178, 206, 255});
        draw_text(text, x + 3 * s, y + s, s, {24, 24, 48, 255});
    }
    return w;
}

// The controller's face buttons: 0 south (SDL A), 1 east (B), 2 west (X), 3 north (Y).
int Sdl2Platform::draw_face_button(int which, int x, int y, int s, bool draw) {
    const int r = 6 * s, w = 2 * r + s;
    if (!draw) return w;
    const int cx = x + r, cy = y + 6 * s;
    const PadStyle style = pad_style(pad_);
    if (style == PadStyle::PlayStation) {
        static constexpr SDL_Color kColors[4] = {{130, 170, 250, 255}, {250, 110, 110, 255}, {236, 140, 210, 255}, {100, 214, 170, 255}};
        const SDL_Color c = kColors[which];
        fill_circle(cx, cy, r, {28, 28, 52, 255});
        SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, 255);
        const int k = 3 * s;
        for (int t = 0; t < s; ++t) {
            if (which == 0) {                          // cross
                SDL_RenderDrawLine(renderer_, cx - k + t, cy - k, cx + k + t, cy + k);
                SDL_RenderDrawLine(renderer_, cx + k + t, cy - k, cx - k + t, cy + k);
            } else if (which == 2) {                   // square
                const SDL_Rect q{cx - k + t, cy - k + t, 2 * k - 2 * t, 2 * k - 2 * t};
                SDL_RenderDrawRect(renderer_, &q);
            } else if (which == 3) {                   // triangle
                SDL_RenderDrawLine(renderer_, cx, cy - k + t, cx - k + t, cy + k - t);
                SDL_RenderDrawLine(renderer_, cx, cy - k + t, cx + k - t, cy + k - t);
                SDL_RenderDrawLine(renderer_, cx - k + t, cy + k - t, cx + k - t, cy + k - t);
            }
        }
        if (which == 1) {                              // circle
            fill_circle(cx, cy, k + s / 2, c);
            fill_circle(cx, cy, k - s, {28, 28, 52, 255});
        }
        return w;
    }
    static constexpr const char* kLetters[4] = {"A", "B", "X", "Y"};
    static constexpr SDL_Color kXbox[4] = {{104, 204, 96, 255}, {232, 92, 84, 255}, {84, 150, 240, 255}, {240, 204, 70, 255}};
    if (style == PadStyle::Nintendo) {                 // dark buttons with white letters
        fill_circle(cx, cy, r, {214, 214, 226, 255});
        fill_circle(cx, cy, r - s, {44, 44, 56, 255});
        draw_text(kLetters[which], cx - 2 * s - s / 2, cy - 5 * s, s, {244, 244, 250, 255});
        return w;
    }
    fill_circle(cx, cy, r, kXbox[which]);
    draw_text(kLetters[which], cx - 2 * s - s / 2, cy - 5 * s, s, {20, 20, 40, 255});
    return w;
}

int Sdl2Platform::draw_hint(Menu::Hint hint, const std::string& label, int x, int y, int s, bool draw) {
    using H = Menu::Hint;
    const PadStyle style = pad_style(pad_);
    auto name = [style](SDL_GameControllerButton b) {           // Nintendo's + and - as printed
        if (style == PadStyle::Nintendo && b == SDL_CONTROLLER_BUTTON_START) return std::string("+");
        if (style == PadStyle::Nintendo && b == SDL_CONTROLLER_BUTTON_BACK) return std::string("-");
        return pad_button_name(b, style);
    };
    int w = 0;
    auto cap = [&](const std::string& t) { w += draw_key_cap(t, x + w, y, s, draw) + s; };
    auto face = [&](int which) { w += draw_face_button(which, x + w, y, s, draw) + s; };
    // The on-screen buttons, drawn as they look: a gold ring round a night-blue face.
    auto disc = [&](const char* t) {
        const int r = 6 * s;
        if (draw) {
            fill_circle(x + w + r, y + 6 * s, r, kGold);
            fill_circle(x + w + r, y + 6 * s, r - s, kNightTop);
            draw_text(t, x + w + r - text_width(t, s) / 2, y + 2 * s, s, kGold);
        }
        w += 2 * r + 2 * s;
    };
    if (touch_mode_ && !pad_mode_) {
        switch (hint) {
            case H::Select: case H::Type: case H::Confirm: case H::Bind: case H::Done: disc("A"); break;
            case H::Back: case H::Cancel: case H::Delete: disc("B"); break;
            case H::Resume: cap("MENU"); break;
            case H::Change: case H::Skip: cap("<>"); break;
            case H::Tabs: case H::Shift: case H::Space: return 0;
        }
    } else if (pad_mode_) {
        switch (hint) {
            case H::Select: case H::Type: case H::Confirm: case H::Bind: face(menu_button(0)); break;
            case H::Back: case H::Delete: face(menu_button(1)); break;
            case H::Shift: face(2); break;
            case H::Space: face(3); break;
            case H::Done: case H::Resume: cap(name(SDL_CONTROLLER_BUTTON_START)); break;
            case H::Cancel: cap(name(SDL_CONTROLLER_BUTTON_BACK)); break;
            case H::Change: case H::Skip: cap("<>"); break;
            case H::Tabs:
                cap(name(SDL_CONTROLLER_BUTTON_LEFTSHOULDER));
                cap(name(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER));
                break;
        }
    } else {
        switch (hint) {
            case H::Select: case H::Type: case H::Confirm: case H::Done: case H::Bind: cap("Enter"); break;
            case H::Back: case H::Cancel: cap("Esc"); break;
            case H::Delete: cap("Bksp"); break;
            case H::Change: case H::Skip: cap("<>"); break;
            case H::Tabs: cap("Q"); cap("E"); break;
            case H::Resume: case H::Shift: case H::Space: return 0;
        }
    }
    w += s;
    if (draw) draw_label(label, x + w, y + s, s, kCream);
    return w + text_width(label, s) + 8 * s;
}

void Sdl2Platform::draw_menu_line(const Menu::Line& line, const SDL_Rect& row, int s) {
    using K = Menu::Kind;
    const int cy = row.y + row.h / 2, ty = cy - 5 * s;
    const int right = row.x + row.w - 7 * s;
    const int cw = font::kCellW * s;
    if (line.kind == K::Header) {
        if (line.label.empty()) return;
        draw_label(line.label, row.x + 4 * s, ty, s, kGold);
        const int lx = row.x + 8 * s + text_width(line.label, s);
        SDL_SetRenderDrawColor(renderer_, kGold.r, kGold.g, kGold.b, 70);
        SDL_RenderDrawLine(renderer_, lx, cy, row.x + row.w - 4 * s, cy);
        return;
    }
    if (line.selected) {
        fill_round({row.x, row.y + s, row.w, row.h - 2 * s}, 6 * s, kCapTop, kCapBottom);
        const int bob = int(std::lround(std::sin(float(SDL_GetTicks()) * 0.006f) * float(s)));
        draw_gem(row.x + 8 * s, cy + bob, 4 * s);
    }
    const int label_x = row.x + 16 * s;
    const SDL_Color label_color = line.kind == K::Info ? kDim : kCream;
    draw_label(fit(line.label, 30), label_x, ty, s, label_color);
    const std::string value = fit(line.value, 24);
    const int tw = text_width(value, s);
    switch (line.kind) {
        case K::Toggle: {
            const int pw = tw + 10 * s;
            const SDL_Rect pill{right - pw, cy - 6 * s, pw, 12 * s};
            fill_round(pill, 6 * s, line.on ? mix(kOn, kCream, 0.25f) : kOff, line.on ? kOn : mix(kOff, {0, 0, 0, 255}, 0.2f));
            draw_text(value, pill.x + 5 * s, ty + s, s, line.on ? SDL_Color{16, 44, 28, 255} : SDL_Color{196, 196, 226, 255});
            break;
        }
        case K::Slider: {
            const int text_w = 4 * cw, bar_w = 64 * s;
            draw_label(value, right - tw, ty, s, kValue);
            const int bx = right - text_w - 6 * s - bar_w;
            fill_round({bx, cy - 3 * s, bar_w, 6 * s}, 3 * s, {16, 16, 44, 255}, {26, 26, 60, 255});
            const int fw = int(std::lround(line.fill * float(bar_w)));
            if (fw > 0) fill_round({bx, cy - 3 * s, std::max(fw, 6 * s), 6 * s}, 3 * s, mix(kGemColor, kCream, 0.3f), kGemColor);
            if (line.selected) fill_circle(bx + fw, cy, 4 * s, kCream);
            break;
        }
        case K::Choice: {
            const int vx = right - 9 * s - tw;
            draw_label(value, vx, ty, s, line.selected ? kCream : kValue);
            if (line.selected) {
                const int pulse = int(std::lround((std::sin(float(SDL_GetTicks()) * 0.008f) + 1.f) * float(s)));
                draw_label("<", vx - 9 * s - pulse, ty, s, kGold);
                draw_label(">", right - 4 * s + pulse, ty, s, kGold);
            }
            break;
        }
        case K::Page:
            if (!value.empty()) draw_label(value, right - 10 * s - tw, ty, s, line.selected ? kCream : kDim);
            draw_label(">", right - 3 * s, ty, s, line.selected ? kGold : kDim);
            break;
        case K::Text: {
            const bool typing = !line.value.empty() && line.value.back() == '_';
            const int bw = std::min(std::max(tw + 10 * s, 15 * cw), row.w / 2);
            const SDL_Rect box{right - bw, cy - 6 * s, bw, 12 * s};
            if (typing) fill_round({box.x - s, box.y - s, box.w + 2 * s, box.h + 2 * s}, 4 * s, kGold, kGold);
            fill_round(box, 3 * s, kField, kField);
            draw_text(fit(line.value, (bw - 8 * s) / cw), box.x + 4 * s, ty + s, s, typing ? kCream : kValue);
            break;
        }
        case K::Info:
            draw_label(value, right - tw, ty, s, kCream);
            break;
        default:
            if (!value.empty()) draw_label(value, right - tw, ty, s, line.on ? mix(kOn, kCream, 0.3f) : kValue);
            break;
    }
}

void Sdl2Platform::draw_badge(const std::string& name, bool unlocked, const SDL_Rect& r, int s) {
    const SDL_Color edge = unlocked ? kGold : SDL_Color{78, 80, 124, 255};
    fill_round({r.x - s, r.y - s, r.w + 2 * s, r.h + 2 * s}, 2 * s, edge, unlocked ? mix(edge, {0, 0, 0, 255}, 0.25f) : edge);
    const auto it = badges_.find(name);
    SDL_Texture* t = it == badges_.end() ? nullptr : unlocked ? it->second.colour : it->second.grey;
    if (t) {
        SDL_RenderCopy(renderer_, t, nullptr, &r);
        return;
    }
    fill_round(r, s, {30, 28, 72, 255}, {18, 18, 50, 255});
    draw_gem(r.x + r.w / 2, r.y + r.h / 2, r.h / 3);
}

void Sdl2Platform::draw_achievement(const Menu::Line& line, const SDL_Rect& row, int s) {
    const auto& a = *line.achievement;
    const SDL_Rect card{row.x, row.y + s, row.w, row.h - 2 * s};
    if (line.selected) fill_round(card, 5 * s, kCapTop, kCapBottom);
    else fill_round(card, 5 * s, {70, 66, 140, 70}, {40, 42, 100, 70});
    const SDL_Rect icon{card.x + 4 * s, card.y + (card.h - 24 * s) / 2, 24 * s, 24 * s};
    draw_badge(a.badge, a.unlocked, icon, s);

    // Right: the points, and below them a tick or how far it is.
    const std::string points = std::to_string(a.points);
    const int pw = text_width(points, s) + 10 * s, right = card.x + card.w - 5 * s;
    const SDL_Rect pill{right - pw, card.y + 3 * s, pw, 11 * s};
    fill_round(pill, 5 * s, a.unlocked ? mix(kGold, kCream, 0.3f) : kOff, a.unlocked ? kGold : mix(kOff, {0, 0, 0, 255}, 0.2f));
    draw_text(points, pill.x + 5 * s, pill.y + s, s, a.unlocked ? SDL_Color{52, 38, 8, 255} : SDL_Color{206, 206, 236, 255});
    int low = 0;                                             // width used on the lower line
    if (a.unlocked) {
        const int tx = right - 10 * s, ty = card.y + 20 * s;
        SDL_SetRenderDrawColor(renderer_, kOn.r, kOn.g, kOn.b, 255);
        for (int i = 0; i < 9; ++i) {                        // down three, up six
            const SDL_Rect dot{tx + i * s, ty + (i < 3 ? i : 4 - i + 1) * s, s, 2 * s};
            SDL_RenderFillRect(renderer_, &dot);
        }
        low = 12 * s;
    } else if (!a.progress.empty()) {
        low = text_width(a.progress, s) + 2 * s;
        draw_label(a.progress, right - text_width(a.progress, s), card.y + 16 * s, s, line.selected ? kCream : kValue);
    }
    const int tx = icon.x + icon.w + 6 * s, cw = font::kCellW * s;
    draw_label(fit(a.title, (pill.x - tx - 3 * s) / cw), tx, card.y + 4 * s, s,
               a.unlocked ? mix(kGold, kCream, 0.5f) : kCream);
    const std::string about = a.description.substr(0, a.description.find('\n'));
    draw_label(fit(about, (right - low - tx - 3 * s) / cw), tx, card.y + 16 * s, s,
               line.selected ? SDL_Color{222, 230, 255, 255} : kDim);
}

void Sdl2Platform::draw_logo(const SDL_Rect& area, SDL_Color behind, int s) {
    static const std::string kName = "Moonlight Museum", kSub = "RECOMPILED", kVersion = "v" MMR_VERSION;
    const int name_w = text_width(kName, 2 * s) - 2 * s, moon = 15 * s;
    const int x = area.x + (area.w - name_w - 2 * moon - 8 * s) / 2, tx = x + 2 * moon + 8 * s, ty = area.y;
    draw_moon(x + moon, area.y + 17 * s, moon, behind);
    for (int i = 0; i < 3; ++i) {                        // stars around the moon
        static constexpr int kStar[3][3] = {{23, 8, 2}, {28, 17, 1}, {22, 24, 1}};
        const float tw = 0.5f + 0.5f * std::sin(float(SDL_GetTicks()) * 0.003f + float(i) * 2.1f);
        const int cx = x + kStar[i][0] * s, cy = area.y + kStar[i][1] * s, r = kStar[i][2] * s;
        SDL_SetRenderDrawColor(renderer_, 255, 246, 200, std::uint8_t(120 + 135 * tw));
        const SDL_Rect hbar{cx - r, cy, 2 * r + s, s}, vbar{cx, cy - r, s, 2 * r + s};
        SDL_RenderFillRect(renderer_, &hbar);
        SDL_RenderFillRect(renderer_, &vbar);
    }
    // The name from pale to deep gold, one pixel row of the font at a time.
    draw_text(kName, tx, ty + 2 * s, 2 * s, {0, 0, 16, 190});
    for (int row = 0; row < font::kCellH; ++row) {
        const SDL_Rect clip{area.x, ty + row * 2 * s, area.w, 2 * s};
        SDL_RenderSetClipRect(renderer_, &clip);
        draw_text(kName, tx, ty, 2 * s, mix({255, 246, 206, 255}, {226, 166, 66, 255}, float(row) / float(font::kCellH - 2)));
    }
    SDL_RenderSetClipRect(renderer_, nullptr);
    // Below it, spaced out between two lines, "RECOMPILED", and the version at the end.
    const int step = font::kCellW * s + 4 * s, sub_w = int(kSub.size()) * step - 5 * s, sy = ty + 24 * s;
    const int version_w = text_width(kVersion, s), sx = tx + (name_w - sub_w) / 2 - version_w / 2;
    for (std::size_t i = 0; i < kSub.size(); ++i)
        draw_label(std::string(1, kSub[i]), sx + int(i) * step, sy, s, mix(kGemColor, kCream, 0.25f));
    draw_label(kVersion, sx + sub_w + 8 * s, sy, s, kDim);
}

void Sdl2Platform::draw_keyboard(const SDL_Rect& area, const std::string& field, int s) {
    const auto& k = menu_.keyboard();
    const int kw = 20 * s, kh = 15 * s, gap = 2 * s;
    const int w = 10 * (kw + gap) - gap + 12 * s;
    const int h = 20 * s + int(k.rows.size()) * (kh + gap) + 8 * s;
    const SDL_Rect box{area.x + (area.w - w) / 2, area.y + (area.h - h) / 2, w, h};
    fill_round({box.x - s, box.y - s, box.w + 2 * s, box.h + 2 * s}, 7 * s, kGold, {120, 96, 160, 255});
    fill_round(box, 6 * s, {24, 24, 66, 255}, {12, 12, 40, 255});
    fill_round({box.x + 6 * s, box.y + 5 * s, box.w - 12 * s, 12 * s}, 3 * s, kField, kField);
    draw_text(fit(field, (box.w - 20 * s) / (font::kCellW * s)), box.x + 10 * s, box.y + 6 * s, s, kCream);
    static constexpr const char* kSpecial[4] = {"Shift", "Space", "Del", "Done"};
    for (int r = 0; r < int(k.rows.size()); ++r) {
        const std::string& keys = k.rows[std::size_t(r)];
        const int n = int(keys.size());
        const int key_w = (10 * (kw + gap) - gap - (n - 1) * gap) / n;
        for (int c = 0; c < n; ++c) {
            const SDL_Rect key{box.x + 6 * s + c * (key_w + gap), box.y + 21 * s + r * (kh + gap), key_w, kh};
            const bool sel = r == k.row && c == k.col;
            const bool special = r == int(k.rows.size()) - 1;
            const bool lit = special && c == 0 && k.shift;
            fill_round(key, 3 * s, sel ? mix(kGold, kCream, 0.3f) : lit ? kOn : SDL_Color{54, 58, 112, 255},
                       sel ? kGold : lit ? kOn : SDL_Color{38, 40, 86, 255});
            std::string t = special ? kSpecial[c] : std::string(1, keys[std::size_t(c)]);
            if (!special && k.shift) t[0] = char(std::toupper(static_cast<unsigned char>(t[0])));
            draw_text(t, key.x + (key.w - text_width(t, s)) / 2, key.y + (kh - 9 * s) / 2, s,
                      sel ? SDL_Color{30, 24, 8, 255} : kCream);
            menu_hits_.push_back({key, 2, r * 100 + c});
        }
    }
}

// The tabs, with the buttons that switch them on either side.
void Sdl2Platform::draw_tabs(const SDL_Rect& panel, int y, int s, bool narrow) {
    const auto tabs = menu_.tabs();
    const int tab_pad = (narrow ? 4 : 6) * s;            // narrow: the hints name the buttons
    int total = 0;
    for (const auto& t : tabs.names) total += text_width(t, s) + 2 * tab_pad + 3 * s;
    int tx = panel.x + (panel.w - total) / 2;
    auto shoulder = [&](bool right_side, int x) {
        const std::string t = !pad_mode_ ? (right_side ? "E" : "Q")
                                         : pad_button_name(right_side ? SDL_CONTROLLER_BUTTON_RIGHTSHOULDER
                                                                      : SDL_CONTROLLER_BUTTON_LEFTSHOULDER, pad_style(pad_));
        const int kw = draw_key_cap(t, 0, 0, s, false);
        draw_key_cap(t, right_side ? x : x - kw, y + s, s, true);
    };
    if (!narrow) shoulder(false, tx - 6 * s);
    for (int i = 0; i < int(tabs.names.size()); ++i) {
        const std::string& name = tabs.names[std::size_t(i)];
        const SDL_Rect r{tx, y, text_width(name, s) + 2 * tab_pad, 14 * s};
        if (i == tabs.active) fill_round(r, 7 * s, kCapTop, kCapBottom);
        draw_label(name, r.x + tab_pad, r.y + 2 * s, s, i == tabs.active ? kCream : kDim);
        menu_hits_.push_back({r, 1, i});
        tx += r.w + 3 * s;
    }
    if (!narrow) shoulder(true, tx + 3 * s);
}

// The buttons that do something now, in the middle of the panel.
void Sdl2Platform::draw_hints(const SDL_Rect& panel, int y, int s) {
    const auto hints = menu_.hints(settings_);
    int width = 0;
    for (const auto& [hint, label] : hints) width += draw_hint(hint, label, 0, 0, s, false);
    int x = panel.x + (panel.w - width) / 2;
    for (const auto& [hint, label] : hints) x += draw_hint(hint, label, x, y, s, true);
}

// The Look page: a bar with one setting at a time, so the game shows what the setting does, in its
// real size and colours.  At the top, where stages have sky: Klonoa and the hearts are further down.
void Sdl2Platform::draw_look_bar(int w, int cols, int s) {
    const bool narrow = cols < 54;
    constexpr int kPad = 6, kTabs = 18, kRow = 16, kText = font::kCellH + 1, kButtons = 14;
    const int text_rows = narrow ? 2 : 1;
    const int pw = cols * font::kCellW * s, ph = (2 * kPad + kTabs + kRow + 2 + text_rows * kText + 3 + kButtons) * s;
    const SDL_Rect panel{(w - pw) / 2, 4 * s, pw, ph};
    const int radius = 8 * s, x = panel.x + 9 * s, width = pw - 18 * s;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    fill_round({panel.x - s, panel.y - s, pw + 2 * s, ph + 2 * s}, radius + s, kGold, {112, 88, 168, 255});
    draw_night(panel, radius, 18, s);
    int y = panel.y + kPad * s;
    draw_tabs(panel, y, s, narrow);
    y += kTabs * s;

    // The setting, and which one of them it is, with arrows to the others.
    int at = 0, count = 0;
    Menu::Line now;
    for (const auto& line : menu_.lines(settings_)) {
        if (line.kind == Menu::Kind::Header || line.kind == Menu::Kind::Info) continue;
        ++count;
        if (line.selected) { now = line; at = count; }
    }
    const std::string place = std::to_string(at) + "/" + std::to_string(count);
    const int place_w = text_width(place, s), arrows_w = place_w + 26 * s;
    const SDL_Rect row{x, y, width - arrows_w, kRow * s};
    draw_menu_line(now, row, s);
    menu_hits_.push_back({row, 0, now.index});
    int ax = x + width - arrows_w + 3 * s;
    for (const int dir : {-1, 1}) {
        const SDL_Rect button{ax, y, 12 * s, kRow * s};
        const int cx = ax + 6 * s, cy = y + kRow * s / 2;
        SDL_SetRenderDrawColor(renderer_, kGold.r, kGold.g, kGold.b, 230);
        for (int k = 0; k < 4 * s; ++k) SDL_RenderDrawLine(renderer_, cx - k, cy + dir * (2 * s - k), cx + k, cy + dir * (2 * s - k));
        menu_hits_.push_back({button, 3, dir});
        ax += 12 * s;
        if (dir < 0) {
            draw_label(place, ax, cy - 5 * s, s, kValue);
            ax += place_w;
        }
    }
    y += (kRow + 2) * s;

    const std::string note = menu_.note(settings_);
    auto text = wrap(note.empty() ? menu_.help(settings_) : note, width / (font::kCellW * s));
    if (int(text.size()) > text_rows) text.resize(std::size_t(text_rows));
    for (std::size_t i = 0; i < text.size(); ++i)
        draw_label(text[i], x, y + int(i) * kText * s, s, note.empty() ? SDL_Color{176, 178, 216, 255} : kGold);
    y += (text_rows * kText + 3) * s;
    draw_hints(panel, y, s);
}

void Sdl2Platform::draw_menu(int w, int h) {
    menu_hits_.clear();
    const auto lines = menu_.lines(settings_);
    const bool has_tabs = !menu_.tabs().names.empty();
    const bool keyboard = menu_.keyboard().shown;
    const bool main_page = menu_.page() == Menu::Page::Main;
    const bool progress = menu_.page() == Menu::Page::AchievementList && !menu_.achievement_info().list.empty();
    // In font pixels.  The footer is a quiet line about the selected item (room for two, on the
    // achievement list three) and the buttons.  The size is the same on every page: as for a page with tabs and eight rows.  Upright
    // windows get a narrower panel if that allows a bigger one.
    constexpr int kTabs = 20, kRow = 15, kCard = 30, kPad = 9, kWide = 54, kNarrow = 46;
    auto size_for = [&](int cols) {
        return std::max(1, std::min(w / (font::kCellW * (cols + 2)), h / (30 + kTabs + 50 + 2 * kPad + 8 * kRow + 6)));
    };
    const bool narrow = size_for(kNarrow) > size_for(kWide);
    const int kCols = narrow ? kNarrow : kWide, kAbout = progress ? 39 : 27, kFooter = kAbout + 23;
    const int s = size_for(kCols);
    if (menu_.page() == Menu::Page::Look) {
        draw_look_bar(w, kCols, (3 * s + 3) / 4);
        return;
    }
    const int kTitle = main_page ? 45 : 30;
    const int above = has_tabs || progress ? kTabs : 0;
    const int fixed = kTitle + above + kFooter + 2 * kPad;
    const int n = int(lines.size());
    auto height = [&](int i) { return lines[std::size_t(i)].kind == Menu::Kind::Achievement ? kCard : kRow; };
    int total_h = 0;
    for (int i = 0; i < n; ++i) total_h += height(i);
    const int room = std::clamp((h / s - fixed - 6) / kRow, 4, 12) * kRow;
    // Tabbed pages are all as tall, so the window stays put while switching.
    const int list_h = std::max(has_tabs ? std::min(room, 10 * kRow) : std::min(total_h, room), keyboard ? 112 : 0);
    const int pw = kCols * font::kCellW * s, ph = (fixed + list_h) * s;
    const SDL_Rect panel{(w - pw) / 2, (h - ph) / 2, pw, ph};
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 4, 4, 18, 150);
    const SDL_Rect all{0, 0, w, h};
    SDL_RenderFillRect(renderer_, &all);
    const int radius = 8 * s;
    fill_round({panel.x + 3 * s, panel.y + 5 * s, pw, ph}, radius, {0, 0, 0, 90}, {0, 0, 0, 120});
    fill_round({panel.x - s, panel.y - s, pw + 2 * s, ph + 2 * s}, radius + s, kGold, {112, 88, 168, 255});
    draw_night(panel, radius, 46, s);

    // Title with the moon.
    const int hx = panel.x + kPad * s, hy = panel.y + kPad * s;
    const int moon_y = hy + 9 * s;
    if (main_page) {
        draw_logo({hx, hy + 2 * s, pw - 2 * kPad * s, kTitle * s}, mix(kNightTop, kNightBottom, float(hy + 14 * s - panel.y) / float(ph)), s);
    } else {
        draw_moon(hx + 9 * s, moon_y, 8 * s, mix(kNightTop, kNightBottom, float(moon_y - panel.y) / float(ph)));
        draw_label(menu_.title(), hx + 24 * s, hy + s, 2 * s, kGold);
    }
    int y = panel.y + (kPad + kTitle) * s;
    SDL_SetRenderDrawColor(renderer_, kGold.r, kGold.g, kGold.b, 80);
    SDL_RenderDrawLine(renderer_, hx, y - 5 * s, panel.x + pw - kPad * s, y - 5 * s);

    if (has_tabs) {
        draw_tabs(panel, y, s, narrow);
        y += kTabs * s;
    }

    // The achievement list: how much of the set is done.
    if (progress) {
        const auto& set = menu_.achievement_info().list;
        unsigned have = 0, points = 0, all_points = 0;
        for (const auto& a : set) {
            have += a.unlocked;
            all_points += a.points;
            if (a.unlocked) points += a.points;
        }
        const std::string count = std::to_string(have) + " of " + std::to_string(set.size());
        const std::string sum = std::to_string(points) + " / " + std::to_string(all_points) + " points";
        draw_label(count, hx + 2 * s, y + 2 * s, s, kCream);
        draw_label(sum, panel.x + pw - (kPad + 2) * s - text_width(sum, s), y + 2 * s, s, kValue);
        const int bx = hx + 10 * s + text_width(count, s), bw = panel.x + pw - (kPad + 10) * s - text_width(sum, s) - bx;
        fill_round({bx, y + 3 * s, bw, 7 * s}, 3 * s, {16, 16, 44, 255}, {26, 26, 60, 255});
        const int done = int(std::int64_t(bw) * have / int(set.size()));
        if (done > 0) fill_round({bx, y + 3 * s, std::max(done, 7 * s), 7 * s}, 3 * s, mix(kGold, kCream, 0.4f), kGold);
        y += kTabs * s;
    }

    // The items, scrolled around the cursor.
    const SDL_Rect list{panel.x + kPad * s, y, pw - 2 * kPad * s, list_h * s};
    int at = 0;
    for (int i = 0; i < n; ++i)
        if (lines[std::size_t(i)].selected) at = i;
    int before = 0, left = total_h;                     // heights above the cursor's row, from `first` on
    for (int i = 0; i < at; ++i) before += height(i);
    int first = 0;
    while (first < at && left > list_h && before + height(at) / 2 > list_h / 2) {
        before -= height(first);
        left -= height(first);
        ++first;
    }
    if (first > 0 && left < list_h && left + height(first - 1) <= list_h) --first;
    int last = first;
    bool cut = false;                                    // the last row is only partly visible
    SDL_RenderSetClipRect(renderer_, &list);
    for (int top = 0; last < n && top < list_h; ++last) {
        const auto& line = lines[std::size_t(last)];
        const SDL_Rect row{list.x, list.y + top * s, list.w, height(last) * s};
        cut = top + height(last) > list_h;
        if (line.achievement) draw_achievement(line, row, s);
        else draw_menu_line(line, row, s);
        if (line.kind != Menu::Kind::Header && line.kind != Menu::Kind::Info) menu_hits_.push_back({row, 0, line.index});
        top += height(last);
    }
    SDL_RenderSetClipRect(renderer_, nullptr);
    auto arrow = [&](int ay, int dir) {                 // more above / below
        const int ax = list.x + list.w - 3 * s;
        SDL_SetRenderDrawColor(renderer_, kGold.r, kGold.g, kGold.b, 200);
        for (int k = 0; k < 3 * s; ++k) SDL_RenderDrawLine(renderer_, ax - k, ay + dir * (3 * s - 1 - k), ax + k, ay + dir * (3 * s - 1 - k));
    };
    if (first > 0) arrow(list.y, -1);
    if (cut || last < n) arrow(list.y + list_h * s - s, 1);

    // Footer: what the selected item does, a note, the buttons.
    const int fy = panel.y + ph - (kPad + kFooter) * s + 4 * s;
    SDL_SetRenderDrawColor(renderer_, kGold.r, kGold.g, kGold.b, 80);
    SDL_RenderDrawLine(renderer_, hx, fy, panel.x + pw - kPad * s, fy);
    const int chars = (pw - 2 * kPad * s) / (font::kCellW * s);
    const std::string note = menu_.note(settings_);
    auto text = wrap(menu_.help(settings_), chars);
    const std::size_t most = (progress ? 3u : 2u) - (note.empty() ? 0u : 1u);
    if (text.size() > most) text.resize(most);
    int ay = fy + 5 * s;
    for (const auto& line : text) {
        draw_label(line, hx, ay, s, {176, 178, 216, 255});
        ay += (font::kCellH + 1) * s;
    }
    if (!note.empty()) draw_label(fit(note, chars), hx, ay, s, kGold);
    draw_hints(panel, fy + (kAbout + 6) * s, s);

    if (keyboard) {
        std::string field;
        for (const auto& l : lines)
            if (l.selected) field = l.label + ": " + l.value;
        draw_keyboard(list, field, s);
    }
}

void Sdl2Platform::draw_background(const SDL_Rect& picture, const std::vector<std::uint32_t>& src, int sw, int sh) {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    if (picture.x <= 0 && picture.y <= 0) return;           // the picture fills the window
    struct Dim {                                            // the brightness goes over all of them
        Sdl2Platform& p;
        SDL_Rect all;
        ~Dim() {
            const int light = p.settings_.background_light;
            if (light >= 100 || p.settings_.background == Background::Black) return;
            SDL_SetRenderDrawBlendMode(p.renderer_, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(p.renderer_, 0, 0, 0, std::uint8_t(255 - std::clamp(light, 0, 100) * 255 / 100));
            SDL_RenderFillRect(p.renderer_, &all);
        }
    } dim{*this, {0, 0, w, h}};
    if (background_moves(settings_.background)) {
        if (!backdrop_) backdrop_.emplace();
        // Its own clock: it stands still when the player likes it so, and goes on from there.
        const std::uint32_t now = SDL_GetTicks();
        if (settings_.background_motion && backdrop_ticks_) backdrop_clock_ += double(std::min(now - backdrop_ticks_, 100u)) / 1000;
        backdrop_ticks_ = now;
        backdrop_->draw(renderer_, settings_.background, picture, backdrop_clock_);
        return;
    }
    SDL_Texture* tex = nullptr;
    int tw = 0, th = 0;
    if (settings_.background == Background::Blur && sw > 0 && sh > 0) {
        // A tiny copy of the picture, stretched with linear filtering, reads as a blur.
        constexpr int kBlock = 8;
        const int bw = std::max(1, picture_width() / kBlock), bh = std::max(1, picture_height() / kBlock);
        if (!bg_small_) {
            bg_small_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 64, 64);
            SDL_SetTextureScaleMode(bg_small_, SDL_ScaleModeLinear);
        }
        std::vector<std::uint32_t> small(std::size_t(bw * bh));
        const int fx = sw / bw, fy = sh / bh;
        for (int y = 0; y < bh; ++y)
            for (int x = 0; x < bw; ++x) {
                std::uint32_t r = 0, g = 0, b = 0, n = 0;
                for (int yy = y * fy; yy < (y + 1) * fy; yy += std::max(1, fy / 4))
                    for (int xx = x * fx; xx < (x + 1) * fx; xx += std::max(1, fx / 4)) {
                        const std::uint32_t c = src[std::size_t(yy) * std::size_t(sw) + std::size_t(xx)];
                        r += c >> 16 & 0xFF; g += c >> 8 & 0xFF; b += c & 0xFF; ++n;
                    }
                small[std::size_t(y * bw + x)] = 0xFF000000u | (r / n) << 16 | (g / n) << 8 | (b / n);
            }
        const SDL_Rect area{0, 0, bw, bh};
        SDL_UpdateTexture(bg_small_, &area, small.data(), bw * 4);
        tex = bg_small_;
        tw = bw;
        th = bh;
        SDL_SetTextureColorMod(bg_small_, 110, 110, 110);
        const double s = std::max(double(w) / bw, double(h) / bh);
        const SDL_Rect dst{int((w - bw * s) / 2), int((h - bh * s) / 2), int(bw * s), int(bh * s)};
        SDL_RenderCopy(renderer_, tex, &area, &dst);
        return;
    }
    if (settings_.background == Background::Image && !settings_.background_image.empty()) {
        if (bg_image_path_ != settings_.background_image) {
            bg_image_path_ = settings_.background_image;
            if (bg_image_) SDL_DestroyTexture(bg_image_);
            bg_image_ = nullptr;
            if (SDL_Surface* surface = SDL_LoadBMP(bg_image_path_.c_str())) {
                bg_image_ = SDL_CreateTextureFromSurface(renderer_, surface);
                SDL_FreeSurface(surface);
            } else {
                std::fprintf(stderr, "Background image: %s\n", SDL_GetError());
            }
        }
        if (!bg_image_) return;
        SDL_QueryTexture(bg_image_, nullptr, nullptr, &tw, &th);
        const double s = std::max(double(w) / tw, double(h) / th);
        const SDL_Rect dst{int((w - tw * s) / 2), int((h - th * s) / 2), int(tw * s), int(th * s)};
        SDL_RenderCopy(renderer_, bg_image_, nullptr, &dst);
    }
}

void Sdl2Platform::show() {
    const SDL_Rect picture = picture_rect();
    const int pw = picture_width(), ph = picture_height();
    const std::vector<std::uint32_t>* src = &filtered_;
    int sw = pw, sh = ph;
    if (showing_debug_) {
        ensure_texture(pw, ph);
        filtered_.assign(pixels_.begin(), pixels_.begin() + std::ptrdiff_t(pw * ph));
    } else {
        // The grid and most shaders need several screen pixels per LCD pixel; otherwise one is
        // enough.  Smoothing needs at least two.
        const Shader shader = Shader(std::clamp(settings_.shader, 0, kShaderCount - 1));
        const bool detail = settings_.grid > 0 || shader_needs_scale(shader);
        int k = detail ? std::clamp((picture.h + ph / 2) / std::max(ph, 1), 1, 8) : 1;
        k = std::max(std::min(k, shader_max_scale(shader)), shader_min_scale(shader));
        filter_.process(shades_.data(), lcd_w_, lcd_h_, upright_, k,
                        {settings_.palette, settings_.grid, settings_.ghosting, shader, settings_.shader_strength,
                         SDL_GetTicks() / 1000.0},
                        filtered_);
        sw = pw * k;
        sh = ph * k;
        ensure_texture(sw, sh);
        SDL_SetTextureScaleMode(texture_, shader_blends(shader) ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
    }
    SDL_UpdateTexture(texture_, nullptr, src->data(), sw * 4);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    draw_background(picture, *src, sw, sh);
    SDL_RenderCopy(renderer_, texture_, nullptr, &picture);
    {
        int w = 0, h = 0;
        SDL_GetRendererOutputSize(renderer_, &w, &h);
        touch_.layout(w, h, picture.y + picture.h, settings_.touch_size);
    }
    draw_overlay(picture);
    if (touch_mode_) draw_touch();
    if (!screenshot_.empty()) {
        int w = 0, h = 0;
        SDL_GetRendererOutputSize(renderer_, &w, &h);
        if (SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888)) {
            SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
            SDL_SaveBMP(s, screenshot_.c_str());
            SDL_FreeSurface(s);
        }
        screenshot_.clear();
    }
    SDL_RenderPresent(renderer_);
}

void Sdl2Platform::redraw() { show(); }

bool Sdl2Platform::screenshot(const std::string& path) {
    screenshot_ = path;
    return true;
}

void Sdl2Platform::present(const LcdFrame& frame) {
    shades_.assign(frame.begin(), frame.end());
    if (lcd_w_ != kLcdWidth || lcd_h_ != kLcdHeight) filter_.reset();
    lcd_w_ = kLcdWidth;
    lcd_h_ = kLcdHeight;
    showing_debug_ = false;
    show();
}

void Sdl2Platform::present_wide(const std::vector<std::uint8_t>& shades, int width, int height) {
    shades_ = shades;
    if (lcd_w_ != width || lcd_h_ != height) filter_.reset();
    lcd_w_ = width;
    lcd_h_ = height;
    showing_debug_ = false;
    show();
}

int Sdl2Platform::wide_margin() const {
    if (settings_.scale == ScaleMode::Stretch) return 0;
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    if (w <= 0 || h <= 0) return 0;
    // The picture's height in LCD pixels stays; its width grows to the window's.
    const int tall = upright_ ? kLcdWidth : kLcdHeight, across = upright_ ? kLcdHeight : kLcdWidth;
    double columns = double(tall) * w / h;
    if (settings_.scale == ScaleMode::Integer) columns = double(w / std::max(1, h / tall));
    return std::clamp(int(columns - across) / 2, 0, 160);
}

void Sdl2Platform::present_debug(const GameSession& game) {
    lcd_w_ = kLcdWidth;
    lcd_h_ = kLcdHeight;
    static constexpr std::uint32_t kClass[4] = {0xFF1A1A2E, 0xFF8B5E3C, 0xFFCC4400, 0xFF660000};
    for (int y = 0; y < kLcdHeight; ++y)
        for (int x = 0; x < kLcdWidth; ++x) {
            int px, py;
            game.room_pixel(x, y, px, py);
            std::uint32_t c = kClass[game.collision().tile(px >> 3, py >> 3) & 3];
            if ((px & 7) == 0 || (py & 7) == 0) c = (c >> 1 & 0x7F7F7F) | 0xFF000000u;
            pixels_[at(x, y)] = c;
        }
    showing_debug_ = true;
    const auto ram = game.ram();
    auto word = [&](unsigned a) { return ram[a] | ram[a + 1] << 8; };
    for (unsigned s = fmt::kFirstSlot; s <= fmt::kLastSlot; s += 0x20) {
        if (ram[s] == 0 || (ram[s + 1] & 8)) continue;
        int x0, y0;
        game.lcd_pixel(word(s + 2) >> 4, word(s + 4) >> 4, x0, y0);
        const bool player = s == fmt::kPlayerSlot;
        const int r = player ? 12 : 8;
        for (int y = y0 - r; y <= y0 + r; ++y)
            for (int x = x0 - r; x <= x0 + r; ++x) {
                const bool edge = x == x0 - r || x == x0 + r || y == y0 - r || y == y0 + r;
                if (edge && x >= 0 && y >= 0 && x < kLcdWidth && y < kLcdHeight)
                    pixels_[at(x, y)] = player ? 0xFF00FFFF : 0xFFFFFF00;
            }
    }
    show();
}

// ------------------------------------------------------------------ audio --

void Sdl2Platform::queue_audio(std::span<const std::int16_t> samples) {
    if (!audio_) return;
    SDL_LockAudioDevice(audio_);
    for (const std::int16_t s : samples) {
        if (ring_count_ == ring_.size()) break;
        ring_[(ring_read_ + ring_count_++) % ring_.size()] = s;
    }
    SDL_UnlockAudioDevice(audio_);
}

std::size_t Sdl2Platform::queued_audio() {
    if (!audio_) return 0;
    SDL_LockAudioDevice(audio_);
    const std::size_t n = ring_count_ / 2;
    SDL_UnlockAudioDevice(audio_);
    return n;
}

void Sdl2Platform::audio_callback(void* self_ptr, std::uint8_t* stream, int bytes) {
    auto& self = *static_cast<Sdl2Platform*>(self_ptr);
    auto* out = reinterpret_cast<std::int16_t*>(stream);
    const int samples = bytes / 2;
    if (!self.primed_ && self.ring_count_ >= self.prime_) self.primed_ = true;
    bool dry = false;
    for (int i = 0; i < samples; ++i) {
        if (self.primed_ && self.ring_count_ > 0) {
            self.last_[i & 1] = self.ring_[self.ring_read_];
            self.ring_read_ = (self.ring_read_ + 1) % self.ring_.size();
            --self.ring_count_;
        } else if (self.primed_) {
            dry = true;
        }
        out[i] = self.last_[i & 1];
    }
    // Running dry repeats the last sample for the rest of the callback; playback stays primed so a
    // late frame costs a few milliseconds, not a refill of the whole buffer.
    if (dry) ++self.underruns_;
}

}  // namespace mmr
