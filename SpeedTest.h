#ifndef SPEEDTEST_SPEEDTEST_H
#define SPEEDTEST_SPEEDTEST_H

#include "SpeedTestConfig.h"
#include "SpeedTestClient.h"
#include <libxml/xmlreader.h>
#include <functional>
#include <cmath>
#include <curl/curl.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <map>
#include <vector>
#include <algorithm>
#include <thread>
#include <mutex>
#include "DataTypes.h"

class SpeedTestClient;
typedef bool (SpeedTestClient::*opFn)(const long size, const long chunk_size, long &millisec);
typedef void (*progressFn)(bool success);


class SpeedTest {
public:
    explicit SpeedTest(const std::string& minServerVersion);
    ~SpeedTest();
    CURLcode httpGet(const std::string& url, std::stringstream& os, CURL *handler = nullptr, long timeout = 30);
    CURLcode httpPost(const std::string& url, const std::string& postdata, std::stringstream& os, CURL *handler = nullptr, long timeout = 30);
    static std::map<std::string, std::string> parseQueryString(const std::string& query);
    static std::map<std::string, std::string> parseJSON(const std::string &data);
    void crossCheckLocation(IPInfo& info, const std::string& country);
    static std::vector<std::string> splitString(const std::string& instr, char separator);
    bool ipInfo(IPInfo& info);
    const std::vector<ServerInfo>& serverList();
    // Servers whose name, sponsor or host match `query`, as speedtest.net searches for them.
    std::vector<ServerInfo> serversMatching(const std::string& query);
    // Use these coordinates instead of the ones GeoIP gives for the client.
    void setLocation(float lat, float lon);
    const ServerInfo bestServer(int sample_size = 5, std::function<void(bool)> cb = nullptr);
    const ServerInfo bestServerWithin(const std::vector<ServerInfo>& candidates, int sample_size = 5, std::function<void(bool)> cb = nullptr);
    bool setServer(ServerInfo& server);
    void setInsecure(bool insecure = false);
    const std::string& lastError() const;
    const long &latency();
    // With `stats`, the data moved is counted and a side connection keeps
    // pinging the server for the whole transfer (latency under load).
    bool downloadSpeed(const ServerInfo& server, const TestConfig& config, double& result,
                       std::function<void(bool, double)> cb = nullptr, TransferStats* stats = nullptr);
    bool uploadSpeed(const ServerInfo& server, const TestConfig& config, double& result,
                     std::function<void(bool, double)> cb = nullptr, TransferStats* stats = nullptr);
    bool jitter(const ServerInfo& server, long& result, int sample = 40);
    bool lineQuality(const ServerInfo& server, QualityResult& result,
                     int samples = SPEED_TEST_QUALITY_SAMPLE_SIZE, std::function<void(bool)> cb = nullptr);
    bool share(const ServerInfo& server, std::string& image_url);
private:
    bool fetchServers(const std::string& url,  std::vector<ServerInfo>& target, int &http_code);
    bool fetchServersJson(const std::string& url, std::vector<ServerInfo>& target, int &http_code);
    bool testLatency(SpeedTestClient& client, int sample_size, long& latency);
    const ServerInfo findBestServerWithin(const std::vector<ServerInfo>& serverList, long& latency, int sample_size = 5, std::function<void(bool)> cb = nullptr);
    static CURL* curl_setup(CURL* curl = nullptr);
    static size_t writeFunc(void* buf, size_t size, size_t nmemb, void* userp);
    static ServerInfo processServerXMLNode(xmlTextReaderPtr reader);
    double execute(const ServerInfo &server, const TestConfig &config, const opFn &fnc,
                   std::function<void(bool, double)> cb = nullptr, TransferStats* stats = nullptr);
    template <typename T>
        static T deg2rad(T n);
    template <typename T>
        static T harversine(std::pair<T, T> n1, std::pair<T, T> n2);

    IPInfo mIpInfo;
    std::vector<ServerInfo> mServerList;
    long mLatency;
    double mUploadSpeed;
    double mDownloadSpeed;
    std::string mMinSupportedServer;
    bool mHasLocation = false;
    float mLocationLat = 0;
    float mLocationLon = 0;
    // Must default to on: an uninitialised value made certificate
    // verification depend on whatever was on the stack.
    bool strict_ssl_verify = true;
    std::string mLastError;
};


#endif //SPEEDTEST_SPEEDTEST_H
