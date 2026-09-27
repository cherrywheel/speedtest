//
// Netflix fast.com test mode.
// Talks to the fast.com API directly, where https://github.com/sindresorhus/fast-cli
// drives the web page in a headless Chromium, so no browser is needed.
//

#include "FastCom.h"
#include "json.h"
#include "CaCerts.h"
#include "SpeedTestConfig.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#include <curl/curl.h>

namespace {

constexpr const char* HOME_URL = "https://fast.com/";
constexpr const char* API_URL  = "https://api.fast.com/netflix/speedtest/v2?https=true&urlCount=5&token=";

// The token fast.com has shipped in its app bundle for years. A freshly scraped
// one is tried first; this keeps the mode working if the page layout changes.
constexpr const char* KNOWN_TOKEN = "YXNkZmFzZGxmbnNkYWZoYXNkZmhrYWxm";

constexpr int    TEST_SECONDS      = 10;
constexpr double WARMUP_SECONDS    = 2;     // TCP slow start, left out of the result
constexpr size_t MAX_CONNECTIONS   = 8;
constexpr int    PROBE_INTERVAL_MS = 200;
constexpr int    LATENCY_SAMPLES   = 5;

constexpr unsigned long long DOWNLOAD_CHUNK   = 25ULL * 1024 * 1024;
constexpr unsigned long long UPLOAD_MIN_CHUNK = 256ULL * 1024;
constexpr unsigned long long UPLOAD_MAX_CHUNK = 25ULL * 1024 * 1024;

using Clock = std::chrono::steady_clock;

inline double sec(Clock::time_point t) {
    return std::chrono::duration<double>(Clock::now() - t).count();
}

inline bool isSuccess(long status) {
    return status == 200 || status == 206;
}

std::string hostOf(const std::string& url) {
    size_t begin = url.find("://");
    if (begin == std::string::npos) return "";
    begin += 3;
    size_t end = url.find_first_of("/?#", begin);
    std::string host = url.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
    if (host.find('@') != std::string::npos) return "";
    size_t port = host.find(':');
    return port == std::string::npos ? host : host.substr(0, port);
}

// Targets come from the API response, so only HTTPS URLs on Netflix's Open
// Connect hosts are accepted, and redirects are never followed from them.
bool isOpenConnectUrl(const std::string& url) {
    if (url.compare(0, 8, "https://") != 0) return false;
    std::string host = hostOf(url);
    const std::string suffix = ".nflxvideo.net";
    return host.size() > suffix.size()
           && host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// .../speedtest?c=.. -> .../speedtest/range/0-N?c=.. (N is the last byte, inclusive)
std::string rangeUrl(const std::string& url, unsigned long long last_byte) {
    size_t query = url.find('?');
    std::string path = url.substr(0, query);
    if (!path.empty() && path.back() == '/') path.pop_back();
    return path + "/range/0-" + std::to_string(last_byte)
           + (query == std::string::npos ? "" : url.substr(query));
}

size_t collectBody(void* buf, size_t sz, size_t n, void* p) {
    static_cast<std::string*>(p)->append(static_cast<char*>(buf), sz * n);
    return sz * n;
}

size_t discardBody(void*, size_t sz, size_t n, void*) {
    return sz * n;
}

CURL* mkHandle(bool insecure) {
    CURL* c = curl_easy_init();
    if (!c) return nullptr;
    curl_easy_setopt(c, CURLOPT_USERAGENT, SPEED_TEST_USER_AGENT);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 1L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, static_cast<long>(SPEED_TEST_CONNECT_TIMEOUT_SEC));
    curl_easy_setopt(c, CURLOPT_REFERER, HOME_URL);
    // Use the host's own trust store: a static binary carries the CA path of
    // the distro it was built on, which does not exist elsewhere.
    if (!cacerts::bundleFile().empty())
        curl_easy_setopt(c, CURLOPT_CAINFO, cacerts::bundleFile().c_str());
    else if (!cacerts::bundleDir().empty())
        curl_easy_setopt(c, CURLOPT_CAPATH, cacerts::bundleDir().c_str());
    if (insecure) curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    return c;
}

// Plain GET of a small document. Returns the HTTP status, 0 when the request
// never got an answer (then `error` holds curl's reason).
long fetch(const std::string& url, std::string& body, bool insecure, std::string& error) {
    CURL* c = mkHandle(insecure);
    if (!c) return 0;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, collectBody);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 15L);

    long status = 0;
    CURLcode code = curl_easy_perform(c);
    if (code == CURLE_OK)
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    else
        error = curl_easy_strerror(code);
    curl_easy_cleanup(c);
    return status;
}

