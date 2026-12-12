#include "MainWindow.h"
#include <QUuid>
#include "Core/Settings/SettingsStore.h"
#include <QRegularExpression>
#include "EditorLabels.h"
#include "Core/Config/ApoConfig.h"
#include "Core/Config/TrustedVst.h"
#include <QStringDecoder>
#include <QStringEncoder>
#include "Core/Config/ConfigImport.h"
#include "Theme.h"
#include "EditorWidgets.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSet>
#include <QPainter>
#include <QStylePainter>
#include <QStyleOptionToolButton>
#include <QMouseEvent>
#include <QToolButton>
#include <QVBoxLayout>
#include <QTreeWidget>
#include <algorithm>
#ifdef Q_OS_WIN
#include "../Manager/RecoveryAuthorization.h"
#include <windows.h>
#include <shellapi.h>
#include <QWinEventNotifier>
#endif
#include <QIcon>
#include <QPushButton>

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
class ShortcutButton final : public QToolButton
{
    void paintEvent(QPaintEvent*) override
    {
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.text.clear();
        option.icon = {};
        QStylePainter painter(this);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
        const auto mode = isEnabled() ? QIcon::Normal : QIcon::Disabled;
        const auto image = icon().pixmap(iconSize(), devicePixelRatioF(), mode);
        const auto ink = fontMetrics().tightBoundingRect(text());
        const auto size = image.deviceIndependentSize();
        const qreal left = (width() - size.width() - 5 - ink.width()) / 2;
        painter.drawPixmap(QPointF(qRound(left), qRound((height() - size.height()) / 2)), image);
        painter.setPen(palette().color(QPalette::ButtonText));
        painter.drawText(QPoint(qRound(left + size.width() + 5) - ink.left(),
            qRound((height() - ink.height()) / 2.) - ink.top()), text());
    }
};

// Keep the native combo popup and its keyboard navigation. Only consume an actual drag.
class PresetDrag final : public QObject
{
public:
    explicit PresetDrag(QComboBox* picker) : QObject(picker), picker_(picker), view_(picker->view())
    {
        line_ = new QFrame(view_->viewport());
        line_->setAttribute(Qt::WA_TransparentForMouseEvents);
        line_->setStyleSheet("background:palette(highlight); border:none;");
        line_->hide();
        view_->viewport()->installEventFilter(this);
    }
    std::function<void(int, int)> moved;
private:
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Hide || event->type() == QEvent::Show) { reset(); return false; }
        if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseMove &&
            event->type() != QEvent::MouseButtonRelease) return false;
        auto* mouse = static_cast<QMouseEvent*>(event);
        const auto pos = mouse->position().toPoint();
        const auto index = view_->indexAt(pos);
        const int count = picker_->count() - 1; // Exclude the add action.
        if (event->type() == QEvent::MouseButtonPress)
        {
            reset();
            if (mouse->button() == Qt::LeftButton && index.isValid() && index.row() < count)
            {
                start_ = pos;
                source_ = index.row();
                original_ = picker_->itemText(source_);
            }
            return false;
        }
        if (source_ < 0) return false;
        if (event->type() == QEvent::MouseMove && (mouse->buttons() & Qt::LeftButton))
        {
            if (!dragging_ && (pos - start_).manhattanLength() < QApplication::startDragDistance()) return false;
            dragging_ = true;
            if (index.isValid())
            {
                const auto row = view_->visualRect(index);
                const bool below = index.row() < count && pos.y() > row.center().y();
                line_->setGeometry(4, below ? row.bottom() - 1 : row.top(), view_->viewport()->width() - 8, 2);
                line_->raise();
                line_->show();
                if (pos.y() < 8 || pos.y() > view_->viewport()->height() - 8)
                {
                    auto* bar = view_->verticalScrollBar();
                    bar->setValue(bar->value() + (pos.y() < 8 ? -1 : 1));
                }
            }
            else line_->hide();
            return true;
        }
        if (event->type() != QEvent::MouseButtonRelease) return false;
        const int from = source_;
        const bool drag = dragging_;
        const bool valid = index.isValid() && from < count && original_ == picker_->itemText(from);
        reset();
        if (!drag) return false;
        if (valid)
        {
            int to = index.row() + (index.row() < count && pos.y() > view_->visualRect(index).center().y());
            if (to > from) --to;
            picker_->hidePopup();
            if (from != to) moved(from, to);
        }
        return true;
    }
    void reset() { source_ = -1; dragging_ = false; line_->hide(); }
    QComboBox* picker_;
    QAbstractItemView* view_;
    QFrame* line_;
    QPoint start_;
    QString original_;
    int source_{-1};
    bool dragging_{};
};
}

QString Window::deviceName(const Endpoint& device) const
{
    return aliases_.value(device.key).toString(device.name);
}

bool Window::saveAlias(const QString& key, const QString& alias)
{
    if (!writable_) return false;
    auto next = aliases_;
    if (alias.isEmpty()) next.remove(key);
    else next[key] = alias;
    QString text;
    for (auto it = next.begin(); it != next.end(); ++it)
        text += it.key() + u'\t' + it.value().toString() + u'\n';
    const QByteArray bytes = QStringEncoder(QStringEncoder::Utf16LE)(text);
    QSaveFile file(dataDirectory() + "/device-aliases.txt");
    if (bytes.size() > 1024 * 1024 || !file.open(QIODevice::WriteOnly) ||
        file.write(bytes) != bytes.size() || !file.commit()) return false;
    aliases_ = next;
    return true;
}

