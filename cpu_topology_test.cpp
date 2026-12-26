#include "util/helpers/CpuTopology.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
namespace fs = std::filesystem;
using namespace CpuTopology;

static void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << text << "\n";
}

// builds a fake sysfs: cpus[i] = {online, capacity-or-empty, maxfreq-or-empty}
struct FakeCpu { int idx; bool online; std::string capacity; std::string maxFreq; };
static fs::path buildFake(const std::string& name, const std::vector<FakeCpu>& cpus) {
    fs::path root = fs::temp_directory_path() / ("fake_cpu_" + name);
    fs::remove_all(root);
    for (auto& c : cpus) {
        fs::path d = root / ("cpu" + std::to_string(c.idx));
        fs::create_directories(d);
        if (c.idx != 0) writeFile(d / "online", c.online ? "1" : "0");
        if (!c.capacity.empty()) writeFile(d / "cpu_capacity", c.capacity);
        if (!c.maxFreq.empty()) { fs::create_directories(d / "cpufreq"); writeFile(d / "cpufreq/cpuinfo_max_freq", c.maxFreq); }
    }
    return root;
}

int main() {
    // 1) Snapdragon-like 4+4 with ARM capacity, LOW cores on 0-3 (the case the user wants to test)
    {
        std::vector<FakeCpu> c;
        for (int i = 0; i < 4; i++) c.push_back({i, true, "462", ""});
        for (int i = 4; i < 8; i++) c.push_back({i, true, "1024", ""});
        auto cpus = Detect(buildFake("a", c));
        assert(cpus.size() == 8);
        assert(ClusterCount(cpus) == 2);
        assert(MaskForRank(cpus, 0) == 0xF0); // strong = 4..7
        assert(MaskForRank(cpus, 1) == 0x0F); // weak   = 0..3
        printf("[ok] 4+4 capacity: strong=0xF0 weak=0x0F\n");
    }
    // 2) Reversed numbering: strong cores are 0-3, weak 4-7 (order must NOT be assumed)
    {
        std::vector<FakeCpu> c;
        for (int i = 0; i < 4; i++) c.push_back({i, true, "1024", ""});
        for (int i = 4; i < 8; i++) c.push_back({i, true, "462", ""});
        auto cpus = Detect(buildFake("b", c));
        assert(MaskForRank(cpus, 0) == 0x0F);
        assert(MaskForRank(cpus, 1) == 0xF0);
        printf("[ok] reversed numbering detected from capacity, not order\n");
    }
    // 3) Three clusters (1 prime + 3 gold + 4 silver), non-contiguous (prime = cpu 7)
    {
        std::vector<FakeCpu> c;
        for (int i = 0; i < 4; i++) c.push_back({i, true, "600", ""});
        for (int i = 4; i < 7; i++) c.push_back({i, true, "870", ""});
        c.push_back({7, true, "1024", ""});
        auto cpus = Detect(buildFake("c", c));
        assert(ClusterCount(cpus) == 3);
        assert(MaskForRank(cpus, 0) == 0x80);
        assert(MaskForRank(cpus, 1) == 0x70);
        assert(MaskForRank(cpus, 2) == 0x0F);
        printf("[ok] 3 clusters with non-contiguous prime core\n");
    }
    // 4) Offline CPU is excluded and marked offline
    {
        std::vector<FakeCpu> c;
        for (int i = 0; i < 4; i++) c.push_back({i, true, "462", ""});
        c.push_back({4, false, "1024", ""});
        c.push_back({5, true, "1024", ""});
        auto cpus = Detect(buildFake("d", c));
        assert(cpus[4].clusterRank == kRankOffline);
        assert(MaskForRank(cpus, 0) == 0x20);
        printf("[ok] offline CPU excluded\n");
    }
    // 5) Capacity missing on one online CPU: must fall back to max freq for ALL, never mix units
    {
        std::vector<FakeCpu> c;
        c.push_back({0, true, "", "1800000"});
        c.push_back({1, true, "", "1800000"});
        c.push_back({2, true, "", "2800000"});
        c.push_back({3, true, "", "2800000"});
        auto cpus = Detect(buildFake("e", c));
        assert(ClusterCount(cpus) == 2);
        assert(MaskForRank(cpus, 0) == 0x0C);
        printf("[ok] max-freq fallback when capacity absent\n");
    }
    // 6) Nothing readable: topology unknown, no ranks guessed
    {
        std::vector<FakeCpu> c;
        for (int i = 0; i < 4; i++) c.push_back({i, true, "", ""});
        auto cpus = Detect(buildFake("f", c));
        assert(ClusterCount(cpus) == 0);
        for (auto& cpu : cpus) assert(cpu.clusterRank == kRankUnknown);
        printf("[ok] unknown topology -> no guessed clusters\n");
    }
    // 7) Homogeneous machine: one cluster only
    {
        std::vector<FakeCpu> c;
        for (int i = 0; i < 8; i++) c.push_back({i, true, "1024", ""});
        auto cpus = Detect(buildFake("g", c));
        assert(ClusterCount(cpus) == 1);
        printf("[ok] homogeneous: single cluster\n");
    }
    // 8) Real host sysfs (this sandbox): must not crash and must report sane values
    {
        auto cpus = Detect();
        printf("[info] host: %zu cpus detected, clusters=%d\n", cpus.size(), ClusterCount(cpus));
        for (auto& c : cpus) printf("       cpu%d online=%d rank=%d cap=%llu\n", c.index, c.online, c.clusterRank, (unsigned long long)c.capacity);
        assert(!cpus.empty());
        printf("[ok] real sysfs read without errors\n");
    }
    printf("ALL TESTS PASSED\n");
}
