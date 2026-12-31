#include "core/Quests.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <deque>
#include <initializer_list>

#include "core/Text.h"

namespace eqb {

QuestHeader parseQuestHeader(std::string_view text) {
    QuestHeader h;
    struct Field {
        sv key;
        std::string QuestHeader::*into;
    };
    static const Field kFields[] = {{"Start Zone:", &QuestHeader::startZone},     {"Quest Giver:", &QuestHeader::giver},
                                    {"Minimum Level:", &QuestHeader::minLevel},   {"Classes:", &QuestHeader::classes},
                                    {"Related Zones:", &QuestHeader::relatedZones}, {"Related NPCs:", &QuestHeader::relatedNpcs}};
    for (size_t a = 0; a < text.size();) {
        size_t e = text.find('\n', a);
        if (e == sv::npos) e = text.size();
        const sv l = trim(text.substr(a, e - a));
        a = e + 1;
        for (const Field& f : kFields)
            if (startsWith(l, f.key) && (h.*(f.into)).empty()) h.*(f.into) = std::string(trim(l.substr(f.key.size())));
    }
    for (size_t i = 0; i < h.minLevel.size(); ++i)
        if (h.minLevel[i] >= '0' && h.minLevel[i] <= '9') {
            h.level = std::atoi(h.minLevel.c_str() + i);
            break;
        }
    return h;
}

bool questForClasses(std::string_view line, const std::vector<std::string>& names) {
    const sv l = trim(line);
    if (l.empty() || names.empty()) return true;
    // "All", "Any", "Various" as words (not inside "Ball" or "Rangers").
    for (size_t a = 0; a < l.size();) {
        while (a < l.size() && !isalpha(static_cast<unsigned char>(l[a]))) ++a;
        size_t e = a;
        while (e < l.size() && isalpha(static_cast<unsigned char>(l[e]))) ++e;
        const sv w = l.substr(a, e - a);
        if (ieq(w, "all") || ieq(w, "any") || ieq(w, "various")) return true;
        a = e;
    }
    for (const std::string& n : names)
        if (icontains(l, n)) return true;
    return false;
}

bool questReward(std::string_view item, std::string_view pageText, const std::vector<std::string>& listedRewards) {
    for (const std::string& r : listedRewards)
        if (ieq(r, item)) return true;
    for (size_t a = 0; a < pageText.size();) {
        size_t e = pageText.find('\n', a);
        if (e == sv::npos) e = pageText.size();
        sv l = trim(pageText.substr(a, e - a));
        a = e + 1;
        if (!l.empty() && l.back() == ':') l.remove_suffix(1);
        if (ieq(trim(l), item)) return true;
    }
    return false;
}

namespace {
// "Capt Linarius says 'Hail" / "Camlend Serbold says, 'I say": the speaker, and what follows the quote.
bool npcSays(sv l, std::string& who, std::string& said) {
    const size_t at = findStr(l, " says");
    if (at == sv::npos || at == 0 || at > 48) return false;
    sv rest = l.substr(at + 5);
    eatPrefix(rest, ",");
    rest = trim(rest);
    if (!eatPrefix(rest, "'") && !eatPrefix(rest, "\"")) return false;
    const sv name = l.substr(0, at);
    if (!(name[0] >= 'A' && name[0] <= 'Z') || contains(name, ". ") || contains(name, ",")) return false;
    eatSuffix(rest, "'");
    who = std::string(name);
    said = std::string(trim(rest));
    return true;
}

// Mostly capitals, as the wiki's warnings are written ("MAKE 100% CERTAIN", "DO NOT HAND IN").
bool shouted(sv l) {
    if (contains(l, "IMPORTANT") || contains(l, "DO NOT") || contains(l, "DONT ") || contains(l, "MAKE SURE") ||
        contains(l, "CERTAIN"))
        return true;
    int upper = 0, letters = 0;
    for (char c : l)
        if (std::isalpha(static_cast<unsigned char>(c))) {
            ++letters;
            if (c >= 'A' && c <= 'Z') ++upper;
        }
    return letters >= 12 && upper * 10 >= letters * 7;
}
// "2. harmony" / "10) Kill": how much of the line is the number, 0 if it isn't numbered.
size_t numbered(sv l) {
    size_t i = 0;
    while (i < l.size() && i < 2 && isDigit(l[i])) ++i;
    if (i == 0 || i + 1 >= l.size() || (l[i] != '.' && l[i] != ')') || l[i + 1] != ' ') return 0;
    return i + 2;
}
}  // namespace

std::vector<QuestLine> questLines(std::string_view text) {
    using K = QuestLine::Kind;
    static const sv kShown[] = {"Start Zone:", "Quest Giver:", "Minimum Level:", "Recommended Level:", "Classes:"};
    std::vector<QuestLine> out;
    bool header = true;  // before the first heading or step: "Key: value" lines are facts
    for (size_t a = 0; a <= text.size();) {
        size_t e = text.find('\n', a);
        if (e == sv::npos) e = text.size();
        sv l = trim(text.substr(a, e - a));
        a = e + 1;
        if (l.empty() || (startsWith(l, "__") && endsWith(l, "__"))) continue;
        if (header && std::any_of(std::begin(kShown), std::end(kShown), [&](sv k) { return startsWith(l, k); })) continue;
        QuestLine q;
        std::string who, said;
        sv body = l;
        if (eatPrefix(body, "- ") || eatPrefix(body, "* ")) {
            q.kind = K::Step;
            body = trim(body);
            if (istartsWith(body, "(optional)")) {
                q.optional = true;
                body = trim(body.substr(10));
            }
            if (icontains(body, "[optional")) q.optional = true;
            q.text = std::string(body);
            header = false;
        } else if (size_t d = numbered(body)) {
            q.kind = K::Numbered;
            q.text = std::string(trim(body.substr(d)));
        } else if (istartsWith(body, "you say, '") || istartsWith(body, "you say '")) {
            q.kind = K::YouSay;
            body = body.substr(body.find('\'') + 1);
            eatSuffix(body, "'");
            q.text = std::string(trim(body));
        } else if (npcSays(body, who, said)) {
            q.kind = K::NpcSays;
            q.who = std::move(who);
            q.text = std::move(said);
        } else if (endsWith(body, ":") && body.size() <= 60 && !contains(body, ". ") && body[0] != '(') {
            q.kind = K::Heading;
            q.text = std::string(trim(body.substr(0, body.size() - 1)));
            header = header && (ieq(q.text, "Rewards") || ieq(q.text, "Reward"));
        } else if (istartsWith(body, "note") || istartsWith(body, "(important") || istartsWith(body, "important") ||
                   istartsWith(body, "warning")) {
            q.kind = K::Note;
            q.important = shouted(body);
            sv b = body;
            // "(IMPORTANT NOTE: With Ornate...)", "IMPORTANT: ...": the box says Important already.
            for (sv p : {sv("(important note"), sv("(important"), sv("important note"), sv("important"), sv("warning")})
                if (istartsWith(b, p)) {
                    const bool paren = b[0] == '(';
                    b = trim(b.substr(p.size()));
                    while (!b.empty() && (b[0] == ':' || b[0] == '-' || b[0] == '!')) b = trim(b.substr(1));
                    if (paren && endsWith(b, ")")) b = trim(b.substr(0, b.size() - 1));
                    if (paren && endsWith(b, ").")) b = b.substr(0, b.size() - 2);  // "...lest your turn ins be eaten)."

                    q.important = true;
                    break;
                }
            if (istartsWith(b, "note")) {
                b = b.substr(4);
                const sv rest = trim(b);
                if (!rest.empty() && (rest[0] == ':' || rest[0] == '-' || std::isupper(static_cast<unsigned char>(rest[0])))) {
                    b = rest;
                    while (!b.empty() && (b[0] == ':' || b[0] == '-')) b = trim(b.substr(1));
                } else {
                    b = body;  // "Notes on faction: ..." and the like read as they are
                }
            }
            q.text = std::string(b);
        } else if (sv k, v; header && splitFirst(body, ": ", k, v) && k.size() <= 24 && !trim(v).empty() &&
                                     std::isupper(static_cast<unsigned char>(k[0]))) {
            q.kind = K::Fact;
            q.who = std::string(trim(k));
            q.text = std::string(trim(v));
        } else if (!out.empty() && out.back().kind == K::Note && out.back().important && shouted(body)) {
            out.back().text += ' ';  // "IF YOU ARE NOT WARMLY FACTION YOU WILL LOSE YOUR ITEMS": the warning goes on
            out.back().text += body;
            continue;
        } else {
            q.kind = K::Text;
            q.text = std::string(body);
        }
        if (q.kind == K::Note && !q.text.empty() && q.text[0] >= 'a' && q.text[0] <= 'z') q.text[0] = char(q.text[0] - 'a' + 'A');
        out.push_back(std::move(q));
    }
    return out;
}

namespace {
bool wordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '\'' || c == '`'; }

// The same words, whatever the case, and with either apostrophe ("Alexa's", as the game has it "Alexa`s").
bool sameText(sv a, sv b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               const auto plain = [](char c) { return c == '`' ? '\'' : static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
               return plain(x) == plain(y);
           });
}

