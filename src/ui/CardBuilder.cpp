#include "ui/CardBuilder.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>

#include "core/Timestamp.h"
#include "ui/Util.h"

namespace eqb::ui {

using card::Block;
using card::Type;

namespace {
constexpr const char* kMime = "application/x-cohort-card-block";
constexpr const char* kKey = "Combat/Infographic";

// The blocks to drag in.
class Palette : public QListWidget {
public:
    Palette() {
        for (int i = 0; i < card::kTypes; ++i) {
            auto* item = new QListWidgetItem(card::typeName(static_cast<Type>(i)), this);
            item->setToolTip(card::typeHelp(static_cast<Type>(i)));
            item->setData(Qt::UserRole, i);
        }
        setDragEnabled(true);
        setDragDropMode(DragOnly);
    }

protected:
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
        if (items.isEmpty()) return nullptr;
        auto* m = new QMimeData;
        m->setData(kMime, QByteArray::number(items.front()->data(Qt::UserRole).toInt()));
        return m;
    }
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
};

int blockTypeIn(const QMimeData* m) {
    if (!m->hasFormat(kMime)) return -1;
    bool ok = false;
    const int t = m->data(kMime).toInt(&ok);
    return ok && t >= 0 && t < card::kTypes ? t : -1;
}
bool mayBePicture(const QMimeData* m) {
    return m && (m->hasImage() || (m->hasUrls() && m->urls().front().isLocalFile()));
}

// Whether the log has the game's "Taking a screenshot..." within a few seconds of t. Found by
// halving: logs run to hundreds of megabytes.
bool tookScreenshot(QFile& log, int64_t t) {
    constexpr qint64 kBlock = 16384;
    constexpr int64_t kNear = 3;
    TimestampParser parser;
    const auto stamp = [&](const QByteArray& b, qsizetype at) -> int64_t {  // "[Wed Dec 23 14:20:32 2026] ..."
        if (b.size() < at + 26 || b[at] != '[' || b[at + 25] != ']') return 0;
        return parser.parse(std::string_view(b.constData() + at + 1, 24));
    };
    // The first time in the block at `from`, or 0.
    const auto timeAt = [&](qint64 from) -> int64_t {
        if (!log.seek(from)) return 0;
        const QByteArray b = log.read(kBlock);
        for (qsizetype at = from == 0 ? 0 : b.indexOf('\n') + 1; at < b.size();) {
            if (const int64_t ts = stamp(b, at); ts > 0) return ts;
            const qsizetype next = b.indexOf('\n', at);
            if (next < 0) break;
            at = next + 1;
        }
        return 0;
    };
    qint64 lo = 0, hi = log.size();
    while (hi - lo > kBlock) {
        const qint64 mid = lo + (hi - lo) / 2;
        const int64_t ts = timeAt(mid);
        (ts > 0 && ts < t - kNear ? lo : hi) = mid;
    }
    if (!log.seek(lo)) return false;
    if (lo > 0) log.readLine();
    while (!log.atEnd()) {
        const QByteArray line = log.readLine();
        const int64_t ts = stamp(line, 0);
        if (ts > t + kNear) return false;
        if (ts >= t - kNear && line.mid(26).startsWith(" Taking a screenshot")) return true;
    }
    return false;
}
}  // namespace

Screenshots Screenshots::find(const QString& logPath, int64_t start, int64_t end) {
    Screenshots out;
    if (logPath.isEmpty()) return out;
    QDir dir(QFileInfo(logPath).absoluteDir().filePath("../Screenshots"));
    const auto files = dir.entryInfoList({"*.jpg", "*.jpeg", "*.png", "*.bmp", "*.tga"}, QDir::Files | QDir::Readable, QDir::Time);
    QFile log(logPath);
    const bool readable = log.open(QIODevice::ReadOnly);
    for (const QFileInfo& f : files) {
        const int64_t t = f.lastModified().toSecsSinceEpoch();
        if (start > 0 && t >= start && t <= end + 60 && out.during.size() < 12 && readable && tookScreenshot(log, t)) {
            out.during << f.absoluteFilePath();
        } else if (out.latest.size() < 8) {
            out.latest << f.absoluteFilePath();
        }
    }
    return out;
}

QImage loadPicture(const QString& path) {
    QImageReader r(path);
    r.setAutoTransform(true);
    constexpr QSize most(3000, 3000);
    if (const QSize s = r.size(); s.isValid() && (s.width() > most.width() || s.height() > most.height()))
        r.setScaledSize(s.scaled(most, Qt::KeepAspectRatio));
    return r.read();
}

