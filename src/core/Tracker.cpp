#include "core/Tracker.h"

#include <algorithm>

#include "core/Text.h"

namespace eqb {

std::string mobKey(std::string_view name) {
    std::string s(trim(name));
    if (s.size() > 2 && s[0] == 'A' && s[1] == ' ') s[0] = 'a';
    else if (s.size() > 3 && s[0] == 'A' && s[1] == 'n' && s[2] == ' ') s[0] = 'a';
    return s;
}

std::string_view mobKeyView(std::string_view name, std::string& scratch) {
    const std::string_view t = trim(name);
    if (t.size() > 2 && t[0] == 'A' && (t[1] == ' ' || (t.size() > 3 && t[1] == 'n' && t[2] == ' '))) {
        scratch.assign(t);
        scratch[0] = 'a';
        return scratch;
    }
    return t;
}

std::string spellKey(std::string_view spell) {
    std::string s(trim(spell));
    const size_t sp = s.rfind(' ');
    if (sp != std::string::npos) {
        static const char* ranks[] = {"I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X",
                                      "XI", "XII", "XIII", "XIV", "XV", "XVI", "XVII", "XVIII", "XIX", "XX"};
        const std::string tail = s.substr(sp + 1);
        for (const char* r : ranks)
            if (tail == r) {
                s.resize(sp);
                break;
            }
    }
    for (char& c : s) c = lower(c);
    return s;
}

std::string procKey(std::string_view name, bool item) {
    if (!item) return spellKey(name);
    std::string s(trim(name));
    for (char& c : s) c = lower(c);
    return "item:" + s;
}

void ActorStat::add(std::string_view skill, int64_t amount, bool crit, int64_t ts, int64_t encounterStart) {
    if (amount > 0) {
        int64_t i = std::max<int64_t>(0, ts - encounterStart);
        if (i <= 6 * 3600) {
            if (static_cast<size_t>(i) >= tl.size()) tl.resize(static_cast<size_t>(i) + 1, 0);
            tl[static_cast<size_t>(i)] += static_cast<int32_t>(amount);
        }
    }
    total += amount;
    max = std::max(max, amount);
    ++hits;
    if (crit) ++crits;
    if (first == 0 || ts < first) first = ts;
    last = std::max(last, ts);
    auto it = skills.find(skill);
    if (it == skills.end()) it = skills.emplace(std::string(skill), SkillStat{}).first;
    SkillStat& s = it->second;
    s.total += amount;
    s.max = std::max(s.max, amount);
    ++s.hits;
    if (crit) ++s.crits;
}

std::string Encounter::title() const {
    const TargetStat* best = nullptr;
    int others = 0;
    for (const auto& t : targets) {
        if (t.damage <= 0) continue;
        if (!best || t.damage > best->damage) best = &t;
        ++others;
    }
    if (!best) {
        if (!targets.empty()) return targets.front().name;
        return "(unknown)";
    }
    std::string s = best->name;
    if (others > 1) s += " +" + std::to_string(others - 1);
    return s;
}

int64_t Encounter::dealtBy(std::string_view name, bool includePets) const {
    int64_t sum = 0;
    for (const auto& [k, a] : dealt)
        if (k == name || (includePets && a.owner == name)) sum += a.total;
    return sum;
}

bool Encounter::yours() const {
    for (const auto* side : {&dealt, &taken, &heals})
        for (const auto& [name, a] : *side)
            if (name == "You" || a.owner == "You") return true;
    return false;
}

bool Pending::empty() const {
    return encounters.empty() && kills.empty() && loot.empty() && coin.empty() && exp.empty() &&
           levels.empty() && deaths.empty() && zones.empty() && aa.empty() && pets.empty() && logins.empty() && states.empty() &&
           locs.empty() && aaSpends.empty() && crawls.empty() && instances.empty() && factions.empty() && tasks.empty() &&
           who.empty() && sales.empty() && deeds.empty();
}

void Pending::clear() {
    factions.clear();
    tasks.clear();
    sales.clear();
    deeds.clear();
    crawls.clear();
    instances.clear();
    locs.clear();
    aaSpends.clear();
    encounters.clear();
    kills.clear();
    loot.clear();
    coin.clear();
    exp.clear();
    levels.clear();
    who.clear();
    deaths.clear();
    zones.clear();
    aa.clear();
    pets.clear();
    states.clear();
    logins.clear();
}

// --- side resolution ------------------------------------------------------------------------

namespace {

// Player and pet names are a single capitalised word of letters. NPCs have articles, spaces,
// backticks ("Innoruuk`s Chosen") or lower-case first letters.
bool looksLikePlayer(std::string_view n) {
    if (n.empty() || !(n[0] >= 'A' && n[0] <= 'Z')) return false;
    for (char c : n)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) return false;
    return true;
}

}  // namespace

