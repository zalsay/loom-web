#include "g_teacher_history.h"

#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

namespace S = GTeacherHistory::Storage;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path dir = fs::path(argv[1]) / "sd";
    assert(fs::create_directory(dir));
    auto a = std::make_unique<S::Data>();
    auto b = std::make_unique<S::Data>();
    auto load = [&] { assert(S::Load(dir.c_str(), *a, *b)); };
    load();
    assert(a->count == 0);
    for (int i = 1; i <= 25; ++i) {
        auto q = "问题 " + std::to_string(i), r = "回答\n" + std::to_string(i);
        assert(S::Store(dir.c_str(), *a, q.c_str(), r.c_str()));
        load(); // Simulate reopening the store, not just reading the RAM copy.
    }
    assert(a->count == 20 && a->serial == 25);
    assert(!std::strcmp(a->turns[0].reply, "回答\n25"));
    assert(!std::strcmp(a->turns[19].transcript, "问题 6"));
    const auto committed = dir / (a->slot == 0 ? "turn0.dat" : "turn1.dat");
    const auto inactive = dir / (a->slot == 0 ? "turn1.dat" : "turn0.dat");
    std::ofstream(dir / "turns.tmp") << "partial";
    load();
    assert(a->serial == 25);
    assert(fs::create_directory(inactive)); // FAT inactive destination cannot be replaced.
    assert(!S::Store(dir.c_str(), *a, "bad write", "not committed"));
    assert(fs::remove(inactive));
    load();
    assert(a->serial == 25 && a->count == 20);
    assert(!S::Store(dir.c_str(), *a, std::string(513, 'x').c_str(), "oversize"));
    assert(!S::Store(dir.c_str(), *a, "empty reply", ""));
    const auto old_copy = fs::path(argv[1]) / "previous";
    assert(fs::copy_file(committed, old_copy));
    assert(S::Store(dir.c_str(), *a, "latest", "saved"));
    fs::copy_file(old_copy, committed); // Power loss after rename, before old snapshot retirement.
    load();
    assert(a->serial == 26 && a->count == 20 && !std::strcmp(a->turns[0].reply, "saved"));
    std::ofstream(inactive, std::ios::binary | std::ios::trunc) << "corrupt";
    load();
    assert(a->serial == 25);
    std::ofstream(committed, std::ios::binary | std::ios::trunc) << "corrupt";
    load();
    assert(a->serial == 0 && a->count == 0);
    assert(S::Store(dir.c_str(), *a, "recovered", "OK"));
    load();
    assert(a->count == 1 && !std::strcmp(a->turns[0].reply, "OK"));
    assert(!S::Store((dir / "missing").c_str(), *a, "no card", "text"));
    std::cout << "PASS: SD cap, restart, failed publish, interrupted cleanup, corrupt fallback, no card\n";
}
