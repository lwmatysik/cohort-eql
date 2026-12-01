#pragma once
#include <QDialog>

#include <string>
#include <unordered_map>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;

namespace eqb::ui {

class FnModel;
class Gear;

// Exaltations to hunt: every focus, click, worn and proc effect an item can give up, searchable
// by effect or item, narrowed to what your trio can use and what's new to you (or better than
// yours). "Hunt it" puts the item on your treasure hunt, for that exaltation.
class ExaltFinder : public QDialog {
    Q_OBJECT
public:
    ExaltFinder(Gear& gear, QWidget* parent = nullptr);
    void setSearchForTest(const QString& text);
    void setSearch(const QString& text);  // everything matching it, not only what's new to you

signals:
    void openItem(const QString& name);

private:
    struct Row {
        size_t at = 0;  // into knowledge().exaltables()
        int have = 0;   // Gear::Have
    };
    void filter();
    const Row* current() const;
    void huntCurrent();
    QString where(const std::string& item) const;  // the first known source, cached

    Gear& gear_;
    QLineEdit* search_ = nullptr;
    QComboBox* kind_ = nullptr;
    QCheckBox* trio_ = nullptr;
    QCheckBox* wanted_ = nullptr;
    QLabel* summary_ = nullptr;
    FnModel* model_ = nullptr;
    QTableView* table_ = nullptr;
    QPushButton* hunt_ = nullptr;
    QPushButton* page_ = nullptr;
    std::vector<Row> rows_;
    mutable std::unordered_map<std::string, QString> where_;
};

}  // namespace eqb::ui
