#pragma once
// picture_dialog.h — a picture from a file as a new icon, or in place of a model's texture: what
// is there now beside what the game would get, at its real size.

#include "core/pictures.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <array>
#include <optional>

namespace resource_manager {

class PictureDialog : public QDialog {
    Q_OBJECT
public:
    // A new icon for this cell.
    PictureDialog(DbManager& db, const std::string& table, int64_t rowid, const std::string& column, QWidget* parent = nullptr);
    // Another picture for this texture.
    explicit PictureDialog(const ModelTexture& texture, QWidget* parent = nullptr);

    bool open(const QString& path);  // false: message() says why
    void choose();                   // asks for the file
    void set_size(const QSize& size);
    void set_format(const QString& format);  // of a texture; empty: as it is
    void keep_alpha(bool on) { keep_alpha_->setChecked(on); }

    const QByteArray& dds() const { return dds_; }  // empty: nothing to do yet
    QString name() const { return name_->text(); }  // of an icon
    QString message() const { return note_->text(); }

private:
    explicit PictureDialog(QWidget* parent);
    void look();
    void show_picture(size_t column, const QImage& picture);
    QImage source() const;  // with the old alpha or its clear parts filled, if that is wanted

    QString res_;
    std::optional<ModelTexture> texture_;
    QByteArray old_, file_bytes_;
    QImage now_, picture_;
    QByteArray dds_;

    QFormLayout* form_;
    QLabel *file_, *note_;
    std::array<QLabel*, 2> about_{};
    std::array<std::array<QLabel*, 2>, 2> shown_{};  // now and new, each twice
    QLineEdit* name_;
    QComboBox *size_, *format_;
    QCheckBox *keep_alpha_, *fill_;
    QPushButton* use_;
};

// With the dialog. False: cancelled, or it failed and the editor said why.
bool ask_new_icon(QWidget* parent, Editor& editor, const std::string& table, int64_t rowid, const std::string& column);
bool ask_replace_texture(QWidget* parent, Editor& editor, const ModelTexture& texture);
// Asks where to, and writes a PNG.
void save_picture(QWidget* parent, Editor& editor, const QImage& picture, const QString& name);
// The same for the icon of a cell.
void save_icon(QWidget* parent, Editor& editor, const std::string& table, int64_t rowid, const std::string& column);

} // namespace resource_manager
