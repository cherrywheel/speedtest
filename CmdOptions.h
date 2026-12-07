#ifndef SPEEDTEST_CMDOPTIONS_H
#define SPEEDTEST_CMDOPTIONS_H
#include <getopt.h>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

enum OutputType { verbose, text, json };


typedef struct program_options_t {
    bool help     = false;
    bool latency  = false;
    bool download = false;
    bool upload   = false;
    bool share    = false;
    bool insecure = false;
    bool select    = false;
    bool no_select = false;
    bool list      = false;
    bool last      = false;
    bool yandex    = false;
    bool fast      = false;
    bool quality   = false;
    bool history   = false;
    std::string selected_server = "";
    std::string quality_server  = "";
    std::string city = "";
    std::string location = "";
    size_t list_count = 25;
    size_t history_count = 10;
    OutputType output_type = OutputType::verbose;
} ProgramOptions;

static struct option CmdLongOptions[] = {
        {"help",        no_argument,       0, 'h' },
        {"latency",     no_argument,       0, 'l' },
        {"download",    no_argument,       0, 'd' },
        {"upload",      no_argument,       0, 'u' },
        {"share",       no_argument,       0, 's' },
        {"insecure",    no_argument,       0, 'i' },
        {"quality",     no_argument,       0, 'q' },
        {"quality-server", required_argument, 0, 'Q' },
        {"select",      no_argument,       0, 'S' },
        {"no-select",   no_argument,       0, 'n' },
        {"list",        optional_argument, 0, 'L' },
        {"last",        no_argument,       0, 'y' },
        {"yandex",      no_argument,       0, 'Y' },
        {"fast",        no_argument,       0, 'F' },
        {"history",     optional_argument, 0, 'H' },
        {"city",        required_argument, 0, 'c' },
        {"location",    required_argument, 0, 1001 },
        {"test-server", required_argument, 0, 't' },
        {"output",      required_argument, 0, 'o' },
        {0,             0,                 0,  0  }
};

const char *optStr = "hldusiqQ:SnyYFL::H::c:t:o:";

bool ParseOptions(const int argc, const char **argv, ProgramOptions& options){
    int long_index =0;
    int opt = 0;
    while ((opt = getopt_long(argc, (char **)argv, optStr, CmdLongOptions, &long_index )) != -1) {
        switch (opt){
            case 'h':
                options.help     = true;
                break;
            case 'l':
                options.latency  = true;
                break;
            case 'd':
                options.download = true;
                break;
            case 'u':
                options.upload   = true;
                break;
            case 's':
                options.share    = true;
                break;
            case 'i':
                options.insecure = true;
                break;
            case 'q':
                options.quality  = true;
                break;
            case 'Q':
                options.quality  = true;
                options.quality_server.append(optarg);
                break;
            case 'S':
                options.select    = true;
                break;
            case 'n':
                options.no_select = true;
                break;
            case 'L':
                options.list     = true;
                if (optarg) {
                    long count = strtol(optarg, nullptr, 10);
                    if (count < 1) {
                        std::cerr << "--list expects a positive number of servers" << std::endl;
                        return false;
                    }
                    options.list_count = static_cast<size_t>(count);
                }
                break;
            case 'y':
                options.last     = true;
                break;
            case 'Y':
                options.yandex   = true;
                break;
            case 'F':
                options.fast     = true;
                break;
            case 'H':
                options.history  = true;
                if (optarg) {
                    long count = strtol(optarg, nullptr, 10);
                    if (count < 1) {
                        std::cerr << "--history expects a positive number of results" << std::endl;
                        return false;
                    }
                    options.history_count = static_cast<size_t>(count);
                }
                break;
            case 'c':
                options.city.append(optarg);
                break;
            case 1001:
                options.location = optarg;
                break;
            case 't':
                options.selected_server.append(optarg);
                break;
            case 'o':
                if (strcmp(optarg, "verbose") == 0)
                    options.output_type = OutputType::verbose;
                else if (strcmp(optarg, "text") == 0)
                    options.output_type = OutputType::text;
                else if (strcmp(optarg, "json") == 0)
                    options.output_type = OutputType::json;
                else {
                    std::cerr << "Unsupported output type " << optarg << std::endl;
                    std::cerr << "Supported output type: default, text, json" <<std::endl;
                    return false;
                }

                break;
            default:
                return false;
        }

    }

    // --quality-server X is just a quality run pinned to one server.
    if (!options.quality_server.empty() && options.selected_server.empty())
        options.selected_server = options.quality_server;

    return true;
}


#endif //SPEEDTEST_CMDOPTIONS_H
