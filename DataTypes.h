#ifndef SPEEDTEST_DATATYPES_H
#define SPEEDTEST_DATATYPES_H

#include <string>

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
