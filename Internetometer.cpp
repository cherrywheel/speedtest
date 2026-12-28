//
// Yandex Internetometer (yandex.ru/internet) test mode.
// Measurement logic based on https://github.com/Master290/internetometer-cli (MIT)
//

#include "Internetometer.h"
#include "json.h"
#include "CaCerts.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>
#include <curl/curl.h>

namespace {

constexpr const char* USER_AGENT = "Mozilla/5.0 (X11; Linux x86_64) SpeedTest++/1.16";
constexpr const char* PROBES_URL = "https://yandex.ru/internet/api/v0/get-probes";
constexpr const char* PAGE_URL   = "https://yandex.ru/internet/";
constexpr int CONCURRENCY        = 4;
constexpr int TEST_SECONDS       = 8;

using Clock = std::chrono::steady_clock;

inline double sec(Clock::time_point t) {
    return std::chrono::duration<double>(Clock::now() - t).count();
}

bool isTrustedProbeUrl(const std::string& url) {
    if (url.compare(0, 8, "https://") != 0) return false;
    size_t end = url.find('/', 8);
    std::string host = url.substr(8, end == std::string::npos ? std::string::npos : end - 8);
    size_t port = host.find(':');
    if (port != std::string::npos) host = host.substr(0, port);
    if (host.empty() || host.find('@') != std::string::npos) return false;

    for (const char* domain : {"yandex.ru", "yandex.net", "yandex.com"}) {
        if (host == domain) return true;
        std::string suffix = std::string(".") + domain;
        if (host.size() > suffix.size() && host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0)
            return true;
    }
    return false;
}

size_t collectBody(void* buf, size_t sz, size_t n, void* p) {
    static_cast<std::string*>(p)->append(static_cast<char*>(buf), sz * n);
    return sz * n;
}

CURL* mkHandle(bool insecure) {
    CURL* c = curl_easy_init();
    if (!c) return nullptr;
    curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 1L);
    curl_easy_setopt(c, CURLOPT_REFERER, "https://yandex.ru/internet");
    // Use the host's own trust store: a static binary carries the CA path of
    // the distro it was built on, which does not exist elsewhere.
    if (!cacerts::bundleFile().empty())
        curl_easy_setopt(c, CURLOPT_CAINFO, cacerts::bundleFile().c_str());
    else if (!cacerts::bundleDir().empty())
        curl_easy_setopt(c, CURLOPT_CAPATH, cacerts::bundleDir().c_str());
    if (insecure) curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    return c;
}

struct Meter {
    std::atomic<unsigned long long> bytes{0};
    Clock::time_point start;
    YandexProgressFn progress;

    double mbps() const {
        double s = sec(start);
        return s > 0 ? (bytes * 8.0) / s / 1e6 : 0.0;
    }

    void add(size_t n) {
        bytes += n;
        if (progress) progress(true, mbps());
    }

    bool expired() const { return sec(start) >= TEST_SECONDS; }
};

size_t discardBody(void*, size_t sz, size_t n, void* p) {
    static_cast<Meter*>(p)->add(sz * n);
    return sz * n;
}

int deadlineProgress(void* p, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<Meter*>(p)->expired() ? 1 : 0;
}

size_t zeroSource(char* buf, size_t sz, size_t n, void* p) {
    size_t len = sz * n;
    memset(buf, 0, len);
    static_cast<Meter*>(p)->add(len);
    return len;
}

double timedGet(CURL* curl, const std::string& url) {
    std::string sink;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collectBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);

    auto t0 = Clock::now();
    if (curl_easy_perform(curl) != CURLE_OK) return -1;

    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    return status == 200 ? sec(t0) * 1000.0 : -1;
}

bool runParallel(Meter& m, const std::function<void(Meter&)>& op, double& result_mbps) {
    m.start = Clock::now();
    std::vector<std::thread> pool;
    pool.reserve(CONCURRENCY);

    for (int i = 0; i < CONCURRENCY; ++i) {
        pool.emplace_back([&m, &op] {
            while (!m.expired()) {
                auto b = m.bytes.load();
                op(m);
                if (m.bytes == b) std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
        });
    }

    for (auto& t : pool) t.join();

    double s = sec(m.start);
    if (s <= 0 || m.bytes == 0) return false;
    result_mbps = (m.bytes * 8.0) / s / 1e6;
    return true;
}

} // namespace

// Cuts the JSON object that follows `key` out of the page's embedded state.
static std::string objectAfter(const std::string& body, const std::string& key) {
    size_t start = body.find(key + "{");
    if (start == std::string::npos) return "";
    start += key.size();

    int depth = 0;
    bool quoted = false;
    for (size_t i = start; i < body.size(); ++i) {
        const char c = body[i];
        if (quoted) {
            if (c == '\\') ++i;
            else if (c == '"') quoted = false;
        } else if (c == '"') {
            quoted = true;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}' && --depth == 0) {
            return body.substr(start, i - start + 1);
        }
    }
    return "";
}

