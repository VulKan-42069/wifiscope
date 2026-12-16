#pragma once

#include <cstddef>
#include <string>

namespace ui {

enum class Style {
    Reset,
    Bold,
    Dim,
    Red,
    Green,
    Yellow,
    Blue,
    Magenta,
    Cyan,
    White,
    Gray,
    BoldRed,
    BoldYellow,
    BoldGreen,
    BoldCyan,
    BoldBlue,
    BoldMagenta,
    BoldWhite,
};

struct BoxChars {
    const char* h;
    const char* v;
    const char* tl;
    const char* tr;
    const char* bl;
    const char* br;
    const char* ml;
    const char* mr;
    const char* tee;
    const char* cross;
};

void init(bool colorAllowed, bool asciiBorders);
bool colorOn();
bool asciiMode();
const BoxChars& box();
std::string paint(Style style, const std::string& text);
std::string styleCode(Style style);
void clearScreen();
int termWidth();
bool stdinIsTty();
bool stdoutIsTty();
std::string repeat(const std::string& s, size_t count);
std::string hline(size_t width);

} // namespace ui