namespace {
bool isWarder(std::string_view n) { return n.size() > 10 && n.substr(n.size() - 8) == "s warder"; }
// "a rock golem", "Lord Nagafen": no summoned pet's or player's name.
bool isMobName(std::string_view n) { return !looksLikePlayer(n) && !isWarder(n); }
constexpr int64_t kCharmLasts = 22 * 60;  // the longest charm, a little over
constexpr int64_t kCharmLands = 10;       // from beginning to cast one to its landing
}  // namespace

bool isPetName(std::string_view n) {
    // A letter, then up to two syllables, then an ending.
    if (n.size() < 4 || n.size() > 9 || std::string_view("GJKLVXZ").find(n[0]) == std::string_view::npos) return false;
    static constexpr std::string_view kFirst[] = {"", "ab", "ar", "as", "eb", "en", "ib", "ob", "on"};
    static constexpr std::string_view kSecond[] = {"", "an", "ar", "ek", "ob"};
    static constexpr std::string_view kEnd[] = {"ab", "er", "n", "tik"};
    n.remove_prefix(1);
    for (auto a : kFirst) {
        if (n.substr(0, a.size()) != a) continue;
        const auto rest = n.substr(a.size());
        for (auto b : kSecond) {
            if ((a.empty() && b.empty()) || rest.substr(0, b.size()) != b) continue;
            for (auto c : kEnd)
                if (rest.substr(b.size()) == c) return true;
        }
    }
    return false;
}

std::string Tracker::ownerOf(std::string_view name) const {
    auto it = pets_.find(name);
    if (it == pets_.end()) return isCharmed(name) ? "You" : std::string{};  // (asked of our side's only)
    return it->second;
}

bool Tracker::isMyPet(std::string_view name) const {
    auto it = pets_.find(name);
    return it != pets_.end() && it->second == "You";
}

Tracker::Side Tracker::sideOf(std::string_view name) const {
    if (name.empty()) return Side::Unknown;
    if (name == "You") return Side::Friendly;
    if (pets_.contains(name) || group_.contains(name)) return Side::Friendly;
    if (knownMobs_.contains(mobKeyView(name, keyScratch_))) return Side::Mob;
    return looksLikePlayer(name) ? Side::Friendly : Side::Mob;
}

// Decide which of (a, b) is the NPC. Returns false when the line is not friendly-vs-NPC.
bool Tracker::resolveSides(std::string_view a, std::string_view b, bool& aIsMob) const {
    Side sa = sideOf(a), sb = sideOf(b);
    if (!charmed_.empty()) {
        const bool ca = isCharmed(a), cb = isCharmed(b);
        if (ca || cb) {
            if (ca && cb) aIsMob = false;                  // it and another of its kind: yours, hitting that
            else if (ca) aIsMob = sb == Side::Friendly;    // on you or a friend: the other one
            else aIsMob = sa != Side::Friendly;            // a mob on it: yours is hit; you on it: the other one
            return true;
        }
    }
    if (sa == Side::Friendly && sb == Side::Mob) {
        aIsMob = false;
        return true;
    }
    if (sa == Side::Mob && sb == Side::Friendly) {
        aIsMob = true;
        return true;
    }
    if (sa == Side::Friendly && sb == Side::Friendly) {
        // Both look like players: one of them is probably a single-word named NPC. Trust whoever
        // we know for certain is on our side.
        auto definite = [this](std::string_view n) { return n == "You" || pets_.contains(n) || group_.contains(n); };
        bool da = definite(a), db = definite(b);
        if (da && !db) {
            aIsMob = false;
            return true;
        }
        if (db && !da) {
            aIsMob = true;
            return true;
        }
    }
    return false;
}

// --- encounters -----------------------------------------------------------------------------

namespace {
// Per-second bucket for `ts` within an encounter, growing the series as the fight goes on.
void addAt(std::vector<int32_t>& tl, int64_t start, int64_t ts, int64_t amount) {
    int64_t i = ts - start;
    if (i < 0) i = 0;
    if (i > 6 * 3600) return;  // a six-hour "encounter" is a bug, not a fight
    if (static_cast<size_t>(i) >= tl.size()) tl.resize(static_cast<size_t>(i) + 1, 0);
    tl[static_cast<size_t>(i)] += static_cast<int32_t>(amount);
}
}  // namespace

Encounter& Tracker::ensureEncounter(int64_t ts) {
    if (!active_) {
        active_ = std::make_unique<Encounter>();
        active_->start = ts;
        active_->zone = session_.zone;
        active_->logStart = lineStart_;
        if (!session_.stance.empty()) active_->states.push_back({ts, false, session_.stance});
        if (!session_.invocation.empty()) active_->states.push_back({ts, true, session_.invocation});
        activeMobs_.clear();
    }
    lastActivity_ = std::max(lastActivity_, ts);
    active_->end = lastActivity_;
    active_->logEnd = std::max(active_->logEnd, lineEnd_);
    return *active_;
}

bool Tracker::justSlain(std::string_view mob, int64_t ts) const {
    if (slain_.empty()) return false;
    auto it = slain_.find(mobKeyView(mob, keyScratch_));
    return it != slain_.end() && ts >= it->second && ts - it->second <= kKillGrace;
}