void Window::loadAliases()
{
    QFile file(dataDirectory() + "/device-aliases.txt");
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return;
    const QString text = QStringDecoder(QStringDecoder::Utf16LE)(file.readAll());
    for (const auto& line : text.split(u'\n'))
    {
        const auto tab = line.indexOf(u'\t');
        if (tab > 2 && tab + 1 < line.size()) aliases_[line.left(tab)] = line.mid(tab + 1);
    }
}

namespace
{
// Retain the complete plain-text device name for actions, tooltips and accessibility.
class DeviceLabel final : public QLabel
{
public:
    explicit DeviceLabel(const QString& text = {}) : QLabel(text)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setTextFormat(Qt::PlainText);
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setPen(palette().color(QPalette::WindowText));
        painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
            fontMetrics().elidedText(text(), Qt::ElideRight, contentsRect().width()));
    }
};
}

void Window::createDevicesPage()
{
    workspace_ = new QWidget;
    auto* layout = new QHBoxLayout(workspace_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* rail = new QWidget;
    rail->setObjectName("deviceRail");
    rail->setMinimumWidth(210);
    rail->setMaximumWidth(264);
    auto* railLayout = new QVBoxLayout(rail);
    railLayout->setContentsMargins(0, 0, 1, 0);
    railLayout->setSpacing(0);
    auto* sidebar = new QScrollArea;
    sidebar->setObjectName("sidebar");
    sidebar->setWidgetResizable(true);
    sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* side = new QWidget;
    side->setObjectName("deviceList");
    auto* lists = new QVBoxLayout(side);
    lists->setContentsMargins(10, 18, 10, 10);
    lists->setSpacing(6);
    auto deviceList = [&](Glyph symbol, const QString& text) {
        auto* section = new QHBoxLayout;
        section->setContentsMargins(8, 0, 6, 3);
        auto* icon = new QLabel;
        icon->setObjectName(symbol == Glyph::speaker ? "outputIcon" : "inputIcon");
        section->addWidget(icon);
        auto* caption = new QLabel(text);
        caption->setObjectName("sectionTitle");
        section->addWidget(caption);
        section->addStretch();
        lists->addLayout(section);
        auto* list = new QListWidget;
        list->setObjectName("devices");
        list->setAccessibleName(text);
        list->setSpacing(1);
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        lists->addWidget(list);
        return list;
    };
    outputs_ = deviceList(Glyph::speaker, u"출력 장치"_s);
    lists->addSpacing(14);
    inputs_ = deviceList(Glyph::mic, u"입력 장치"_s);
    lists->addStretch();
    sidebar->setWidget(side);
    railLayout->addWidget(sidebar, 1);
    auto* manage = new QPushButton(glyph(Glyph::devices), u"장치 관리"_s);
    manage->setObjectName("manageDevices");
    manage->setIconSize(glyphSize(Glyph::devices, manage->font()));
    connect(manage, &QPushButton::clicked, this, [this] { openBatchDevices(); });
    auto* railFooter = new QHBoxLayout;
    railFooter->setContentsMargins(14, 10, 14, 14);
    railFooter->addWidget(manage);
    railLayout->addLayout(railFooter);
    layout->addWidget(rail, 1);

    auto* main = new QVBoxLayout;
    main->setSpacing(0);
    layout->addLayout(main, 3);
    auto* head = new QWidget;
    head->setObjectName("deviceHeader");
    auto* summary = new QVBoxLayout(head);
    summary->setContentsMargins(20, 14, 20, 14);
    summary->setSpacing(10);
    auto* identity = new QHBoxLayout;
    summary->addLayout(identity);
    deviceType_ = new QLabel;
    deviceType_->setObjectName("deviceType");
    identity->addWidget(deviceType_);
    title_ = new DeviceLabel;
    title_->setObjectName("deviceName");
    identity->addWidget(title_, 1);
    auto* compare = new QPushButton(glyph(Glyph::studio), u"EQ 스튜디오"_s);
    studioButton_ = compare;
    compare->setIconSize(glyphSize(Glyph::studio, compare->font()));
    compare->setObjectName("openStudio");
    compare->setMinimumHeight(34);
    compare->setToolTip(u"현재 장치의 EQ를 실시간 청음하며 편집·분석합니다"_s);
    connect(compare, &QPushButton::clicked, this, &Window::openComparison);
    identity->addWidget(compare);
    registration_ = new QLabel;
    registration_->setProperty("muted", true);
    registration_->setTextFormat(Qt::PlainText);
    registration_->setWordWrap(true);
    summary->addWidget(registration_);
    auto* strip = presetStrip_ = new QWidget;
    strip->setObjectName("presetStrip");
    auto* presetRow = new QHBoxLayout(strip);
    presetRow->setContentsMargins(0, 0, 0, 0);
    auto* presetLabel = new QLabel(u"프리셋"_s);
    presetLabel->setProperty("muted", true);
    presetRow->addWidget(presetLabel);
    presetRow->addSpacing(4);
    devicePresets_ = new QComboBox;
    devicePresets_->setObjectName("presetPicker");
    devicePresets_->setAccessibleName(presetLabel->text());
    devicePresets_->setAccessibleDescription(u"목록에서 끌어 놓아 프리셋 순서 변경"_s);
    devicePresets_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    devicePresets_->setMinimumContentsLength(5);
    devicePresets_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    presetRow->addWidget(devicePresets_, 1);
    auto* drag = new PresetDrag(devicePresets_);
    drag->moved = [this](int from, int to) {
        if (!writable_ || key_.isEmpty() || configurationReserved()) return;
        QStringList names;
        for (int i = 0; i + 1 < devicePresets_->count(); ++i) names.append(devicePresets_->itemText(i));
        if (from < 0 || to < 0 || from >= names.size() || to >= names.size()) return;
        names.move(from, to);
        auto devices = data_.value("devices").toObject();
        const auto previous = devices;
        auto entry = draft();
        entry["presetOrder"] = QJsonArray::fromStringList(names);
        devices[key_] = entry;
        data_["devices"] = devices;
        if (!save()) data_["devices"] = previous;
        rebuildDevicePresets();
    };
    auto* presetMenu = new QMenu(devicePresets_);
    connect(devicePresets_, &QComboBox::activated, this, [this](int row) {
        if (devicePresets_->itemData(row).toBool()) savePresetFile(true);
        else switchPreset(devicePresets_->itemText(row));
        rebuildDevicePresets();
    });
    addPresetActions(presetMenu);
    auto* more = new QToolButton;
    more->setObjectName("presetAction");
    more->setIcon(glyph(Glyph::more));
    more->setToolTip(u"프리셋 이름 변경, 복제, 삭제 및 가져오기"_s);
    more->setAccessibleName(u"프리셋 관리"_s);
    more->setPopupMode(QToolButton::InstantPopup);
    more->setMenu(presetMenu);
    presetRow->addWidget(more);
    auto* saveButton = new QToolButton;
    saveButton->setIconSize(glyphSize(Glyph::save, saveButton->font()));
    saveButton->setObjectName("presetSave");
    saveButton->setIcon(ui::glyph(ui::Glyph::save));
    saveButton->setText(u"저장"_s);
    saveButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    saveButton->setToolTip(u"프리셋 저장"_s);
    saveButton->setAccessibleName(saveButton->toolTip());
    saveButton->setPopupMode(QToolButton::MenuButtonPopup);
    auto* saveMenu = new QMenu(saveButton);
    saveMenu->addAction(u"다른 이름으로 저장"_s, this, [this] { savePresetFile(true); });
    saveButton->setMenu(saveMenu);
    connect(saveButton, &QToolButton::clicked, this, [this] { savePresetFile(false); });
    presetRow->addWidget(saveButton);
    cycleButton_ = new ShortcutButton;
    cycleButton_->setText(u"단축키"_s);
    cycleButton_->setIconSize(glyphSize(Glyph::keyboard, cycleButton_->font()));
    cycleButton_->setObjectName("cycleAction");
    cycleButton_->setIcon(glyph(Glyph::keyboard));
    cycleButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    cycleButton_->setToolTip(u"순환 단축키와 이 장치의 프리셋 선택 및 순서 변경"_s);
    cycleButton_->setMinimumSize(44, 32);
    connect(cycleButton_, &QToolButton::clicked, this, &Window::configureCycle);
    presetRow->addWidget(cycleButton_);
    devicePresets_->setMinimumHeight(32);
    presetRow->setSpacing(6);
    summary->addWidget(strip);
    main->addWidget(head);
    detailControls_ = new QWidget;
    auto* controls = new QVBoxLayout(detailControls_);
    controls->setContentsMargins(0, 0, 0, 0);
    controls->setSpacing(0);
    auto* toolbar = new QHBoxLayout;
    toolbar->setContentsMargins(20, 8, 20, 8);
    toolbar->setSpacing(5);
    auto* chain = new QLabel(u"처리 순서"_s);
    chain->setObjectName("sectionTitle");
    toolbar->addWidget(chain);
    nodeCount_ = new QLabel;
    nodeCount_->setObjectName("nodeCount");
    toolbar->addWidget(nodeCount_, 0, Qt::AlignVCenter);
    toolbar->addStretch();
    auto historyAction = [&](Glyph icon, const QString& text, bool forward) {
        auto* button = new QToolButton;
        button->setIcon(glyph(icon));
        button->setIconSize(QSize(19, 19));
        button->setToolTip(text);
        button->setAccessibleName(text);
        button->setEnabled(false);
        connect(button, &QToolButton::clicked, this, [this, forward] { step(forward); });
        toolbar->addWidget(button);
        return button;
    };
    undo_ = historyAction(Glyph::undo, u"실행 취소 (Ctrl+Z)"_s, false);
    redo_ = historyAction(Glyph::redo, u"다시 실행 (Ctrl+Y)"_s, true);
    toolbar->addSpacing(5);
    auto* add = new QToolButton;
    add->setText(u"노드 추가"_s);
    add->setIconSize(glyphSize(Glyph::add, add->font()));
    add->setObjectName("addNode");
    add->setIcon(ui::glyph(ui::Glyph::add));
    add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    add->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(add);
    for (int i = 0; i < kinds.size(); ++i)
        menu->addAction(kinds[i], this, [this, i] {
            auto next = nodes_;
            QJsonObject node{{"kind", i}, {"name", kinds[i]}, {"enabled", true}, {"expanded", true}};
            if (i == 8 || i == 9 || i == 11) node["enabled"] = false;
            if (i == 2) node["points"] = QJsonArray{};
            if (i == 4) node["channels"] = QJsonArray{};
            if (i == 5) node["matrix"] = QJsonObject{};
            if (i == 6) node["delayMs"] = 0;
            next.append(node);
            change(next);
            const auto device = key_;
            QTimer::singleShot(0, this, [this, device, i] {
                auto* panel = nodePanel_->layout();
                if (key_ != device || !panel->count() || nodes_.isEmpty() ||
                    nodes_.last().toObject().value("kind").toInt() != i) return;
                auto* last = panel->itemAt(panel->count() - 1)->widget();
                const auto top = last->mapTo(nodeScroll_->widget(), QPoint{}).y();
                nodeScroll_->verticalScrollBar()->setValue(top);
            });
        });
    menu->addSeparator();
    menu->addAction(u"저장된 파일 불러오기"_s, this, [this] { importApo(); });
    add->setMenu(menu);
    toolbar->addWidget(add);
    controls->addLayout(toolbar);
    nodeScroll_ = new QScrollArea;
    nodeScroll_->setObjectName("nodeScroll");
    nodeScroll_->setWidgetResizable(true);
    auto* content = new QWidget;
    content->setObjectName("nodeContainer");
    auto* editor = new QVBoxLayout(content);
    editor->setContentsMargins(20, 0, 20, 16);
    nodePanel_ = new NodePanel;
    auto* nodeStack = new QVBoxLayout(nodePanel_);
    nodeStack->setContentsMargins(0, 0, 0, 0);
    nodeStack->setSpacing(8);
    nodePanel_->moved = [this](int from, int to) { moveNode(from, to); };
    editor->addWidget(nodePanel_);
    emptyNodes_ = new QLabel(u"프리셋을 선택하거나 노드를 추가하세요."_s);
    emptyNodes_->setObjectName("emptyNodes");
    emptyNodes_->setAlignment(Qt::AlignCenter);
    editor->addWidget(emptyNodes_);
    editor->addStretch();
    nodeScroll_->setWidget(content);
    controls->addWidget(nodeScroll_, 1);
    main->addWidget(detailControls_, 1);
    main->addStretch(0);
    for (auto* list : {outputs_, inputs_})
        connect(list, &QListWidget::currentItemChanged, this, [this, list, sidebar, side](QListWidgetItem* item) {
            if (!item) return;
            auto* other = list == outputs_ ? inputs_ : outputs_;
            const QSignalBlocker block(other);
            other->setCurrentItem(nullptr);
            const auto position = list->viewport()->mapTo(side, list->visualItemRect(item).center());
            sidebar->ensureVisible(position.x(), position.y(), 0, 16);
            preferred_ = item->data(Qt::UserRole).toString();
            select(preferred_);
        });
}

void Window::applyBundleDefaults()
{
    if (configurationReserved()) return;
    if (!writable_ || !snapshot_.ready) return;
    if (data_.value("bundleMapPending").toBool() && !snapshot_.devices.isEmpty())
    {
        auto devices = data_.value("devices").toObject();
        const auto all = presets();
        for (const auto& item : {qMakePair(QStringLiteral("Realtek"), QStringLiteral("스피커 기본")),
                qMakePair(QStringLiteral("Criter CRT"), QStringLiteral("마이크 기본")),
                qMakePair(QStringLiteral("GO link Max"), QStringLiteral("이어폰 기본"))})
        {
            const bool capture = item.second == u"마이크 기본"_s;
            const auto matches = [&](const Endpoint& d) {
                return d.key.startsWith(capture ? "I:" : "O:") && d.name.contains(item.first, Qt::CaseInsensitive);
            };
            if (std::count_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(), matches) != 1) continue;
            const auto device = std::find_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(), matches);
            if (devices.contains(device->key) || !all.contains(item.second)) continue;
            const auto preset = all.value(item.second).toObject();
            devices[device->key] = QJsonObject{{"preset", item.second}, {"nodes", preset.value("nodes")},
                {"bundlePending", preset.value("sourceEnabled")}};
        }
        data_["devices"] = devices;
        data_["bundleMapPending"] = false;
        save();
    }
    if (!snapshot_.registrationReady) return;
    const auto devices = data_.value("devices").toObject();
    for (const auto& endpoint : snapshot_.devices)
    {
        const auto entry = devices.value(endpoint.key).toObject();
        if (!entry.value("bundlePending").toBool() || powered(endpoint.key) ||
            endpoint.slot != u"연결 확인"_s || live_.liveErrors.contains(endpoint.key)) continue;
        const auto nodes = entry.value("nodes").toArray();
        const bool ready = std::all_of(nodes.cbegin(), nodes.cend(), [&](const QJsonValue& value) {
            const auto node = value.toObject();
            const auto file = node.value("pluginFile").toString();
            return node.value("kind").toInt() != 8 || !node.value("enabled").toBool(true) ||
                !ui::trustedPluginPath(file).isEmpty();
        });
        if (ready && live_.writingDevice != endpoint.key && !live_.pendingApplies.contains(endpoint.key))
            live_.pendingApplies.insert(endpoint.key, {true, true});
    }
    if (!live_.pendingApplies.isEmpty() && !live_.applyInFlight) live_.applyTimer.start();
}