// `w` in `t` as whole words (npos: it isn't there).
size_t findWords(sv t, sv w, size_t from = 0) {
    if (w.empty() || t.size() < w.size()) return sv::npos;
    for (size_t i = from; i + w.size() <= t.size(); ++i) {
        if (i && wordChar(t[i - 1])) continue;
        if (i + w.size() < t.size() && wordChar(t[i + w.size()])) continue;
        if (sameText(t.substr(i, w.size()), w)) return i;
    }
    return sv::npos;
}

sv nextWord(sv& t) {
    while (!t.empty() && !wordChar(t[0])) t.remove_prefix(1);
    size_t n = 0;
    while (n < t.size() && wordChar(t[n])) ++n;
    const sv w = t.substr(0, n);
    t.remove_prefix(n);
    return w;
}

bool oneOf(sv w, std::initializer_list<sv> of) {
    return std::any_of(of.begin(), of.end(), [&](sv o) { return ieq(w, o); });
}

// "Medallion of the Nathsar +2" is a Medallion of the Nathsar.
sv untiered(sv item) {
    const size_t p = item.rfind(" +");
    if (p != sv::npos && p + 2 < item.size() && std::all_of(item.begin() + static_cast<long>(p) + 2, item.end(), isDigit)) return item.substr(0, p);
    return item;
}

