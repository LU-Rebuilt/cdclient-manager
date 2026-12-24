#pragma once
// textures_view.h — the textures of the model in the preview: look at them, save them, replace them.

#include "core/pictures.h"

#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QWidget>

namespace resource_manager {

class TexturesView : public QWidget {
    Q_OBJECT
public:
    explicit TexturesView(Editor& editor, QWidget* parent = nullptr);
    void show_model(const QString& nif);  // empty: none
    const std::vector<ModelTexture>& textures() const { return textures_; }
    void choose(int row) { list_->setCurrentRow(row); }
    void look_for_others();  // the other models with the chosen texture
    QString message() const { return about_->text(); }

private:
    const ModelTexture* chosen() const;
    void show_chosen();

    Editor& editor_;
    QString model_;
    std::vector<ModelTexture> textures_;
    QListWidget* list_;
    QLabel* about_;
    QPushButton *save_, *replace_, *others_;
};

} // namespace resource_manager
