#include "http.hpp"

#ifdef __ANDROID__
#include <SDL.h>
#include <jni.h>
#else
#include <curl/curl.h>
#endif

namespace mmr {

#ifdef __ANDROID__

void Http::global_init() {}
void Http::global_cleanup() {}
Http::Http() = default;
Http::~Http() = default;

// MoonlightActivity.httpRequest(url, userAgent, post, contentType, timeoutMs, maxBytes) returns
// the status followed by a newline and the body, or null when no answer came.  SDL attaches this
// thread to Java; the class comes from the activity, since FindClass can't see the app's classes
// from a thread of our own.
Http::Result Http::request(const std::string& url, const std::string& user_agent, const std::string& post,
                           const std::string& content_type, long timeout_seconds, long max_bytes) {
    Result r;
    auto* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity) return r;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = cls ? env->GetStaticMethodID(cls, "httpRequest", "(Ljava/lang/String;Ljava/lang/String;[BLjava/lang/String;II)[B") : nullptr;
    if (m) {
        jstring jurl = env->NewStringUTF(url.c_str());
        jstring jagent = env->NewStringUTF(user_agent.c_str());
        jstring jtype = env->NewStringUTF(content_type.c_str());
        jbyteArray jpost = nullptr;
        if (!post.empty()) {
            jpost = env->NewByteArray(jsize(post.size()));
            env->SetByteArrayRegion(jpost, 0, jsize(post.size()), reinterpret_cast<const jbyte*>(post.data()));
        }
        auto answer = static_cast<jbyteArray>(env->CallStaticObjectMethod(cls, m, jurl, jagent, jpost, jtype,
                                                                          jint(timeout_seconds * 1000), jint(max_bytes)));
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            answer = nullptr;
        }
        if (answer) {
            const jsize n = env->GetArrayLength(answer);
            std::string all(std::size_t(n), '\0');
            env->GetByteArrayRegion(answer, 0, n, reinterpret_cast<jbyte*>(all.data()));
            env->DeleteLocalRef(answer);
            if (const auto nl = all.find('\n'); nl != std::string::npos) {
                r.ok = true;
                r.code = std::strtol(all.c_str(), nullptr, 10);
                r.body = all.substr(nl + 1);
            }
        }
        if (jpost) env->DeleteLocalRef(jpost);
        env->DeleteLocalRef(jtype);
        env->DeleteLocalRef(jagent);
        env->DeleteLocalRef(jurl);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return r;
}

#else

namespace {
std::size_t append(char* data, std::size_t size, std::size_t count, void* out) {
    static_cast<std::string*>(out)->append(data, size * count);
    return size * count;
}
}  // namespace

void Http::global_init() { curl_global_init(CURL_GLOBAL_DEFAULT); }
void Http::global_cleanup() { curl_global_cleanup(); }
Http::Http() : handle_(curl_easy_init()) {}
Http::~Http() {
    if (handle_) curl_easy_cleanup(static_cast<CURL*>(handle_));
}

Http::Result Http::request(const std::string& url, const std::string& user_agent, const std::string& post,
                           const std::string& content_type, long timeout_seconds, long max_bytes) {
    Result r;
    auto* curl = static_cast<CURL*>(handle_);
    if (!curl) return r;
    curl_easy_reset(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, user_agent.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds);
    if (max_bytes > 0) curl_easy_setopt(curl, CURLOPT_MAXFILESIZE, max_bytes);
#ifdef _WIN32
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, long(CURLSSLOPT_NATIVE_CA));   // Windows' certificate store
#endif
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &r.body);
    curl_slist* headers = nullptr;
    if (!post.empty()) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post.c_str());
        const std::string type = "Content-Type: " + (content_type.empty() ? std::string("application/x-www-form-urlencoded") : content_type);
        headers = curl_slist_append(headers, type.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    }
    if (curl_easy_perform(curl) == CURLE_OK) {
        r.ok = true;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &r.code);
    } else {
        r.body.clear();
    }
    curl_slist_free_all(headers);
    return r;
}

#endif

}  // namespace mmr
