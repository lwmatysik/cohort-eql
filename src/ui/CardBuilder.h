#pragma once
// Combat > Share > Customize Infographic: the infographic as it will look, with its blocks to drag
// about, widen, add and remove, and the fight's screenshot to choose and crop. The layout is kept
// for every fight; the screenshot is this fight's only.
#include <QDialog>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <vector>

#include "ui/FightCard.h"

class QListWidget;
class QMimeData;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

namespace eqb::ui {

// Screenshots the game took: `during` the fight (a little after counts), and the latest otherwise.
struct Screenshots {
    QStringList during, latest;  // newest first
    bool operator==(const Screenshots&) const = default;
    // Every character's screenshots are in one folder: those `during` are the ones this log says were
    // taken by its character.
    static Screenshots find(const QString& logPath, int64_t start, int64_t end);
};
// A picture from a file, turned upright and no larger than it needs to be; null if it isn't one.
QImage loadPicture(const QString& path);

class CardCanvas;

class CardBuilder : public QDialog {
    Q_OBJECT
public:
    // `shots` is asked again while the window is open: the game may take one meanwhile.
    CardBuilder(FightCard fight, CardPicture picture, std::function<Screenshots()> shots, QString fileName, QWidget* parent);
    static card::Layout savedLayout();
    const CardPicture& picture() const { return pic_; }
    void captureForTour(const QString& prefix);  // screenshot tour only

signals:
    void pictureChanged(const eqb::ui::CardPicture& picture);

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    friend class CardCanvas;
    void change(card::Layout next, int select, const QString& merge = {});  // merge: one undo step with the last of that name
    void step(bool back);
    void refresh();                 // the drawing, after any change
    void select(int block);
    void showOptions();
    void fitSide();
    void add(card::Type type, int at);
    void addAtEnd(card::Type type);  // above Cohort's line
    void move(int from, int before);
    void remove(int block);
    bool takePicture(const QImage& image);  // adds its block if there's none
    bool openPicture(const QString& path);
    bool pasteFrom(const QMimeData* data);
    void choosePicture(QWidget* from);
    void lookForShots();
    bool fillIn();  // this fight's newest screenshot, into a layout with an empty place for it
    void saveFile();

    FightCard fight_;
    CardPicture pic_;
    std::function<Screenshots()> findShots_;
    Screenshots shots_;
    QString offered_;  // the last one put in by itself: removed, it stays out
    QString fileName_;
    card::Layout layout_;
    std::vector<card::Layout> undo_, redo_;
    QString lastMerge_;
    int selected_ = -1;

    CardCanvas* canvas_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QVBoxLayout* optionsHost_ = nullptr;
    QWidget* options_ = nullptr;
    QPushButton* undoBtn_ = nullptr;
    QPushButton* redoBtn_ = nullptr;
    QPushButton* copyBtn_ = nullptr;
};

}  // namespace eqb::ui
