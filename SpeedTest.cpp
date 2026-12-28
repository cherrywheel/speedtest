#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iomanip>
#include <atomic>
#include <locale>
#include <sstream>
#include "SpeedTest.h"
#include "MD5Util.h"
#include "CaCerts.h"
#include <netdb.h>
#include "json.h"


SpeedTest::SpeedTest(const std::string& minServerVersion):
        mLatency(0),
        mUploadSpeed(0),
        mDownloadSpeed(0) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    mIpInfo = IPInfo();
    mServerList = std::vector<ServerInfo>();
    mMinSupportedServer = minServerVersion;
}

SpeedTest::~SpeedTest() {
    curl_global_cleanup();
    mServerList.clear();
}

bool SpeedTest::ipInfo(IPInfo& info) {

    if (!mIpInfo.ip_address.empty()){
        info = mIpInfo;
        return true;
    }

    std::stringstream oss;
    auto code = httpGet(SPEED_TEST_IP_INFO_API_URL, oss);
    if (code != CURLE_OK)
        mLastError = curl_easy_strerror(code);

    if (code == CURLE_OK){
        auto values = SpeedTest::parseJSON(oss.str());
        mIpInfo = IPInfo();
        try {
            mIpInfo.ip_address = values["ip_address"];
            mIpInfo.isp = values["isp"];
            mIpInfo.lat = std::stof(values["lat"]);
            mIpInfo.lon = std::stof(values["lon"]);
            mIpInfo.city = values["city"];
            mIpInfo.country_code = values["country_code"];
        } catch(...) {}
        crossCheckLocation(mIpInfo, values["country"]);
        if (mHasLocation) {
            mIpInfo.lat = mLocationLat;
            mIpInfo.lon = mLocationLon;
        }
        values.clear();
        oss.clear();
        info = mIpInfo;
        return true;
    }

    return false;
}

// GeoIP databases can place an address on the wrong continent (a VPS range that
// changed hands), and then every "nearby" server is an ocean away. A second
// database is asked as well; when the two are far apart and name different
// countries, the country Cloudflare sees decides. Any failure here leaves the
// first answer as it was.
void SpeedTest::crossCheckLocation(IPInfo& info, const std::string& country) {
    const float  far_apart_km = 500;
    const long   timeout_sec  = 5;

    std::stringstream oss;
    if (httpGet(SPEED_TEST_IP_INFO_ALT_API_URL, oss, nullptr, timeout_sec) != CURLE_OK)
        return;

    IPInfo other = IPInfo();
    std::string other_country;
    try {
        json::JSON obj = json::JSON::Load(oss.str());
        if (!obj["success"].ToBool())
            return;
        other.lat          = std::stof(obj["latitude"].dump());
        other.lon          = std::stof(obj["longitude"].dump());
        other.city         = obj["city"].ToString();
        other.country_code = obj["country_code"].ToString();
        other_country      = obj["country"].ToString();
    } catch(...) {
        return;
    }
    if (other.country_code.empty())
        return;

    const bool same_country = info.country_code.empty() ? country == other_country
                                                        : info.country_code == other.country_code;
    if (same_country){
        info.country_code = other.country_code;
        return;
    }

    const bool unknown = info.lat == 0 && info.lon == 0;
    if (!unknown && harversine(std::make_pair(info.lat, info.lon), std::make_pair(other.lat, other.lon)) < far_apart_km)
        return;

    std::stringstream trace;
    if (!unknown){
        if (httpGet(SPEED_TEST_IP_COUNTRY_URL, trace, nullptr, timeout_sec) != CURLE_OK)
            return;
        if (("\n" + trace.str()).find("\nloc=" + other.country_code + "\n") == std::string::npos)
            return;
    }

    info.lat          = other.lat;
    info.lon          = other.lon;
    info.city         = other.city;
    info.country_code = other.country_code;
}

