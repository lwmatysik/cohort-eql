#include "core/Parser.h"

#include <cstdlib>
#include <cstring>

#include <array>
#include <bit>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define EQB_SSE2 1
#endif

#include "core/Text.h"

namespace eqb {

const char* kindName(Kind k) {
    switch (k) {
        case Kind::Unknown: return "unknown";
        case Kind::Damage: return "damage";
        case Kind::Miss: return "miss";
        case Kind::Heal: return "heal";
        case Kind::CastBegin: return "cast";
        case Kind::CastFizzle: return "fizzle";
        case Kind::CastInterrupt: return "interrupt";
        case Kind::BuffFade: return "fade";
        case Kind::Resist: return "resist";
        case Kind::Kill: return "kill";
        case Kind::Death: return "death";
        case Kind::Zone: return "zone";
        case Kind::Exp: return "exp";
        case Kind::Level: return "level";
        case Kind::AAGain: return "aa";
        case Kind::AASpend: return "aa-spend";
        case Kind::Loot: return "loot";
        case Kind::Coin: return "coin";
        case Kind::PetOwner: return "pet";
        case Kind::GroupJoin: return "group-join";
        case Kind::GroupLeave: return "group-leave";
        case Kind::Chat: return "chat";
        case Kind::Login: return "login";
        case Kind::LogOn: return "log-on";
        case Kind::Consider: return "consider";
        case Kind::SkillUp: return "skill-up";
        case Kind::ItemProc: return "item-proc";
        case Kind::Faction: return "faction";
        case Kind::Location: return "location";
        case Kind::CrawlDone: return "crawl-done";
        case Kind::InstanceMade: return "instance";
        case Kind::Stance: return "stance";
        case Kind::Invocation: return "invocation";
        case Kind::System: return "system";
        case Kind::Status: return "status";
        case Kind::SpellEmote: return "spell-lands";
        case Kind::Task: return "task";
        case Kind::Sale: return "sale";
        case Kind::Target: return "target";
        case Kind::Offer: return "offer";
        case Kind::Trade: return "trade";
        case Kind::Count_: break;
    }
    return "?";
}

const char* dmgTypeName(DmgType t) {
    switch (t) {
        case DmgType::Melee: return "melee";
        case DmgType::Spell: return "spell";
        case DmgType::DoT: return "dot";
        case DmgType::DS: return "ds";
        case DmgType::None: break;
    }
    return "";
}

namespace {

constexpr sv kYou = "You";

struct Verb {
    sv word;   // as printed
    sv skill;  // meter lane
};

// Both conjugations of every melee verb. "frenzy on"/"frenzies on" and "flurry" are handled here
// as single tokens; the trailing "on" is consumed by the caller.
constexpr std::array<Verb, 52> kVerbs{{
    {"hit", "Melee"},       {"hits", "Melee"},       {"slash", "Melee"},     {"slashes", "Melee"},
    {"pierce", "Melee"},    {"pierces", "Melee"},    {"crush", "Melee"},     {"crushes", "Melee"},
    {"bash", "Bash"},       {"bashes", "Bash"},      {"kick", "Kick"},       {"kicks", "Kick"},
    {"bite", "Melee"},      {"bites", "Melee"},      {"claw", "Melee"},      {"claws", "Melee"},
    {"gore", "Melee"},      {"gores", "Melee"},      {"maul", "Melee"},      {"mauls", "Melee"},
    {"punch", "Melee"},     {"punches", "Melee"},    {"strike", "Strike"},   {"strikes", "Strike"},
    {"slice", "Melee"},     {"slices", "Melee"},     {"backstab", "Backstab"}, {"backstabs", "Backstab"},
    {"slam", "Melee"},      {"slams", "Melee"},      {"sting", "Melee"},     {"stings", "Melee"},
    {"rend", "Melee"},      {"rends", "Melee"},      {"smash", "Melee"},     {"smashes", "Melee"},
    {"gnaw", "Melee"},      {"gnaws", "Melee"},      {"lash", "Melee"},      {"lashes", "Melee"},
    {"smite", "Smite"},     {"smites", "Smite"},     {"cleave", "Cleave"},   {"cleaves", "Cleave"},
    {"reave", "Melee"},     {"reaves", "Melee"},     {"shoot", "Ranged"},    {"shoots", "Ranged"},
    {"frenzy", "Frenzy"},   {"frenzies", "Frenzy"},  {"flurry", "Flurry"},   {"flurries", "Flurry"},
}};

const Verb* findVerb(sv word) {
    for (const auto& v : kVerbs)
        if (v.word == word) return &v;
    return nullptr;
}

// Peels a trailing " (Critical Riposte)" style modifier off `s`.
void splitMods(sv& s, sv& mods) {
    if (s.empty() || s.back() != ')') return;
    size_t open = s.rfind(" (");
    if (open == sv::npos) return;
    sv inner = s.substr(open + 2, s.size() - open - 3);
    for (char c : inner)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == ' ')) return;
    mods = inner;
    s = s.substr(0, open);
}

bool hasCrit(sv mods) {
    for (size_t i = 0; i + 8 <= mods.size(); ++i)
        if (ieq(mods.substr(i, 8), "critical")) return true;
    return false;
}

bool isReflexive(sv s) { return s == "himself" || s == "herself" || s == "itself" || s == "themselves"; }

}  // namespace

