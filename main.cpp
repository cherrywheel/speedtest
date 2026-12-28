#include <iostream>
#include <map>
#include <iomanip>
#include <climits>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <mutex>
#include <string>
#include <unistd.h>
#include <vector>
#include "SpeedTest.h"
#include "TestConfigTemplate.h"
#include "CmdOptions.h"
#include "ServerSelector.h"
#include "RunHistory.h"
#include "Internetometer.h"
#include "FastCom.h"
#include <algorithm>
#include <csignal>
#include <cstring>

// Terminal styling, degrading to plain text when piped or under NO_COLOR.
struct Style {
    const char *reset, *bold, *dim, *cyan, *green, *green_bold, *cyan_bold;
    Style() {
        bool plain = ::isatty(STDOUT_FILENO) != 1 || ::getenv("NO_COLOR") != nullptr;
        reset      = plain ? "" : "\x1b[0m";
        bold       = plain ? "" : "\x1b[1m";
        dim        = plain ? "" : "\x1b[2m";
        cyan       = plain ? "" : "\x1b[36m";
        green      = plain ? "" : "\x1b[32m";
        green_bold = plain ? "" : "\x1b[1;32m";
        cyan_bold  = plain ? "" : "\x1b[1;36m";
    }
};
static const Style UI;

void banner(){
    std::cout << UI.bold << UI.cyan << "SpeedTest++" << UI.reset
              << UI.dim << " v" << SpeedTest_VERSION_MAJOR << "." << SpeedTest_VERSION_MINOR
                       << "." << SpeedTest_VERSION_PATCH << UI.reset
              << std::endl << std::endl;
}

// One aligned line of the result card: dim label, optionally accented value.
void row(const std::string& label, const std::string& value, const char* accent = nullptr){
    char pad[16];
    snprintf(pad, sizeof(pad), "%-9s", label.c_str());
    std::cout << "  " << UI.dim << pad << UI.reset << ' '
              << (accent ? accent : "") << value << (accent ? UI.reset : "") << std::endl;
}

std::string fmtMbit(double mbps){
    if (mbps < 0)
        return "-";
    char buff[32];
    snprintf(buff, sizeof(buff), "%.2f Mbit/s", mbps);
    return std::string(buff);
}

std::string fmtMs(double ms){
    char buff[32];
    snprintf(buff, sizeof(buff), "%.2f ms", ms);
    return std::string(buff);
}

std::string fmtKm(double km){
    char buff[32];
    snprintf(buff, sizeof(buff), "%.1f km", km);
    return std::string(buff);
}

std::string fmtMB(unsigned long long bytes){
    char buff[32];
    snprintf(buff, sizeof(buff), "%.1f MB", bytes / 1e6);
    return std::string(buff);
}

#define ARROW_DOWN "\xE2\x86\x93"
#define ARROW_UP   "\xE2\x86\x91"

// How far latency rises under load, graded on the scale the Waveform
// bufferbloat test uses.
const char* bufferbloatGrade(double increase_ms){
    if (increase_ms < 5)   return "A+";
    if (increase_ms < 30)  return "A";
    if (increase_ms < 60)  return "B";
    if (increase_ms < 200) return "C";
    if (increase_ms < 400) return "D";
    return "F";
}

// "45.10 ms ↓ · 80.30 ms ↑", leaving out a direction that was not measured.
std::string loadedLine(double down_ms, double up_ms){
    std::string line;
    if (down_ms >= 0)
        line += fmtMs(down_ms) + " " ARROW_DOWN;
    if (up_ms >= 0)
        line += (line.empty() ? "" : std::string(UI.dim) + " \xC2\xB7 " + UI.reset) + fmtMs(up_ms) + " " ARROW_UP;
    return line;
}

void usage(const char* name){
    std::cerr << "Usage: " << name << " ";
    std::cerr << " [--latency] [--quality] [--download] [--upload] [--share] [--help]\n"
            "      [--no-select] [--list[=N]] [--city NAME] [--last] [--history[=N]] [--yandex] [--fast]\n"
            "      [--test-server host:port] [--output verbose|text|json] [--location LAT,LON]\n";
    std::cerr << "optional arguments:" << std::endl;
    std::cerr << "  --help                      Show this message and exit\n";
    std::cerr << "  --latency                   Perform latency test only\n";
    std::cerr << "  --quality                   Line quality only: latency spread, jitter and packet loss\n";
    std::cerr << "  --download                  Perform download test only. It includes latency test\n";
    std::cerr << "  --upload                    Perform upload test only. It includes latency test\n";
    std::cerr << "  --share                     Generate and provide a URL to the speedtest.net share results image\n";
    std::cerr << "  --insecure                  Skip SSL certificate verify (Useful for Embedded devices)\n";
    std::cerr << "  --select                    Pick the server interactively. Default when run in a terminal\n";
    std::cerr << "  --no-select                 Skip the picker and take the lowest-ping server automatically\n";
    std::cerr << "  --list[=N]                  List the N nearest servers with their ping and exit. Default: 25\n";
    std::cerr << "  --last                      Show the most recent saved result and exit. No test is run\n";
    std::cerr << "  --history[=N]               Show the last N saved results and exit. Default: 10\n";
    std::cerr << "  --yandex                    Test against Yandex Internetometer instead of speedtest.net\n";
    std::cerr << "  --fast                      Test against Netflix fast.com instead of speedtest.net\n";
    std::cerr << "  --city NAME                 Only consider servers whose city/sponsor/host matches NAME\n";
    std::cerr << "  --location LAT,LON          Use these coordinates instead of your IP location for the server list and distances\n";
    std::cerr << "  --test-server host:port     Run speed test against a specific server\n";
    std::cerr << "  --quality-server host:port  Run the line quality test against a specific server\n";
    std::cerr << "  --output verbose|text|json  Set output type. Default: verbose\n";
}