// The infographic, scaled to the room there is.
class CardCanvas : public QWidget {
public:
    explicit CardCanvas(CardBuilder& b) : b_(b) {
        setAcceptDrops(true);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(QObject::tr("The infographic's blocks"));
    }
    void redraw() {
        const int w = std::max(200, width());
        CardPreview pre;
        pre.scale = w * devicePixelRatioF() / kCardWidth;
        img_ = renderFightCard(b_.fight_, b_.layout_, b_.pic_, &pre);
        img_.setDevicePixelRatio(devicePixelRatioF());
        rects_ = std::move(pre.blocks);
        CardPicture now = b_.pic_;
        now.seen = true;
        now.block = pre.pictureBlock;
        now.page = pre.picturePage;
        if (!now.image.isNull() && !(now.seen == b_.pic_.seen && now.block == b_.pic_.block && now.page == b_.pic_.page)) {
            b_.pic_ = std::move(now);
            emit b_.pictureChanged(b_.pic_);
        }
        setFixedHeight(static_cast<int>(std::lround(img_.height() / devicePixelRatioF())));
        update();
    }
    QRect blockRect(int i) const {
        return i >= 0 && i < static_cast<int>(rects_.size()) ? toView(rects_[static_cast<size_t>(i)]) : QRect();
    }
    void showMarker(const QPoint& at) {
        drop_ = card::dropAt(rects_, b_.layout_.blocks, toCard(at));
        dropping_ = true;
        update();
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        if (e->size().width() != e->oldSize().width()) QTimer::singleShot(0, this, [this] { redraw(); });
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.drawImage(QPoint(0, 0), img_);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor c = b_.layout_.accent;
        auto frame = [&](int i, Qt::PenStyle style) {
            const QRect r = blockRect(i);
            if (r.isNull()) return;
            p.setPen(QPen(c, 2, style));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(-4, -4, 4, 4), 6, 6);
        };
        if (hover_ != b_.selected_ && !dropping_) frame(hover_, Qt::DotLine);
        frame(b_.selected_, Qt::SolidLine);
        if (const QRect g = grip(b_.selected_); !g.isNull()) {
            p.setPen(QPen(QColor(0, 0, 0, 160), 1));
            p.setBrush(c);
            p.drawRoundedRect(g, 4, 4);
        }
        if (dropping_ && !drop_.marker.isNull()) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor("#ffffff"));
            QRect m = toView(drop_.marker);
            m.setWidth(std::max(4, m.width()));
            m.setHeight(std::max(4, m.height()));
            p.drawRoundedRect(m, 2, 2);
        }
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        const QPoint at = e->position().toPoint();
        press_ = at;
        if (grip(b_.selected_).adjusted(-5, -5, 5, 5).contains(at)) {
            sizing_ = true;
            return;
        }
        held_ = blockAt(at);
        b_.select(held_);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        const QPoint at = e->position().toPoint();
        if (sizing_) {
            const int i = b_.selected_;
            const QRect r = blockRect(i);
            if (r.isNull()) return;
            const double column = static_cast<double>(width()) * (kCardWidth - 80) / kCardWidth / card::kColumns;
            card::Layout l = b_.layout_;
            const int span = card::nearestSpan(l.blocks[i].type, (at.x() - r.left()) / column);
            if (span != l.blocks[i].span) {
                l.blocks[i].span = span;
                b_.change(l, i, "size");
            }
            return;
        }
        if (held_ >= 0 && (dropping_ || (at - press_).manhattanLength() >= QApplication::startDragDistance())) {
            setCursor(Qt::ClosedHandCursor);
            showMarker(at);
            b_.scroll_->ensureVisible(at.x(), at.y(), 0, 40);
            return;
        }
        const int over = blockAt(at);
        if (over != hover_) {
            hover_ = over;
            update();
        }
        setCursor(grip(b_.selected_).adjusted(-5, -5, 5, 5).contains(at) ? Qt::SizeHorCursor : over >= 0 ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        const int from = std::exchange(held_, -1);
        const bool drop = std::exchange(dropping_, false);
        if (std::exchange(sizing_, false)) b_.lastMerge_.clear();
        setCursor(Qt::ArrowCursor);
        if (drop && from >= 0) b_.move(from, drop_.index);
        update();
    }
    void leaveEvent(QEvent*) override {
        hover_ = -1;
        update();
    }
    void contextMenuEvent(QContextMenuEvent* e) override {
        const int i = blockAt(e->pos());
        if (i < 0) return;
        b_.select(i);
        QMenu menu(this);
        menu.addAction(QObject::tr("Remove"), this, [this, i] { b_.remove(i); });
        menu.exec(e->globalPos());
    }
    void dragEnterEvent(QDragEnterEvent* e) override {
        if (blockTypeIn(e->mimeData()) >= 0 || mayBePicture(e->mimeData())) e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* e) override {
        const QPoint at = e->position().toPoint();
        if (blockTypeIn(e->mimeData()) >= 0) showMarker(at);
        b_.scroll_->ensureVisible(at.x(), at.y(), 0, 40);
        e->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent*) override {
        dropping_ = false;
        update();
    }
    void dropEvent(QDropEvent* e) override {
        dropping_ = false;
        update();
        if (const int t = blockTypeIn(e->mimeData()); t >= 0) {
            b_.add(static_cast<Type>(t), card::dropAt(rects_, b_.layout_.blocks, toCard(e->position().toPoint())).index);
            e->acceptProposedAction();
        } else if (b_.pasteFrom(e->mimeData())) {
            e->acceptProposedAction();
        }
    }

