#include "Programs.h"
#include "Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHash>
#include <QInputDialog>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMenu>
#include <QToolButton>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#include <windows.h>
#include <tlhelp32.h>
#endif

using namespace Qt::StringLiterals;

namespace
{
QString pathKey(const QString& path)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();
}

struct Process { QString path; bool visible{}; };

QMap<QString, Process> processes()
{
    QMap<QString, Process> result;
#ifdef Q_OS_WIN
    QSet<DWORD> visible;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (IsWindowVisible(window) && !GetWindow(window, GW_OWNER) && GetWindowTextLengthW(window))
        {
            DWORD pid{};
            GetWindowThreadProcessId(window, &pid);
            reinterpret_cast<QSet<DWORD>*>(data)->insert(pid);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&visible));
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return result;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry))
    {
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) continue;
        wchar_t path[32768];
        DWORD length = ARRAYSIZE(path);
        const BOOL read = QueryFullProcessImageNameW(process, 0, path, &length);
        CloseHandle(process);
        if (!read || !length) continue;
        const auto file = QDir::fromNativeSeparators(QString::fromWCharArray(path, length));
        auto& item = result[pathKey(file)];
        item.path = file;
        item.visible = item.visible || visible.contains(entry.th32ProcessID);
    }
    CloseHandle(snapshot);
#endif
    return result;
}

QString chooseProgram(QWidget* parent)
{
    QDialog dialog(parent);
    dialog.resize(600, 440);
    dialog.setWindowTitle(u"실행 중인 프로그램 등록"_s);
    auto* layout = new QVBoxLayout(&dialog);
    auto* filter = new QLineEdit;
    filter->setPlaceholderText(u"이름 또는 경로 검색"_s);
    layout->addWidget(filter);
    auto* all = new ui::ToggleSwitch(u"백그라운드 프로그램 포함"_s);
    layout->addWidget(all);
    auto* list = new QListWidget;
    layout->addWidget(list, 1);
    auto entries = processes();
    QFileIconProvider icons;
    QHash<QString, QIcon> cache;
    const auto render = [&] {
        list->clear();
        for (auto it = entries.cbegin(); it != entries.cend(); ++it)
        {
            const auto& item = it.value();
            if ((!all->isChecked() && !item.visible) || !item.path.contains(filter->text(), Qt::CaseInsensitive)) continue;
            const QFileInfo file(item.path);
            if (!cache.contains(it.key())) cache.insert(it.key(), icons.icon(file));
            auto* row = new QListWidgetItem(cache.value(it.key()), file.fileName(), list);
            row->setData(Qt::UserRole, item.path);
            row->setToolTip(item.path);
        }
    };
    QObject::connect(filter, &QLineEdit::textChanged, &dialog, render);
    QObject::connect(all, &QCheckBox::toggled, &dialog, render);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    auto* reload = new QPushButton(u"새로 고침"_s);
    auto* browse = new QPushButton(u"EXE 선택"_s);
    auto* add = new QPushButton(u"선택 등록"_s);
    for (auto* button : {reload, browse, add}) row->addWidget(button);
    QString selected;
    QObject::connect(reload, &QPushButton::clicked, &dialog, [&] { entries = processes(); cache.clear(); render(); });
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        selected = QFileDialog::getOpenFileName(&dialog, u"프로그램 선택"_s, {}, "Windows (*.exe)");
        if (!selected.isEmpty()) dialog.accept();
    });
    const auto accept = [&] {
        if (!list->currentItem()) return;
        selected = list->currentItem()->data(Qt::UserRole).toString();
        dialog.accept();
    };
    QObject::connect(add, &QPushButton::clicked, &dialog, accept);
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, accept);
    render();
    return dialog.exec() == QDialog::Accepted ? selected : QString{};
}

QJsonObject registered(const QJsonObject& data)
{
    auto programs = data.value("programs").toObject();
    const auto devices = data.value("devices").toObject();
    for (const auto& device : devices)
    {
        const auto apps = device.toObject().value("apps").toObject();
        for (const auto& id : apps.keys())
            if (!programs.contains(id)) programs[id] = QJsonObject{{"path", id}};
    }
    return programs;
}
}

