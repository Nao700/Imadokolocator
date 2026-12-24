// Prints the QZSS L1S disaster messages in a receiver's output (NMEA $QZQSM
// or u-blox UBX-RXM-SFRBX), read from standard input or a file.
//
//   imdk_l1s [--now YYYY-MM-DD] [--records] [--place CODE,LAT,LON] [FILE]
//
// --place adds how each report concerns a place in this municipality.
// --records is for the tests: only the texts, each followed by a line with
// U+001E, and "-" for a message that is not reported.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

#include "imdk/nmea.h"
#include "imdk/ubx.h"

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    imdk::UtcTime now;
    const std::time_t t = std::time(nullptr);
    const std::tm* g = std::gmtime(&t);
    now = {g->tm_year + 1900, g->tm_mon + 1, g->tm_mday, g->tm_hour, g->tm_min};
    std::FILE* in = stdin;
    bool records = false, place = false;
    unsigned code = 0;
    double lat = 0, lon = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--now") == 0 && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%d-%d-%d", &now.year, &now.month, &now.day) != 3) return 2;
        } else if (std::strcmp(argv[i], "--place") == 0 && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%u,%lf,%lf", &code, &lat, &lon) != 3) return 2;
            place = true;
        } else if (std::strcmp(argv[i], "--records") == 0) {
            records = true;
        } else if (!(in = std::fopen(argv[i], "rb"))) {
            std::fprintf(stderr, "cannot open %s\n", argv[i]);
            return 1;
        }
    }

    imdk::NmeaParser nmea;
    imdk::UbxParser ubx;
    imdk::L1sDecoder decoder;
    const auto show = [&](const imdk::L1sFrame& f) {
        imdk::L1sReport r;
        const bool ok = decoder.decode(f, now, r);
        static const char* const levels[] = {"", "【警報】", "【緊急】"};
        static const char* const matches[] = {"（対象地域 不明）", "（対象外）", "（周辺が対象）", "（対象）"};
        if (ok && place && !records) std::printf("%s", matches[static_cast<int>(imdk::match_area(r, code, lat, lon))]);
        if (records)
            std::printf("%s\n\x1e\n", ok ? r.text.c_str() : "-");
        else if (ok)
            std::printf("%s%s\n%s\n\n", levels[static_cast<int>(r.level)], r.title.c_str(), r.text.c_str());
    };
    for (int c; (c = std::fgetc(in)) != EOF;) {
        if (nmea.feed(static_cast<char>(c)) == imdk::NmeaParser::Event::L1s) show(nmea.l1s());
        imdk::L1sFrame f;
        if (ubx.feed(static_cast<uint8_t>(c)) && ubx.type() == imdk::kUbxRxmSfrbx &&
            imdk::l1s_from_sfrbx(ubx.payload(), ubx.size(), f))
            show(f);
    }
    return 0;
}
