#include <cstdio>
#include <cstdlib>

#include "itch_builder.hpp"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <out file> <n_events>\n", argv[0]);
        return 1;
    }
    const auto feed = itchbuild::make_feed(42, std::atoi(argv[2]));

    std::FILE* f = std::fopen(argv[1], "wb");
    if (f == nullptr) {
        std::perror("open");
        return 1;
    }
    std::fwrite(feed.bytes.data(), 1, feed.bytes.size(), f);
    std::fclose(f);
    std::printf("wrote %zu bytes, %zu orders resting at the end\n",
                feed.bytes.size(), feed.live.size());
    return 0;
}