void Window::refreshDevices()
{
    pendingRefresh_ = false;
    if (settingsDialog_ && settingsDialog_->isVisible()) syncRecoveryMode();
    if (!watcher_.files().contains(snapshotPath_) && QFile::exists(snapshotPath_))
        watcher_.addPath(snapshotPath_);
    const auto previousDevices = snapshot_.devices;
    snapshot_ = readManager(snapshotPath_);
    checkComparisonEndpoint();
    recoverManagedState();
    reconcileSavedEdits();
    applyBundleDefaults();
    // Keep the focused row and in-progress rename on status-only notifications.
    // A cleared key (initial load or migration) also invalidates displayed aliases.
    if (key_.isEmpty() || previousDevices != snapshot_.devices ||
        (!preferred_.isEmpty() && key_ != preferred_))
        rebuildDeviceRows();
    else
        updateLiveControls();
    if (diagnostics_ && settingsDialog_->isVisible())
        diagnostics_->setPlainText(snapshot_.ready ? snapshot_.status : u"Manager 상태를 받을 수 없습니다."_s);
    if (snapshot_.ready) managerWarningPending_ = false;
    else if (!managerWarningPending_)
    {
        managerWarningPending_ = true;
        QTimer::singleShot(2000, this, [this] {
            if (!snapshot_.ready && !readManager(snapshotPath_).ready)
                reportError(u"Manager 상태를 받을 수 없습니다."_s);
        });
    }
}

