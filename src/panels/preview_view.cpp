#include "preview_view.h"
#include "core/client_files.h"
#include "textures_view.h"

#include "nif_gl_widget.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>

namespace resource_manager {

PreviewView::PreviewView(DbManager& db, QWidget* parent) : QWidget(parent), db_(db) {
    message_ = new QLabel;
    message_->setWordWrap(true);
    message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    icon_ = new QLabel;
    icon_->setToolTip("Its icon");
    animation_ = new QComboBox;
    animation_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    connect(animation_, &QComboBox::activated, this, &PreviewView::play);
    playing_ = new QPushButton("Play");
    playing_->setCheckable(true);
    connect(playing_, &QPushButton::toggled, this, [this](bool on) { if (gl_) gl_->setPlaying(on); });
    folder_ = new QPushButton("Client folder…");
    folder_->setToolTip("The client's res folder, where the models and pictures are");
    connect(folder_, &QPushButton::clicked, this, &PreviewView::choose_folder);
    auto* top = new QHBoxLayout;
    top->addWidget(icon_);
    top->addWidget(message_, 1);
    top->addWidget(animation_);
    top->addWidget(playing_);
    top->addWidget(folder_);
    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->addLayout(top);
    layout_->addStretch(1);
}

void PreviewView::add_textures(Editor& editor) {
    textures_ = new TexturesView(editor);
    layout_->addWidget(textures_);
}

void PreviewView::choose_folder() {
    const QString folder = QFileDialog::getExistingDirectory(this, "The client's res folder", res_folder(db_.path()));
    if (folder.isEmpty()) return;
    const QString inside = nif_viewer::foundFile(folder, "res");
    const QString res = is_res_folder(folder) ? folder : inside;
    if (!is_res_folder(res)) {
        QMessageBox::warning(this, "Not a client", "That folder has no mesh and textures folders in it.");
        return;
    }
    remember_res_folder(res);
    show_object(object_);
}

void PreviewView::show_object(qlonglong object) {
    object_ = object;
    QString asset, icon;
    bool renders = false;
    shader_ = 0;
    color_ = object >= 0 && db_.is_open() ? item_color(db_, object) : std::nullopt;
    if (object >= 0 && db_.is_open())
        try {
            db_.query("SELECT r.render_asset, COALESCE(NULLIF(r.icon_asset,''), (SELECT IconPath FROM Icons WHERE IconID=r.IconID LIMIT 1)), r.shader_id"
                      " FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id WHERE c.id=? AND c.component_type=2 LIMIT 1;",
                      [&](sqlite3_stmt* s) {
                          asset = db_.text(s, 0);
                          icon = db_.text(s, 1);
                          shader_ = sqlite3_column_int(s, 2);
                          renders = true;
                      }, {object});
        } catch (const DbError&) {}

    const QString res = res_folder(db_.path());
    const QImage picture = read_dds(client_file(res, icon));
    icon_->setVisible(!picture.isNull());
    if (!picture.isNull()) icon_->setPixmap(QPixmap::fromImage(picture).scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation));

    const QString shown = asset.simplified().replace("\\\\", "\\");
    const QString file = client_file(res, asset);
    if (!renders) message_->setText("This object has no model.");
    else if (asset.trimmed().isEmpty()) message_->setText("This object names no model.");
    else if (res.isEmpty()) message_->setText(shown + "\nChoose the client's res folder to see it.");
    else if (file.isEmpty()) message_->setText(shown + "\nThe client does not have this file.");
    else message_->setText(shown);
    MinifigLook look;
    bool minifig = false;
    try {
        minifig = renders && copy_looks(db_, object, look);
    } catch (const DbError&) {}
    show_model(renders ? file : QString(), minifig ? &look : nullptr);
}

void PreviewView::show_minifig(const MinifigLook& look) {
    icon_->hide();
    shader_ = 14;  // that of nearly all NPCs
    color_.reset();
    const QString res = res_folder(db_.path());
    message_->setText(res.isEmpty() ? "Choose the client's res folder to see the NPC." : "");
    show_model(client_file(res, "mesh/minifig/mf_main_nolod.nif"), &look);
}