void Tracker::touchMob(std::string_view mob, int64_t ts, int64_t dmg) {
    std::string key = mobKey(mob);
    if (!justSlain(key, ts)) activeMobs_[key] = ts;  // a dead mob's last line doesn't hold the fight open
    auto& targets = active_->targets;
    auto it = std::find_if(targets.begin(), targets.end(), [&](const TargetStat& t) { return t.name == key; });
    if (it == targets.end()) {
        targets.push_back(TargetStat{key, 0, false});
        it = targets.end() - 1;
    }
    it->damage += dmg;
}

void Tracker::closeEncounter() {
    if (!active_) return;
    active_->end = std::max(active_->start, lastActivity_);
    if ((active_->totalDealt > 0 || active_->totalTaken > 0) && active_->yours()) {
        EncounterPtr done(active_.release());
        recent_.push_front(done);
        while (recent_.size() > cfg_.recentLimit) recent_.pop_back();
        pending_.encounters.push_back(std::move(done));
    }
    active_.reset();
    activeMobs_.clear();
}

void Tracker::flush() { closeEncounter(); }

void Tracker::tick(int64_t now) {
    if (active_ && now - lastActivity_ > cfg_.encounterTimeout) closeEncounter();
}

void Tracker::onDamage(const Event& ev) {
    if (ev.target == "You" && ev.amount > 0 && ev.actor != "You") {
        std::string skill(ev.skill.empty() ? std::string_view(dmgTypeName(ev.dtype)) : ev.skill);
        if (ev.dtype == DmgType::Melee) skill = "Melee";
        else if (ev.dtype == DmgType::DS) skill = "Damage shield";
        incoming_.push_back({ev.ts, ev.actor.empty() ? std::string("Unknown") : mobKey(ev.actor), std::move(skill), ev.amount});
        while (!incoming_.empty() && incoming_.front().ts < ev.ts - kDeathWindow) incoming_.pop_front();
    }
    notePet(ev.actor, ev.ts);
    notePet(ev.target, ev.ts);
    std::string_view attacker = ev.actor.empty() ? std::string_view("Unknown") : ev.actor;
    bool attackerIsMob = false;
    if (ev.actor.empty()) {
        // Caster not named (ground AE, some DoTs): attribute by the victim's side.
        Side victimSide = sideOf(ev.target);
        if (victimSide == Side::Unknown) return;
        attackerIsMob = (victimSide == Side::Friendly);
        // A DoT still ticking on you or your pet after its caster died names no one: it can add to
        // a fight but not start one.
        if (attackerIsMob && !active_) return;
    } else if (!resolveSides(ev.actor, ev.target, attackerIsMob)) {
        return;
    }

    if (!active_ && justSlain(attackerIsMob ? attacker : ev.target, ev.ts)) return;

    if (!attackerIsMob) attacker = ours(attacker);
    const std::string_view victim = attackerIsMob ? ours(ev.target) : ev.target;

    std::string_view skill = ev.skill;
    if (ev.dtype == DmgType::DS) skill = "Damage Shield";
    else if (skill.empty()) skill = dmgTypeName(ev.dtype);

    Encounter& e = ensureEncounter(ev.ts);
    if (!attackerIsMob) {
        auto it = e.dealt.find(attacker);
        if (it == e.dealt.end()) {
            it = e.dealt.emplace(std::string(attacker), ActorStat{}).first;
            it->second.name = std::string(attacker);
            it->second.owner = ownerOf(attacker);
        }
        it->second.add(skill, ev.amount, ev.crit, ev.ts, e.start);
        if (ev.dtype == DmgType::Melee) ++it->second.meleeHits;
        e.totalDealt += ev.amount;
        touchMob(ev.target, ev.ts, ev.amount);
        if (attacker == "You" && ev.dtype == DmgType::Spell) noteSpellLanding(ev.skill, ev.ts, ev.amount, 0);
        if (attacker == "You" || it->second.owner == "You" || isMyPet(attacker)) {
            session_.damageDealt += ev.amount;
            addAt(e.tlYou, e.start, ev.ts, ev.amount);
        } else {
            addAt(e.tlGroup, e.start, ev.ts, ev.amount);
            if (!summons_.empty()) claimSummoned(ev.ts);
        }
    } else {
        const std::string_view source = mobKeyView(attacker, keyScratch_);
        auto it = e.taken.find(victim);
        if (it == e.taken.end()) {
            it = e.taken.emplace(std::string(victim), ActorStat{}).first;
            it->second.name = std::string(victim);
            it->second.owner = ownerOf(victim);
        }
        it->second.add(source, ev.amount, ev.crit, ev.ts, e.start);
        e.totalTaken += ev.amount;
        if (ev.target == "You") addAt(e.tlTaken, e.start, ev.ts, ev.amount);
        if (!ev.actor.empty()) touchMob(attacker, ev.ts, 0);
    }
}