private:
    double scale() const { return static_cast<double>(width()) / kCardWidth; }
    QRect toView(const QRect& r) const {
        const double s = scale();
        return QRectF(r.x() * s, r.y() * s, r.width() * s, r.height() * s).toRect();
    }
    QPoint toCard(const QPoint& v) const { return (QPointF(v) / scale()).toPoint(); }
    int blockAt(const QPoint& at) const {
        for (int i = 0; i < static_cast<int>(rects_.size()); ++i)
            if (blockRect(i).adjusted(-3, -3, 3, 3).contains(at)) return i;
        return -1;
    }
    QRect grip(int i) const {
        const QRect r = blockRect(i);
        return r.isNull() ? QRect() : QRect(r.right() - 1, r.center().y() - 14, 9, 28);
    }

    CardBuilder& b_;
    QImage img_;
    std::vector<QRect> rects_;  // the blocks, as the card is laid out
    QPoint press_;
    int held_ = -1, hover_ = -1;
    bool dropping_ = false, sizing_ = false;
    card::Drop drop_;
};

card::Layout CardBuilder::savedLayout() { return card::load(settings().value(kKey).toByteArray()); }

CardBuilder::CardBuilder(FightCard fight, CardPicture picture, std::function<Screenshots()> shots, QString fileName, QWidget* parent)
    : QDialog(parent), fight_(std::move(fight)), pic_(std::move(picture)), findShots_(std::move(shots)), fileName_(std::move(fileName)), layout_(savedLayout()) {
    setWindowTitle(tr("Customize Infographic"));
    setAcceptDrops(true);
    resize(1240, 820);
    auto* outer = new QVBoxLayout(this);
    auto* cols = new QHBoxLayout;
    outer->addLayout(cols, 1);

    auto* left = new QVBoxLayout;
    left->addWidget(new QLabel(tr("<b>Blocks</b>")));
    auto* palette = new Palette;
    palette->setFixedWidth(170);
    left->addWidget(palette, 1);
    auto* hint = new QLabel(tr("Drag one onto the picture, or double-click it. Drag a block to move it, its right edge to widen it; Delete removes it."));
    hint->setWordWrap(true);
    hint->setFixedWidth(170);
    hint->setForegroundRole(QPalette::PlaceholderText);
    left->addWidget(hint);
    cols->addLayout(left);

    canvas_ = new CardCanvas(*this);
    scroll_ = new QScrollArea;
    scroll_->setWidget(canvas_);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);  // (its coming and going would change the scale)
    cols->addWidget(scroll_, 1);

    auto* right = new QWidget;
    right->setObjectName("side");
    optionsHost_ = new QVBoxLayout(right);
    optionsHost_->setContentsMargins(0, 0, 0, 0);

    // The whole picture's own options.
    optionsHost_->addWidget(new QLabel(tr("<b>The whole picture</b>")));
    auto* form = new QFormLayout;
    auto* backdrop = new QComboBox;
    backdrop->setObjectName("backdrop");
    for (const auto& [id, name] : card::backdrops()) backdrop->addItem(name, id);
    form->addRow(tr("Background"), backdrop);
    auto* colour = new QPushButton(tr("Choose..."));
    colour->setObjectName("accent");
    form->addRow(tr("Your colour"), colour);
    optionsHost_->addLayout(form);
    auto* hide = new QCheckBox(tr("Hide other players' names"));
    hide->setObjectName("hideNames");
    optionsHost_->addWidget(hide);
    optionsHost_->addSpacing(12);
    options_ = new QWidget;
    optionsHost_->addWidget(options_);
    optionsHost_->addStretch(1);
    cols->addWidget(right);
    connect(backdrop, &QComboBox::activated, this, [this, backdrop] {
        card::Layout l = layout_;
        l.backdrop = backdrop->currentData().toString();
        change(l, selected_);
    });
    connect(colour, &QPushButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(layout_.accent, this, tr("Your colour"));
        if (!c.isValid()) return;
        card::Layout l = layout_;
        l.accent = c;
        change(l, selected_);
    });
    connect(hide, &QCheckBox::clicked, this, [this](bool on) {
        card::Layout l = layout_;
        l.hideNames = on;
        change(l, selected_);
    });

    auto* bottom = new QHBoxLayout;
    undoBtn_ = new QPushButton(tr("Undo"));
    redoBtn_ = new QPushButton(tr("Redo"));
    auto* reset = new QPushButton(tr("Standard Layout"));
    reset->setToolTip(tr("Back to how the infographic comes (Undo brings yours back)"));
    copyBtn_ = new QPushButton(tr("Copy Picture"));
    auto* save = new QPushButton(tr("Save Picture..."));
    auto* close = new QPushButton(tr("Close"));
    for (auto* b : {undoBtn_, redoBtn_, reset}) bottom->addWidget(b);
    bottom->addStretch(1);
    for (auto* b : {copyBtn_, save, close}) bottom->addWidget(b);
    for (auto* b : findChildren<QPushButton*>()) b->setAutoDefault(false);  // (Enter in a field isn't a click on one)
    for (auto* b : {undoBtn_, redoBtn_, reset, copyBtn_, save, close}) b->setAutoDefault(false);
    outer->addLayout(bottom);
    connect(undoBtn_, &QPushButton::clicked, this, [this] { step(true); });
    connect(redoBtn_, &QPushButton::clicked, this, [this] { step(false); });
    connect(reset, &QPushButton::clicked, this, [this] {
        card::Layout l = card::standard();
        l.hideNames = layout_.hideNames;  // (names you hid stay hidden)
        change(l, -1);
    });
    connect(copyBtn_, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setImage(renderFightCard(fight_, layout_, pic_));
        copyBtn_->setText(tr("Copied"));
        QTimer::singleShot(1500, copyBtn_, [this] { copyBtn_->setText(tr("Copy Picture")); });
    });
    connect(save, &QPushButton::clicked, this, &CardBuilder::saveFile);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(palette, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) { addAtEnd(static_cast<Type>(item->data(Qt::UserRole).toInt())); });

    if (findShots_) shots_ = findShots_();
    fillIn();
    if (!pic_.image.isNull()) QTimer::singleShot(0, this, [this] { emit pictureChanged(pic_); });  // (once someone's listening)
    refresh();
    showOptions();
    auto* look = new QTimer(this);
    connect(look, &QTimer::timeout, this, &CardBuilder::lookForShots);
    look->start(1000);
}