// Reports the server the test is about to run against.
void printServer(const ProgramOptions& options, const ServerInfo& server, long latency){
    if (options.output_type == OutputType::verbose){
        row("Server", server.name + " \xC2\xB7 " + server.sponsor + " \xC2\xB7 " + fmtKm(server.distance), UI.bold);
        row("Host", server.host, UI.dim);
    } else if (options.output_type == OutputType::text) {
        std::cout << "TEST_SERVER_HOST=" << server.host << std::endl;
        std::cout << "TEST_SERVER_CITY=" << server.name << std::endl;
        std::cout << "TEST_SERVER_DISTANCE=" << server.distance << std::endl;
    } else if (options.output_type == OutputType::json) {
        std::cout << "\"server\":{";
        std::cout << "\"name\":\"" << server.name << "\",";
        std::cout << "\"sponsor\":\"" << server.sponsor << "\",";
        std::cout << "\"distance\":\"" << server.distance << "\",";
        std::cout << "\"latency\":\"" << latency << "\",";
        std::cout << "\"host\":\"" << server.host << "\"";
        std::cout << "},";
    }
}

// Latency under load and data used, after the transfer tests: what the line
// does to latency while it is busy (bufferbloat), graded against the idle
// ping. A null `down`/`up` means that direction was not tested.
void printLoad(const ProgramOptions& options, double idle_ms,
               const TransferStats* down, const TransferStats* up, RunRecord& record){
    double loaded_down = down ? down->loaded_ms : -1;
    double loaded_up   = up ? up->loaded_ms : -1;
    record.loaded_down = loaded_down;
    record.loaded_up   = loaded_up;

    double worst  = std::max(loaded_down, loaded_up);
    bool graded   = worst >= 0 && idle_ms >= 0;
    double excess = graded ? std::max(0.0, worst - idle_ms) : 0;
    std::string grade = graded ? bufferbloatGrade(excess) : "";

    if (options.output_type == OutputType::verbose){
        std::string sep = std::string(UI.dim) + " \xC2\xB7 " + UI.reset;
        if (loaded_down >= 0 || loaded_up >= 0){
            std::string line = loadedLine(loaded_down, loaded_up);
            if (graded){
                char extra[32];
                snprintf(extra, sizeof(extra), " (+%.0f ms)", excess);
                line += sep + UI.dim + "bufferbloat " + UI.reset
                        + (grade[0] == 'A' ? UI.green_bold : UI.bold) + grade + UI.reset
                        + UI.dim + extra + UI.reset;
            }
            row("Loaded", line);
        }
        std::string data;
        if (down)
            data += fmtMB(down->bytes) + " " ARROW_DOWN;
        if (up)
            data += (data.empty() ? "" : sep) + fmtMB(up->bytes) + " " ARROW_UP;
        if (!data.empty())
            row("Data", data);
    } else if (options.output_type == OutputType::text) {
        if (loaded_down >= 0)
            std::cout << "LOADED_LATENCY_DOWNLOAD=" << fmtMs(loaded_down) << std::endl;
        if (loaded_up >= 0)
            std::cout << "LOADED_LATENCY_UPLOAD=" << fmtMs(loaded_up) << std::endl;
        if (graded)
            std::cout << "BUFFERBLOAT=" << grade << std::endl;
        if (down)
            std::cout << "DOWNLOADED_BYTES=" << down->bytes << std::endl;
        if (up)
            std::cout << "UPLOADED_BYTES=" << up->bytes << std::endl;
    } else if (options.output_type == OutputType::json) {
        char buff[32];
        std::vector<std::string> loaded;
        if (loaded_down >= 0){
            snprintf(buff, sizeof(buff), "%.2f", loaded_down);
            loaded.push_back(std::string("\"download\":\"") + buff + "\"");
        }
        if (loaded_up >= 0){
            snprintf(buff, sizeof(buff), "%.2f", loaded_up);
            loaded.push_back(std::string("\"upload\":\"") + buff + "\"");
        }
        if (!loaded.empty()){
            std::cout << "\"loaded_latency\":{" << loaded[0];
            for (size_t i = 1; i < loaded.size(); i++)
                std::cout << "," << loaded[i];
            std::cout << "},";
        }
        if (graded)
            std::cout << "\"bufferbloat\":\"" << grade << "\",";
        if (down)
            std::cout << "\"downloaded\":\"" << down->bytes << "\",";
        if (up)
            std::cout << "\"uploaded\":\"" << up->bytes << "\",";
    }
}

// Formats a probe result without touching the stream's own formatting state.
std::string latencyField(const ProbeResult& probe, const char* unreachable){
    if (probe.state != ProbeResult::Ok)
        return unreachable;

    char buff[32];
    snprintf(buff, sizeof(buff), "%.1f", probe.latency_ms);
    return std::string(buff);
}

// npm-style progress line: a spinner of moving dots plus the live aggregate
// speed, redrawn in place. Falls back to the classic dot-per-chunk stream when
// stdout is not a terminal, and stays silent for text/json output.
class SpeedMeter {
public:
    SpeedMeter(const std::string& label, OutputType output):
            mLabel(label),
            mSilent(output != OutputType::verbose),
            mAnimate(!mSilent && ::isatty(STDOUT_FILENO) == 1),
            mErrors(0),
            mFrame(0),
            mLast(std::chrono::steady_clock::now()) {
        if (!mSilent && !mAnimate)
            std::cout << mLabel << " " << std::flush;
    }

    // Called concurrently by every worker thread.
    void tick(bool success, double mbps){
        std::lock_guard<std::mutex> lock(mMutex);
        if (!success)
            mErrors++;

        if (mSilent)
            return;

        auto now = std::chrono::steady_clock::now();
        auto since_last = std::chrono::duration_cast<std::chrono::milliseconds>(now - mLast).count();

        if (!mAnimate){
            // Errors always show; successful ticks are rate-limited so callers
            // reporting per-chunk (e.g. every 16KB) don't flood the line.
            if (!success || since_last >= 200){
                mLast = now;
                std::cout << (success ? '.' : '*') << std::flush;
            }
            return;
        }

        if (since_last < 100)
            return;
        mLast = now;

        static const char* frames[] = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
        mFrame = (mFrame + 1) % 10;

        char speed[32];
        snprintf(speed, sizeof(speed), "%7.2f Mbit/s", mbps);
        std::cout << "\r\x1b[K" << frames[mFrame] << ' ' << mLabel << ' ' << speed;
        if (mErrors)
            std::cout << " (" << mErrors << " errors)";
        std::cout << std::flush;
    }

