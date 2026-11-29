// eqb-rag: build the assistant's retrieval database from knowledge.sqlite, and try questions
// against it.
//
//   eqb-rag build <knowledge.sqlite> <rag.sqlite>
//   eqb-rag query <rag.sqlite> "where does the evil eye spawn" [limit]
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/Rag.h"

int main(int argc, char** argv) {
    const std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "build" && argc == 4) {
        eqb::rag::BuildStats st;
        std::string err;
        if (!eqb::rag::build(argv[2], argv[3], &err, &st)) {
            std::fprintf(stderr, "build failed: %s\n", err.c_str());
            return 1;
        }
        std::printf("%d documents (%d items, %d spells, %d AAs, %d zones, %d named mobs, %d quests, %d rules, %d trio kits) in %.2f s\n",
                    st.docs, st.items, st.spells, st.aas, st.zones, st.named, st.quests, st.rules, st.trios, st.seconds);
        return 0;
    }
    if (cmd == "query" && argc >= 4) {
        eqb::rag::Index idx;
        std::string err;
        if (!idx.open(argv[2], &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        const int limit = argc > 4 ? std::atoi(argv[4]) : 6;
        std::printf("fts: %s\n\n", eqb::rag::ftsQuery(argv[3]).c_str());
        for (const auto& h : idx.search(argv[3], limit)) {
            std::printf("[%s%s] %s  (%.2f)\n", h.kind.c_str(), h.exact ? ", by name" : "", h.title.c_str(), h.score);
            std::string body = h.body.substr(0, 260);
            for (char& c : body)
                if (c == '\n') c = ' ';
            std::printf("    %s\n", body.c_str());
        }
        return 0;
    }
    std::fprintf(stderr, "usage:\n  eqb-rag build <knowledge.sqlite> <rag.sqlite>\n  eqb-rag query <rag.sqlite> \"question\" [limit]\n");
    return 2;
}
