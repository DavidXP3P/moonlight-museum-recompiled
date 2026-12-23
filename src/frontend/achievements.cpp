#include "achievements.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>

#include "rc_client.h"
#include "rc_consoles.h"

namespace mmr {

namespace {
#ifndef MMR_VERSION
#define MMR_VERSION "dev"
#endif
constexpr const char* kProgram = "MoonlightMuseumRecompiled/" MMR_VERSION;
constexpr std::uint32_t kSaveRamBase = 0x10000;
// The server puts a notice into the set as an achievement (rc_client.c keeps the same number): no
// hardcore unlocks with a program it does not know.  It is shown as a notice, not in the list.
constexpr std::uint32_t kWarningId = 101000001;

std::size_t append(char* data, std::size_t size, std::size_t count, void* out) {
    static_cast<std::string*>(out)->append(data, size * count);
    return size * count;
}

// The overlay font is ASCII: the usual typographic characters become their plain ones.
std::string plain(const char* utf8) {
    std::string out;
    if (!utf8) return out;
    static constexpr std::pair<const char*, const char*> kPlain[] = {
        {"\u2018", "'"}, {"\u2019", "'"}, {"\u201C", "\""}, {"\u201D", "\""}, {"\u2013", "-"}, {"\u2014", "-"},
        {"\u2026", "..."}, {"\u00E9", "e"}, {"\u00E8", "e"}, {"\u00D7", "x"}, {"\u00A0", " "}};
    const std::string in = utf8;
    for (std::size_t i = 0; i < in.size();) {
        if (static_cast<unsigned char>(in[i]) < 0x80) { out += in[i++]; continue; }
        const auto* hit = std::find_if(std::begin(kPlain), std::end(kPlain),
                                       [&](const auto& p) { return in.compare(i, std::string(p.first).size(), p.first) == 0; });
        out += hit != std::end(kPlain) ? hit->second : "?";
        for (++i; i < in.size() && (static_cast<unsigned char>(in[i]) & 0xC0) == 0x80;) ++i;
    }
    return out;
}

// Icon names become file names: letters and digits only.
bool safe_name(const std::string& name) {
    return !name.empty() && name.size() <= 32 &&
           std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
}

constexpr long kMaxBadge = 1 << 20;

bool local_host(const std::string& url) { return url.rfind("http://127.0.0.1:", 0) == 0; }

void log_message(const char* message, const rc_client_t*) { std::fprintf(stderr, "achievements: %s\n", message); }
}  // namespace

Achievements::Achievements(Settings& settings, std::function<std::span<const std::uint8_t>()> ram,
                           std::function<const std::vector<std::uint8_t>&()> save_ram, FakeServer fake)
    : settings_(settings), ram_(std::move(ram)), save_ram_(std::move(save_ram)), fake_(std::move(fake)) {
    client_ = rc_client_create(&Achievements::read_memory, &Achievements::server_call);
    rc_client_set_userdata(client_, this);
    rc_client_set_event_handler(client_, &Achievements::on_event);
    // Testing: a server on this computer (scripts/fake_ra_server.py) instead of retroachievements.org.
    if (const char* host = std::getenv("MMR_RA_HOST"); host && local_host(host)) rc_client_set_host(client_, host);
    rc_client_set_hardcore_enabled(client_, 0);                 // softcore only (not approved)
    rc_client_enable_logging(client_, RC_CLIENT_LOG_LEVEL_WARN, log_message);
    char clause[128] = {};
    rc_client_get_user_agent_clause(client_, clause, sizeof clause);
    user_agent_ = std::string(kProgram) + " " + clause;
    if (!fake_) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        thread_ = std::thread(&Achievements::worker, this);
    }
}

Achievements::~Achievements() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
    rc_client_destroy(client_);
    if (!fake_) curl_global_cleanup();
}

// ------------------------------------------------------------------ network --

void Achievements::server_call(const rc_api_request_t* request,
                               void (*callback)(const rc_api_server_response_t*, void*), void* data, rc_client_t* c) {
    auto& self = *static_cast<Achievements*>(rc_client_get_userdata(c));
    Request r{request->url ? request->url : "", request->post_data ? request->post_data : "",
              request->content_type ? request->content_type : "", callback, data};
    if (self.fake_) {
        auto [status, body] = self.fake_(r.url, r.post);
        std::lock_guard lock(self.mutex_);
        self.done_.push_back({std::move(r), status, std::move(body)});
        return;
    }
    {
        std::lock_guard lock(self.mutex_);
        self.pending_.push_back(std::move(r));
    }
    self.wake_.notify_one();
}