    // Clears the progress line (or finishes the dot stream) before the result.
    void done(){
        if (mSilent)
            return;
        if (mAnimate)
            std::cout << "\r\x1b[K" << std::flush;
        else
            std::cout << std::endl;
    }

private:
    std::string mLabel;
    bool mSilent;
    bool mAnimate;
    int mErrors;
    int mFrame;
    std::chrono::steady_clock::time_point mLast;
    std::mutex mMutex;
};

// Parses "LAT,LON" for --location. Both values must be plain numbers within range.
bool parseLocation(const std::string& text, float& lat, float& lon){
    const char* start = text.c_str();
    char* end = nullptr;
    double la = strtod(start, &end);
    if (end == start || *end != ',')
        return false;
    const char* lon_start = end + 1;
    double lo = strtod(lon_start, &end);
    if (end == lon_start || *end != '\0')
        return false;
    if (!(la >= -90.0 && la <= 90.0) || !(lo >= -180.0 && lo <= 180.0))
        return false;
    lat = static_cast<float>(la);
    lon = static_cast<float>(lo);
    return true;
}

// Servers matching --city. When the fetched list has none, speedtest.net is asked to search for the name.
std::vector<ServerInfo> matchServers(SpeedTest& sp, const std::vector<ServerInfo>& serverList, const std::string& city){
    auto candidates = filterServers(serverList, city);
    if (candidates.empty() && !city.empty())
        candidates = sp.serversMatching(city);
    return candidates;
}

// Handles --list: prints the nearest servers with a measured ping, then exits.
int listServers(const ProgramOptions& options, SpeedTest& sp, const std::vector<ServerInfo>& serverList, const IPInfo& client){
    auto candidates = matchServers(sp, serverList, options.city);

    if (candidates.empty()){
        std::cerr << "No server matches \"" << options.city << "\"" << std::endl;
        if (options.output_type == OutputType::json)
            std::cout << "\"error\":\"no server matches the given city\"}" << std::endl;
        return EXIT_FAILURE;
    }

    if (candidates.size() > options.list_count)
        candidates.resize(options.list_count);

    auto probes = probeServers(candidates, SPEED_TEST_MIN_SERVER_VERSION_STR);

    if (options.output_type == OutputType::verbose) {
        printServerTable(candidates, probes, client);
    } else if (options.output_type == OutputType::text) {
        for (size_t i = 0; i < candidates.size(); i++) {
            std::cout << "SERVER=" << candidates[i].host
                      << "|" << candidates[i].name
                      << "|" << candidates[i].sponsor
                      << "|" << candidates[i].distance << "km"
                      << "|" << latencyField(probes[i], "unreachable")
                      << std::endl;
        }
    } else if (options.output_type == OutputType::json) {
        std::cout << "\"servers\":[";
        for (size_t i = 0; i < candidates.size(); i++) {
            std::cout << (i ? "," : "") << "{"
                      << "\"host\":\"" << candidates[i].host << "\","
                      << "\"name\":\"" << candidates[i].name << "\","
                      << "\"sponsor\":\"" << candidates[i].sponsor << "\","
                      << "\"distance\":\"" << candidates[i].distance << "\","
                      << "\"latency\":\"" << latencyField(probes[i], "-1") << "\"}";
        }
        std::cout << "],";
        std::cout << "\"_\":\"server list requested\"}" << std::endl;
    }

    return EXIT_SUCCESS;
}

// --last: replay the most recent saved result without touching the network.
int showLast(const ProgramOptions& options){
    auto records = readHistory(1);
    if (records.empty()){
        std::cerr << "No saved results yet. Run a test first." << std::endl;
        if (options.output_type == OutputType::json)
            std::cout << "{\"error\":\"no saved results\"}" << std::endl;
        return EXIT_FAILURE;
    }

    const RunRecord& r = records.back();

    if (options.output_type == OutputType::json){
        std::cout << historyJsonLine(r) << std::endl;
        return EXIT_SUCCESS;
    }
    if (options.output_type == OutputType::text){
        std::cout << "WHEN=" << formatTimestamp(r.ts) << std::endl;
        std::cout << "IP=" << r.ip << std::endl;
        std::cout << "PROVIDER=" << r.isp << std::endl;
        std::cout << "TEST_SERVER_HOST=" << r.server_host << std::endl;
        std::cout << "TEST_SERVER_CITY=" << r.server_name << std::endl;
        std::cout << "LATENCY=" << r.ping << std::endl;
        std::cout << "JITTER=" << r.jitter << std::endl;
        std::cout << "DOWNLOAD_SPEED=" << fmtMbit(r.download) << std::endl;
        std::cout << "UPLOAD_SPEED=" << fmtMbit(r.upload) << std::endl;
        if (r.loaded_down >= 0)
            std::cout << "LOADED_LATENCY_DOWNLOAD=" << fmtMs(r.loaded_down) << std::endl;
        if (r.loaded_up >= 0)
            std::cout << "LOADED_LATENCY_UPLOAD=" << fmtMs(r.loaded_up) << std::endl;
        return EXIT_SUCCESS;
    }

    row("Last", formatTimestamp(r.ts) + " \xC2\xB7 " + formatAgo(r.ts));
    std::string who = r.ip + " \xC2\xB7 " + r.isp;
    if (!r.city.empty())
        who += " \xC2\xB7 " + r.city;
    row("IP", who);
    std::string server_line = r.server_name + " \xC2\xB7 " + r.server_sponsor;
    if (r.distance >= 0)
        server_line += " \xC2\xB7 " + fmtKm(r.distance);
    row("Server", server_line, UI.bold);
    row("Host", r.server_host, UI.dim);
    row("Ping", std::to_string(r.ping) + " ms");
    row("Jitter", std::to_string(r.jitter) + " ms");
    row("Download", fmtMbit(r.download), UI.green_bold);
    row("Upload", fmtMbit(r.upload), UI.cyan_bold);
    if (r.loaded_down >= 0 || r.loaded_up >= 0)
        row("Loaded", loadedLine(r.loaded_down, r.loaded_up));
    return EXIT_SUCCESS;
}

