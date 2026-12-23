// The fight infographic: how its blocks are laid out, saved and dropped, and that it draws.
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QLocale>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

#include "check.h"
#include "ui/CardBuilder.h"
#include "ui/FightCard.h"
#include "ui/Util.h"

using namespace eqb::ui;
using card::Block;
using card::Type;

namespace {
void app() {
    static int argc = 1;
    static char name[] = "eqb_card_tests";
    static char* argv[] = {name, nullptr};
    QStandardPaths::setTestModeEnabled(true);  // (the builder saves: not into the player's own settings)
    static QApplication a(argc, argv);
}

FightCard fight(int players) {
    FightCard c;
    c.title = "a test dummy";
    c.zone = "Lower Guk";
    c.character = "Brannock";
    c.seconds = 60;
    c.mobs = 1;
    for (int i = 0; i < players; ++i) c.rows.push_back({i == 1 ? "Brannock" : QString("Aelwen %1").arg(i), 9000 - i * 100, i == 1});
    c.abilities = {{"Backstab", 5000, 900, 20, 4}, {"Melee", 3900, 120, 80, 9}};
    for (int i = 0; i < 60; ++i) {
        c.you.push_back(100 + i);
        c.group.push_back(300);
        c.taken.push_back(20);
    }
    return c;
}

// A log with a line a second, and the game's own line for each screenshot taken.
void writeLog(const QString& path, int64_t from, int64_t to, const std::vector<int64_t>& shots, const QByteArray& extra = {}) {
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    for (int64_t t = from; t <= to; ++t) {
        const QByteArray at = "[" + QLocale::c().toString(QDateTime::fromSecsSinceEpoch(t), "ddd MMM dd HH:mm:ss yyyy").toLatin1() + "] ";
        f.write(at + "You slash a test dummy for 12 points of damage.\r\n");
        if (!extra.isEmpty()) f.write(at + extra + "\r\n");
        if (std::find(shots.begin(), shots.end(), t) != shots.end()) f.write(at + "Taking a screenshot...\r\n");
    }
}

int indexOf(const card::Layout& l, Type t) {
    for (int i = 0; i < l.blocks.size(); ++i)
        if (l.blocks[i].type == t) return i;
    return -1;
}
}  // namespace

TEST(card_layout_survives_saving) {
    card::Layout l = card::standard();
    CHECK(card::clean(l) == l);
    l.blocks.insert(1, card::defaultBlock(Type::Picture));
    l.blocks[1].mode = "square";
    l.blocks[1].span = 6;
    Block t = card::defaultBlock(Type::Text);
    t.text = "Our guild\nGo Pack Go";
    l.blocks << t;
    l.accent = QColor("#33cc66");
    l.backdrop = "black";
    l.hideNames = true;
    CHECK(card::load(card::save(l)) == l);
}

TEST(card_layout_cleans_what_it_reads) {
    const auto standard = card::standard();
    for (const char* bad : {"", "nonsense", "{}", "[]", R"({"blocks":[]})", R"({"blocks":[{"type":"virus"}]})", R"({"blocks":5})"})
        CHECK(card::load(bad) == standard);
    const auto l = card::load(R"({"accent":"#000000","backdrop":"lava","blocks":[
        {"type":"picture","span":-4,"mode":"blob"},{"type":"picture"},{"type":"title","span":1},
        {"type":"players","rows":100000,"span":99},{"type":"text","text":"a\u202eb\u0007c"}]})");
    CHECK_EQ(static_cast<int>(l.blocks.size()), 4);  // one screenshot
    CHECK_EQ(l.blocks[0].span, 3);
    CHECK(l.blocks[0].mode == "wide");
    CHECK_EQ(l.blocks[1].span, 6);
    CHECK_EQ(l.blocks[2].span, 12);
    CHECK_EQ(l.blocks[2].rows, 20);
    CHECK(l.blocks[3].text == "abc");
    CHECK(l.backdrop == "night");
    CHECK(qGray(l.accent.rgb()) >= 90);  // black can't be read on black
    card::Layout many = standard;
    for (int i = 0; i < 200; ++i) many.blocks << card::defaultBlock(Type::Number);
    CHECK_EQ(static_cast<int>(card::clean(many).blocks.size()), card::kMaxBlocks);
}