// A screenshot from this very fight goes in by itself if the layout has a place for one - here,
// where it's seen before it's shared.
bool CardBuilder::fillIn() {
    const bool wants = std::any_of(layout_.blocks.begin(), layout_.blocks.end(), [](const Block& b) { return b.type == Type::Picture; });
    if (!pic_.image.isNull() || !wants || shots_.during.isEmpty() || shots_.during.front() == offered_) return false;
    // (Not one the game may still be writing.)
    const qint64 age = QFileInfo(shots_.during.front()).lastModified().msecsTo(QDateTime::currentDateTime());
    if (age >= 0 && age < 1000) return false;
    offered_ = shots_.during.front();
    pic_ = CardPicture{loadPicture(offered_)};
    return !pic_.image.isNull();
}

void CardBuilder::lookForShots() {
    if (!findShots_) return;
    Screenshots now = findShots_();
    const bool changed = !(now == shots_);
    shots_ = std::move(now);
    const bool filled = fillIn();
    if (filled) {
        emit pictureChanged(pic_);
        refresh();
    }
    // (Another block's options stay as they are: you may be typing in them.)
    const bool none = selected_ < 0 || selected_ >= layout_.blocks.size();
    if ((changed && none) || (filled && (none || layout_.blocks[selected_].type == Type::Picture))) showOptions();
}

void CardBuilder::change(card::Layout next, int select, const QString& merge) {
    next = card::clean(next);
    if (!(next == layout_)) {
        if (merge.isEmpty() || merge != lastMerge_) {
            undo_.push_back(layout_);
            if (undo_.size() > 100) undo_.erase(undo_.begin());
        }
        redo_.clear();
        layout_ = std::move(next);
        settings().setValue(kKey, card::save(layout_));
    }
    lastMerge_ = merge;
    const bool other = select != selected_ || merge.isEmpty();
    selected_ = select < layout_.blocks.size() ? select : -1;
    refresh();
    if (other || merge == "size") showOptions();  // (not while a field in it is being typed in)
}

