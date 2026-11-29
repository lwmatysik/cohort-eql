#include "ui/AssistantPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSpinBox>
#include <QTextBrowser>
#include <QThread>
#include <QToolButton>
#include <QVBoxLayout>

#include <cstdlib>
#include <utility>

#include "core/Knowledge.h"
#include "ui/CrawlTracker.h"
#include "ui/Util.h"
#include "ui/Gear.h"
#include "core/Kits.h"

namespace eqb::ui {

namespace {

QString cfgKey(const QString& preset, const char* what) { return QStringLiteral("Assistant/%1/%2").arg(preset, QLatin1String(what)); }

// How much game text goes with each question.
struct NotesSize { int docs; int chars; };
NotesSize notesSize() {
    switch (settings().value("Assistant/Notes", 1).toInt()) {
        case 0: return {4, 4000};
        case 2: return {14, 20000};
        default: return {8, 9000};
    }
}

QString thousands(int64_t n) { return QLocale().toString(static_cast<qlonglong>(n)); }

// Lines of `text` as a Markdown block quote.
QString quoted(const QString& text) {
    QString out;
    for (const QString& l : text.trimmed().split('\n')) out += "> " + l + "\n";
    return out;
}

}  // namespace

AssistantPage::AssistantPage(Engine& engine, CrawlTracker& crawl, std::string ragPath, QWidget* parent)
    : Page(parent), engine_(engine), crawl_(crawl), ragPath_(std::move(ragPath)), client_(new LlmClient(this)) {
    preset_ = new QComboBox(this);
    for (const auto& p : llm::presets()) preset_->addItem(p.name, QString::fromLatin1(p.id));
    preset_->setToolTip(tr("Where the questions go"));
    model_ = new QComboBox(this);
    model_->setEditable(true);
    model_->setMinimumContentsLength(22);
    model_->setToolTip(tr("The model to ask. ⟳ lists the ones the server has."));
    refresh_ = new QToolButton(this);
    refresh_->setText(QStringLiteral("⟳"));
    refresh_->setToolTip(tr("List the server's models"));
    auto* conn = new QPushButton(tr("Connection..."), this);
    auto* fresh = new QPushButton(tr("New chat"), this);
    auto* bar = new QHBoxLayout;
    bar->addWidget(new QLabel(tr("Ask"), this));
    bar->addWidget(preset_);
    bar->addWidget(model_, 1);
    bar->addWidget(refresh_);
    bar->addWidget(conn);
    bar->addStretch(1);
    bar->addWidget(fresh);

    view_ = new QTextBrowser(this);
    view_->setOpenExternalLinks(true);
    input_ = new QPlainTextEdit(this);
    input_->setPlaceholderText(tr("Ask about items, spells, zones, named mobs, your crawl... (Enter sends, Shift+Enter for a new line)"));
    input_->setMaximumHeight(90);
    input_->installEventFilter(this);
    send_ = new QPushButton(tr("Send"), this);
    send_->setDefault(true);
    auto* row = new QHBoxLayout;
    row->addWidget(input_, 1);
    row->addWidget(send_);
    dest_ = new QLabel(this);
    dest_->setWordWrap(true);
    status_ = new QLabel(this);
    status_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* foot = new QHBoxLayout;
    foot->addWidget(dest_, 1);
    foot->addWidget(status_);

    auto* v = new QVBoxLayout(this);
    v->addLayout(bar);
    v->addWidget(view_, 1);
    v->addLayout(row);
    v->addLayout(foot);

    renderTimer_.setSingleShot(true);
    renderTimer_.setInterval(60);
    connect(&renderTimer_, &QTimer::timeout, this, &AssistantPage::render);

    const int at = preset_->findData(settings().value("Assistant/Preset", "ollama").toString());
    preset_->setCurrentIndex(std::max(0, at));
    loadConnection();
    connect(preset_, &QComboBox::currentIndexChanged, this, [this] {
        settings().setValue("Assistant/Preset", preset_->currentData().toString());
        loadConnection();
    });
    connect(model_, &QComboBox::currentTextChanged, this, [this](const QString& m) {
        settings().setValue(cfgKey(preset_->currentData().toString(), "Model"), m.trimmed());
    });
    connect(refresh_, &QToolButton::clicked, this, &AssistantPage::refreshModels);
    connect(conn, &QPushButton::clicked, this, &AssistantPage::connectionDialog);
    connect(fresh, &QPushButton::clicked, this, &AssistantPage::newChat);
    connect(send_, &QPushButton::clicked, this, [this] {
        if (client_->busy()) {
            client_->cancel();
            if (!turns_.empty() && turns_.back().streaming) {
                turns_.back().streaming = false;
                turns_.back().meta = tr("stopped");
            }
            send_->setText(tr("Send"));
            render();
        } else {
            send();
        }
    });

    connect(client_, &LlmClient::text, this, [this](const QString& t) {
        if (turns_.empty()) return;
        turns_.back().answer += t;
        scheduleRender();
    });
    connect(client_, &LlmClient::reasoning, this, [this](const QString& t) {
        if (turns_.empty()) return;
        turns_.back().reasoning += t;
        scheduleRender();
    });
    connect(client_, &LlmClient::finished, this, [this](const LlmClient::Usage& u, const QString& error) {
        send_->setText(tr("Send"));
        if (turns_.empty()) return;
        Turn& t = turns_.back();
        t.streaming = false;
        t.error = error;
        QStringList meta{model_->currentText()};
        if (u.inTokens >= 0) meta << tr("%1 in").arg(thousands(u.inTokens)), tokensIn_ += u.inTokens;
        if (u.outTokens >= 0) meta << tr("%1 out").arg(thousands(u.outTokens)), tokensOut_ += u.outTokens;
        meta << tr("%1 s").arg(u.seconds, 0, 'f', 1);
        if (u.outTokens > 0 && u.seconds > 0) meta << tr("%1 tokens/s").arg(u.outTokens / u.seconds, 0, 'f', 1);
        if (u.stopReason == "length" || u.stopReason == "max_tokens")
            meta << tr("cut off at the answer limit (Connection... > Longest answer)");
        t.meta = meta.join(QStringLiteral(" · "));
        if (t.answer.trimmed().isEmpty() && error.isEmpty() && !t.reasoning.isEmpty()) {
            if (last_.think && last_.wire != llm::Wire::Claude) {
                // It thought until it ran out of room. Ask again, answering straight away.
                last_.think = false;
                t.streaming = true;
                t.meta.clear();
                t.notice = tr("It used the whole answer limit thinking, so this answer was asked for without thinking.");
                send_->setText(tr("Stop"));
                client_->send(last_);
                render();
                return;
            }
            t.error = last_.wire == llm::Wire::Claude
                          ? tr("Claude spent the whole answer limit thinking. Raise Longest answer under Connection...")
                          : tr("The model spent the whole answer limit thinking. Raise Longest answer under Connection...");
        }
        updateDestination();
        render();
    });
    connect(client_, &LlmClient::models, this, [this](const QStringList& names, const QString& error) {
        refresh_->setEnabled(true);
        const bool pending = std::exchange(sendWhenModels_, false);
        if (!error.isEmpty()) {
            status_->setText(tr("Couldn't list models: %1").arg(error));
            if (pending) {
                Turn t;
                t.question = input_->toPlainText().trimmed();
                t.error = tr("No model chosen, and the server's model list didn't come: %1").arg(error);
                turns_.push_back(std::move(t));
                input_->clear();
                render();
            }
            return;
        }
        const QString keep = model_->currentText();
        model_->blockSignals(true);
        model_->clear();
        model_->addItems(names);
        model_->setCurrentText(keep.isEmpty() && !names.isEmpty() ? names.front() : keep);
        model_->blockSignals(false);
        settings().setValue(cfgKey(preset_->currentData().toString(), "Model"), model_->currentText());
        status_->setText(tr("%n model(s) on the server", nullptr, static_cast<int>(names.size())));
        if (pending && !model_->currentText().trimmed().isEmpty()) send();
    });
    render();
}

AssistantPage::~AssistantPage() {
    if (builder_) builder_->wait();
}

void AssistantPage::updatePage(const Snapshot&, bool) {}

void AssistantPage::askForCapture(const QString& question) {
    ensureIndex();
    if (builder_) builder_->wait();  // the index first
    QCoreApplication::sendPostedEvents(this);
    input_->setPlainText(question);
    send();
}

void AssistantPage::showEvent(QShowEvent* e) {
    Page::showEvent(e);
    ensureIndex();
    input_->setFocus();
}

bool AssistantPage::eventFilter(QObject* o, QEvent* e) {
    if (o == input_ && e->type() == QEvent::KeyPress) {
        const auto* k = static_cast<QKeyEvent*>(e);
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && !(k->modifiers() & Qt::ShiftModifier)) {
            if (!client_->busy()) send();
            return true;
        }
    }
    return Page::eventFilter(o, e);
}