void SpeedTest::setLocation(float lat, float lon) {
    mHasLocation = true;
    mLocationLat = lat;
    mLocationLon = lon;
    // Already looked up: the cached copy must reflect the override too.
    if (!mIpInfo.ip_address.empty()) {
        mIpInfo.lat = lat;
        mIpInfo.lon = lon;
    }
}

const std::vector<ServerInfo>& SpeedTest::serverList() {
    if (!mServerList.empty())
        return mServerList;

    int http_code = 0;

    // speedtest.net picks the servers from its own GeoIP of the caller, which can
    // be far off (a VPS in one country can be placed in another). Passing our
    // coordinates makes it return the servers around the place we know we are in.
    std::string url = SPEED_TEST_SERVER_LIST_JSON_URL;
    IPInfo info;
    if (ipInfo(info) && (info.lat != 0 || info.lon != 0)) {
        std::ostringstream coords;
        coords.imbue(std::locale::classic());
        coords << std::fixed << std::setprecision(4) << "&lat=" << info.lat << "&lon=" << info.lon;
        url += coords.str();
    }

    // The JSON endpoint returns every server around the client (~70), while the
    // legacy XML one only ever returns the 10 it picks itself. Keep the latter
    // as a fallback in case the JSON API changes shape or gets blocked.
    if (fetchServersJson(url, mServerList, http_code) && !mServerList.empty()){
        return mServerList;
    }

    if (fetchServers(SPEED_TEST_SERVER_LIST_URL, mServerList, http_code) && http_code == 200){
        return mServerList;
    }
    return mServerList;
}

bool SpeedTest::fetchServersJson(const std::string &url, std::vector<ServerInfo> &target, int &http_code) {
    std::stringstream oss;
    target.clear();

    CURL* curl = curl_easy_init();
    auto cres = httpGet(url, oss, curl, 20);

    int req_status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &req_status);
    curl_easy_cleanup(curl);

    http_code = req_status;
    if (cres != CURLE_OK || http_code != 200)
        return false;

    IPInfo ipInfo;
    if (!SpeedTest::ipInfo(ipInfo))
        return false;

    json::JSON list = json::JSON::Load(oss.str());
    if (list.length() < 1)
        return false;

    for (int i = 0; i < list.length(); i++) {
        json::JSON& node = list[static_cast<unsigned>(i)];
        auto info = ServerInfo();

        info.url          = node["url"].ToString();
        info.host         = node["host"].ToString();
        info.name         = node["name"].ToString();
        info.country      = node["country"].ToString();
        info.country_code = node["cc"].ToString();
        info.sponsor      = node["sponsor"].ToString();

        // The API sends lat/lon/id as strings, but tolerate plain numbers too.
        std::string id  = node["id"].ToString();
        std::string lat = node["lat"].ToString();
        std::string lon = node["lon"].ToString();

        info.id  = id.empty() ? node["id"].ToInt() : std::atoi(id.c_str());
        info.lat = lat.empty() ? static_cast<float>(node["lat"].ToFloat()) : std::atof(lat.c_str());
        info.lon = lon.empty() ? static_cast<float>(node["lon"].ToFloat()) : std::atof(lon.c_str());

        if (info.host.empty())
            continue;

        info.distance = harversine(std::make_pair(ipInfo.lat, ipInfo.lon), std::make_pair(info.lat, info.lon));
        target.push_back(info);
    }

    std::sort(target.begin(), target.end(), [](const ServerInfo &a, const ServerInfo &b) -> bool {
        return a.distance < b.distance;
    });
    return !target.empty();
}


std::vector<ServerInfo> SpeedTest::serversMatching(const std::string& query) {
    CURL* escaper = curl_easy_init();
    char* escaped = curl_easy_escape(escaper, query.c_str(), static_cast<int>(query.size()));
    std::string url = std::string(SPEED_TEST_SERVER_LIST_JSON_URL) + "&search=" + (escaped ? escaped : "");
    if (escaped)
        curl_free(escaped);
    curl_easy_cleanup(escaper);

    std::vector<ServerInfo> found;
    int http_code = 0;
    fetchServersJson(url, found, http_code);
    return found;
}