void Window::rebuildDeviceRows()
{
    const QSignalBlocker outputBlock(outputs_), inputBlock(inputs_);
    powerButtons_.clear();
    outputs_->clear();
    inputs_->clear();
    QListWidgetItem* choice = nullptr;
    QListWidgetItem* first = nullptr;
    QListWidgetItem* defaultOutput = nullptr;
    const auto playing = key_.isEmpty() && preferred_.isEmpty() ? playingOutput(snapshot_) : QString{};
    for (const auto& device : snapshot_.devices)
    {
        const auto caption = deviceName(device) + (device.isDefault ? u" · 기본"_s : QString{});
        auto* item = new QListWidgetItem(device.key.startsWith("O:") ? outputs_ : inputs_);
        item->setData(Qt::AccessibleTextRole, caption);
        item->setData(Qt::UserRole, device.key);
        item->setToolTip(deviceName(device) + '\n' + device.key.mid(2));
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(8, 0, 8, 0);
        layout->setSpacing(8);
        auto* power = new QToolButton;
        power->setObjectName("devicePower");
        power->setFixedSize(28, 28);
        power->setToolTip(u"이 장치의 EQ 켜기 또는 끄기"_s);
        power->setIcon(ui::glyph(ui::Glyph::power));
        power->setIconSize(QSize(18, 18));
        power->setCheckable(true);
        power->setAccessibleName(u"%1 음향 처리 전원"_s.arg(deviceName(device)));
        power->setFocusPolicy(Qt::StrongFocus);
        powerButtons_.insert(device.key, power);
        layout->addWidget(power);
        auto* label = new DeviceLabel(deviceName(device));
        label->setTextFormat(Qt::PlainText);
        label->setAttribute(Qt::WA_TransparentForMouseEvents);
        label->setMinimumWidth(0);
        label->setToolTip(item->toolTip());
        layout->addWidget(label, 1);
        if (device.isDefault)
        {
            auto* badge = new QLabel(u"기본"_s);
            badge->setObjectName("defaultDevice");
            badge->setAttribute(Qt::WA_TransparentForMouseEvents);
            layout->addWidget(badge);
        }
        row->setToolTip(item->toolTip());
        item->setSizeHint(QSize(0, 44));
        item->listWidget()->setItemWidget(item, row);
        connect(power, &QToolButton::clicked, this, [this, device](bool checked) {
            updateLiveControls();
            if (!snapshot_.registrationReady) openDeviceSelector(device.key);
            else if (device.slot == u"연결 없음"_s) openBatchDevices(device.key);
            else if (device.slot == u"연결 확인"_s) applyLive(checked, device.key);
            else QMessageBox::warning(this, "personalAPO", u"APO 슬롯을 조회할 수 없습니다. Manager 상태를 확인하세요."_s);
        });
        row->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(row, &QWidget::customContextMenuRequested, this, [this, row, layout, label, power, item, device](QPoint point) {
            QMenu menu;
            auto* rename = menu.addAction(ui::glyph(ui::Glyph::edit), u"이름 변경"_s);
            const QPointer<QWidget> guard(row);
            if (menu.exec(row->mapToGlobal(point)) != rename || !guard || !label->isVisible()) return;
            auto* edit = new AliasEdit;
            edit->setMaxLength(150);
            edit->setText(deviceName(device));
            layout->insertWidget(1, edit, 1);
            label->hide();
            connect(edit, &QLineEdit::editingFinished, row, [this, edit, label, power, item, row, device] {
                if (edit->isHidden()) return;
                const auto alias = edit->text().trimmed().replace(u'\t', u' ').replace(u'\r', u' ').replace(u'\n', u' ');
                const QSignalBlocker block(edit);
                edit->hide();
                edit->deleteLater();
                label->show();
                if (edit->property("cancelled").toBool() || alias == deviceName(device)) return;
                if (!saveAlias(device.key, alias == device.name ? QString{} : alias))
                {
                    QMessageBox::warning(this, "personalAPO", u"장치 이름을 저장하지 못했습니다."_s);
                    return;
                }
                const auto name = deviceName(device);
                const auto caption = name + (device.isDefault ? u" · 기본"_s : QString{});
                label->setText(name);
                item->setData(Qt::AccessibleTextRole, caption);
                item->setToolTip(name + u'\n' + device.key.mid(2));
                label->setToolTip(item->toolTip());
                row->setToolTip(item->toolTip());
                power->setAccessibleName(u"%1 음향 처리 전원"_s.arg(name));
                if (key_ == device.key) { title_->setText(name); title_->setToolTip(name); }
            });
            connect(edit, &QLineEdit::returnPressed, edit, [edit] { Q_EMIT edit->editingFinished(); });
            edit->setFocus(Qt::OtherFocusReason);
            edit->selectAll();
        });
        if (!first) first = item;
        if (device.isDefault && device.key.startsWith("O:")) defaultOutput = item;
        if (device.key == playing || device.key == preferred_ || (preferred_.isEmpty() && device.key == key_)) choice = item;
    }
    for (auto* list : {outputs_, inputs_})
    {
        int height = 2 * list->frameWidth();
        for (int row = 0; row < list->count(); ++row) height += list->sizeHintForRow(row) + 2 * list->spacing();
        list->setFixedHeight(height);
        list->setVisible(list->count() != 0);
    }
    if (!choice) choice = defaultOutput ? defaultOutput : first;
    if (choice) choice->listWidget()->setCurrentItem(choice);
    select(choice ? choice->data(Qt::UserRole).toString() : QString{});
}