void Tracker::onMiss(const Event& ev) {
    notePet(ev.actor, ev.ts);
    notePet(ev.target, ev.ts);
    bool attackerIsMob = false;
    if (!resolveSides(ev.actor, ev.target, attackerIsMob)) return;
    if (!active_ && justSlain(attackerIsMob ? ev.actor : ev.target, ev.ts)) return;
    Encounter& e = ensureEncounter(ev.ts);
    if (!attackerIsMob) {
        const std::string_view who = ours(ev.actor);
        auto it = e.dealt.find(who);
        if (it == e.dealt.end()) {
            it = e.dealt.emplace(std::string(who), ActorStat{}).first;
            it->second.name = std::string(who);
            it->second.owner = ownerOf(who);
            it->second.first = ev.ts;
        }
        ++it->second.misses;
        touchMob(ev.target, ev.ts, 0);
    } else {
        const std::string_view who = ours(ev.target);
        auto it = e.taken.find(who);
        if (it == e.taken.end()) {
            it = e.taken.emplace(std::string(who), ActorStat{}).first;
            it->second.name = std::string(who);
            it->second.owner = ownerOf(who);
            it->second.first = ev.ts;
        }
        ++it->second.misses;
        touchMob(ev.actor, ev.ts, 0);
    }
}

void Tracker::onHeal(const Event& ev) {
    if (!active_ || ev.amount <= 0) return;
    lastActivity_ = std::max(lastActivity_, ev.ts);
    active_->logEnd = std::max(active_->logEnd, lineEnd_);
    // A mob healing itself or another mob isn't your side's healing.
    const bool toCharmed = isCharmed(ev.target) && (ev.actor == "You" || isMyPet(ev.actor));  // yours, healed by you
    if (!toCharmed && (sideOf(ev.actor) == Side::Mob || sideOf(ev.target) == Side::Mob)) {
        active_->enemyHealed += ev.amount;
        return;
    }
    std::string_view spell = ev.skill.empty() ? std::string_view("Heal") : ev.skill;
    if (ev.actor == "You" && !ev.skill.empty() && !ev.flag) noteSpellLanding(ev.skill, ev.ts, 0, ev.amount);  // not HoT ticks
    auto it = active_->heals.find(ev.actor);
    if (it == active_->heals.end()) {
        it = active_->heals.emplace(std::string(ev.actor), ActorStat{}).first;
        it->second.name = std::string(ev.actor);
        it->second.owner = ownerOf(ev.actor);
    }
    it->second.add(spell, ev.amount, ev.crit, ev.ts, active_->start);
    active_->totalHealed += ev.amount;
}

void Tracker::onResist(const Event& ev) {
    if (charmCast_ && ev.actor == "You" && spellKey(ev.skill) == charmSpell_) charmCast_ = 0;
    bool casterIsMob = false;
    if (!resolveSides(ev.actor, ev.target, casterIsMob)) return;
    if (!active_ && justSlain(casterIsMob ? ev.actor : ev.target, ev.ts)) return;
    Encounter& e = ensureEncounter(ev.ts);
    auto& side = casterIsMob ? e.taken : e.dealt;
    std::string_view who = ours(casterIsMob ? ev.target : ev.actor);  // our side's actor either way
    auto it = side.find(who);
    if (it == side.end()) {
        it = side.emplace(std::string(who), ActorStat{}).first;
        it->second.name = std::string(who);
        it->second.owner = ownerOf(who);
        it->second.first = ev.ts;
    }
    ++it->second.resists;
    if (!casterIsMob) {
        touchMob(ev.target, ev.ts, 0);
        const std::string_view key = mobKeyView(ev.target, keyScratch_);
        for (auto& t : e.targets)
            if (t.name == key) ++t.resists;
    } else {
        touchMob(ev.actor, ev.ts, 0);
    }
}

void Tracker::noteSpellLanding(std::string_view spell, int64_t ts, int64_t damage, int64_t healing) {
    if (!active_) return;
    const std::string key = spellKey(spell);
    auto cast = lastCast_.find(key);
    if (cast != lastCast_.end() && ts - cast->second <= kCastWindow && ts >= cast->second) return;  // your own cast
    auto it = active_->procs.find(key);
    if (it == active_->procs.end()) it = active_->procs.emplace(key, ProcStat{}).first;
    ProcStat& p = it->second;
    if (spell.size() > p.name.size()) p.name = std::string(spell);  // "Vampiric Embrace V" over "Vampiric Embrace"
    if (p.lastFiring != ts) {  // a lifetap prints damage and heal in the same second: one firing
        ++p.count;
        p.lastFiring = ts;
    }
    p.damage += damage;
    p.healing += healing;
}

void Tracker::onState(const Event& ev) {
    const bool invocation = ev.kind == Kind::Invocation;
    std::string& current = invocation ? session_.invocation : session_.stance;
    current = std::string(ev.skill);
    pending_.states.push_back({ev.ts, invocation, current});
    if (active_) active_->states.push_back({ev.ts, invocation, current});
}