const ServerInfo SpeedTest::bestServer(const int sample_size, std::function<void(bool)> cb) {
    return bestServerWithin(serverList(), sample_size, cb);
}

// Same as bestServer(), but restricted to an explicit candidate list
// (e.g. only the servers sitting in the city the caller asked for).
const ServerInfo SpeedTest::bestServerWithin(const std::vector<ServerInfo> &candidates, const int sample_size,
                                             std::function<void(bool)> cb) {
    if (candidates.empty())
        return ServerInfo();

    auto best = findBestServerWithin(candidates, mLatency, sample_size, cb);
    SpeedTestClient client = SpeedTestClient(best);
    testLatency(client, SPEED_TEST_LATENCY_SAMPLE_SIZE, mLatency);
    client.close();
    return best;
}

bool SpeedTest::setServer(ServerInfo& server){
    SpeedTestClient client = SpeedTestClient(server);
    if (client.connect() && client.versionAtLeast(mMinSupportedServer)){
        if (!testLatency(client, SPEED_TEST_LATENCY_SAMPLE_SIZE, mLatency)){
            return false;
        }
    } else {
        client.close();
        return false;
    }
    client.close();
    return true;

}

bool SpeedTest::downloadSpeed(const ServerInfo &server, const TestConfig &config, double& result,
                              std::function<void(bool, double)> cb, TransferStats* stats) {
    opFn pfunc = &SpeedTestClient::download;
    mDownloadSpeed = execute(server, config, pfunc, cb, stats);
    result = mDownloadSpeed;
    return true;
}

bool SpeedTest::uploadSpeed(const ServerInfo &server, const TestConfig &config, double& result,
                            std::function<void(bool, double)> cb, TransferStats* stats) {
    opFn pfunc = &SpeedTestClient::upload;
    mUploadSpeed = execute(server, config, pfunc, cb, stats);
    result = mUploadSpeed;
    return true;
}

const std::string &SpeedTest::lastError() const {
    return mLastError;
}

const long &SpeedTest::latency() {
    return mLatency;
}

bool SpeedTest::jitter(const ServerInfo &server, long& result, const int sample) {
    auto client = SpeedTestClient(server);
    double current_jitter = 0;
    long previous_ms =  LONG_MAX;
    if (client.connect()){
        for (int i = 0; i < sample; i++){
            long ms = 0;
            if (client.ping(ms)){
                if (previous_ms == LONG_MAX) {
                    previous_ms = ms;
                } else {
                    current_jitter += std::abs(previous_ms - ms);
                }
            }
        }
        client.close();
    } else {
        return false;
    }

    result = (long) std::floor(current_jitter / sample);
    return true;
}


// Line quality: a burst of pings against one server, reporting the spread,
// the jitter and how many replies never came back.
bool SpeedTest::lineQuality(const ServerInfo &server, QualityResult &result, const int samples,
                            std::function<void(bool)> cb) {
    auto client = SpeedTestClient(server);
    if (!client.connect())
        return false;

    std::vector<double> rtts;
    int sent = 0;

    for (int i = 0; i < samples; i++){
        long microsec = 0;
        sent++;

        if (client.pingMicros(microsec)){
            rtts.push_back(microsec / 1000.0);
            if (cb)
                cb(true);
            continue;
        }

        // A failed ping closes the socket: reconnect so the rest of the burst
        // still gets measured, and count this one as lost.
        if (cb)
            cb(false);
        client.close();
        if (!client.connect())
            break;
    }
    client.close();

    if (rtts.empty())
        return false;

    double sum = 0, min = rtts[0], max = rtts[0];
    for (auto rtt : rtts){
        sum += rtt;
        if (rtt < min) min = rtt;
        if (rtt > max) max = rtt;
    }

    double jitter_sum = 0;
    for (size_t i = 1; i < rtts.size(); i++)
        jitter_sum += std::abs(rtts[i] - rtts[i - 1]);

    result.sent      = sent;
    result.received  = static_cast<int>(rtts.size());
    result.min_ms    = min;
    result.max_ms    = max;
    result.avg_ms    = sum / rtts.size();
    result.jitter_ms = rtts.size() > 1 ? jitter_sum / (rtts.size() - 1) : 0;
    result.loss_pct  = sent > 0 ? (100.0 * (sent - result.received)) / sent : 0;
    return true;
}

