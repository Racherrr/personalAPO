#include "MainWindow.h"
#include "Core/Settings/SettingsStore.h"
#include "EditorLabels.h"
#include "Core/Config/ApoConfig.h"
#include "Core/Presets/PresetStore.h"
#include "Programs.h"
#include "Theme.h"
#include <QPushButton>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QStatusBar>

using namespace Qt::StringLiterals;

namespace ui
{
void Window::importApo()
{
    const auto path = QFileDialog::getOpenFileName(this, u"설정 불러오기"_s, {}, "APO / personalAPO (*.txt *.json)");
    if (path.isEmpty()) return;
    const auto imported = readImportedPreset(path);
    if (imported.isEmpty())
    {
        QMessageBox::warning(this, "personalAPO", u"지원하는 설정 파일을 열 수 없습니다."_s);
        return;
    }
    QMessageBox choice(QMessageBox::Question, u"설정 불러오기"_s, u"현재 노드에 어떻게 반영할까요?"_s, QMessageBox::Cancel, this);
    auto* append = choice.addButton(u"추가"_s, QMessageBox::ActionRole);
    auto* replace = choice.addButton(u"교체"_s, QMessageBox::ActionRole);
    choice.exec();
    if (choice.clickedButton() != append && choice.clickedButton() != replace) return;
    auto next = choice.clickedButton() == replace ? QJsonArray{} : nodes_;
    for (const auto& node : imported.value("nodes").toArray()) next.append(node);
    auto sources = draft().value("importSources").toArray();
    if (choice.clickedButton() == replace) sources = {};
    if (imported.contains("sourceBytes"))
        sources.append(QJsonObject{{"sourcePath", imported.value("sourcePath")}, {"sourceBytes", imported.value("sourceBytes")}});
    updateDraft("importSources", sources);
    change(next);
}

QJsonObject Window::presets() const { return data_.value("presets").toObject(); }

void Window::rebuildDevicePresets()
{
    const auto selected = draft().value("preset").toString();
    devicePresets_->clear();
    const auto saved = presets();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        devicePresets_->addItem(it.key());
    devicePresets_->addItem(u"+ 프리셋 추가"_s, true);
    devicePresets_->setPlaceholderText(u"프리셋 선택"_s);
    devicePresets_->setCurrentIndex(selected.isEmpty() ? -1 : devicePresets_->findText(selected));
}

void Window::rebuildPresets()
{
    rebuildDevicePresets();
    programs_->refreshPresetChoices();
}

QString Window::currentPreset() const
{
    return draft().value("preset").toString();
}

bool Window::storePresets(const QJsonObject& all)
{
    data_["presets"] = all;
    const bool stored = save();
    rebuildPresets();
    return stored;
}

QString Window::newPresetName(const QString& initial)
{
    bool ok = false;
    const auto name = clipName(QInputDialog::getText(this, u"프리셋 저장"_s, u"프리셋 이름"_s,
        QLineEdit::Normal, initial, &ok).trimmed());
    if (!ok || name.isEmpty()) return {};
    if (presets().contains(name))
    {
        QMessageBox::information(this, "personalAPO", u"이미 사용 중인 프리셋 이름입니다."_s);
        return {};
    }
    return name;
}

void Window::switchPreset(const QString& name)
{
    if (key_.isEmpty() || name == draft().value("preset").toString()) return;
    auto editable = [](QJsonArray nodes) {
        for (int i = 0; i < nodes.size(); ++i)
        {
            auto node = nodes.at(i).toObject();
            node.remove("expanded");
            nodes.replace(i, node);
        }
        return nodes;
    };
    const auto before = draft().value("preset").toString();
    const auto stored = presets().value(before).toObject().value("nodes").toArray();
    if (!nodes_.isEmpty() && editable(nodes_) != editable(stored))
    {
        const auto choice = QMessageBox::question(this, "personalAPO",
            u"초안을 변경했습니다. 새 프리셋으로 저장한 뒤 전환할까요?"_s,
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (choice == QMessageBox::Cancel) return;
        if (choice == QMessageBox::Save)
        {
            savePresetFile(true);
            if (draft().value("preset").toString() == before) return;
        }
    }
    loadPreset(name);
}

void Window::loadPreset(const QString& name)
{
    if (key_.isEmpty() || name.isEmpty() || !presets().contains(name)) return;
    change(presets().value(name).toObject().value("nodes").toArray());
    updateDraft("preset", name);
}

void Window::updatePresetReferences(const QString& old, const QString& replacement)
{
    auto devices = data_.value("devices").toObject();
    for (auto it = devices.begin(); it != devices.end(); ++it)
    {
        auto device = it.value().toObject();
        if (device.value("preset").toString() == old) device["preset"] = replacement;
        auto apps = device.value("apps").toObject();
        for (auto app = apps.begin(); app != apps.end(); ++app)
            if (app.value().toString() == old) app.value() = replacement;
        device["apps"] = apps;
        it.value() = device;
    }
    data_["devices"] = devices;
    auto live = data_.value("liveConfig").toObject();
    if (!live.isEmpty())
    {
        auto applied = live.value("devices").toObject();
        for (auto it = applied.begin(); it != applied.end(); ++it)
            if (it.value().toString() == old) it.value() = replacement;
        live["devices"] = applied;
        data_["liveConfig"] = live;
    }
}

void Window::addPresetActions(QMenu* menu)
{
    menu->addAction(ui::glyph(ui::Glyph::edit), u"이름 변경"_s, this, [this] {
        const auto old = currentPreset();
        if (old.isEmpty()) return;
        const auto next = newPresetName(old);
        if (next.isEmpty()) return;
        auto all = presets();
        all[next] = all.take(old);
        updatePresetReferences(old, next);
        storePresets(all);
    });
    menu->addAction(ui::glyph(ui::Glyph::copy), u"복제"_s, this, [this] {
        const auto old = currentPreset();
        if (old.isEmpty()) return;
        const auto name = newPresetName(old + u" 복사본"_s);
        if (name.isEmpty()) return;
        auto all = presets();
        auto copy = all.value(old).toObject();
        copy.remove("savePath");
        copy.remove("saveHash");
        all[name] = copy;
        storePresets(all);
    });
    menu->addAction(ui::glyph(ui::Glyph::remove), u"삭제"_s, this, [this] {
        const auto name = currentPreset();
        if (name.isEmpty() || QMessageBox::question(this, "personalAPO", u"선택한 프리셋을 삭제할까요?"_s) != QMessageBox::Yes)
            return;
        auto all = presets();
        all.remove(name);
        updatePresetReferences(name, {});
        storePresets(all);
    });
    menu->addSeparator();
    menu->addAction(ui::glyph(ui::Glyph::folder), u"가져오기"_s, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, u"프리셋 가져오기"_s, {}, "APO / personalAPO (*.txt *.json)");
        if (path.isEmpty()) return;
        const auto preset = readImportedPreset(path);
        if (preset.isEmpty())
        {
            QMessageBox::warning(this, "personalAPO", u"지원하지 않는 프리셋 파일입니다."_s);
            return;
        }
        const auto name = newPresetName(QFileInfo(path).completeBaseName());
        if (name.isEmpty()) return;
        auto all = presets();
        all[name] = preset;
        storePresets(all);
    });
}

void Window::savePresetFile(bool saveAs)
{
    const auto selected = currentPreset();
    auto all = presets();
    const bool hasSelection = !selected.isEmpty() && all.contains(selected);
    saveAs = saveAs || !hasSelection;
    auto preset = hasSelection ? all.value(selected).toObject() : QJsonObject{};
    const auto name = saveAs ? newPresetName() : selected;
    if (name.isEmpty()) return;
    preset["nodes"] = nodes_;
    const auto result = savePresetText(dataDirectory() + "/presets", name, preset, saveAs);
    if (!result.error.isEmpty())
    {
        QMessageBox::warning(this, "personalAPO", result.error);
        return;
    }
    all[name] = result.preset;
    if (saveAs && !key_.isEmpty())
    {
        auto devices = data_.value("devices").toObject();
        auto entry = draft();
        entry["preset"] = name;
        devices[key_] = entry;
        data_["devices"] = devices;
    }
    if (storePresets(all)) statusBar()->showMessage(u"%1 저장됨"_s.arg(name), 2400);
}
}
