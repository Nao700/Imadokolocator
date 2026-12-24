// Makes a spots.bin from a downloaded list, as the apps do.
//
//   imdk_spots pota|sota LIST.csv OUT.bin YYYYMMDD
//   imdk_spots merge BASE.bin POTA.bin SOTA.bin OUT.bin      (- for none)
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "imdk/spot_files.h"

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    std::string out;
    if (argc == 5 && (mode == "pota" || mode == "sota")) {
        std::ifstream f(argv[2], std::ios::binary);
        const std::string csv((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        out = imdk::spots_from_csv(csv, mode == "pota" ? imdk::kPota : imdk::kSota, std::atoi(argv[4]));
    } else if (argc == 6 && mode == "merge") {
        imdk::FileSource f[3];
        imdk::ByteSource* s[3];
        for (int i = 0; i < 3; ++i) s[i] = f[i].open(argv[2 + i]) ? &f[i] : nullptr;
        out = imdk::merge_spots(s[0], s[1], s[2]);
    } else {
        std::fprintf(stderr, "usage: imdk_spots pota|sota LIST.csv OUT.bin YYYYMMDD\n"
                             "       imdk_spots merge BASE.bin POTA.bin SOTA.bin OUT.bin\n");
        return 2;
    }
    if (out.empty()) {
        std::fprintf(stderr, "no spots\n");
        return 1;
    }
    std::ofstream o(argv[mode == "merge" ? 5 : 3], std::ios::binary);
    o.write(out.data(), static_cast<std::streamsize>(out.size()));
    o.close();
    return o ? 0 : 1;
}