bool SpeedTest::share(const ServerInfo& server, std::string& image_url) {
    std::stringstream hash;
    hash << std::setprecision(0) << std::fixed << mLatency
    << "-" << std::setprecision(2) << std::fixed << (mUploadSpeed * 1000)
    << "-" << std::setprecision(2) << std::fixed << (mDownloadSpeed * 1000)
    << "-" << SPEED_TEST_API_KEY;
    std::string hex_digest = MD5Util::hexDigest(hash.str());
    std::stringstream post_data;
    post_data << "download=" << std::setprecision(2) << std::fixed << (mDownloadSpeed * 1000) << "&";
    post_data << "ping=" << std::setprecision(0) << std::fixed << mLatency << "&";
    post_data << "upload=" << std::setprecision(2) << std::fixed << (mUploadSpeed * 1000) << "&";
    post_data << "pingselect=1&";
    post_data << "recommendedserverid=" << server.id << "&";
    post_data << "accuracy=1&";
    post_data << "serverid=" << server.id << "&";
    post_data << "hash=";
    post_data << hex_digest;

    std::stringstream result;
    CURL *c = curl_easy_init();
    curl_easy_setopt(c, CURLOPT_REFERER, SPEED_TEST_API_REFERER);
    auto cres = SpeedTest::httpPost(SPEED_TEST_API_URL, post_data.str(), result, c);
    long http_code = 0;
    image_url.clear();
    if (cres == CURLE_OK){
        curl_easy_getinfo(c, CURLINFO_HTTP_CODE, &http_code);
        if (http_code == 200 && !result.str().empty()){
            auto data = SpeedTest::parseQueryString(result.str());
            if (data.count("resultid") == 1){
                image_url = "http://www.speedtest.net/result/" + data["resultid"] + ".png";
            }

        }
    }

    curl_easy_cleanup(c);
    return !image_url.empty();
}

// private