bool parseCoin(sv s, int64_t& copper) {
    // Tokens look like "<n> <denomination>", separated by ", " and " and ".
    copper = 0;
    bool any = false;
    size_t i = 0;
    while (i < s.size()) {
        if (!isDigit(s[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < s.size() && (isDigit(s[j]) || s[j] == ',')) ++j;
        int64_t n = 0;
        if (!toInt(s.substr(i, j - i), n) || j >= s.size() || s[j] != ' ') {
            i = j;
            continue;
        }
        sv rest = s.substr(j + 1);
        int64_t mult = 0;
        if (startsWith(rest, "platinum")) mult = 1000;
        else if (startsWith(rest, "gold")) mult = 100;
        else if (startsWith(rest, "silver")) mult = 10;
        else if (startsWith(rest, "copper")) mult = 1;
        if (mult) {
            copper += n * mult;
            any = true;
        }
        i = j + 1;
    }
    return any;
}

Parser::Parser(std::string character) : character_(std::move(character)) {}

sv Parser::norm(sv name) const {
    name = trim(name);
    if (ieq(name, "you") || ieq(name, "yourself") || ieq(name, "your")) return kYou;
    if (!character_.empty() && ieq(name, character_)) return kYou;
    return name;
}

bool Parser::parse(sv line, Event& ev) {
    ev.clear();
    // "[Sun Jul 12 14:33:09 2026] message"
    if (line.size() < 27 || line[0] != '[') return false;
    size_t close = (line[25] == ']') ? 25 : line.find(']');
    if (close == sv::npos) return false;
    ev.ts = stamps_.parse(line.substr(1, close - 1));
    sv text = line.substr(close + 1);
    if (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    classify(text, ev);
    return true;
}

namespace {

// The line-shape anchors classify() routes on, found in one pass over the line.
constexpr unsigned kPoint = 1, kBut = 2, kTaken = 4, kHealed = 8;

// `p` is at a ' ' or ',' in [p, end): which anchor (if any) starts here.
inline unsigned anchorAt(const char* p, const char* end) {
    const auto left = static_cast<size_t>(end - p);
    if (*p == ',') return left >= 6 && std::memcmp(p, ", but ", 6) == 0 ? kBut : 0;
    if (left < 6) return 0;
    switch (p[1]) {
        case 'p': return std::memcmp(p, " point", 6) == 0 ? kPoint : 0;
        case 't': return left >= 7 && std::memcmp(p, " taken ", 7) == 0 ? kTaken : 0;
        case 'h': return left >= 8 && std::memcmp(p, " healed ", 8) == 0 ? kHealed : 0;
        default: return 0;
    }
}

// Every anchor in `t`. Searching for each one separately scanned the whole line up to four
// times; this is one pass, 16 bytes at a time, stopping only at a space followed by p/t/h or a
// comma followed by a space (one or two spots a line, where testing every space was ~10).
unsigned anchorsOf(sv t) {
    unsigned found = 0;
    const char* s = t.data();
    const char* end = s + t.size();
    size_t i = 0;
#ifdef EQB_SSE2
    const __m128i space = _mm_set1_epi8(' '), comma = _mm_set1_epi8(','), p = _mm_set1_epi8('p'), tt = _mm_set1_epi8('t'),
                  h = _mm_set1_epi8('h');
    for (; i + 17 <= t.size(); i += 16) {
        const __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + i));
        const __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + i + 1));  // the byte after each
        const __m128i next = _mm_or_si128(_mm_or_si128(_mm_cmpeq_epi8(b, p), _mm_cmpeq_epi8(b, tt)), _mm_cmpeq_epi8(b, h));
        const __m128i hit = _mm_or_si128(_mm_and_si128(_mm_cmpeq_epi8(a, space), next),
                                         _mm_and_si128(_mm_cmpeq_epi8(a, comma), _mm_cmpeq_epi8(b, space)));
        auto bits = static_cast<unsigned>(_mm_movemask_epi8(hit));
        while (bits) {
            found |= anchorAt(s + i + static_cast<unsigned>(std::countr_zero(bits)), end);
            bits &= bits - 1;
        }
    }
#endif
    for (; i < t.size(); ++i)
        if (s[i] == ' ' || s[i] == ',') found |= anchorAt(s + i, end);
    return found;
}

}  // namespace

void Parser::classify(sv t, Event& ev) const {
    int64_t ts = ev.ts;
    ev.clear();
    ev.ts = ts;
    ev.text = t;
    if (t.empty()) return;

    // Ordered by frequency in real logs: damage ~37%, misses ~21%, casts, DoTs, heals.
    const unsigned a = anchorsOf(t);
    if ((a & kPoint) && damage(t, ev)) return;
    if ((a & kBut) && miss(t, ev)) return;
    if ((a & kTaken) && dot(t, ev)) return;
    if ((a & kHealed) && heal(t, ev)) return;
    if (casts(t, ev)) return;
    if (startsWith(t, "You ") && youLines(t, ev)) return;
    if (resist(t, ev)) return;
    if (other(t, ev)) return;
    if (chat(t, ev)) return;
    // The rarer families last: the game's own chatter, things done to you, spell landings.
    if (system(t, ev)) return;
    if (status(t, ev)) return;
    if (emote(t, ev)) return;
    ev.kind = Kind::Unknown;
}

// --- system messages, status, spell landings ------------------------------------------------------

bool Parser::system(sv t, Event& ev) const {
    // /who: "[33 SHD/SHM/NEC] Soandso (Dark Elf)  ZONE: The Lair of the Splitpaw 994 (paw)".
    // Yours is how the log says what you are: level, classes, race (System "who"; the zone is
    // in `target`; anyone else's is a System "who" with the name as `actor`).
    if (!t.empty() && t[0] == '[' && isDigit(t.size() > 1 ? t[1] : ' ')) {
        sv body = t.substr(1);
        sv levelClasses, rest, name, afterName;
        if (splitFirst(body, "] ", levelClasses, rest) && splitFirst(rest, " (", name, afterName)) {
            sv lvl, classes, race, zone;
            const size_t close = afterName.find(')');
            if (splitFirst(levelClasses, " ", lvl, classes) && close != sv::npos && toInt(lvl, ev.amount) && !name.empty() &&
                name.find(' ') == sv::npos) {
                race = afterName.substr(0, close);
                sv tail = afterName.substr(close + 1);
                if (sv z, ignored; splitFirst(tail, "ZONE: ", ignored, z)) zone = trim(z);
                ev.kind = Kind::System;
                ev.extra = "who";
                ev.actor = norm(name);
                ev.skill = trim(classes);
                ev.mods = race;
                ev.target = zone;
                return true;
            }
        }
    }
    // Tasks and achievements. Task names can have apostrophes in them ("Dungeon Crawler's
    // Reincarnation Token"), so these anchor on the whole phrase around the name.
    {
        sv body = t;
        sv event;
        if (eatPrefix(body, "You have been assigned the task '") && eatSuffix(body, "'.")) event = "assigned";
        else if ((body = t, eatPrefix(body, "Your task '")) && eatSuffix(body, "' has been updated.")) event = "updated";
        else if ((body = t, eatPrefix(body, "You have completed achievement: "))) event = "achievement";
        // Collections (Rulers of Kunark): "You have completed the collection page Shards of Kunark."
        else if ((body = t, eatPrefix(body, "You have completed the collection page ")) && eatSuffix(body, ".")) event = "collection-page";
        else if ((body = t, eatPrefix(body, "You have completed the collection chapter ")) && eatSuffix(body, ".")) event = "collection-chapter";
        else if ((body = t, eatPrefix(body, "You have completed the collection book ")) && eatSuffix(body, ".")) event = "collection-book";
        if (!event.empty() && !body.empty()) {
            ev.kind = Kind::Task;
            ev.skill = body;
            ev.extra = event;
            return true;
        }
    }
    struct Msg { sv text, code; };
    static constexpr Msg kExact[] = {
        {"You can't use that command right now...", "busy"},
        {"Insufficient Mana to cast this spell!", "oom"},
        {"You cannot see your target.", "no-sight"},
        {"Your target is too far away, get closer!", "too-far"},
        {"You can't hit them from here.", "too-far"},
        {"Auto attack is on.", "autoattack-on"},
        {"Auto attack is off.", "autoattack-off"},
        {"You must first click on the being you wish to attack!", "no-target"},
        {"You must first select a target for this spell!", "no-target"},
        {"Stand close to and right click on the NPC to attack it.", "no-target"},
        {"You have run out of ammo!", "no-ammo"},
        {"Your will is not sufficient to command this weapon.", "weapon-will"},
        {"You regain your concentration and continue your casting.", "concentration"},
        {"You begin to change your invocation.", "invocation"},
        {"You can't cast spells while stunned!", "stunned"},
        {"LOADING, PLEASE WAIT...", "loading"},
        {"You begin to change your stance.", "stance"},
        {"Your attempt to disarm failed.", "disarm-failed"},
        {"You already have your target's attention.", "has-attention"},
    };
    for (const Msg& m : kExact)
        if (t == m.text) {
            ev.kind = Kind::System;
            ev.extra = m.code;
            return true;
        }
    // "You can use the ability Harm Touch again in 19 minute(s) 59 seconds." - its exact cooldown.
    {
        sv body = t, name, when;
        if (eatPrefix(body, "You can use the ability ") && eatSuffix(body, " seconds.") && splitLast(body, " again in ", name, when)) {
            sv mins, secs;
            int64_t m = 0, s = 0;
            if (splitFirst(when, " minute(s) ", mins, secs) && toInt(mins, m) && toInt(secs, s)) {
                ev.kind = Kind::System;
                ev.extra = "cooldown";
                ev.skill = name;
                ev.amount = m * 60 + s;
                return true;
            }
        }
    }
    // With a name in them: spell memorising, abilities, "...to attack him/her/it".
    struct Pre { sv prefix, suffix, code; };
    static constexpr Pre kShaped[] = {
        {"Beginning to memorize ", "...", "memorize"},
        {"You have finished memorizing ", ".", "memorized"},
        {"You have finished scribing ", ".", "scribed"},
        {"Outputfile Complete: ", ".txt", "outputfile"},  // an /outputfile written: its name, less ".txt"
        {"You forget ", ".", "forget"},
        {"You activate ", ".", "activate"},
        {"Stand close to and right click on the NPC to attack ", ".", "no-target"},
        {"You were hit by non-melee for ", " damage.", "hit-nonmelee"},
    };
    for (const Pre& p : kShaped) {
        sv body = t;
        if (eatPrefix(body, p.prefix) && eatSuffix(body, p.suffix)) {
            ev.kind = Kind::System;
            ev.extra = p.code;
            ev.skill = body;
            return true;
        }
    }
    return false;
}

