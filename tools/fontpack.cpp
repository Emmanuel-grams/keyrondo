// fontpack <font file> <scrambled file>: what the build puts into Keyrondo in place of an EG Tessel font file.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include "../src/ui/fontpack.h"

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "fontpack <font file> <scrambled file>\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<char> data;
    if (in) data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (data.size() < 12) {  // not even a font's header
        std::fprintf(stderr, "fontpack: can't read %s\n", argv[1]);
        return 1;
    }
    FontPack::scramble(data.data(), data.size());
    std::ofstream out(argv[2], std::ios::binary | std::ios::trunc);
    out.write(data.data(), std::streamsize(data.size()));
    if (!out) {
        std::fprintf(stderr, "fontpack: can't write %s\n", argv[2]);
        return 1;
    }
    return 0;
}