// Pings the server on its own connection until `running` drops, so the samples
// show the latency a saturated link adds on top of the idle ping. The socket
// timeout keeps a server that stops answering from holding up the test.
static void sampleLoadedLatency(const ServerInfo &server, const std::atomic<bool> &running,
                                std::vector<double> &samples) {
    auto client = SpeedTestClient(server);
    client.setTimeout(3);

    while (running){
        long microsec = 0;
        if (client.connect() && client.pingMicros(microsec))
            samples.push_back(microsec / 1000.0);

        for (int i = 0; i < 4 && running; i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    client.close();
}

// Runs the transfer on every connection and returns the throughput in Mbit/s:
// bytes moved by all of them together over wall-clock time. The first seconds
// (TCP slow start) and the tail, where connections finish one by one and the
// link is no longer full, are left out.
double SpeedTest::execute(const ServerInfo &server, const TestConfig &config, const opFn &pfunc,
                          std::function<void(bool, double)> cb, TransferStats* stats) {
    typedef std::chrono::steady_clock Clock;
    const long ramp_ms       = 2000;
    const long min_window_us = 1000000;

    // Bytes moved at a moment in time, in microseconds since the start.
    struct Mark { long us; unsigned long long bytes; };

    std::vector<std::thread> workers;
    std::mutex mtx;
    std::atomic<unsigned long long> moved(0);
    const auto wall_start = Clock::now();

    auto mark = [&moved, &wall_start]() -> Mark {
        Mark m;
        m.us    = static_cast<long>(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - wall_start).count());
        m.bytes = moved;
        return m;
    };
    // Bits per microsecond == Mbit/s.
    auto rate = [](const Mark &from, const Mark &to) -> double {
        return to.us > from.us ? ((to.bytes - from.bytes) * 8.0) / (to.us - from.us) : 0.0;
    };

    const Mark origin = {0, 0};
    Mark ramped       = origin;   // taken once the ramp-up is over
    Mark first_done   = origin;   // taken when the first connection finishes
    bool has_ramped = false, has_done = false;

    auto live_speed = [&]() -> double {
        std::lock_guard<std::mutex> lock(mtx);
        Mark now = mark();
        if (!has_ramped && now.us >= ramp_ms * 1000){
            ramped     = now;
            has_ramped = true;
        }
        return rate(has_ramped && now.us - ramped.us >= min_window_us ? ramped : origin, now);
    };

    std::atomic<bool> transferring(true);
    std::vector<double> loaded_samples;
    std::thread prober;
    if (stats)
        prober = std::thread(sampleLoadedLatency, std::cref(server), std::cref(transferring), std::ref(loaded_samples));

    // Takes the ramp mark on time and keeps the progress line moving, however
    // long a single chunk takes.
    std::thread ticker([&]() {
        while (transferring){
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            double now = live_speed();
            if (cb && transferring)
                cb(true, now);
        }
    });

    for (int i = 0; i < config.concurrency; i++) {
        workers.push_back(std::thread([&]() {
            long curr_size = config.start_size;

            auto spClient = SpeedTestClient(server);
            spClient.setByteCounter(&moved);

            if (!spClient.connect()) {
                if (cb)
                    cb(false, live_speed());
                return;
            }

            auto start = Clock::now();
            bool ok = false;
            while (curr_size < config.max_size){
                long op_time = 0;
                ok = (spClient.*pfunc)(curr_size, config.buff_size, op_time);
                if (!ok && cb)
                    cb(false, live_speed());
                curr_size += config.incr_size;
                if (std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count() > config.min_test_time_ms)
                    break;
            }

            // A connection that broke says nothing about when the link
            // stopped being full, so only a clean finish closes the window.
            if (ok){
                std::lock_guard<std::mutex> lock(mtx);
                if (!has_done){
                    first_done = mark();
                    has_done   = true;
                }
            }
            spClient.close();
        }));
    }
    for (auto &t : workers){
        t.join();
    }
    const Mark finish = mark();

    transferring = false;
    ticker.join();
    if (prober.joinable())
        prober.join();

    if (stats){
        stats->bytes = moved;
        summariseLoaded(loaded_samples, *stats);
    }

    const Mark end = has_done ? first_done : finish;
    if (has_ramped && end.us - ramped.us >= min_window_us)
        return rate(ramped, end);
    return rate(origin, end);   // too short to cut anything off
}

template<typename T>
T SpeedTest::deg2rad(T n) {
    return (n * M_PI / 180);
}

template<typename T>
T SpeedTest::harversine(std::pair<T, T> n1, std::pair<T, T> n2) {
    T lat1r = deg2rad(n1.first);
    T lon1r = deg2rad(n1.second);
    T lat2r = deg2rad(n2.first);
    T lon2r = deg2rad(n2.second);
    T u = std::sin((lat2r - lat1r) / 2);
    T v = std::sin((lon2r - lon1r) / 2);
    return 2.0 * EARTH_RADIUS_KM * std::asin(std::sqrt(u * u + std::cos(lat1r) * std::cos(lat2r) * v * v));
}

CURLcode SpeedTest::httpGet(const std::string &url, std::stringstream &ss, CURL *handler, long timeout) {

    CURLcode code(CURLE_FAILED_INIT);
    CURL* curl = SpeedTest::curl_setup(handler);


    if (curl){
        if (CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_FILE, &ss))
            && CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout))
            && CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, this->strict_ssl_verify))
            && CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_URL, url.c_str()))) {
            code = curl_easy_perform(curl);
        }
        if (handler == nullptr)
            curl_easy_cleanup(curl);
    }
    return code;
}

