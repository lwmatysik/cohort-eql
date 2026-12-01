#include "ui/OverlayEditor.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ui/CustomOverlay.h"

namespace eqb::ui {

using widgets::Type;
using widgets::Widget;

namespace {
QString describe(const Widget& w) {
    QString s = widgets::typeName(w.type);
    switch (w.type) {
        case Type::Stats: {
            QStringList m;
            for (const QString& id : w.metrics) m << widgets::metricShort(id);
            return s + " - " + m.join(", ");
        }
        case Type::Counter: return s + " - " + (w.label.isEmpty() ? w.text : w.label);
        case Type::Note: return s + (w.label.isEmpty() ? QString() : " - " + w.label);
        default: {
            const QString mode = widgets::modeName(w.type, w.mode);
            return mode.isEmpty() ? s : s + " - " + mode.toLower();
        }
    }
}
}  // namespace

OverlayEditor::OverlayEditor(CustomOverlays& owner, QWidget* parent) : QDialog(parent), owner_(owner) {
    setWindowTitle(tr("Custom Overlays"));
    resize(860, 520);
    auto* outer = new QVBoxLayout(this);
    auto* cols = new QHBoxLayout;
    outer->addLayout(cols, 1);

    // The overlays.
    auto* left = new QVBoxLayout;
    left->addWidget(new QLabel(tr("<b>Overlays</b>")));
    overlays_ = new QListWidget;
    left->addWidget(overlays_, 1);
    auto* newBtn = new QPushButton(tr("New"));
    auto* newMenu = new QMenu(newBtn);
    for (const auto& s : widgets::starters())
        newMenu->addAction(s.name, this, [this, s] {
            widgets::Overlay o = s;
            o.id = widgets::newId();  // the same starter twice is two overlays
            list_ << o;
            push();
            owner_.setShown(o.id, true);
            owner_.fit(o.id);
            fillOverlays(static_cast<int>(list_.size()) - 1);
        });
    newMenu->addSeparator();
    newMenu->addAction(tr("Empty"), this, [this] {
        list_ << widgets::Overlay{widgets::newId(), tr("My overlay"), {}};
        push();
        fillOverlays(static_cast<int>(list_.size()) - 1);
    });
    newMenu->addAction(tr("From a Share Code..."), this, [this] {
        const QString code = QInputDialog::getText(this, tr("Add an overlay"), tr("Overlay share code (starts with COHO1:)"));
        if (code.trimmed().isEmpty()) return;
        QString err;
        auto o = widgets::fromShareCode(code, &err);
        if (!o) {
            QMessageBox::warning(this, tr("Add an overlay"), err);
            return;
        }
        list_ << *o;
        push();
        fillOverlays(static_cast<int>(list_.size()) - 1);
    });
    newBtn->setMenu(newMenu);
    remove_ = new QPushButton(tr("Delete"));
    share_ = new QPushButton(tr("Copy Share Code"));
    share_->setToolTip(tr("This overlay as one line of text, to paste to a friend (New > From a Share Code adds it)"));
    auto* lb = new QHBoxLayout;
    lb->addWidget(newBtn);
    lb->addWidget(remove_);
    left->addLayout(lb);
    left->addWidget(share_);
    cols->addLayout(left, 2);

    // The one selected: its name and widgets.
    overlayPane_ = new QWidget;
    auto* mid = new QVBoxLayout(overlayPane_);
    mid->setContentsMargins(0, 0, 0, 0);
    auto* nameRow = new QHBoxLayout;
    name_ = new QLineEdit;
    name_->setMaxLength(40);
    nameRow->addWidget(new QLabel(tr("Name")));
    nameRow->addWidget(name_, 1);
    show_ = new QCheckBox(tr("Show it"));
    nameRow->addWidget(show_);
    mid->addLayout(nameRow);
    mid->addWidget(new QLabel(tr("<b>Widgets</b>, top to bottom")));
    widgets_ = new QListWidget;
    mid->addWidget(widgets_, 1);
    auto* addBtn = new QPushButton(tr("Add"));
    auto* addMenu = new QMenu(addBtn);
    addMenu->setToolTipsVisible(true);
    for (int i = 0; i < widgets::kTypes; ++i) {
        const auto t = static_cast<Type>(i);
        QAction* a = addMenu->addAction(widgets::typeName(t), this, [this, t] {
            auto* o = overlay();
            if (!o || o->widgets.size() >= widgets::kMaxWidgets) return;
            const int at = widgets_->currentRow() >= 0 ? widgets_->currentRow() + 1 : static_cast<int>(o->widgets.size());
            o->widgets.insert(at, widgets::defaultWidget(t));
            push();
            owner_.fit(o->id);
            fillWidgets(at);
        });
        a->setToolTip(widgets::typeHelp(t));
    }
    addBtn->setMenu(addMenu);
    removeWidget_ = new QPushButton(tr("Remove"));
    up_ = new QPushButton(tr("Up"));
    down_ = new QPushButton(tr("Down"));
    auto* wb = new QHBoxLayout;
    for (auto* b : {addBtn, removeWidget_, up_, down_}) wb->addWidget(b);
    mid->addLayout(wb);
    cols->addWidget(overlayPane_, 3);

    // The selected widget's options.
    auto* right = new QVBoxLayout;
    right->addWidget(new QLabel(tr("<b>Options</b>")));
    help_ = new QLabel;
    help_->setWordWrap(true);
    help_->setForegroundRole(QPalette::PlaceholderText);
    right->addWidget(help_);
    auto* host = new QWidget;  // holds the options, built anew for each widget
    hostLayout_ = new QVBoxLayout(host);
    hostLayout_->setContentsMargins(0, 0, 0, 0);
    options_ = new QWidget;
    hostLayout_->addWidget(options_);
    right->addWidget(host);
    right->addStretch(1);
    cols->addLayout(right, 3);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    outer->addWidget(buttons);

    connect(overlays_, &QListWidget::currentRowChanged, this, [this] {
        if (!filling_) showOverlay();
    });
    connect(widgets_, &QListWidget::currentRowChanged, this, [this] {
        if (!filling_) showWidget();
    });
    connect(name_, &QLineEdit::textEdited, this, [this](const QString& t) {
        if (auto* o = overlay()) {
            o->name = t;
            if (auto* item = overlays_->currentItem()) item->setText(t);
            push();
        }
    });
    connect(show_, &QCheckBox::toggled, this, [this](bool on) {
        if (filling_) return;
        if (auto* o = overlay()) {
            owner_.setShown(o->id, on);
            if (on) owner_.fit(o->id);
        }
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const int row = overlays_->currentRow();
        if (row < 0) return;
        if (QMessageBox::question(this, tr("Delete overlay"), tr("Delete \"%1\"?").arg(list_[row].name)) != QMessageBox::Yes) return;
        list_.removeAt(row);
        push();
        fillOverlays(std::min(row, static_cast<int>(list_.size()) - 1));
    });
    connect(share_, &QPushButton::clicked, this, [this] {
        if (auto* o = overlay()) QApplication::clipboard()->setText(widgets::shareCode(*o));
    });
    connect(removeWidget_, &QPushButton::clicked, this, [this] {
        auto* o = overlay();
        const int row = widgets_->currentRow();
        if (!o || row < 0) return;
        o->widgets.removeAt(row);
        push();
        fillWidgets(std::min(row, static_cast<int>(o->widgets.size()) - 1));
    });
    auto move = [this](int by) {
        auto* o = overlay();
        const int row = widgets_->currentRow(), to = row + by;
        if (!o || row < 0 || to < 0 || to >= o->widgets.size()) return;
        o->widgets.swapItemsAt(row, to);
        push();
        fillWidgets(to);
    };
    connect(up_, &QPushButton::clicked, this, [move] { move(-1); });
    connect(down_, &QPushButton::clicked, this, [move] { move(1); });
}

void OverlayEditor::reload(const QString& selectId) {
    list_ = owner_.all();
    int select = 0;
    for (int i = 0; i < list_.size(); ++i)
        if (list_[i].id == selectId) select = i;
    fillOverlays(list_.isEmpty() ? -1 : select);
}

widgets::Overlay* OverlayEditor::overlay() {
    const int row = overlays_->currentRow();
    return row >= 0 && row < list_.size() ? &list_[row] : nullptr;
}

Widget* OverlayEditor::widget() {
    auto* o = overlay();
    const int row = widgets_->currentRow();
    return o && row >= 0 && row < o->widgets.size() ? &o->widgets[row] : nullptr;
}

void OverlayEditor::push() {
    QList<widgets::Overlay> clean = list_;
    for (auto& o : clean)
        for (auto& w : o.widgets) w = widgets::cleanWidget(w);
    owner_.setAll(clean);
}

void OverlayEditor::fillOverlays(int select) {
    filling_ = true;
    overlays_->clear();
    for (const auto& o : list_) overlays_->addItem(o.name);
    overlays_->setCurrentRow(select);
    filling_ = false;
    showOverlay();
}

void OverlayEditor::showOverlay() {
    auto* o = overlay();
    overlayPane_->setEnabled(o);
    remove_->setEnabled(o);
    share_->setEnabled(o && !o->widgets.isEmpty());
    filling_ = true;
    name_->setText(o ? o->name : QString());
    show_->setChecked(o && owner_.shown(o->id));
    filling_ = false;
    fillWidgets(o && !o->widgets.isEmpty() ? 0 : -1);
}

void OverlayEditor::fillWidgets(int select) {
    filling_ = true;
    widgets_->clear();
    if (auto* o = overlay())
        for (const auto& w : o->widgets) widgets_->addItem(describe(w));
    widgets_->setCurrentRow(select);
    filling_ = false;
    if (auto* o = overlay()) share_->setEnabled(!o->widgets.isEmpty());
    showWidget();
}

void OverlayEditor::showWidget() {
    // The options pane is built anew for each widget: each kind has its own.
    options_->hide();  // gone now; deleted once whatever signal brought us here is done
    options_->deleteLater();
    options_ = new QWidget;
    hostLayout_->addWidget(options_);
    auto* form = new QFormLayout(options_);
    form->setContentsMargins(0, 0, 0, 0);

    Widget* w = widget();
    const int row = widgets_->currentRow();
    removeWidget_->setEnabled(w);
    up_->setEnabled(w && row > 0);
    down_->setEnabled(w && overlay() && row < overlay()->widgets.size() - 1);
    help_->setText(w ? widgets::typeHelp(w->type) : overlay() ? tr("Pick a widget, or add one.") : QString());
    if (!w) return;

    // After any change: the list's line for it, and the overlay.
    auto changed = [this] {
        if (auto* cur = widget())
            if (auto* item = widgets_->currentItem()) item->setText(describe(widgets::cleanWidget(*cur)));
        push();
    };

    if (w->type == Type::Stats) {
        for (int k = 0; k < 4; ++k) {
            auto* box = new QComboBox;
            box->addItem(k == 0 ? tr("(pick one)") : tr("(none)"), QString());
            for (const QString& id : widgets::metricIds()) box->addItem(widgets::metricName(id), id);
            box->setCurrentIndex(k < w->metrics.size() ? std::max(0, box->findData(w->metrics[k])) : 0);
            form->addRow(tr("Number %1").arg(k + 1), box);
            connect(box, &QComboBox::currentIndexChanged, this, [this, form, changed] {
                Widget* cur = widget();
                if (!cur) return;
                cur->metrics.clear();
                for (int i = 0; i < form->rowCount(); ++i)
                    if (auto* b = qobject_cast<QComboBox*>(form->itemAt(i, QFormLayout::FieldRole)->widget()))
                        if (const QString id = b->currentData().toString(); !id.isEmpty()) cur->metrics << id;
                changed();
            });
        }
    }
    if (const auto ms = widgets::modes(w->type); !ms.isEmpty()) {
        auto* box = new QComboBox;
        for (const auto& [id, name] : ms) box->addItem(name, id);
        box->setCurrentIndex(std::max(0, box->findData(w->mode)));
        form->addRow(w->type == Type::Meter ? tr("Shows") : w->type == Type::Clock ? tr("Shows") : w->type == Type::Currency ? tr("Counts") : tr("Which"), box);
        connect(box, &QComboBox::currentIndexChanged, this, [this, box, changed] {
            if (Widget* cur = widget()) {
                cur->mode = box->currentData().toString();
                changed();
            }
        });
    }
    if (w->type == Type::Meter || w->type == Type::Timers || w->type == Type::Buffs || w->type == Type::Loot || w->type == Type::Drops) {
        auto* rows = new QSpinBox;
        rows->setRange(1, 10);
        rows->setValue(w->rows);
        form->addRow(tr("Rows"), rows);
        connect(rows, &QSpinBox::valueChanged, this, [this, rows, changed] {
            if (Widget* cur = widget()) {
                cur->rows = rows->value();
                changed();
                owner_.fit(overlay()->id);
            }
        });
    }
    if (w->type == Type::Counter || w->type == Type::Note) {
        auto* label = new QLineEdit(w->label);
        label->setMaxLength(40);
        label->setPlaceholderText(w->type == Type::Counter ? tr("e.g. Deaths") : tr("optional"));
        form->addRow(tr("Title"), label);
        connect(label, &QLineEdit::textEdited, this, [this, label, changed] {
            if (Widget* cur = widget()) {
                cur->label = label->text();
                changed();
            }
        });
    }
    if (w->type == Type::Counter) {
        auto* look = new QLineEdit(w->text);
        look->setMaxLength(widgets::kMaxPattern);
        look->setPlaceholderText(tr("You have been slain"));
        form->addRow(tr("Count lines with"), look);
        auto* note = new QLabel(tr("Any line containing this text, upper or lower case. It counts from when the overlay "
                                   "is shown; right-click the overlay to start again."));
        note->setWordWrap(true);
        note->setForegroundRole(QPalette::PlaceholderText);
        form->addRow(note);
        connect(look, &QLineEdit::textEdited, this, [this, look, changed] {
            if (Widget* cur = widget()) {
                cur->text = look->text();
                changed();
            }
        });
    }
    if (form->rowCount() == 0) {
        auto* none = new QLabel(tr("Nothing to set for this one."));
        none->setForegroundRole(QPalette::PlaceholderText);
        form->addRow(none);
    }
    if (w->type == Type::Note) {
        auto* edit = new QPlainTextEdit(w->text);
        edit->setMinimumHeight(120);
        form->addRow(tr("Text"), edit);
        connect(edit, &QPlainTextEdit::textChanged, this, [this, edit, changed] {
            if (Widget* cur = widget()) {
                cur->text = edit->toPlainText().left(widgets::kMaxNote);
                changed();
                owner_.fit(overlay()->id);
            }
        });
    }
}

}  // namespace eqb::ui
