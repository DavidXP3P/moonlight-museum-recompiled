#include "backdrop.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>

namespace mmr {

namespace {
constexpr SDL_Color kWhite{255, 255, 255, 255};
constexpr double kTurn = 2 * std::numbers::pi;
float wrap(double v, double n) { return float(v - std::floor(v / n) * n); }
float ramp(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}
}  // namespace

// ------------------------------------------------------------------ pictures --

Backdrop::Work Backdrop::make(Background kind, int w, int h) {
    Work k{kind, w, h, {}};
    auto& m = k.made;
    // Always in the window's shape, or patterns would be stretched.  Half its size is enough for soft skies.
    const bool wall = kind == Background::Museum;
    const double shrink = wall ? std::min({1.0, 4096.0 / w, 1440.0 / h}) : std::min({0.5, 2560.0 / w, 1200.0 / h});
    const int sw = std::max(16, int(w * shrink)), sh = std::max(16, int(h * shrink));
    switch (kind) {
        case Background::Stars: m[kSky] = art::night_sky(sw, sh); break;
        case Background::Stones: m[kSky] = art::stone_deep(sw, sh); break;
        case Background::Clouds: m[kSky] = art::cloud_sky(sw, sh); break;
        case Background::Sea: m[kSky] = art::sea(sw, sh); break;
        default: m[kSky] = art::museum_wall(sw, sh); break;
    }
    m[kDot] = art::dot(16);
    m[kSparkle] = art::sparkle(64);
    m[kGlow] = art::glow(256);
    m[kStreak] = art::streak(256, 16);
    m[kEdge] = art::edge(32);
    if (kind != Background::Stones) m[kMoon] = art::moon(384);
    if (kind == Background::Stones || kind == Background::Museum) {
        auto s = art::stone(160);
        m[kBody2] = art::half(s.body); m[kLight2] = art::half(s.light);
        m[kBody3] = art::half(m[kBody2]); m[kLight3] = art::half(m[kLight2]);
        m[kBody] = std::move(s.body); m[kLight] = std::move(s.light);
    }
    if (kind == Background::Clouds)
        for (int i = 0; i < 3; ++i) m[std::size_t(kCloud1 + i)] = art::clouds(1024, 320, std::uint32_t(7 + i * 5));
    return k;
}

void Backdrop::clear() {
    for (auto& t : tex_) {
        if (t) SDL_DestroyTexture(t);
        t = nullptr;
    }
    if (still_) SDL_DestroyTexture(still_);
    still_ = nullptr;
}

void Backdrop::draw(SDL_Renderer* renderer, Background kind, const SDL_Rect& picture, double seconds) {
    if (renderer_ != renderer) {
        renderer_ = renderer;
        SDL_RendererInfo info{};
        software_ = SDL_GetRendererInfo(renderer, &info) == 0 && (info.flags & SDL_RENDERER_SOFTWARE);
    }
    picture_ = picture;
    SDL_GetRendererOutputSize(renderer, &w_, &h_);
    if (w_ <= 0 || h_ <= 0) return;
    u_ = float(h_) / 1080.f;
    const std::uint32_t now = SDL_GetTicks();
    if (work_.valid() && work_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        Work k = work_.get();
        if (k.kind == kind) {
            const bool first = kind_ != kind || !tex_[kSky];
            clear();
            for (std::size_t i = 0; i < kSprites; ++i) {
                const auto& p = k.made[i];
                if (p.px.empty()) continue;
                tex_[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, p.w, p.h);
                if (!tex_[i]) continue;
                SDL_UpdateTexture(tex_[i], nullptr, p.px.data(), p.w * 4);
                SDL_SetTextureScaleMode(tex_[i], SDL_ScaleModeLinear);
                size_[i] = {p.w, p.h};
            }
            kind_ = kind;
            made_w_ = k.w;
            made_h_ = k.h;
            if (first) shown_ = now;
        }
    }
    if (w_ != want_w_ || h_ != want_h_) {
        want_w_ = w_;
        want_h_ = h_;
        resized_ = now;
    }
    // Made anew for another background, and once a window being resized has come to rest.
    const bool stale = kind_ != kind || !tex_[kSky], other_size = made_w_ != w_ || made_h_ != h_;
    if (!work_.valid() && (stale || (other_size && now - resized_ > 300)))
        work_ = std::async(std::launch::async, &Backdrop::make, kind, w_, h_);
    if (stale) return;                                       // black until it is there

    const SDL_Rect all{0, 0, w_, h_};
    if (software_) {
        int sw = 0, sh = 0;
        if (still_) SDL_QueryTexture(still_, nullptr, nullptr, &sw, &sh);
        if (sw != w_ || sh != h_ || !SDL_RectEquals(&still_for_, &picture)) {
            if (still_) SDL_DestroyTexture(still_);
            still_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w_, h_);
            still_for_ = picture;
            if (still_ && SDL_SetRenderTarget(renderer, still_) == 0) {
                paint(seconds);
                SDL_SetRenderTarget(renderer, nullptr);
                SDL_SetTextureBlendMode(still_, SDL_BLENDMODE_NONE);
            }
        }
        if (still_) SDL_RenderCopy(renderer, still_, nullptr, &all);
        return;
    }
    paint(seconds);
    if (const std::uint32_t age = now - shown_; age < 700) {   // comes in softly
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, std::uint8_t(255 - age * 255 / 700));
        SDL_RenderFillRect(renderer, &all);
    }
}

