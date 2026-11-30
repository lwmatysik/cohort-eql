#pragma once
// A zone's spawn points as one line of text to paste to a friend ("COHZ1:..."), and back. What
// comes back is someone else's text: every field is checked and cleaned before anything uses it.
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace eqb::ui::share {

struct Point {
    float x = 0, y = 0, z = 0;  // map coordinates
    QStringList mobs;           // what spawns there
};
struct Zone {
    QString zone;  // as the log names it ("Befallen")
    QList<Point> points;
};

inline constexpr int kMaxCode = 200000;  // characters
inline constexpr int kMaxPoints = 1000;

QString encode(const Zone& z);
std::optional<Zone> decode(const QString& code, QString* err);

}  // namespace eqb::ui::share