ui::Programs::Programs(QJsonObject& data, std::function<void()> save)
    : data_(data), save_(std::move(save))
{
    auto* layout = new QHBoxLayout(this);
    auto* left = new QVBoxLayout;
    layout->addLayout(left, 1);
    auto* add = new QPushButton(ui::glyph(ui::Glyph::add), u"프로그램 추가"_s);
    left->addWidget(add);
    search_ = new QLineEdit;
    search_->setPlaceholderText(u"프로그램 이름 또는 경로 검색"_s);
    search_->setClearButtonEnabled(true);
    left->addWidget(search_);
    list_ = new QListWidget;
    left->addWidget(list_);
    empty_ = new QLabel;
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignCenter);
    left->addWidget(empty_, 1);
    connect(search_, &QLineEdit::textChanged, this, [this] { filterList(); });
    detail_ = new QWidget;
    detail_->setObjectName("node");
    auto* right = new QVBoxLayout(detail_);
    layout->addWidget(detail_, 2);
    path_ = new QLabel;
    path_->setWordWrap(true);
    path_->setTextFormat(Qt::PlainText);
    path_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    right->addWidget(path_);
    auto* note = new QLabel(u"프로그램별 설정은 초안입니다. 실행·오디오 세션 상태와 독립 DSP는 아직 검증되지 않았습니다."_s);
    note->setWordWrap(true);
    right->addWidget(note);
    enabled_ = new ui::ToggleSwitch(u"프로그램별 구성 사용 (초안)"_s);
    right->addWidget(enabled_);
    device_ = new QComboBox;
    device_->setAccessibleName(u"입출력 장치"_s);
    right->addWidget(new QLabel(u"입출력 장치"_s));
    right->addWidget(device_);
    preset_ = new QComboBox;
    preset_->setAccessibleName(u"장치별 프리셋"_s);
    right->addWidget(new QLabel(u"장치별 프리셋"_s));
    right->addWidget(preset_);
    auto* more = new QToolButton;
    more->setIcon(ui::glyph(ui::Glyph::more));
    more->setAccessibleName(u"프로그램 관리"_s);
    more->setToolTip(more->accessibleName());
    more->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(more);
    auto* rename = menu->addAction(ui::glyph(ui::Glyph::edit), u"이름 변경"_s);
    auto* path = menu->addAction(ui::glyph(ui::Glyph::folder), u"경로 변경"_s);
    auto* remove = menu->addAction(ui::glyph(ui::Glyph::remove), u"등록 해제"_s);
    more->setMenu(menu);
    right->insertWidget(0, more, 0, Qt::AlignRight);
    right->addStretch();
    connect(add, &QPushButton::clicked, this, [this] { editPath(false); });
    connect(path, &QAction::triggered, this, [this] { editPath(true); });
    connect(list_, &QListWidget::currentItemChanged, this, [this] { details(); });
    connect(device_, &QComboBox::currentIndexChanged, this, [this] { details(); });
    connect(rename, &QAction::triggered, this, [this] {
        const auto id = selected();
        auto programs = registered(data_);
        auto program = programs.value(id).toObject();
        bool ok = false;
        const auto name = QInputDialog::getText(this, u"프로그램 이름"_s, u"표시 이름"_s, QLineEdit::Normal,
            list_->currentItem()->text(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        program["name"] = name;
        programs[id] = program;
        data_["programs"] = programs;
        persist();
    });
    connect(remove, &QAction::triggered, this, [this] {
        const auto id = selected();
        if (QMessageBox::question(this, "personalAPO", u"프로그램 등록과 해당 장치 매핑을 삭제할까요?"_s) != QMessageBox::Yes) return;
        auto programs = registered(data_);
        programs.remove(id);
        data_["programs"] = programs;
        moveMappings(id, {});
        persist();
    });
    connect(enabled_, &QCheckBox::clicked, this, [this](bool checked) {
        auto programs = registered(data_);
        auto program = programs.value(selected()).toObject();
        program["enabled"] = checked;
        programs[selected()] = program;
        data_["programs"] = programs;
        save_();
    });
    connect(preset_, &QComboBox::activated, this, [this](int) {
        const auto key = device_->currentData().toString();
        if (key.isEmpty() || selected().isEmpty()) return;
        auto devices = data_.value("devices").toObject();
        auto device = devices.value(key).toObject();
        auto apps = device.value("apps").toObject();
        apps[selected()] = preset_->currentData().toString();
        device["apps"] = apps;
        devices[key] = device;
        data_["devices"] = devices;
        save_();
    });
}

QString ui::Programs::selected() const
{
    return list_->currentItem() ? list_->currentItem()->data(Qt::UserRole).toString() : QString{};
}

void ui::Programs::refreshDevices(const QList<QPair<QString, QString>>& devices)
{
    const auto previous = device_->currentData();
    const QSignalBlocker blocker(device_);
    device_->clear();
    for (const auto& [id, name] : devices) device_->addItem(name, id);
    if (const int row = device_->findData(previous); row >= 0) device_->setCurrentIndex(row);
    details();
}

void ui::Programs::refresh()
{
    const auto previous = selected();
    const QSignalBlocker blocker(list_);
    list_->clear();
    QFileIconProvider icons;
    const auto programs = registered(data_);
    for (auto it = programs.begin(); it != programs.end(); ++it)
    {
        const auto program = it.value().toObject();
        const QFileInfo file(program.value("path").toString(it.key()));
        auto* row = new QListWidgetItem(icons.icon(file), program.value("name").toString(file.fileName()), list_);
        row->setData(Qt::UserRole, it.key());
        row->setToolTip(file.filePath());
        if (it.key() == previous) list_->setCurrentItem(row);
    }
    if (!list_->currentItem() && list_->count()) list_->setCurrentRow(0);
    filterList();
}

void ui::Programs::filterList()
{
    QListWidgetItem* first = nullptr;
    const auto term = search_->text().trimmed();
    for (int i = 0; i < list_->count(); ++i)
    {
        auto* item = list_->item(i);
        item->setHidden(!item->text().contains(term, Qt::CaseInsensitive) &&
            !item->toolTip().contains(term, Qt::CaseInsensitive));
        if (!first && !item->isHidden()) first = item;
    }
    if (!list_->currentItem() || list_->currentItem()->isHidden()) list_->setCurrentItem(first);
    empty_->setText(list_->count() ? u"검색 결과가 없습니다."_s : u"등록된 프로그램이 없습니다."_s);
    list_->setVisible(first != nullptr);
    empty_->setVisible(!first);
    details();
}

void ui::Programs::details()
{
    const auto id = selected();
    detail_->setVisible(!id.isEmpty());
    if (id.isEmpty()) return;
    const auto program = registered(data_).value(id).toObject();
    path_->setText(program.value("path").toString(id));
    enabled_->setChecked(program.value("enabled").toBool(true));
    const auto device = data_.value("devices").toObject().value(device_->currentData().toString()).toObject();
    const auto name = device.value("apps").toObject().value(id).toString();
    const QSignalBlocker blocker(preset_);
    preset_->clear();
    preset_->addItem(u"장치 기본 프리셋"_s, QString{});
    for (const auto& presetName : data_.value("presets").toObject().keys()) preset_->addItem(presetName, presetName);
    preset_->setCurrentIndex(qMax(0, preset_->findData(name)));
    preset_->setEnabled(device_->count() > 0);
}

void ui::Programs::moveMappings(const QString& from, const QString& to)
{
    auto devices = data_.value("devices").toObject();
    for (const auto& key : devices.keys())
    {
        auto device = devices.value(key).toObject();
        auto apps = device.value("apps").toObject();
        if (!apps.contains(from)) continue;
        const auto preset = apps.take(from);
        if (!to.isEmpty()) apps[to] = preset;
        device["apps"] = apps;
        devices[key] = device;
    }
    data_["devices"] = devices;
}

void ui::Programs::editPath(bool replace)
{
    const auto path = chooseProgram(this);
    if (path.isEmpty()) return;
    const QFileInfo file(path);
    if (!file.isFile() || file.suffix().compare("exe", Qt::CaseInsensitive) != 0) return;
    const auto canonical = file.canonicalFilePath();
    const auto id = pathKey(canonical.isEmpty() ? path : canonical);
    const auto old = replace ? selected() : QString{};
    auto programs = registered(data_);
    if (programs.contains(id) && id != old)
    {
        QMessageBox::information(this, "personalAPO", u"이미 등록된 실행 파일입니다."_s);
        return;
    }
    auto item = programs.take(old).toObject();
    item["path"] = canonical.isEmpty() ? path : canonical;
    programs[id] = item;
    data_["programs"] = programs;
    if (!old.isEmpty() && old != id) moveMappings(old, id);
    persist();
    for (int row = 0; row < list_->count(); ++row)
        if (list_->item(row)->data(Qt::UserRole).toString() == id)
        {
            list_->setCurrentRow(row);
            break;
        }
}

void ui::Programs::persist()
{
    save_();
    refresh();
}