void Backdrop::paint(double t) {
    SDL_SetTextureBlendMode(tex_[kSky], SDL_BLENDMODE_NONE);
    SDL_RenderCopy(renderer_, tex_[kSky], nullptr, nullptr);
    switch (kind_) {
        case Background::Stars: draw_stars(t); break;
        case Background::Stones: draw_stones(t); break;
        case Background::Clouds: draw_clouds(t); break;
        case Background::Sea: draw_sea(t); break;
        default: draw_museum(t); break;
    }
    if (kind_ != Background::Museum) shadow(picture_, int(46 * u_), 0.62f);
}

// ------------------------------------------------------------------- helpers --

void Backdrop::sprite(Sprite s, float x, float y, float w, float h, SDL_Color tint, float alpha, bool add, double angle) {
    SDL_Texture* t = tex_[s];
    if (!t || alpha <= 0) return;
    SDL_SetTextureBlendMode(t, add ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
    SDL_SetTextureColorMod(t, tint.r, tint.g, tint.b);
    SDL_SetTextureAlphaMod(t, std::uint8_t(std::min(alpha, 1.f) * 255));
    const SDL_FRect r{x - w / 2, y - h / 2, w, h};
    SDL_RenderCopyExF(renderer_, t, nullptr, &r, angle, nullptr, SDL_FLIP_NONE);
}

void Backdrop::stone_at(float x, float y, float height, double turn, SDL_Color tint, float alpha, double lean) {
    const int level = height > 90 ? 0 : height > 45 ? 1 : 2;
    const double step = wrap(turn, 1) * art::kStoneTurns;         // `turn` in sixths of a turn
    const int first = int(step) % art::kStoneTurns;
    const float t = float(step - std::floor(step));
    const SDL_FRect to{x - height / 2, y - height / 2, height, height};
    for (int layer = 0; layer < 2; ++layer) {
        const Sprite s = Sprite((layer ? kLight : kBody) + level);
        SDL_Texture* tex = tex_[s];
        if (!tex) return;
        const int cell = size_[s].x / 8;
        SDL_SetTextureBlendMode(tex, layer ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
        if (layer) SDL_SetTextureColorMod(tex, 255, 255, 255);
        else SDL_SetTextureColorMod(tex, tint.r, tint.g, tint.b);
        for (int k = 0; k < 2; ++k) {                              // one step fades into the next
            const int f = (first + k) % art::kStoneTurns;
            const float a = layer ? alpha * (k ? t : 1 - t) : (k ? alpha * t : alpha);
            const SDL_Rect from{f % 8 * cell, f / 8 * cell, cell, cell};
            SDL_SetTextureAlphaMod(tex, std::uint8_t(std::clamp(a, 0.f, 1.f) * 255));
            SDL_RenderCopyExF(renderer_, tex, &from, &to, lean, nullptr, SDL_FLIP_NONE);
        }
    }
}

void Backdrop::moon_at(float x, float y, float size, float alpha) {
    sprite(kGlow, x, y, size * 3.4f, size * 3.4f, {255, 214, 130, 255}, 0.16f * alpha, true);
    sprite(kMoon, x, y, size, size, kWhite, 0.92f * alpha);
}

std::vector<SDL_FRect> Backdrop::free_areas() const {
    std::vector<SDL_FRect> out;
    const float w = float(w_), h = float(h_);
    const float right = float(picture_.x + picture_.w), below = float(picture_.y + picture_.h);
    if (picture_.x > 4) out.push_back({0, 0, float(picture_.x), h});
    if (w - right > 4) out.push_back({right, 0, w - right, h});
    if (picture_.y > 4) out.push_back({0, 0, w, float(picture_.y)});
    if (h - below > 4) out.push_back({0, below, w, h - below});
    return out;
}

// The moon's size in a strip this wide: half of it, more where it is narrow (16:9).
float Backdrop::moon_size(float room, float most) const { return std::min(std::max(room * 0.5f, std::min(room * 0.76f, 105 * u_)), most * u_); }

bool Backdrop::hidden(float x, float y, float r) const {
    return x - r >= float(picture_.x) && x + r <= float(picture_.x + picture_.w) && y - r >= float(picture_.y) &&
           y + r <= float(picture_.y + picture_.h);
}

// A soft shadow outside a rectangle: strips along its sides, a quarter of a round one at each corner.
void Backdrop::shadow(const SDL_Rect& r, int size, float strength) {
    if (!tex_[kEdge] || !tex_[kGlow] || size < 2) return;
    SDL_Texture* e = tex_[kEdge];
    SDL_SetTextureBlendMode(e, SDL_BLENDMODE_BLEND);
    SDL_SetTextureColorMod(e, 0, 0, 0);
    SDL_SetTextureAlphaMod(e, std::uint8_t(strength * 255));
    const SDL_Rect right{r.x + r.w, r.y, size, r.h}, left{r.x - size, r.y, size, r.h};
    SDL_RenderCopy(renderer_, e, nullptr, &right);
    SDL_RenderCopyEx(renderer_, e, nullptr, &left, 0, nullptr, SDL_FLIP_HORIZONTAL);
    if (r.y > 0 || r.y + r.h < h_) {
        // The strips turned about their middle.
        const SDL_Rect below{r.x + r.w / 2 - size / 2, r.y + r.h + size / 2 - r.w / 2, size, r.w};
        const SDL_Rect above{r.x + r.w / 2 - size / 2, r.y - size / 2 - r.w / 2, size, r.w};
        SDL_RenderCopyEx(renderer_, e, nullptr, &below, 90, nullptr, SDL_FLIP_NONE);
        SDL_RenderCopyEx(renderer_, e, nullptr, &above, -90, nullptr, SDL_FLIP_NONE);
        SDL_Texture* g = tex_[kGlow];
        SDL_SetTextureBlendMode(g, SDL_BLENDMODE_BLEND);
        SDL_SetTextureColorMod(g, 0, 0, 0);
        SDL_SetTextureAlphaMod(g, std::uint8_t(strength * 255));
        const int half = size_[kGlow].x / 2;
        for (int c = 0; c < 4; ++c) {
            const SDL_Rect from{c & 1 ? half : 0, c & 2 ? half : 0, half, half};
            const SDL_Rect to{c & 1 ? r.x + r.w : r.x - size, c & 2 ? r.y + r.h : r.y - size, size, size};
            SDL_RenderCopy(renderer_, g, &from, &to);
        }
    }
}

// Three depths of twinkling stars, the near ones faster; `per_area` in a square of the window's height.
void Backdrop::stars(double t, int per_area, float lowest) {
    const float w = float(w_), h = float(h_);
    const int count = int(float(per_area) * w / h * lowest);
    for (int i = 0; i < count; ++i) {
        const auto id = std::uint32_t(i);
        const int depth = i % 10 < 6 ? 0 : i % 10 < 9 ? 1 : 2;
        static constexpr float kSpeed[3] = {0.8f, 1.6f, 3.0f}, kSize[3] = {5, 7, 10}, kBright[3] = {0.38f, 0.55f, 0.75f};
        const float x = wrap(art::chance(id, 0) * w - t * kSpeed[depth] * u_, w), fy = art::chance(id, 1), y = fy * h * lowest;
        if (hidden(x, y, 14 * u_)) continue;
        const float blink = 0.72f + 0.28f * float(std::sin(t * (0.5 + art::chance(id, 2)) + art::chance(id, 3) * kTurn));
        const float low = lowest < 1 ? 1 - 0.8f * fy : 1;
        const float cool = art::chance(id, 4);
        const SDL_Color tint = cool < 0.6f ? SDL_Color{226, 228, 255, 255} : cool < 0.85f ? SDL_Color{255, 240, 208, 255} : SDL_Color{190, 210, 255, 255};
        const float size = std::max(3.f, kSize[depth] * u_ * (0.7f + 0.6f * art::chance(id, 5)));
        sprite(kDot, x, y, size, size, tint, kBright[depth] * blink * low);
        if (depth == 2 && i % 40 == 9) {
            const float s = (20 + 14 * art::chance(id, 6)) * u_ * (0.85f + 0.2f * blink);
            sprite(kSparkle, x, y, s, s, kWhite, (0.35f + 0.45f * blink) * low);
        }
    }
}

// --------------------------------------------------------------- backgrounds --

void Backdrop::draw_stars(double t) {
    stars(t, 190, 1);
    const auto areas = free_areas();
    for (const auto& a : areas) {                            // the moon, in the last area with room for it
        const float size = moon_size(std::min(a.w, a.h), 210);
        if (&a != &areas[std::min<std::size_t>(1, areas.size() - 1)] || size < 40 * u_) continue;
        moon_at(a.x + a.w * 0.54f, a.y + std::max(size * 0.8f, a.h * 0.2f), size, 0.85f);
    }
    // Now and then a shooting star.
    if (areas.empty()) return;
    const auto n = std::uint32_t(std::floor(t / 13));
    const float age = wrap(t, 13) - 3 - 6 * art::chance(n, 20);
    if (age > 0 && age < 1.1f) {
        const auto& a = areas[std::size_t(art::chance(n, 21) * 0.999f * float(areas.size()))];
        const float go = age * 520 * u_, angle = 24 + 18 * art::chance(n, 22);
        const float c = std::cos(angle * float(kTurn) / 360), s = std::sin(angle * float(kTurn) / 360);
        const float x = a.x + a.w * (0.05f + 0.35f * art::chance(n, 23)) + go * c, y = a.y + a.h * (0.05f + 0.4f * art::chance(n, 24)) + go * s;
        sprite(kStreak, x, y, 190 * u_, 5 * u_, kWhite, 0.75f * std::sin(age / 1.1f * float(kTurn) / 2), false, angle);
    }
}

void Backdrop::draw_stones(double t) {
    const auto areas = free_areas();
    static constexpr SDL_Color kTints[] = {{104, 234, 182, 255}, {104, 234, 182, 255}, {112, 200, 246, 255},
                                           {168, 146, 250, 255}, {104, 234, 182, 255}, {246, 158, 196, 255}};
    float total = 0;
    for (const auto& a : areas) total += a.w * a.h;
    // Specks of light, then the stones from the far ones to the near.
    const int specks = int(total / (float(h_) * float(h_)) * 46);
    for (int i = 0; i < specks && !areas.empty(); ++i) {
        const auto& a = areas[std::size_t(i) % areas.size()];
        const auto id = std::uint32_t(i + 500);
        const float x = a.x + a.w * art::chance(id, 0) + 8 * u_ * float(std::sin(t * 0.2 + i));
        const float y = a.y + a.h - wrap(art::chance(id, 1) * a.h + t * (5 + 7 * art::chance(id, 2)) * u_, a.h);
        const float blink = 0.5f + 0.5f * float(std::sin(t * (0.4 + 0.5 * art::chance(id, 3)) + i));
        sprite(kDot, x, y, 6 * u_, 6 * u_, {180, 246, 226, 255}, 0.10f + 0.28f * blink);
    }
    for (int depth = 0; depth < 3; ++depth)
        for (std::size_t area = 0; area < areas.size(); ++area) {
            const auto& a = areas[area];
            const int count = std::max(1, int(a.w * a.h / (float(h_) * float(h_)) * (depth == 0 ? 15.f : depth == 1 ? 8.f : 3.2f) + 0.5f));
            const float room = std::min(a.w, a.h);
            for (int i = 0; i < count; ++i) {
                const auto id = std::uint32_t(depth * 100 + int(area) * 37 + i);
                const float z = (float(depth) + art::chance(id, 0)) / 3;                  // 0 far .. 1 near
                const float size = std::min((28 + 150 * z * z) * u_, room * 0.7f);
                const float tall = a.h + 2 * size;
                // Spread evenly: a golden-ratio step across, equal shares of the height.
                const float fx = wrap(art::chance(std::uint32_t(depth * 9) + std::uint32_t(area), 9) + i * 0.618034, 1);
                const float x = a.x + a.w * (0.08f + 0.84f * fx) + (6 + 12 * z) * u_ * float(std::sin(t * 0.17 + id));
                const float y = a.y + a.h + size - wrap((float(i) + 0.7f * art::chance(id, 1)) / float(count) * tall + t * (3 + 8 * z) * u_, tall);
                if (hidden(x, y, size)) continue;
                const SDL_Color tint = kTints[id * 7 % std::size(kTints)];
                const float alpha = 0.26f + 0.56f * z;
                const double turn = (art::chance(id, 2) + t * (0.10 + 0.10 * art::chance(id, 3)) * (i % 2 ? 1 : -1));
                const double lean = 9 * std::sin(t * 0.23 + id * 1.7) + 10 * (art::chance(id, 4) - 0.5);
                sprite(kGlow, x, y, size * 2.3f, size * 2.3f, tint, 0.15f * alpha, true);
                stone_at(x, y, size, turn, tint, alpha, lean);
                // A glint when a face catches the light.
                const float glint = std::pow(std::max(0.f, float(std::sin(t * 0.7 + art::chance(id, 5) * kTurn))), 24.f);
                if (z > 0.4f) sprite(kSparkle, x - size * 0.14f, y - size * 0.2f, size * 0.42f, size * 0.42f, kWhite, 0.7f * glint * alpha, true);
            }
        }
}

void Backdrop::draw_clouds(double t) {
    stars(t * 0.3, 90, 0.5f);
    const auto areas = free_areas();
    if (areas.size() >= 2) {
        const auto& a = areas[1];
        const float size = moon_size(a.w, 200);
        if (size > 40 * u_) moon_at(a.x + a.w * 0.5f, a.h * 0.24f, size, 0.85f);
    }
    // Banks of clouds, the near ones lower, larger, darker and faster.
    struct Bank { Sprite s; float y, tall, speed; SDL_Color tint; float alpha; };
    static constexpr Bank kBanks[] = {
        {kCloud1, 0.46f, 0.30f, 2.5f, {136, 124, 196, 255}, 0.55f}, {kCloud2, 0.55f, 0.36f, 4.5f, {112, 104, 180, 255}, 0.80f},
        {kCloud3, 0.66f, 0.42f, 7.5f, {84, 80, 152, 255}, 0.92f},   {kCloud1, 0.79f, 0.46f, 12.f, {58, 56, 118, 255}, 0.97f}};
    int n = 0;
    for (const auto& b : kBanks) {
        SDL_Texture* tex = tex_[b.s];
        if (!tex) continue;
        const float th = b.tall * float(h_), tw = th * float(size_[b.s].x) / float(size_[b.s].y);
        const float rise = float(std::sin(t * 0.09 + n)) * 5 * u_;
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureColorMod(tex, b.tint.r, b.tint.g, b.tint.b);
        SDL_SetTextureAlphaMod(tex, std::uint8_t(b.alpha * 255));
        for (float x = -wrap(t * b.speed * u_ + 311.0 * n, tw); x < float(w_); x += tw) {
            const SDL_FRect to{x, b.y * float(h_) + rise, tw, th};
            SDL_RenderCopyF(renderer_, tex, nullptr, &to);
        }
        ++n;
    }
}

void Backdrop::draw_sea(double t) {
    const float w = float(w_), h = float(h_), horizon = art::kHorizon * h;
    stars(0, 120, art::kHorizon * 0.8f);
    const auto areas = free_areas();
    if (areas.empty()) return;
    const auto& a = areas[std::min<std::size_t>(1, areas.size() - 1)];
    const bool side = a.h > a.w || areas.size() == 1 || a.x > 0;
    const float mx = side ? a.x + a.w * 0.5f : w * 0.75f, size = moon_size(side ? a.w : a.h, 180);
    moon_at(mx, h * 0.30f, size, 0.9f);
    // Its path on the water: short waves that flash, wider towards the front.
    for (int i = 0; i < 260; ++i) {
        const auto id = std::uint32_t(i + 900);
        const float d = std::pow(art::chance(id, 0), 1.35f), y = horizon + 2 * u_ + d * (h - horizon);
        const float spread = (18 + 150 * d) * u_;
        const float off = art::chance(id, 1) + art::chance(id, 2) - 1;                    // most in the middle
        const float x = mx + off * spread * 1.5f + 5 * u_ * float(std::sin(t * 0.6 + i));
        const float flash = std::pow(std::max(0.f, float(std::sin(t * (0.5 + 0.7 * art::chance(id, 3)) + art::chance(id, 4) * kTurn))), 3.f);
        const float wide = (10 + 46 * d) * u_ * (0.6f + 0.6f * art::chance(id, 5));
        if (hidden(x, y, wide / 2)) continue;
        sprite(kGlow, x, y, wide, (2.5f + 5 * d) * u_, {255, 226, 160, 255}, 0.75f * flash * (1 - 0.8f * std::abs(off)), true);
    }
    // Faint glints everywhere else.
    for (int i = 0; i < int(90 * w / h); ++i) {
        const auto id = std::uint32_t(i + 2000);
        const float d = art::chance(id, 0), x = art::chance(id, 1) * w, y = horizon + 3 * u_ + d * (h - horizon);
        const float flash = std::pow(std::max(0.f, float(std::sin(t * (0.3 + 0.4 * art::chance(id, 3)) + art::chance(id, 4) * kTurn))), 4.f);
        const float wide = (14 + 60 * d) * u_;
        if (!hidden(x, y, wide / 2)) sprite(kGlow, x, y, wide, (2 + 4 * d) * u_, {150, 170, 240, 255}, 0.32f * flash, true);
    }
}

// A moulded gold frame around `inside`, lit from the upper left.
void Backdrop::gold_frame(const SDL_Rect& inside, int width) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
    for (int i = 0; i < width; ++i) {                        // from the picture outwards
        const float t = (float(i) + 0.5f) / float(width);
        // Height of the moulding: a thin inner lip, a hollow, a round outer rim.
        auto rise = [](float v) { return 0.35f * std::exp(-(v - 0.08f) * (v - 0.08f) * 260) + 0.25f * ramp(0.15f, 0.5f, v) +
                                         0.75f * std::exp(-(v - 0.76f) * (v - 0.76f) * 40); };
        const float slope = (rise(t + 0.02f) - rise(t - 0.02f)) / 0.04f;
        // Outer slopes on the left and top face the light, inner ones on the right and bottom.
        for (int side = 0; side < 4; ++side) {
            const float facing = (side == 0 || side == 1 ? -1.f : 1.f) * slope;
            const float light = std::clamp(0.50f + 0.13f * facing * (side == 1 || side == 3 ? 1.15f : 0.85f), 0.16f, 1.f);
            auto c = [&](float full) { return std::uint8_t(std::min(255.f, full * light + (light > 0.72f ? (light - 0.72f) * 220 : 0.f))); };
            SDL_SetRenderDrawColor(renderer_, c(222), c(168), c(82), 255);
            const int x0 = inside.x - i - 1, y0 = inside.y - i - 1, x1 = inside.x + inside.w + i, y1 = inside.y + inside.h + i;
            if (side == 0) SDL_RenderDrawLine(renderer_, x0, y0, x0, y1);
            else if (side == 1) SDL_RenderDrawLine(renderer_, x0, y0, x1, y0);
            else if (side == 2) SDL_RenderDrawLine(renderer_, x1, y0, x1, y1);
            else SDL_RenderDrawLine(renderer_, x0, y1, x1, y1);
        }
    }
}

void Backdrop::draw_museum(double t) {
    const int frame = frame_width(w_, h_);
    const SDL_Rect outer{picture_.x - frame, picture_.y - frame, picture_.w + 2 * frame, picture_.h + 2 * frame};
    const float breathe = 0.94f + 0.06f * float(std::sin(t * 0.35));
    // A lamp's light on the wall around the game, and one over each small picture.
    sprite(kGlow, float(picture_.x) + float(picture_.w) / 2, float(picture_.y) + float(picture_.h) * 0.42f, float(picture_.w) * 1.9f,
           float(picture_.h) * 1.75f, {255, 206, 140, 255}, 0.20f * breathe, true);
    int n = 0;
    for (const auto& a : free_areas()) {
        const float left = a.x > 0 ? float(outer.x + outer.w) : 0, right = a.x > 0 ? float(w_) : float(outer.x);
        const float room = right - left;
        if (a.h < float(h_) || room < 130 * u_) continue;    // only beside the game, with room to hang
        const float cw = std::min(room * 0.56f, 300 * u_), ch = cw * 1.25f;
        const SDL_Rect in{int((left + right - cw) / 2), int(float(h_) * 0.40f - ch / 2), int(cw), int(ch)};
        const int fw = std::max(4, int(cw * 0.085f));
        const float cx = float(in.x) + cw / 2, cy = float(in.y) + ch / 2;
        sprite(kGlow, cx, cy - ch * 0.15f, cw * 2.9f, ch * 2.5f, {255, 206, 140, 255}, 0.24f * breathe, true);
        shadow({in.x - fw + int(4 * u_), in.y - fw + int(9 * u_), in.w + 2 * fw, in.h + 2 * fw}, int(26 * u_), 0.6f);
        gold_frame(in, fw);
        // The canvas: a night with the moon on the left, a dream stone on the right.
        for (int y = 0; y < in.h; ++y) {
            const float v = float(y) / float(in.h);
            SDL_SetRenderDrawColor(renderer_, std::uint8_t(52 - 34 * v), std::uint8_t(44 - 28 * v), std::uint8_t(108 - 58 * v), 255);
            SDL_RenderDrawLine(renderer_, in.x, in.y + y, in.x + in.w - 1, in.y + y);
        }
        SDL_RenderSetClipRect(renderer_, &in);
        for (int i = 0; i < 16; ++i) {
            const auto id = std::uint32_t(i + 3000 + n * 50);
            const float blink = 0.6f + 0.4f * float(std::sin(t * 0.7 + i * 2.1));
            sprite(kDot, float(in.x) + cw * art::chance(id, 0), float(in.y) + ch * art::chance(id, 1), 6 * u_, 6 * u_, {230, 230, 255, 255}, 0.55f * blink);
        }
        if (n % 2 == 0) {
            moon_at(cx, cy, cw * 0.62f, 1);
        } else {
            sprite(kGlow, cx, cy, cw * 1.3f, cw * 1.3f, {104, 234, 182, 255}, 0.30f, true);
            stone_at(cx, cy + 4 * u_ * float(std::sin(t * 0.5)), cw * 0.72f, t * 0.12, {104, 234, 182, 255}, 1, 0);
        }
        SDL_RenderSetClipRect(renderer_, nullptr);
        // A small brass plate below.
        const SDL_Rect plate{int(cx - cw * 0.2f), in.y + in.h + fw + int(20 * u_), int(cw * 0.4f), std::max(3, int(15 * u_))};
        SDL_SetRenderDrawColor(renderer_, 150, 116, 62, 255);
        SDL_RenderFillRect(renderer_, &plate);
        SDL_SetRenderDrawColor(renderer_, 206, 168, 98, 255);
        SDL_RenderDrawLine(renderer_, plate.x, plate.y, plate.x + plate.w - 1, plate.y);
        ++n;
    }
    // Dust in the light.
    for (int i = 0; i < int(34 * float(w_) / float(h_)); ++i) {
        const auto id = std::uint32_t(i + 4000);
        const float x = wrap(art::chance(id, 0) * float(w_) + t * (3 - 6 * art::chance(id, 1)) * u_ + 14 * u_ * std::sin(t * 0.13 + i), w_);
        const float y = wrap(art::chance(id, 2) * float(h_) * art::kDado + t * 2.2 * u_, float(h_) * art::kDado);
        const float near = 0.5f + 0.5f * float(std::sin(t * 0.31 + i * 1.3));
        if (!hidden(x, y, 4 * u_)) sprite(kDot, x, y, 5 * u_, 5 * u_, {255, 226, 178, 255}, 0.05f + 0.20f * near);
    }
    shadow({outer.x + int(5 * u_), outer.y + int(12 * u_), outer.w, outer.h}, int(44 * u_), 0.7f);
    gold_frame(picture_, frame);
}

}  // namespace mmr
