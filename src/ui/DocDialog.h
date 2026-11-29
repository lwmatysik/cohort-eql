#pragma once
#include <QDialog>

#include <vector>

class QTabWidget;

namespace eqb::ui {

// A window over documents built into the app (help, changelog, licences): each page a Markdown or
// plain-text resource, links opening in the browser. Non-modal, so it can stay open beside the app.
class DocDialog : public QDialog {
    Q_OBJECT
public:
    struct Page {
        QString title;     // tab label (a single page shows no tabs)
        QString resource;  // ":/docs/HELP.md"
        bool markdown = true;
    };
    DocDialog(const QString& title, const std::vector<Page>& pages, QWidget* parent = nullptr);
};

}  // namespace eqb::ui
