#include "ui/TriggersPage.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

#include "ui/Util.h"

namespace eqb::ui {

namespace {
QString actionsOf(const Trigger& t) {
    QStringList a;
    if (!t.display.isEmpty()) a << QObject::tr("text");
    if (!t.sound.isEmpty()) a << QObject::tr("sound");
    if (t.speak) a << QObject::tr("voice");
    if (t.notify) a << QObject::tr("notification");
    if (t.timerSecs > 0) a << QObject::tr("%1 s countdown").arg(t.timerSecs);
    return a.join(", ");
}
}  // namespace

TriggersPage::TriggersPage(AlertCenter& alerts, QWidget* parent) : Page(parent), alerts_(alerts), triggers_(alerts.triggers()) {
    // --- built-in alerts, volume, overlay ----------------------------------------------------
    auto* builtins = new QGroupBox(tr("Built-in alerts"), this);
    auto* bl = new QHBoxLayout(builtins);
    const auto& b = alerts_.builtins();
    struct Opt { QString label, tip; bool AlertCenter::Builtins::*field; };
    const Opt opts[] = {
        {tr("Kit upgrades"), tr("You loot something your trio's kit ranks (the pick or a runner-up; see the Kits tab)"),
         &AlertCenter::Builtins::upgrade},
        {tr("Hunt item looted"), tr("You loot something on your treasure hunt"), &AlertCenter::Builtins::huntFound},
        {tr("Hunt items drop here"), tr("You zone in where something on your treasure hunt drops"), &AlertCenter::Builtins::huntZone},
        {tr("Named down"), tr("A named mob with a known respawn time dies (short respawns get a countdown)"),
         &AlertCenter::Builtins::namedDown},
        {tr("Spell & ability timers"),
         tr("Your spells with a duration count down on the alerts overlay once they land, until they wear off; an "
            "ability on cooldown (\"You can use the ability Harm Touch again in...\") counts down to ready, with a ding"),
         &AlertCenter::Builtins::spellTimers},
        {tr("Mez timers"),
         tr("Mezzes on mobs - yours and the ones you see your group cast - count down until the mob wakes, with a "
            "ding a tick before yours end; a mob woken early (\"... has been awakened by ...\") rings at once. Your "
            "mezzes' length is learned from when they wear off"),
         &AlertCenter::Builtins::crowdControl},
        {tr("Blocked buffs"), tr("A spell of yours didn't take hold because something on you blocks it (\"Frenzy: blocked by Fury\")"),
         &AlertCenter::Builtins::blocked},
        {tr("Kept-up buffs"),
         tr("Buffs you keep up (right-click one on the buffs overlay): a warning before one ends, and a word when one drops"),
         &AlertCenter::Builtins::keepUp},
    };
    for (const Opt& o : opts) {
        auto* c = new QCheckBox(o.label, builtins);
        c->setToolTip(o.tip);
        c->setChecked(b.*(o.field));
        connect(c, &QCheckBox::toggled, this, [this, field = o.field](bool on) {
            AlertCenter::Builtins nb = alerts_.builtins();
            nb.*field = on;
            alerts_.setBuiltins(nb);
        });
        bl->addWidget(c);
    }
    bl->addStretch(1);
    bl->addWidget(new QLabel(tr("Sounds"), builtins));
    auto* pack = new QComboBox(builtins);
    for (const auto& sp : soundPacks()) {
        pack->addItem(QCoreApplication::translate("Alerts", sp.label), QString(sp.id));
        pack->setItemData(pack->count() - 1, QCoreApplication::translate("Alerts", sp.tip), Qt::ToolTipRole);
    }
    pack->setCurrentIndex(std::max(0, pack->findData(alerts_.soundPack())));
    connect(pack, &QComboBox::currentIndexChanged, this, [this, pack] {
        alerts_.setSoundPack(pack->currentData().toString());
        alerts_.play("tell");
    });
    bl->addWidget(pack);
    bl->addWidget(new QLabel(tr("Volume"), builtins));
    auto* vol = new QSlider(Qt::Horizontal, builtins);
    vol->setRange(0, 100);
    vol->setValue(alerts_.volume());
    vol->setFixedWidth(120);
    connect(vol, &QSlider::sliderReleased, this, [this, vol] {
        alerts_.setVolume(vol->value());
        alerts_.play("tell");
    });
    bl->addWidget(vol);
    auto* overlay = new QPushButton(tr("Alerts overlay"), builtins);
    overlay->setCheckable(true);
    overlay->setObjectName("alertsOverlayButton");
    connect(overlay, &QPushButton::toggled, this, &TriggersPage::overlayRequested);
    bl->addWidget(overlay);

    // --- the trigger list ----------------------------------------------------------------------
    list_ = new FnModel({{tr("On")}, {tr("Name")}, {tr("Group")}, {tr("Watches for")}, {tr("Does")}});
    list_->text = [this](int r, int c) -> QString {
        if (r < 0 || r >= static_cast<int>(triggers_.size())) return {};
        const Trigger& t = triggers_[static_cast<size_t>(r)];
        switch (c) {
            case 0: return t.enabled ? "✓" : "";
            case 1: return t.name;
            case 2: return t.category;
            case 3: return t.pattern;
            case 4: return actionsOf(t);
        }
        return {};
    };
    list_->colour = [this](int r, int) -> QColor {
        if (r < 0 || r >= static_cast<int>(triggers_.size())) return {};
        return triggers_[static_cast<size_t>(r)].enabled ? QColor() : QColor(130, 135, 145);
    };
    table_ = makeTable(list_, {34, 170, 80, 330, 160}, this);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this](const QModelIndex& i) { load(i.row()); });
    connect(table_, &QTableView::clicked, this, [this](const QModelIndex& i) {
        if (i.column() != 0 || i.row() >= static_cast<int>(triggers_.size())) return;
        triggers_[static_cast<size_t>(i.row())].enabled = !triggers_[static_cast<size_t>(i.row())].enabled;
        alerts_.setTriggers(triggers_);
        list_->setRows(static_cast<int>(triggers_.size()));
        load(i.row());
    });

    auto button = [this](const QString& text, const QString& tip, auto&& fn) {
        auto* btn = new QPushButton(text, this);
        btn->setToolTip(tip);
        connect(btn, &QPushButton::clicked, this, fn);
        return btn;
    };
    auto* tools = new QHBoxLayout;
    tools->addWidget(button(tr("New"), tr("A new trigger"), [this] {
        Trigger t;
        t.name = tr("New trigger");
        t.category = tr("Mine");
        t.sound = "alert";
        triggers_.push_back(t);
        alerts_.setTriggers(triggers_);
        list_->setRows(static_cast<int>(triggers_.size()));
        selectRow(static_cast<int>(triggers_.size()) - 1);
        name_->setFocus();
        name_->selectAll();
    }));
    tools->addWidget(button(tr("Duplicate"), tr("A copy of this trigger"), [this] {
        if (row() < 0) return;
        Trigger t = triggers_[static_cast<size_t>(row())];
        t.name += tr(" (copy)");
        triggers_.insert(triggers_.begin() + row() + 1, t);
        alerts_.setTriggers(triggers_);
        list_->setRows(static_cast<int>(triggers_.size()));
        selectRow(row() + 1);
    }));
    tools->addWidget(button(tr("Delete"), tr("Delete this trigger"), [this] {
        const int r = row();
        if (r < 0) return;
        triggers_.erase(triggers_.begin() + r);
        alerts_.setTriggers(triggers_);
        list_->setRows(static_cast<int>(triggers_.size()));
        selectRow(std::min(r, static_cast<int>(triggers_.size()) - 1));
    }));
    tools->addStretch(1);
    tools->addWidget(button(tr("Copy share code"), tr("Copy the enabled triggers as one line you can paste to a friend"), [this] {
        std::vector<Trigger> on;
        for (const auto& t : triggers_)
            if (t.enabled) on.push_back(t);
        QApplication::clipboard()->setText(AlertCenter::shareCode(on));
        testResult_->setText(tr("Copied %1 triggers to the clipboard.").arg(on.size()));
    }));
    tools->addWidget(button(tr("Paste share code"), tr("Add triggers someone shared with you"), [this] {
        bool ok = false;
        const QString code = QInputDialog::getText(this, tr("Paste share code"), tr("Share code (starts with COH1: or EQB1:)"),
                                                   QLineEdit::Normal, QApplication::clipboard()->text().trimmed(), &ok);
        if (!ok || code.isEmpty()) return;
        QString err;
        auto got = AlertCenter::fromShareCode(code, &err);
        if (got.empty()) {
            QMessageBox::warning(this, tr("Paste share code"), err);
            return;
        }
        triggers_.insert(triggers_.end(), got.begin(), got.end());
        alerts_.setTriggers(triggers_);
        list_->setRows(static_cast<int>(triggers_.size()));
        selectRow(static_cast<int>(triggers_.size() - got.size()));
        testResult_->setText(tr("Added %1 triggers.").arg(got.size()));
    }));
    tools->addWidget(button(tr("Import..."), tr("Add triggers from a file: Cohort's own, or a GINA package (.gtp)"), [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Import triggers"), {},
                                                       tr("Triggers (*.json *.gtp *.xml);;GINA packages (*.gtp *.xml)"));
        if (f.isEmpty()) return;
        QString err, note;
        if (!alerts_.importFrom(f, &err, &note)) {
            QMessageBox::warning(this, tr("Import triggers"), err);
            return;
        }
        triggers_ = alerts_.triggers();
        list_->setRows(static_cast<int>(triggers_.size()));
        if (!note.isEmpty()) QMessageBox::information(this, tr("Import triggers"), note);
    }));
    tools->addWidget(button(tr("Export..."), tr("Save every trigger to a file"), [this] {
        const QString f = QFileDialog::getSaveFileName(this, tr("Export triggers"), "triggers.json", tr("Triggers (*.json)"));
        if (f.isEmpty()) return;
        QString err;
        if (!alerts_.exportTo(f, triggers_, &err)) QMessageBox::warning(this, tr("Export triggers"), err);
    }));
    tools->addWidget(button(tr("Add defaults"), tr("Add back any of the starter triggers you've deleted"), [this] {
        int added = 0;
        for (const auto& d : AlertCenter::defaults())
            if (std::none_of(triggers_.begin(), triggers_.end(), [&](const Trigger& t) { return t.name == d.name; })) {
                triggers_.push_back(d);
                ++added;
            }
        alerts_.setTriggers(triggers_);
        list_->setRows(static_cast<int>(triggers_.size()));
        testResult_->setText(added ? tr("Added %1 starter triggers.").arg(added) : tr("You have all the starter triggers."));
    }));

    // --- the editor ------------------------------------------------------------------------------
    editor_ = new QWidget(this);
    auto* form = new QFormLayout(editor_);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    enabled_ = new QCheckBox(tr("On"), editor_);
    name_ = new QLineEdit(editor_);
    category_ = new QLineEdit(editor_);
    auto* nameRow = new QHBoxLayout;
    nameRow->addWidget(name_, 2);
    nameRow->addWidget(new QLabel(tr("Group"), editor_));
    nameRow->addWidget(category_, 1);
    nameRow->addWidget(enabled_);
    form->addRow(tr("Name"), nameRow);
    pattern_ = new QLineEdit(editor_);
    pattern_->setPlaceholderText(tr("Text the line contains, e.g. You have been summoned!"));
    regex_ = new QCheckBox(tr("Regular expression"), editor_);
    regex_->setToolTip(tr("A regular expression; (groups) can be used in the text below as {1}, {2}..."));
    auto* patRow = new QHBoxLayout;
    patRow->addWidget(pattern_, 1);
    patRow->addWidget(regex_);
    form->addRow(tr("Watch for"), patRow);
    patternNote_ = new QLabel(editor_);
    patternNote_->setEnabled(false);
    patternNote_->setWordWrap(true);
    form->addRow(QString(), patternNote_);
    display_ = new QLineEdit(editor_);
    display_->setPlaceholderText(tr("What the overlay says ({1} {2}... from the pattern, {line} for the whole line)"));
    form->addRow(tr("Show"), display_);
    sound_ = new QComboBox(editor_);
    sound_->addItem(tr("No sound"), QString());
    for (const auto& s : builtinSounds()) sound_->addItem(tr(s.label), QString(s.id));
    sound_->addItem(tr("Choose a file..."), QString("*file"));
    auto* play = new QPushButton("▶", editor_);
    play->setToolTip(tr("Play it"));
    play->setFixedWidth(32);
    connect(play, &QPushButton::clicked, this, [this] { alerts_.play(sound_->currentData().toString()); });
    auto* soundRow = new QHBoxLayout;
    soundRow->addWidget(sound_, 1);
    soundRow->addWidget(play);
    notify_ = new QCheckBox(tr("Desktop notification"), editor_);
    soundRow->addWidget(notify_);
    form->addRow(tr("Sound"), soundRow);
    speak_ = new QCheckBox(tr("Say"), editor_);
    speech_ = new QLineEdit(editor_);
    speech_->setPlaceholderText(tr("What to say (empty: the text above)"));
    auto* speakRow = new QHBoxLayout;
    speakRow->addWidget(speak_);
    speakRow->addWidget(speech_, 1);
    if (!alerts_.canSpeak()) {
        speak_->setEnabled(false);
        speak_->setToolTip(tr("No text-to-speech voice is installed (on Linux: speech-dispatcher or flite)"));
    }
    form->addRow(tr("Voice"), speakRow);
    timer_ = new QSpinBox(editor_);
    timer_->setRange(0, 24 * 3600);
    timer_->setSuffix(tr(" s"));
    timer_->setSpecialValueText(tr("none"));
    timerLabel_ = new QLineEdit(editor_);
    timerLabel_->setPlaceholderText(tr("Countdown label"));
    warn_ = new QSpinBox(editor_);
    warn_->setRange(0, 3600);
    warn_->setSuffix(tr(" s before"));
    warn_->setSpecialValueText(tr("no warning"));
    warn_->setToolTip(tr("Play the alert sound this long before the countdown ends"));
    auto* timerRow = new QHBoxLayout;
    timerRow->addWidget(timer_);
    timerRow->addWidget(timerLabel_, 1);
    timerRow->addWidget(warn_);
    form->addRow(tr("Countdown"), timerRow);
    cooldown_ = new QSpinBox(editor_);
    cooldown_->setRange(0, 3600);
    cooldown_->setSuffix(tr(" s"));
    cooldown_->setSpecialValueText(tr("none"));
    cooldown_->setToolTip(tr("Ignore repeats this soon after it fired"));
    form->addRow(tr("Quiet for"), cooldown_);
    testLine_ = new QLineEdit(editor_);
    testLine_->setPlaceholderText(tr("Paste a log line to try the trigger on it"));
    auto* test = new QPushButton(tr("Test"), editor_);
    connect(test, &QPushButton::clicked, this, [this] {
        if (row() < 0) return;
        const Trigger& t = triggers_[static_cast<size_t>(row())];
        const QString line = testLine_->text().trimmed().isEmpty() ? t.pattern : testLine_->text().trimmed();
        const QString shown = AlertCenter::test(t, line);
        if (shown.isNull()) {
            testResult_->setText(tr("No match."));
            return;
        }
        testResult_->setText(tr("Matches. Shows: %1").arg(shown.isEmpty() ? tr("(nothing)") : shown));
        alerts_.fireForTest(t, line);
    });
    auto* testRow = new QHBoxLayout;
    testRow->addWidget(testLine_, 1);
    testRow->addWidget(test);
    form->addRow(tr("Try it"), testRow);
    testResult_ = new QLabel(editor_);
    testResult_->setWordWrap(true);
    form->addRow(QString(), testResult_);

    for (QLineEdit* e : {name_, category_, pattern_, display_, speech_, timerLabel_})
        connect(e, &QLineEdit::editingFinished, this, &TriggersPage::store);
    for (QCheckBox* c : {enabled_, regex_, speak_, notify_}) connect(c, &QCheckBox::toggled, this, &TriggersPage::store);
    for (QSpinBox* s : {timer_, warn_, cooldown_}) connect(s, &QSpinBox::valueChanged, this, &TriggersPage::store);
    connect(sound_, &QComboBox::currentIndexChanged, this, [this] {
        if (loading_) return;
        if (sound_->currentData().toString() == "*file") {
            const QString f = QFileDialog::getOpenFileName(this, tr("Alert sound"), {}, tr("Sounds (*.wav)"));
            loading_ = true;
            if (f.isEmpty()) sound_->setCurrentIndex(0);
            else {
                sound_->insertItem(sound_->count() - 1, QFileInfo(f).fileName(), f);
                sound_->setCurrentIndex(sound_->count() - 2);
            }
            loading_ = false;
        }
        store();
    });
    connect(pattern_, &QLineEdit::textChanged, this, [this] {
        if (!regex_->isChecked()) {
            patternNote_->setText(tr("Fires on any line containing this text (any case)."));
            return;
        }
        const QRegularExpression re(pattern_->text());
        patternNote_->setText(re.isValid() ? tr("A regular expression with %1 group(s) for the text below.").arg(re.captureCount())
                                           : tr("Not a valid regular expression: %1").arg(re.errorString()));
    });

    // --- what fired lately --------------------------------------------------------------------------
    recentModel_ = new FnModel({{tr("When")}, {tr("Alert")}, {tr("Said")}});
    recentModel_->text = [this](int r, int c) -> QString {
        const auto& rec = alerts_.recent();
        if (r < 0 || r >= static_cast<int>(rec.size())) return {};
        const auto& f = rec[static_cast<size_t>(r)];
        switch (c) {
            case 0: return QDateTime::fromMSecsSinceEpoch(f.at).toString("HH:mm:ss");
            case 1: return f.quiet ? tr("%1 (quiet)").arg(f.source) : f.source;
            case 2: return f.text.isEmpty() ? f.line : f.text;
        }
        return {};
    };
    recentTable_ = makeTable(recentModel_, {70, 150, 500}, this);
    connect(&alerts_, &AlertCenter::fired, this, [this] { recentModel_->setRows(static_cast<int>(alerts_.recent().size())); });
    auto* recentBox = new QGroupBox(tr("Recent alerts"), this);
    auto* rl = new QVBoxLayout(recentBox);
    rl->addWidget(recentTable_);

    auto* listBox = new QWidget(this);
    auto* lv = new QVBoxLayout(listBox);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->addLayout(tools);
    lv->addWidget(table_, 1);
    auto* top = new QSplitter(Qt::Horizontal, this);
    top->addWidget(listBox);
    top->addWidget(editor_);
    top->setStretchFactor(0, 3);
    top->setStretchFactor(1, 2);
    auto* split = new QSplitter(Qt::Vertical, this);
    split->addWidget(top);
    split->addWidget(recentBox);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);

    auto* v = new QVBoxLayout(this);
    v->addWidget(builtins);
    v->addWidget(split, 1);

    list_->setRows(static_cast<int>(triggers_.size()));
    selectRow(0);
}