void Achievements::worker() {
    CURL* curl = curl_easy_init();
    for (;;) {
        Request r;
        Badge badge;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [&] { return stop_ || !pending_.empty() || !badges_wanted_.empty(); });
            if (stop_) break;
            if (!pending_.empty()) {
                r = std::move(pending_.front());
                pending_.pop_front();
            } else {
                badge = std::move(badges_wanted_.front());
                badges_wanted_.pop_front();
            }
        }
        if (!badge.name.empty()) {
            load_badge(badge, curl);
            continue;
        }
        Done d{r, 0, {}};
        if (curl) {
            curl_easy_reset(curl);
            curl_easy_setopt(curl, CURLOPT_URL, r.url.c_str());
            curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent_.c_str());
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
#ifdef _WIN32
            curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, long(CURLSSLOPT_NATIVE_CA));   // Windows' certificate store
#endif
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &d.body);
            curl_slist* headers = nullptr;
            if (!r.post.empty()) {
                curl_easy_setopt(curl, CURLOPT_POSTFIELDS, r.post.c_str());
                const std::string type = "Content-Type: " +
                                         (r.content_type.empty() ? std::string("application/x-www-form-urlencoded") : r.content_type);
                headers = curl_slist_append(headers, type.c_str());
                curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            }
            if (curl_easy_perform(curl) == CURLE_OK) {
                long code = 0;
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
                d.status = int(code);
            } else {
                d.status = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
                d.body.clear();
            }
            curl_slist_free_all(headers);
        } else {
            d.status = RC_API_SERVER_RESPONSE_CLIENT_ERROR;
        }
        std::lock_guard lock(mutex_);
        done_.push_back(std::move(d));
    }
    if (curl) curl_easy_cleanup(curl);
}

// An icon from the cache folder, or from the server and then into the folder.
void Achievements::load_badge(const Badge& badge, void* handle) {
    const auto file = cache_.empty() ? std::filesystem::path() : cache_ / "badges" / (badge.name + ".png");
    Image image;
    if (!file.empty()) {
        std::ifstream f(file, std::ios::binary);
        if (f) read_png(std::vector<std::uint8_t>(std::istreambuf_iterator<char>(f), {}), image);
    }
    if (image.rgba.empty() && handle && (badge.url.rfind("https://", 0) == 0 || local_host(badge.url))) {
        CURL* curl = static_cast<CURL*>(handle);
        std::string body;
        curl_easy_reset(curl);
        curl_easy_setopt(curl, CURLOPT_URL, badge.url.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent_.c_str());
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);
        curl_easy_setopt(curl, CURLOPT_MAXFILESIZE, kMaxBadge);
#ifdef _WIN32
        curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, long(CURLSSLOPT_NATIVE_CA));
#endif
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
        long code = 0;
        if (curl_easy_perform(curl) == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        if (code == 200 && read_png(std::vector<std::uint8_t>(body.begin(), body.end()), image) && !file.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(file.parent_path(), ec);
            std::ofstream(file, std::ios::binary).write(body.data(), std::streamsize(body.size()));
        }
    }
    if (image.rgba.empty()) return;
    std::lock_guard lock(mutex_);
    badges_.emplace_back(badge.name, std::move(image));
}