bool yandexGetClient(YandexClient& client, bool insecure) {
    CURL* curl = mkHandle(insecure);
    if (!curl) return false;

    // api/v0/ip answers 127.0.0.1, so the address comes from the page itself.
    std::string body;
    curl_easy_setopt(curl, CURLOPT_URL, PAGE_URL);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collectBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);

    CURLcode code = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (code != CURLE_OK || status != 200) return false;

    auto field = [&body](const std::string& key, const std::string& name) -> std::string {
        const std::string object = objectAfter(body, key);
        if (object.empty()) return "";
        json::JSON node = json::JSON::Load(object);
        return node[name].ToString();
    };

    client.ip = field("\"ip\":", "v4");
    if (client.ip.empty()) client.ip = field("\"ip\":", "v6");
    client.isp    = field("\"isp\":", "operatorName");
    client.region = field("\"clientRegion\":", "name");
    return !client.ip.empty();
}

bool yandexGetProbes(YandexProbes& probes, bool insecure) {
    CURL* curl = mkHandle(insecure);
    if (!curl) return false;

    std::string body;
    struct curl_slist* headers = curl_slist_append(nullptr, "Accept: application/json");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_URL, PROBES_URL);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collectBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);

    CURLcode code = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (code != CURLE_OK || status != 200 || body.empty()) return false;

    json::JSON root = json::JSON::Load(body);

    for (int i = 0; i < root["latency"]["probes"].length(); ++i) {
        std::string u = root["latency"]["probes"][i]["url"].ToString();
        if (isTrustedProbeUrl(u)) probes.latency_urls.push_back(u);
    }

    for (int i = 0; i < root["download"]["probes"].length(); ++i) {
        std::string u = root["download"]["probes"][i]["url"].ToString();
        if (!isTrustedProbeUrl(u)) continue;
        if (probes.download_url.empty() || u.find("100kb") == std::string::npos) probes.download_url = u;
        if (u.find("50mb") != std::string::npos) break;
    }

    if (root["upload"]["probes"].length() > 0) {
        auto& first = root["upload"]["probes"][0u];
        std::string post = first["postUrl"].ToString();
        if (post.empty()) post = first["url"].ToString();
        if (isTrustedProbeUrl(post)) {
            probes.upload_url  = post;
            probes.upload_size = static_cast<long>(first["size"].ToInt());
        }
    }
    if (probes.upload_size < 1024 * 1024) probes.upload_size = 16 * 1024 * 1024;

    return !probes.download_url.empty() || !probes.latency_urls.empty();
}

bool yandexLatency(const YandexProbes& probes, long& ping_ms, long& jitter_ms, bool insecure) {
    if (probes.latency_urls.empty()) return false;

    CURL* curl = mkHandle(insecure);
    if (!curl) return false;

    std::string best_url;
    double best_ms = -1;
    for (const auto& url : probes.latency_urls) {
        double ms = timedGet(curl, url);
        if (ms >= 0 && (best_ms < 0 || ms < best_ms)) {
            best_ms = ms;
            best_url = url;
        }
    }

    if (best_url.empty()) {
        curl_easy_cleanup(curl);
        return false;
    }

    std::vector<double> samples;
    samples.reserve(6);
    for (int i = 0; i < 6; ++i) {
        double ms = timedGet(curl, best_url);
        if (ms >= 0) samples.push_back(ms);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    curl_easy_cleanup(curl);

    if (samples.empty()) return false;

    double min_ms = samples[0], jitter = 0;
    for (double v : samples) if (v < min_ms) min_ms = v;
    for (size_t i = 1; i < samples.size(); ++i)
        jitter += std::abs(samples[i] - samples[i - 1]);

    ping_ms   = static_cast<long>(min_ms + 0.5);
    jitter_ms = samples.size() > 1 ? static_cast<long>(jitter / (samples.size() - 1) + 0.5) : 0;
    return true;
}

bool yandexDownload(const YandexProbes& probes, double& mbps, bool insecure, YandexProgressFn progress) {
    if (probes.download_url.empty()) return false;

    Meter m;
    m.progress = progress;
    std::string url = probes.download_url;

    return runParallel(m, [url, insecure](Meter& meter) {
        CURL* c = mkHandle(insecure);
        if (!c) return;
        curl_easy_setopt(c, CURLOPT_URL, url.c_str());
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, discardBody);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &meter);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, deadlineProgress);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, &meter);
        curl_easy_perform(c);
        curl_easy_cleanup(c);
    }, mbps);
}

bool yandexUpload(const YandexProbes& probes, double& mbps, bool insecure, YandexProgressFn progress) {
    if (probes.upload_url.empty()) return false;

    Meter m;
    m.progress = progress;
    std::string url = probes.upload_url;
    long sz = probes.upload_size;

    return runParallel(m, [url, sz, insecure](Meter& meter) {
        CURL* c = mkHandle(insecure);
        if (!c) return;
        struct curl_slist* headers = curl_slist_append(nullptr, "Origin: https://yandex.ru");
        headers = curl_slist_append(headers, "Content-Type: application/octet-stream");
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(c, CURLOPT_URL, url.c_str());
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_READFUNCTION, zeroSource);
        curl_easy_setopt(c, CURLOPT_READDATA, &meter);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(sz));
        std::string sink;
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, collectBody);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, deadlineProgress);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, &meter);
        curl_easy_perform(c);
        curl_slist_free_all(headers);
        curl_easy_cleanup(c);
    }, mbps);
}
