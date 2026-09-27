//
// Persistent log of past runs, so results can be reviewed without re-testing.
//

#include "RunHistory.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace {

bool ensureParentDirs(const std::string& path) {
    size_t pos = 0;
    while ((pos = path.find('/', pos + 1)) != std::string::npos) {
        std::string dir = path.substr(0, pos);
        if (!dir.empty() && ::mkdir(dir.c_str(), 0755) != 0 && errno != EEXIST)
            return false;
    }
    return true;
}

std::string jsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out += c;
        }
    }
    return out;
}

std::string extractString(const std::string& line, const std::string& key) {
    std::string needle = "\"" + key + "\":\"";
    size_t pos = line.find(needle);
    if (pos == std::string::npos) return "";
    pos += needle.size();

    std::string out;
    while (pos < line.size()) {
        char c = line[pos];
        if (c == '\\' && pos + 1 < line.size()) {
            out += line[pos + 1];
            pos += 2;
            continue;
        }
        if (c == '"') break;
        out += c;
        pos++;
    }
    return out;
}

double extractNumber(const std::string& line, const std::string& key, double fallback) {
    std::string needle = "\"" + key + "\":";
    size_t pos = line.find(needle);
    if (pos == std::string::npos) return fallback;
    pos += needle.size();
    char* end = nullptr;
    double val = std::strtod(line.c_str() + pos, &end);
    return end == line.c_str() + pos ? fallback : val;
}

} // namespace

std::string historyFilePath() {
    const char* xdg = ::getenv("XDG_STATE_HOME");
    const char* home = ::getenv("HOME");
    std::string base = (xdg && *xdg) ? xdg : ((home && *home) ? std::string(home) + "/.local/state" : "./.local/state");
    return base + "/speedtest++/history.jsonl";
}

std::string historyJsonLine(const RunRecord& r) {
    // The strings are variable length (sponsor names can be long), so the
    // numbers are formatted on their own rather than into one fixed buffer,
    // which used to cut long lines off mid-object.
    char numbers[192];
    snprintf(numbers, sizeof(numbers),
             "\"distance\":%.2f,\"ping\":%ld,\"jitter\":%ld,\"download\":%.2f,\"upload\":%.2f,"
             "\"loaded_down\":%.2f,\"loaded_up\":%.2f}",
             r.distance, r.ping, r.jitter, r.download, r.upload, r.loaded_down, r.loaded_up);

    return "{\"ts\":" + std::to_string(r.ts)
           + ",\"ip\":\"" + jsonEscape(r.ip)
           + "\",\"isp\":\"" + jsonEscape(r.isp)
           + "\",\"city\":\"" + jsonEscape(r.city)
           + "\",\"server\":\"" + jsonEscape(r.server_name)
           + "\",\"sponsor\":\"" + jsonEscape(r.server_sponsor)
           + "\",\"host\":\"" + jsonEscape(r.server_host)
           + "\"," + numbers;
}

bool appendHistory(const RunRecord& record) {
    std::string path = historyFilePath();
    if (!ensureParentDirs(path)) return false;
    std::ofstream out(path, std::ios::app);
    if (!out) return false;
    out << historyJsonLine(record) << "\n";
    return out.good();
}

std::vector<RunRecord> readHistory(size_t last_n) {
    std::vector<RunRecord> records;
    std::ifstream in(historyFilePath());
    if (!in || last_n == 0) return records;

    std::deque<std::string> tail;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        tail.push_back(line);
        if (tail.size() > last_n) tail.pop_front();
    }

    for (const auto& l : tail) {
        RunRecord r;
        r.ts             = static_cast<long long>(extractNumber(l, "ts", 0));
        r.ip             = extractString(l, "ip");
        r.isp            = extractString(l, "isp");
        r.city           = extractString(l, "city");
        r.server_name    = extractString(l, "server");
        r.server_sponsor = extractString(l, "sponsor");
        r.server_host    = extractString(l, "host");
        r.distance       = extractNumber(l, "distance", -1);
        r.ping           = static_cast<long>(extractNumber(l, "ping", -1));
        r.jitter         = static_cast<long>(extractNumber(l, "jitter", -1));
        r.download       = extractNumber(l, "download", -1);
        r.upload         = extractNumber(l, "upload", -1);
        r.loaded_down    = extractNumber(l, "loaded_down", -1);
        r.loaded_up      = extractNumber(l, "loaded_up", -1);
        if (r.ts > 0) records.push_back(r);
    }
    return records;
}

std::string formatTimestamp(long long ts) {
    time_t when = static_cast<time_t>(ts);
    struct tm tmbuf;
    if (!localtime_r(&when, &tmbuf)) return "?";
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tmbuf);
    return std::string(buf);
}

std::string formatAgo(long long ts) {
    long long diff = static_cast<long long>(::time(nullptr)) - ts;
    if (diff < 0) diff = 0;
    char buf[48];
    if (diff < 60) return "just now";
    if (diff < 3600) snprintf(buf, sizeof(buf), "%lld min ago", diff / 60);
    else if (diff < 86400) snprintf(buf, sizeof(buf), "%lldh %lldm ago", diff / 3600, (diff % 3600) / 60);
    else snprintf(buf, sizeof(buf), "%lld days ago", diff / 86400);
    return std::string(buf);
}