void CardBuilder::step(bool back) {
    auto& from = back ? undo_ : redo_;
    auto& to = back ? redo_ : undo_;
    if (from.empty()) return;
    to.push_back(layout_);
    layout_ = from.back();
    from.pop_back();
    settings().setValue(kKey, card::save(layout_));
    lastMerge_.clear();
    selected_ = -1;
    refresh();
    showOptions();
}

void CardBuilder::refresh() {
    canvas_->redraw();
    undoBtn_->setEnabled(!undo_.empty());
    redoBtn_->setEnabled(!redo_.empty());
    auto* backdrop = findChild<QComboBox*>("backdrop");
    backdrop->setCurrentIndex(std::max(0, backdrop->findData(layout_.backdrop)));
    findChild<QCheckBox*>("hideNames")->setChecked(layout_.hideNames);
    QPixmap swatch(16, 16);
    swatch.fill(layout_.accent);
    findChild<QPushButton*>("accent")->setIcon(swatch);
}

void CardBuilder::select(int block) {
    lastMerge_.clear();
    if (block == selected_) return;
    selected_ = block;
    canvas_->update();
    showOptions();
}

void CardBuilder::add(Type type, int at) {
    card::Layout l = layout_;
    if (type == Type::Picture)  // there's one screenshot: it moves here instead
        for (int i = 0; i < l.blocks.size(); ++i)
            if (l.blocks[i].type == type) return move(i, at);
    if (l.blocks.size() >= card::kMaxBlocks) return;
    Block b = card::defaultBlock(type);
    if (type == Type::Number)  // one that isn't there yet
        for (const auto& [id, name] : card::modes(type))
            if (std::none_of(l.blocks.begin(), l.blocks.end(), [&](const Block& o) { return o.type == type && o.mode == id; })) {
                b.mode = id;
                break;
            }
    at = std::clamp(at, 0, static_cast<int>(l.blocks.size()));
    l.blocks.insert(at, b);
    change(l, at);
}

void CardBuilder::addAtEnd(Type type) {
    const auto n = static_cast<int>(layout_.blocks.size());
    add(type, n > 0 && layout_.blocks.back().type == Type::Credit ? n - 1 : n);
    canvas_->setFocus();
    scroll_->ensureVisible(0, canvas_->blockRect(selected_).center().y(), 0, 200);
}

void CardBuilder::move(int from, int before) {
    if (from < 0 || from >= layout_.blocks.size()) return;
    const int to = std::clamp(before > from ? before - 1 : before, 0, static_cast<int>(layout_.blocks.size()) - 1);
    card::Layout l = layout_;
    l.blocks.move(from, to);
    change(l, to);
}

void CardBuilder::remove(int block) {
    if (block < 0 || block >= layout_.blocks.size()) return;
    card::Layout l = layout_;
    l.blocks.removeAt(block);
    change(l, -1);
}

bool CardBuilder::takePicture(const QImage& image) {
    if (image.isNull()) return false;
    pic_ = CardPicture{image};
    emit pictureChanged(pic_);
    int at = -1;
    for (int i = 0; i < layout_.blocks.size(); ++i)
        if (layout_.blocks[i].type == Type::Picture) at = i;
    if (at < 0 && layout_.backdrop != "picture") {
        add(Type::Picture, !layout_.blocks.isEmpty() && layout_.blocks.front().type == Type::Title ? 1 : 0);
    } else {
        selected_ = at;
        refresh();
        showOptions();
    }
    return true;
}

bool CardBuilder::openPicture(const QString& path) {
    if (takePicture(loadPicture(path))) return true;
    QMessageBox::warning(this, tr("Screenshot"), tr("%1 isn't a picture Cohort can read.").arg(QFileInfo(path).fileName()));
    return false;
}

bool CardBuilder::pasteFrom(const QMimeData* from) {
    if (!from) return false;
    if (from->hasUrls() && from->urls().front().isLocalFile()) return openPicture(from->urls().front().toLocalFile());
    return from->hasImage() && takePicture(qvariant_cast<QImage>(from->imageData()));
}

