// eqb-merge: two logs of one character (the laptop's and the desktop's) as one, in time order.
//   eqb-merge eqlog_Name_server.txt other/eqlog_Name_server.txt -o merged.txt
// Neither log is changed. The app does the same from File > Merge Logs.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "core/LogMerge.h"

int main(int argc, char** argv) {
    std::string a, b, out;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (a.empty()) a = argv[i];
        else if (b.empty()) b = argv[i];
    }
    if (a.empty() || b.empty() || out.empty()) {
        std::fprintf(stderr, "usage: eqb-merge LOG OTHER_LOG -o MERGED\n"
                             "Two logs of one character as one, in time order; lines both have are kept once.\n");
        return 2;
    }
    const auto st = eqb::mergeLogs(a, b, out);
    if (!st.error.empty()) {
        std::fprintf(stderr, "eqb-merge: %s\n", st.error.c_str());
        return 1;
    }
    char from[32] = "?", to[32] = "?";
    const std::time_t f = st.first, t = st.last;
    if (f) std::strftime(from, sizeof from, "%Y-%m-%d %H:%M", std::localtime(&f));
    if (t) std::strftime(to, sizeof to, "%Y-%m-%d %H:%M", std::localtime(&t));
    std::printf("%s: %llu lines from the first log, %llu from the second, %llu in both (kept once); %s to %s\n",
                out.c_str(), static_cast<unsigned long long>(st.fromA), static_cast<unsigned long long>(st.fromB),
                static_cast<unsigned long long>(st.duplicates), from, to);
    return 0;
}
