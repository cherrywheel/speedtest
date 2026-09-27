//
// Persistent log of past runs, so results can be reviewed without re-testing.
//

#ifndef SPEEDTEST_RUNHISTORY_H
#define SPEEDTEST_RUNHISTORY_H

#include <string>
#include <vector>

struct RunRecord {
    long long ts = 0;                 // unix seconds
    std::string ip, isp, city;        // client
    std::string server_name, server_sponsor, server_host;
    double distance = -1;             // km
    long ping   = -1;                 // ms
    long jitter = -1;                 // ms
    double download = -1;             // Mbit/s
    double upload   = -1;             // Mbit/s
    double loaded_down = -1;          // ms, latency while downloading
    double loaded_up   = -1;          // ms, latency while uploading
};

// $XDG_STATE_HOME/speedtest++/history.jsonl (~/.local/state by default).
std::string historyFilePath();

// One JSON object per line, append-only.
std::string historyJsonLine(const RunRecord& record);
bool appendHistory(const RunRecord& record);

// The most recent `last_n` records, oldest first. Empty when nothing is saved.
std::vector<RunRecord> readHistory(size_t last_n);

std::string formatTimestamp(long long ts);   // "2026-07-26 17:36"
std::string formatAgo(long long ts);         // "25 min ago"

#endif //SPEEDTEST_RUNHISTORY_H