// The API token lives in the page's app bundle: <script src="/app-1a2b3c.js">
// and inside it `token:"..."`.
std::string scrapeToken(bool insecure) {
    std::string html, js, ignored;
    if (fetch(HOME_URL, html, insecure, ignored) != 200) return "";

    std::string script;
    for (size_t at = html.find("/app-"); at != std::string::npos && script.empty(); at = html.find("/app-", at + 1)) {
        size_t end = at + 5;
        while (end < html.size() && isalnum(static_cast<unsigned char>(html[end]))) end++;
        if (end > at + 5 && html.compare(end, 3, ".js") == 0)
            script = html.substr(at, end + 3 - at);
    }
    if (script.empty()) return "";

    if (fetch(std::string("https://fast.com") + script, js, insecure, ignored) != 200) return "";

    size_t at = js.find("token:\"");
    if (at == std::string::npos) return "";
    at += 7;
    size_t end = at;
    while (end < js.size() && isalnum(static_cast<unsigned char>(js[end]))) end++;
    return end > at && end < js.size() && js[end] == '"' ? js.substr(at, end - at) : "";
}

// Time to first byte of a zero-length range request: one round trip plus the
// server's turnaround. -1 when it failed, or when it had to open a connection
// first, since a TCP/TLS handshake would inflate the sample several times over.
double httpPing(CURL* c, const std::string& url) {
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, discardBody);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 5L);

    if (curl_easy_perform(c) != CURLE_OK) return -1;

    long status = 0, connects = 0;
    curl_off_t pre = 0, first_byte = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_getinfo(c, CURLINFO_NUM_CONNECTS, &connects);
    curl_easy_getinfo(c, CURLINFO_PRETRANSFER_TIME_T, &pre);
    curl_easy_getinfo(c, CURLINFO_STARTTRANSFER_TIME_T, &first_byte);

    if (!isSuccess(status) || connects > 0) return -1;
    return (first_byte - pre) / 1000.0;
}

// Bytes moved across all connections, with the first seconds of ramp-up kept
// apart so the result reflects the link at full speed.
struct Meter {
    std::atomic<unsigned long long> bytes{0};
    Clock::time_point start;
    FastProgressFn progress;

    // 0: warming up, 1: one thread is recording the snapshot, 2: snapshot ready.
    std::atomic<int> warm{0};
    unsigned long long warm_bytes = 0;
    double warm_at = 0;

    std::atomic<int> accepted{0};   // requests the server completed with 2xx
    std::atomic<int> rejected{0};   // requests it answered with an error status
    std::mutex mtx;
    std::string error;

    bool expired() const { return sec(start) >= TEST_SECONDS; }

    double mbps() const {
        double now = sec(start);
        if (warm.load() == 2 && now - warm_at > 0.5)
            return (bytes.load() - warm_bytes) * 8.0 / (now - warm_at) / 1e6;
        return now > 0 ? bytes.load() * 8.0 / now / 1e6 : 0.0;
    }

    void add(size_t n) {
        unsigned long long total = bytes += n;
        int cold = 0;
        if (sec(start) >= WARMUP_SECONDS && warm.compare_exchange_strong(cold, 1)) {
            warm_bytes = total;
            warm_at = sec(start);
            warm = 2;
        }
        if (progress) progress(true, mbps());
    }

    void fail(const std::string& why) {
        {
            std::lock_guard<std::mutex> lock(mtx);
            if (error.empty()) error = why;
        }
        if (progress) progress(false, mbps());
    }

    void reject(long status) {
        rejected++;
        fail("server answered HTTP " + std::to_string(status));
    }
};

int abortAtDeadline(void* p, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<Meter*>(p)->expired() ? 1 : 0;
}

// Only bytes of a successful response count: an error page is not throughput.
struct Sink {
    Meter* meter;
    CURL* curl;
    bool checked;
    long status;
};

size_t countBody(void* buf, size_t sz, size_t n, void* p) {
    (void)buf;
    auto* sink = static_cast<Sink*>(p);
    if (!sink->checked) {
        curl_easy_getinfo(sink->curl, CURLINFO_RESPONSE_CODE, &sink->status);
        sink->checked = true;
    }
    if (!isSuccess(sink->status)) return 0;
    sink->meter->add(sz * n);
    return sz * n;
}