// --- the search index ---------------------------------------------------------------------------

void AssistantPage::ensureIndex() {
    if (index_.isOpen() || builder_) return;
    const std::string kb = knowledge().isOpen() ? knowledge().path() : std::string();
    if (kb.empty()) {
        indexState_ = tr("Game knowledge isn't installed, so answers come from the model's own memory alone.");
        render();
        return;
    }
    if (rag::upToDate(ragPath_, kb)) {
        std::string err;
        if (index_.open(ragPath_, &err)) indexState_.clear();
        else indexState_ = tr("Couldn't open the game notes: %1").arg(U(err));
        render();
        return;
    }
    // Build it (well under a second) off the UI thread.
    indexState_ = tr("Indexing the game notes...");
    render();
    auto result = std::make_shared<std::string>();
    builder_ = QThread::create([kb, path = ragPath_, result] {
        std::string err;
        if (!rag::build(kb, path, &err)) *result = err.empty() ? "build failed" : err;
    });
    connect(builder_, &QThread::finished, this, [this, result] {
        builder_->deleteLater();
        builder_ = nullptr;
        std::string err = *result;
        if (err.empty() && !index_.open(ragPath_, &err) && err.empty()) err = "cannot open";
        indexState_ = err.empty() ? QString() : tr("Couldn't index the game notes: %1").arg(U(err));
        render();
    });
    builder_->start(QThread::LowPriority);
}

