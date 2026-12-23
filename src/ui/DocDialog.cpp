#include "ui/DocDialog.h"

#include <QAbstractTextDocumentLayout>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFile>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>

namespace eqb::ui {

namespace {

// One document: a search box over it (every match highlighted, Enter / Shift+Enter to step
// through), and for a Markdown one with sections, their list beside it - narrowed while searching
// to the sections that match, with how often.
class DocView : public QWidget {
public:
    DocView(const DocDialog::Page& p, QWidget* parent) : QWidget(parent) {
        view_ = new QTextBrowser(this);
        view_->setOpenLinks(false);
        connect(view_, &QTextBrowser::anchorClicked, this, [this](const QUrl& u) {
            if (u.isRelative() && u.hasFragment()) jumpToHeading(u.fragment());
            else QDesktopServices::openUrl(u);
        });
        QFile f(p.resource);
        const QString text = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : tr("(missing: %1)").arg(p.resource);
        if (p.markdown) {
            view_->document()->setDefaultStyleSheet("table { border-collapse: collapse; } td, th { padding: 3px 10px; }");
            view_->setMarkdown(text);
        } else {
            view_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            view_->setPlainText(text);
        }

        search_ = new QLineEdit(this);
        search_->setPlaceholderText(tr("Search this page  (Ctrl+F)"));
        search_->setClearButtonEnabled(true);
        count_ = new QLabel(this);
        count_->setEnabled(false);
        auto* prev = new QToolButton(this);
        prev->setArrowType(Qt::UpArrow);
        prev->setToolTip(tr("Previous match (Shift+Enter)"));
        auto* next = new QToolButton(this);
        next->setArrowType(Qt::DownArrow);
        next->setToolTip(tr("Next match (Enter)"));
        auto* bar = new QHBoxLayout;
        bar->setContentsMargins(0, 0, 0, 0);
        bar->addWidget(search_, 1);
        bar->addWidget(count_);
        bar->addWidget(prev);
        bar->addWidget(next);

        auto* v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        v->addLayout(bar);
        readSections();
        if (sections_.size() >= 3) {
            toc_ = new QTreeWidget(this);
            toc_->setHeaderHidden(true);
            toc_->setRootIsDecorated(std::any_of(sections_.begin(), sections_.end(), [](const Section& x) { return x.level > 2; }));
            toc_->setUniformRowHeights(true);
            auto* split = new QSplitter(this);
            split->addWidget(toc_);
            split->addWidget(view_);
            split->setStretchFactor(1, 1);
            split->setSizes({200, 560});
            v->addWidget(split, 1);
            fillToc();
            connect(toc_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) { jumpToSection(it->data(0, Qt::UserRole).toInt()); });
        } else {
            v->addWidget(view_, 1);
        }

        connect(search_, &QLineEdit::textChanged, this, [this] { find(); });
        connect(next, &QToolButton::clicked, this, [this] { step(+1); });
        connect(prev, &QToolButton::clicked, this, [this] { step(-1); });
        search_->installEventFilter(this);
    }