void TriggersPage::updatePage(const Snapshot&, bool) {}

int TriggersPage::row() const {
    const int r = table_->currentIndex().row();
    return r >= 0 && r < static_cast<int>(triggers_.size()) ? r : -1;
}

void TriggersPage::selectRow(int r) {
    if (r >= 0 && r < static_cast<int>(triggers_.size())) table_->setCurrentIndex(list_->index(r, 1));
    else load(-1);
}

void TriggersPage::load(int r) {
    loading_ = true;
    editor_->setEnabled(r >= 0 && r < static_cast<int>(triggers_.size()));
    const Trigger t = editor_->isEnabled() ? triggers_[static_cast<size_t>(r)] : Trigger{};
    enabled_->setChecked(t.enabled);
    name_->setText(t.name);
    category_->setText(t.category);
    pattern_->setText(t.pattern);
    regex_->setChecked(t.regex);
    display_->setText(t.display);
    int s = sound_->findData(t.sound);
    if (s < 0 && !t.sound.isEmpty()) {
        sound_->insertItem(sound_->count() - 1, QFileInfo(t.sound).fileName(), t.sound);
        s = sound_->count() - 2;
    }
    sound_->setCurrentIndex(std::max(0, s));
    speak_->setChecked(t.speak);
    speech_->setText(t.speech);
    notify_->setChecked(t.notify);
    timer_->setValue(t.timerSecs);
    timerLabel_->setText(t.timerLabel);
    warn_->setValue(t.timerWarnSecs);
    cooldown_->setValue(t.cooldownSecs);
    testResult_->clear();
    emit pattern_->textChanged(pattern_->text());
    loading_ = false;
}