CURLcode SpeedTest::httpPost(const std::string &url, const std::string &postdata, std::stringstream &os, void *handler, long timeout) {

    CURLcode code(CURLE_FAILED_INIT);
    CURL* curl = SpeedTest::curl_setup(handler);

    if (curl){
        if (CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_FILE, &os))
            && CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout))
            && CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_URL, url.c_str()))
            && CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, this->strict_ssl_verify))
            && CURLE_OK == (code = curl_easy_setopt(curl, CURLOPT_POSTFIELDS, postdata.c_str()))) {
            code = curl_easy_perform(curl);
        }
        if (handler == nullptr)
            curl_easy_cleanup(curl);
    }
    return code;
}

CURL *SpeedTest::curl_setup(CURL *handler) {
    CURL* curl = handler == nullptr ? curl_easy_init() : handler;
    if (curl){
        // Point curl at whatever trust store this host has, so a binary built
        // elsewhere (static builds especially) still verifies certificates.
        if (!cacerts::bundleFile().empty())
            curl_easy_setopt(curl, CURLOPT_CAINFO, cacerts::bundleFile().c_str());
        else if (!cacerts::bundleDir().empty())
            curl_easy_setopt(curl, CURLOPT_CAPATH, cacerts::bundleDir().c_str());

        if (curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &writeFunc) == CURLE_OK
            && curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1L) == CURLE_OK
            && curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L) == CURLE_OK
            && curl_easy_setopt(curl, CURLOPT_USERAGENT, SPEED_TEST_USER_AGENT) == CURLE_OK){
            return curl;
        } else {
            curl_easy_cleanup(handler);
            return nullptr;
        }
    }
    return nullptr;


}

size_t SpeedTest::writeFunc(void *buf, size_t size, size_t nmemb, void *userp) {

    if (userp){
        std::stringstream &os = *static_cast<std::stringstream *>(userp);
        std::streamsize len = size * nmemb;
        if(os.write(static_cast<char*>(buf), len))
            return  static_cast<size_t>(len);
    }
    return 0;
}

std::map<std::string, std::string> SpeedTest::parseQueryString(const std::string &query) {
    auto map = std::map<std::string, std::string>();
    auto pairs = splitString(query, '&');
    for (auto &p : pairs){
        auto kv = splitString(p, '=');
        if (kv.size() == 2){
            map[kv[0]] = kv[1];
        }
    }
    return map;
}

std::map<std::string, std::string> SpeedTest::parseJSON(const std::string &data) {
    auto map = std::map<std::string, std::string>();
    json::JSON obj;

    obj = json::JSON::Load(data);

    // ipapi.is answers in two shapes: the nested one ({"location":{...},
    // "company":{...}}) and the flat one ({"lat":..,"cc":..,"company_name":..}).
    // Read whichever arrived, so a change on their side does not silently
    // leave us at latitude 0 (which made every server ~9000 km away).
    auto firstOf = [](std::initializer_list<std::string> candidates) {
        for (const auto &value : candidates)
            if (!value.empty() && value != "null")
                return value;
        return std::string();
    };

    try {
        map["ip_address"] = obj["ip"].ToString();

        // Plain strings go first: indexing into one turns it into an object
        // and loses the value.
        map["isp"] = firstOf({obj["company"].ToString(),
                              obj["company"]["name"].ToString(),
                              obj["company_name"].ToString(),
                              obj["asn"]["org"].ToString(),
                              obj["asn_org"].ToString()});

        map["lat"] = firstOf({obj["location"]["latitude"].dump(), obj["lat"].dump()});
        map["lon"] = firstOf({obj["location"]["longitude"].dump(), obj["lon"].dump()});

        map["city"] = firstOf({obj["location"]["city"].ToString(), obj["city"].ToString()});

        map["country_code"] = firstOf({obj["location"]["country_code"].ToString(),
                                       obj["cc"].ToString(),
                                       obj["country_code"].ToString()});

        map["country"] = obj["country"].ToString();
    } catch(...) {}

    return map;
}