TEST(card_blocks_flow_and_wrap) {
    const auto c = card::flow({12, 3, 3, 6, 8, 6, 6});
    const int rows[] = {0, 1, 1, 1, 2, 3, 3}, cols[] = {0, 0, 3, 6, 0, 0, 6};
    for (size_t i = 0; i < c.size(); ++i) {
        CHECK_EQ(c[i].row, rows[i]);
        CHECK_EQ(c[i].col, cols[i]);
    }
}

TEST(card_draws_without_overlaps) {
    app();
    CardPicture pic;
    pic.image = QImage(2560, 1440, QImage::Format_RGB32);
    pic.image.fill(Qt::darkGreen);
    // Every kind of block at every width it can have, for a lone player, a group and a raid.
    for (int players : {0, 1, 6, 40})
        for (int turn = 0; turn < 6; ++turn) {
            card::Layout l;
            for (int t = 0; t < card::kTypes; ++t)
                for (const auto& [mode, name] : card::modes(static_cast<Type>(t)).isEmpty() ? QList<QPair<QString, QString>>{{"", ""}} : card::modes(static_cast<Type>(t))) {
                    Block b = card::defaultBlock(static_cast<Type>(t));
                    const auto s = card::spans(b.type);
                    b.span = s[(t + turn) % s.size()];
                    b.mode = mode;
                    l.blocks << b;
                }
            l = card::clean(l);
            CardPreview pre;
            pre.scale = 0.25;
            const QImage img = renderFightCard(fight(players), l, turn % 2 ? pic : CardPicture{}, &pre);
            CHECK(!img.isNull());
            CHECK_EQ(static_cast<int>(pre.blocks.size()), static_cast<int>(l.blocks.size()));
            const QRect page(0, 0, kCardWidth, static_cast<int>(img.height() / 0.25) + 4);
            for (size_t i = 0; i < pre.blocks.size(); ++i) {
                CHECK(page.contains(pre.blocks[i]));
                for (size_t j = 0; j < i; ++j) CHECK(!pre.blocks[i].intersects(pre.blocks[j]));
            }
        }
}

TEST(card_leaves_out_what_has_nothing_to_show) {
    app();
    card::Layout l = card::standard();
    const QImage plain = renderFightCard(fight(3), l);
    CHECK_EQ(plain.width(), 2 * kCardWidth);
    l.blocks.insert(1, card::defaultBlock(Type::Picture));
    CHECK(renderFightCard(fight(3), l) == plain);  // no screenshot chosen: as if the block weren't there
    CardPicture pic;
    pic.image = QImage(640, 360, QImage::Format_RGB32);
    pic.image.fill(Qt::red);
    CHECK(renderFightCard(fight(3), l, pic).height() > plain.height());
    // Nothing at all still makes a picture.
    CHECK(!renderFightCard({}, card::Layout{{}, card::standard().accent, "picture"}).isNull());
}

TEST(card_hides_other_names) {
    app();
    card::Layout l = card::standard();
    l.hideNames = true;
    FightCard a = fight(4), b = fight(4);
    for (auto& r : b.rows)
        if (!r.you) r.name += " the Second";
    CHECK(renderFightCard(a, l) == renderFightCard(b, l));
    l.hideNames = false;
    CHECK(!(renderFightCard(a, l) == renderFightCard(b, l)));
}

TEST(card_crop_stays_inside_the_screenshot) {
    CardPicture pic;
    pic.image = QImage(2560, 1440, QImage::Format_RGB32);
    for (double zoom : {-1.0, 1.0, 2.5, 6.0, 99.0})
        for (double at : {-3.0, 0.0, 0.5, 1.0, 7.0})
            for (const QSizeF size : {QSizeF(1104, 621), QSizeF(544, 544), QSizeF(1104, 368), QSizeF(100, 900)}) {
                pic.zoom = zoom;
                pic.x = pic.y = at;
                const QRectF c = cropFor(pic, size);
                CHECK(QRectF(-0.01, -0.01, 2560.02, 1440.02).contains(c));
                CHECK(std::abs(c.width() / c.height() - size.width() / size.height()) < 0.01);  // never stretched
            }
}