// --- connection ---------------------------------------------------------------------------------

QString AssistantPage::keyFor(const QString& preset) const {
    const QString saved = settings().value(cfgKey(preset, "Key")).toString();
    if (!saved.isEmpty()) return saved;
    if (sessionKeys_.contains(preset)) return sessionKeys_.value(preset);
    if (const llm::Preset* p = llm::presetById(preset); p && !p->keyEnv.isEmpty())
        return qEnvironmentVariable(p->keyEnv.toLatin1().constData());
    return {};
}

AssistantPage::Conn AssistantPage::connection() const {
    Conn c;
    c.preset = preset_->currentData().toString();
    const llm::Preset* p = llm::presetById(c.preset);
    c.wire = p ? p->wire : llm::Wire::OpenAI;
    c.base = settings().value(cfgKey(c.preset, "Base"), p ? p->base : QString()).toString();
    c.model = model_->currentText().trimmed();
    c.key = keyFor(c.preset);
    return c;
}

void AssistantPage::loadConnection() {
    const QString id = preset_->currentData().toString();
    const llm::Preset* p = llm::presetById(id);
    model_->blockSignals(true);
    model_->clear();
    const QString model = settings().value(cfgKey(id, "Model"), p ? p->model : QString()).toString();
    if (p && p->wire == llm::Wire::Claude)  // the current lineup, cheapest-capable first
        model_->addItems({"claude-sonnet-5-5", "claude-haiku-5-5", "claude-opus-5-5", "claude-fable-5-2"});
    model_->setCurrentText(model);
    model_->blockSignals(false);
    updateDestination();
    const Conn c = connection();
    if (c.model.isEmpty() && llm::isLocal(c.base)) refreshModels();  // a local server: just pick what it has
}

void AssistantPage::refreshModels() {
    const Conn c = connection();
    if (c.base.isEmpty()) {
        status_->setText(tr("Set the server address under Connection..."));
        return;
    }
    refresh_->setEnabled(false);
    status_->setText(tr("Asking %1 for its models...").arg(llm::hostOf(c.base)));
    client_->listModels(c.wire, c.base, c.key);
}

void AssistantPage::updateDestination() {
    const Conn c = connection();
    const QString host = llm::hostOf(c.base);
    QString where;
    if (host.isEmpty()) where = tr("No server set - see Connection...");
    else if (llm::isLocal(c.base)) where = tr("Questions go to <b>%1</b> - your own machine or network, no charge.").arg(host.toHtmlEscaped());
    else where = tr("Questions go over the internet to <b>%1</b> - billed per token to your API key.").arg(host.toHtmlEscaped());
    if (settings().value("Assistant/ShareGameData", true).toBool())
        where += tr(" Your character's stats from the log go with them.");
    dest_->setText(where);
    if (tokensIn_ || tokensOut_)
        status_->setText(tr("This chat: %1 tokens in, %2 out").arg(thousands(tokensIn_), thousands(tokensOut_)));
}