void Window::openBatchDevices(const QString& selected)
{
    if (configurationReserved()) return;
    requestManager(manager::RefreshStatus);
    const auto current = readManager(snapshotPath_);
    const bool canApply = current.registrationReady && !ui::installedDevSelectorPath().isEmpty();
    QSet<QCheckBox*> pending;
    QDialog dialog(this);
    dialog.setObjectName("deviceManagement");
    dialog.setWindowTitle(u"장치 APO 관리"_s);
    dialog.resize(560, 460);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(u"체크된 장치에 APO를 설치합니다. 메인 화면 전원은 EQ 적용을 제어합니다."_s));
    if (!canApply)
        layout->addWidget(new QLabel(u"등록을 적용하려면 보호된 Device Selector와 전역 APO 등록이 필요합니다."_s));
    if (current.devices.isEmpty())
        layout->addWidget(new QLabel(current.ready && !current.deviceReadIncomplete ? u"활성 입출력 장치가 없습니다."_s :
            u"Manager에서 장치 목록을 읽지 못했습니다."_s));
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    auto* content = new QWidget;
    auto* group = new QVBoxLayout(content);
    area->setWidget(content);
    layout->addWidget(area);
    auto* advanced = new QToolButton;
    advanced->setObjectName("installOptions");
    advanced->setText(u"고급 설정 · 설치 모드"_s);
    advanced->setCheckable(true);
    advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    advanced->setIcon(glyph(Glyph::expand));
    layout->addWidget(advanced);
    static const QRegularExpression guidSyntax(QStringLiteral(R"(\A\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}\z)"));
    auto* actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* apply = actions->button(QDialogButtonBox::Ok);
    apply->setObjectName("primaryAction");
    apply->setEnabled(false);
    struct Row { Endpoint device; QCheckBox* enabled; QComboBox* mode; bool installed; };
    QList<Row> rows;
    for (const bool input : {false, true})
    {
        group->addWidget(heading(input ? u"입력 장치"_s : u"출력 장치"_s));
        for (const auto& endpoint : current.devices)
        {
            if (endpoint.key.startsWith("I:") != input) continue;
            const bool installed = endpoint.slot == u"연결 확인"_s;
            const bool known = guidSyntax.match(endpoint.guid).hasMatch() &&
                (installed || endpoint.slot == u"연결 없음"_s);
            auto* row = new QHBoxLayout;
            auto* enabled = new ui::KeyboardCheckBox(deviceName(endpoint) + u" · "_s + endpoint.slot);
            enabled->setEnabled(known);
            enabled->setChecked(installed || (known && endpoint.key == selected));
            row->addWidget(enabled, 1);
            auto* mode = new QComboBox;
            mode->addItems({u"기존 / 원본 기본 모드"_s, "LFX/GFX", "SFX/MFX", "SFX/EFX"});
            if (installed) mode->addItem(u"복구 기록 확인"_s);
            auto* planned = new QLabel;
            const auto updatePlanned = [planned, enabled, mode, installed, apply, canApply, &pending] {
                const bool requested = enabled->isChecked();
                const int selection = requested ? mode->currentIndex() : 0;
                const bool changed = enabled->isEnabled() && (requested != installed || selection != 0);
                if (changed) pending.insert(enabled);
                else pending.remove(enabled);
                apply->setEnabled(canApply && !pending.isEmpty());
                planned->setText(!changed ? u"유지"_s :
                    selection == 4 ? u"복구 기록 확인 예정"_s :
                    !requested ? u"해제 예정"_s :
                    installed ? u"모드 변경 예정"_s : u"등록 예정"_s);
            };
            updatePlanned();
            connect(enabled, &QCheckBox::toggled, planned, updatePlanned);
            connect(mode, &QComboBox::currentIndexChanged, planned, updatePlanned);
            row->addWidget(planned);
            mode->setAccessibleName(u"%1 설치 모드"_s.arg(deviceName(endpoint)));
            mode->setVisible(false);
            mode->setEnabled(known && enabled->isChecked());
            connect(advanced, &QToolButton::toggled, mode, &QWidget::setVisible);
            connect(enabled, &QCheckBox::toggled, mode, &QWidget::setEnabled);
            row->addWidget(mode);
            group->addLayout(row);
            rows.append({endpoint, enabled, mode, installed});
        }
    }
    group->addStretch();
    auto* selection = new QHBoxLayout;
    for (const bool checked : {true, false})
    {
        auto* action = new QPushButton(checked ? u"전체 선택"_s : u"전체 해제"_s);
        selection->addWidget(action);
        connect(action, &QPushButton::clicked, &dialog, [rows, checked] {
            for (const auto& row : rows)
                if (row.enabled->isEnabled()) row.enabled->setChecked(checked);
        });
    }
    layout->insertLayout(1, selection);
    connect(advanced, &QToolButton::toggled, advanced, [advanced](bool open) {
        advanced->setIcon(glyph(open ? Glyph::collapse : Glyph::expand));
    });
    apply->setText(u"적용"_s);
    actions->button(QDialogButtonBox::Cancel)->setText(u"취소"_s);
    layout->addWidget(actions);
    connect(actions, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(actions, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    QStringList operations;
    for (const auto& row : rows)
    {
        const bool requested = row.enabled->isChecked();
        const int mode = requested ? row.mode->currentIndex() : 0;
        if (!row.enabled->isEnabled() || (row.installed == requested && !mode)) continue;
        operations.append(QStringLiteral("%1,%2,%3,%4,%5")
            .arg(row.device.key.left(1), row.device.guid, row.installed ? "1" : "0", requested ? "1" : "0",
                mode == 4 ? QStringLiteral("v") : mode ? QString::number(mode - 1) : QStringLiteral("k")));
    }
    if (!operations.isEmpty()) openDeviceSelector({}, false, operations.join(';'));
}

void Window::openDeviceSelector(const QString& id, bool remove, const QString& batch, const QString& migrationTicket)
{
    if (configurationReserved()) return;
#ifdef Q_OS_WIN
    const auto path = ui::installedDevSelectorPath();
    if (path.isEmpty())
    {
        QMessageBox::information(this, "personalAPO",
            u"personalAPO 개발용 APO 설치를 확인할 수 없습니다. 관리자 PowerShell에서 "
            u"Install-DevApo.ps1로 승인된 자체 패키지를 설치한 뒤 Manager 상태를 갱신하세요. "
            u"절차는 docs/WINDOWS-DEV-APO.md에 있습니다. 기존 Equalizer APO가 있으면 개발 설치가 중단됩니다."_s);
        return;
    }
    if (!migrationTicket.isEmpty() && (!id.isEmpty() || remove || batch.contains(';') || !batch.endsWith(",1,1,v")))
        return;
    const auto latest = readManager(snapshotPath_);
    const auto device = std::find_if(latest.devices.cbegin(), latest.devices.cend(),
        [&](const Endpoint& endpoint) { return endpoint.key == id; });
    static const QRegularExpression guidPattern(QStringLiteral(
        R"(\A\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}\z)"));
    if (!latest.registrationReady || (batch.isEmpty() && (device == latest.devices.cend() ||
        !guidPattern.match(device->guid).hasMatch())))
    {
        QMessageBox::warning(this, "personalAPO", u"전역 APO 등록 또는 선택한 활성 장치를 확인할 수 없습니다. Manager 상태를 새로 고침하세요."_s);
        return;
    }
    const auto parameters = (batch.isEmpty() ? u"--personalapo-device "_s + device->guid +
        (id.startsWith("I:") ? u" input "_s : u" output "_s) +
        (remove ? u"remove"_s : u"manage"_s) : u"--personalapo-batch "_s + batch).toStdWString();
    const auto directory = QFileInfo(path).absoluteDir();
    const auto executable = QDir::toNativeSeparators(path).toStdWString();
    if (!manager::authorization::protectedSelector(executable))
    {
        QMessageBox::warning(this, "personalAPO",
            u"Device Selector 또는 Qt 런타임의 설치 경로와 보호 상태를 확인할 수 없습니다. 개발용 패키지를 점검하세요."_s);
        return;
    }
    if (path != ui::installedDevSelectorPath())
    {
        QMessageBox::warning(this, "personalAPO", u"설치 경로가 바뀌었습니다. 다시 시도하세요."_s);
        return;
    }
    const auto workingDirectory = QDir::toNativeSeparators(directory.absolutePath()).toStdWString();
    SHELLEXECUTEINFOW open{};
    open.cbSize = sizeof(open);
    open.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOCLOSEPROCESS;
    open.hwnd = reinterpret_cast<HWND>(winId());
    HANDLE token{};
    TOKEN_ELEVATION elevation{};
    DWORD size{};
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    {
        GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
        CloseHandle(token);
    }
    open.lpVerb = elevation.TokenIsElevated ? L"open" : L"runas";
    open.lpFile = executable.c_str();
    open.lpParameters = parameters.c_str();
    open.lpDirectory = workingDirectory.c_str();
    open.nShow = SW_SHOWNORMAL;
    QString records;
    if (batch.isEmpty())
        records = id.left(1) + (remove ? u"0"_s : u"1"_s) + device->guid;
    else for (const auto& row : batch.split(';'))
    {
        const auto fields = row.split(',');
        if (fields.size() != 5) return;
        records += fields[0] + fields[3] + fields[1];
    }
    const auto operation = QUuid::createUuid().toString() + ':' + records;
    const auto recordIntent = [operation, sender = winId()](QChar phase) {
        const auto packet = (phase + operation).toStdWString();
        COPYDATASTRUCT data{manager::IntentMessage, static_cast<DWORD>(packet.size() * sizeof(wchar_t)),
            const_cast<wchar_t*>(packet.data())};
        DWORD_PTR reply{};
        const auto target = FindWindowW(manager::ManagerWindowClass, nullptr);
        return target && SendMessageTimeoutW(target, WM_COPYDATA, sender, reinterpret_cast<LPARAM>(&data),
            SMTO_ABORTIFHUNG | SMTO_BLOCK, 5000, &reply) && reply;
    };
    if (migrationTicket.isEmpty() && !recordIntent(u'B'))
    {
        QMessageBox::warning(this, "personalAPO", u"장치 식별 또는 등록 의도 저장 실패. 장치 목록을 새로 고치세요."_s);
        return;
    }
    if (!ShellExecuteExW(&open))
    {
        const auto error = GetLastError();
        if (migrationTicket.isEmpty()) recordIntent(u'X');
        else requestMigration(u'X', migrationTicket, winId());
        if (error != ERROR_CANCELLED)
            QMessageBox::warning(this, "personalAPO", u"Device Selector를 시작하지 못했습니다. Windows 오류: %1."_s.arg(error));
    }
    else if (open.hProcess)
    {
        auto* notifier = new QWinEventNotifier(open.hProcess, this);
        connect(notifier, &QObject::destroyed, [handle = open.hProcess] { CloseHandle(handle); });
        connect(notifier, &QWinEventNotifier::activated, this, [this, notifier, id, remove, recordIntent, migrationTicket, handle = open.hProcess] {
            DWORD exitCode{};
            const bool reported = GetExitCodeProcess(handle, &exitCode);
            notifier->setEnabled(false);
            notifier->deleteLater();
            const bool confirmed = reported && (exitCode == 0 || exitCode == 3);
            if (!migrationTicket.isEmpty())
            {
                if (reported && exitCode == 0)
                    QTimer::singleShot(0, this, [this, migrationTicket] { migrateEndpoint(migrationTicket); });
                else requestMigration(u'X', migrationTicket, winId());
                return;
            }
            const bool intentSaved = confirmed && recordIntent(u'C');
            if (reported && exitCode == 1) recordIntent(u'X');
            const bool refreshed = requestManager(manager::RefreshStatus) == manager::Refreshed;
            refreshDevices();
            if (confirmed && !intentSaved)
                reportError(u"장치 상태 또는 등록 의도를 재확인하지 못했습니다. 복구를 보류합니다."_s);
            else if (!refreshed)
                reportError(u"Device Selector가 종료되었습니다. Manager 상태를 새로 고침하세요."_s);
            else if (!reported || exitCode > 3)
                reportError(u"장치 등록 작업 결과를 확인할 수 없습니다."_s);
            else if (exitCode == 2)
                reportError(u"일부 또는 전체 장치 등록 결과를 확인하지 못했습니다. Device Selector의 결과를 확인하세요."_s);
            else if (exitCode == 3)
                reportError(u"장치 등록 작업 후 오디오 서비스 또는 장치 상태를 확인하세요."_s);
            else if (exitCode == 0 && !id.isEmpty())
            {
                const auto device = std::find_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(),
                    [&](const Endpoint& endpoint) { return endpoint.key == id; });
                if (device == snapshot_.devices.cend() || device->slot != (remove ? u"연결 없음"_s : u"연결 확인"_s))
                    reportError(remove ? u"장치 등록 해제 결과를 확인할 수 없습니다."_s :
                        u"선택 장치의 APO 슬롯 연결을 확인하지 못했습니다. 장치 선택 및 설치 결과를 확인하세요."_s);
            }
        });
    }
#else
    Q_UNUSED(id);
    Q_UNUSED(remove);
    Q_UNUSED(batch);
    Q_UNUSED(migrationTicket);
#endif
}