// The line past "(Optional)", "Step - ", "Text - ", "Then".
sv stepBody(sv t) {
    t = trim(t);
    for (bool more = true; more;) {
        more = false;
        for (sv p : {sv("(optional)"), sv("step - "), sv("text - "), sv("then "), sv("next, "), sv("now "), sv("you must "), sv("you need to ")})
            if (istartsWith(t, p)) t = trim(t.substr(p.size())), more = true;
    }
    return t;
}

enum class Verb { None, Hail, Speak, Give, Get, Kill, Make, Other };
Verb verbOf(sv body) {
    sv rest = body;
    const sv w = nextWord(rest);
    if (ieq(w, "hail")) return Verb::Hail;
    if (oneOf(w, {"ask", "say", "tell", "speak", "talk"})) return Verb::Speak;
    if (oneOf(w, {"give", "hand", "turn", "return", "bring", "deliver", "present", "trade"})) return Verb::Give;
    if (oneOf(w, {"kill", "slay", "defeat"})) return Verb::Kill;
    if (oneOf(w, {"loot", "get", "obtain", "acquire", "collect", "find", "claim", "gather", "farm", "retrieve", "buy", "purchase", "pick"}))
        return Verb::Get;
    if (oneOf(w, {"combine", "make", "craft"})) return Verb::Make;
    if (oneOf(w, {"go", "travel", "head", "open", "use", "wait", "enter", "equip", "take", "read", "summon", "spawn", "cast", "run", "swim",
                  "clear", "con", "zone"}))
        return Verb::Other;
    return Verb::None;
}

