//
// Yandex Internetometer (yandex.ru/internet) test mode.
// Measurement logic based on https://github.com/Master290/internetometer-cli (MIT)
//

#ifndef SPEEDTEST_INTERNETOMETER_H
#define SPEEDTEST_INTERNETOMETER_H

#include <functional>
#include <string>
#include <vector>

struct YandexProbes {
    std::vector<std::string> latency_urls;
    std::string download_url;
    std::string upload_url;
    long upload_size = 0;
};

struct YandexClient {
    std::string ip;
    std::string isp;
    std::string region;
};

using YandexProgressFn = std::function<void(bool, double)>;

// The client as Yandex sees it. With split routing (a VPN for everything but
// Russian sites) this is not the address a lookup service abroad reports.
bool yandexGetClient(YandexClient& client, bool insecure);
bool yandexGetProbes(YandexProbes& probes, bool insecure);
bool yandexLatency(const YandexProbes& probes, long& ping_ms, long& jitter_ms, bool insecure);
bool yandexDownload(const YandexProbes& probes, double& mbps, bool insecure, YandexProgressFn progress = nullptr);
bool yandexUpload(const YandexProbes& probes, double& mbps, bool insecure, YandexProgressFn progress = nullptr);

#endif // SPEEDTEST_INTERNETOMETER_H
