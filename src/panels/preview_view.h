#pragma once
// preview_view.h — "Preview": an object's model in 3D with its animations, and its icon.
// Drawn by the NIF viewer's widget, from the client's files.

#include "core/minifig.h"
#include "model_animations.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>
#include <array>
#include <optional>

namespace nif_viewer { class NifGLWidget; }
namespace lu::assets { struct NifFile; }

namespace resource_manager {

class Editor;
class TexturesView;

class PreviewView : public QWidget {
    Q_OBJECT
public:
    explicit PreviewView(DbManager& db, QWidget* parent = nullptr);
    void show_object(qlonglong object);
    // One that is not in the database yet
    void show_minifig(const MinifigLook& look);
    // Below the model: its textures, to save and to replace.
    void add_textures(Editor& editor);
    TexturesView* textures() const { return textures_; }
    // Files of the client changed: read them again next time.
    void files_changed() { stale_ = true; }
    // The model on screen, or empty; and why there is none.
    const QString& model() const { return model_; }
    QString message() const { return message_->text(); }
    int animations() const { return static_cast<int>(list_.size()); }
    // Play the sequence with this name, as the Animations table has it. False: the model has none
    // of that name, and message() says so.
    bool play_named(const QString& name);

private:
    void show_model(const QString& file, const MinifigLook* look);
    void play(int row);
    // Start an animation, or none, with the camera on the model.
    void start(const lu::assets::NifFile* kf, size_t sequence);
    void choose_folder();
    std::array<float, 3> middle(float* size = nullptr) const;  // of what is shown

    DbManager& db_;
    qlonglong object_ = -1;
    QString file_;     // what the object names: a .nif or .kfm
    QString model_;    // the .nif shown
    std::array<float, 3> seen_{};  // its middle when the camera was last put on it
    std::optional<MinifigLook> look_;  // on it
    int shader_ = 0;
    std::optional<QColor> color_;  // of an item
    std::optional<std::pair<int, std::optional<QColor>>> painted_;  // what the model shown has
    std::vector<nif_viewer::ModelAnimation> list_;
    nif_viewer::AnimationFinder finder_;

    bool stale_ = false;
    TexturesView* textures_ = nullptr;

    QVBoxLayout* layout_;
    nif_viewer::NifGLWidget* gl_ = nullptr;  // made when there is something to draw
    QLabel *message_, *icon_;
    QComboBox* animation_;
    QPushButton *playing_, *folder_;
};

} // namespace resource_manager