void CardBuilder::choosePicture(QWidget* from) {
    lookForShots();
    QMenu menu(this);
    QString picked;
    auto list = [&](const QString& title, const QStringList& files) {
        if (files.isEmpty()) return;
        menu.addSection(title);
        for (const QString& f : files) {
            QImageReader r(f);
            if (const QSize s = r.size(); s.isValid()) r.setScaledSize(s.scaled(128, 72, Qt::KeepAspectRatio));
            // (A button: menus draw an action's own picture at the size of an icon.)
            auto* b = new QPushButton(QIcon(QPixmap::fromImage(r.read())), dateTime(QFileInfo(f).lastModified().toSecsSinceEpoch()));
            b->setObjectName("shot");
            b->setFlat(true);
            b->setIconSize({128, 72});
            b->setMinimumHeight(80);
            connect(b, &QPushButton::clicked, &menu, [&menu, &picked, f] {
                picked = f;
                menu.close();
            });
            auto* a = new QWidgetAction(&menu);
            a->setDefaultWidget(b);
            menu.addAction(a);
        }
    };
    list(tr("Taken during this fight"), shots_.during);
    list(tr("The game's latest screenshots"), shots_.latest);
    menu.addSeparator();
    QAction* paste = menu.addAction(tr("Paste"), this, [this] { pasteFrom(QApplication::clipboard()->mimeData()); });
    const QMimeData* clip = QApplication::clipboard()->mimeData();
    paste->setEnabled(clip && mayBePicture(clip));
    menu.addAction(tr("From a File..."), this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Choose a screenshot"), {}, tr("Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.tga)"));
        if (!path.isEmpty()) openPicture(path);
    });
    menu.exec(from->mapToGlobal(QPoint(0, from->height())));
    if (!picked.isEmpty()) openPicture(picked);
}

void CardBuilder::saveFile() {
    // As it is now: the builder goes on looking for screenshots while you choose where to save it.
    const FightCard fight = fight_;
    const card::Layout layout = layout_;
    const CardPicture pic = pic_;
    // With a screenshot in it a PNG runs to several megabytes; a JPEG is a tenth of that.
    const bool photo = !pic.image.isNull();
    const QString png = tr("PNG pictures (*.png)"), jpg = tr("JPEG pictures (*.jpg)");
    QString filter = photo ? jpg : png;
    QString path = QFileDialog::getSaveFileName(this, tr("Save infographic"), QFileInfo(fileName_).completeBaseName() + (photo ? ".jpg" : ".png"),
                                                photo ? jpg + ";;" + png : png + ";;" + jpg, &filter);
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += filter == jpg ? ".jpg" : ".png";
    if (!renderFightCard(fight, layout, pic).save(path, nullptr, QFileInfo(path).suffix().toLower().startsWith("jp") ? 92 : -1))
        QMessageBox::warning(this, tr("Save infographic"), tr("Couldn't save %1.").arg(path));
}