struct Source {
    Meter* meter;
    unsigned long long left;
};

// Incompressible filler, so no middlebox can make the upload look faster.
const std::vector<char>& payload() {
    static const std::vector<char> block = [] {
        std::vector<char> b(64 * 1024);
        unsigned int x = 2463534242u;
        for (auto& ch : b) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            ch = static_cast<char>(x & 0xff);
        }
        return b;
    }();
    return block;
}

size_t fillBody(char* buf, size_t sz, size_t n, void* p) {
    auto* src = static_cast<Source*>(p);
    const auto& block = payload();
    size_t len = static_cast<size_t>(std::min<unsigned long long>(
            std::min(sz * n, block.size()), src->left));
    memcpy(buf, block.data(), len);
    src->left -= len;
    src->meter->add(len);
    return len;
}

void downloadWorker(const std::string& url, bool insecure, Meter& m) {
    CURL* c = mkHandle(insecure);
    if (!c) return;
    const std::string target = rangeUrl(url, DOWNLOAD_CHUNK - 1);

    while (!m.expired()) {
        Sink sink{&m, c, false, 0};
        curl_easy_setopt(c, CURLOPT_URL, target.c_str());
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, countBody);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, abortAtDeadline);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, &m);

        CURLcode code = curl_easy_perform(c);
        if (code == CURLE_OK)
            curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &sink.status);

        if (code == CURLE_ABORTED_BY_CALLBACK)
            break;
        if ((code == CURLE_OK || code == CURLE_WRITE_ERROR) && !isSuccess(sink.status)) {
            m.reject(sink.status);
            break;   // this server refuses us, the other connections carry on
        }
        if (code != CURLE_OK) {
            m.fail(curl_easy_strerror(code));
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        m.accepted++;
    }
    curl_easy_cleanup(c);
}

void uploadWorker(const std::string& url, bool insecure, Meter& m) {
    CURL* c = mkHandle(insecure);
    if (!c) return;

    struct curl_slist* headers = curl_slist_append(nullptr, "Content-Type: application/octet-stream");
    headers = curl_slist_append(headers, "Origin: https://fast.com");
    headers = curl_slist_append(headers, "Expect:");   // no 100-continue round trip per chunk

    // Small first, so even a slow line completes a request and proves the
    // server takes uploads; then larger, so per-request overhead stays small.
    unsigned long long chunk = UPLOAD_MIN_CHUNK;

    while (!m.expired()) {
        const std::string target = rangeUrl(url, chunk - 1);
        Source src{&m, chunk};
        curl_easy_setopt(c, CURLOPT_URL, target.c_str());
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(c, CURLOPT_POST, 1L);
        curl_easy_setopt(c, CURLOPT_READFUNCTION, fillBody);
        curl_easy_setopt(c, CURLOPT_READDATA, &src);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(chunk));
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, discardBody);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, abortAtDeadline);
        curl_easy_setopt(c, CURLOPT_XFERINFODATA, &m);

        CURLcode code = curl_easy_perform(c);
        long status = 0;
        if (code == CURLE_OK)
            curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);

        if (code == CURLE_ABORTED_BY_CALLBACK)
            break;
        if (code == CURLE_OK && !isSuccess(status)) {
            m.reject(status);
            break;
        }
        if (code != CURLE_OK) {
            m.fail(curl_easy_strerror(code));
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        m.accepted++;
        chunk = std::min(chunk * 2, UPLOAD_MAX_CHUNK);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
}

void loadedLatencyProbe(const std::string& url, bool insecure, const std::atomic<bool>& running,
                        std::vector<double>& samples) {
    CURL* c = mkHandle(insecure);
    if (!c) return;
    while (running) {
        double ms = httpPing(c, url);
        if (ms >= 0) samples.push_back(ms);
        for (int waited = 0; waited < PROBE_INTERVAL_MS && running; waited += 50)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    curl_easy_cleanup(c);
}

using Worker = void (*)(const std::string&, bool, Meter&);

bool runTransfer(const FastSession& session, Worker worker, double& mbps, TransferStats& stats,
                 std::string& error, bool insecure, FastProgressFn progress) {
    if (session.targets.empty()) {
        error = "no test servers";
        return false;
    }

    Meter m;
    m.progress = progress;
    m.start = Clock::now();

    std::atomic<bool> running(true);
    std::vector<double> loaded;
    std::thread probe(loadedLatencyProbe, rangeUrl(session.targets[session.best].url, 0), insecure,
                      std::cref(running), std::ref(loaded));

    // Spread the connections over every target, like the web client does.
    size_t connections = fastConnections(session);
    std::vector<std::thread> pool;
    for (size_t i = 0; i < connections; ++i)
        pool.emplace_back(worker, session.targets[i % session.targets.size()].url, insecure, std::ref(m));
    for (auto& t : pool) t.join();
    double result = m.mbps();   // before waiting on the probe, which may be mid-request

    running = false;
    probe.join();

    stats.bytes = m.bytes;
    summariseLoaded(loaded, stats);

    // Bytes with no completed request are fine on a slow line (the deadline
    // cut the first one short), but not when the servers turned us away.
    if (m.bytes == 0 || (m.accepted == 0 && m.rejected > 0)) {
        error = m.error.empty() ? "no data transferred" : m.error;
        return false;
    }
    mbps = result;
    return true;
}

} // namespace

