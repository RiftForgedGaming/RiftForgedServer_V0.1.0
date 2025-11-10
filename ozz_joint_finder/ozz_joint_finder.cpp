// ozz_dump_indices.cpp
#include "ozz/animation/runtime/skeleton.h"
#include "ozz/base/io/stream.h"
#include "ozz/base/io/archive.h"
#include <cstdio>
int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: ozz_dump_indices skeleton.ozz\n"); return 1; }
    ozz::animation::Skeleton skel;
    ozz::io::File file(argv[1], "rb");
    if (!file.opened()) { std::fprintf(stderr, "error: cannot open %s\n", argv[1]); return 1; }
    ozz::io::IArchive ar(&file);
    ar >> skel;
    const auto names = skel.joint_names();
    for (int i = 0; i < skel.num_joints(); ++i) {
        std::printf("%d,%s\n", i, names[i]);
    }
    return 0;
}