// The quest's items the text names, the longest first ("Head of the Valiant" over a shorter one in it).
std::vector<sv> itemsIn(sv t, const std::vector<std::string>& items) {
    std::vector<sv> by(items.begin(), items.end());
    std::stable_sort(by.begin(), by.end(), [](sv a, sv b) { return a.size() > b.size(); });
    std::string left(t);
    std::vector<sv> out;
    for (sv i : by) {
        bool any = false;
        for (size_t p; (p = findWords(left, i)) != sv::npos; any = true) left.replace(p, i.size(), std::string(i.size(), '\n'));
        if (any && std::none_of(out.begin(), out.end(), [&](sv o) { return ieq(o, i); })) out.push_back(i);
    }
    return out;
}

// Is this NPC the one the text means? By its whole name, or by one name of a two-word one ("Duriek" for
// Duriek Bloodpool, "Ozval" for Retainer Ozval), but not by its title alone.
bool names(sv t, sv npc) {
    npc = trim(npc);
    if (npc.size() >= 3 && findWords(t, npc) != sv::npos) return true;
    const size_t sp = npc.find(' ');
    if (sp == sv::npos || npc.find(' ', sp + 1) != sv::npos) return false;
    for (sv w : {npc.substr(0, sp), npc.substr(sp + 1)}) {
        if (w.size() < 4 || !std::isupper(static_cast<unsigned char>(w[0]))) continue;
        if (oneOf(w, {"guard", "captain", "lord", "lady", "merchant", "emperor", "king", "queen", "priest", "priestess", "master", "high",
                      "knight", "warrior", "retainer", "packleader", "brother", "sister", "historian", "sergeant", "commander", "lieutenant",
                      "trooper", "innkeep", "banker", "elder", "young", "grand", "arch", "duke", "prince", "princess", "baron"}))
            continue;
        // On its own: "Punox" in "Seloxia Punox" is someone else of that name.
        const size_t p = findWords(t, w);
        if (p == sv::npos || !std::isupper(static_cast<unsigned char>(t[p]))) continue;
        sv after = t.substr(p + w.size());
        if (after.size() > 1 && after[0] == ' ' && std::isupper(static_cast<unsigned char>(after[1]))) continue;
        size_t b = p;
        while (b && t[b - 1] == ' ') --b;
        const size_t e = b;
        while (b && wordChar(t[b - 1])) --b;
        if (b && b < e && std::isupper(static_cast<unsigned char>(t[b]))) continue;  // (the line's first word is its verb)
        return true;
    }
    return false;
}

// The same, for one named right where `t` starts ("Hail Lord Ollix Everling and ask about his sisters").
bool startsWithName(sv t, sv npc) {
    for (sv peek = t; oneOf(nextWord(peek), {"to", "with", "the"});) t = peek;
    t = trim(t);
    npc = trim(npc);
    if (istartsWith(npc, "the ")) npc = trim(npc.substr(4));
    if (npc.size() >= 3 && sameText(t.substr(0, npc.size()), npc) && (t.size() == npc.size() || !wordChar(t[npc.size()]))) return true;
    size_t n = 0;
    while (n < t.size() && wordChar(t[n])) ++n;
    if (n + 1 < t.size() && t[n] == ' ' && std::isupper(static_cast<unsigned char>(t[n + 1]))) return false;  // a longer name
    return n >= 4 && names(t.substr(0, n), npc);
}
}  // namespace

bool questAction(std::string_view line) { return verbOf(stepBody(line)) != Verb::None; }

