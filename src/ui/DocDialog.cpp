#include "ui/DocDialog.h"

#include <QDialogButtonBox>
#include <QFile>
#include <QFontDatabase>
#include <QTabWidget>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace eqb::ui {

namespace {
QTextBrowser* view(const DocDialog::Page& p, QWidget* parent) {
    auto* b = new QTextBrowser(parent);
    b->setOpenExternalLinks(true);
    QFile f(p.resource);
    const QString text = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QObject::tr("(missing: %1)").arg(p.resource);
    if (p.markdown) {
        b->document()->setDefaultStyleSheet("table { border-collapse: collapse; } td, th { padding: 3px 10px; }");
        b->setMarkdown(text);
    } else {
        b->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        b->setPlainText(text);
    }
    return b;
}
}  // namespace

DocDialog::DocDialog(const QString& title, const std::vector<Page>& pages, QWidget* parent) : QDialog(parent) {
    setWindowTitle(title);
    setAttribute(Qt::WA_DeleteOnClose);
    resize(760, 680);
    auto* v = new QVBoxLayout(this);
    if (pages.size() == 1) {
        v->addWidget(view(pages.front(), this), 1);
    } else {
        auto* tabs = new QTabWidget(this);
        tabs->setDocumentMode(true);
        for (const Page& p : pages) tabs->addTab(view(p, tabs), p.title);
        v->addWidget(tabs, 1);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    v->addWidget(buttons);
}

}  // namespace eqb::ui
