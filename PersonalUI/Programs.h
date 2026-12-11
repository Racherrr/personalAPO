#pragma once
#include "Core/Settings/SettingsStore.h"
#include <QWidget>
#include <functional>

class QJsonObject;
class QComboBox;
class QLineEdit;
class QLabel;
class QListWidget;
class QCheckBox;

namespace ui
{
class Programs final : public QWidget
{
public:
    Programs(QJsonObject& data, std::function<void()> save);
    void refreshDevices(const QList<QPair<QString, QString>>& devices);
    void refresh();
    void refreshPresetChoices();
private:
    void filterList();
    void details();
    void editPath(bool replace);
    void persist();
    QString selected() const;
    ProgramSettings settings_;
    std::function<void()> save_;
    QListWidget* list_{};
    QLabel* empty_{};
    QLineEdit* search_{};
    QLabel* path_{};
    QComboBox *device_{}, *preset_{};
    QCheckBox* enabled_{};
    QWidget* detail_{};
};
}
