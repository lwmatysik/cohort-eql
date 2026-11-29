#pragma once
#include <QColor>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <vector>

namespace eqb::ui {

// One lane per player across a fight: their damage (or healing) each second as a column strip,
// with what they did on top - casts, procs - and what happened to everyone - kills, deaths,
// stance and invocation changes. Hover reads out a second across every lane; click jumps the
// combat log to it.
class TimelineView : public QWidget {
public:
    struct Lane {
        QString label;
        QString detail;  // right-aligned under the label: "5.8k  117 dps"
        QColor colour;
        std::vector<int32_t> values;  // per second
    };
    enum class MarkKind { Cast, Proc, Kill, Death };
    struct Mark {
        int second = 0;
        int lane = -1;  // -1: the whole fight (kills, deaths)
        MarkKind kind = MarkKind::Cast;
        QString text;
    };
    struct State {
        int second = 0;
        bool invocation = false;
        QString name;
    };

    explicit TimelineView(QWidget* parent = nullptr);
    void setData(std::vector<Lane> lanes, int seconds, std::vector<Mark> marks, std::vector<State> states, const QString& unit);
    void clear(const QString& message);

    std::function<void(int second)> onSecondClicked;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return QSize(400, 120); }

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QRectF plotRect() const;
    int bandHeight() const;
    int laneHeight() const;
    int laneTop(int lane) const;
    int secondAt(double x) const;

    std::vector<Lane> lanes_;
    std::vector<Mark> marks_;
    std::vector<State> states_;
    QString unit_, message_;
    int seconds_ = 0;
    double max_ = 1;
    int hover_ = -1;
};

}  // namespace eqb::ui