void AssistantPage::connectionDialog() {
    const QString id = preset_->currentData().toString();
    const llm::Preset* p = llm::presetById(id);
    QDialog d(this);
    d.setWindowTitle(tr("Assistant connection - %1").arg(preset_->currentText()));
    auto* form = new QFormLayout;
    auto* note = new QLabel(p ? p->note : QString(), &d);
    note->setWordWrap(true);
    form->addRow(note);
    auto* base = new QLineEdit(settings().value(cfgKey(id, "Base"), p ? p->base : QString()).toString(), &d);
    base->setPlaceholderText(p ? p->base : QString());
    form->addRow(tr("Server address"), base);
    auto* key = new QLineEdit(&d);
    key->setEchoMode(QLineEdit::Password);
    key->setText(settings().value(cfgKey(id, "Key")).toString().isEmpty() ? sessionKeys_.value(id) : settings().value(cfgKey(id, "Key")).toString());
    QString keyHint = p && p->needsKey ? tr("Required.") : tr("Usually not needed for a local server.");
    if (p && !p->keyEnv.isEmpty()) keyHint += tr(" Or set %1 in the environment.").arg(p->keyEnv);
    key->setPlaceholderText(keyHint);
    form->addRow(tr("API key"), key);
    auto* remember = new QCheckBox(tr("Remember the key on this computer (kept unencrypted in the settings file)"), &d);
    remember->setChecked(!settings().value(cfgKey(id, "Key")).toString().isEmpty());
    form->addRow(QString(), remember);
    auto* maxTok = new QSpinBox(&d);
    maxTok->setRange(256, 64000);
    maxTok->setSingleStep(256);
    maxTok->setValue(settings().value("Assistant/MaxTokens", 4096).toInt());
    maxTok->setToolTip(tr("The most an answer may use, thinking included. Caps the cost of each answer on paid APIs."));
    form->addRow(tr("Longest answer (tokens)"), maxTok);
    auto* ctx = new QSpinBox(&d);
    ctx->setRange(2048, 262144);
    ctx->setSingleStep(2048);
    ctx->setValue(settings().value("Assistant/ContextTokens", 16384).toInt());
    ctx->setToolTip(tr("Ollama only: its context window. Ollama's small default would cut off the game notes."));
    form->addRow(tr("Context window (Ollama)"), ctx);
    auto* notes = new QComboBox(&d);
    notes->addItems({tr("Few (small local models)"), tr("Normal"), tr("Lots (big models, costs more)")});
    notes->setCurrentIndex(settings().value("Assistant/Notes", 1).toInt());
    form->addRow(tr("Game notes per question"), notes);
    auto* share = new QCheckBox(tr("Include my character's stats from the log (name, level, zone, crawl...)"), &d);
    share->setChecked(settings().value("Assistant/ShareGameData", true).toBool());
    form->addRow(QString(), share);
    auto* thinkFirst = new QCheckBox(tr("Let local models think before answering (slower - often minutes - sometimes better)"), &d);
    thinkFirst->setChecked(settings().value("Assistant/Think", false).toBool());
    thinkFirst->setToolTip(tr("For reasoning models on Ollama, llama.cpp or vLLM (Qwen3, DeepSeek-R1...). Thinking gets 8192 tokens "
                              "of its own on top of the longest answer; if it still runs out, the question is asked again "
                              "without thinking. Paid APIs decide for themselves."));
    form->addRow(QString(), thinkFirst);
    auto* think = new QCheckBox(tr("Show the model's reasoning, when it shares it"), &d);
    think->setChecked(settings().value("Assistant/ShowReasoning", false).toBool());
    form->addRow(QString(), think);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    auto* v = new QVBoxLayout(&d);
    v->addLayout(form);
    v->addWidget(buttons);
    d.resize(640, d.sizeHint().height());
    if (d.exec() != QDialog::Accepted) return;

    QSettings& cfg = settings();
    cfg.setValue(cfgKey(id, "Base"), base->text().trimmed().isEmpty() && p ? p->base : base->text().trimmed());
    if (remember->isChecked()) {
        cfg.setValue(cfgKey(id, "Key"), key->text().trimmed());
        sessionKeys_.remove(id);
    } else {
        cfg.remove(cfgKey(id, "Key"));
        sessionKeys_.insert(id, key->text().trimmed());
    }
    cfg.setValue("Assistant/MaxTokens", maxTok->value());
    cfg.setValue("Assistant/ContextTokens", ctx->value());
    cfg.setValue("Assistant/Notes", notes->currentIndex());
    cfg.setValue("Assistant/ShareGameData", share->isChecked());
    cfg.setValue("Assistant/ShowReasoning", think->isChecked());
    cfg.setValue("Assistant/Think", thinkFirst->isChecked());
    updateDestination();
    render();
    if (model_->currentText().trimmed().isEmpty()) refreshModels();  // a new server: see what it has
}

