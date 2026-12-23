#include "discord.hpp"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace mmr {

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// A frame is two little-endian words, the kind and the length, then JSON.
enum Op : std::uint32_t { Handshake = 0, Frame = 1, Close = 2, Ping = 3, Pong = 4 };
constexpr std::uint32_t kMaxFrame = 64 * 1024;
constexpr auto kRetry = 15s;             // until Discord is looked for again
constexpr auto kRefused = 120s;          // after it turned the application down
constexpr auto kSpacing = 4s;            // Discord takes five changes in 20 seconds
constexpr auto kPoll = 500ms;            // how often its messages are read

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
    }
    return out + '"';
}

int process_id() {
#ifdef _WIN32
    return int(GetCurrentProcessId());
#else
    return int(getpid());
#endif
}

std::string activity_json(const Presence& p, std::int64_t start, int nonce) {
    std::string a = "{\"details\":" + quoted(p.details);
    if (p.state.size() >= 2) a += ",\"state\":" + quoted(p.state);       // shorter ones are refused
    a += ",\"timestamps\":{\"start\":" + std::to_string(start) + "}";
    a += ",\"assets\":{\"large_image\":\"moon\",\"large_text\":\"Moonlight Museum Recompiled\"}}";
    return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(process_id()) + ",\"activity\":" + a +
           "},\"nonce\":\"" + std::to_string(nonce) + "\"}";
}
}  // namespace

// --- The connection ---

class Discord::Link {
public:
    ~Link() { close(); }
    bool is_open() const { return handle_ != kNone; }

    bool open() {
        close();
#ifdef _WIN32
        for (int i = 0; i < 10 && !is_open(); ++i) {
            const std::string name = "\\\\.\\pipe\\discord-ipc-" + std::to_string(i);
            handle_ = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        }
#else
        std::vector<std::string> folders;
        for (const char* var : {"XDG_RUNTIME_DIR", "TMPDIR"})
            if (const char* dir = std::getenv(var); dir && *dir) folders.emplace_back(dir);
        folders.emplace_back("/tmp");
        for (const auto& folder : folders)
            for (const char* sub : {"", "/app/com.discordapp.Discord", "/snap.discord"})      // Flatpak, Snap
                for (int i = 0; i < 10; ++i)
                    if (connect_to(folder + sub + "/discord-ipc-" + std::to_string(i))) return true;
#endif
        return is_open();
    }

    void close() {
        if (is_open()) {
#ifdef _WIN32
            CloseHandle(handle_);
#else
            ::close(handle_);
#endif
        }
        handle_ = kNone;
        in_.clear();
    }

    bool send(Op op, const std::string& json) {
        std::string out(8, '\0');
        for (int i = 0; i < 4; ++i) {
            out[std::size_t(i)] = char(std::uint32_t(op) >> (8 * i));
            out[std::size_t(4 + i)] = char(std::uint32_t(json.size()) >> (8 * i));
        }
        out += json;
        for (std::size_t at = 0; at < out.size();) {
#ifdef _WIN32
            DWORD n = 0;
            if (!WriteFile(handle_, out.data() + at, DWORD(out.size() - at), &n, nullptr)) n = 0;
#else
            const ssize_t n = ::send(handle_, out.data() + at, out.size() - at, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
#endif
            if (n <= 0) { close(); return false; }
            at += std::size_t(n);
        }
        return true;
    }

    /// The next whole frame that has arrived; never waits.  Closes the link if it broke.
    bool receive(std::uint32_t& op, std::string& json) {
        char buf[4096];
        while (is_open()) {
#ifdef _WIN32
            DWORD ready = 0, n = 0;
            if (!PeekNamedPipe(handle_, nullptr, 0, nullptr, &ready, nullptr)) { close(); return false; }
            if (ready == 0) break;
            if (!ReadFile(handle_, buf, ready < sizeof buf ? ready : DWORD(sizeof buf), &n, nullptr)) { close(); return false; }
#else
            const ssize_t n = ::recv(handle_, buf, sizeof buf, MSG_DONTWAIT);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (n <= 0) { hung_up_ = true; break; }              // what came before it still counts
#endif
            in_.append(buf, std::size_t(n));
            if (in_.size() > 2 * kMaxFrame) break;
        }
        if (in_.size() >= 8) {
            auto word = [&](std::size_t a) {
                std::uint32_t v = 0;
                for (int i = 3; i >= 0; --i) v = v << 8 | static_cast<unsigned char>(in_[a + std::size_t(i)]);
                return v;
            };
            op = word(0);
            const std::uint32_t size = word(4);
            if (size > kMaxFrame) { close(); return false; }
            if (in_.size() >= 8 + std::size_t(size)) {
                json = in_.substr(8, size);
                in_.erase(0, 8 + std::size_t(size));
                return true;
            }
        }
        if (hung_up_) close();
        return false;
    }

private:
#ifdef _WIN32
    static inline const HANDLE kNone = INVALID_HANDLE_VALUE;
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    bool connect_to(const std::string& path) {
        sockaddr_un addr{};
        std::error_code ec;
        if (path.size() >= sizeof addr.sun_path || !std::filesystem::is_socket(path, ec)) return false;
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) return false;
        const timeval patience{2, 0};
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof patience);
        if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
            ::close(fd);
            return false;
        }
        handle_ = fd;
        hung_up_ = false;
        return true;
    }
    static constexpr int kNone = -1;
    int handle_ = -1;