void TriggersPage::store() {
    if (loading_ || row() < 0) return;
    Trigger& t = triggers_[static_cast<size_t>(row())];
    t.enabled = enabled_->isChecked();
    t.name = name_->text().trimmed();
    t.category = category_->text().trimmed();
    t.pattern = pattern_->text();
    t.regex = regex_->isChecked();
    t.display = display_->text();
    t.sound = sound_->currentData().toString() == "*file" ? QString() : sound_->currentData().toString();
    t.speak = speak_->isChecked();
    t.speech = speech_->text();
    t.notify = notify_->isChecked();
    t.timerSecs = timer_->value();
    t.timerLabel = timerLabel_->text();
    t.timerWarnSecs = warn_->value();
    t.cooldownSecs = cooldown_->value();
    alerts_.setTriggers(triggers_);
    list_->setRows(static_cast<int>(triggers_.size()));
}

void TriggersPage::newFromLine(const QString& shape) {
    // The Unparsed tab writes numbers as #: those become (\d+) groups, the rest is matched as written.
    QString re = "^";
    int groups = 0;
    for (const QString& part : shape.split('#')) {
        if (re.size() > 1) {
            re += R"((\d+))";
            ++groups;
        }
        re += QRegularExpression::escape(part);
    }
    re += "$";
    Trigger t;
    t.name = shape.left(40);
    t.category = tr("Mine");
    t.pattern = groups ? re : shape;
    t.regex = groups > 0;
    t.display = shape.left(60);
    t.sound = "alert";
    triggers_.push_back(t);
    alerts_.setTriggers(triggers_);
    list_->setRows(static_cast<int>(triggers_.size()));
    selectRow(static_cast<int>(triggers_.size()) - 1);
    name_->setFocus();
    name_->selectAll();
}

}  // namespace eqb::ui