std::vector<std::string> SpeedTest::splitString(const std::string &instr, const char separator) {
    if (instr.empty())
        return std::vector<std::string>();

    std::vector<std::string> tokens;
    std::size_t start = 0, end = 0;
    while ((end = instr.find(separator, start)) != std::string::npos) {
        std::string temp = instr.substr(start, end - start);
        if (!temp.empty())
            tokens.push_back(temp);
        start = end + 1;
    }
    std::string temp = instr.substr(start);
    if (!temp.empty())
        tokens.push_back(temp);
    return tokens;

}

ServerInfo SpeedTest::processServerXMLNode(xmlTextReaderPtr reader) {

    auto name = xmlTextReaderConstName(reader);
    auto nodeName = std::string((char*)name);

    if (!name || nodeName != "server"){
        return ServerInfo();
    }

    if (xmlTextReaderAttributeCount(reader) > 0){
        auto info = ServerInfo();
        auto server_url         = xmlTextReaderGetAttribute(reader, BAD_CAST "url");
        auto server_lat         = xmlTextReaderGetAttribute(reader, BAD_CAST "lat");
        auto server_lon         = xmlTextReaderGetAttribute(reader, BAD_CAST "lon");
        auto server_name        = xmlTextReaderGetAttribute(reader, BAD_CAST "name");
        auto server_county      = xmlTextReaderGetAttribute(reader, BAD_CAST "country");
        auto server_cc          = xmlTextReaderGetAttribute(reader, BAD_CAST "cc");
        auto server_host        = xmlTextReaderGetAttribute(reader, BAD_CAST "host");
        auto server_id          = xmlTextReaderGetAttribute(reader, BAD_CAST "id");
        auto server_sponsor     = xmlTextReaderGetAttribute(reader, BAD_CAST "sponsor");

        if (server_name)
            info.name.append((char*)server_name);

        if (server_url)
            info.url.append((char*)server_url);

        if (server_county)
            info.country.append((char*)server_county);

        if (server_cc)
            info.country_code.append((char*)server_cc);

        if (server_host)
            info.host.append((char*)server_host);

        if (server_sponsor)
            info.sponsor.append((char*)server_sponsor);

        if (server_id)
            info.id  = std::atoi((char*)server_id);

        if (server_lat)
            info.lat = std::stof((char*)server_lat);

        if (server_lon)
            info.lon = std::stof((char*)server_lon);

        xmlFree(server_url);
        xmlFree(server_lat);
        xmlFree(server_lon);
        xmlFree(server_name);
        xmlFree(server_county);
        xmlFree(server_cc);
        xmlFree(server_host);
        xmlFree(server_id);
        xmlFree(server_sponsor);
        return info;
    }

    return ServerInfo();
}