// --- asking -------------------------------------------------------------------------------------

// A Dungeon Crawl under way where you are. (The tracker follows a "run" of every zone you enter;
// it's only a crawl where there's a rare list to work through.)
static bool inCrawl(const CrawlTracker& c) { return c.here().inRun && c.here().list.rares > 0; }

QString AssistantPage::playerContext() const {
    const Snapshot s = engine_.snapshot();
    const SessionStats& ss = s.session;
    QStringList l;
    if (!s.status.character.empty()) l << tr("Character: %1 on the %2 server").arg(U(s.status.character), U(s.status.server));
    if (ss.level > 0) l << tr("Level: %1").arg(ss.level);
    if (!ss.zone.empty()) l << tr("Current zone: %1").arg(U(ss.zone));
    if (ss.loc.ts > 0 && ss.loc.zone == ss.zone)
        l << tr("Last /loc there: %1, %2, %3 (y, x, z), %4 minutes ago")
                 .arg(ss.loc.y, 0, 'f', 0)
                 .arg(ss.loc.x, 0, 'f', 0)
                 .arg(ss.loc.z, 0, 'f', 0)
                 .arg(std::max<int64_t>(0, (QDateTime::currentSecsSinceEpoch() - ss.loc.ts) / 60));
    l << tr("This play session: %1 kills, %2 deaths, %3% experience gained%4")
             .arg(ss.kills)
             .arg(ss.deaths)
             .arg(ss.xpPct, 0, 'f', 1)
             .arg(ss.aaTotal >= 0 ? tr(", %1 AA points banked").arg(ss.aaTotal) : QString());
    if (!ss.stance.empty()) l << tr("Stance: %1").arg(U(ss.stance));
    if (!s.recent.empty()) {
        const Encounter& e = *s.recent.front();
        QStringList who;
        for (const auto& t : e.targets) who << U(t.name) + (t.killed ? tr(" (killed)") : QString());
        l << tr("Last fight: %1 - %2 s, %3 damage dealt by your side")
                 .arg(who.mid(0, 6).join(", "))
                 .arg(e.duration())
                 .arg(thousands(e.totalDealt));
    }
    QStringList added, removed;
    for (const auto& [zone, list] : crawl_.overrides())
        for (const auto& o : list) {
            // Stored under the log's name for the dungeon ("ruins of old guk"); say the wiki's too ("Lower Guk").
            QString where = U(zone);
            if (index_.isOpen())
                for (const auto& h : index_.byName(zone, 3))
                    if (h.kind == "zone" && rag::nameKey(h.title) != zone) where = U(h.title) + ", which the log calls " + U(zone);
            (o.include ? added : removed) << QStringLiteral("%1 (%2)").arg(U(o.name), where);
        }
    if (!added.isEmpty()) l << tr("Rares the player added to Dungeon Crawl checklists themselves (the wiki's list misses them): %1").arg(added.join(", "));
    if (!removed.isEmpty()) l << tr("Wiki-listed crawl rares the player found aren't needed: %1").arg(removed.join(", "));
    if (gear_) {
        // What they're building and hunting for.
        if (gear_->trio().size() == 3) {
            QStringList codes;
            for (const auto& c : gear_->trio()) codes << U(kits::className(c));
            QString t = tr("Class trio: %1%2").arg(codes.join("/"), gear_->trioGuessed() ? tr(" (guessed by the app from their spells)") : QString());
            if (!gear_->role().empty()) t += tr("; looking at TrioForge's %1 kit at item tier +%2").arg(U(kits::roleName(gear_->role()))).arg(gear_->tier());
            l << t;
        }
        QStringList want, got;
        for (const auto& h : gear_->hunt()) {
            if (const auto* own = gear_->owned(h.item)) {
                got << U(h.item) + (own->tier > 0 ? QString(" +%1").arg(own->tier) : QString());
                continue;
            }
            QString w = U(h.item);
            const auto src = gear_->sourcesOf(h.item);
            if (!src.empty()) {
                const auto& s0 = src.front();
                w += !s0.quest.empty() ? tr(" (quest: %1)").arg(U(s0.quest))
                     : !s0.craft.empty() ? tr(" (crafted: %1)").arg(U(s0.craft))
                     : s0.mob.empty() ? tr(" (%1)").arg(U(s0.zone))
                                       : tr(" (%1 in %2)").arg(U(s0.mob), U(s0.zone));
            }
            if (want.size() < 12) want << w;
        }
        if (!want.isEmpty()) l << tr("Their treasure hunt (gear they want and haven't found): %1").arg(want.join("; "));
        if (!got.isEmpty()) l << tr("Hunt items already found: %1").arg(got.mid(0, 10).join(", "));
        if (s.status.logId > 0) {
            auto f = gear_->db().factions(s.status.logId, ss.start ? ss.start : INT64_MAX);
            std::stable_sort(f.begin(), f.end(), [](const auto& a, const auto& b) { return std::llabs(a.sinceNet) > std::llabs(b.sinceNet); });
            QStringList moved;
            for (const auto& r : f)
                if (r.sinceHits > 0 && moved.size() < 5)
                    moved << QString("%1 %2%3").arg(U(r.faction)).arg(r.sinceNet > 0 ? "+" : "").arg(r.sinceNet);
            if (!moved.isEmpty()) l << tr("Faction changes this session (sums of the log's adjustments): %1").arg(moved.join(", "));
            QStringList open, done;
            for (const auto& t : gear_->db().tasks(s.status.logId)) {
                if (t.achievement) {
                    if (done.size() < 3) done << U(t.task);
                } else if (t.assigned && QDateTime::currentSecsSinceEpoch() - t.last < 14 * 86400 && open.size() < 8) {
                    open << U(t.task);
                }
            }
            if (!open.isEmpty()) l << tr("Tasks assigned or updated in the last two weeks (the log doesn't say which are finished): %1").arg(open.join("; "));
            if (!done.isEmpty()) l << tr("Latest achievements: %1").arg(done.join("; "));
            if (const auto d = gear_->db().lastDeath(s.status.logId))
                l << tr("Last death: %1 ago in %2%3")
                         .arg(duration(QDateTime::currentSecsSinceEpoch() - d->ts), U(d->zone),
                              d->killer.empty() ? QString() : tr(", killed by %1").arg(U(d->killer)));
        }
    }
    const auto& here = crawl_.here();
    if (inCrawl(crawl_)) {
        QStringList left;
        for (const auto& it : here.list.items)
            if (!it.killed && !it.removed && !it.notNeeded) left << U(it.name) + (it.level.empty() ? QString() : " (L" + U(it.level) + ")");
        l << tr("Dungeon Crawl in progress in %1: %2 of %3 rares killed%4")
                 .arg(here.zone)
                 .arg(here.list.raresKilled)
                 .arg(here.list.rares)
                 .arg(left.isEmpty() ? QString() : tr("; still to kill: %1").arg(left.join(", ")));
    }
    return l.join('\n');
}