void Tracker::onKill(const Event& ev) {
    std::string victim = mobKey(ev.target);
    std::string killer(ev.actor);
    const bool byCharmed = isCharmed(killer) && sideOf(victim) == Side::Mob;
    bool byUs = killer == "You" || isMyPet(killer) || byCharmed;
    // One of the charmed mob's kind: killed by your side, that was another; by a mob, it was yours.
    if (isCharmed(victim) && !byUs && sideOf(killer) != Side::Friendly) charmEnds();
    if (!killer.empty() && sideOf(killer) == Side::Friendly && victim != "You") knownMobs_.insert(victim);
    if (byUs) ++session_.kills;
    pending_.kills.push_back({ev.ts, session_.zone, victim, killer, byUs});
    for (auto it = slain_.begin(); it != slain_.end();)
        it = ev.ts - it->second > kKillGrace ? slain_.erase(it) : std::next(it);
    if (victim != "You") slain_[victim] = ev.ts;

    if (active_) {
        auto mob = activeMobs_.find(victim);
        if (mob != activeMobs_.end()) {
            activeMobs_.erase(mob);
            for (auto& t : active_->targets)
                if (t.name == victim) t.killed = true;
            lastActivity_ = std::max(lastActivity_, ev.ts);
            active_->logEnd = std::max(active_->logEnd, lineEnd_);
            if (activeMobs_.empty()) closeEncounter();
        }
    }
}

void Tracker::onDeath(const Event& ev) {
    ++session_.deaths;
    charmEnds();
    Pending::Death d;
    d.ts = ev.ts;
    d.zone = session_.zone;
    d.killer = ev.actor.empty() ? std::string() : mobKey(ev.actor);
    std::map<std::string, int64_t> bySource, bySkill;
    for (const Hit& h : incoming_) {
        if (h.ts < ev.ts - kDeathWindow) continue;
        d.recentDamage += h.amount;
        bySource[h.source] += h.amount;
        bySkill[h.skill] += h.amount;
    }
    auto sorted = [](const std::map<std::string, int64_t>& m) {
        std::vector<Pending::Named> v;
        for (const auto& [k, a] : m) v.push_back({k, a});
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.amount > b.amount; });
        return v;
    };
    d.bySource = sorted(bySource);
    d.bySkill = sorted(bySkill);
    if (d.killer.empty() && !d.bySource.empty()) d.killer = d.bySource.front().name;
    incoming_.clear();
    pending_.deaths.push_back(std::move(d));
}

const Tracker::Con* Tracker::considerOf(std::string_view mob) const {
    auto it = considers_.find(mobKeyView(mob, keyScratch_));
    return it == considers_.end() ? nullptr : &it->second;
}

// --- fold -----------------------------------------------------------------------------------

void Tracker::learnPet(const std::string& pet, const std::string& owner, int64_t ts) {
    auto it = pets_.find(pet);
    if (it != pets_.end() && it->second == owner) return;
    pets_[pet] = owner;
    pending_.pets.push_back({ts, pet, owner});
    if (owner == "You" && !summons_.empty()) summons_.erase(summons_.begin());  // what that summon brought
    // Learned mid-fight: what it's done in this one is its owner's too.
    if (!active_) return;
    if (auto d = active_->dealt.find(pet); d != active_->dealt.end() && d->second.owner.empty()) {
        d->second.owner = owner;
        if (owner == "You") {  // counted as the group's until now
            Encounter& e = *active_;
            session_.damageDealt += d->second.total;
            const auto& tl = d->second.tl;
            if (e.tlYou.size() < tl.size()) e.tlYou.resize(tl.size(), 0);
            for (size_t i = 0; i < tl.size(); ++i) {
                e.tlYou[i] += tl[i];
                if (i < e.tlGroup.size()) e.tlGroup[i] = std::max(0, e.tlGroup[i] - tl[i]);
            }
        }
    }
    if (auto t = active_->taken.find(pet); t != active_->taken.end() && t->second.owner.empty()) t->second.owner = owner;
}

namespace {
constexpr int64_t kSummonFor = 15 * 60;  // a summon's pet not seen fighting by then: it isn't waited for
constexpr int64_t kNameAgain = 30 * 60;  // a pet's name not seen for this long may be a new pet's
constexpr size_t kMaxPets = 3;           // out at once (the Summoner Arte, three pet classes)
constexpr int kPetSwings = 3;            // swings at your mob before a pet is taken for yours
}  // namespace

void Tracker::charm(std::string_view mob, int64_t ts) {
    charmed_ = mobKey(mob);
    charmSeen_ = ts;
    charmCast_ = 0;
    activeMobs_.erase(charmed_);  // not one you're fighting now (another of its kind says so itself)
}

void Tracker::petSaid(std::string_view name, int64_t ts) {
    const bool summoned = isPetName(name) || isWarder(name) || pets_.contains(name);
    if (!summoned && (isMobName(name) || isCharmed(name) || (charmCast_ && ts - charmCast_ <= 60))) charm(name, ts);
    else learnPet(std::string(name), "You", ts);
}

