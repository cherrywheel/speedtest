#ifndef SPEEDTEST_SPEEDTESTCLIENT_H
#define SPEEDTEST_SPEEDTESTCLIENT_H


#include <atomic>
#include <ctime>
#include <netdb.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <unistd.h>
#include "SpeedTest.h"
#include "DataTypes.h"
class SpeedTestClient {
public:
    explicit SpeedTestClient(const ServerInfo& serverInfo);
    ~SpeedTestClient();

    bool connect();
    bool ping(long &millisec);
    bool pingMicros(long &microsec);
    bool upload(long size, long chunk_size, long &millisec);
    bool download(long size, long chunk_size, long &millisec);
    float version();
    const std::string& versionString();
    bool versionAtLeast(const std::string& minimum);

    // Dotted versions are compared component by component: "2.11" is newer
    // than "2.3", which a plain float comparison gets backwards.
    static bool versionAtLeast(const std::string& version, const std::string& minimum);
    const std::pair<std::string, int> hostport();
    void close();

    // Read/write timeout for this client's sockets, reapplied on reconnect.
    // 0 (the default) blocks indefinitely, as the transfer code expects.
    void setTimeout(int seconds);

    // Adds the payload bytes to `counter` as they move, so that throughput can
    // be read in the middle of a transfer. Not owned; may be shared by clients.
    void setByteCounter(std::atomic<unsigned long long>* counter);


private:
    bool mkSocket();
    ServerInfo mServerInfo;
    int mSocketFd;
    int mTimeoutSec;
    std::atomic<unsigned long long>* mByteCounter = nullptr;
    float mServerVersion;
    std::string mServerVersionString;
    static bool readLine(int& fd, std::string& buffer);
    static bool writeLine(int& fd, const std::string& buffer);
};

typedef bool (SpeedTestClient::*opFn)(const long size, const long chunk_size, long &millisec);
#endif //SPEEDTEST_SPEEDTESTCLIENT_H