QString AssistantPage::buildSystem(const QString& question, std::vector<Source>& sources) const {
    QString sys = tr(
        "You are the assistant in EQ Legends Buddy, a companion app for EverQuest Legends - a classic-era EverQuest "
        "server with changes of its own (Dungeon Crawls with rare-kill checklists, its own item and spell tuning).\n"
        "Answer from the GAME NOTES below when they cover the question, citing them like [2]. When they don't, say so, "
        "then answer from general EverQuest knowledge and flag it as such: EverQuest Legends can differ from classic "
        "EverQuest. Answer what was asked, briefly and practically - a short paragraph or list unless more is "
        "needed. Use the player's details only where they bear on the question. /loc coordinates are y, x, z.\n");
    const bool share = settings().value("Assistant/ShareGameData", true).toBool();
    if (share) {
        const QString who = playerContext();
        if (!who.isEmpty()) sys += tr("\nTHE PLAYER (from their own game log):\n") + who + "\n";
    }
    if (!index_.isOpen()) return sys;

    // What to look up: the question, plus the previous one for short follow-ups ("and in Befallen?").
    QString query = question;
    if (question.split(' ', Qt::SkipEmptyParts).size() < 6 && !turns_.empty() && turns_.size() >= 2)
        query = turns_[turns_.size() - 2].question + " " + question;
    // A gear question that names no trio ("what's my best primary?") means theirs: add its classes
    // so the search finds their kit.
    if (share && gear_ && gear_->trio().size() == 3) {
        static const QRegularExpression gearWords(QStringLiteral("\\b(best|bis|upgrade|gear|kit|slot|equip|wear|weapon)"),
                                                  QRegularExpression::CaseInsensitiveOption);
        bool slot = gearWords.match(question).hasMatch(), named = false;
        for (const QString& w : question.toLower().split(QRegularExpression("[^a-z]+"), Qt::SkipEmptyParts)) {
            slot = slot || !kits::slotWords(S(w)).empty();
            named = named || !kits::classCode(S(w)).empty();
        }
        if (slot && !named)
            for (const auto& c : gear_->trio()) query += " " + U(c);
    }
    const NotesSize size = notesSize();
    std::vector<rag::Hit> hits;
    // Whole words: "where" isn't "here".
    static const QRegularExpression hereWords(QStringLiteral("\\b(here|this zone|this dungeon|where am i|nearby|around me)\\b"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression crawlWord(QStringLiteral("\\bcrawl"), QRegularExpression::CaseInsensitiveOption);
    const bool aboutHere = hereWords.match(question).hasMatch() || (crawlWord.match(question).hasMatch() && inCrawl(crawl_));
    if (share && aboutHere) {
        const std::string zone = engine_.snapshot().session.zone;
        if (!zone.empty()) hits = index_.byName(zone, 1);
    }
    const size_t used = hits.empty() ? 0 : hits.front().body.size();
    for (auto& h : index_.search(S(query), size.docs, static_cast<size_t>(size.chars) > used ? static_cast<size_t>(size.chars) - used : 0))
        if (std::none_of(hits.begin(), hits.end(), [&](const rag::Hit& x) { return x.id == h.id; })) hits.push_back(std::move(h));
    if (hits.empty()) {
        sys += tr("\nGAME NOTES: nothing in the notes matched this question.\n");
        return sys;
    }
    sys += tr("\nGAME NOTES (from the EverQuest Legends Wiki, eqlwiki.com, and TrioForge: its game rules, and its "
              "best-gear kits for each class trio - an EverQuest Legends character is three classes at once - which are "
              "computed by TrioForge's scoring of the items' stats, so say they're TrioForge's picks. An item noted as "
              "probably not in EverQuest Legends is from content the server doesn't have yet):\n");
    for (size_t i = 0; i < hits.size(); ++i) {
        const rag::Hit& h = hits[i];
        sys += QStringLiteral("\n[%1] %2\n").arg(i + 1).arg(U(h.body).trimmed());
        sources.push_back({U(h.title), U(h.url)});
    }
    return sys;
}

void AssistantPage::send() {
    const QString q = input_->toPlainText().trimmed();
    if (q.isEmpty() || client_->busy()) return;
    const Conn c = connection();
    const llm::Preset* p = llm::presetById(c.preset);
    if (!c.base.isEmpty() && c.model.isEmpty() && !sendWhenModels_) {
        // No model picked yet: ask the server what it has, take the first, and send then.
        sendWhenModels_ = true;
        refreshModels();
        return;
    }
    Turn t;
    t.question = q;
    if (c.base.isEmpty()) t.error = tr("Set the server address under Connection... first.");
    else if (c.model.isEmpty()) t.error = tr("Choose a model first (⟳ lists the ones the server has).");
    else if (p && p->needsKey && c.key.isEmpty()) t.error = tr("This provider needs an API key: add it under Connection...");
    input_->clear();
    if (!t.error.isEmpty()) {
        turns_.push_back(std::move(t));
        render();
        return;
    }
    llm::Request r;
    r.wire = c.wire;
    r.base = c.base;
    r.model = c.model;
    r.key = c.key;
    r.maxTokens = settings().value("Assistant/MaxTokens", 4096).toInt();
    r.contextTokens = settings().value("Assistant/ContextTokens", 16384).toInt();
    r.think = settings().value("Assistant/Think", false).toBool();
    // A local server doesn't bill, so its thinking gets room of its own on top of the answer's.
    if (r.think && llm::isLocal(r.base) && r.wire != llm::Wire::Claude) r.maxTokens += settings().value("Assistant/ThinkTokens", 8192).toInt();
    turns_.push_back(std::move(t));
    r.system = buildSystem(q, turns_.back().sources);
    // The conversation so far (the last few exchanges), then this question.
    const size_t first = turns_.size() > 7 ? turns_.size() - 7 : 0;
    for (size_t i = first; i + 1 < turns_.size(); ++i) {
        const Turn& old = turns_[i];
        if (!old.error.isEmpty() || old.answer.trimmed().isEmpty()) continue;
        r.messages.push_back({"user", old.question});
        r.messages.push_back({"assistant", old.answer});
    }
    r.messages.push_back({"user", q});
    turns_.back().streaming = true;
    send_->setText(tr("Stop"));
    last_ = r;
    client_->send(r);
    render();
}

void AssistantPage::newChat() {
    client_->cancel();
    turns_.clear();
    tokensIn_ = tokensOut_ = 0;
    send_->setText(tr("Send"));
    status_->clear();
    updateDestination();
    render();
}

// --- the transcript -----------------------------------------------------------------------------

void AssistantPage::scheduleRender() {
    if (!renderTimer_.isActive()) renderTimer_.start();
}

void AssistantPage::render() {
    QScrollBar* sb = view_->verticalScrollBar();
    const bool atEnd = sb->value() >= sb->maximum() - 4;
    QString md;  // (Qt's Markdown underlines _this_, so emphasis is *this*)
    if (turns_.empty()) {
        md += tr("### Ask about the game\n\n"
                 "Questions are answered by the model you pick above, with the most relevant notes on items, spells, "
                 "AAs, zones and named mobs looked up for each one, and your own character's situation from the log.\n\n"
                 "Try: *Where does an evil eye spawn in Lower Guk?* · *What drops a Fine Steel Rapier?* · "
                 "*Which crawl rares am I still missing?* · *What spell makes someone's body pulse with energy?*\n\n");
        if (index_.isOpen())
            md += tr("*Game notes: %1 documents from the wiki snapshot of %2.*\n\n")
                      .arg(U(index_.meta("docs")), U(index_.meta("knowledge_scraped_at")).left(10));
    }
    if (!indexState_.isEmpty()) md += "*" + indexState_ + "*\n\n";
    const bool showThinking = settings().value("Assistant/ShowReasoning", false).toBool();
    for (const Turn& t : turns_) {
        md += tr("**You:** ") + t.question + "\n\n";
        if (!t.reasoning.isEmpty()) {
            if (showThinking) md += quoted(t.reasoning) + "\n";
            else if (t.streaming && t.answer.isEmpty())
                md += tr("*thinking... (%n word(s))*\n\n", nullptr, static_cast<int>(t.reasoning.split(' ', Qt::SkipEmptyParts).size()));
        } else if (t.streaming && t.answer.isEmpty()) {
            md += tr("*waiting for the model...*\n\n");
        }
        if (!t.answer.isEmpty()) md += t.answer.trimmed() + (t.streaming ? QStringLiteral(" ▍") : QString()) + "\n\n";
        if (!t.error.isEmpty()) md += tr("**Problem:** ") + t.error + "\n\n";
        if (!t.notice.isEmpty()) md += "*" + t.notice + "*\n\n";
        if (!t.meta.isEmpty()) md += "*" + t.meta + "*\n\n";
        if (!t.sources.empty() && !t.streaming) {
            QStringList s;
            for (size_t i = 0; i < t.sources.size(); ++i)
                s << (t.sources[i].url.isEmpty() ? QStringLiteral("[%1] %2").arg(i + 1).arg(t.sources[i].title)
                                                 : QStringLiteral("[%1] [%2](%3)").arg(i + 1).arg(t.sources[i].title, t.sources[i].url));
            md += tr("*Notes sent:* ") + s.join(QStringLiteral(" · ")) + "\n\n";
        }
        md += "---\n\n";
    }
    view_->setMarkdown(md);
    if (atEnd) sb->setValue(sb->maximum());
}

}  // namespace eqb::ui
