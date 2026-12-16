#include <iostream>
#include <string>
#include <vector>

#include "app.h"

namespace {

void printUsage() {
    std::cout
        << "WiFiScope 1.0.0 - cross-platform Wi-Fi scanner and passive monitor\n\n"
        << "Usage:\n"
        << "  wifiscope [global options] [command [arguments]]\n"
        << "  With no command an interactive shell starts.\n\n"
        << "Global options (before the command):\n"
        << "  -i, --interface <n|name>   Select a wireless interface\n"
        << "      --json                 Machine-readable JSON on stdout\n"
        << "      --no-color             Disable ANSI colors\n"
        << "      --ascii                Use ASCII instead of Unicode box drawing\n"
        << "  -h, --help                 Show this help\n"
        << "  -v, --version              Show the version\n\n"
        << "Commands:\n"
        << "  scan                       Trigger a fresh scan and show networks\n"
        << "  list                       Show cached results\n"
        << "  show <n> [--raw]           Show full details for network n\n"
        << "  interfaces                 List wireless interfaces\n"
        << "  interface <n|name>         Select an interface\n"
        << "  monitor [options]          Passive monitor-mode capture (no injection)\n"
        << "  watch [seconds]            Rescan periodically (default 5 s)\n"
        << "  export <file>              Export .json (full) or .csv (summary)\n"
        << "  help                       Detailed help (also available interactively)\n\n"
        << "Examples:\n"
        << "  wifiscope scan\n"
        << "  wifiscope --json scan > survey.json\n"
        << "  wifiscope monitor --time 60 --band 5\n";
}

} // namespace

int main(int argc, char** argv) {
    wifi::AppOptions options;
    std::vector<std::string> command;
    int i = 1;
    for (; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--") {
            ++i;
            break;
        }
        if (arg == "-h" || arg == "--help") {
            printUsage();
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "WiFiScope 1.0.0\n";
            return 0;
        }
        if (arg == "--no-color") {
            options.color = false;
            continue;
        }
        if (arg == "--color") {
            options.color = true;
            continue;
        }
        if (arg == "--ascii") {
            options.ascii = true;
            continue;
        }
        if (arg == "--json") {
            options.json = true;
            continue;
        }
        if (arg == "-i" || arg == "--interface") {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << arg << "\n";
                printUsage();
                return 2;
            }
            options.interfaceName = argv[++i];
            continue;
        }
        if (!arg.empty() && arg[0] == '-') {
            std::cerr << "Unknown option: " << arg << "\n";
            printUsage();
            return 2;
        }
        break;
    }
    for (; i < argc; ++i) command.emplace_back(argv[i]);

    wifi::App app(options);
    return app.run(command);
}
