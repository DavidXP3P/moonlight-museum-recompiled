// The moving backgrounds beside the game's picture: a night sky, turning dream stones, a sea of
// clouds, the moon over the sea, and a museum wall on which the game hangs in a gold frame.
// The pictures (backdrop_art.hpp) are computed once on a thread, then only moved.
#pragma once

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <future>
#include <vector>

#include "backdrop_art.hpp"
#include "settings.hpp"

namespace mmr {

class Backdrop {
public:
    ~Backdrop() { clear(); }
    Backdrop() = default;
    Backdrop(const Backdrop&) = delete;
    Backdrop& operator=(const Backdrop&) = delete;

    /// Draws one of the moving backgrounds around the picture; `seconds` is its clock.  Without a
    /// graphics card it is drawn once and stands still, so that the game keeps its speed.
    void draw(SDL_Renderer* renderer, Background kind, const SDL_Rect& picture, double seconds);
    /// The museum wall's frame, in pixels around the picture.
    static int frame_width(int w, int h) { return std::max(8, std::min(w, h) * 9 / 200); }
    /// Waits for the pictures (screenshots of the first frames).
    void finish() { if (work_.valid()) work_.wait(); }

private:
    enum Sprite { kSky, kDot, kSparkle, kGlow, kStreak, kMoon, kEdge, kBody, kBody2, kBody3, kLight, kLight2, kLight3,
                  kCloud1, kCloud2, kCloud3, kSprites };
    struct Work {
        Background kind;
        int w = 0, h = 0;
        std::array<art::Picture, kSprites> made;
    };
    static Work make(Background kind, int w, int h);
    void clear();
    void sprite(Sprite s, float x, float y, float w, float h, SDL_Color tint, float alpha, bool add = false, double angle = 0);
    void stone_at(float x, float y, float height, double turn, SDL_Color tint, float alpha, double lean);
    void shadow(const SDL_Rect& r, int size, float strength);
    void moon_at(float x, float y, float size, float alpha);
    void stars(double t, int per_area, float lowest);
    /// The free strips beside or above and below the picture.
    std::vector<SDL_FRect> free_areas() const;
    float moon_size(float room, float most) const;
    bool hidden(float x, float y, float r) const;

    void paint(double t);
    void draw_stars(double t);
    void draw_stones(double t);
    void draw_clouds(double t);
    void draw_sea(double t);
    void draw_museum(double t);
    void gold_frame(const SDL_Rect& inside, int width);

    SDL_Renderer* renderer_ = nullptr;
    std::array<SDL_Texture*, kSprites> tex_{};
    std::array<SDL_Point, kSprites> size_{};
    std::future<Work> work_;
    bool software_ = false;
    SDL_Texture* still_ = nullptr;           // the background drawn once (software only)
    SDL_Rect still_for_{};
    Background kind_ = Background::Black;
    int made_w_ = 0, made_h_ = 0;            // the window the sky was made for
    int want_w_ = 0, want_h_ = 0;
    std::uint32_t resized_ = 0, shown_ = 0;  // SDL_GetTicks
    int w_ = 0, h_ = 0;
    float u_ = 1;                            // window height / 1080
    SDL_Rect picture_{};
};

}  // namespace mmr