void Achievements::queue_badges() {
    rc_client_achievement_list_t* list = rc_client_create_achievement_list(
        client_, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
    if (!list) return;
    {
        std::lock_guard lock(mutex_);
        for (std::uint32_t b = 0; b < list->num_buckets; ++b)
            for (std::uint32_t i = 0; i < list->buckets[b].num_achievements; ++i) {
                const rc_client_achievement_t* a = list->buckets[b].achievements[i];
                char url[256] = {};
                const std::string name = a->badge_name;
                if (a->id >= kWarningId || !safe_name(name) || !badges_asked_.insert(name).second) continue;
                if (rc_client_achievement_get_image_url(a, RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED, url, sizeof url) == RC_OK)
                    badges_wanted_.push_back({name, url});
            }
    }
    rc_client_destroy_achievement_list(list);
    wake_.notify_one();
}

bool Achievements::take_badge(std::string& name, Image& image) {
    std::lock_guard lock(mutex_);
    if (badges_.empty()) return false;
    name = std::move(badges_.front().first);
    image = std::move(badges_.front().second);
    badges_.pop_front();
    return true;
}

void Achievements::pump() {
    for (;;) {
        Done d;
        {
            std::lock_guard lock(mutex_);
            if (done_.empty()) return;
            d = std::move(done_.front());
            done_.pop_front();
        }
        // The set as the server sent it (titles and conditions, nothing about the account).
        if (!cache_.empty() && d.status == 200 && d.request.post.find("r=achievementsets") != std::string::npos) {
            std::error_code ec;
            std::filesystem::create_directories(cache_, ec);
            std::ofstream(cache_ / "achievement-set.json", std::ios::binary) << d.body;
        }
        rc_api_server_response_t response{d.body.c_str(), d.body.size(), d.status};
        d.request.callback(&response, d.request.data);
    }
}

// ------------------------------------------------------------------- memory --

std::uint32_t Achievements::read_memory(std::uint32_t address, std::uint8_t* buffer, std::uint32_t bytes,
                                        rc_client_t* c) {
    const auto& self = *static_cast<Achievements*>(rc_client_get_userdata(c));
    const auto ram = self.ram_();
    const auto& save = self.save_ram_();
    for (std::uint32_t i = 0; i < bytes; ++i) {
        const std::uint32_t a = address + i;
        std::uint8_t v = 0;
        if (a < kSaveRamBase) v = a < ram.size() ? ram[a] : 0;     // the mono console has 16 KB
        else if (a - kSaveRamBase < save.size()) v = save[a - kSaveRamBase];
        buffer[i] = v;
    }
    return bytes;
}

// ---------------------------------------------------------- login and game --

void Achievements::start(std::vector<std::uint8_t> rom, std::string rom_path) {
    rom_ = std::move(rom);
    rom_path_ = std::move(rom_path);
    reconnect();
}

void Achievements::reconnect() {
    if (logged_in() || loading_) return;
    if (settings_.achievements && !settings_.ra_user.empty() && !settings_.ra_token.empty()) {
        loading_ = true;
        rc_client_begin_login_with_token(client_, settings_.ra_user.c_str(), settings_.ra_token.c_str(),
                                         &Achievements::on_login, this);
    }
}

void Achievements::login(const std::string& user, const std::string& password) {
    if (user.empty() || password.empty()) {
        last_error_ = "Enter user name and password";
        return;
    }
    last_error_.clear();
    loading_ = true;
    rc_client_begin_login_with_password(client_, user.c_str(), password.c_str(), &Achievements::on_login, this);
}

void Achievements::logout() {
    rc_client_logout(client_);
    settings_.ra_token.clear();
    settings_changed_ = true;
    loading_ = false;
    last_error_.clear();
}

void Achievements::on_login(int result, const char* error, rc_client_t* c, void* userdata) {
    auto& self = *static_cast<Achievements*>(userdata);
    if (result != RC_OK) {
        self.loading_ = false;
        self.last_error_ = error && *error ? error : "Login failed";
        self.toast("RetroAchievements", self.last_error_);
        return;
    }
    if (const rc_client_user_t* user = rc_client_get_user_info(c)) {
        self.settings_.ra_user = user->username ? user->username : self.settings_.ra_user;
        if (user->token) self.settings_.ra_token = user->token;
        self.settings_changed_ = true;
        self.toast("RetroAchievements", std::string("Logged in as ") + (user->display_name ? user->display_name : ""));
    }
    self.load_game();
}

void Achievements::load_game() {
    if (rom_.empty()) {
        loading_ = false;
        return;
    }
    loading_ = true;
    rc_client_begin_identify_and_load_game(client_, RC_CONSOLE_WONDERSWAN, rom_path_.c_str(), rom_.data(), rom_.size(),
                                           &Achievements::on_load, this);
}

void Achievements::on_load(int result, const char* error, rc_client_t* c, void* userdata) {
    auto& self = *static_cast<Achievements*>(userdata);
    self.loading_ = false;
    if (result != RC_OK) {
        self.last_error_ = error && *error ? error : "This ROM has no achievement set";
        self.toast("RetroAchievements", self.last_error_);
        return;
    }
    rc_client_user_game_summary_t summary{};
    rc_client_get_user_game_summary(c, &summary);
    char line[96];
    if (summary.num_core_achievements == 0)
        std::snprintf(line, sizeof line, "Found, but no published achievements yet");
    else
        std::snprintf(line, sizeof line, "%u of %u achievements unlocked", summary.num_unlocked_achievements,
                      summary.num_core_achievements);
    const rc_client_game_t* game = rc_client_get_game_info(c);
    self.toast(game && game->title ? plain(game->title) : "RetroAchievements", line);
    self.queue_badges();
}

// ------------------------------------------------------------------- running --

void Achievements::frame() {
    if (game_loaded()) rc_client_do_frame(client_);
    else rc_client_idle(client_);
}

void Achievements::idle() { rc_client_idle(client_); }

void Achievements::on_event(const rc_client_event_t* e, rc_client_t* c) {
    auto& self = *static_cast<Achievements*>(rc_client_get_userdata(c));
    char line[160];
    switch (e->type) {
        case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
            if (e->achievement->id >= kWarningId) {
                self.toast("RetroAchievements", "Softcore only: no hardcore unlocks here");
                break;
            }
            std::snprintf(line, sizeof line, "%s (%u)", plain(e->achievement->title).c_str(), e->achievement->points);
            self.toast("Achievement unlocked!", line, e->achievement->badge_name);
            break;
        case RC_CLIENT_EVENT_GAME_COMPLETED:
            self.toast("RetroAchievements", "Every achievement unlocked!");
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_STARTED:
            self.toast("Leaderboard started", e->leaderboard->title);
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_FAILED:
            self.toast("Leaderboard failed", e->leaderboard->title);
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_SUBMITTED:
            std::snprintf(line, sizeof line, "%s: %s", e->leaderboard->title, e->leaderboard->tracker_value);
            self.toast("Leaderboard submitted", line);
            break;
        case RC_CLIENT_EVENT_SERVER_ERROR:
            self.toast("RetroAchievements", e->server_error && e->server_error->error_message
                                                ? e->server_error->error_message : "Server error");
            break;
        case RC_CLIENT_EVENT_DISCONNECTED:
            self.toast("RetroAchievements", "Offline: unlocks will be sent later");
            break;
        case RC_CLIENT_EVENT_RECONNECTED:
            self.toast("RetroAchievements", "Back online: unlocks sent");
            break;
        default: break;
    }
}

void Achievements::toast(std::string title, std::string text, std::string badge) {
    if (!settings_.ra_popups) return;
    toasts_.push_back({std::move(title), std::move(text), std::move(badge)});
}

bool Achievements::take_toast(Toast& out) {
    if (toasts_.empty()) return false;
    out = std::move(toasts_.front());
    toasts_.pop_front();
    return true;
}

bool Achievements::take_settings_changed() {
    const bool c = settings_changed_;
    settings_changed_ = false;
    return c;
}

// ------------------------------------------------------------------- queries --

bool Achievements::logged_in() const { return rc_client_get_user_info(client_) != nullptr; }

bool Achievements::game_loaded() const { return rc_client_is_game_loaded(client_) != 0; }

std::string Achievements::status() const {
    if (!settings_.achievements) return "Off";
    if (loading_) return "Connecting...";
    if (!logged_in()) return last_error_.empty() ? "Not logged in" : last_error_;
    if (!game_loaded()) return last_error_.empty() ? "No set loaded" : last_error_;
    rc_client_user_game_summary_t summary{};
    rc_client_get_user_game_summary(client_, &summary);
    char line[96];
    std::snprintf(line, sizeof line, "%u/%u unlocked, %u pts", summary.num_unlocked_achievements,
                  summary.num_core_achievements, summary.points_unlocked);
    return line;
}

std::vector<Achievements::Entry> Achievements::entries() const {
    std::vector<Entry> out;
    if (!game_loaded()) return out;
    rc_client_achievement_list_t* list = rc_client_create_achievement_list(
        client_, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_PROGRESS);
    if (!list) return out;
    for (std::uint32_t b = 0; b < list->num_buckets; ++b)
        for (std::uint32_t i = 0; i < list->buckets[b].num_achievements; ++i) {
            const rc_client_achievement_t* a = list->buckets[b].achievements[i];
            if (a->id >= kWarningId) continue;
            Entry e;
            e.title = plain(a->title);
            e.description = plain(a->description);
            e.points = a->points;
            e.unlocked = a->unlocked != 0;
            e.badge = a->badge_name;
            e.group = list->buckets[b].label ? list->buckets[b].label : "";
            if (!e.unlocked) e.progress = a->measured_progress;
            if (e.unlocked && a->unlock_time) {
                char day[16] = {};
                if (const std::tm* t = std::localtime(&a->unlock_time)) std::strftime(day, sizeof day, "%Y-%m-%d", t);
                e.unlocked_on = day;
            }
            e.rarity = a->rarity;
            out.push_back(std::move(e));
        }
    rc_client_destroy_achievement_list(list);
    return out;
}

bool Achievements::hardcore_warning() const {
    return game_loaded() && rc_client_get_achievement_info(client_, kWarningId) != nullptr;
}

std::string Achievements::game_title() const {
    const rc_client_game_t* game = game_loaded() ? rc_client_get_game_info(client_) : nullptr;
    return game ? plain(game->title) : "";
}

std::vector<std::uint8_t> Achievements::save_progress() const {
    std::vector<std::uint8_t> out;
    if (!game_loaded()) return out;
    out.resize(rc_client_progress_size(client_));
    if (rc_client_serialize_progress_sized(client_, out.data(), out.size()) != RC_OK) out.clear();
    return out;
}

void Achievements::load_progress(const std::vector<std::uint8_t>& data) {
    if (!game_loaded()) return;
    rc_client_deserialize_progress_sized(client_, data.empty() ? nullptr : data.data(), data.size());
}

}  // namespace mmr