#endif
    bool hung_up_ = false;
    std::string in_;
};

// --- The thread ---

Discord::Discord(std::string app) : app_(std::move(app)), start_(std::int64_t(std::time(nullptr))) {}

Discord::~Discord() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_one();
    if (thread_.joinable()) thread_.join();
}

void Discord::set_enabled(bool on) {
    {
        std::lock_guard lock(mutex_);
        if (on == enabled_) return;
        enabled_ = on;
        status_ = on ? "Looking for Discord..." : "Off";
    }
    if (on && !thread_.joinable()) thread_ = std::thread([this] { worker(); });
    wake_.notify_one();
}

void Discord::show(const Presence& p) {
    std::lock_guard lock(mutex_);
    if (!(p == wanted_)) wanted_ = p;    // the worker looks twice a second
}

std::string Discord::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

void Discord::set_status(const char* text) {
    std::lock_guard lock(mutex_);
    if (enabled_) status_ = text;
}

void Discord::worker() {
    Link link;
    bool ready = false;                  // the handshake was answered
    Presence shown;
    int nonce = 0;
    Clock::time_point next_try{}, next_send{}, answer_by{};
    for (;;) {
        Presence wanted;
        {
            std::unique_lock lock(mutex_);
            if (!enabled_) {
                link.close();
                wake_.wait(lock, [&] { return stop_ || enabled_; });
                next_try = {};
            } else {
                wake_.wait_for(lock, kPoll, [&] { return stop_ || !enabled_; });
            }
            if (stop_) return;
            if (!enabled_) continue;
            wanted = wanted_;
        }
        const auto now = Clock::now();
        if (!link.is_open()) {
            if (now < next_try) continue;
            next_try = now + kRetry;
            ready = false;
            shown = {};
            if (!link.open() || !link.send(Handshake, "{\"v\":1,\"client_id\":" + quoted(app_) + "}")) {
                set_status("Discord is not running");
                continue;
            }
            answer_by = now + 10s;
        }
        bool refused = false;
        std::uint32_t op = 0;
        for (std::string json; link.receive(op, json);) {
            if (op == Ping) link.send(Pong, json);
            else if (op == Close) { refused = !ready; link.close(); }
            else if (op == Frame && !ready && json.find("\"READY\"") != std::string::npos) {
                ready = true;
                set_status("Connected");
            }
        }
        if (link.is_open() && !ready && now > answer_by) link.close();
        if (!link.is_open()) {
            if (refused) next_try = now + kRefused;
            set_status(refused ? "Discord refused" : "Discord is not running");
            continue;
        }
        if (ready && !wanted.details.empty() && !(wanted == shown) && now >= next_send) {
            if (link.send(Frame, activity_json(wanted, start_, ++nonce))) shown = wanted;
            next_send = now + kSpacing;
        }
    }
}

}  // namespace mmr
