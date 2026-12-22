#include "ui/GinaImport.h"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <QXmlStreamReader>

#include <array>

namespace eqb::ui::gina {
namespace {

QString tr(const char* s) { return QCoreApplication::translate("GinaImport", s); }

constexpr qsizetype kMaxXml = 64 * 1024 * 1024;

struct Bits {
    const QByteArray& in;
    qsizetype at = 0;
    quint32 buf = 0;
    int have = 0;
    bool bad = false;
    int take(int n) {
        while (have < n) {
            if (at >= in.size()) {
                bad = true;
                return 0;
            }
            buf |= static_cast<quint32>(static_cast<uchar>(in[at++])) << have;
            have += 8;
        }
        const int v = static_cast<int>(buf & ((1u << n) - 1));
        buf >>= n;
        have -= n;
        return v;
    }
};

// Canonical Huffman codes, by how many there are of each length.
struct Huffman {
    std::array<int, 16> count{};
    std::vector<int> symbols;
    Huffman(const int* lengths, int n) : symbols(static_cast<size_t>(n)) {
        for (int i = 0; i < n; ++i) ++count[static_cast<size_t>(lengths[i])];
        count[0] = 0;
        std::array<int, 16> next{};
        for (size_t l = 1; l < 15; ++l) next[l + 1] = next[l] + count[l];
        for (int i = 0; i < n; ++i)
            if (lengths[i]) symbols[static_cast<size_t>(next[static_cast<size_t>(lengths[i])]++)] = i;
    }
    int read(Bits& b) const {
        int code = 0, first = 0, index = 0;
        for (size_t l = 1; l < 16; ++l) {
            code |= b.take(1);
            if (b.bad) return -1;
            if (code - count[l] < first) return symbols[static_cast<size_t>(index + code - first)];
            index += count[l];
            first = (first + count[l]) << 1;
            code <<= 1;
        }
        return -1;
    }
};

quint32 le(const QByteArray& d, qsizetype at, int bytes) {
    quint32 v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<quint32>(static_cast<uchar>(d[at + i])) << (8 * i);
    return v;
}

// The first .xml in a zip, unpacked.
QByteArray xmlFromZip(const QByteArray& zip) {
    qsizetype end = -1;  // the end-of-directory record, before a comment of up to 64 KB
    for (qsizetype i = zip.size() - 22; i >= 0 && i >= zip.size() - 22 - 65535; --i)
        if (le(zip, i, 4) == 0x06054b50) {
            end = i;
            break;
        }
    if (end < 0) return {};
    qsizetype at = le(zip, end + 16, 4);
    for (quint32 n = le(zip, end + 10, 2); n > 0; --n) {
        if (at < 0 || at + 46 > zip.size() || le(zip, at, 4) != 0x02014b50) return {};
        const quint32 method = le(zip, at + 10, 2), packed = le(zip, at + 20, 4), size = le(zip, at + 24, 4);
        const quint32 nameLen = le(zip, at + 28, 2);
        const qsizetype local = le(zip, at + 42, 4);
        const QByteArray name = zip.mid(at + 46, nameLen);
        at += 46 + nameLen + le(zip, at + 30, 2) + le(zip, at + 32, 2);
        if (!name.toLower().endsWith(".xml")) continue;
        if (local + 30 > zip.size() || le(zip, local, 4) != 0x04034b50) return {};
        const qsizetype data = local + 30 + le(zip, local + 26, 2) + le(zip, local + 28, 2);
        if (data + static_cast<qsizetype>(packed) > zip.size() || size > kMaxXml) return {};
        const QByteArray body = zip.mid(data, packed);
        return method == 0 ? body : method == 8 ? inflate(body, kMaxXml) : QByteArray();
    }
    return {};
}

// What a pattern's captures are called, in order: "S1", "N", a regex's own <name>.
struct Pattern {
    QString text;
    bool regex = false;
    QHash<QString, int> names;  // upper-case -> capture number
};

Pattern convert(const QString& raw, bool regex, const QString& character) {
    static const QRegularExpression token(R"(\{(S\d*|N\d*(?:\s*(?:<=|>=|==|=|<|>)\s*\d+)?|C|L)\})",
                                          QRegularExpression::CaseInsensitiveOption);
    Pattern p;
    p.regex = regex || raw.contains(token);
    if (!p.regex) {
        p.text = raw;
        return p;
    }
    int captures = 0;
    // The regex's own groups between the tokens, counted so the tokens' come out right.
    auto countGroups = [&](const QString& s) {
        bool inClass = false;
        for (qsizetype i = 0; i < s.size(); ++i) {
            const QChar c = s[i];
            if (c == '\\') ++i;
            else if (inClass) inClass = c != ']';
            else if (c == '[') inClass = true;
            else if (c == '(') {
                if (i + 1 >= s.size() || s[i + 1] != '?') {
                    ++captures;
                    continue;
                }
                static const QRegularExpression named(R"(\G\(\?P?[<'](\w+)[>'])");
                if (const auto m = named.match(s, i); m.hasMatch()) p.names.insert(m.captured(1).toUpper(), ++captures);
            }
        }
    };
    qsizetype from = 0;
    auto plain = [&](qsizetype to) {
        const QString part = raw.mid(from, to - from);
        if (regex) countGroups(part);
        p.text += regex ? part : QRegularExpression::escape(part);
    };
    for (auto it = token.globalMatch(raw); it.hasNext();) {
        const auto m = it.next();
        plain(m.capturedStart());
        from = m.capturedEnd();
        const QString t = m.captured(1).toUpper();
        if (t == "C") {
            p.text += character.isEmpty() ? QStringLiteral("[A-Za-z]+") : QRegularExpression::escape(character);
            continue;
        }
        if (t == "L") {
            p.text += ".*";
            continue;
        }
        static const QRegularExpression nameOnly(R"(^[SN]\d*)");
        const QString name = nameOnly.match(t).captured(0);
        if (p.names.contains(name)) {  // the same one again: the same text again
            p.text += QStringLiteral("\\g{%1}").arg(p.names.value(name));
            continue;
        }
        p.names.insert(name, ++captures);
        p.text += t.startsWith('N') ? QStringLiteral("(\\d+)") : QStringLiteral("(.+)");
    }
    plain(raw.size());
    return p;
}

// GINA's {S1}, {N}, ${1}, ${name}, {C}, {L} as Cohort's {1}..{9} and {line}.
QString convertText(const QString& raw, const Pattern& p, const QString& character) {
    static const QRegularExpression token(R"(\$?\{(\w+)\})");
    QString out;
    qsizetype from = 0;
    for (auto it = token.globalMatch(raw); it.hasNext();) {
        const auto m = it.next();
        out += raw.mid(from, m.capturedStart() - from);
        from = m.capturedEnd();
        const QString t = m.captured(1).toUpper();
        bool number = false;
        const int n = t.toInt(&number);
        if (p.names.contains(t)) out += QStringLiteral("{%1}").arg(p.names.value(t));
        else if (number && n > 0) out += QStringLiteral("{%1}").arg(n);
        else if (t == "C" && !character.isEmpty()) out += character;
        else if (t == "L") out += "{line}";
        else out += m.captured(0);
    }
    return out + raw.mid(from);
}

struct Raw {
    QHash<QString, QString> v;  // element -> text
    bool earlyEnders = false;
    bool on(const char* k) const { return v.value(k).compare("true", Qt::CaseInsensitive) == 0; }
};

void readTrigger(QXmlStreamReader& x, Raw& r) {
    while (x.readNextStartElement()) {
        const QString name = x.name().toString();
        if (name == "TimerEarlyEnders") {
            while (x.readNextStartElement()) {
                r.earlyEnders = true;
                x.skipCurrentElement();
            }
        } else if (name == "TimerEndingTrigger" || name == "TimerEndedTrigger") {
            while (x.readNextStartElement()) r.v.insert(name + "/" + x.name().toString(), x.readElementText(QXmlStreamReader::SkipChildElements));
        } else {
            r.v.insert(name, x.readElementText(QXmlStreamReader::SkipChildElements));
        }
    }
}

void add(const Raw& r, const QStringList& groups, const QString& character, Result& out) {
    const QString text = r.v.value("TriggerText").trimmed();
    const Pattern p = convert(text, r.on("EnableRegex"), character);
    if (text.isEmpty() || (p.regex && !QRegularExpression(p.text).isValid())) {
        ++out.skipped;
        return;
    }
    Trigger t;
    t.name = r.v.value("Name").trimmed();
    if (t.name.isEmpty()) t.name = text;
    t.category = groups.isEmpty() ? QStringLiteral("GINA") : groups.join(" / ");
    t.pattern = p.text;
    t.regex = p.regex;
    if (r.on("UseText")) t.display = convertText(r.v.value("DisplayText"), p, character);
    if (r.on("UseTextToVoice")) {
        t.speak = true;
        t.speech = convertText(r.v.value("TextToVoiceText"), p, character);
    }
    if (r.on("PlayMediaFile")) {
        t.sound = "alert";
        ++out.soundFiles;
    }
    const QString type = r.v.value("TimerType");
    if (!type.isEmpty() && type != "NoTimer") {
        const qint64 ms = r.v.value("TimerMillisecondDuration").toLongLong();
        const int secs = ms > 0 ? static_cast<int>(qMin<qint64>((ms + 500) / 1000, 7 * 86400)) : r.v.value("TimerDuration").toInt();
        if (type != "Stopwatch" && secs > 0) {
            t.timerSecs = secs;
            t.timerLabel = convertText(r.v.value("TimerName"), p, character);
            const int warn = r.v.value("TimerEndingTime").toInt();
            if (r.on("UseTimerEnding") && warn > 0 && warn < secs) t.timerWarnSecs = warn;
        }
        if (type != "Timer" || r.earlyEnders) ++out.timerExtras;
    }
    out.triggers.push_back(std::move(t));
}

void readGroup(QXmlStreamReader& x, QStringList groups, const QString& character, Result& out, int depth) {
    // The name comes first in GINA's files, but nothing says it must: keep what's read until then.
    std::vector<Raw> here;
    std::vector<Result> below;
    groups << QString();
    while (x.readNextStartElement()) {
        if (x.name() == QLatin1String("Name")) {
            groups.back() = x.readElementText(QXmlStreamReader::SkipChildElements).trimmed();
        } else if (x.name() == QLatin1String("Triggers")) {
            while (x.readNextStartElement()) {
                here.emplace_back();
                readTrigger(x, here.back());
            }
        } else if (x.name() == QLatin1String("TriggerGroups") && depth < 32) {
            while (x.readNextStartElement()) {
                below.emplace_back();
                readGroup(x, groups, character, below.back(), depth + 1);
            }
        } else {
            x.skipCurrentElement();
        }
    }
    groups.removeAll(QString());
    for (const Raw& r : here) add(r, groups, character, out);
    for (Result& b : below) {
        out.triggers.insert(out.triggers.end(), b.triggers.begin(), b.triggers.end());
        out.skipped += b.skipped;
        out.soundFiles += b.soundFiles;
        out.timerExtras += b.timerExtras;
    }
}

}  // namespace

QByteArray inflate(const QByteArray& in, qsizetype max) {
    static constexpr int kLenBase[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                       31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr int kLenExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr int kDistBase[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr int kDistExtra[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static constexpr int kOrder[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    Bits b{in};
    QByteArray out;
    for (bool last = false; !last;) {
        last = b.take(1);
        const int type = b.take(2);
        if (b.bad || type == 3) return {};
        if (type == 0) {
            b.buf = 0;
            b.have = 0;
            if (b.at + 4 > in.size()) return {};
            const quint32 n = le(in, b.at, 2);
            b.at += 4;
            if (b.at + static_cast<qsizetype>(n) > in.size() || out.size() + static_cast<qsizetype>(n) > max) return {};
            out += in.mid(b.at, n);
            b.at += n;
            continue;
        }
        std::array<int, 320> len{};
        int nLit = 288, nDist = 30;
        if (type == 1) {
            for (size_t i = 0; i < 288; ++i) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            for (size_t i = 288; i < 318; ++i) len[i] = 5;
        } else {
            nLit = b.take(5) + 257;
            nDist = b.take(5) + 1;
            const int nCode = b.take(4) + 4;
            if (b.bad || nLit > 286 || nDist > 30) return {};
            std::array<int, 19> cl{};
            for (int i = 0; i < nCode; ++i) cl[static_cast<size_t>(kOrder[i])] = b.take(3);
            const Huffman codes(cl.data(), 19);
            for (int i = 0; i < nLit + nDist;) {
                const int s = codes.read(b);
                if (s < 0) return {};
                if (s < 16) {
                    len[static_cast<size_t>(i++)] = s;
                    continue;
                }
                if (s == 16 && i == 0) return {};
                const int value = s == 16 ? len[static_cast<size_t>(i - 1)] : 0;
                int n = s == 16 ? 3 + b.take(2) : s == 17 ? 3 + b.take(3) : 11 + b.take(7);
                if (i + n > nLit + nDist) return {};
                while (n-- > 0) len[static_cast<size_t>(i++)] = value;
            }
        }
        const Huffman lit(len.data(), nLit), dist(len.data() + nLit, nDist);
        for (;;) {
            const int s = lit.read(b);
            if (s < 0) return {};
            if (s == 256) break;
            if (s < 256) {
                if (out.size() >= max) return {};
                out += static_cast<char>(s);
                continue;
            }
            if (s > 285) return {};
            const int n = kLenBase[s - 257] + b.take(kLenExtra[s - 257]);
            const int d = dist.read(b);
            if (d < 0 || d > 29) return {};
            const qsizetype back = kDistBase[d] + b.take(kDistExtra[d]);
            if (b.bad || back > out.size() || out.size() + n > max) return {};
            for (int i = 0; i < n; ++i) out += out.at(out.size() - back);
        }
    }
    return out;
}

bool looksLikeGina(const QByteArray& file) {
    return file.startsWith("PK\x03\x04") || file.left(4096).contains("<SharedData") || file.left(4096).contains("<TriggerGroups");
}

Result import(const QByteArray& file, const QString& character) {
    Result out;
    const QByteArray xml = file.startsWith("PK") ? xmlFromZip(file) : file;
    if (xml.isEmpty()) {
        out.error = tr("That package has no triggers file in it that Cohort can read.");
        return out;
    }
    QXmlStreamReader x(xml);
    while (!x.atEnd()) {
        if (x.readNext() == QXmlStreamReader::StartElement && x.name() == QLatin1String("TriggerGroup")) readGroup(x, {}, character, out, 0);
    }
    if (x.hasError() && out.triggers.empty()) out.error = tr("That isn't a GINA package Cohort can read: %1").arg(x.errorString());
    return out;
}

}  // namespace eqb::ui::gina