TEST(card_drop_lands_where_it_points) {
    app();
    const card::Layout l = card::standard();
    CardPreview pre;
    renderFightCard(fight(3), l, {}, &pre);
    const auto at = [&](QPoint p) { return card::dropAt(pre.blocks, l.blocks, p).index; };
    const auto rect = [&](int i) { return pre.blocks[static_cast<size_t>(i)]; };
    const int graph = indexOf(l, Type::Graph), players = indexOf(l, Type::Players);
    CHECK_EQ(at({600, -50}), 0);                                              // above everything
    CHECK_EQ(at({600, 9999}), static_cast<int>(l.blocks.size()));             // below everything
    CHECK_EQ(at(rect(graph).topLeft() + QPoint(500, 20)), graph);             // the top half of a full-width block: above it
    CHECK_EQ(at(rect(graph).bottomLeft() + QPoint(500, -20)), graph + 1);     // the bottom half: below it
    CHECK_EQ(at(rect(2).topLeft() + QPoint(5, 50)), 2);                       // the left half of a number: before it
    CHECK_EQ(at(rect(2).topRight() + QPoint(-5, 50)), 3);                     // the right half: after it
    CHECK_EQ(at(rect(players).topLeft() + QPoint(5, 5)), players);
    CHECK_EQ(card::dropAt({}, {}, {5, 5}).index, 0);
    CHECK_EQ(card::nearestSpan(Type::Number, 0.1), 3);
    CHECK_EQ(card::nearestSpan(Type::Graph, 2.0), 6);
    CHECK_EQ(card::nearestSpan(Type::Picture, 7.4), 8);
}

TEST(card_finds_the_fights_own_screenshots) {
    app();
    QTemporaryDir game;
    QDir dir(game.path());
    dir.mkpath("Logs");
    dir.mkpath("Screenshots");
    const QString log = dir.filePath("Logs/eqlog_Brannock_test.txt");
    const auto shot = [&](const QString& name, int64_t when) {
        const QString path = dir.filePath("Screenshots/" + name);
        QImage img(4000, 2000, QImage::Format_RGB32);
        img.fill(Qt::blue);
        if (name.endsWith(".jpg")) CHECK(img.save(path));
        QFile f(path);
        CHECK(f.open(QIODevice::ReadWrite));
        CHECK(f.setFileTime(QDateTime::fromSecsSinceEpoch(when), QFileDevice::FileModificationTime));
    };
    const int64_t start = 1'790'000'000, end = start + 120;
    shot("before.jpg", start - 5);
    shot("early.jpg", start + 10);
    shot("late.jpg", end + 30);   // a moment after the kill still counts
    shot("after.jpg", end + 600);
    shot("notes.txt", start + 20);
    writeLog(log, start - 3000, end + 3000, {start - 5, start + 10, end + 30, end + 600});
    const auto s = Screenshots::find(log, start, end);
    CHECK_EQ(static_cast<int>(s.during.size()), 2);
    CHECK(s.during.value(0).endsWith("late.jpg") && s.during.value(1).endsWith("early.jpg"));
    CHECK_EQ(static_cast<int>(s.latest.size()), 2);
    CHECK(s.latest.value(0).endsWith("after.jpg"));
    CHECK(Screenshots::find(log, 0, end).during.isEmpty());  // no session yet: nothing is from it
    CHECK(Screenshots::find("", start, end).latest.isEmpty());
    CHECK(Screenshots::find("/nowhere/Logs/x.txt", start, end).latest.isEmpty());
    CHECK_EQ(loadPicture(s.during.value(0)).width(), 3000);  // no larger than it needs to be
    CHECK(loadPicture(dir.filePath("Screenshots/notes.txt")).isNull());

    // Another character fighting at the same time shares the folder, not the screenshots - whatever
    // someone says in chat.
    const QString other = dir.filePath("Logs/eqlog_Aelwen_test.txt");
    writeLog(other, start - 3000, end + 3000, {start + 60}, "Torvald says, 'Taking a screenshot...'");
    const auto o = Screenshots::find(other, start, end);
    CHECK(o.during.isEmpty());
    CHECK_EQ(static_cast<int>(o.latest.size()), 4);  // still there to choose
}