bool SpeedTest::fetchServers(const std::string& url, std::vector<ServerInfo>& target, int &http_code) {
    std::stringstream oss;
    target.clear();

    auto isHttpSchema = url.find_first_of("http") == 0;

    CURL* curl = curl_easy_init();
    auto cres = httpGet(url, oss, curl, 20);

    if (cres != CURLE_OK)
        return false;

    if (isHttpSchema) {
        int req_status;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &req_status);
        http_code = req_status;

        if (http_code != 200){
            curl_easy_cleanup(curl);
            return false;
        }
    } else {
        http_code = 200;
    }

    size_t len = oss.str().length();
    auto *xmlbuff = (char*)calloc(len + 1, sizeof(char));
    if (!xmlbuff){
        std::cerr << "Unable to calloc" << std::endl;
        curl_easy_cleanup(curl);
        return false;
    }
    memcpy(xmlbuff, oss.str().c_str(), len);
    oss.str("");

    xmlTextReaderPtr reader = xmlReaderForMemory(xmlbuff, static_cast<int>(len), nullptr, nullptr, 0);

    if (reader != nullptr) {
        IPInfo ipInfo;
        if (!SpeedTest::ipInfo(ipInfo)){
            curl_easy_cleanup(curl);
            free(xmlbuff);
            xmlFreeTextReader(reader);
            std::cerr << "OOPS!" <<std::endl;
            return false;
        }
        auto ret = xmlTextReaderRead(reader);
        while (ret == 1) {
            ServerInfo info = processServerXMLNode(reader);
            if (!info.url.empty()){
                info.distance = harversine(std::make_pair(ipInfo.lat, ipInfo.lon), std::make_pair(info.lat, info.lon));
                target.push_back(info);
            }
            ret = xmlTextReaderRead(reader);
        }
        xmlFreeTextReader(reader);
        if (ret != 0) {
            curl_easy_cleanup(curl);
            free(xmlbuff);
            std::cerr << "Failed to parse" << std::endl;
            return false;
        }
    } else {
        std::cerr << "Unable to initialize xml parser" << std::endl;
        curl_easy_cleanup(curl);
        free(xmlbuff);
        return false;
    }

    curl_easy_cleanup(curl);
    free(xmlbuff);
    xmlCleanupParser();
    std::sort(target.begin(), target.end(), [](const ServerInfo &a, const ServerInfo &b) -> bool {
        return a.distance < b.distance;
    });
    return true;
}

// Probes the candidates in parallel, nearest first, until sample_size + 2 of them
// have answered. One at a time this took a minute on a distant server list.
const ServerInfo SpeedTest::findBestServerWithin(const std::vector<ServerInfo> &serverList, long &latency,
                                                 const int sample_size, std::function<void(bool)> cb) {
    latency = INT_MAX;
    if (serverList.empty())
        return ServerInfo();

    const size_t wanted      = static_cast<size_t>(std::max(sample_size, 0)) + 2;
    const size_t concurrency = std::min<size_t>(6, serverList.size());

    std::mutex mtx;
    std::atomic<size_t> next(0), answered(0);
    size_t best = 0;

    std::vector<std::thread> workers;
    for (size_t w = 0; w < concurrency; w++){
        workers.push_back(std::thread([&]() {
            while (answered < wanted){
                const size_t index = next++;
                if (index >= serverList.size())
                    return;

                auto client = SpeedTestClient(serverList[index]);
                client.setTimeout(3);
                const bool connected = client.connect();
                if (connected && !client.versionAtLeast(mMinSupportedServer)){
                    client.close();
                    continue;
                }

                long current = INT_MAX;
                const bool ok = connected && testLatency(client, 10, current);
                if (connected)
                    client.close();

                std::lock_guard<std::mutex> lock(mtx);
                if (ok){
                    answered++;
                    // On a tie the nearer server wins, whichever answered first.
                    if (current < latency || (current == latency && index < best)){
                        latency = current;
                        best    = index;
                    }
                }
                if (cb)
                    cb(ok);
            }
        }));
    }
    for (auto &t : workers)
        t.join();

    return serverList[best];
}

bool SpeedTest::testLatency(SpeedTestClient &client, const int sample_size, long &latency) {
    if (!client.connect()){
        return false;
    }
    latency = INT_MAX;
    long temp_latency = 0;
    for (int i = 0; i < sample_size; i++){
        if (client.ping(temp_latency)){
            if (temp_latency < latency){
                latency = temp_latency;
            }
        } else {
            return false;
        }
    }
    return true;
}

void SpeedTest::setInsecure(bool insecure) {
    // when insecure is on, we dont want ssl cert to be verified.
    // when insecure is off, we want ssl cert to be verified.
    this->strict_ssl_verify = !insecure;
}
