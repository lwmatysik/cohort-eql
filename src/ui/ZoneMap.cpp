#include "ui/ZoneMap.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <map>

namespace eqb::ui {

namespace {
constexpr float kNear = 700;  // how much of the zone "around you" shows across
}

int ZoneMap::bandAt(float z) const {
    int best = -1;
    float least = 1e30f;
    for (size_t i = 0; i < bands.size(); ++i) {
        const float d = z < bands[i].first ? bands[i].first - z : z > bands[i].second ? z - bands[i].second : 0;
        if (d < least) least = d, best = static_cast<int>(i);
    }
    return best;
}

QColor ZoneMap::onDark(const GameData::Line& l) {
    const QColor c(l.r, l.g, l.b);
    if (qGray(c.rgb()) >= 110) return c;  // as bright as it looks: pure blue is a dark colour
    return QColor::fromHsl(std::max(0, c.hslHue()), c.hslSaturation(), 180);
}

QByteArray ZoneMap::json() const {
    std::map<std::pair<int, QRgb>, QJsonArray> groups;
    if (map)
        for (const auto& layer : map->lines)
            for (const auto& l : layer) {
                QJsonArray& g = groups[{bandAt((l.z1 + l.z2) / 2), onDark(l).rgb()}];
                for (const float v : {l.x1, l.y1, l.x2, l.y2}) g.append(static_cast<int>(std::lround(v)));
            }
    QJsonArray out;
    for (const auto& [k, g] : groups) out.append(QJsonObject{{"b", k.first}, {"c", QColor(k.second).name()}, {"l", g}});
    QJsonArray box;
    if (map) box = {std::floor(map->minX), std::floor(map->minY), std::ceil(map->maxX), std::ceil(map->maxY)};
    return QJsonDocument(QJsonObject{{"key", key}, {"box", box}, {"near", kNear}, {"groups", out}}).toJson(QJsonDocument::Compact);
}

void paintZoneMap(QPainter& p, const QRect& r, const ZoneMap& m, const std::optional<ZoneYou>& you, bool aroundYou, ZoneMapCache& cache) {
    if (!m.map || r.isEmpty()) return;
    const GameData::Map& map = *m.map;
    const double w = std::max(1.0f, map.maxX - map.minX), h = std::max(1.0f, map.maxY - map.minY);
    double scale = std::min((r.width() - 8) / w, (r.height() - 8) / h), cx = (map.minX + map.maxX) / 2, cy = (map.minY + map.maxY) / 2;
    if (aroundYou && you) scale = std::max<double>(scale, r.width() / kNear), cx = you->x, cy = you->y;
    const int band = you ? m.bandAt(you->z) : -1;
    const double dpr = p.device()->devicePixelRatioF();
    const QString key = QStringLiteral("%1|%2x%3@%4|%5|%6,%7|%8").arg(m.key).arg(r.width()).arg(r.height()).arg(dpr).arg(scale).arg(cx).arg(cy).arg(band);
    if (cache.key != key) {
        cache.key = key;
        cache.lines = QPixmap((QSizeF(r.size()) * dpr).toSize());
        cache.lines.setDevicePixelRatio(dpr);
        cache.lines.fill(Qt::transparent);
        QPainter q(&cache.lines);
        q.setRenderHint(QPainter::Antialiasing);
        const QRectF all(-4, -4, r.width() + 8, r.height() + 8);
        for (const bool mine : {false, true})  // your floor over the others
            for (const auto& layer : map.lines)
                for (const auto& l : layer) {
                    if ((band < 0 || m.bandAt((l.z1 + l.z2) / 2) == band) != mine) continue;
                    const QPointF a((l.x1 - cx) * scale + r.width() / 2.0, (l.y1 - cy) * scale + r.height() / 2.0);
                    const QPointF b((l.x2 - cx) * scale + r.width() / 2.0, (l.y2 - cy) * scale + r.height() / 2.0);
                    if (!all.intersects(QRectF(a, b).normalized().adjusted(-1, -1, 1, 1))) continue;
                    QColor c = ZoneMap::onDark(l);
                    c.setAlpha(mine ? 230 : 85);
                    q.setPen(QPen(c, 1));
                    q.drawLine(a, b);
                }
    }
    p.save();
    p.setClipRect(r);
    p.drawPixmap(r.topLeft(), cache.lines);
    const auto at = [&](float x, float y) { return QPointF(r.left() + (x - cx) * scale + r.width() / 2.0, r.top() + (y - cy) * scale + r.height() / 2.0); };
    const QFontMetrics fm(p.font());
    std::vector<QRect> taken;
    for (const auto& s : m.spots) {
        const QPointF c = at(s.x, s.y);
        if (!r.contains(c.toPoint())) continue;
        const QColor colour = s.exit ? QColor(120, 190, 240) : QColor(255, 206, 84);
        const bool here = band < 0 || s.exit || m.bandAt(s.z) == band;
        p.setPen(Qt::NoPen);
        p.setBrush(here ? colour : QColor(colour.red(), colour.green(), colour.blue(), 90));
        p.drawEllipse(c, 3, 3);
        if (!here) continue;
        QRect box(QPoint(static_cast<int>(c.x()) + 5, static_cast<int>(c.y()) - fm.height() / 2), QSize(fm.horizontalAdvance(s.name), fm.height()));
        if (box.right() > r.right()) box.moveRight(static_cast<int>(c.x()) - 5);
        if (std::any_of(taken.begin(), taken.end(), [&](const QRect& t) { return t.intersects(box); })) continue;  // its dot still shows
        taken.push_back(box);
        p.setPen(colour);
        p.drawText(box, Qt::AlignVCenter | Qt::AlignLeft, s.name);
    }
    if (you) {
        const QPointF c = at(you->x, you->y);
        p.setPen(QPen(Qt::white, 1.5));
        p.setBrush(QColor(224, 96, 94));
        p.drawEllipse(c, 5, 5);
    }
    p.restore();
}

}  // namespace eqb::ui