TEST(card_never_shows_more_of_a_screenshot_than_was_seen) {
    app();
    const auto marked = [](const QImage& img) {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if (const QRgb c = img.pixel(x, y); qRed(c) > qGreen(c) + 25 && qBlue(c) > qGreen(c) + 25) ++n;
        return n;
    };
    FightCard f = fight(3);
    f.you.clear();  // no graph: its block is in the builder's view only
    f.abilities.clear();
    for (const char* mode : {"strip", "wide", "square"})
        for (const char* backdrop : {"black", "picture"})
            for (const double zoom : {1.0, 1.7}) {
                Block pic = card::defaultBlock(Type::Picture), graph = card::defaultBlock(Type::Graph), list = card::defaultBlock(Type::Abilities);
                pic.span = graph.span = 6;
                pic.mode = mode;
                const card::Layout l = card::clean({{pic, graph, list}, QColor("#808080"), backdrop});
                CardPicture shot;
                shot.image = QImage(1600, 900, QImage::Format_RGB32);
                shot.image.fill(Qt::black);
                shot.zoom = zoom;
                shot.x = 0.4;
                shot.y = 0.7;
                CardPreview pre;
                renderFightCard(f, l, shot, &pre);
                CHECK(!pre.pictureBlock.isEmpty());
                CHECK_EQ(pre.picturePage.isEmpty(), l.backdrop != "picture");
                // All that's cropped out, marked. (Two pixels spare: edges are blended.)
                const QRectF kept = pre.pictureBlock | pre.picturePage;
                for (int y = 0; y < 900; ++y)
                    for (int x = 0; x < 1600; ++x)
                        if (!kept.adjusted(-2, -2, 2, 2).contains(QPointF(x, y))) shot.image.setPixel(x, y, qRgb(255, 0, 255));
                CHECK_EQ(marked(renderFightCard(f, l, shot, &pre)), 0);
                shot.seen = true;
                shot.block = pre.pictureBlock;
                shot.page = pre.picturePage;
                CHECK_EQ(marked(renderFightCard(f, l, shot)), 0);
                // Nor once the fight has gone on (its graph has a colour like the marks).
                CardPicture dark = shot;
                dark.image.fill(Qt::black);
                CHECK_EQ(marked(renderFightCard(fight(9), l, shot)), marked(renderFightCard(fight(9), l, dark)));
            }
    // A place it was never seen in stays without it.
    card::Layout l = card::standard();
    const QImage plain = renderFightCard(fight(3), l);
    CardPicture shot{QImage(640, 360, QImage::Format_RGB32)};
    shot.image.fill(Qt::magenta);
    shot.seen = true;
    l.blocks.insert(1, card::defaultBlock(Type::Picture));
    CHECK(renderFightCard(fight(3), l, shot) == plain);
    l.backdrop = "picture";
    CHECK_EQ(marked(renderFightCard(fight(3), l, shot)), marked(plain));
}

TEST(card_names_stay_hidden) {
    app();
    card::Layout l{{}, QColor("#33cc66"), "black", true};
    const card::Layout back = card::load(card::save(l));
    CHECK(back.blocks == card::standard().blocks);
    CHECK(back.hideNames);
    CHECK(back.accent == l.accent && back.backdrop == l.backdrop);
    CHECK(card::load(R"({"blocks": 7, "hideNames": true})").hideNames);
    CHECK(card::load({}) == card::standard());
    // Standard Layout is about the blocks.
    settings().clear();
    CardBuilder b(fight(3), {}, {}, "x.png", nullptr);
    b.findChild<QCheckBox*>("hideNames")->click();
    CHECK(CardBuilder::savedLayout().hideNames);
    for (auto* x : b.findChildren<QPushButton*>())
        if (x->text() == "Standard Layout") x->click();
    CHECK(CardBuilder::savedLayout().hideNames);
    settings().clear();
}