bool Parser::status(sv t, Event& ev) const {
    // A mez broken: "a gnoll has been awakened by Soandso." (target: the mob; actor: who woke it)
    {
        sv mob, by;
        if (endsWith(t, ".") && splitFirst(t.substr(0, t.size() - 1), " has been awakened by ", mob, by) && !mob.empty() &&
            !by.empty()) {
            ev.kind = Kind::Status;
            ev.actor = norm(by);
            ev.target = norm(mob);
            ev.extra = "awakened";
            ev.flag = false;
            return true;
        }
    }
    struct Msg { sv text, what; bool start; };
    static constexpr Msg kExact[] = {
        {"You are stunned!", "stunned", true},
        {"You are no longer stunned.", "stunned", false},
        {"You avoid the stunning blow.", "stun-avoided", true},
        {"You overcome the stun!", "stun-avoided", true},
        {"For a few heartbeats, further stuns will not take hold.", "stun-immune", true},
        {"You are no longer diseased.", "diseased", false},
        {"You are no longer poisoned.", "poisoned", false},
        {"Your feet adhere to the ground.", "rooted", true},
        {"Your feet come free.", "rooted", false},
        {"You are no longer ensnared.", "snared", false},
        {"You are hungry.", "hungry", true},
        {"You are thirsty.", "thirsty", true},
        {"You are out of food.", "out-of-food", true},
        {"You are out of drink.", "out-of-drink", true},
        {"You are out of food and drink.", "out-of-food-and-drink", true},
    };
    for (const Msg& m : kExact)
        if (t == m.text) {
            ev.kind = Kind::Status;
            ev.actor = kYou;
            ev.extra = m.what;
            ev.flag = m.start;
            return true;
        }
    // "You have been diseased." "You have been summoned!" "You have been knocked unconscious!"
    sv body = t;
    if (eatPrefix(body, "You have been ") && (eatSuffix(body, ".") || eatSuffix(body, "!")) && !body.empty() &&
        (body.find(' ') == sv::npos || body == "knocked unconscious" || startsWith(body, "struck "))) {
        ev.kind = Kind::Status;
        ev.actor = kYou;
        ev.extra = body;
        ev.flag = true;
        return true;
    }
    // "Champion tries to cast a spell on you, but you are protected."
    sv who;
    if (endsWith(t, " tries to cast a spell on you, but you are protected.")) {
        who = t.substr(0, t.size() - sv(" tries to cast a spell on you, but you are protected.").size());
        ev.kind = Kind::Status;
        ev.actor = norm(who);
        ev.target = kYou;
        ev.extra = "protected";
        ev.flag = true;
        return true;
    }
    return false;
}

bool Parser::emote(sv t, Event& ev) const {
    if (!spellMsgs_) return false;
    const auto& m = *spellMsgs_;
    // A spell wearing off you: a fade, of that spell (or of one of several, if they share it).
    if (auto it = m.fades.find(t); it != m.fades.end()) {
        ev.kind = Kind::BuffFade;
        ev.actor = kYou;
        ev.skill = it->second;
        return true;
    }
    if (auto it = m.you.find(t); it != m.you.end()) {
        ev.kind = Kind::SpellEmote;
        ev.target = kYou;
        ev.skill = it->second;
        return true;
    }
    // Someone else: the message is what follows their name - after a space (" staggers.") or
    // a possessive ("'s blood simmers."). Names are short, so trying each split is cheap.
    for (size_t i = 1; i < t.size(); ++i) {
        const bool space = t[i] == ' ';
        const bool poss = (t[i] == '\'' || t[i] == '`') && i + 2 < t.size() && t[i + 1] == 's' && t[i + 2] == ' ';
        if (!space && !poss) continue;
        sv key = t.substr(i);
        std::string fixed;
        if (t[i] == '`') {  // the log's backtick possessive, the wiki's apostrophe
            fixed.assign(key);
            fixed[0] = '\'';
            key = fixed;
        }
        if (auto it = m.other.find(key); it != m.other.end()) {
            ev.kind = Kind::SpellEmote;
            ev.target = norm(t.substr(0, i));
            ev.skill = it->second;
            ev.flag = m.petOther.count(key) > 0;  // only a pet-only spell says this
            if (auto p = m.petLines.find(key); p != m.petLines.end()) ev.extra = p->second;
            return true;
        }
    }
    return false;
}