void Window::select(const QString& key)
{
    const bool changed = key_ != key;
    if (changed) finishComment();
    key_ = key;
    cycleButton_->setVisible(key.startsWith("O:"));
    detailControls_->setVisible(!key.isEmpty());
    presetStrip_->setVisible(!key.isEmpty());
    studioButton_->setVisible(!key.isEmpty());
    deviceType_->setVisible(!key.isEmpty());
    deviceType_->setText(key.startsWith("O:") ? u"출력"_s : u"입력"_s);
    updateLiveControls();
    if (key.isEmpty())
    {
        title_->setText(u"활성 장치 없음"_s);
        registration_->setText(u"Manager를 실행하거나 활성 입출력 장치를 연결하세요."_s);
    }
    else
    {
        for (const auto& device : snapshot_.devices)
            if (device.key == key)
            {
                title_->setText(deviceName(device));
                registration_->setText(device.slot == u"연결 확인"_s ? QString{} :
                    u"장치 관리에서 APO 등록 상태를 확인하세요."_s);
                break;
            }
    }
    title_->setToolTip(title_->text());
    registration_->setVisible(!registration_->text().isEmpty());
    if (changed)
    {
        renderedNodes_ = {};
        nodes_ = draft().value("nodes").toArray();
        nodeScroll_->verticalScrollBar()->setValue(0);
        history_.reset();
        rebuildNodes();
        rebuildDevicePresets();
    }
}
}