// Byte-safe truncation that never cuts a UTF-8 sequence in half.
std::string clip(const std::string& in, size_t max_bytes){
    if (in.size() <= max_bytes)
        return in;
    size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(in[cut]) & 0xC0) == 0x80)
        cut--;
    return in.substr(0, cut);
}

// --history: table of the last N saved results, oldest first.
int showHistory(const ProgramOptions& options){
    auto records = readHistory(options.history_count);
    if (records.empty()){
        std::cerr << "No saved results yet. Run a test first." << std::endl;
        if (options.output_type == OutputType::json)
            std::cout << "{\"error\":\"no saved results\"}" << std::endl;
        return EXIT_FAILURE;
    }

    if (options.output_type == OutputType::json){
        std::cout << "[";
        for (size_t i = 0; i < records.size(); i++)
            std::cout << (i ? "," : "") << historyJsonLine(records[i]);
        std::cout << "]" << std::endl;
        return EXIT_SUCCESS;
    }
    if (options.output_type == OutputType::text){
        for (auto &r : records)
            std::cout << "RESULT=" << formatTimestamp(r.ts)
                      << "|" << r.server_name
                      << "|" << r.ping << "ms"
                      << "|" << fmtMbit(r.download)
                      << "|" << fmtMbit(r.upload) << std::endl;
        return EXIT_SUCCESS;
    }

    char header[128];
    snprintf(header, sizeof(header), "  %-16s  %-24s  %6s  %13s  %13s", "WHEN", "SERVER", "PING", "DOWN", "UP");
    std::cout << UI.bold << header << UI.reset << std::endl;

    for (auto &r : records){
        char line[192];
        snprintf(line, sizeof(line), "  %-16s  %-24s  %4ld ms  %13s  %13s",
                 formatTimestamp(r.ts).c_str(),
                 clip(r.server_name, 24).c_str(),
                 r.ping,
                 fmtMbit(r.download).c_str(),
                 fmtMbit(r.upload).c_str());
        std::cout << line << std::endl;
    }
    return EXIT_SUCCESS;
}