namespace {
// "Augment Death VIII" -> "augment death": the name without its rank, lower case.
std::string baseSpell(std::string_view spell) {
    static constexpr std::string_view kRanks[] = {"I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X",
                                                  "XI", "XII", "XIII", "XIV", "XV", "XVI", "XVII", "XVIII", "XIX", "XX"};
    spell = trim(spell);
    if (const size_t sp = spell.rfind(' '); sp != std::string_view::npos)
        for (std::string_view r : kRanks)
            if (spell.substr(sp + 1) == r) {
                spell = spell.substr(0, sp);
                break;
            }
    std::string out(spell);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
}  // namespace

std::shared_ptr<const Parser::SpellMessages> Parser::SpellMessages::build(
    const std::vector<std::tuple<std::string, std::string, std::string, std::string>>& spells,
    const std::vector<std::string>& petSpells, const std::vector<std::string>& summonSpells,
    const std::vector<std::string>& charmSpells) {
    auto m = std::make_shared<SpellMessages>();
    for (const std::string& s : petSpells) m->petSpells.emplace(baseSpell(s), 1);
    for (const std::string& s : summonSpells) m->summonSpells.emplace(baseSpell(s), 1);
    for (const std::string& s : charmSpells) {
        m->charmSpells.emplace(baseSpell(s), 1);
        m->other.emplace(" has been charmed.", std::string());  // what most say; the wiki has no line for some (Allure)
        m->petLines[" has been charmed."] += (m->petLines[" has been charmed."].empty() ? "|" : "") + baseSpell(s) + "|";
    }
    StrMap<bool> allPet;  // an `other` line: is every spell that says it a pet-only one?
    auto put = [](StrMap<std::string>& map, std::string key, const std::string& spell) {
        // Too short or too common to name a spell by: " .", "N/A", and lines that mean something
        // else in the log ("Soandso dies." is Feign Death's, but deaths say it too). " pales." and
        // " yawns." are fine.
        if (key.size() < 7 || key == " dies." || key == " fades." || key == " Gates.") return;
        auto [it, fresh] = map.emplace(std::move(key), spell);
        if (!fresh && it->second != spell) it->second.clear();  // shared by several spells
    };
    for (const auto& [you, other, fades, name] : spells) {
        if (!you.empty()) put(m->you, std::string(trim(you)), name);
        if (!fades.empty()) put(m->fades, std::string(trim(fades)), name);
        std::string o(trim(other));
        if (o.empty()) continue;
        // The wiki writes the victim as a placeholder: "Someone staggers.", "Someone 's blood
        // simmers.", "Target staggers...", or leaves it out ("is engulfed in darkness.").
        for (const char* who : {"Someone", "Player", "Target", "Soandso"}) {
            const size_t n = std::char_traits<char>::length(who);
            if (o.compare(0, n, who) == 0 && (o.size() == n || o[n] == ' ' || o[n] == '\'')) {
                o.erase(0, n);
                break;
            }
        }
        if (o.rfind(" 's ", 0) == 0) o.erase(0, 1);              // " 's blood" -> "'s blood"
        if (o.rfind("'s ", 0) != 0 && (o.empty() || o[0] != ' ')) o.insert(0, " ");
        const bool pet = m->petSpells.count(baseSpell(name)) > 0;
        if (auto [it, fresh] = allPet.emplace(o, pet); !fresh) it->second = it->second && pet;
        if (pet || m->charmSpells.count(baseSpell(name)) > 0) {
            std::string& says = m->petLines[o];
            const std::string base = baseSpell(name) + "|";
            if (says.empty()) says = "|";
            if (says.find("|" + base) == std::string::npos) says += base;
        }
        put(m->other, std::move(o), name);
    }
    for (const auto& [line, pet] : allPet)
        if (pet && m->other.count(line)) m->petOther.emplace(line, 1);
    // Abilities the wiki's spell pages don't cover, seen on others: a war cry, a berserker's rage.
    for (const char* key : {"'s voice booms.", " rages."}) m->other.emplace(key, std::string());
    return m;
}

// --- damage: melee, direct spell, damage shield -------------------------------------------------

bool Parser::damage(sv t, Event& ev) const {
    sv body = t, mods;

    // Damage shields: "<target> is <verb> by YOUR <skill> for N points of non-melee damage."
    //                 "YOU are <verb> by <owner>'s <skill> for N points of non-melee damage!"
    if (eatSuffix(body, " points of non-melee damage.") || eatSuffix(body, " point of non-melee damage.") ||
        eatSuffix(body, " points of non-melee damage!") || eatSuffix(body, " point of non-melee damage!")) {
        sv left, num;
        int64_t n = 0;
        if (!splitLast(body, " for ", left, num) || !toInt(num, n)) return false;
        sv victim, rest;
        if (eatPrefix(left, "YOU are ")) {
            victim = kYou;
            rest = left;
        } else if (!splitFirst(left, " is ", victim, rest)) {
            return false;
        }
        sv verb, by;
        if (!splitFirst(rest, " by ", verb, by)) return false;
        sv owner, skill;
        if (eatPrefix(by, "YOUR ")) {
            owner = kYou;
            skill = by;
        } else if (!splitFirst(by, "'s ", owner, skill)) {
            return false;
        }
        ev.kind = Kind::Damage;
        ev.dtype = DmgType::DS;
        ev.actor = norm(owner);
        ev.target = norm(victim);
        ev.skill = skill;
        ev.amount = n;
        return true;
    }

    splitMods(body, mods);

    // Melee: "<A> <verb> <B> for N points of damage."
    if (eatSuffix(body, " points of damage.") || eatSuffix(body, " point of damage.")) {
        sv left, num;
        int64_t n = 0;
        if (!splitLast(body, " for ", left, num) || !toInt(num, n)) return false;
        // The verb is the first word (after the attacker's first word) that is a melee verb.
        size_t pos = left.find(' ');
        while (pos != sv::npos) {
            size_t end = left.find(' ', pos + 1);
            if (end == sv::npos) break;
            const Verb* v = findVerb(left.substr(pos + 1, end - pos - 1));
            if (v) {
                sv target = left.substr(end + 1);
                if ((v->skill == "Frenzy") && startsWith(target, "on ")) target.remove_prefix(3);
                ev.kind = Kind::Damage;
                ev.dtype = DmgType::Melee;
                ev.actor = norm(left.substr(0, pos));
                ev.target = norm(target);
                ev.skill = v->skill;
                ev.amount = n;
                ev.mods = mods;
                ev.crit = hasCrit(mods);
                return true;
            }
            pos = end;
        }
        return false;
    }

    // Direct spell: "<A> hit(s) <B> for N points of <type> damage by <Spell>."
    if (!eatSuffix(body, ".")) return false;
    sv head, spell;
    if (!splitFirst(body, " damage by ", head, spell)) return false;
    sv beforeType, dtype;
    if (!splitLast(head, " points of ", beforeType, dtype) && !splitLast(head, " point of ", beforeType, dtype))
        return false;
    sv pair, num;
    int64_t n = 0;
    if (!splitLast(beforeType, " for ", pair, num) || !toInt(num, n)) return false;
    sv attacker, target;
    if (!splitFirst(pair, " hits ", attacker, target) && !splitFirst(pair, " hit ", attacker, target))
        return false;
    ev.kind = Kind::Damage;
    ev.dtype = DmgType::Spell;
    ev.actor = norm(attacker);
    ev.target = norm(target);
    ev.skill = spell;
    ev.extra = dtype;  // magic, fire, poison, ...
    ev.amount = n;
    ev.mods = mods;
    ev.crit = hasCrit(mods);
    return true;
}

// --- damage over time -----------------------------------------------------------------------

bool Parser::dot(sv t, Event& ev) const {
    sv body = t, mods;
    splitMods(body, mods);
    if (!eatSuffix(body, ".")) return false;

    sv victim, rest;
    if (eatPrefix(body, "You have taken ")) {
        victim = kYou;
        rest = body;
    } else if (!splitFirst(body, " has taken ", victim, rest)) {
        return false;
    }
    sv num, src;
    int64_t n = 0;
    if (!splitFirst(rest, " damage ", num, src) || !toInt(num, n)) return false;

    sv attacker, skill;
    if (eatPrefix(src, "from ")) {
        if (istartsWith(src, "your ")) {
            attacker = kYou;
            skill = src.substr(5);
        } else if (!splitLast(src, " by ", skill, attacker)) {
            skill = src;
        }
    } else if (eatPrefix(src, "by ")) {
        skill = src;  // caster not named
    } else {
        return false;
    }
    ev.kind = Kind::Damage;
    ev.dtype = DmgType::DoT;
    ev.actor = attacker.empty() ? sv{} : norm(attacker);
    ev.target = norm(victim);
    ev.skill = trim(skill);
    ev.amount = n;
    ev.mods = mods;
    ev.crit = hasCrit(mods);
    return true;
}

// --- misses and avoids ----------------------------------------------------------------------

bool Parser::miss(sv t, Event& ev) const {
    // "<A> tr(y|ies) to <verb> [on ]<B>, but <outcome>!" [ (mod)]
    sv body = t, mods;
    splitMods(body, mods);
    if (!eatSuffix(body, "!")) return false;

    sv attacker, rest;
    if (eatPrefix(body, "You try to ")) {
        attacker = kYou;
        rest = body;
    } else if (!splitFirst(body, " tries to ", attacker, rest)) {
        return false;
    }
    sv verbAndTarget, outcome;
    if (!splitFirst(rest, ", but ", verbAndTarget, outcome)) return false;
    sv verb, target;
    if (!splitFirst(verbAndTarget, " ", verb, target)) return false;
    eatPrefix(target, "on ");

    sv kind = "miss";
    if (endsWith(outcome, "miss") || endsWith(outcome, "misses")) kind = "miss";
    else if (endsWith(outcome, "parry") || endsWith(outcome, "parries")) kind = "parry";
    else if (endsWith(outcome, "dodge") || endsWith(outcome, "dodges")) kind = "dodge";
    else if (endsWith(outcome, "riposte") || endsWith(outcome, "ripostes")) kind = "riposte";
    else if (endsWith(outcome, "block") || endsWith(outcome, "blocks")) kind = "block";
    else if (endsWith(outcome, "absorbs the blow")) kind = "absorb";
    else kind = "other";

    const Verb* v = findVerb(verb);
    ev.kind = Kind::Miss;
    ev.actor = norm(attacker);
    ev.target = norm(target);
    ev.skill = v ? v->skill : sv("Melee");
    ev.extra = kind;
    ev.mods = mods;
    return true;
}

// --- heals ----------------------------------------------------------------------------------

bool Parser::heal(sv t, Event& ev) const {
    // "<H> healed <T>[ over time] for N[ (M)] hit point(s)[ by <Spell>]."[ (mods)]
    sv body = t, mods;
    splitMods(body, mods);
    if (!eatSuffix(body, ".")) return false;
    sv healer, rest;
    if (!splitFirst(body, " healed ", healer, rest)) return false;
    sv target, amounts;
    if (!splitFirst(rest, " for ", target, amounts)) return false;
    bool overTime = eatSuffix(target, " over time");
    sv nums, spell;
    if (!splitFirst(amounts, " hit point", nums, spell)) return false;
    eatPrefix(spell, "s");
    eatPrefix(spell, " by ");
    sv actual = nums, raw;
    int64_t n = 0, m = -1;
    if (splitFirst(nums, " (", actual, raw)) {
        eatSuffix(raw, ")");
        if (!toInt(raw, m)) m = -1;
    }
    if (!toInt(actual, n)) return false;

    ev.kind = Kind::Heal;
    ev.actor = norm(healer);
    ev.target = isReflexive(target) ? ev.actor : norm(target);
    ev.amount = n;
    ev.amount2 = m;
    ev.skill = trim(spell);
    ev.flag = overTime;
    ev.mods = mods;
    ev.crit = hasCrit(mods);
    return true;
}

// --- spell casting lifecycle ----------------------------------------------------------------

bool Parser::isCharm(sv spell) const { return spellMsgs_ && spellMsgs_->charmSpells.count(baseSpell(spell)) > 0; }

bool Parser::casts(sv t, Event& ev) const {
    sv body = t;
    if (eatPrefix(body, "You begin casting ") || eatPrefix(body, "You begin singing ")) {
        if (!eatSuffix(body, ".")) return false;
        ev.kind = Kind::CastBegin;
        ev.actor = kYou;
        ev.skill = body;
        ev.flag = spellMsgs_ && spellMsgs_->petSpells.count(baseSpell(body)) > 0;  // a spell only for your pet
        if (spellMsgs_ && spellMsgs_->summonSpells.count(baseSpell(body)) > 0) ev.extra = "summon";
        if (isCharm(body)) ev.extra = "charm";
        return true;
    }
    sv who, spell;
    if (endsWith(t, ".") && (splitFirst(t, " begins casting ", who, spell) || splitFirst(t, " begins singing ", who, spell))) {
        spell.remove_suffix(1);
        ev.kind = Kind::CastBegin;
        ev.actor = norm(who);
        ev.skill = spell;
        return true;
    }
    // "Your Auction House listing of Fine Steel Rapier +4 x1 sold for 120 platinum. After commission,
    // 114 platinum has been sent to your parcels." - or "...sent to Bob's parcels." when another of
    // your characters listed it. Not coin you looted: it has a table of its own.
    body = t;
    if (eatPrefix(body, "Your Auction House listing of ")) {
        sv head, tail, item, qty, gross, net, to;
        int64_t q = 0, g = 0, n = 0;
        if (splitFirst(body, " sold for ", head, tail) && splitLast(head, " x", item, qty) && toInt(qty, q) &&
            splitFirst(tail, " platinum. After commission, ", gross, tail) && toInt(gross, g) &&
            splitFirst(tail, " platinum has been sent to ", net, to) && toInt(net, n) && eatSuffix(to, " parcels.")) {
            ev.kind = Kind::Sale;
            ev.skill = item;
            ev.amount = q;
            ev.amount2 = n * 1000;
            if (to != "your" && eatSuffix(to, "'s")) ev.target = to;
            return true;
        }
    }

    if (startsWith(t, "Your ")) {
        body = t.substr(5);
        if (eatSuffix(body, " spell fizzles!")) {
            ev.kind = Kind::CastFizzle;
            ev.actor = kYou;
            ev.skill = body;
            return true;
        }
        if (eatSuffix(body, " spell is interrupted.")) {
            ev.kind = Kind::CastInterrupt;
            ev.actor = kYou;
            ev.skill = body;
            return true;
        }
        if (eatSuffix(body, " spell has worn off.")) {
            ev.kind = Kind::BuffFade;
            if (eatPrefix(body, "pet's ")) ev.actor = "pet";
            else ev.actor = kYou;
            ev.skill = body;
            ev.flag = isCharm(body);
            return true;
        }
        sv spellName, from;
        // "Your Frenzy spell did not take hold. (Blocked by Fury.)": it never landed; what's on you
        // that stopped it. Cast on someone else: "Your Nimble spell did not take hold on Karn.
        // (Blocked by Agility.)" - `target` is what blocked it either way. Since the Kunark patch
        // both names may carry their rank ("Frenzy III ... Blocked by Fury IV").
        if (sv blocked = body, by; eatSuffix(blocked, ".)") && splitFirst(blocked, " spell did not take hold", spellName, blocked)) {
            sv on;
            if (eatPrefix(blocked, ". (Blocked by ")) by = blocked;
            else if (eatPrefix(blocked, " on ") && splitFirst(blocked, ". (Blocked by ", on, by)) {}
            else by = {};
            if (!by.empty()) {
                ev.kind = Kind::System;
                ev.extra = "blocked";
                ev.actor = kYou;
                ev.skill = spellName;
                ev.target = by;
                return true;
            }
        }
        // "Your Celerity spell on Zentik has been overwritten.": someone else's spell took its place.
        if (sv over = body; eatSuffix(over, " has been overwritten.") && splitFirst(over, " spell on ", spellName, from)) {
            ev.kind = Kind::BuffFade;
            ev.actor = kYou;
            ev.skill = spellName;
            ev.target = norm(from);
            ev.extra = "overwritten";
            return true;
        }
        if (eatSuffix(body, ".") && splitFirst(body, " spell has worn off of ", spellName, from)) {
            ev.kind = Kind::BuffFade;
            ev.actor = kYou;
            ev.skill = spellName;
            ev.target = norm(from);
            ev.flag = isCharm(spellName);
            return true;
        }
        return false;
    }
    if (endsWith(t, " spell is interrupted.") && splitFirst(t, "'s ", who, spell)) {
        spell.remove_suffix(sv(" spell is interrupted.").size());
        ev.kind = Kind::CastInterrupt;
        ev.actor = norm(who);
        ev.skill = spell;
        return true;
    }
    return false;
}

// --- resists --------------------------------------------------------------------------------

bool Parser::resist(sv t, Event& ev) const {
    if (!endsWith(t, "!") || !contains(t, "resist")) return false;
    sv body = t.substr(0, t.size() - 1);
    sv a, b;
    if (eatPrefix(body, "You resist ") || eatPrefix(body, "You resisted ")) {
        if (!splitFirst(body, "'s ", a, b)) return false;
        ev.kind = Kind::Resist;
        ev.actor = norm(a);
        ev.target = kYou;
        ev.skill = b;
        ev.flag = true;
        return true;
    }
    if (splitFirst(body, " resisted your ", a, b)) {
        ev.kind = Kind::Resist;
        ev.actor = kYou;
        ev.target = norm(a);
        ev.skill = b;
        return true;
    }
    sv rest, caster, spell;
    if (splitFirst(body, " resisted ", a, rest) && splitFirst(rest, "'s ", caster, spell)) {
        ev.kind = Kind::Resist;
        ev.actor = norm(caster);
        ev.target = norm(a);
        ev.skill = spell;
        return true;
    }
    return false;
}

// --- first-person progress lines ------------------------------------------------------------

bool Parser::youLines(sv t, Event& ev) const {
    if (startsWith(t, "You have completed the Dungeon Crawl")) {
        ev.kind = Kind::CrawlDone;
        return true;
    }
    sv body = t;

    if (eatPrefix(body, "You have slain ")) {
        if (!eatSuffix(body, "!")) return false;
        ev.kind = Kind::Kill;
        ev.actor = kYou;
        ev.target = norm(body);
        return true;
    }
    body = t;
    if (eatPrefix(body, "You have been slain by ")) {
        eatSuffix(body, "!");
        ev.kind = Kind::Death;
        ev.actor = norm(body);
        ev.target = kYou;
        return true;
    }
    if (t == "You died.") {
        ev.kind = Kind::Death;
        ev.target = kYou;
        return true;
    }
    body = t;
    if (eatPrefix(body, "You have entered ")) {
        if (!eatSuffix(body, ".")) return false;
        if (istartsWith(body, "an area where ")) return false;  // PvP/no-levitate area notices
        ev.kind = Kind::Zone;
        ev.target = body;
        return true;
    }
    body = t;
    if (eatPrefix(body, "You gain ")) {
        // "You gain experience! (1.325%)", "You gain party experience! (0.5%)",
        // "You gain raid experience (with a bonus)!"
        if (!contains(body, "experience")) return false;
        ev.kind = Kind::Exp;
        ev.flag = startsWith(body, "party") || startsWith(body, "raid");
        if (contains(body, "(with a bonus)")) ev.extra = "bonus";
        size_t open = body.rfind('(');
        size_t pct = body.rfind("%)");
        if (open != sv::npos && pct != sv::npos && pct > open) {
            std::string num(body.substr(open + 1, pct - open - 1));
            try {
                ev.pct = std::stod(num);
            } catch (...) {
                ev.pct = 0;
            }
        }
        return true;
    }
    body = t;
    if (eatPrefix(body, "You have gained a level! Welcome to level ")) {
        eatSuffix(body, "!");
        if (!toInt(body, ev.amount)) return false;
        ev.kind = Kind::Level;
        return true;
    }
    body = t;
    if (eatPrefix(body, "You have gained the ability \"")) {
        // "You have gained the ability "Spell Casting Reinforcement" at a cost of 2 ability points." -
        // its first rank. ("You have gained the ability to use Kick." is a skill, not an AA.)
        sv name, cost;
        if (!splitFirst(body, "\" at a cost of ", name, cost)) return false;
        ev.skill = name;
        ev.amount = 1;
        sv n, tail;
        if (splitFirst(cost, " ", n, tail)) toInt(n, ev.amount2);
        ev.kind = Kind::AASpend;
        return true;
    }
    body = t;
    if (eatPrefix(body, "You have gained ") && contains(body, "ability point")) {
        // "You have gained an ability point!  You now have 5 ability points."
        // "You have gained 3 ability points!  You now have 9 ability points."
        sv count, rest;
        if (!splitFirst(body, " ability point", count, rest)) return false;
        ev.kind = Kind::AAGain;
        ev.amount = 1;
        if (count != "an") toInt(count, ev.amount);
        sv dummy, total;
        if (splitFirst(rest, "You now have ", dummy, total)) {
            sv n, tail;
            if (splitFirst(total, " ", n, tail)) toInt(n, ev.amount2);
        }
        return true;
    }
    body = t;
    if (eatPrefix(body, "You have improved ")) {
        // "You have improved Soul Abrasion 2 at a cost of 6 ability points."
        sv head, cost;
        if (!splitFirst(body, " at a cost of ", head, cost)) return false;
        sv name, rank;
        if (splitLast(head, " ", name, rank) && toInt(rank, ev.amount)) ev.skill = name;
        else ev.skill = head;
        sv n, tail;
        if (splitFirst(cost, " ", n, tail)) toInt(n, ev.amount2);
        ev.kind = Kind::AASpend;
        return true;
    }
    body = t;
    if (eatPrefix(body, "You have become better at ")) {
        // "You have become better at Dodge! (246)"
        sv name, val;
        if (splitFirst(body, "! (", name, val)) {
            eatSuffix(val, ")");
            toInt(val, ev.amount);
        } else {
            name = body;
            eatSuffix(name, "!");
        }
        ev.kind = Kind::SkillUp;
        ev.skill = name;
        return true;
    }

    // "You have successfully merged two items together to create a new item: Sarnak Battle Shield +5"
    // Two of a tier you already had became the next one up: a loot row with no quantity, so the item's
    // tier goes up without it counting as a drop. Spell ranks merge with the same words ("Drain Soul
    // X", after "Your spellbook has been updated!"); those aren't items, so they stay unparsed.
    body = t;
    if (eatPrefix(body, "You have successfully merged two items together to create a new item: ")) {
        eatSuffix(body, ".");
        sv name, tier;
        int64_t n = 0;
        if (!splitLast(body, " +", name, tier) || name.empty() || !toInt(tier, n)) return false;
        ev.kind = Kind::Loot;
        ev.amount = 0;
        ev.skill = body;
        ev.mods = body;
        ev.target = {};
        ev.extra = "merged";
        return true;
    }

    // Loot without the dashes, and the auto-disposition forms.
    body = t;
    if (eatPrefix(body, "You have looted ") || eatPrefix(body, "You looted ")) {
        sv disposition;
        sv item = body, src;
        sv head, tail;
        // "You looted X from Y's corpse and stored it in your currency."
        // "You looted X from Y's corpse and sold it for 4 gold."
        if (splitFirst(body, " and stored it in your ", head, tail)) {
            item = head;
            disposition = "stored";
        } else if (splitFirst(body, " and sold it for ", head, tail)) {
            item = head;
            disposition = "sold";
            int64_t copper = 0;
            if (parseCoin(tail, copper)) ev.amount2 = copper;  // what it sold for: coin you made
        } else if (splitFirst(body, " to create ", head, tail)) {
            // "...to create a Fine Steel Scimitar +4": two of a tier became the next one up.
            item = head;
            disposition = "combined";
            eatSuffix(tail, ".");
            if (!eatPrefix(tail, "a ")) eatPrefix(tail, "an ");
            ev.mods = tail;
        } else {
            eatSuffix(item, ".");
        }
        if (splitLast(item, " from ", head, src) &&
            (endsWith(src, "corpse") || endsWith(src, "Chest") || endsWith(src, "chest"))) {
            item = head;
            eatSuffix(src, "'s corpse");
            eatSuffix(src, "`s corpse");
        } else {
            src = {};
        }
        ev.kind = Kind::Loot;
        ev.amount = 1;
        sv qty, rest;
        if (splitFirst(item, " ", qty, rest)) {
            int64_t q = 0;
            if (qty == "a" || qty == "an") item = rest;
            else if (toInt(qty, q)) {
                ev.amount = q;
                item = rest;
            }
        }
        ev.skill = item;
        ev.target = src;
        ev.extra = disposition;
        return true;
    }

    body = t;
    if (eatPrefix(body, "You receive ") || eatPrefix(body, "You received ")) {
        int64_t copper = 0;
        sv src = "other";
        if (endsWith(body, " from the corpse.")) src = "corpse";
        else if (endsWith(body, " from that item.")) src = "item";
        else if (contains(body, " as your split")) src = "split";
        else if (endsWith(body, "(s).")) src = "vendor";
        if (!parseCoin(body, copper)) return false;
        ev.kind = Kind::Coin;
        ev.amount = copper;
        ev.extra = src;
        return true;
    }

    if (startsWith(t, "You say, '") || startsWith(t, "You told ") || startsWith(t, "You tell ") ||
        startsWith(t, "You shout, '") || startsWith(t, "You auction, '")) {
        return chat(t, ev);
    }

    body = t;
    if (eatPrefix(body, "You assume ") && eatSuffix(body, " stance.")) {
        // "You assume a defensive stance." / "You assume an offensive stance."
        if (!eatPrefix(body, "an ")) eatPrefix(body, "a ");
        ev.kind = Kind::Stance;
        ev.skill = body;
        return true;
    }
    body = t;
    if (eatPrefix(body, "You begin reciting the ") && eatSuffix(body, " invocation.")) {
        ev.kind = Kind::Invocation;
        ev.skill = body;
        return true;
    }

    if (t == "You have joined the group.") {
        ev.kind = Kind::GroupJoin;
        ev.actor = kYou;
        return true;
    }
    if (t == "You have been removed from the group." || t == "You have left the group.") {
        ev.kind = Kind::GroupLeave;
        ev.actor = kYou;
        return true;
    }
    return false;
}

// --- third-person world lines ---------------------------------------------------------------

bool Parser::other(sv t, Event& ev) const {
    sv a, b;

    if (startsWith(t, "Player ") && splitFirst(t.substr(7), " creating instance ", a, b)) {
        // "Player Brannock creating instance The Ruins of Old Guk 5300."
        eatSuffix(b, ".");
        const size_t sp = b.rfind(' ');
        if (sp != sv::npos && sp + 1 < b.size() && b.find_first_not_of("0123456789", sp + 1) == sv::npos) b = b.substr(0, sp);
        ev.kind = Kind::InstanceMade;
        ev.actor = norm(a);
        ev.target = b;
        return true;
    }
    if (startsWith(t, "Your Location is ")) {
        // "Your Location is 2718.60, -5523.80, -107.33": the game's Y, X, Z order.
        sv rest = t.substr(17);
        double v[3] = {0, 0, 0};
        for (double& d : v) {
            sv part = rest;
            size_t comma = rest.find(',');
            if (comma != sv::npos) {
                part = rest.substr(0, comma);
                rest = rest.substr(comma + 1);
            } else {
                rest = {};
            }
            while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
            const std::string tmp(part);
            char* end = nullptr;
            d = std::strtod(tmp.c_str(), &end);
            if (end == tmp.c_str()) return false;
        }
        ev.kind = Kind::Location;
        ev.y = v[0];
        ev.x = v[1];
        ev.z = v[2];
        return true;
    }

    if (endsWith(t, "!") && splitFirst(t.substr(0, t.size() - 1), " has been slain by ", a, b)) {
        ev.kind = Kind::Kill;
        ev.actor = norm(b);
        ev.target = norm(a);
        return true;
    }
    if (endsWith(t, " died.") && !contains(t, ", '")) {
        ev.kind = Kind::Kill;
        ev.target = norm(t.substr(0, t.size() - 6));
        return true;
    }

    sv body = t;
    if (eatPrefix(body, "--You have looted ") && eatSuffix(body, ".--")) {
        // Re-use the plain loot shape.
        std::string_view stripped = t.substr(2, t.size() - 4);  // "You have looted ... ."
        // youLines needs the trailing '.', which the slice keeps.
        if (youLines(stripped, ev)) {
            ev.text = t;
            return true;
        }
        return false;
    }

    // Pets: "Jebn says, 'My leader is Brannock.'"  "Kenarer told you, 'Attacking a hag Master.'"
    if (endsWith(t, ".'") && splitFirst(t, " says, 'My leader is ", a, b)) {
        b.remove_suffix(2);
        ev.kind = Kind::PetOwner;
        ev.actor = a;
        ev.target = norm(b);
        return true;
    }
    if (splitFirst(t, " told you, 'Attacking ", a, b) && endsWith(t, " Master.'")) {
        ev.kind = Kind::PetOwner;
        ev.actor = a;
        ev.target = kYou;
        ev.extra = "attacking";
        return true;
    }

    // Hand-ins. "You offered 1 Medallion of the Nathsar +2 to Emperor Ganak." as it goes in the trade
    // window; then "You complete the trade with Emperor Ganak.", or "You have cancelled the trade.".
    {
        sv body = t, what, who;
        if (eatPrefix(body, "You offered ") && eatSuffix(body, ".") && splitLast(body, " to ", what, who)) {
            const size_t sp = what.find(' ');
            if (sp != sv::npos && toInt(what.substr(0, sp), ev.amount) && !trim(who).empty()) {
                ev.kind = Kind::Offer;
                ev.skill = trim(what.substr(sp + 1));
                ev.target = trim(who);
                return true;
            }
        }
        if (eatPrefix(body = t, "You complete the trade with ") && eatSuffix(body, ".")) {
            ev.kind = Kind::Trade;
            ev.extra = "done";
            ev.target = body;
            return true;
        }
        if (t == "You have cancelled the trade." || startsWith(t, "You must turn in all quest items at once")) {
            ev.kind = Kind::Trade;
            ev.extra = t[4] == 'h' ? "cancelled" : "incomplete";
            return true;
        }
        if (eatPrefix(body = t, "Targeted (") && splitFirst(body, "): ", what, who) && !trim(who).empty()) {
            ev.kind = Kind::Target;
            ev.extra = what;
            ev.target = trim(who);
            return true;
        }
    }
    // Group membership.
    if (eatSuffix(body = t, " has joined the group.")) {
        ev.kind = Kind::GroupJoin;
        ev.actor = norm(body);
        return true;
    }
    if (eatSuffix(body = t, " has left the group.") || eatSuffix(body = t, " has been removed from the group.")) {
        ev.kind = Kind::GroupLeave;
        ev.actor = norm(body);
        return true;
    }

    // Consider: "<mob> <attitude> -- <description> (Lvl: 22)"
    body = t;
    if (eatSuffix(body, ")")) {
        sv head, lvl;
        if (splitLast(body, " (Lvl: ", head, lvl) && toInt(lvl, ev.amount)) {
            sv who, desc;
            if (splitFirst(head, " -- ", who, desc)) {
                static constexpr sv attitudes[] = {" regards you", " judges you", " scowls at you",
                                                   " glares at you", " looks upon you", " kindly considers you",
                                                   " considers you", " looks your way", " warmly regards you"};
                for (sv att : attitudes) {
                    size_t p = who.find(att);
                    if (p != sv::npos) {
                        who = who.substr(0, p);
                        break;
                    }
                }
                ev.kind = Kind::Consider;
                ev.actor = norm(who);
                ev.extra = desc;
                return true;
            }
        }
    }

    // Item procs/clickies: "Your Serpentine Bracer (Exaltation) feels alive with power."
    body = t;
    if (eatPrefix(body, "Your ") &&
        (eatSuffix(body, " feels alive with power.") || eatSuffix(body, " shimmers briefly.") ||
         eatSuffix(body, " flickers with a pale light.") || eatSuffix(body, " pulses with light as your vision sharpens."))) {
        ev.kind = Kind::ItemProc;
        ev.skill = body;
        return true;
    }

    // Faction: "Your faction standing with X has been adjusted by -1."
    body = t;
    if (eatPrefix(body, "Your faction standing with ")) {
        sv faction, delta;
        if (splitFirst(body, " has been adjusted by ", faction, delta)) {
            eatSuffix(delta, ".");
            bool neg = eatPrefix(delta, "-");
            toInt(delta, ev.amount);
            if (neg) ev.amount = -ev.amount;
            ev.target = faction;
        } else if (splitFirst(body, " could not possibly get any ", faction, delta)) {
            ev.target = faction;
            ev.extra = startsWith(delta, "better") ? "max" : "min";
        } else {
            return false;
        }
        ev.kind = Kind::Faction;
        return true;
    }

    if (startsWith(t, "Welcome to EverQuest")) {
        ev.kind = Kind::Login;
        return true;
    }
    if (startsWith(t, "Logging to '") && endsWith(t, "*ON*.")) {
        ev.kind = Kind::LogOn;
        return true;
    }
    return false;
}

// --- chat -----------------------------------------------------------------------------------

bool Parser::chat(sv t, Event& ev) const {
    if (t.size() < 4 || t.back() != '\'') return false;
    size_t q = findStr(t, ", '");
    if (q == sv::npos) return false;
    sv head = t.substr(0, q);
    sv msg = t.substr(q + 3, t.size() - q - 4);

    // head: "Aelwen tells you", "Bob tells the group", "Bob says", "Bob shouts", "Bob auctions",
    //       "Bob says out of character", "Bob tells general:1", "You told Bob", "You say"
    static constexpr struct {
        sv verb;
        sv channel;
    } verbs[] = {
        {" tells you", "tell"},       {" told you", "tell"},     {" tells the group", "group"},
        {" tells the guild", "guild"}, {" tells the raid", "raid"}, {" says out of character", "ooc"},
        {" shouts", "shout"},         {" auctions", "auction"},  {" says", "say"},
        {" say", "say"},              {" tells ", "channel"},    {" told ", "tell"},
        {" tell ", "tell"},           {" shout", "shout"},       {" auction", "auction"},
    };
    for (const auto& v : verbs) {
        size_t p = findStr(head, v.verb);
        if (p == sv::npos || p == 0) continue;
        ev.kind = Kind::Chat;
        ev.actor = norm(head.substr(0, p));
        ev.extra = v.channel;
        if (v.channel == "channel") ev.extra = head.substr(p + v.verb.size());
        ev.skill = msg;
        return true;
    }
    return false;
}

}  // namespace eqb
