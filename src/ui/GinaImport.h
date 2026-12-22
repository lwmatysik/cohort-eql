#pragma once
#include <QByteArray>
#include <QString>

#include <vector>

#include "ui/TriggerData.h"

namespace eqb::ui::gina {

// GINA's triggers as Cohort's: a .gtp package (a zip holding ShareData.xml) or the XML itself.
// Groups become the category; {S}, {N} and {C} become the regular expression they stand for, and
// the texts' {S1}, ${name} and the like the capture they mean.
struct Result {
    std::vector<Trigger> triggers;
    int skipped = 0;       // with no text to look for, or a pattern that isn't valid here
    int soundFiles = 0;    // played a sound file of their own, which isn't brought over
    int timerExtras = 0;   // had a timer ending early, or repeating: the plain countdown is kept
    QString error;         // why nothing came of it
};
// `character`: who {C} is ("" matches any one name).
Result import(const QByteArray& file, const QString& character);
bool looksLikeGina(const QByteArray& file);

// A raw deflate stream, unpacked; empty if it's broken or would be bigger than `max`.
QByteArray inflate(const QByteArray& in, qsizetype max);

}  // namespace eqb::ui::gina
