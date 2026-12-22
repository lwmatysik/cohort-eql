#pragma once
// A zone's map as the Map widget draws it, on an overlay or a phone: the lines, the named mobs and
// the exits. The Maps tab makes it (it knows the zones and the game's map files).
#include <QByteArray>
#include <QColor>
#include <QPainter>
#include <QPixmap>
#include <QString>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/GameData.h"

namespace eqb::ui {

struct ZoneMap {
    QString name;  // "Lower Guk"
    QString key;   // the map file's name: letters, digits and _
    std::shared_ptr<const GameData::Map> map;
    std::vector<std::pair<float, float>> bands;  // its floors' heights, when they're stacked
    struct Spot {
        float x = 0, y = 0, z = 0;  // map-file coordinates
        bool exit = false;          // to another zone; else a named mob
        QString name;
    };
    std::vector<Spot> spots;

    int bandAt(float z) const;                 // which floor; -1: the map has only the one
    QByteArray json() const;                   // for the phone's page: the lines, by floor and colour
    static QColor onDark(const GameData::Line& l);  // its colour, light enough for a dark background
};

struct ZoneYou {
    float x = 0, y = 0, z = 0;  // map-file coordinates
    int64_t ts = 0;             // when you typed the /loc
};

// The map in `r`: all of it, or what's around you. The lines are kept as a picture in `cache`.
struct ZoneMapCache {
    QString key;
    QPixmap lines;
};
void paintZoneMap(QPainter& p, const QRect& r, const ZoneMap& m, const std::optional<ZoneYou>& you, bool aroundYou, ZoneMapCache& cache);

}  // namespace eqb::ui
