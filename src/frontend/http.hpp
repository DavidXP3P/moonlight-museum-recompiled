// Blocking HTTP requests for the achievements' worker thread: libcurl on PCs, Java's
// HttpURLConnection on Android (through MoonlightActivity.httpRequest).
#pragma once

#include <string>

namespace mmr {

class Http {
public:
    struct Result {
        bool ok = false;                     // an answer came (any status)
        long code = 0;                       // its HTTP status
        std::string body;
    };

    static void global_init();               // once, before any thread makes a request
    static void global_cleanup();

    Http();
    ~Http();
    Http(const Http&) = delete;
    Http& operator=(const Http&) = delete;

    /// A GET, or a POST when `post` isn't empty.  `max_bytes` 0: no limit.
    Result request(const std::string& url, const std::string& user_agent, const std::string& post = {},
                   const std::string& content_type = {}, long timeout_seconds = 30, long max_bytes = 0);

private:
    void* handle_ = nullptr;                 // the curl handle (PCs)
};

}  // namespace mmr
