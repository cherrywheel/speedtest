//
// Netflix fast.com test mode.
// Talks to the fast.com API directly, where https://github.com/sindresorhus/fast-cli
// drives the web page in a headless Chromium, so no browser is needed.
//

#ifndef SPEEDTEST_FASTCOM_H
#define SPEEDTEST_FASTCOM_H

#include <functional>
#include <string>
#include <vector>
#include "DataTypes.h"

struct FastTarget {
    std::string url;       // https://ipv4-c001-xxx.oca.nflxvideo.net/speedtest?c=..&n=..&e=..&t=..
    std::string host;
    std::string city;
    std::string country;
};

struct FastSession {
    std::vector<FastTarget> targets;   // Netflix Open Connect servers picked for this client
    size_t best = 0;                   // lowest-latency target, set by fastLatency()
    std::string client_ip, client_isp, client_city, client_country;
};

using FastProgressFn = std::function<void(bool, double)>;

// Asks fast.com for its test servers. `error` says why when it fails.
bool fastGetTargets(FastSession& session, bool insecure, std::string& error);

// Idle HTTP round-trip time to every target; keeps the fastest as `best`.
bool fastLatency(FastSession& session, double& ping_ms, double& jitter_ms, bool insecure);

// Parallel connections a transfer opens, spread over the targets.
size_t fastConnections(const FastSession& session);

// Saturate the link across every target for a fixed time, pinging the fastest
// one alongside for the latency under load. `error` says why when it fails.
bool fastDownload(const FastSession& session, double& mbps, TransferStats& stats, std::string& error,
                  bool insecure, FastProgressFn progress = nullptr);
bool fastUpload(const FastSession& session, double& mbps, TransferStats& stats, std::string& error,
                bool insecure, FastProgressFn progress = nullptr);

#endif // SPEEDTEST_FASTCOM_H