bool fastGetTargets(FastSession& session, bool insecure, std::string& error) {
    std::vector<std::string> tokens;
    std::string scraped = scrapeToken(insecure);
    if (!scraped.empty()) tokens.push_back(scraped);
    if (scraped != KNOWN_TOKEN) tokens.push_back(KNOWN_TOKEN);

    std::string body;
    long status = 0;
    for (const auto& token : tokens) {
        body.clear();
        error.clear();
        status = fetch(API_URL + token, body, insecure, error);
        if (status == 200) break;
    }
    if (status != 200) {
        if (error.empty()) error = "fast.com API answered HTTP " + std::to_string(status);
        return false;
    }

    json::JSON root = json::JSON::Load(body);
    json::JSON& targets = root["targets"];
    for (int i = 0; i < targets.length(); ++i) {
        json::JSON& node = targets[static_cast<unsigned>(i)];
        FastTarget target;
        target.url = node["url"].ToString();
        if (!isOpenConnectUrl(target.url)) continue;
        target.host    = hostOf(target.url);
        target.city    = node["location"]["city"].ToString();
        target.country = node["location"]["country"].ToString();
        session.targets.push_back(target);
    }

    json::JSON& client = root["client"];
    session.client_ip      = client["ip"].ToString();
    session.client_isp     = client["isp"].ToString();
    session.client_city    = client["location"]["city"].ToString();
    session.client_country = client["location"]["country"].ToString();

    if (session.targets.empty()) {
        error = "fast.com returned no usable test servers";
        return false;
    }
    return true;
}

bool fastLatency(FastSession& session, double& ping_ms, double& jitter_ms, bool insecure) {
    std::vector<double> best_samples;
    double best_ms = -1;

    for (size_t i = 0; i < session.targets.size(); ++i) {
        CURL* c = mkHandle(insecure);
        if (!c) continue;
        const std::string url = rangeUrl(session.targets[i].url, 0);

        // The first request pays for the handshake and is thrown away by
        // httpPing(); a few extra attempts cover the odd failure.
        std::vector<double> samples;
        for (int attempt = 0; attempt < LATENCY_SAMPLES + 3 && samples.size() < LATENCY_SAMPLES; ++attempt) {
            double ms = httpPing(c, url);
            if (ms >= 0) samples.push_back(ms);
        }
        curl_easy_cleanup(c);

        if (samples.empty()) continue;
        double min_ms = *std::min_element(samples.begin(), samples.end());
        if (best_ms < 0 || min_ms < best_ms) {
            best_ms = min_ms;
            best_samples = samples;
            session.best = i;
        }
    }

    if (best_ms < 0) return false;

    double jitter = 0;
    for (size_t i = 1; i < best_samples.size(); ++i)
        jitter += std::abs(best_samples[i] - best_samples[i - 1]);

    ping_ms   = best_ms;
    jitter_ms = best_samples.size() > 1 ? jitter / (best_samples.size() - 1) : 0;
    return true;
}

size_t fastConnections(const FastSession& session) {
    return std::min(MAX_CONNECTIONS, std::max<size_t>(2, session.targets.size() * 2));
}

bool fastDownload(const FastSession& session, double& mbps, TransferStats& stats, std::string& error,
                  bool insecure, FastProgressFn progress) {
    return runTransfer(session, downloadWorker, mbps, stats, error, insecure, progress);
}

bool fastUpload(const FastSession& session, double& mbps, TransferStats& stats, std::string& error,
                bool insecure, FastProgressFn progress) {
    return runTransfer(session, uploadWorker, mbps, stats, error, insecure, progress);
}