bool Tracker::aloneWith(std::string_view mob) const {
    if (!active_ || !group_.empty() || !active_->yours() || !activeMobs_.contains(mobKeyView(mob, keyScratch_))) return false;
    for (const auto* side : {&active_->dealt, &active_->taken, &active_->heals})
        for (const auto& [name, a] : *side)
            if (name != "You" && name != "Unknown" && a.owner != "You" && !isMyPet(name)) return false;
    return true;
}

// `name` did something: a warder says whose it is; a generated pet name is remembered.
void Tracker::notePet(std::string_view name, int64_t ts) {
    constexpr std::string_view kWarder = "s warder";  // "Brannock`s warder"
    if (name.size() > kWarder.size() + 1 && name.substr(name.size() - kWarder.size()) == kWarder) {
        const char mark = name[name.size() - kWarder.size() - 1];
        const std::string_view owner = name.substr(0, name.size() - kWarder.size() - 1);
        if ((mark != '`' && mark != '\'') || pets_.contains(name) || !looksLikePlayer(owner) || sideOf(owner) == Side::Mob) return;
        learnPet(std::string(name), owner == character_ || owner == "You" ? "You" : std::string(owner), ts);
        return;
    }
    if (!isPetName(name)) return;
    auto it = petNames_.find(name);
    if (it == petNames_.end()) it = petNames_.emplace(std::string(name), Seen{}).first;
    if (!it->second.first || ts - it->second.last > kNameAgain) it->second.first = ts;
    it->second.last = ts;
}

// The pets of your summons, by their fighting beside you. Only when nobody else is in the fight, nor
// in your group: with others there a new pet may well be theirs (your next pet spell tells).
void Tracker::claimSummoned(int64_t ts) {
    while (!summons_.empty() && ts - summons_.front() > kSummonFor) summons_.erase(summons_.begin());
    if (summons_.empty() || !active_ || !group_.empty() || !active_->yours()) return;
    std::vector<std::string> ready;
    size_t fresh = 0;
    for (const auto* side : {&active_->dealt, &active_->taken})
        for (const auto& [name, a] : *side) {
            if (name == "You" || name == "Unknown" || a.owner == "You" || isMyPet(name)) continue;
            if (side == &active_->taken && active_->dealt.count(name)) continue;  // looked at already
            auto seen = petNames_.find(name);
            if (notMine_.contains(name) || pets_.contains(name) || !isPetName(name)) return;       // someone else's here
            if (seen != petNames_.end() && seen->second.first < summons_.front()) return;  // here before you summoned
            ++fresh;
            if (side == &active_->dealt && a.meleeHits + a.misses >= kPetSwings) ready.push_back(name);
        }
    if (fresh > summons_.size()) return;  // more new pets than you summoned: whose is whose?
    for (const auto& name : ready) learnPet(name, "You", ts);
}

// Yours to an NPC: a hail names it, anything else goes to the one you've targeted. An NPC's, during a
// hand-in: it kept what you gave it, or "I have no need for this, Brannock. You can have it back."
void Tracker::onSay(const Event& ev) {
    if (ev.actor == "You") {
        std::string_view said = trim(ev.skill);
        if (istartsWith(said, "hail,") || istartsWith(said, "hail ")) {
            const std::string_view who = trim(said.substr(5));
            if (!who.empty()) pending_.deeds.push_back({ev.ts, "hail", std::string(who), {}, 1});
        } else if (!npcTarget_.empty() && !said.empty()) {
            pending_.deeds.push_back({ev.ts, "say", npcTarget_, std::string(said), 1});
        }
        return;
    }
    if (offers_.empty() || !ieq(trim(ev.actor), offers_.front().npc)) return;
    if (endsWith(ev.skill, "You can have it back.")) handIn(false);
    else offerAnswered_ = ev.ts;
}

void Tracker::handIn(bool kept) {
    if (kept)
        for (auto& o : offers_) pending_.deeds.push_back(std::move(o));
    offers_.clear();
    offerAnswered_ = 0;
}

