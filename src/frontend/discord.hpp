// Discord Rich Presence: tells the Discord program running on this computer which stage is being
// played.  It talks to that program's local socket (a named pipe on Windows) and to nothing else;
// there is no login, and without Discord nothing happens.  All of it runs on its own thread.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace mmr {

/// The application registered in Discord's developer portal (public, not a secret).
constexpr const char* kDiscordApp = "1582345218982674524";

struct Presence {
    std::string details, state;          // the two lines; `state` may be empty
    bool operator==(const Presence&) const = default;
};

class Discord {
public:
    explicit Discord(std::string app = kDiscordApp);
    ~Discord();
    Discord(const Discord&) = delete;
    Discord& operator=(const Discord&) = delete;

    /// Off closes the connection, which takes the presence off the profile.
    void set_enabled(bool on);
    /// What to show; cheap to call every frame.  Discord gets a change at most every few seconds.
    void show(const Presence& p);
    /// "Off", "Connected", "Discord is not running" ...
    std::string status() const;

private:
    class Link;                          // the socket or pipe
    void worker();
    void set_status(const char* text);

    const std::string app_;
    const std::int64_t start_;           // for "playing since"
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::string status_ = "Off";
    Presence wanted_;
    bool enabled_ = false, stop_ = false;
    std::thread thread_;                 // started when first enabled
};

}  // namespace mmr
