#include "picture_dialog.h"
#include "core/client_files.h"

#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <bit>

namespace resource_manager {

namespace {

QString shown_size(const QSize& s) { return QString("%1 × %2").arg(s.width()).arg(s.height()); }

QByteArray bytes_of_file(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

int power_of_two(int n) {
    const auto up = std::bit_ceil(static_cast<unsigned>(std::max(n, 1)));
    return std::clamp(static_cast<int>(up > 1 && up - static_cast<unsigned>(n) > static_cast<unsigned>(n) - up / 2 ? up / 2 : up), 4, 2048);
}

} // namespace

PictureDialog::PictureDialog(QWidget* parent) : QDialog(parent) {
    file_ = new QLabel("no picture chosen");
    file_->setMinimumWidth(320);
    auto* choose_file = new QPushButton("Choose…");
    connect(choose_file, &QPushButton::clicked, this, &PictureDialog::choose);
    auto* file_row = new QHBoxLayout;
    file_row->addWidget(file_, 1);
    file_row->addWidget(choose_file);
    name_ = new QLineEdit;
    size_ = new QComboBox;
    format_ = new QComboBox;
    keep_alpha_ = new QCheckBox("Keep the transparency (alpha) of the old one");
    keep_alpha_->setToolTip("In many textures alpha is not what it looks like: it says where the color of the part shows through.");
    fill_ = new QCheckBox("Give clear parts the color beside them");
    fill_->setToolTip("Drawing programs leave them black, which shows as a dark edge in the game");
    form_ = new QFormLayout;
    form_->addRow("Picture", file_row);
    form_->addRow("Name", name_);
    form_->addRow("Size", size_);
    form_->addRow("Format", format_);
    form_->addRow("", keep_alpha_);
    form_->addRow("", fill_);
    form_->setRowVisible(fill_, false);  // icons always get it

    auto* sheet = new QWidget;
    auto* grid = new QGridLayout(sheet);
    for (int column = 0; column < 2; ++column) {
        const auto c = static_cast<size_t>(column);
        about_[c] = new QLabel;
        grid->addWidget(about_[c], 0, column);
        for (int row = 0; row < 2; ++row) {
            auto*& l = shown_[c][static_cast<size_t>(row)];
            l = new QLabel;
            l->setMargin(8);
            l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            grid->addWidget(l, row + 1, column, Qt::AlignLeft | Qt::AlignTop);
        }
    }
    grid->setRowStretch(3, 1);
    grid->setColumnStretch(2, 1);
    auto* area = new QScrollArea;
    area->setWidget(sheet);
    area->setWidgetResizable(true);

    note_ = new QLabel;
    note_->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    use_ = buttons->addButton("Use it", QDialogButtonBox::AcceptRole);
    use_->setEnabled(false);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form_);
    layout->addWidget(area, 1);
    layout->addWidget(note_);
    layout->addWidget(buttons);
    for (QComboBox* c : {size_, format_}) connect(c, &QComboBox::currentIndexChanged, this, &PictureDialog::look);
    for (QCheckBox* c : {keep_alpha_, fill_}) connect(c, &QCheckBox::toggled, this, &PictureDialog::look);
    connect(name_, &QLineEdit::textEdited, this, &PictureDialog::look);
}

PictureDialog::PictureDialog(DbManager& db, const std::string& table, int64_t rowid, const std::string& column, QWidget* parent) : PictureDialog(parent) {
    setWindowTitle("New picture");
    res_ = res_folder(db.path());
    now_ = read_dds(icon_file(db, table, rowid, column));
    form_->setRowVisible(format_, false);
    form_->setRowVisible(keep_alpha_, false);
    name_->setToolTip("Of the new file in the client's res/textures/ui/mods");
    const QSignalBlocker block(size_);
    const QSize usual = usual_icon_size(table, column);
    size_->addItem(shown_size(usual) + ", as most here", usual);
    for (const QSize& s : {now_.size(), QSize(64, 64), QSize(128, 128), QSize(256, 256)})
        if (!s.isEmpty() && size_->findData(s) < 0) size_->addItem(shown_size(s) + (s == now_.size() ? ", as now" : ""), s);
    for (const auto& c : shown_) {
        c[0]->setStyleSheet("background: #f2f2f2;");
        c[1]->setStyleSheet("background: #26303c;");
    }
    resize(640, 620);
    show_picture(0, now_);
    look();
}

PictureDialog::PictureDialog(const ModelTexture& texture, QWidget* parent) : PictureDialog(parent) {
    setWindowTitle("Replace " + texture.name);
    texture_ = texture;
    old_ = bytes_of_file(texture.file);
    now_ = texture.picture;
    form_->setRowVisible(name_, false);
    form_->setRowVisible(keep_alpha_, has_alpha(now_));
    const QSignalBlocker a(size_), b(format_);
    const QSize was = texture.about.size;
    size_->addItem(shown_size(was) + ", as now", was);
    for (const QSize& s : {was / 2, was * 2})
        if (std::min(s.width(), s.height()) >= 4 && std::max(s.width(), s.height()) <= 2048) size_->addItem(shown_size(s), s);
    format_->addItem(texture.about.format + ", as now", QString());
    for (const auto& [format, about] : {std::pair{"DXT1", ": small, a pixel is clear or solid"}, {"DXT3", ": 16 steps of alpha"}, {"DXT5", ": fine alpha"}})
        if (texture.about.format != format) format_->addItem(QString(format) + about, QString(format));
    resize(900, 760);
    show_picture(0, now_);
    look();
}

void PictureDialog::choose() {
    QSettings settings;
    const QString path = QFileDialog::getOpenFileName(this, "Picture", settings.value("picture_folder").toString(),
                                                      "Pictures (*.png *.jpg *.jpeg *.bmp *.tga *.dds *.PNG *.JPG *.JPEG *.BMP *.TGA *.DDS);;All files (*)");
    if (path.isEmpty()) return;
    settings.setValue("picture_folder", QFileInfo(path).absolutePath());
    open(path);
}

bool PictureDialog::open(const QString& path) {
    try {
        picture_ = open_picture(path);
    } catch (const DbError& e) {
        picture_ = {};
        look();
        note_->setText(QString::fromUtf8(e.what()));
        return false;
    }
    file_bytes_ = path.endsWith(".dds", Qt::CaseInsensitive) ? bytes_of_file(path) : QByteArray();
    file_->setText(QString("%1 (%2)").arg(QFileInfo(path).fileName(), shown_size(picture_.size())));
    {
        const QSignalBlocker a(size_), b(keep_alpha_), c(fill_);
        if (texture_) {
            keep_alpha_->setChecked(has_alpha(now_) && !has_alpha(picture_));  // a JPG has none
            const bool empty = needs_filling(picture_);
            form_->setRowVisible(fill_, empty);
            fill_->setChecked(empty);
            const QSize own(power_of_two(picture_.width()), power_of_two(picture_.height()));
            if (size_->findData(own) < 0) size_->addItem(shown_size(own) + ", as the picture", own);
        } else {
            name_->setText(free_icon_name(res_, QFileInfo(path).completeBaseName()));
        }
    }
    look();
    return !dds_.isEmpty();
}

void PictureDialog::set_size(const QSize& size) {
    if (size_->findData(size) < 0) size_->addItem(shown_size(size), size);
    size_->setCurrentIndex(size_->findData(size));
}

void PictureDialog::set_format(const QString& format) { format_->setCurrentIndex(std::max(0, format_->findData(format))); }

QImage PictureDialog::source() const {
    if (!texture_) return picture_;
    const QImage from = fill_->isChecked() ? filled(picture_) : picture_;
    return keep_alpha_->isChecked() ? with_alpha_of(from, now_) : from;
}

void PictureDialog::show_picture(size_t column, const QImage& picture) {
    const QString title = column == 0 ? "Now" : "New";
    about_[column]->setText(picture.isNull() ? title + ": none" : title + ": " + shown_size(picture.size()));
    for (size_t row = 0; row < 2; ++row) {
        // A texture: its colors, and its alpha if it has any. An icon: on light and on dark
        const QImage image = picture.isNull() || !texture_ ? picture : row == 0 ? solid(picture) : has_alpha(picture) ? alpha_only(picture) : QImage();
        QPixmap pixmap = QPixmap::fromImage(image);
        pixmap.setDevicePixelRatio(devicePixelRatioF());  // one pixel is one pixel
        shown_[column][row]->setPixmap(pixmap);
        shown_[column][row]->setVisible(!image.isNull());
    }
}

void PictureDialog::look() {
    dds_.clear();
    QStringList notes;
    const QSize size = size_->currentData().toSize();
    if (picture_.isNull()) {
        notes << "Choose a picture: PNG, JPG, BMP, TGA or DDS.";
    } else {
        try {
            const QImage from = source();
            const bool smaller = from.width() < size.width() && from.height() < size.height();
            if (smaller) notes << "The picture is smaller than that and gets blurred.";
            if (texture_) {
                const QString format = format_->currentData().toString();
                dds_ = texture_dds(from, old_, size, format, keep_alpha_->isChecked() || fill_->isChecked() ? QByteArray() : file_bytes_);
                const QString made = about_dds(dds_).format;
                if (qAbs(from.width() * size.height() - from.height() * size.width()) > from.height() * size.width() / 50) notes << "It has another shape and is stretched.";
                if (made == "DXT1" && has_soft_alpha(from)) notes << "DXT1 has no half transparent pixels. Choose DXT5 to keep them.";
                else if (has_alpha(from) && !has_alpha(decode_dds(dds_))) notes << "This format has no transparency. Choose DXT5 to keep it.";
            } else {
                if (name_->text().isEmpty() || free_icon_name(res_, name_->text()) != name_->text()) notes << "Another name, please: letters, digits, - and _, and none that is there already.";
                else dds_ = icon_dds(from, size);
            }
        } catch (const std::exception& e) {
            notes << QString::fromUtf8(e.what());
        }
    }
    show_picture(1, decode_dds(dds_));  // what the game will read, not what went in
    note_->setText(notes.join(" "));
    use_->setEnabled(!dds_.isEmpty());
}

bool ask_new_icon(QWidget* parent, Editor& editor, const std::string& table, int64_t rowid, const std::string& column) {
    if (res_folder(editor.db().path()).isEmpty()) {
        emit editor.failed("The client's res folder is not known: choose it in the Preview tab of any object.");
        return false;
    }
    PictureDialog dialog(editor.db(), table, rowid, column, parent);
    if (dialog.exec() != QDialog::Accepted || dialog.dds().isEmpty()) return false;
    return editor.run("New picture " + dialog.name(), [&](Batch& b) { new_icon(b, table, rowid, column, dialog.name(), dialog.dds()); });
}

bool ask_replace_texture(QWidget* parent, Editor& editor, const ModelTexture& texture) {
    PictureDialog dialog(texture, parent);
    if (dialog.exec() != QDialog::Accepted || dialog.dds().isEmpty()) return false;
    return editor.run("Replace " + texture.name, [&](Batch& b) { replace_texture(b, texture.file, dialog.dds()); });
}

void save_picture(QWidget* parent, Editor& editor, const QImage& picture, const QString& name) {
    QSettings settings;
    QString path = QFileDialog::getSaveFileName(parent, "Save as PNG", settings.value("picture_folder").toString() + "/" + name + ".png", "PNG (*.png)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".png", Qt::CaseInsensitive)) path += ".png";
    settings.setValue("picture_folder", QFileInfo(path).absolutePath());
    if (!for_saving(picture).save(path, "PNG")) emit editor.failed("Could not write " + path + ".");
}

void save_icon(QWidget* parent, Editor& editor, const std::string& table, int64_t rowid, const std::string& column) {
    DbManager& db = editor.db();
    const QString file = icon_file(db, table, rowid, column);
    const QImage picture = read_dds(file);
    if (picture.isNull()) emit editor.failed("There is no picture of this icon among the client's files.");
    else save_picture(parent, editor, picture, QFileInfo(file).completeBaseName());
}

} // namespace resource_manager