void PreviewView::show_model(const QString& file, const MinifigLook* look) {
    const bool same = !file.isEmpty() && file == file_ && !model_.isEmpty();
    if (same && !stale_ && painted_ == std::pair(shader_, color_) && (look ? look_ == *look : !look_)) return;  // after an edit elsewhere: keep the view as it is
    stale_ = false;
    file_ = file;
    look_ = look ? std::optional(*look) : std::nullopt;
    playing_->setChecked(false);
    const auto camera = gl_ ? gl_->camera() : gl_viewport::OrbitCamera();
    animation_->clear();
    list_.clear();
    model_.clear();
    QString nif = file;
    try {
        if (file.endsWith(".kfm", Qt::CaseInsensitive)) {
            list_ = nif_viewer::animationsIn(file, &nif);
            if (nif.isEmpty()) message_->setText(message_->text() + "\nThe model this .kfm names is not there.");
        } else if (!file.isEmpty()) {
            list_ = finder_.animationsFor(file);
        }
        if (!nif.isEmpty()) {
            if (!gl_) {
                gl_ = new nif_viewer::NifGLWidget;
                gl_->setMinimumHeight(200);
                layout_->insertWidget(1, gl_, 100);
            }
            gl_->setShader(shader_, color_);
            painted_ = {shader_, color_};
            if (!gl_->loadNif(nif_viewer::bytesOf(nif), nif)) throw std::runtime_error("it cannot be read");
            model_ = nif;
            if (look)
                if (const QStringList missing = dress_minifig(*gl_, db_, res_folder(db_.path()), *look); !missing.isEmpty())
                    message_->setText((message_->text() + "\nNot shown: " + missing.join(", ")).trimmed());
            if (same) {  // another shirt on the same one: seen from where it was
                gl_->camera() = camera;
                start(nullptr, 0);
            } else {
                gl_->fitToVisible();
                seen_ = middle();
            }
        }
    } catch (const std::exception& e) {
        message_->setText(message_->text() + "\nNot shown: " + QString::fromUtf8(e.what()));
    }
    if (gl_) gl_->setVisible(!model_.isEmpty());
    if (textures_) textures_->show_model(model_);

    std::stable_sort(list_.begin(), list_.end(), [](const auto& a, const auto& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    const auto* own = model_.isEmpty() ? nullptr : gl_->animation();
    const bool moves = own && (own->animated() || !list_.empty());
    animation_->setVisible(moves);
    playing_->setVisible(moves);
    if (!moves) return;
    animation_->addItem(own->animated() ? "The model's own animation" : "Standing still");
    for (const auto& a : list_) animation_->addItem(a.name);
}

std::array<float, 3> PreviewView::middle(float* size) const {
    std::array<float, 3> low{}, high{}, out{};
    gl_->computeVisibleBounds(low.data(), high.data());
    for (size_t k = 0; k < 3; ++k) {
        out[k] = (low[k] + high[k]) / 2;
        if (size) *size = std::max(*size, high[k] - low[k]);
    }
    return out;
}

// A model can rest far from where its animations have it: minifigs rest above the ground.
void PreviewView::start(const lu::assets::NifFile* kf, size_t sequence) {
    if (kf) gl_->animation()->play(*kf, sequence);
    else gl_->animation()->stop();
    gl_->setTime(0);
    float size = 0, moved = 0;
    const auto now = middle(&size);
    for (size_t k = 0; k < 3; ++k) moved = std::max(moved, std::abs(now[k] - seen_[k]));
    if (moved <= size / 4) return;
    auto& camera = gl_->camera();
    camera.centerX += now[0] - seen_[0];
    camera.centerY += now[1] - seen_[1];
    camera.centerZ += now[2] - seen_[2];
    seen_ = now;
    gl_->update();
}

bool PreviewView::play_named(const QString& name) {
    auto* a = gl_ && !model_.isEmpty() ? gl_->animation() : nullptr;
    if (!a) return false;
    // The file is often named like the sequence, so those come first
    const QByteArray wanted = name.trimmed().toLower().toUtf8();
    std::vector<size_t> order(list_.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_partition(order.begin(), order.end(), [&](size_t i) { return QFileInfo(list_[i].file).completeBaseName().compare(name.trimmed(), Qt::CaseInsensitive) == 0; });
    QStringList looked;
    if (!wanted.isEmpty())
        for (size_t i : order) {
            const QString& file = list_[i].file;
            if (looked.contains(file)) continue;
            looked << file;
            const auto bytes = nif_viewer::bytesOf(file);
            if (!QByteArray::fromRawData(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())).toLower().contains(wanted)) continue;
            try {
                const auto kf = lu::assets::nif_parse(bytes);
                for (size_t s = 0; s < kf.sequences.size(); ++s) {
                    if (QString::fromStdString(kf.sequences[s].name).trimmed().compare(name.trimmed(), Qt::CaseInsensitive) != 0) continue;
                    start(&kf, s);
                    const QSignalBlocker block(animation_);
                    for (size_t row = 0; row < list_.size(); ++row)
                        if (list_[row].file == file && list_[row].sequence == s) animation_->setCurrentIndex(static_cast<int>(row) + 1);
                    message_->setText(name);
                    playing_->setChecked(true);
                    return true;
                }
            } catch (const std::exception&) {}  // another file may have it
        }
    message_->setText(QString("%1: this model has no animation of that name.").arg(name));
    playing_->setChecked(false);
    start(nullptr, 0);
    return false;
}

void PreviewView::play(int row) {
    auto* a = gl_ ? gl_->animation() : nullptr;
    if (!a) return;
    start(nullptr, 0);
    if (row > 0 && row <= static_cast<int>(list_.size())) {
        const auto& chosen = list_[static_cast<size_t>(row) - 1];
        try {
            const auto kf = lu::assets::nif_parse(nif_viewer::bytesOf(chosen.file));
            start(&kf, chosen.sequence);
        } catch (const std::exception& e) {
            message_->setText(QString("%1 cannot be played: %2").arg(chosen.name, QString::fromUtf8(e.what())));
        }
    }
    playing_->setChecked(true);
}

} // namespace resource_manager
