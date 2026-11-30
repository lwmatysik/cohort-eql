// Merging two logs of one character (laptop and desktop).
#include <filesystem>
#include <fstream>
#include <sstream>

#include "check.h"
#include "core/LogMerge.h"

namespace fs = std::filesystem;
using namespace eqb;

namespace {
fs::path put(const std::string& name, const std::string& text) {
    const fs::path p = fs::temp_directory_path() / name;
    std::ofstream(p, std::ios::binary) << text;
    return p;
}
std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
}  // namespace

TEST(merge_two_computers_logs) {
    // The desktop played in the evening; the laptop's log began as a copy of the desktop's (the
    // first two lines) and went on the next morning. CRLF, as the game writes.
    const auto desk = put("eqb_merge_desk.txt",
                          "[Sun Nov 29 20:00:00 2026] Welcome to EverQuest Legends!\r\n"
                          "[Sun Nov 29 20:00:05 2026] You have entered The Plane of Hate.\r\n"
                          "[Sun Nov 29 20:10:00 2026] You can use the ability Harm Touch again in 9 seconds.\r\n"
                          "[Sun Nov 29 20:10:00 2026] You can use the ability Harm Touch again in 9 seconds.\r\n"
                          "[Sun Nov 29 21:00:00 2026] You have slain a Knight of Innoruuk!\r\n");
    const auto lap = put("eqb_merge_lap.txt",
                         "[Sun Nov 29 20:00:00 2026] Welcome to EverQuest Legends!\r\n"
                         "[Sun Nov 29 20:00:05 2026] You have entered The Plane of Hate.\r\n"
                         "[Sun Nov 29 20:10:00 2026] You can use the ability Harm Touch again in 9 seconds.\r\n"
                         "[Mon Nov 30 09:00:00 2026] Welcome to EverQuest Legends!\r\n"
                         "a line the game wrapped, no stamp\r\n"
                         "[Mon Nov 30 09:00:07 2026] You have entered Nektropos Castle.");  // no newline at the end
    const auto out = fs::temp_directory_path() / "eqb_merge_out.txt";
    const auto st = mergeLogs(desk.string(), lap.string(), out.string());
    CHECK(st.error.empty());
    CHECK_EQ(st.fromA, uint64_t(5));
    CHECK_EQ(st.fromB, uint64_t(3));       // the morning: two lines and the wrapped one
    CHECK_EQ(st.duplicates, uint64_t(3));  // the copied evening, once
    CHECK_EQ(slurp(out),
             "[Sun Nov 29 20:00:00 2026] Welcome to EverQuest Legends!\r\n"
             "[Sun Nov 29 20:00:05 2026] You have entered The Plane of Hate.\r\n"
             "[Sun Nov 29 20:10:00 2026] You can use the ability Harm Touch again in 9 seconds.\r\n"
             "[Sun Nov 29 20:10:00 2026] You can use the ability Harm Touch again in 9 seconds.\r\n"  // said twice: twice
             "[Sun Nov 29 21:00:00 2026] You have slain a Knight of Innoruuk!\r\n"
             "[Mon Nov 30 09:00:00 2026] Welcome to EverQuest Legends!\r\n"
             "a line the game wrapped, no stamp\r\n"
             "[Mon Nov 30 09:00:07 2026] You have entered Nektropos Castle.\n");
    // Played the same evening on both (as two sessions): interleaved by time.
    const auto a = put("eqb_merge_a.txt", "[Sun Nov 29 20:00:01 2026] A\n[Sun Nov 29 20:00:03 2026] C\n");
    const auto b = put("eqb_merge_b.txt", "[Sun Nov 29 20:00:02 2026] B\n[Sun Nov 29 20:00:04 2026] D\n");
    CHECK(mergeLogs(a.string(), b.string(), out.string()).error.empty());
    CHECK_EQ(slurp(out), "[Sun Nov 29 20:00:01 2026] A\n[Sun Nov 29 20:00:02 2026] B\n"
                         "[Sun Nov 29 20:00:03 2026] C\n[Sun Nov 29 20:00:04 2026] D\n");
    // Never over either log.
    CHECK(!mergeLogs(a.string(), b.string(), a.string()).error.empty());
    CHECK(!mergeLogs(a.string(), a.string(), out.string()).error.empty());
    for (const auto& p : {desk, lap, a, b, out}) fs::remove(p);
}
