#pragma once
#include <QJsonObject>
#include <QString>

namespace eqb::ui {

// A rule that watches the log: when a line matches, show text on the alert overlay, play a sound,
// say something, pop a desktop notification and/or start a countdown. Text may use {1}..{9} for
// what the pattern's groups caught, {line} for the whole line, {name} for the trigger's name.
struct Trigger {
    QString name;
    QString category;        // free-form grouping ("Chat", "Combat"...)
    bool enabled = true;
    QString pattern;         // the line to look for
    bool regex = false;      // false: the line must contain `pattern` (any case)
    QString display;         // overlay text ("" = none)
    QString sound;           // a built-in sound id, a file path, or ""
    bool speak = false;
    QString speech;          // what to say ("" = the display text)
    bool notify = false;     // desktop notification
    int timerSecs = 0;       // > 0: start a countdown
    QString timerLabel;      // "" = the display text, else the name
    int timerWarnSecs = 0;   // > 0: play the alert sound this long before the countdown ends
    int cooldownSecs = 0;    // ignore repeats this soon after it fired

    QJsonObject toJson() const;
    static Trigger fromJson(const QJsonObject& o);
};

}  // namespace eqb::ui
