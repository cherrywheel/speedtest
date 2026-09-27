#ifndef SPEEDTEST_DATATYPES_H
#define SPEEDTEST_DATATYPES_H

#include <algorithm>
#include <string>
#include <vector>

constexpr float EARTH_RADIUS_KM = 6371.0f;

struct IPInfo {
    std::string ip_address;
    std::string isp;
    std::string city;
    std::string country_code;
    float lat;
    float lon;
};

struct ServerInfo {
    std::string url;
    std::string name;
    std::string country;
    std::string country_code;
    std::string host;
    std::string sponsor;
    int id;
    float lat;
    float lon;
    float distance;
};

// Line quality over a burst of pings: spread, jitter and how many were lost.
struct QualityResult {
    double min_ms    = -1;
    double avg_ms    = -1;
    double max_ms    = -1;
    double jitter_ms = -1;
    int    sent      = 0;
    int    received  = 0;
    double loss_pct  = 0;
};

// What a transfer test saw besides its speed: how much data it moved, and the
// round-trip time sampled on a side connection while the link was saturated.
// The gap between that and the idle ping is the line's bufferbloat.
struct TransferStats {
    unsigned long long bytes = 0;
    double loaded_ms   = -1;   // median of the samples, -1 when none came back
    int loaded_samples = 0;
};

inline void summariseLoaded(std::vector<double> samples, TransferStats& stats) {
    stats.loaded_samples = static_cast<int>(samples.size());
    if (samples.empty())
        return;
    std::sort(samples.begin(), samples.end());
    size_t mid = samples.size() / 2;
    stats.loaded_ms = samples.size() % 2 ? samples[mid] : (samples[mid - 1] + samples[mid]) / 2;
}

struct TestConfig {
    long start_size;
    long max_size;
    long incr_size;
    long buff_size;
    long min_test_time_ms;
    int concurrency;
    std::string label;
};

#endif // SPEEDTEST_DATATYPES_H
