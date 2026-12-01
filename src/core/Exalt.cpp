#include "core/Exalt.h"

#include <algorithm>
#include <cctype>

namespace eqb::exalt {

int slotLevel(std::string_view kind) {
    if (kind == "focus") return 1;
    if (kind == "click") return 2;
    if (kind == "worn") return 3;
    if (kind == "proc") return 4;
    return 0;
}

const char* kindName(std::string_view kind) {
    if (kind == "focus") return "Focus";
    if (kind == "click") return "Click";
    if (kind == "worn") return "Worn";
    if (kind == "proc") return "Proc";
    return "";
}

namespace {
int romanValue(std::string_view s) {
    int total = 0, prev = 0;
    for (auto it = s.rbegin(); it != s.rend(); ++it) {
        int v = 0;
        switch (*it) {
            case 'I': v = 1; break;
            case 'V': v = 5; break;
            case 'X': v = 10; break;
            case 'L': v = 50; break;
            default: return 0;
        }
        total += v < prev ? -v : v;
        prev = std::max(prev, v);
    }
    return total;
}
}  // namespace

Family family(std::string_view effect) {
    while (!effect.empty() && effect.back() == ' ') effect.remove_suffix(1);
    Family f;
    const size_t sp = effect.rfind(' ');
    if (sp != std::string_view::npos)
        if (const int r = romanValue(effect.substr(sp + 1)); r > 0) {
            f.rank = r;
            effect = effect.substr(0, sp);
        }
    f.base.reserve(effect.size());
    for (char c : effect) f.base.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return f;
}

}  // namespace eqb::exalt