void Tracker::apply(const Event& ev) {
    if (ev.ts == 0) return;
    // Answered, and no word of the trade since: it kept them. Never answered: nothing came of it.
    if (!offers_.empty()) {
        if (offerAnswered_ && ev.ts - offerAnswered_ > 5) handIn(true);
        else if (!offerAnswered_ && ev.ts - offers_.back().ts > 180) handIn(false);
    }
    if (active_ && ev.ts - lastActivity_ > cfg_.encounterTimeout) closeEncounter();
    if (!charmed_.empty() && ev.ts - charmSeen_ > kCharmLasts) charmEnds();
    session_.lastTs = ev.ts;
    if (session_.start == 0) session_.start = ev.ts;

    switch (ev.kind) {
        case Kind::Damage: onDamage(ev); break;
        case Kind::Miss: onMiss(ev); break;
        case Kind::Heal: onHeal(ev); break;
        case Kind::Resist: onResist(ev); break;
        case Kind::Stance:
        case Kind::Invocation: onState(ev); break;
        case Kind::CastBegin:
            if (ev.actor == "You") lastCast_[spellKey(ev.skill)] = ev.ts;
            if (ev.actor == "You" && ev.flag) lastPetCast_ = ev.ts, lastPetSpell_ = spellKey(ev.skill);  // a spell only for your pet
            if (ev.actor == "You" && ev.extra == "summon") {
                if (summons_.size() >= kMaxPets) summons_.erase(summons_.begin());
                summons_.push_back(ev.ts);
            }
            if (ev.actor == "You") {
                charmCast_ = ev.extra == "charm" ? ev.ts : 0;
                if (charmCast_) charmSpell_ = spellKey(ev.skill);
            } else {
                notePet(ev.actor, ev.ts);
            }
            break;
        case Kind::SpellEmote:
            // A pet-only spell's landing ("Jober's eyes gleam with madness.") just after you cast
            // one: that's your pet - one that never said "My leader is" (nor "Attacking ... Master").
            // A line other spells say too ("Gabtik goes berserk.") counts if it's the one you cast and
            // that's a pet's name. A buff on all your pets says it for each.
            if (!ev.target.empty() && ev.target != "You" && lastPetCast_ > 0 && ev.ts >= lastPetCast_ &&
                ev.ts - lastPetCast_ <= 10 &&
                (ev.flag || (isPetName(ev.target) && ev.extra.find("|" + lastPetSpell_ + "|") != std::string_view::npos)))
                petSaid(ev.target, ev.ts);
            // A charm landing names no caster. It's yours just after you cast one; or, without a cast
            // (a weapon's proc), when it's a mob you're fighting and there's nobody else it could be.
            else if (!ev.target.empty() && ev.target != "You") {
                const bool cast = charmCast_ && ev.ts - charmCast_ <= kCharmLands &&
                                  ev.extra.find("|" + charmSpell_ + "|") != std::string_view::npos;
                constexpr std::string_view kSays = " has been charmed.";
                const bool proc = ev.text.size() > kSays.size() && ev.text.substr(ev.text.size() - kSays.size()) == kSays;
                if (cast || (proc && aloneWith(ev.target))) charm(ev.target, ev.ts);
            }
            break;
        case Kind::BuffFade:  // "Your Allure spell has worn off of a rock golem."
            if (ev.flag && ev.actor == "You" && (ev.target.empty() || isCharmed(ev.target))) charmEnds();
            break;
        case Kind::CastFizzle:
        case Kind::CastInterrupt:
            if (ev.actor == "You") lastCast_.erase(spellKey(ev.skill));  // nothing will land from it
            if (ev.actor == "You" && !summons_.empty() && ev.ts - summons_.back() <= 20) summons_.pop_back();
            if (ev.actor == "You") charmCast_ = 0;
            break;
        case Kind::ItemProc:
            if (active_) {
                const std::string key = procKey(ev.skill, true);
                auto it = active_->procs.find(key);
                if (it == active_->procs.end()) it = active_->procs.emplace(key, ProcStat{}).first;
                it->second.item = true;
                it->second.name = std::string(ev.skill);
                ++it->second.count;  // each item line is its own firing
                it->second.lastFiring = ev.ts;
                lastActivity_ = std::max(lastActivity_, ev.ts);
            }
            break;
        case Kind::Kill: onKill(ev); break;
        case Kind::Death: onDeath(ev); break;
        case Kind::Consider: {
            Con& c = considers_[mobKey(ev.actor)];
            c.level = static_cast<int>(ev.amount);
            c.desc = std::string(ev.extra);
            c.ts = ev.ts;
            lastCon_.assign(ev.actor);
            break;
        }
        case Kind::Zone:
            closeEncounter();
            charmEnds();  // it doesn't come along
            session_.zone = std::string(ev.target);
            pending_.zones.push_back({ev.ts, session_.zone});
            break;
        case Kind::Exp:
            session_.xpPct += ev.pct;
            ++session_.xpTicks;
            pending_.exp.push_back({ev.ts, session_.zone, ev.pct, ev.flag, ev.extra == "bonus"});
            break;
        case Kind::System:
            if (ev.extra == "who" && ev.actor == "You")
                pending_.who.push_back({ev.ts, static_cast<int>(ev.amount), std::string(ev.skill), std::string(ev.mods),
                                        std::string(ev.target)});
            break;
        case Kind::Level:
            if (session_.level && ev.amount > session_.level) ++session_.levelsGained;
            session_.level = static_cast<int>(ev.amount);
            pending_.levels.push_back({ev.ts, session_.level});
            break;
        case Kind::AAGain:
            session_.aaGained += static_cast<int>(ev.amount);
            session_.aaTotal = static_cast<int>(ev.amount2);
            pending_.aa.push_back({ev.ts, static_cast<int>(ev.amount), static_cast<int>(ev.amount2)});
            break;
        case Kind::AASpend:
            pending_.aaSpends.push_back({ev.ts, std::string(ev.skill), static_cast<int>(ev.amount),
                                         static_cast<int>(std::max<int64_t>(0, ev.amount2))});
            break;
        case Kind::InstanceMade:
            pending_.instances.push_back({ev.ts, std::string(ev.target)});
            break;
        case Kind::CrawlDone:
            pending_.crawls.push_back({ev.ts, session_.zone});
            break;
        case Kind::Location:
            session_.loc = {ev.ts, session_.zone, ev.x, ev.y, ev.z};
            pending_.locs.push_back({ev.ts, session_.zone, ev.x, ev.y, ev.z});
            break;
        case Kind::Loot:
            session_.lootItems += static_cast<int>(ev.amount);
            pending_.loot.push_back({ev.ts, session_.zone, std::string(ev.skill), mobKey(ev.target),
                                     std::string(ev.extra), ev.amount, std::string(ev.mods)});
            if (ev.extra == "sold" && ev.amount2 > 0) {  // looted and sold on the spot: that's coin too
                session_.copper += ev.amount2;
                pending_.coin.push_back({ev.ts, session_.zone, "sold", ev.amount2});
            }
            break;
        case Kind::Task:
            pending_.tasks.push_back({ev.ts, std::string(ev.skill), std::string(ev.extra)});
            break;
        case Kind::Target: npcTarget_ = ev.extra == "PC" ? std::string() : std::string(ev.target); break;
        case Kind::Offer:
            if (!offers_.empty() && (offerAnswered_ || !ieq(offers_.front().npc, ev.target))) handIn(offerAnswered_ != 0);
            offers_.push_back({ev.ts, "give", std::string(ev.target), std::string(ev.skill), ev.amount});
            break;
        case Kind::Trade: handIn(ev.extra == "done"); break;
        case Kind::Sale:
            pending_.sales.push_back({ev.ts, std::string(ev.skill), ev.amount, ev.amount2, std::string(ev.target)});
            break;
        case Kind::Faction:
            pending_.factions.push_back({ev.ts, session_.zone, std::string(ev.target), ev.amount,
                                         ev.extra == "max" ? 1 : ev.extra == "min" ? -1 : 0});
            break;
        case Kind::Coin:
            session_.copper += ev.amount;
            pending_.coin.push_back({ev.ts, session_.zone, std::string(ev.extra), ev.amount});
            break;
        case Kind::PetOwner:
            if (ev.target == "You") petSaid(ev.actor, ev.ts);
            else if (!isMobName(ev.actor)) learnPet(std::string(ev.actor), std::string(ev.target), ev.ts);  // (not someone's charmed mob)
            break;
        case Kind::GroupJoin: group_.insert(std::string(ev.actor)); break;
        case Kind::GroupLeave:
            if (ev.actor == "You") group_.clear();
            else group_.erase(std::string(ev.actor));
            break;
        case Kind::Chat:
            if (ev.extra == "say") onSay(ev);
            if (ev.extra == "group" && ev.actor != "You") group_.insert(std::string(ev.actor));
            if (ev.skill == "As you wish, oh great one." && isCharmed(ev.actor)) charmEnds();  // sent away
            break;
        case Kind::Login: {
            closeEncounter();
            charmEnds();
            std::string zone = session_.zone;
            int level = session_.level, aaTotal = session_.aaTotal;
            std::string stance = session_.stance, invocation = session_.invocation;
            session_ = SessionStats{};
            session_.start = ev.ts;
            session_.lastTs = ev.ts;
            session_.zone = zone;
            session_.level = level;
            session_.aaTotal = aaTotal;
            session_.stance = stance;
            session_.invocation = invocation;
            pending_.logins.push_back(ev.ts);
            break;
        }
        default: break;
    }
}

