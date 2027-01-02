// RetroAchievements through rcheevos' rc_client (third_party/rcheevos): login, the game's set,
// and unlocks as the game runs.  Softcore only: hardcore needs the program approved by
// RetroAchievements first.
//
// Network requests run on a worker thread (libcurl); their answers are handed back to rc_client
// on the main thread in pump(), so rc_client is only ever called from one thread.  Memory reads
// follow rcheevos' WonderSwan map: 0x00000-0x0FFFF system RAM (16 KB on the mono console, the
// rest reads 0), 0x10000 on the cartridge's save RAM.  The password is passed to the server once
// and never stored; the settings keep the user name and the token the server returns.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "png.hpp"
#include "settings.hpp"

struct rc_client_t;
struct rc_client_event_t;
struct rc_api_request_t;
struct rc_api_server_response_t;

namespace mmr {

class Achievements {
public:
    struct Toast {
        std::string title, text;
        std::string badge;               // the icon's name (take_badge), or empty
    };
    struct Entry {
        std::string title, description;
        unsigned points = 0;
        bool unlocked = false;
        std::string badge;               // the icon's name (take_badge)
        std::string group;               // "Locked", "Unlocked", "Almost There" ...
        std::string progress;            // "12/30" where the set measures it
        std::string unlocked_on;         // "2026-12-15"
        float rarity = 0;                // % of players who have it (0 unknown)
    };
    /// Server answers for tests: (url, post data) -> (HTTP status, body).  Runs synchronously.
    using FakeServer = std::function<std::pair<int, std::string>(const std::string& url, const std::string& post)>;

    Achievements(Settings& settings, std::function<std::span<const std::uint8_t>()> ram,
                 std::function<const std::vector<std::uint8_t>&()> save_ram, FakeServer fake = {});
    ~Achievements();
    /// A folder for the icons and the last set (for checking a set without a login); empty: none.
    void set_cache(std::filesystem::path folder) { cache_ = std::move(folder); }
    Achievements(const Achievements&) = delete;
    Achievements& operator=(const Achievements&) = delete;

    /// The ROM (for the set's hash).  Logs in with the saved token when there is one.
    void start(std::vector<std::uint8_t> rom, std::string rom_path);
    /// Logs in again with the saved token, for the ROM given to start (achievements switched on).
    void reconnect();
    void login(const std::string& user, const std::string& password);
    void logout();
    /// After each game frame.
    void frame();
    /// While no frames run (menu, pause): keeps rc_client's timers going.
    void idle();
    /// Answers from the network go to rc_client here; call every loop.
    void pump();

    bool logged_in() const;
    bool game_loaded() const;
    /// A line for the menu: who is logged in, how many unlocked.
    std::string status() const;
    std::vector<Entry> entries() const;
    std::string game_title() const;
    /// The server says hardcore unlocks cannot be earned with this program.
    bool hardcore_warning() const;
    /// An icon that has arrived: its name and picture.
    bool take_badge(std::string& name, Image& image);
    bool take_toast(Toast& out);
    /// Settings changed here (the token after a login) and should be saved.
    bool take_settings_changed();

    /// rc_client's progress (for save states).
    std::vector<std::uint8_t> save_progress() const;
    void load_progress(const std::vector<std::uint8_t>& data);

private:
    struct Request {
        std::string url, post, content_type;
        void (*callback)(const rc_api_server_response_t*, void*) = nullptr;
        void* data = nullptr;
    };
    struct Badge {
        std::string name, url;
    };
    struct Done {
        Request request;
        int status = 0;
        std::string body;
    };

    static std::uint32_t read_memory(std::uint32_t address, std::uint8_t* buffer, std::uint32_t bytes, rc_client_t* c);
    static void server_call(const rc_api_request_t* request, void (*callback)(const rc_api_server_response_t*, void*),
                            void* data, rc_client_t* c);
    static void on_event(const rc_client_event_t* event, rc_client_t* c);
    static void on_login(int result, const char* error, rc_client_t* c, void* userdata);
    static void on_load(int result, const char* error, rc_client_t* c, void* userdata);
    void worker();
    void load_badge(const Badge& badge, class Http* http);
    void queue_badges();
    void load_game();
    void toast(std::string title, std::string text, std::string badge = {});

    Settings& settings_;
    std::function<std::span<const std::uint8_t>()> ram_;
    std::function<const std::vector<std::uint8_t>&()> save_ram_;
    FakeServer fake_;
    rc_client_t* client_ = nullptr;
    std::vector<std::uint8_t> rom_;
    std::string rom_path_, user_agent_, last_error_;
    bool loading_ = false, settings_changed_ = false;

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Request> pending_;
    std::deque<Done> done_;
    std::deque<Badge> badges_wanted_;    // loaded while no request waits
    std::deque<std::pair<std::string, Image>> badges_;
    std::set<std::string> badges_asked_;
    std::filesystem::path cache_;
    std::deque<Toast> toasts_;
    bool stop_ = false;
};

}  // namespace mmr
