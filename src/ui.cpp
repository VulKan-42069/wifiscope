#include "ui.h"

#include <cstdlib>
#include <iostream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace ui {
namespace {

bool g_color = false;
bool g_ascii = false;

const char* styleSequence(Style style) {
    switch (style) {
        case Style::Reset: return "\x1b[0m";
        case Style::Bold: return "\x1b[1m";
        case Style::Dim: return "\x1b[2m";
        case Style::Red: return "\x1b[31m";
        case Style::Green: return "\x1b[32m";
        case Style::Yellow: return "\x1b[33m";
        case Style::Blue: return "\x1b[34m";
        case Style::Magenta: return "\x1b[35m";
        case Style::Cyan: return "\x1b[36m";
        case Style::White: return "\x1b[37m";
        case Style::Gray: return "\x1b[90m";
        case Style::BoldRed: return "\x1b[1;31m";
        case Style::BoldYellow: return "\x1b[1;33m";
        case Style::BoldGreen: return "\x1b[1;32m";
        case Style::BoldCyan: return "\x1b[1;36m";
        case Style::BoldBlue: return "\x1b[1;34m";
        case Style::BoldMagenta: return "\x1b[1;35m";
        case Style::BoldWhite: return "\x1b[1;37m";
    }
    return "\x1b[0m";
}

bool envSet(const char* name) {
    const char* v = std::getenv(name);
    return v && *v;
}

} // namespace

void init(bool colorAllowed, bool asciiBorders) {
    g_ascii = asciiBorders;
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    bool vt = false;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (out && out != INVALID_HANDLE_VALUE && GetConsoleMode(out, &mode)) {
        if (SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) vt = true;
        g_color = colorAllowed && vt && !envSet("NO_COLOR");
    } else {
        g_color = false;
    }
#else
    g_color = colorAllowed && isatty(STDOUT_FILENO) && !envSet("NO_COLOR");
#endif
}

bool colorOn() { return g_color; }
bool asciiMode() { return g_ascii; }

const BoxChars& box() {
    static const BoxChars unicode{"─", "│", "┌", "┐", "└", "┘", "├", "┤", "┬", "┼"};
    static const BoxChars ascii{"-", "|", "+", "+", "+", "+", "+", "+", "+", "+"};
    return g_ascii ? ascii : unicode;
}

std::string styleCode(Style style) { return g_color ? styleSequence(style) : ""; }

std::string paint(Style style, const std::string& text) {
    if (!g_color) return text;
    return std::string(styleSequence(style)) + text + "\x1b[0m";
}

void clearScreen() {
    if (!stdoutIsTty()) return;
#if defined(_WIN32)
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE) {
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if (GetConsoleScreenBufferInfo(out, &info)) {
            std::cout << "\x1b[2J\x1b[H";
            std::cout.flush();
            return;
        }
    }
    std::system("cls");
#else
    std::cout << "\x1b[2J\x1b[H";
    std::cout.flush();
#endif
}

int termWidth() {
#if defined(_WIN32)
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (out && out != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(out, &info)) {
        int w = info.srWindow.Right - info.srWindow.Left + 1;
        if (w > 0) return w;
    }
#else
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) return ws.ws_col;
#endif
    const char* cols = std::getenv("COLUMNS");
    if (cols && *cols) {
        const int w = std::atoi(cols);
        if (w > 0) return w;
    }
    return 120;
}

bool stdinIsTty() {
#if defined(_WIN32)
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

bool stdoutIsTty() {
#if defined(_WIN32)
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

std::string repeat(const std::string& s, size_t count) {
    std::string out;
    out.reserve(s.size() * count);
    for (size_t i = 0; i < count; ++i) out += s;
    return out;
}

std::string hline(size_t width) { return repeat(box().h, width); }

} // namespace ui