void CardBuilder::showOptions() {
    // Built anew for each block: each kind has its own.
    options_->hide();
    options_->deleteLater();
    options_ = new QWidget;
    optionsHost_->insertWidget(optionsHost_->count() - 1, options_);
    auto* col = new QVBoxLayout(options_);
    col->setContentsMargins(0, 0, 0, 0);
    const int i = selected_;
    if (i < 0 || i >= layout_.blocks.size()) {
        auto* l = new QLabel(tr("Click a block for its options."));
        l->setForegroundRole(QPalette::PlaceholderText);
        col->addWidget(l);
        if (pic_.image.isNull() && !shots_.during.isEmpty()) {
            auto* use = new QPushButton(tr("Add This Fight's Screenshot"));
            use->setAutoDefault(false);
            use->setToolTip(tr("The game took one during this fight"));
            col->addWidget(use);
            connect(use, &QPushButton::clicked, this, [this] { openPicture(shots_.during.front()); });
        }
        fitSide();
        return;
    }
    const Block b = layout_.blocks[i];
    col->addWidget(new QLabel("<b>" + card::typeName(b.type) + "</b>"));
    auto* help = new QLabel(card::typeHelp(b.type));
    help->setWordWrap(true);
    help->setForegroundRole(QPalette::PlaceholderText);
    col->addWidget(help);
    auto* form = new QFormLayout;
    col->addLayout(form);
    // Changes block i, as one undo step with others called `merge` in a row.
    auto edit = [this, i](auto fn, const QString& merge = {}) {
        if (i >= layout_.blocks.size()) return;
        card::Layout l = layout_;
        fn(l.blocks[i]);
        change(l, i, merge);
    };

    if (const auto ms = card::modes(b.type); !ms.isEmpty()) {
        auto* box = new QComboBox;
        for (const auto& [id, name] : ms) box->addItem(name, id);
        box->setCurrentIndex(std::max(0, box->findData(b.mode)));
        form->addRow(b.type == Type::Number ? tr("Shows") : b.type == Type::Picture ? tr("Shape") : tr("Size"), box);
        connect(box, &QComboBox::activated, this, [edit, box] { edit([&](Block& x) { x.mode = box->currentData().toString(); }); });
    }
    auto* width = new QComboBox;
    for (int s : card::spans(b.type)) width->addItem(card::spanName(s), s);
    width->setCurrentIndex(std::max(0, width->findData(b.span)));
    form->addRow(tr("Width"), width);
    connect(width, &QComboBox::activated, this, [edit, width] { edit([&](Block& x) { x.span = width->currentData().toInt(); }); });

    if (b.type == Type::Players || b.type == Type::Abilities) {
        auto* rows = new QSpinBox;
        rows->setRange(1, 20);
        const bool all = b.rows == card::kAllRows;
        rows->setValue(all ? card::defaultBlock(b.type).rows : b.rows);
        rows->setEnabled(!all);
        form->addRow(tr("At most"), rows);
        auto* every = new QCheckBox(b.type == Type::Players ? tr("Include everyone") : tr("Include all"));
        every->setChecked(all);
        form->addRow(QString(), every);
        connect(every, &QCheckBox::clicked, this, [edit, rows](bool on) { edit([&](Block& x) { x.rows = on ? card::kAllRows : rows->value(); }); });
        connect(rows, &QSpinBox::valueChanged, this, [edit](int n) { edit([&](Block& x) { x.rows = n; }, "rows"); });
    }
    if (b.type == Type::Text) {
        auto* text = new QPlainTextEdit(b.text);
        text->setFixedHeight(110);
        text->setTabChangesFocus(true);
        col->addWidget(text);
        connect(text, &QPlainTextEdit::textChanged, this, [edit, text] { edit([&](Block& x) { x.text = text->toPlainText(); }, "text"); });
    }
    if (b.type == Type::Picture) {
        auto* choose = new QPushButton(pic_.image.isNull() ? tr("Choose a Screenshot...") : tr("Choose Another..."));
        choose->setAutoDefault(false);
        choose->setObjectName("choose");
        col->addWidget(choose);
        connect(choose, &QPushButton::clicked, this, [this, choose] { choosePicture(choose); });
        const QString keys = QKeySequence(QKeySequence::Paste).toString(QKeySequence::NativeText);
        auto* paste = new QPushButton(tr("Paste (%1)").arg(keys));
        paste->setObjectName("paste");
        paste->setAutoDefault(false);
        paste->setToolTip(tr("A picture you've copied, such as one from your system's screenshot tool"));
        col->addWidget(paste);
        connect(paste, &QPushButton::clicked, this, [this] {
            if (!mayBePicture(QApplication::clipboard()->mimeData()))
                QMessageBox::information(this, tr("Screenshot"), tr("There's no picture to paste. Copy one first."));
            else
                pasteFrom(QApplication::clipboard()->mimeData());
        });
        if (!pic_.image.isNull()) {
            auto slider = [&](const QString& name, int from, int to, int value, auto set) {
                auto* s = new QSlider(Qt::Horizontal);
                s->setRange(from, to);
                s->setValue(value);
                form->addRow(name, s);
                connect(s, &QSlider::valueChanged, this, [this, set](int v) {
                    set(pic_, v);
                    canvas_->redraw();
                    emit pictureChanged(pic_);
                });
            };
            slider(tr("Zoom"), 100, 600, static_cast<int>(pic_.zoom * 100), [](CardPicture& c, int v) { c.zoom = v / 100.0; });
            slider(tr("Across"), 0, 100, static_cast<int>(pic_.x * 100), [](CardPicture& c, int v) { c.x = v / 100.0; });
            slider(tr("Down"), 0, 100, static_cast<int>(pic_.y * 100), [](CardPicture& c, int v) { c.y = v / 100.0; });
            auto* drop = new QPushButton(tr("Take the Screenshot Out"));
            drop->setAutoDefault(false);
            col->addWidget(drop);
            connect(drop, &QPushButton::clicked, this, [this] {
                pic_ = {};
            if (!shots_.during.isEmpty()) offered_ = shots_.during.front();  // (it stays removed)
                emit pictureChanged(pic_);
                refresh();
                showOptions();
            });
            auto* note = new QLabel(tr("Check it for chat you'd rather not share: zoom in to leave parts out."));
            note->setWordWrap(true);
            note->setForegroundRole(QPalette::PlaceholderText);
            col->addWidget(note);
        }
    }

    auto* order = new QHBoxLayout;
    auto* earlier = new QPushButton(tr("Earlier"));
    auto* later = new QPushButton(tr("Later"));
    auto* gone = new QPushButton(tr("Remove"));
    earlier->setEnabled(i > 0);
    later->setEnabled(i + 1 < layout_.blocks.size());
    for (auto* x : {earlier, later, gone}) {
        x->setAutoDefault(false);
        order->addWidget(x);
    }
    col->addLayout(order);
    connect(earlier, &QPushButton::clicked, this, [this, i] { move(i, i - 1); });
    connect(later, &QPushButton::clicked, this, [this, i] { move(i, i + 2); });
    connect(gone, &QPushButton::clicked, this, [this, i] { remove(i); });
    fitSide();
}

