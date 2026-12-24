#include "textures_view.h"
#include "core/client_files.h"
#include "picture_dialog.h"

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QProgressDialog>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace resource_manager {

TexturesView::TexturesView(Editor& editor, QWidget* parent) : QWidget(parent), editor_(editor) {
    list_ = new QListWidget;
    list_->setViewMode(QListView::IconMode);
    list_->setMovement(QListView::Static);
    list_->setResizeMode(QListView::Adjust);
    list_->setWrapping(false);
    list_->setIconSize({64, 64});
    list_->setGridSize({130, 92});
    list_->setTextElideMode(Qt::ElideMiddle);
    list_->setFixedHeight(116);
    connect(list_, &QListWidget::currentRowChanged, this, &TexturesView::show_chosen);
    about_ = new QLabel;
    about_->setWordWrap(true);
    about_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    save_ = new QPushButton("Save as PNG…");
    replace_ = new QPushButton("Replace…");
    others_ = new QPushButton("Which models have it?");
    others_->setToolTip("Looks into every model of the client, which takes a while");
    connect(save_, &QPushButton::clicked, this, [this] { if (const auto* t = chosen()) save_picture(this, editor_, t->picture, QFileInfo(t->name).completeBaseName()); });
    connect(replace_, &QPushButton::clicked, this, [this] { if (const auto* t = chosen()) ask_replace_texture(this, editor_, ModelTexture(*t)); });
    connect(others_, &QPushButton::clicked, this, &TexturesView::look_for_others);
    auto* row = new QHBoxLayout;
    row->addWidget(about_, 1);
    for (auto* b : {others_, save_, replace_}) row->addWidget(b);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(list_);
    layout->addLayout(row);
    hide();
}

const ModelTexture* TexturesView::chosen() const {
    const int row = list_->currentRow();
    return row >= 0 && row < static_cast<int>(textures_.size()) ? &textures_[static_cast<size_t>(row)] : nullptr;
}

void TexturesView::show_model(const QString& nif) {
    const int row = nif == model_ ? std::max(0, list_->currentRow()) : 0;
    model_ = nif;
    textures_ = nif.isEmpty() ? std::vector<ModelTexture>() : textures_of(nif);
    {
        const QSignalBlocker block(list_);
        list_->clear();
        for (const ModelTexture& t : textures_) {
            QPixmap picture(64, 64);
            picture.fill(Qt::gray);
            if (!t.picture.isNull()) picture = QPixmap::fromImage(solid(t.picture)).scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            auto* item = new QListWidgetItem(t.name, list_);
            QIcon icon(picture);
            icon.addPixmap(picture, QIcon::Selected);  // else the chosen one is tinted
            item->setIcon(icon);
            item->setToolTip(t.file.isEmpty() ? t.name : t.file);
        }
        list_->setCurrentRow(textures_.empty() ? -1 : row);
    }
    setVisible(!textures_.empty());
    show_chosen();
}

void TexturesView::show_chosen() {
    const ModelTexture* t = chosen();
    save_->setEnabled(t && !t->picture.isNull());
    replace_->setEnabled(t && !t->file.isEmpty() && t->about.plain);
    others_->setEnabled(t && !t->file.isEmpty());
    if (!t) return about_->clear();
    const QString res = res_folder(editor_.db().path());
    QString text = t->inside ? QString("%1 is inside the model and cannot be replaced here.").arg(t->name)
                 : t->file.isEmpty() ? QString("%1 is not among the client's files.").arg(t->name)
                                     : QDir(res).relativeFilePath(QFileInfo(t->file).canonicalFilePath());
    if (!t->about.format.isEmpty()) {
        text += QString(": %1 × %2, %3").arg(t->about.size.width()).arg(t->about.size.height()).arg(t->about.format);
        text += t->about.levels > 1 ? QString(", %1 mip levels.").arg(t->about.levels) : QString(".");
        text += t->about.plain ? " Every model with this texture shows the new one." : " This kind of texture cannot be replaced here.";
    }
    about_->setText(text);
}

void TexturesView::look_for_others() {
    const ModelTexture* t = chosen();
    const QString res = res_folder(editor_.db().path());
    if (!t || t->file.isEmpty() || res.isEmpty()) return;
    QProgressDialog progress("Looking into the client's models…", "Stop", 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    const QString name = t->name;
    QStringList found = models_with(res, t->file, [&](int done, int total) {
        if (done % 20 == 0) {
            progress.setMaximum(total);
            progress.setValue(done);
        }
        return !progress.wasCanceled();
    });
    const bool whole = !progress.wasCanceled();
    progress.reset();
    found.removeAll(QDir(res).relativeFilePath(QFileInfo(model_).canonicalFilePath()));
    const qsizetype count = found.size();
    QString text = count == 0 ? QString("No other model has %1").arg(name) : QString("%1 other %2 %3: %4").arg(count).arg(count == 1 ? "model has" : "models have", name, found.mid(0, 4).join(", "));
    if (count > 4) text += QString(" and %1 more").arg(count - 4);
    about_->setText(text + (whole ? "." : ". Stopped before the end."));
    about_->setToolTip(found.mid(0, 60).join("\n"));
}

} // namespace resource_manager
