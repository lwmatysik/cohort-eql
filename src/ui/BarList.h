#pragma once
#include <QAbstractScrollArea>
#include <QColor>

#include <vector>

namespace eqb::ui {

// A Details!-style meter: one row per actor, bar length proportional to its value. Custom-drawn
// because item views can't draw bars cheaply, and the overlay repaints it twice a second.
class BarList : public QAbstractScrollArea {
    Q_OBJECT
public:
    struct Row {
        QString left;
        QString right;
        double value = 0;
        QColor colour;
        QString key;  // identifies the row across updates (actor name)
    };

    // `overlay` = transparent background, no scrollbar, mouse passes through to the parent.
    explicit BarList(QWidget* parent = nullptr, bool overlay = false);

    void setRows(std::vector<Row> rows);
    const std::vector<Row>& rows() const { return rows_; }
    QString selectedKey() const { return selectedKey_; }
    void setSelectedKey(const QString& k);
    void setMaxRows(int n) { maxRows_ = n; }
    QString keyAt(const QPoint& viewportPos) const;
    void setBackground(const QColor& c) { bg_ = c; viewport()->update(); }  // default: the list base colour

    QSize sizeHint() const override;

signals:
    void selected(const QString& key);
    void contextRequested(const QString& key, const QPoint& globalPos);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    int rowHeight() const;
    int shownRows() const;
    void updateScroll();

    std::vector<Row> rows_;
    QString selectedKey_;
    bool overlay_;
    int maxRows_ = 0;
    QColor bg_;
};

}  // namespace eqb::ui