std::vector<Deed> questStepDone(std::string_view step, const std::vector<std::string>& items, const std::vector<Deed>& deeds) {
    using K = Deed::Kind;
    const sv body = stepBody(step);
    const Verb verb = verbOf(body);
    if (verb == Verb::None || verb == Verb::Other) return {};

    // You have this item, or did: looted, or in your inventory.
    auto got = [&](sv item) -> const Deed* {
        const Deed* have = nullptr;
        for (const Deed& d : deeds) {
            if ((d.kind != K::Loot && d.kind != K::Have) || !ieq(untiered(d.what), item)) continue;
            if (d.kind == K::Loot && (!have || have->kind != K::Loot || d.first < have->first)) have = &d;
            else if (!have) have = &d;
        }
        return have;
    };
    auto all = [&](const std::vector<sv>& want, auto&& find) {
        std::vector<Deed> out;
        for (sv i : want) {
            const Deed* d = find(i);
            if (!d) return std::vector<Deed>{};
            out.push_back(*d);
        }
        return out;
    };

    if (verb == Verb::Hail) {
        for (const Deed& d : deeds)
            if (d.kind == K::Hail && startsWithName(body.substr(4), d.npc)) return {d};
        return {};
    }
    if (verb == Verb::Speak) {
        // The words themselves, said to that NPC; "Talk to Solomen" is a hail.
        const Deed *said = nullptr, *hail = nullptr;
        for (const Deed& d : deeds) {
            if (d.kind != K::Say && d.kind != K::Hail) continue;
            if (d.kind == K::Hail) {
                sv to = body;
                nextWord(to);
                if (!hail && startsWithName(to, d.npc)) hail = &d;
            } else if (names(body, d.npc)) {
                sv w = trim(d.what);
                while (!w.empty() && !wordChar(w.back())) w.remove_suffix(1);
                if (w.size() >= 3 && findWords(body, w) != sv::npos) said = said ? said : &d;
            }
        }
        sv rest = body;
        const sv first = nextWord(rest);
        if (said) return {*said};
        if (hail && oneOf(first, {"speak", "talk"})) return {*hail};
        return {};
    }
    // "Kill a ghost gill for Defiled Fish Scales and give them to Nikko": done when they're handed in.
    const bool alsoGive = (verb == Verb::Get || verb == Verb::Kill) &&
                          [&] {
                              for (sv w : {sv("give"), sv("hand"), sv("turn in"), sv("turn them in"), sv("turn it in"), sv("deliver"), sv("return the"),
                                           sv("return it"), sv("return them"), sv("return to"), sv("bring")})
                                  if (findWords(body, w) != sv::npos) return true;
                              return false;
                          }();
    if (verb == Verb::Give || alsoGive) {
        // What you get for it isn't what you give: "... to Teydar for a Decrepit Sheath".
        size_t end = body.size();
        if (!alsoGive) for (sv cut : {sv("and receive"), sv("to receive"), sv("you receive"), sv("you will receive"), sv("to get"), sv("in return"), sv("in exchange"),
                       sv("for a"), sv("for an"), sv("for the"), sv("for your"), sv("who gives"), sv("he gives"), sv("she gives"), sv("he will"), sv("she will")})
            if (const size_t p = findWords(body, cut); p != sv::npos) end = std::min(end, p);
        const sv given = body.substr(0, end);
        const auto want = itemsIn(given, items);
        if (want.empty()) return {};
        return all(want, [&](sv item) -> const Deed* {
            for (const Deed& d : deeds)
                if (d.kind == K::Give && ieq(untiered(d.what), item) && names(given, d.npc)) return &d;
            return nullptr;
        });
    }
    if (verb == Verb::Make) {
        // The thing made, after "to make" or "into"; what goes in it proves nothing.
        for (sv cut : {sv("to make"), sv("to create"), sv("to form"), sv("into")})
            if (const size_t p = findWords(body, cut); p != sv::npos) return all(itemsIn(body.substr(p), items), got);
        return {};
    }
    // Kill or get. With items: them, all of them (that the mob died doesn't mean it dropped any).
    if (const auto want = itemsIn(body, items); !want.empty()) return all(want, got);
    if (verb != Verb::Kill) return {};
    // It wants something off the mob that isn't among the quest's items: the kill doesn't say you got it.
    const sv first = body.substr(0, std::min(body.size(), body.find(". ")));
    for (sv w : {sv("loot"), sv("get"), sv("obtain"), sv("acquire"), sv("collect"), sv("retrieve"), sv("take"), sv("for"), sv("until")})
        if (findWords(first, w) != sv::npos) return {};
    sv rest = body;
    nextWord(rest);
    for (sv peek = rest; oneOf(nextWord(peek), {"the", "a", "an"});) rest = peek;
    rest = trim(rest);
    const Deed* best = nullptr;
    size_t len = 0;
    for (const Deed& d : deeds) {
        if (d.kind != K::Kill) continue;
        sv mob = trim(d.npc);
        for (sv art : {sv("a "), sv("an "), sv("the ")})
            if (istartsWith(mob, art)) {
                mob = trim(mob.substr(art.size()));
                break;
            }
        if (mob.size() < 3 || mob.size() <= len || !istartsWith(rest, mob)) continue;
        sv after = rest.substr(mob.size());
        if (!after.empty() && (after[0] == 's' || after[0] == 'S')) after.remove_prefix(1);  // "ashenbone drakes"
        if (!after.empty() && wordChar(after[0])) continue;
        // Its whole name: not "goblin" in "goblin penkeeper". And "Kill X and Y": X alone isn't all of it.
        if (!after.empty() && after[0] == ',') continue;
        if (!after.empty() && after[0] == ' ' && after.size() > 1 && wordChar(after[1]) &&
            !oneOf(nextWord(after), {"in", "at", "near", "by", "from", "on", "inside", "outside", "around", "who", "which", "that", "to", "when",
                                     "while", "with", "as", "again", "then", "if", "once", "he", "she", "it", "after", "before", "just"}))
            continue;
        best = &d;
        len = mob.size();
    }
    return best ? std::vector<Deed>{*best} : std::vector<Deed>{};
}