TEST(card_screenshot_belongs_to_one_fight_of_one_character) {
    ChosenPicture kept;
    const FightKey mine{1, 1'790'000'000, 500, false};
    kept.keep(mine, CardPicture{QImage(8, 8, QImage::Format_RGB32)});
    CHECK(!kept.of(mine).image.isNull());
    for (const FightKey& other : {FightKey{2, mine.start, mine.at, false}, FightKey{1, mine.start, 900, false}, FightKey{1, mine.start, mine.at, true}, FightKey{}})
        CHECK(kept.of(other).image.isNull());
    kept.clear();
    CHECK(kept.of(mine).image.isNull());
}

TEST(card_saves_what_was_there_when_save_was_clicked) {
    app();
    settings().clear();
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    card::Layout l = card::standard();
    l.blocks.insert(1, card::defaultBlock(Type::Picture));
    settings().setValue("Combat/Infographic", card::save(l));
    QTemporaryDir dir;
    const QString shot = dir.filePath("EQ000001.jpg"), out = dir.filePath("out.png");
    QImage img(800, 450, QImage::Format_RGB32);
    img.fill(Qt::magenta);
    CHECK(img.save(shot));
    QFile f(shot);
    CHECK(f.open(QIODevice::ReadWrite) && f.setFileTime(QDateTime::currentDateTime().addSecs(-20), QFileDevice::FileModificationTime));
    bool taken = false;
    CardBuilder b(fight(3), {}, [&] { return taken ? Screenshots{{shot}, {}} : Screenshots{}; }, "x.png", nullptr);
    b.show();
    bool filled = false;
    QTimer watch;
    QElapsedTimer since;
    QObject::connect(&watch, &QTimer::timeout, [&] {
        auto* d = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if (!d) return;
        taken = true;  // one turns up while the save window is open
        filled = !b.picture().image.isNull();
        if (!filled && since.elapsed() < 4000) return;
        watch.stop();
        d->findChild<QLineEdit*>("fileNameEdit")->setText(out);
        QMetaObject::invokeMethod(d, "accept");
    });
    since.start();
    watch.start(50);
    for (auto* x : b.findChildren<QPushButton*>())
        if (x->text() == "Save Picture...") x->click();
    CHECK(filled);
    const QImage saved(out);
    CHECK(!saved.isNull());
    CHECK_EQ(saved.height(), renderFightCard(fight(3), l).height());  // without it
    settings().clear();
}

TEST(card_lists_can_include_everyone) {
    app();
    card::Layout l = card::standard();
    Block& b = l.blocks[indexOf(l, Type::Players)];
    b.rows = 20;
    const int twenty = renderFightCard(fight(40), l).height();
    b.rows = card::kAllRows;
    CHECK(card::load(card::save(l)) == l);
    CHECK_EQ(renderFightCard(fight(40), l).height() - twenty, 2 * 20 * 46);  // twenty more rows
    CHECK_EQ(renderFightCard(fight(3), l).height(), renderFightCard(fight(3), card::standard()).height());
    CHECK(!renderFightCard(fight(5000), l).isNull());
}

TEST(card_builder_takes_a_pasted_picture) {
    app();
    settings().clear();
    QImage img(800, 450, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    for (const bool button : {false, true}) {
        CardBuilder b(fight(3), {}, {}, "x.png", nullptr);
        int told = 0;
        QObject::connect(&b, &CardBuilder::pictureChanged, [&] { ++told; });
        QApplication::clipboard()->setImage(img);
        if (button) {
            auto* paste = b.findChild<QPushButton*>("paste");  // (the first turn left the screenshot's block in the layout...)
            if (!paste) {
                QKeyEvent down(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
                QApplication::sendEvent(&b, &down);
                paste = b.findChild<QPushButton*>("paste");
            }
            CHECK(paste != nullptr);
            if (paste) paste->click();
        } else {
            QKeyEvent down(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
            QApplication::sendEvent(&b, &down);
        }
        CHECK(told > 0);
        CHECK_EQ(b.picture().image.width(), 800);
        CHECK(indexOf(CardBuilder::savedLayout(), Type::Picture) == 1);  // its block, under the title
    }
    settings().clear();
}

TEST(card_counts_a_pet_with_its_owner) {
    app();
    // Only the numbers: the lists still have a row for each.
    card::Layout l = card::standard();
    l.blocks = l.blocks.mid(1, 4);
    using Row = FightCard::Row;
    const auto draw = [&](std::vector<Row> rows) {
        FightCard c = fight(0);
        c.rows = std::move(rows);
        return renderFightCard(c, l);
    };
    const Row you{"Brannock", 6000, true, "You"}, pet{"Xibn (your pet)", 3000, true, "Xibn"};
    CHECK(draw({you, pet}) == draw({{"Brannock", 9000, true, "You"}}));
    // Someone else's pet, too - and together they can outdo you.
    const Row her{"Aelwen", 5000, false, "Aelwen"}, hers{"Fang", 2000, false, "Aelwen"};
    CHECK(draw({you, her, hers}) == draw({{"Aelwen", 7000, false, "Aelwen"}, you}));
    CHECK(!(draw({you, her, hers}) == draw({you, her, {"Fang", 2000, false, "Fang"}})));
}

TEST(card_builder_sees_a_screenshot_taken_while_it_is_open) {
    app();
    settings().clear();
    QTemporaryDir game;
    QDir dir(game.path());
    dir.mkpath("Logs");
    dir.mkpath("Screenshots");
    const QString log = dir.filePath("Logs/eqlog_Brannock_test.txt");
    const int64_t now = QDateTime::currentSecsSinceEpoch();
    const auto shot = [&](const QString& name, int width, int64_t when) {
        QImage img(width, width / 2, QImage::Format_RGB32);
        img.fill(Qt::darkCyan);
        QFile f(dir.filePath("Screenshots/" + name));
        CHECK(img.save(f.fileName()));
        CHECK(f.open(QIODevice::ReadWrite) && f.setFileTime(QDateTime::fromSecsSinceEpoch(when), QFileDevice::FileModificationTime));
    };
    const auto wait = [](auto done) {
        QElapsedTimer t;
        for (t.start(); !done() && t.elapsed() < 3500;) QApplication::processEvents(QEventLoop::AllEvents, 50);
        return done();
    };
    writeLog(log, now - 200, now, {now - 5});
    shot("old.jpg", 400, now - 90000);
    CardBuilder b(fight(3), {}, [&] { return Screenshots::find(log, now - 100, now - 10); }, "x.png", nullptr);
    b.show();
    CHECK(b.picture().image.isNull());
    shot("new.jpg", 800, now - 5);
    QPushButton* add = nullptr;  // no block for it yet: offered
    CHECK(wait([&] {
        for (auto* x : b.findChildren<QPushButton*>())
            if (x->text() == "Add This Fight's Screenshot" && x->isVisible()) add = x;
        return add != nullptr;
    }));
    CHECK(b.picture().image.isNull());
    if (!add) return;
    add->click();
    CHECK_EQ(b.picture().image.width(), 800);

    // The layout has its block now: the next builder fills it by itself, once there's one.
    QFile::remove(dir.filePath("Screenshots/new.jpg"));
    CardBuilder c(fight(3), {}, [&] { return Screenshots::find(log, now - 100, now - 10); }, "x.png", nullptr);
    c.show();
    CHECK(c.picture().image.isNull());
    shot("next.jpg", 600, now - 5);
    CHECK(wait([&] { return !c.picture().image.isNull(); }));
    CHECK_EQ(c.picture().image.width(), 600);

    // And the list has both, with previews big enough to tell apart.
    auto* canvas = c.findChild<QScrollArea*>()->widget();
    for (int y = 10; y < canvas->height() && !c.findChild<QPushButton*>("choose"); y += 20) {
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            const QPointF at(canvas->width() / 2.0, y);
            QMouseEvent click(type, at, canvas->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &click);
        }
    }
    auto* choose = c.findChild<QPushButton*>("choose");
    CHECK(choose != nullptr);
    if (!choose) return;
    int listed = 0;
    QTimer::singleShot(200, [&] {
        QWidget* menu = QApplication::activePopupWidget();
        if (!menu) return;
        const auto shots = menu->findChildren<QPushButton*>("shot");
        listed = static_cast<int>(shots.size());
        if (qEnvironmentVariableIsSet("EQB_MENU_PICTURE")) menu->grab().save(qEnvironmentVariable("EQB_MENU_PICTURE"));
        if (shots.isEmpty()) { menu->close(); return; }
        CHECK_EQ(shots.back()->icon().actualSize({500, 500}).width(), 128);
        shots.back()->click();
    });
    choose->click();
    CHECK_EQ(listed, 2);
    CHECK_EQ(c.picture().image.width(), 400);  // the old one, picked
    settings().clear();
}
