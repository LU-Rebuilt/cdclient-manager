#include "picker.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace resource_manager {

std::optional<qlonglong> pick(QWidget* parent, Names& names, const std::string& table, const std::string& key, qlonglong current) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Choose from " + QString::fromStdString(table));
    dialog.resize(520, 600);
    auto* search = new QLineEdit;
    search->setPlaceholderText("Name or number…");
    auto* list = new QListWidget;
    list->setUniformItemSizes(true);
    for (const auto& [number, name] : names.all(table, key)) {
        auto* item = new QListWidgetItem(QString("%1  %2").arg(number).arg(name.simplified()), list);
        item->setData(Qt::UserRole, number);
        if (number == current) list->setCurrentItem(item);
    }
    if (auto* item = list->currentItem()) list->scrollToItem(item, QAbstractItemView::PositionAtCenter);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto update = [=] {
        auto* item = list->currentItem();
        buttons->button(QDialogButtonBox::Ok)->setEnabled(item && !item->isHidden());
    };
    QObject::connect(search, &QLineEdit::textChanged, &dialog, [=](const QString& text) {
        QListWidgetItem* first = nullptr;
        for (int i = 0; i < list->count(); ++i) {
            auto* item = list->item(i);
            item->setHidden(!item->text().contains(text, Qt::CaseInsensitive));
            if (!first && !item->isHidden()) first = item;
            if (!item->isHidden() && item->data(Qt::UserRole).toString() == text) first = item;  // the exact number
        }
        list->setCurrentItem(first);
        update();
    });
    QObject::connect(list, &QListWidget::currentItemChanged, &dialog, update);
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(search);
    layout->addWidget(list);
    layout->addWidget(buttons);
    search->setFocus();
    if (dialog.exec() != QDialog::Accepted || !list->currentItem() || list->currentItem()->isHidden()) return {};
    return list->currentItem()->data(Qt::UserRole).toLongLong();
}

} // namespace resource_manager