void ZoneGraph::add(int64_t from, int64_t to, const std::string& kind, const std::string& note) {
    if (from == to) return;
    auto put = [&](int64_t a, int64_t b) {
        auto& v = out_[a];
        if (std::none_of(v.begin(), v.end(), [&](const Hop& h) { return h.to == b && h.kind == kind; }))
            v.push_back({a, b, kind, note});
    };
    put(from, to);
    if (kind == "walk") put(to, from);
}

std::map<int64_t, int> ZoneGraph::hops(int64_t from) const {
    std::map<int64_t, int> dist{{from, 0}};
    std::deque<int64_t> q{from};
    while (!q.empty()) {
        const int64_t z = q.front();
        q.pop_front();
        auto it = out_.find(z);
        if (it == out_.end()) continue;
        for (const Hop& h : it->second)
            if (dist.emplace(h.to, dist[z] + 1).second) q.push_back(h.to);
    }
    return dist;
}

std::vector<ZoneGraph::Hop> ZoneGraph::route(int64_t from, int64_t to) const {
    if (from == to) return {};
    std::map<int64_t, Hop> via;  // zone -> the hop that reached it first
    std::deque<int64_t> q{from};
    via[from] = {};
    while (!q.empty() && !via.count(to)) {
        const int64_t z = q.front();
        q.pop_front();
        auto it = out_.find(z);
        if (it == out_.end()) continue;
        // Walking first, at equal hops: a translocator is a detour to a particular NPC.
        std::vector<Hop> next = it->second;
        std::stable_sort(next.begin(), next.end(), [](const Hop& a, const Hop& b) { return a.kind == "walk" && b.kind != "walk"; });
        for (const Hop& h : next)
            if (via.emplace(h.to, h).second) q.push_back(h.to);
    }
    if (!via.count(to)) return {};
    std::vector<Hop> path;
    for (int64_t z = to; z != from; z = via[z].from) path.push_back(via[z]);
    std::reverse(path.begin(), path.end());
    return path;
}

}  // namespace eqb