void CardBuilder::fitSide() {
    // As wide as its fields need in the player's font. It only grows: the picture beside it would
    // change size with every click otherwise.
    auto* side = findChild<QWidget*>("side");
    side->layout()->activate();
    side->setFixedWidth(std::max({270, side->minimumWidth(), side->layout()->minimumSize().width()}));
}

void CardBuilder::keyPressEvent(QKeyEvent* e) {
    if (e->matches(QKeySequence::Undo)) return step(true);
    if (e->matches(QKeySequence::Redo)) return step(false);
    if (e->matches(QKeySequence::Paste)) {
        pasteFrom(QApplication::clipboard()->mimeData());
        return;
    }
    if (canvas_->hasFocus()) {
        const auto n = static_cast<int>(layout_.blocks.size());
        const bool alt = e->modifiers() & Qt::AltModifier;
        const int by = e->key() == Qt::Key_Left || e->key() == Qt::Key_Up ? -1 : e->key() == Qt::Key_Right || e->key() == Qt::Key_Down ? 1 : 0;
        if (by && n > 0) {
            if (alt && selected_ >= 0) {
                move(selected_, by < 0 ? selected_ - 1 : selected_ + 2);
            } else {
                select(std::clamp(selected_ + by, 0, n - 1));
            }
            scroll_->ensureVisible(0, canvas_->blockRect(selected_).center().y(), 0, 150);
            return;
        }
        if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && selected_ >= 0) return remove(selected_);
    }
    QDialog::keyPressEvent(e);
}

void CardBuilder::dragEnterEvent(QDragEnterEvent* e) {
    if (mayBePicture(e->mimeData())) e->acceptProposedAction();
}
void CardBuilder::dropEvent(QDropEvent* e) {
    if (pasteFrom(e->mimeData())) e->acceptProposedAction();
}

void CardBuilder::captureForTour(const QString& prefix) {
    show();
    QApplication::processEvents();
    grab().save(prefix + "-builder.png");
    if (!shots_.during.isEmpty() || !shots_.latest.isEmpty()) openPicture(shots_.during.isEmpty() ? shots_.latest.front() : shots_.during.front());
    QApplication::processEvents();
    QApplication::processEvents();
    grab().save(prefix + "-builder-picture.png");
    renderFightCard(fight_, layout_, pic_).save(prefix + "-infographic-picture.png");
    // By mouse, as a player would: the screenshot dragged below the numbers, then narrowed.
    auto mouse = [&](QEvent::Type t, QPoint at, Qt::MouseButton b, Qt::MouseButtons down) {
        QMouseEvent e(t, at, canvas_->mapToGlobal(at), b, down, Qt::NoModifier);
        QApplication::sendEvent(canvas_, &e);
    };
    const auto n = static_cast<int>(layout_.blocks.size());
    int at = -1, players = -1;
    for (int i = 0; i < n; ++i) {
        if (layout_.blocks[i].type == Type::Picture) at = i;
        if (layout_.blocks[i].type == Type::Players) players = i;
    }
    if (at >= 0 && players >= 0) {
        const QPoint from = canvas_->blockRect(at).center(), to = canvas_->blockRect(players).topLeft() + QPoint(10, 10);
        mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, (from + to) / 2, Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
        grab().save(prefix + "-builder-drag.png");
        mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        const QRect r = canvas_->blockRect(selected_);
        const QPoint edge(r.right() + 2, r.center().y());
        mouse(QEvent::MouseButtonPress, edge, Qt::LeftButton, Qt::LeftButton);
        mouse(QEvent::MouseMove, QPoint(r.left() + r.width() / 2, edge.y()), Qt::NoButton, Qt::LeftButton);
        mouse(QEvent::MouseButtonRelease, edge, Qt::LeftButton, Qt::NoButton);
        QApplication::processEvents();
        grab().save(prefix + "-builder-dropped.png");
        const Block& now = layout_.blocks[selected_];
        std::fprintf(stderr, "tour: infographic: the screenshot moved from block %d to %d, width %d of 12\n", at, selected_, now.span);
        while (!undo_.empty()) step(true);
        std::fprintf(stderr, "tour: infographic: undone back to the start: %s\n", layout_ == card::standard() ? "yes" : "NO");
    }
    close();
}

}  // namespace eqb::ui