void Tracker::setPet(const std::string& pet, const std::string& owner, int64_t ts) {
    if (isMobName(pet)) {  // a mob you've charmed, or not
        if (owner == "You") charm(pet, std::max(ts, session_.lastTs));
        else if (isCharmed(pet)) charmEnds();
        if (pets_.erase(pet)) pending_.pets.push_back({ts, pet, ""});
        return;
    }
    if (owner.empty()) pets_.erase(pet), notMine_.insert(pet);
    else pets_[pet] = owner, notMine_.erase(pet);
    pending_.pets.push_back({ts, pet, owner});
}

void Tracker::finishRecovery(SessionStats saved) {
    // Only the encounter was missing from the checkpoint. Everything else in this range
    // (including kills while other mobs were still up) is already in the saved totals and rows.
    saved.damageDealt = session_.damageDealt;
    saved.lastTs = session_.lastTs;
    if (!saved.start) saved.start = session_.start;
    session_ = std::move(saved);
    auto fights = std::move(pending_.encounters);
    pending_.clear();
    pending_.encounters = std::move(fights);
}

void Tracker::seed(SessionStats s, std::vector<EncounterPtr> recentNewestFirst,
                   std::vector<std::pair<std::string, std::string>> pets) {
    session_ = std::move(s);
    recent_.clear();
    for (auto& e : recentNewestFirst)
        if (e && e->yours()) recent_.push_back(std::move(e));  // saved before others' fights were left out
    for (auto& [pet, owner] : pets)
        if (!isMobName(pet)) pets_[pet] = owner;  // (older versions kept a charmed mob's name for good)
}

}  // namespace eqb