    void focusSearch() {
        search_->setFocus(Qt::ShortcutFocusReason);
        search_->selectAll();
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override {
        if (o == search_ && e->type() == QEvent::KeyPress) {
            const auto* k = static_cast<QKeyEvent*>(e);
            if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {  // (not on to the dialog: it'd close)
                step(k->modifiers() & Qt::ShiftModifier ? -1 : +1);
                return true;
            }
            if (k->key() == Qt::Key_Escape && !search_->text().isEmpty()) {
                search_->clear();
                return true;
            }
        }
        return QWidget::eventFilter(o, e);
    }

private:
    struct Section {
        QString title;
        int level = 2, start = 0, end = 0;  // character positions: from its heading to the next
    };

    // The headings (## and ###; the # title isn't one), in order.
    void readSections() {
        QTextDocument* d = view_->document();
        for (QTextBlock b = d->begin(); b.isValid(); b = b.next()) {
            const int level = b.blockFormat().headingLevel();
            if (level < 2 || level > 3) continue;
            if (!sections_.empty()) sections_.back().end = b.position();
            sections_.push_back({b.text().trimmed(), level, b.position(), 0});
        }
        if (!sections_.empty()) sections_.back().end = d->characterCount();
    }

    void fillToc() {
        if (!toc_) return;
        toc_->clear();
        QTreeWidgetItem* parent = nullptr;
        const bool searching = !terms_.isEmpty();
        for (size_t i = 0; i < sections_.size(); ++i) {
            const Section& s = sections_[i];
            int n = 0;
            if (searching) {
                // A section counts when it has every term; its count is all its matches.
                for (const QString& t : terms_) {
                    const auto has = std::any_of(hits_.begin(), hits_.end(), [&](const QTextCursor& c) {
                        return c.selectionStart() >= s.start && c.selectionStart() < s.end && c.selectedText().compare(t, Qt::CaseInsensitive) == 0;
                    });
                    if (!has) {
                        n = -1;
                        break;
                    }
                }
                if (n == 0)
                    n = static_cast<int>(std::count_if(hits_.begin(), hits_.end(), [&](const QTextCursor& c) {
                        return c.selectionStart() >= s.start && c.selectionStart() < s.end;
                    }));
            }
            auto* it = new QTreeWidgetItem({searching && n > 0 ? QStringLiteral("%1  (%2)").arg(s.title).arg(n) : s.title});
            it->setData(0, Qt::UserRole, static_cast<int>(i));
            if (s.level == 2 || !parent) {
                toc_->addTopLevelItem(it);
                parent = s.level == 2 ? it : parent;
            } else {
                parent->addChild(it);
            }
            it->setHidden(searching && n <= 0);
        }
        // A sub-section that matches shows its section too.
        for (int i = 0; i < toc_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* top = toc_->topLevelItem(i);
            for (int c = 0; c < top->childCount(); ++c)
                if (!top->child(c)->isHidden()) top->setHidden(false);
        }
        searching ? toc_->expandAll() : toc_->collapseAll();
    }

    // "#your-data": the heading "Your data", as on the site and GitHub. (Qt gives headings no anchors.)
    void jumpToHeading(const QString& anchor) {
        static const QRegularExpression other("[^\\w\\- ]", QRegularExpression::UseUnicodePropertiesOption);
        for (size_t i = 0; i < sections_.size(); ++i)
            if (sections_[i].title.toLower().remove(other).replace(' ', '-') == anchor) return jumpToSection(static_cast<int>(i));
    }

    void jumpToSection(int i) {
        if (i < 0 || i >= static_cast<int>(sections_.size())) return;
        const int at = sections_[static_cast<size_t>(i)].start;
        // The first match inside it, when searching; else its heading, at the top of the view.
        for (size_t h = 0; h < hits_.size(); ++h)
            if (hits_[h].selectionStart() >= at && hits_[h].selectionStart() < sections_[static_cast<size_t>(i)].end) {
                current_ = static_cast<int>(h);
                mark();
                return;
            }
        // A long page is laid out bit by bit, and the scroll bar only reaches as far as that has got:
        // asking where the last line is lays out the rest.
        auto* layout = view_->document()->documentLayout();
        QScrollBar* sb = view_->verticalScrollBar();
        const double bottom = layout->blockBoundingRect(view_->document()->lastBlock()).bottom() + view_->document()->documentMargin();
        sb->setMaximum(std::max(sb->maximum(), static_cast<int>(bottom) - view_->viewport()->height()));
        sb->setValue(static_cast<int>(layout->blockBoundingRect(view_->document()->findBlock(at)).top()));
    }

    // Every match of what's typed: the phrase as typed, or, if that's nowhere, each of its words.
    void find() {
        hits_.clear();
        terms_.clear();
        current_ = -1;
        const QString q = search_->text().simplified();
        if (!q.isEmpty()) {
            terms_ = {q};
            collect(q);
            if (hits_.empty() && q.contains(' ')) {
                terms_ = q.split(' ', Qt::SkipEmptyParts);
                for (const QString& w : terms_) collect(w);
                std::sort(hits_.begin(), hits_.end(), [](const QTextCursor& a, const QTextCursor& b) { return a.selectionStart() < b.selectionStart(); });
            }
        }
        // The first match below where you're reading.
        const int top = view_->cursorForPosition(QPoint(0, 0)).position();
        for (size_t i = 0; i < hits_.size(); ++i)
            if (hits_[i].selectionStart() >= top) {
                current_ = static_cast<int>(i);
                break;
            }
        if (current_ < 0 && !hits_.empty()) current_ = 0;
        fillToc();
        mark();
    }

    void collect(const QString& term) {
        QTextDocument* d = view_->document();
        for (QTextCursor c = d->find(term); !c.isNull(); c = d->find(term, c)) hits_.push_back(c);
    }

    void step(int by) {
        if (hits_.empty()) return;
        const int n = static_cast<int>(hits_.size());
        current_ = ((current_ < 0 ? 0 : current_ + by) % n + n) % n;
        mark();
    }

    // The matches marked, the current one more so and scrolled to.
    void mark() {
        QList<QTextEdit::ExtraSelection> marks;
        QTextCharFormat all, here;
        all.setBackground(QColor(255, 214, 10, 110));
        here.setBackground(QColor(255, 140, 0, 220));
        here.setForeground(Qt::black);
        for (size_t i = 0; i < hits_.size(); ++i) marks.push_back({hits_[i], static_cast<int>(i) == current_ ? here : all});
        view_->setExtraSelections(marks);
        if (current_ >= 0) {
            QTextCursor c = hits_[static_cast<size_t>(current_)];
            c.clearSelection();
            view_->setTextCursor(c);
            // A third of the way down, with what leads up to it above - not on the bottom edge.
            QScrollBar* sb = view_->verticalScrollBar();
            sb->setValue(sb->value() + view_->cursorRect(c).top() - view_->viewport()->height() / 3);
            // ...and its section picked in the list.
            if (toc_) {
                const int at = c.position();
                for (QTreeWidgetItemIterator it(toc_); *it; ++it) {
                    const auto& sec = sections_[static_cast<size_t>((*it)->data(0, Qt::UserRole).toInt())];
                    if (at >= sec.start && at < sec.end) toc_->setCurrentItem(*it);
                }
            }
        }
        const bool typed = !search_->text().trimmed().isEmpty();
        count_->setText(!typed ? QString() : hits_.empty() ? tr("no matches") : tr("%1 of %2").arg(current_ + 1).arg(hits_.size()));
    }

    QTextBrowser* view_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* count_ = nullptr;
    QTreeWidget* toc_ = nullptr;
    std::vector<Section> sections_;
    std::vector<QTextCursor> hits_;
    QStringList terms_;
    int current_ = -1;
};

}  // namespace

DocDialog::DocDialog(const QString& title, const std::vector<Page>& pages, QWidget* parent) : QDialog(parent) {
    setWindowTitle(title);
    setAttribute(Qt::WA_DeleteOnClose);
    resize(980, 720);
    auto* v = new QVBoxLayout(this);
    QTabWidget* tabs = nullptr;
    DocView* only = nullptr;
    if (pages.size() == 1) {
        only = new DocView(pages.front(), this);
        v->addWidget(only, 1);
    } else {
        tabs = new QTabWidget(this);
        tabs->setDocumentMode(true);
        for (const Page& p : pages) tabs->addTab(new DocView(p, tabs), p.title);
        v->addWidget(tabs, 1);
    }
    // Ctrl+F: the search on the page that's showing.
    auto* find = new QShortcut(QKeySequence::Find, this);
    connect(find, &QShortcut::activated, this, [tabs, only] {
        if (auto* d = only ? only : static_cast<DocView*>(tabs->currentWidget())) d->focusSearch();
    });
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    v->addWidget(buttons);
    if (only) only->focusSearch();
}

}  // namespace eqb::ui
