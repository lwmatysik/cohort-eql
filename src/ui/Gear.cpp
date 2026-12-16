#include "ui/Gear.h"

#include "core/SpellChoice.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

#include <algorithm>
#include <set>
#include <ctime>
#include <map>

#include "core/Exalt.h"
#include "core/Knowledge.h"
#include "core/Respawn.h"
#include "core/Text.h"
#include "ui/Exports.h"
#include "ui/Util.h"

namespace eqb::ui {

namespace {
QString charKey(const std::string& character, const char* what) {
    return QString("Kits/%1/%2").arg(U(character.empty() ? std::string("_") : character), what);
}
}  // namespace

Gear::Gear(Store& db, QObject* parent) : QObject(parent), db_(db) {}

std::string Gear::key(std::string_view itemName) {
    // "Diamondine Earring (Exaltation)" is that earring's exaltation: same item name underneath.
    if (endsWith(itemName, " (Exaltation)")) itemName.remove_suffix(13);
    std::string k = Knowledge::keyOf(itemName);
    std::replace(k.begin(), k.end(), '`', '\'');
    return k;
}

void Gear::update(const Snapshot& s, bool dbChanged) {
    if (s.status.logId != logId_ || s.status.character != character_) {
        logId_ = s.status.logId;
        character_ = s.status.character;
        learnedStale_ = true;
        logPath_ = s.status.path;
        server_ = s.status.server;
        // Never use the previous character's exports, even if the new files can't be read.
        clearInventory();
        books_.clear();
        spellbook_.clear();
        bookByClass_.clear();
        exports_ = s.status.exports;
        invChecked_ = 0;
        reloadInventory();
        loadCharacter();
        return;
    }
    if (s.status.exports != exports_) {  // the game just wrote an /outputfile: look now, not in up to 10 s
        exports_ = s.status.exports;
        invChecked_ = 0;
    }
    const bool inv = reloadInventory();
    if (inv && !roleChosen_)
        if (std::string fit = closestRole(); !fit.empty()) role_ = fit;
    if (dbChanged) learnedStale_ = true;  // new kills, perhaps
    if (s.status.offset < lastOffset_) learnedLog_ = 0;  // read again from the start: learn it all again
    lastOffset_ = s.status.offset;
    bool moved = inv;
    if (dbChanged) {
        const int64_t whoWas = whoTs_;
        readWho();
        moved = moved || whoTs_ != whoWas;
    }
    // What you own, again only when there's new loot (or a new inventory): every save while you
    // fight would otherwise re-read all of it, and wake every page that shows it.
    if (dbChanged || inv) {
        const int64_t mark = db_.lootMark();
        if (inv || mark != lootMark_) {
            lootMark_ = mark;
            reloadOwned();
            moved = true;
        }
    }
    if (moved) emit changed();
}

// "/outputfile spellbook" writes <Character>_<server>-<CLASS>-Spellbook.txt beside the inventory
// file, one per class you've exported it as (older games: <Character>_<server>-Spellbook.txt). The
// spells you own are all of them together.
void Gear::reloadSpellbook() {
    const QDir game = QFileInfo(U(logPath_)).absoluteDir().filePath("..");
    std::map<std::string, std::pair<std::string, int64_t>> found;  // class code ("" if none) -> file, time
    // By name when the server's known (one per class; the game folder is too big to list often).
    QFileInfoList files;
    if (!server_.empty()) {
        const QString base = U(character_) + "_" + U(server_);
        QStringList names{base + "-Spellbook.txt", U(character_) + "-Spellbook.txt"};
        for (const auto& c : kits::classes()) names << base + "-" + QString::fromLatin1(c.code) + "-Spellbook.txt";
        for (const QString& n : names)
            if (const QFileInfo f(game.filePath(n)); f.isFile()) files << f;
    } else {
        files = game.entryInfoList({U(character_) + "_*-Spellbook.txt", U(character_) + "-Spellbook.txt"}, QDir::Files);
    }
    for (const QFileInfo& f : files) {
        // The class code: what sits between the server and "-Spellbook" ("..._freeport-SHD-Spellbook.txt").
        QString base = f.fileName();
        base.chop(static_cast<int>(QStringLiteral("-Spellbook.txt").size()));
        const qsizetype dash = base.lastIndexOf('-');
        const std::string code = dash > 0 ? S(base.mid(dash + 1)) : std::string();
        const int64_t t = f.lastModified().toSecsSinceEpoch();
        auto& slot = found[code];
        if (slot.first.empty() || t > slot.second) slot = {S(f.absoluteFilePath()), t};
    }
    if (found == books_) return;
    books_ = std::move(found);
    spellbook_.clear();
    bookByClass_.clear();
    for (const auto& [code, file] : books_) {
        QFile in(U(file.first));
        if (!in.open(QIODevice::ReadOnly)) continue;
        const QByteArray bytes = in.readAll();
        for (auto& [level, name] : parseSpellbook(std::string_view(bytes.constData(), static_cast<size_t>(bytes.size())))) {
            bookByClass_[code].insert(name);
            spellbook_.insert(std::move(name));
        }
    }
}

bool Gear::inTrioSpellbook(const std::string& spell) const {
    for (const std::string& code : trio_)
        if (auto it = bookByClass_.find(code); it != bookByClass_.end() && it->second.count(spell)) return true;
    return false;
}

void Gear::clearInventory() {
    invPath_.clear();
    invTime_ = 0;
    inventory_.clear();
    held_.clear();
    heldByKey_.clear();
    wornBySlot_.clear();
    exaltStore_.clear();
    effectsStale_ = true;
}

// "/outputfile inventory" writes <Character>_<server>-Inventory.txt into the game folder (the
// Logs folder's parent): tab-separated Location, Name, ID, Count, Slots. Looked for every 10 s.
bool Gear::reloadInventory() {
    const int64_t now = static_cast<int64_t>(std::time(nullptr));
    if (logPath_.empty() || character_.empty() || now - invChecked_ < 10) return false;
    invChecked_ = now;
    reloadSpellbook();
    const QDir game = QFileInfo(U(logPath_)).absoluteDir().filePath("..");
    const ExportFile found = findExport(logPath_, character_, server_, "Inventory");  // by name when it can
    const QFileInfo best = found.path.isEmpty() ? QFileInfo() : QFileInfo(found.path);
    if (!best.exists()) {
        const bool had = !inventory_.empty();
        clearInventory();
        return had;
    }
    const int64_t t = best.lastModified().toSecsSinceEpoch();
    if (S(best.absoluteFilePath()) == invPath_ && t == invTime_) return false;
    QFile file(best.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    clearInventory();
    // Worn slots in the dump's names, to the kit's; paired slots fill 1 then 2 in file order.
    static const std::unordered_map<std::string, std::vector<std::string>> kWorn = {
        {"Head", {"HEAD"}},   {"Face", {"FACE"}},       {"Ear", {"EAR1", "EAR2"}},   {"Neck", {"NECK"}},
        {"Shoulders", {"SHOULDERS"}}, {"Arms", {"ARMS"}}, {"Back", {"BACK"}},       {"Wrist", {"WRIST1", "WRIST2"}},
        {"Range", {"RANGE"}}, {"Hands", {"HANDS"}},     {"Primary", {"PRIMARY"}}, {"Secondary", {"SECONDARY"}},
        {"Fingers", {"FINGER1", "FINGER2"}}, {"Chest", {"CHEST"}}, {"Legs", {"LEGS"}}, {"Feet", {"FEET"}},
        {"Waist", {"WAIST"}}, {"Any Slot", {"ANY1", "ANY2"}}};
    std::unordered_map<std::string, int> used;              // worn location -> how many seen
    std::unordered_map<std::string, size_t> lastAt;         // worn location -> its latest item in held_
    bool keyRing = false;
    while (!file.atEnd()) {
        const QStringList cols = QString::fromUtf8(file.readLine()).trimmed().split('\t');
        if (cols.size() < 2) continue;
        const std::string loc = S(cols[0].trimmed()), name = S(cols[1].trimmed());
        if (loc == "Location") continue;
        if (loc == "KeyRing") {  // the second table: Inventory > Storage (Equipment, Exaltation...)
            keyRing = true;
            continue;
        }
        if (name.empty() || name == "Empty") continue;
        Held h;
        h.name = name;
        Knowledge::keyOf(name, &h.tier);
        const size_t dash = loc.find("-Slot");
        const std::string base = loc.substr(0, dash);
        if (keyRing) {
            // Storage > Equipment: gear you can take out (loadouts park it there too). Storage >
            // Exaltation ("Augmentation" here) holds exaltations, not gear to wear.
            if (base == "Augmentation") exaltStore_.push_back(name);
            if (base != "Equipment") continue;
            h.where = "equipment storage";
        } else if (dash != std::string::npos && kWorn.count(base)) {
            // Socketed into the worn item at that location: an exaltation.
            if (auto it = lastAt.find(base); it != lastAt.end()) held_[it->second].exalts.push_back(name);
            continue;
        } else if (auto w = kWorn.find(base); w != kWorn.end()) {
            const int n = used[base]++;
            if (n < static_cast<int>(w->second.size())) h.slot = w->second[static_cast<size_t>(n)];
            h.where = "worn";
        } else if (base == "General" || startsWith(base, "General")) {
            h.where = "bags";
        } else if (base == "SharedBank") {
            h.where = "shared bank";
        } else if (base == "Bank") {
            h.where = "bank";
        } else {
            continue;  // ammo, held, cursor...
        }
        held_.push_back(std::move(h));
        const size_t at = held_.size() - 1;
        if (held_[at].where == "worn") {
            lastAt[base] = at;
            if (!held_[at].slot.empty()) wornBySlot_[held_[at].slot] = at;
        }
    }
    for (size_t i = 0; i < held_.size(); ++i) {
        const Held& h = held_[i];
        const std::string k = key(h.name);
        // Your best copy, preferring one you're wearing at the same tier.
        auto it = heldByKey_.find(k);
        if (it == heldByKey_.end() || h.tier > held_[it->second].tier ||
            (h.tier == held_[it->second].tier && h.where == "worn"))
            heldByKey_[k] = i;
        Store::GearRow g;
        g.key = k;
        g.name = h.name;
        g.tier = h.tier;
        g.last = t;
        Store::GearRow& slot = inventory_[k];
        if (slot.name.empty() || h.tier > slot.tier) slot = g;
    }
    invPath_ = S(best.absoluteFilePath());
    invTime_ = t;
    return true;
}

void Gear::loadCharacter() {
    QSettings& cfg = settings();
    trio_.clear();
    guessed_ = false;
    for (const QString& c : cfg.value(charKey(character_, "Trio")).toString().split(',', Qt::SkipEmptyParts))
        trio_.push_back(S(c));
    if (trio_.size() != 3) {
        trio_ = guessTrio();
        guessed_ = !trio_.empty();
    }
    role_ = S(cfg.value(charKey(character_, "Role")).toString());
    roleChosen_ = !role_.empty();
    suspectTs_ = cfg.value(charKey(character_, "ClassDoubtAt"), 0).toLongLong();
    suspectWhy_ = S(cfg.value(charKey(character_, "ClassDoubt")).toString());
    readWho();
    tier_ = cfg.value("Kits/Tier", 4).toInt();
    loadKits();
    lootMark_ = db_.lootMark();
    reloadOwned();
    reloadHunt();
    emit changed();
}

std::vector<std::string> Gear::classes() const {
    if (trio_.size() == 3 && !guessed_) return trio_;
    if (!whoClasses_.empty()) return whoClasses_;
    return trio_;
}

bool Gear::classesUnsure() const {
    if (trio_.size() == 3 && !guessed_) return suspectTs_ > 0;
    if (!whoClasses_.empty()) return suspectTs_ > whoTs_;
    return guessed_;
}

void Gear::readWho() {
    whoClasses_.clear();
    whoTs_ = 0;
    if (character_.empty() || logId_ <= 0) return;
    const auto w = db_.lastWho(logId_);
    if (!w || w->classes.empty()) return;
    for (const QString& c : U(w->classes).split('/', Qt::SkipEmptyParts)) whoClasses_.push_back(S(c.trimmed().toUpper()));
    whoTs_ = w->ts;
    QSettings& cfg = settings();
    const int64_t seen = cfg.value(charKey(character_, "TrioWhoAt"), 0).toLongLong();
    if (w->ts <= seen) return;  // read already (and a trio picked since stands)
    cfg.setValue(charKey(character_, "TrioWhoAt"), static_cast<qlonglong>(w->ts));
    if (suspectTs_ && w->ts >= suspectTs_) {  // the doubt's answered
        suspectTs_ = 0;
        suspectWhy_.clear();
        cfg.remove(charKey(character_, "ClassDoubtAt"));
        cfg.remove(charKey(character_, "ClassDoubt"));
    }
    const std::vector<std::string> codes = whoClasses_;
    if (codes.size() != 3) return;  // one or two (a new character): no trio's kits yet; classes() shows them
    auto sorted = [](std::vector<std::string> v) {
        std::sort(v.begin(), v.end());
        return v;
    };
    if (!guessed_ && sorted(codes) == sorted(trio_)) return;  // the same three
    QStringList was, now;
    for (const auto& c : trio_) was << U(c);
    for (const auto& c : codes) now << U(c);
    setTrio(codes);
    emit trioFromWho(was, now);
}

void Gear::suspectClasses(int64_t ts, const std::string& why) {
    if (character_.empty()) return;
    suspectTs_ = ts;
    suspectWhy_ = why;
    settings().setValue(charKey(character_, "ClassDoubtAt"), static_cast<qlonglong>(ts));
    settings().setValue(charKey(character_, "ClassDoubt"), U(why));
    emit changed();
}

void Gear::loadKits() {
    kits_ = trio_.size() == 3 ? knowledge().trioKits(trio_) : kits::TrioKits{};
    idsByKey_.clear();
    for (const auto& [id, item] : kits_.items) idsByKey_[key(item.name)] = id;
    if (!kits_.empty() && !kits_.role(role_)) role_ = kits_.roles.front().first;
    if (!roleChosen_)  // not chosen: the kit that looks most like what you wear
        if (std::string fit = closestRole(); !fit.empty()) role_ = fit;
}

void Gear::setTrio(std::vector<std::string> codes) {
    trio_ = std::move(codes);
    guessed_ = false;
    QStringList l;
    for (const auto& c : trio_) l << U(c);
    settings().setValue(charKey(character_, "Trio"), l.join(','));
    loadKits();
    emit changed();
}

std::vector<std::string> Gear::guessTrio() const {
    if (logId_ <= 0 || !knowledge().isOpen()) return {};
    const int64_t since = static_cast<int64_t>(std::time(nullptr)) - 7 * 86400;
    std::map<std::string, int64_t> score;
    for (const auto& [spell, hits] : db_.yourSpells(logId_, since)) {
        const auto codes = knowledge().spellClassCodes(spell);
        for (const auto& c : codes) score[c] += hits;
        if (codes.size() == 1) score[codes.front()] += hits;  // only one class has it: strong evidence
    }
    std::vector<std::pair<int64_t, std::string>> ranked;
    for (const auto& [c, n] : score) ranked.emplace_back(n, c);
    std::sort(ranked.rbegin(), ranked.rend());
    if (ranked.size() < 3 || ranked[2].first < 20) return {};
    return {ranked[0].second, ranked[1].second, ranked[2].second};
}

void Gear::setRole(const std::string& role) {
    roleChosen_ = true;
    if (role == role_) return;
    role_ = role;
    settings().setValue(charKey(character_, "Role"), U(role_));
    emit changed();
}

void Gear::setTier(int tier) {
    if (tier == tier_) return;
    tier_ = tier;
    settings().setValue("Kits/Tier", tier_);
    emit changed();
}

std::vector<int> Gear::tiers() const {
    std::vector<int> out;
    if (const auto* byTier = kits_.role(role_))
        for (const auto& k : *byTier) out.push_back(k.tier);
    return out;
}

const kits::Kit* Gear::kit() const {
    const auto* byTier = kits_.role(role_);
    return byTier && !byTier->empty() ? &kits::TrioKits::atTier(*byTier, tier_) : nullptr;
}

void Gear::reloadOwned() {
    owned_.clear();
    if (logId_ > 0)
        for (auto& g : db_.gear(logId_)) {
            std::string k = key(g.name);
            owned_[k] = std::move(g);
        }
    // What the inventory dump says you have now, where the log never saw you loot it (or saw a lower tier).
    for (const auto& [k, g] : inventory_) {
        auto it = owned_.find(k);
        if (it == owned_.end()) owned_[k] = g;
        else if (g.tier > it->second.tier) {
            it->second.tier = g.tier;
            it->second.name = g.name;
        }
    }
}

const Store::GearRow* Gear::owned(std::string_view itemName) const {
    auto it = owned_.find(key(itemName));
    return it == owned_.end() ? nullptr : &it->second;
}

int Gear::placeIn(const kits::Kit& kit, const std::string& slot, std::string_view itemName) const {
    const std::string k = key(itemName);
    auto is = [&](int64_t id) {
        auto it = kits_.items.find(id);
        return it != kits_.items.end() && key(it->second.name) == k;
    };
    if (is(kit.pick(slot))) return 1;
    if (auto a = kit.alts.find(slot); a != kit.alts.end())
        for (size_t i = 0; i < a->second.size(); ++i)
            if (is(a->second[i].item)) return static_cast<int>(i) + 2;
    return 0;
}

std::string Gear::closestRole() const {
    if (held_.empty()) return {};
    std::string best;
    double bestScore = 0;
    for (const auto& [role, byTier] : kits_.roles) {
        if (byTier.empty()) continue;
        const kits::Kit& k = kits::TrioKits::atTier(byTier, tier_);
        double score = 0;
        for (const auto& [slot, pick] : k.picks)
            if (const Held* w = worn(slot))
                if (const int place = placeIn(k, slot, w->name)) score += 1.0 / place;
        if (score > bestScore) {
            bestScore = score;
            best = role;
        }
    }
    return best;
}

const Gear::Held* Gear::spare(std::string_view itemName) const {
    const std::string k = key(itemName);
    const Held* best = nullptr;
    for (const Held& h : held_)
        if (h.where != "worn" && key(h.name) == k && (!best || h.tier > best->tier)) best = &h;
    return best;
}

int Gear::spareCopies(std::string_view itemName) const {
    const std::string k = key(itemName);
    int n = 0;
    for (const Held& h : held_)
        if (h.where != "worn" && key(h.name) == k) ++n;
    return n;
}

const Gear::Held* Gear::worn(const std::string& kitSlot) const {
    auto it = wornBySlot_.find(kitSlot);
    return it == wornBySlot_.end() ? nullptr : &held_[it->second];
}

const Gear::Held* Gear::held(std::string_view itemName) const {
    auto it = heldByKey_.find(key(itemName));
    return it == heldByKey_.end() ? nullptr : &held_[it->second];
}

std::vector<Gear::Rank> Gear::ranksOf(std::string_view itemName) const {
    std::vector<Rank> out;
    auto id = idsByKey_.find(key(itemName));
    if (id == idsByKey_.end()) return out;
    for (const auto& [role, byTier] : kits_.roles) {
        if (byTier.empty()) continue;
        const kits::Kit& k = kits::TrioKits::atTier(byTier, tier_);
        for (const auto& [slot, pick] : k.picks) {
            if (pick == id->second) {
                out.push_back({role, slot, 1, 0});
                continue;
            }
            auto a = k.alts.find(slot);
            if (a == k.alts.end()) continue;
            for (size_t i = 0; i < a->second.size(); ++i)
                if (a->second[i].item == id->second)
                    out.push_back({role, slot, static_cast<int>(i) + 2, k.score > 0 ? 100.0 * a->second[i].loss / k.score : 0});
        }
    }
    return out;
}

bool Gear::beatsWorn(std::string_view itemName) const {
    if (!hasInventory()) return false;
    const kits::Kit* kit = this->kit();  // your role's, at the tier you're looking at
    if (!kit) return false;
    for (const Rank& r : ranksOf(itemName)) {
        if (r.role != role_) continue;
        const Held* w = worn(r.slot);
        if (!w) return true;                          // nothing there
        if (key(w->name) == key(itemName)) continue;  // wearing one already
        const int now = placeIn(*kit, r.slot, w->name);
        if (now == 0 || r.place < now) return true;
    }
    return false;
}

Gear::Rank Gear::bestRank(std::string_view itemName) const {
    Rank best;
    for (const Rank& r : ranksOf(itemName))
        if (best.place == 0 || r.place < best.place || (r.place == best.place && r.lossPct < best.lossPct)) best = r;
    return best;
}

void Gear::reloadHunt() {
    hunt_ = character_.empty() ? std::vector<Store::HuntRow>{} : db_.hunt(character_);
    huntSources_.clear();
    for (const auto& h : hunt_) huntSources_[h.item] = sourcesOf(h.item);
}

std::vector<Gear::Source> Gear::sourcesOf(const std::string& item) const {
    std::vector<Source> out;
    if (!knowledge().isOpen()) return out;
    auto add = [&](Source s) {
        for (Source& o : out)
            if (Knowledge::zoneKey(o.zone) == Knowledge::zoneKey(s.zone) && Knowledge::normalize(o.mob) == Knowledge::normalize(s.mob) &&
                o.quest == s.quest && o.craft == s.craft) {
                o.trioForge = o.trioForge || s.trioForge;
                return;
            }
        out.push_back(std::move(s));
    };
    // TrioForge: "The Hole (Gibartik)", "quest: X", "crafted: Jeweler's Kit", "Plane of Fear".
    if (const std::string src = knowledge().trioSource(Knowledge::keyOf(item)); !src.empty()) {
        Source s;
        s.trioForge = true;
        if (src.rfind("quest: ", 0) == 0) s.quest = src.substr(7);
        else if (src.rfind("crafted: ", 0) == 0) s.craft = src.substr(9);
        else if (const size_t p = src.find(" ("); p != std::string::npos && src.back() == ')') {
            s.zone = src.substr(0, p);
            s.mob = src.substr(p + 2, src.size() - p - 3);
        } else {
            s.zone = src;
        }
        add(std::move(s));
    }
    if (const auto it = knowledge().item(item)) {
        for (const auto& d : it->drops) add({d.zone, d.mob, {}, {}, false});
        for (const auto& q : it->quests) {
            // "Plane of Sky#Shadow Knight Tests": a link into a page's section. Redundant beside a
            // named quest; otherwise just the page.
            if (q.find('#') != std::string::npos) {
                if (std::any_of(out.begin(), out.end(), [](const Source& o) { return !o.quest.empty(); })) continue;
                add({{}, {}, q.substr(0, q.find('#')), {}, false});
                continue;
            }
            add({{}, {}, q, {}, false});
        }
        for (const auto& c : it->crafts) add({{}, {}, {}, c.tradeskill, false});
    }
    return out;
}

const std::vector<int64_t>& Gear::zoneIdsOf(std::string_view zone) const {
    const std::string k = Knowledge::zoneKey(zone);
    auto it = zoneIds_.find(k);
    if (it == zoneIds_.end()) it = zoneIds_.emplace(k, knowledge().zonesFor(zone)).first;
    return it->second;
}

std::string Gear::respawnText(std::string_view mob, std::string_view zone) const {
    if (respawns_.empty())
        for (const auto& r : knowledge().respawns()) respawns_[Knowledge::normalize(r.name)].emplace_back(r.respawn, r.zoneKey);
    auto it = respawns_.find(Knowledge::normalize(mob));
    if (it == respawns_.end()) return {};
    if (zone.empty()) return it->second.front().first;
    const std::string zk = Knowledge::zoneKey(zone);
    const auto& ids = zoneIdsOf(zone);
    for (const auto& [text, entryZone] : it->second) {
        if (entryZone == zk) return text;
        for (int64_t id : zoneIdsOf(entryZone))
            if (std::find(ids.begin(), ids.end(), id) != ids.end()) return text;
    }
    // A proper name ("Lord Nagafen") is the same mob wherever the log saw it; "a skeleton" isn't.
    const bool generic = !mob.empty() && mob.front() >= 'a' && mob.front() <= 'z';
    return generic ? std::string() : it->second.front().first;
}

// Your log's kills, every one (yours and others'), by zone key and mob, and when you changed zone:
// what learnedRespawn needs. Worked out again only after new kills, and only when asked.
void Gear::relearn() const {
    learnedStale_ = false;
    if (logId_ != learnedLog_) {  // another log (or the same one read again): from the start
        learned_.clear();
        killTimes_.clear();
        zoneChanges_.clear();
        learnedLog_ = logId_;
        learnedUpTo_ = 0;
        killsAtEdge_ = 0;
    }
    if (logId_ <= 0) return;
    // From the last second read on (rows can still arrive in it); those of it already read skipped.
    const int64_t edge = learnedUpTo_;
    const Store::CrawlEvents ev = db_.crawlEvents(logId_, edge > 0 ? edge - 1 : 0);
    for (const auto& [ts, zone] : ev.zoneIns)
        if (ts > edge || zoneChanges_.empty() || zoneChanges_.back() != ts) zoneChanges_.push_back(ts);
    std::sort(zoneChanges_.begin(), zoneChanges_.end());
    std::set<std::pair<std::string, std::string>> touched;
    size_t atEdge = 0;
    for (const auto& k : ev.kills) {
        if (k.ts == edge && atEdge++ < killsAtEdge_) continue;  // read last time
        auto key = std::make_pair(Knowledge::zoneKey(k.zone), Knowledge::normalize(k.mob));
        killTimes_[key].push_back(k.ts);
        touched.insert(std::move(key));
        if (k.ts > learnedUpTo_) learnedUpTo_ = k.ts, killsAtEdge_ = 0;
        if (k.ts == learnedUpTo_) ++killsAtEdge_;
    }
    for (const auto& key : touched) {
        const auto& times = killTimes_[key];
        if (times.size() < 3) continue;
        if (const auto l = learnedRespawn(times, zoneChanges_)) learned_[key] = *l;
        else learned_.erase(key);
    }
}

std::optional<Gear::RespawnInfo> Gear::respawnFor(std::string_view mob, std::string_view zone) const {
    RespawnInfo r;
    r.wiki = respawnText(mob, zone);
    const auto wiki = r.wiki.empty() ? std::nullopt : parseRespawn(r.wiki);
    if (learnedStale_) relearn();
    const std::pair<std::string, std::string> key{Knowledge::zoneKey(zone), Knowledge::normalize(mob)};
    if (auto it = learned_.find(key); it != learned_.end()) {
        r.learned = it->second.secs;
        r.learnedFrom = it->second.seen;
    }
    const QString yoursKey = "RespawnYours/" + U(key.first + "|" + key.second);
    if (const qint64 y = settings().value(yoursKey, 0).toLongLong(); y > 0) r.yours = y;
    // A learned time stands without the wiki only for a proper name: "a gnoll" dying again says
    // nothing about any one gnoll.
    const bool proper = !mob.empty() && mob.front() >= 'A' && mob.front() <= 'Z' && !istartsWith(mob, "A ") &&
                        !istartsWith(mob, "An ") && !istartsWith(mob, "The ");
    if (r.yours) {
        r.secs = *r.yours;
        r.source = RespawnInfo::Yours;
    } else if (r.learned && (proper || r.learnedFrom >= 3) &&  // "a ghoul sage" twice could be two of them
               ((wiki && *r.learned * 20 < wiki->secs * 19) || (!wiki && proper))) {
        r.secs = *r.learned;
        r.source = RespawnInfo::Learned;
    } else if (wiki) {
        r.secs = wiki->secs;
        r.variance = wiki->variance;
    } else {
        return std::nullopt;
    }
    return r;
}

void Gear::setYourRespawn(std::string_view mob, std::string_view zone, std::optional<int64_t> secs) {
    const QString key = "RespawnYours/" + U(Knowledge::zoneKey(zone) + "|" + Knowledge::normalize(mob));
    if (secs && *secs > 0) settings().setValue(key, static_cast<qint64>(*secs));
    else settings().remove(key);
}

std::vector<std::string> Gear::namedForPlaceholder(std::string_view mob, std::string_view zone) const {
    if (!placeholdersLoaded_) {
        placeholdersLoaded_ = true;
        for (const auto& n : knowledge().placeholderNotes())
            for (const std::string& ph : placeholdersIn(n.respawn, n.notes))
                if (placeholderKey(n.name) != ph) placeholders_[{n.zoneKey, ph}].push_back(n.name);
    }
    std::vector<std::string> out;
    const std::string ph = placeholderKey(mob);
    const auto& ids = zoneIdsOf(zone);
    for (const auto& [key, named] : placeholders_) {
        if (key.second != ph) continue;
        bool here = key.first == Knowledge::zoneKey(zone);
        for (int64_t id : zoneIdsOf(key.first))
            if (std::find(ids.begin(), ids.end(), id) != ids.end()) here = true;
        if (here) out.insert(out.end(), named.begin(), named.end());
    }
    return out;
}

std::vector<std::string> Gear::namedIn(std::string_view zone) const {
    std::vector<std::string> out;
    for (int64_t id : zoneIdsOf(zone))
        for (const auto& m : knowledge().mobsIn(id))
            if (!m.respawn.empty() && parseRespawn(m.respawn) && std::find(out.begin(), out.end(), m.name) == out.end())
                out.push_back(m.name);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::pair<std::string, std::string>> Gear::huntIn(std::string_view zone) const {
    std::vector<std::pair<std::string, std::string>> out;
    const std::string zk = Knowledge::zoneKey(zone);
    if (zk.empty()) return out;
    for (const auto& h : hunt_) {
        if (owned(h.item)) continue;  // already found
        auto it = huntSources_.find(h.item);
        if (it == huntSources_.end()) continue;
        for (const Source& s : it->second)
            if (!s.zone.empty() && Knowledge::zoneKey(s.zone) == zk) {
                out.emplace_back(h.item, s.mob);
                break;
            }
    }
    return out;
}

void Gear::loadEffects() const {
    if (!effectsStale_) return;
    effectsStale_ = false;
    haveEffects_.clear();
    // Everything you hold could give its effect up: worn, bags, bank, storage, what's socketed,
    // and the exaltations kept in storage.
    auto note = [&](const std::string& item) {
        for (const auto& e : knowledge().effectsOf(item)) {
            const auto f = exalt::family(e.name);
            HaveEffect& h = haveEffects_[e.kind + '|' + f.base];
            if (f.rank > h.rank) h = {f.rank, e.name, item};
        }
    };
    for (const Held& h : held_) {
        note(h.name);
        for (const auto& x : h.exalts) note(x);
    }
    for (const auto& x : exaltStore_) note(x);
}

Gear::Have Gear::exaltHave(const Knowledge::Effect& e, const HaveEffect** mine) const {
    if (held_.empty()) return Have::Unknown;  // no inventory dump: can't say
    loadEffects();
    const auto f = exalt::family(e.name);
    auto it = haveEffects_.find(e.kind + '|' + f.base);
    if (it == haveEffects_.end()) return Have::New;
    if (mine) *mine = &it->second;
    return f.rank > it->second.rank ? Have::Better : Have::Owned;
}

const Store::HuntRow* Gear::huntEntry(std::string_view itemName) const {
    const std::string k = key(itemName);
    for (const auto& h : hunt_)
        if (key(h.item) == k) return &h;
    return nullptr;
}

void Gear::addHunt(const std::string& item, const std::string& slot, const std::string& note) {
    if (character_.empty()) return;
    Store::HuntRow r;
    r.item = item;
    r.slot = slot;
    r.note = note;
    if (trio_.size() == 3) r.trio = kits_.trio;
    if (const Store::HuntRow* old = huntEntry(item)) {
        r.added = old->added;
        if (r.note.empty()) r.note = old->note;
    }
    db_.addHunt(character_, r);
    reloadHunt();
    emit changed();
}

void Gear::removeHunt(const std::string& item) {
    db_.removeHunt(character_, item);
    reloadHunt();
    emit changed();
}

}  // namespace eqb::ui
