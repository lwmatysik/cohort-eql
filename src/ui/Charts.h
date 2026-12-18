#pragma once
// Dashboard building blocks, painted by hand: a card container, a stat tile, a time-series chart
// and a mini bar chart. Small and cheap - no charting module, nothing that animates.

#include <QColor>
#include <QFrame>
#include <QPixmap>
#include <QWidget>

#include <functional>
#include <memory>
#include <vector>

class QLabel;
class QVBoxLayout;

namespace eqb::ui {

class GpuCanvas;

// Chart colours. Validated pairs (CVD and normal-vision separation, contrast) for the dark and light
// surfaces; "You" is the same yellow in the meter, the overlay and every chart.
namespace colours {
QColor you();          // you and your pets
QColor taken();        // damage taken
QColor group();        // the rest of your side
QColor xp();           // experience
QColor categorical(int slot);  // other actors, fixed order
QColor text();
QColor textDim();
QColor grid();
QColor surface();      // card background
QColor raised();       // stat tile / tooltip background
}  // namespace colours

// A titled panel. Title in small caps at the top-left, an optional link at the top-right.
class Card : public QFrame {
    Q_OBJECT
public:
    explicit Card(const QString& title, QWidget* parent = nullptr);
    QVBoxLayout* body() const { return body_; }
    void setLink(const QString& text);  // shows a clickable link; emits linkActivated()
    void setTitle(const QString& title);
    void setNote(const QString& text);  // plain text at the top-right, where a link would go

signals:
    void linkActivated();

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QVBoxLayout* body_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* link_ = nullptr;
};

// One number with its caption underneath: "1h 26m / played".
class StatTile : public QWidget {
public:
    explicit StatTile(QWidget* parent = nullptr);
    void set(const QString& value, const QString& label, const QString& tooltip = {});
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString value_, label_;
};

// Values over time on one axis: area for the lead series, lines for the rest, a legend when there
// is more than one series, and a crosshair readout of every series under the pointer.
class TimeChart : public QWidget {
public:
    struct Series {
        QString name;
        QColor colour;
        std::vector<double> values;  // one per second
        bool area = false;
    };
    explicit TimeChart(QWidget* parent = nullptr);
    ~TimeChart() override;
    void setData(std::vector<Series> series, const QString& unit);
    void setEmptyText(const QString& t);
    // How an x index reads on the axis and in the readout (default: elapsed m:ss).
    void setXLabel(std::function<QString(int)> f) { xLabel_ = std::move(f), dirty_ = true; }
    QSize sizeHint() const override { return QSize(600, 190); }

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void changeEvent(QEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    QRectF plotRect() const;
    void paintChart(QPainter& p);  // everything but the hover readout
    // The series' lines and areas drawn by the GPU onto `p`; false to draw them on the CPU.
    bool paintSeriesGpu(QPainter& p, const QRectF& pr);
    std::vector<Series> series_;
    QString unit_, empty_;
    std::function<QString(int)> xLabel_;
    double yMax_ = 1;
    int n_ = 0;
    int hover_ = -1;
    // The chart drawn once per change of data, size or look: a live fight repaints it every tick
    // and hovering on every mouse move, and stroking its antialiased lines is the costly part.
    QPixmap cache_;
    bool dirty_ = true;
#ifdef EQB_GPU
    std::unique_ptr<GpuCanvas> gpu_;
#endif
};

// A handful of bars from a common baseline, each with its own hover tooltip.
class MiniBars : public QWidget {
public:
    struct Bar {
        double value = 0;
        QString tip;
    };
    explicit MiniBars(QWidget* parent = nullptr);
    void setBars(std::vector<Bar> bars, const QColor& colour);
    QSize sizeHint() const override { return QSize(240, 56); }

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    QRectF barRect(int i) const;
    std::vector<Bar> bars_;
    QColor colour_;
    int hover_ = -1;
};

// One whole split into parts: a tall bar of blocks, each block's share printed inside when it fits,
// a wrapping legend underneath, and a hover readout of name, amount and share.
class SegmentBar : public QWidget {
public:
    struct Segment {
        QString name;
        double value = 0;
        QColor colour;
        QString amount;  // how the value reads ("1,404")
    };
    explicit SegmentBar(QWidget* parent = nullptr);
    void setSegments(std::vector<Segment> segs);
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override { return QSize(300, heightForWidth(300)); }

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    std::vector<QRectF> blocks(double width) const;
    int legendHeight(int width) const;
    std::vector<Segment> segs_;
    int hover_ = -1;
};

// Lines over a shared x and y: a few coloured series with their names at their ends, the rest in grey;
// a legend; a crosshair that reads out each series' point nearest the pointer.
class LineChart : public QWidget {
public:
    struct Series {
        QString name;
        QColor colour;  // invalid: a grey background series
        std::vector<QPointF> points;  // by x; a NaN y breaks the line there
    };
    explicit LineChart(QWidget* parent = nullptr);
    ~LineChart() override;
    void setData(std::vector<Series> series);
    void setEmptyText(const QString& t) { empty_ = t, dirty_ = true, update(); }
    void setAxisLabels(std::function<QString(double)> x, std::function<QString(double)> y) {
        xText_ = std::move(x), yText_ = std::move(y), dirty_ = true;
    }
    void setXTitle(const QString& t) { xTitle_ = t, dirty_ = true; }
    void setGreyName(const QString& t) { greyName_ = t, dirty_ = true; }  // the legend's entry for the grey series
    // A point as the readout says it (default: the y label).
    void setReadout(std::function<QString(const Series&, QPointF)> f) { readout_ = std::move(f); }
    QSize sizeHint() const override { return QSize(600, 260); }

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void changeEvent(QEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    QRectF plotRect() const;
    QPointF map(QPointF v, const QRectF& r) const;
    int legendHeight() const;
    void paintChart(QPainter& p);  // everything but the hover readout
    void paintLines(QPainter& p, const QRectF& r);
    std::vector<Series> series_;
    QString empty_, xTitle_, greyName_;
    std::function<QString(double)> xText_, yText_;
    std::function<QString(const Series&, QPointF)> readout_;
    double x0_ = 0, x1_ = 1, y0_ = 0, y1_ = 1, xStep_ = 1, yStep_ = 1;
    double hoverX_ = -1;  // in pixels; < 0: none
    // Drawn once per change of data, size or look; hovering only draws the readout over it (the
    // levelling chart has a grey line per level, all stroked again on every mouse move before).
    QPixmap cache_;
    bool dirty_ = true;
#ifdef EQB_GPU
    std::unique_ptr<GpuCanvas> gpu_;
#endif
};

}  // namespace eqb::ui