// --fast: latency, download and upload against Netflix's Open Connect servers,
// the ones fast.com picks for this client.
int runFast(const ProgramOptions& options, RunRecord& record){
    const bool insecure = options.insecure;
    FastSession session;
    std::string error;

    if (!fastGetTargets(session, insecure, error)){
        std::cerr << "Unable to reach fast.com: " << error << std::endl;
        if (options.output_type == OutputType::json)
            std::cout << "\"error\":\"unable to reach fast.com\"}" << std::endl;
        return EXIT_FAILURE;
    }

    double ping = -1, jitter = -1;
    bool haveLatency = fastLatency(session, ping, jitter, insecure);
    const FastTarget& target = session.targets[session.best];

    std::string where = target.city;
    if (!target.country.empty())
        where += (where.empty() ? "" : ", ") + target.country;

    record.server_name    = target.city.empty() ? "fast.com" : "fast.com " + target.city;
    record.server_sponsor = "Netflix";
    record.server_host    = target.host;

    if (options.output_type == OutputType::verbose){
        row("Server", "Netflix fast.com" + (where.empty() ? "" : " \xC2\xB7 " + where), UI.bold);
        row("Host", target.host, UI.dim);
    } else if (options.output_type == OutputType::text) {
        std::cout << "TEST_SERVER_HOST=" << target.host << std::endl;
        std::cout << "TEST_SERVER_CITY=" << where << std::endl;
    } else if (options.output_type == OutputType::json) {
        std::cout << "\"server\":{\"name\":\"fast.com\",\"location\":\"" << where
                  << "\",\"host\":\"" << target.host << "\"},";
    }

    if (haveLatency){
        record.ping   = static_cast<long>(ping + 0.5);
        record.jitter = static_cast<long>(jitter + 0.5);
        if (options.output_type == OutputType::verbose){
            row("Ping", std::to_string(record.ping) + " ms " + UI.dim + "(HTTP)" + UI.reset);
            row("Jitter", std::to_string(record.jitter) + " ms");
        } else if (options.output_type == OutputType::text) {
            std::cout << "LATENCY=" << record.ping << std::endl;
            std::cout << "JITTER=" << record.jitter << std::endl;
        } else if (options.output_type == OutputType::json) {
            std::cout << "\"ping\":\"" << record.ping << "\",";
            std::cout << "\"jitter\":\"" << record.jitter << "\",";
        }
    } else {
        std::cerr << "Latency measurement is unavailable at this time." << std::endl;
    }

    if (options.latency){
        if (options.output_type == OutputType::json)
            std::cout << "\"_\":\"only latency requested\"}" << std::endl;
        return haveLatency ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    const std::string connections = std::to_string(fastConnections(session));
    TransferStats downStats, upStats;
    bool didDown = false, didUp = false;

    if (!options.upload){
        SpeedMeter meter("Testing download speed (" + connections + ")", options.output_type);
        double down = -1;
        bool ok = fastDownload(session, down, downStats, error, insecure,
                               [&meter](bool success, double mbps){ meter.tick(success, mbps); });
        meter.done();
        if (!ok){
            std::cerr << "Download test failed: " << error << std::endl;
            if (options.output_type == OutputType::json)
                std::cout << "\"error\":\"download test failed\"}" << std::endl;
            return EXIT_FAILURE;
        }
        didDown = true;
        record.download = down;
        if (options.output_type == OutputType::verbose)
            row("Download", fmtMbit(down), UI.green_bold);
        else if (options.output_type == OutputType::text)
            std::cout << "DOWNLOAD_SPEED=" << fmtMbit(down) << std::endl;
        else if (options.output_type == OutputType::json)
            std::cout << "\"download\":\"" << std::fixed << (down * 1000 * 1000) << "\",";
    }

    if (!options.download){
        SpeedMeter meter("Testing upload speed (" + connections + ")", options.output_type);
        double up = -1;
        bool ok = fastUpload(session, up, upStats, error, insecure,
                             [&meter](bool success, double mbps){ meter.tick(success, mbps); });
        meter.done();
        if (!ok){
            std::cerr << "Upload test failed: " << error << std::endl;
            if (options.output_type == OutputType::json)
                std::cout << "\"error\":\"upload test failed\"}" << std::endl;
            return EXIT_FAILURE;
        }
        didUp = true;
        record.upload = up;
        if (options.output_type == OutputType::verbose)
            row("Upload", fmtMbit(up), UI.cyan_bold);
        else if (options.output_type == OutputType::text)
            std::cout << "UPLOAD_SPEED=" << fmtMbit(up) << std::endl;
        else if (options.output_type == OutputType::json)
            std::cout << "\"upload\":\"" << std::fixed << (up * 1000 * 1000) << "\",";
    }

    printLoad(options, haveLatency ? ping : -1, didDown ? &downStats : nullptr, didUp ? &upStats : nullptr, record);

    record.ts = ::time(nullptr);
    if (appendHistory(record) && options.output_type == OutputType::verbose)
        row("Saved", "view again with SpeedTest --last", UI.dim);

    if (options.output_type == OutputType::json)
        std::cout << "\"_\":\"all ok\"}" << std::endl;
    return EXIT_SUCCESS;
}

int main(const int argc, const char **argv) {

    ProgramOptions programOptions;

    if (!ParseOptions(argc, argv, programOptions)){
        usage(argv[0]);
        return EXIT_FAILURE;
    }

    if (programOptions.output_type == OutputType::verbose)
        banner();

    if (programOptions.help) {
        usage(argv[0]);
        return EXIT_SUCCESS;
    }

    if (programOptions.last)
        return showLast(programOptions);
    if (programOptions.history)
        return showHistory(programOptions);

    // Contradicting flags are refused before touching the network.
    if (programOptions.yandex && programOptions.fast){
        std::cerr << "--yandex and --fast are separate test services; pick one" << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "{\"error\":\"--yandex and --fast are separate test services\"}" << std::endl;
        return EXIT_FAILURE;
    }

    if ((programOptions.yandex || programOptions.fast) && programOptions.quality){
        const char* mode = programOptions.yandex ? "--yandex" : "--fast";
        std::cerr << "--quality is not available for " << mode << " (its probes are HTTP, not a ping protocol)"
                  << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "{\"error\":\"--quality is not available for " << mode << "\"}" << std::endl;
        return EXIT_FAILURE;
    }

    float location_lat = 0, location_lon = 0;
    if (!programOptions.location.empty() && !parseLocation(programOptions.location, location_lat, location_lon)){
        std::cerr << "--location expects LAT,LON with LAT in [-90, 90] and LON in [-180, 180]: "
                  << programOptions.location << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "{\"error\":\"--location expects LAT,LON with LAT in [-90, 90] and LON in [-180, 180]\"}" << std::endl;
        return EXIT_FAILURE;
    }

    signal(SIGPIPE, SIG_IGN);


    auto sp = SpeedTest(SPEED_TEST_MIN_SERVER_VERSION_STR);
    IPInfo info;
    ServerInfo serverInfo;

    if (!programOptions.location.empty())
        sp.setLocation(location_lat, location_lon);
    
    if (programOptions.insecure) {
        sp.setInsecure(programOptions.insecure);
    }

    if (programOptions.output_type == OutputType::json)
        std::cout << "{";

    // Yandex tells the address its own servers see; the lookup abroad is only
    // the fallback, since a VPN with split routing gives it another address.
    YandexClient yandexClient;
    const bool fromYandex = programOptions.yandex && yandexGetClient(yandexClient, programOptions.insecure);
    if (fromYandex) {
        info.ip_address = yandexClient.ip;
        info.isp        = yandexClient.isp;
        info.city       = yandexClient.region;
    }

    if (!fromYandex && !sp.ipInfo(info)){
        std::cerr << "Unable to retrieve your IP info";
        if (!sp.lastError().empty())
            std::cerr << ": " << sp.lastError();
        std::cerr << std::endl;

        if (sp.lastError().find("resolve") != std::string::npos)
            std::cerr << "Check your internet connection." << std::endl;

        // The usual cause on a bare server or minimal container image.
        if (sp.lastError().find("certificate") != std::string::npos
            || sp.lastError().find("CA") != std::string::npos
            || sp.lastError().find("SSL") != std::string::npos)
            std::cerr << "Install ca-certificates on this host, or re-run with --insecure "
                      << "to skip certificate verification." << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "\"error\":\"unable to retrieve your ip info\"}" << std::endl;
        return EXIT_FAILURE;
    }

    RunRecord record;
    record.ip   = info.ip_address;
    record.isp  = info.isp;
    record.city = info.city;

    if (programOptions.output_type == OutputType::verbose){
        std::string who = info.ip_address;
        if (!info.isp.empty())
            who += " \xC2\xB7 " + info.isp;
        if (!info.city.empty())
            who += " \xC2\xB7 " + info.city;
        row("IP", who);
        if (info.country_code == "RU" && !programOptions.yandex && !programOptions.fast)
            row("Hint", "\xD0\xB4\xD0\xBB\xD1\x8F \xD0\xA0\xD0\xA4 \xD0\xB5\xD1\x81\xD1\x82\xD1\x8C \xD0\xAF\xD0\xBD\xD0\xB4\xD0\xB5\xD0\xBA\xD1\x81 \xD0\x98\xD0\xBD\xD1\x82\xD0\xB5\xD1\x80\xD0\xBD\xD0\xB5\xD1\x82\xD0\xBE\xD0\xBC\xD0\xB5\xD1\x82\xD1\x80: SpeedTest --yandex", UI.dim);
    } else if (programOptions.output_type == OutputType::text) {
        std::cout << "IP=" << info.ip_address << std::endl;
        if (!fromYandex) {   // Yandex gives a region, not coordinates
            std::cout << "IP_LAT=" << info.lat << std::endl;
            std::cout << "IP_LON=" << info.lon << std::endl;
        }
        std::cout << "PROVIDER=" << info.isp << std::endl;
    } else if (programOptions.output_type == OutputType::json) {
        std::cout << "\"client\":{";
        std::cout << "\"ip\":\""  << info.ip_address << "\",";
        if (!fromYandex) {
            std::cout << "\"lat\":\"" << info.lat << "\",";
            std::cout << "\"lon\":\"" << info.lon << "\",";
        }
        std::cout << "\"isp\":\"" << info.isp << "\"";
        std::cout << "},";
    }

    if (programOptions.fast)
        return runFast(programOptions, record);

    if (programOptions.yandex){

        YandexProbes probes;
        if (!yandexGetProbes(probes, programOptions.insecure)){
            std::cerr << "Unable to reach Yandex Internetometer. Try again later" << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"unable to reach yandex internetometer\"}" << std::endl;
            return EXIT_FAILURE;
        }

        record.server_name    = "Yandex Internetometer";
        record.server_sponsor = "Yandex";
        record.server_host    = "yandex.ru/internet";

        if (programOptions.output_type == OutputType::verbose){
            row("Server", "Yandex Internetometer", UI.bold);
            row("Host", record.server_host, UI.dim);
        } else if (programOptions.output_type == OutputType::text) {
            std::cout << "TEST_SERVER_HOST=" << record.server_host << std::endl;
        } else if (programOptions.output_type == OutputType::json) {
            std::cout << "\"server\":{\"host\":\"" << record.server_host << "\"},";
        }

        long ping = -1, jitterMs = -1;
        if (yandexLatency(probes, ping, jitterMs, programOptions.insecure)){
            record.ping   = ping;
            record.jitter = jitterMs;
            if (programOptions.output_type == OutputType::verbose){
                row("Ping", std::to_string(ping) + " ms " + UI.dim + "(HTTP)" + UI.reset);
                row("Jitter", std::to_string(jitterMs) + " ms");
            } else if (programOptions.output_type == OutputType::text) {
                std::cout << "LATENCY=" << ping << std::endl;
                std::cout << "JITTER=" << jitterMs << std::endl;
            } else if (programOptions.output_type == OutputType::json) {
                std::cout << "\"ping\":\"" << ping << "\",";
                std::cout << "\"jitter\":\"" << jitterMs << "\",";
            }
        }

        if (programOptions.latency) {
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"_\":\"only latency requested\"}" << std::endl;
            return record.ping >= 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }

        if (!programOptions.upload){
            SpeedMeter downMeter("Testing download speed (" + std::to_string(4) + ")", programOptions.output_type);
            double down = -1;
            bool ok = yandexDownload(probes, down, programOptions.insecure,
                                     [&downMeter](bool success, double mbps){ downMeter.tick(success, mbps); });
            downMeter.done();
            if (!ok){
                std::cerr << "Download test failed." << std::endl;
                if (programOptions.output_type == OutputType::json)
                    std::cout << "\"error\":\"download test failed\"}" << std::endl;
                return EXIT_FAILURE;
            }
            record.download = down;
            if (programOptions.output_type == OutputType::verbose)
                row("Download", fmtMbit(down), UI.green_bold);
            else if (programOptions.output_type == OutputType::text)
                std::cout << "DOWNLOAD_SPEED=" << fmtMbit(down) << std::endl;
            else if (programOptions.output_type == OutputType::json)
                std::cout << "\"download\":\"" << std::fixed << (down * 1000 * 1000) << "\",";
        }

        if (!programOptions.download){
            SpeedMeter upMeter("Testing upload speed (" + std::to_string(4) + ")", programOptions.output_type);
            double up = -1;
            bool ok = yandexUpload(probes, up, programOptions.insecure,
                                   [&upMeter](bool success, double mbps){ upMeter.tick(success, mbps); });
            upMeter.done();
            if (!ok){
                std::cerr << "Upload test failed." << std::endl;
                if (programOptions.output_type == OutputType::json)
                    std::cout << "\"error\":\"upload test failed\"}" << std::endl;
                return EXIT_FAILURE;
            }
            record.upload = up;
            if (programOptions.output_type == OutputType::verbose)
                row("Upload", fmtMbit(up), UI.cyan_bold);
            else if (programOptions.output_type == OutputType::text)
                std::cout << "UPLOAD_SPEED=" << fmtMbit(up) << std::endl;
            else if (programOptions.output_type == OutputType::json)
                std::cout << "\"upload\":\"" << std::fixed << (up * 1000 * 1000) << "\",";
        }

        record.ts = ::time(nullptr);
        if (appendHistory(record) && programOptions.output_type == OutputType::verbose)
            row("Saved", "view again with SpeedTest --last", UI.dim);

        if (programOptions.output_type == OutputType::json)
            std::cout << "\"_\":\"all ok\"}" << std::endl;
        return EXIT_SUCCESS;
    }

    auto serverList = sp.serverList();

    if (serverList.empty() && programOptions.selected_server.empty()){
        std::cerr << "Unable to download server list. Try again later" << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "\"error\":\"unable to download server list\"}" << std::endl;
        return EXIT_FAILURE;
    }

    if (programOptions.list)
        return listServers(programOptions, sp, serverList, info);

    if (programOptions.select && programOptions.no_select){
        std::cerr << "--select and --no-select contradict each other" << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "\"error\":\"--select and --no-select contradict each other\"}" << std::endl;
        return EXIT_FAILURE;
    }

    // The picker is the default, but it needs someone to drive it: without a
    // terminal (a pipe, cron, a script) fall back to picking by ping instead.
    bool pickInteractively = !programOptions.no_select && programOptions.selected_server.empty();

    if (pickInteractively && !stdinIsInteractive()){
        if (programOptions.select){
            std::cerr << "--select needs a terminal. Use --list to see the servers "
                      << "and --test-server host:port to pick one." << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"--select requires a terminal\"}" << std::endl;
            return EXIT_FAILURE;
        }
        pickInteractively = false;
    }

    if (!programOptions.selected_server.empty()){

        serverInfo.host.append(programOptions.selected_server);

        for (auto &s : serverList) {
            if (s.host == serverInfo.host) {
                serverInfo = s;
                break;
            }
        }

        if (!sp.setServer(serverInfo)){
            std::cerr << "Unable to reach " << serverInfo.host << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"unable to reach the selected server\"}" << std::endl;
            return EXIT_FAILURE;
        }

        if (programOptions.output_type == OutputType::verbose)
            row("Server", serverInfo.host, UI.bold);
        else if (programOptions.output_type == OutputType::text) {
            std::cout << "TEST_SERVER_HOST=" << serverInfo.host << std::endl;
        }
        else if (programOptions.output_type == OutputType::json) {
            std::cout << "\"server\":{";
            std::cout << "\"host\":\"" << serverInfo.host << "\"";
            std::cout << "},";
        }

    } else if (pickInteractively){

        // Nothing in the fetched list matches --city: offer what speedtest.net
        // finds for that name instead, unfiltered (the search already matched).
        auto pickFrom = serverList;
        auto pickFilter = programOptions.city;
        if (!pickFilter.empty() && filterServers(serverList, pickFilter).empty()){
            auto found = sp.serversMatching(pickFilter);
            if (!found.empty()){
                pickFrom = found;
                pickFilter.clear();
            }
        }

        if (!selectServerInteractive(pickFrom, info, pickFilter,
                                     SPEED_TEST_MIN_SERVER_VERSION_STR, serverInfo)){
            std::cerr << "No server selected." << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"no server selected\"}" << std::endl;
            return EXIT_FAILURE;
        }

        if (!sp.setServer(serverInfo)){
            std::cerr << "Unable to reach " << serverInfo.host << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"unable to reach the selected server\"}" << std::endl;
            return EXIT_FAILURE;
        }

        printServer(programOptions, serverInfo, sp.latency());

    } else {

        auto candidates = matchServers(sp, serverList, programOptions.city);

        if (candidates.empty()){
            std::cerr << "No server matches \"" << programOptions.city << "\". "
                      << "Try --list to see what is available." << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"no server matches the given city\"}" << std::endl;
            return EXIT_FAILURE;
        }

        if (programOptions.output_type == OutputType::verbose){
            std::cout << "  " << UI.dim << "Finding   fastest of " << candidates.size();
            if (programOptions.city.empty())
                std::cout << " nearby servers ";
            else
                std::cout << " servers matching \"" << programOptions.city << "\" ";
            std::cout << std::flush;
        } else if (programOptions.output_type == OutputType::json) {
            std::cout << "\"servers_online\":\"" << serverList.size() << "\",";
        }

        // Without a city filter, only the nearest handful is worth probing.
        int sample_size = programOptions.city.empty() ? 10 : static_cast<int>(candidates.size());

        serverInfo = sp.bestServerWithin(candidates, sample_size, [&programOptions](bool success) {
            if (programOptions.output_type == OutputType::verbose)
                std::cout << (success ? '.' : '*') << std::flush;
        });

        if (programOptions.output_type == OutputType::verbose)
            std::cout << UI.reset << std::endl;

        if (serverInfo.host.empty() || sp.latency() >= INT_MAX){
            std::cerr << "None of the candidate servers answered." << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"no candidate server answered\"}" << std::endl;
            return EXIT_FAILURE;
        }

        printServer(programOptions, serverInfo, sp.latency());
    }

    record.server_name    = serverInfo.name;
    record.server_sponsor = serverInfo.sponsor;
    record.server_host    = serverInfo.host;
    record.distance       = serverInfo.distance;
    record.ping           = sp.latency();

    if (programOptions.output_type == OutputType::verbose)
        row("Ping", std::to_string(sp.latency()) + " ms");
    else if (programOptions.output_type == OutputType::text)
        std::cout << "LATENCY=" << sp.latency() << std::endl;
    else if (programOptions.output_type == OutputType::json) {
        std::cout << "\"ping\":\"";
        std::cout << std::fixed;
        std::cout << sp.latency() << "\",";
    }

    if (programOptions.quality){

        QualityResult quality;
        SpeedMeter qualityMeter("Testing line quality (" + std::to_string(SPEED_TEST_QUALITY_SAMPLE_SIZE) + ")",
                                programOptions.output_type);
        bool ok = sp.lineQuality(serverInfo, quality, SPEED_TEST_QUALITY_SAMPLE_SIZE,
                                 [&qualityMeter](bool success){ qualityMeter.tick(success, -1); });
        qualityMeter.done();

        if (!ok){
            std::cerr << "Line quality measurement failed." << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"line quality measurement failed\"}" << std::endl;
            return EXIT_FAILURE;
        }

        record.jitter = static_cast<long>(quality.jitter_ms + 0.5);

        char loss[64];
        snprintf(loss, sizeof(loss), "%.1f %% (%d/%d replies)",
                 quality.loss_pct, quality.received, quality.sent);

        if (programOptions.output_type == OutputType::verbose){
            row("Latency", "min " + fmtMs(quality.min_ms) + UI.dim + " \xC2\xB7 " + UI.reset
                           + "avg " + fmtMs(quality.avg_ms) + UI.dim + " \xC2\xB7 " + UI.reset
                           + "max " + fmtMs(quality.max_ms));
            row("Jitter", fmtMs(quality.jitter_ms));
            row("Loss", loss, quality.loss_pct > 0 ? UI.bold : nullptr);
        } else if (programOptions.output_type == OutputType::text) {
            std::cout << "LATENCY_MIN=" << fmtMs(quality.min_ms) << std::endl;
            std::cout << "LATENCY_AVG=" << fmtMs(quality.avg_ms) << std::endl;
            std::cout << "LATENCY_MAX=" << fmtMs(quality.max_ms) << std::endl;
            std::cout << "JITTER=" << fmtMs(quality.jitter_ms) << std::endl;
            std::cout << "PACKET_LOSS=" << loss << std::endl;
        } else if (programOptions.output_type == OutputType::json) {
            char body[256];
            snprintf(body, sizeof(body),
                     "\"quality\":{\"min\":\"%.2f\",\"avg\":\"%.2f\",\"max\":\"%.2f\","
                     "\"jitter\":\"%.2f\",\"sent\":\"%d\",\"received\":\"%d\",\"loss\":\"%.1f\"},",
                     quality.min_ms, quality.avg_ms, quality.max_ms, quality.jitter_ms,
                     quality.sent, quality.received, quality.loss_pct);
            std::cout << body;
        }

        record.ts = ::time(nullptr);
        appendHistory(record);

        if (programOptions.output_type == OutputType::json)
            std::cout << "\"_\":\"only quality requested\"}" << std::endl;
        return EXIT_SUCCESS;
    }

    long jitter = 0;
    if (sp.jitter(serverInfo, jitter)){
        record.jitter = jitter;
        if (programOptions.output_type == OutputType::verbose)
            row("Jitter", std::to_string(jitter) + " ms");
        else if (programOptions.output_type == OutputType::text)
            std::cout << "JITTER=" << jitter << std::endl;
        else if (programOptions.output_type == OutputType::json) {
            std::cout << "\"jitter\":\"";
            std::cout << std::fixed;
            std::cout << jitter << "\",";
        }
    } else {
        std::cerr << "Jitter measurement is unavailable at this time." << std::endl;
    }

    if (programOptions.latency) {
        record.ts = ::time(nullptr);
        appendHistory(record);
        if (programOptions.output_type == OutputType::json)
            std::cout << "\"_\":\"only latency requested\"}" << std::endl;
        return EXIT_SUCCESS;
    }


    SpeedMeter preMeter("Determine line type (" + std::to_string(preflightConfigDownload.concurrency) + ")",
                        programOptions.output_type);
    double preSpeed = 0;
    TransferStats preStats;   // only its byte count is used: the data moved adds up
    bool preOk = sp.downloadSpeed(serverInfo, preflightConfigDownload, preSpeed,
                                  [&preMeter](bool success, double mbps){
        preMeter.tick(success, mbps);
    }, &preStats);
    preMeter.done();
    if (!preOk){
        std::cerr << "Pre-flight check failed." << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "\"error\":\"pre-flight check failed\"}" << std::endl;
        return EXIT_FAILURE;
    }

    TestConfig uploadConfig;
    TestConfig downloadConfig;
    testConfigSelector(preSpeed, uploadConfig, downloadConfig);

    if (programOptions.output_type == OutputType::verbose){
        std::string profile = downloadConfig.label;
        size_t pos = profile.find("profile selected ");
        if (pos != std::string::npos)
            profile = profile.substr(pos + strlen("profile selected "));
        row("Line", profile);
    }

    // The download direction always carries the pre-flight's data, even when
    // only the upload is tested.
    TransferStats downStats, upStats;

    if (!programOptions.upload){
        SpeedMeter downMeter("Testing download speed (" + std::to_string(downloadConfig.concurrency) + ")",
                             programOptions.output_type);
        double downloadSpeed = 0;
        bool downOk = sp.downloadSpeed(serverInfo, downloadConfig, downloadSpeed,
                                       [&downMeter](bool success, double mbps){
            downMeter.tick(success, mbps);
        }, &downStats);
        downMeter.done();
        if (downOk){
            record.download = downloadSpeed;
            if (programOptions.output_type == OutputType::verbose){
                row("Download", fmtMbit(downloadSpeed), UI.green_bold);
            } else if (programOptions.output_type == OutputType::text) {
                std::cout << "DOWNLOAD_SPEED=";
                std::cout << std::fixed;
                std::cout << std::setprecision(2);
                std::cout << downloadSpeed << std::endl;
            } else if (programOptions.output_type == OutputType::json) {
                std::cout << "\"download\":\"";
                std::cout << std::fixed;
                std::cout << (downloadSpeed*1000*1000) << "\",";
            }
        } else {
            std::cerr << "Download test failed." << std::endl;
            if (programOptions.output_type == OutputType::json)
                std::cout << "\"error\":\"download test failed\"}" << std::endl;
            return EXIT_FAILURE;
        }
    }

    downStats.bytes += preStats.bytes;

    if (programOptions.download) {
        printLoad(programOptions, sp.latency(), &downStats, nullptr, record);
        record.ts = ::time(nullptr);
        appendHistory(record);
        if (programOptions.output_type == OutputType::json)
            std::cout << "\"_\":\"only download requested\"}" << std::endl;
        return EXIT_SUCCESS;
    }

    SpeedMeter upMeter("Testing upload speed (" + std::to_string(uploadConfig.concurrency) + ")",
                       programOptions.output_type);
    double uploadSpeed = 0;
    bool upOk = sp.uploadSpeed(serverInfo, uploadConfig, uploadSpeed,
                               [&upMeter](bool success, double mbps){
        upMeter.tick(success, mbps);
    }, &upStats);
    upMeter.done();
    if (upOk){
        record.upload = uploadSpeed;
        if (programOptions.output_type == OutputType::verbose){
            row("Upload", fmtMbit(uploadSpeed), UI.cyan_bold);
        } else if (programOptions.output_type == OutputType::text) {
            std::cout << "UPLOAD_SPEED=";
            std::cout << std::fixed;
            std::cout << std::setprecision(2);
            std::cout << uploadSpeed << std::endl;
        } else if (programOptions.output_type == OutputType::json) {
            std::cout << "\"upload\":\"";
            std::cout << std::fixed;
            std::cout << (uploadSpeed*1000*1000) << "\",";
        }

    } else {
        std::cerr << "Upload test failed." << std::endl;
        if (programOptions.output_type == OutputType::json)
            std::cout << "\"error\":\"upload test failed\"}" << std::endl;
        return EXIT_FAILURE;
    }

    printLoad(programOptions, sp.latency(), &downStats, &upStats, record);

    if (programOptions.share){
        std::string share_it;
        if (sp.share(serverInfo, share_it)) {
            if (programOptions.output_type == OutputType::verbose) {
                row("Share", share_it);
            } else if (programOptions.output_type == OutputType::text) {
                std::cout << "IMAGE_URL=" << share_it << std::endl;
            } else if (programOptions.output_type == OutputType::json) {
                std::cout << "\"share\":\"" << share_it << "\",";
            }
        }
    }

    record.ts = ::time(nullptr);
    if (appendHistory(record) && programOptions.output_type == OutputType::verbose)
        row("Saved", "view again with SpeedTest --last", UI.dim);

    if (programOptions.output_type == OutputType::json)
        std::cout << "\"_\":\"all ok\"}" << std::endl;

    return EXIT_SUCCESS;
}
