#include "ResponsePlot.h"
#include "Theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLockFile>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStringDecoder>
#include <windows.h>
#include <functional>

using namespace Qt::StringLiterals;

namespace
{
const QStringList kinds{u"프리앰프"_s, u"파라메트릭 EQ"_s, u"그래픽 EQ"_s, u"개별 필터"_s,
    u"채널 선택"_s, u"채널 복사 및 믹싱"_s, u"지연"_s, u"컨볼루션"_s, u"VST 플러그인"_s,
    u"Include"_s, u"주석"_s, u"사용자 정의 APO 명령어"_s};

QString dataDirectory()
{
    return qEnvironmentVariable("LOCALAPPDATA") + "/personalAPO";
}

bool writeJson(const QString& path, const QJsonObject& data)
{
    QSaveFile file(path);
    const auto bytes = QJsonDocument(data).toJson();
    return bytes.size() <= 16 * 1024 * 1024 && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QJsonDocument readJson(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) return {};
    return QJsonDocument::fromJson(file.readAll());
}

struct Endpoint
{
    QString key, name, slot;
    bool isDefault{}, target{};
};

struct ManagerSnapshot
{
    QVector<Endpoint> devices;
    QString status;
    bool ready{};
};

ManagerSnapshot readManager(const QString& path)
{
    ManagerSnapshot state;
    if (!FindWindowW(L"personalAPO.Manager.Window", nullptr)) return state;
    QByteArray bytes;
#ifdef Q_OS_WIN
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    HANDLE file = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return state;
    LARGE_INTEGER size{};
    DWORD count{};
    bool read = false;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 1024 * 1024)
    {
        bytes.resize(static_cast<qsizetype>(size.QuadPart));
        read = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) &&
            count == static_cast<DWORD>(bytes.size());
    }
    CloseHandle(file);
    if (!read) return state;
#else
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return state;
    bytes = file.readAll();
#endif
    QStringDecoder decode(QStringDecoder::Utf16LE);
    const auto lines = QString(decode(bytes)).split(u'\n');
    if (lines.isEmpty() || lines.first() != "personalAPO-status-v1" || decode.hasError()) return state;
    for (const auto& line : lines)
    {
        const auto fields = line.split(u'\t');
        if (fields.size() == 7 && fields[0] == "D" && (fields[1] == "O" || fields[1] == "I"))
            state.devices.push_back({fields[1] + ':' + fields[2], fields[3], fields[4],
                fields[5] == "1", fields[6] == "1"});
        else if (line.startsWith("S\t")) state.status += line.mid(2) + '\n';
    }
    state.ready = true;
    return state;
}

class DragHandle : public QLabel
{
public:
    DragHandle(int row, QWidget* source) : QLabel(source), row_(row), source_(source)
    {
        setFixedSize(24, 24);
        setAlignment(Qt::AlignCenter);
        setCursor(Qt::OpenHandCursor);
        setToolTip(u"끌어서 처리 순서 변경"_s);
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        ui::glyph(ui::Glyph::grip).paint(&painter, rect().adjusted(3, 3, -3, -3));
    }
    void mousePressEvent(QMouseEvent* event) override { start_ = event->position().toPoint(); }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!(event->buttons() & Qt::LeftButton) ||
            (event->position().toPoint() - start_).manhattanLength() < QApplication::startDragDistance()) return;
        QDrag drag(source_);
        auto* mime = new QMimeData;
        mime->setData("application/x-personalapo-row", QByteArray::number(row_));
        drag.setMimeData(mime);
        drag.exec(Qt::MoveAction);
    }
private:
    int row_;
    QWidget* source_;
    QPoint start_;
};

class NodePanel : public QWidget
{
public:
    NodePanel() { setAcceptDrops(true); }
    std::function<void(int, int)> moved;
protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->source() == this && event->mimeData()->hasFormat("application/x-personalapo-row"))
            event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override
    {
        if (event->source() != this) return;
        const auto from = event->mimeData()->data("application/x-personalapo-row").toInt();
        int to = 0;
        while (to < layout()->count() - 1 &&
            event->position().y() > layout()->itemAt(to)->geometry().center().y()) ++to;
        if (moved) moved(from, to);
        event->acceptProposedAction();
    }
};

QLabel* heading(const QString& text)
{
    auto* label = new QLabel(text);
    label->setProperty("heading", true);
    return label;
}

void clearLayout(QLayout* layout)
{
    while (auto* item = layout->takeAt(0))
    {
        if (auto* widget = item->widget())
        {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
}

QDoubleSpinBox* number(double lo, double hi, double value, const QString& suffix = {})
{
    auto* spin = new QDoubleSpinBox;
    spin->setRange(lo, hi);
    spin->setValue(value);
    spin->setSuffix(suffix);
    return spin;
}

QString clipName(const QString& name)
{
    return name.left(150);
}

class Window : public QMainWindow
{
public:
    Window(const QString& directory, const QString& snapshot)
        : documentPath_(directory + "/ui-drafts.json"), snapshotPath_(snapshot)
    {
        auto initial = readJson(documentPath_);
        writable_ = !QFile::exists(documentPath_) || (initial.isObject() && initial.object().value("version").toInt() == 1);
        data_ = initial.object();
        setWindowTitle("personalAPO");
        resize(1140, 780);
        setMinimumSize(730, 500);

        auto* central = new QWidget;
        auto* body = new QVBoxLayout(central);
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(0);
        auto* header = new QWidget;
        header->setObjectName("surface");
        auto* nav = new QHBoxLayout(header);
        nav->setContentsMargins(18, 0, 18, 0);
        nav->setSpacing(26);
        nav->addWidget(heading("personalAPO"));
        pages_ = new QStackedWidget;
        auto* tabs = new QTabBar;
        tabs->setAccessibleName(u"페이지 이동"_s);
        tabs->setDrawBase(false);
        tabs->setFocusPolicy(Qt::StrongFocus);
        tabs->setExpanding(false);
        for (const auto& title : {u"장치 설정"_s, u"프리셋"_s, u"환경 설정"_s}) tabs->addTab(title);
        nav->addWidget(tabs);
        nav->addStretch();
        body->addWidget(header);
        body->addWidget(pages_, 1);
        connect(tabs, &QTabBar::currentChanged, pages_, &QStackedWidget::setCurrentIndex);
        connect(pages_, &QStackedWidget::currentChanged, tabs, &QTabBar::setCurrentIndex);

        createDevicesPage();
        createPresetPage();
        createSettingsPage();
        setCentralWidget(central);
        statusBar()->setSizeGripEnabled(false);
        dark_ = data_.value("theme").toString() == "Dark";
        theme_->setCurrentIndex(dark_ ? 1 : 0);
        ui::applyTheme(*this, dark_);
        watcher_.addPath(QFileInfo(snapshotPath_).absolutePath());
        if (QFile::exists(snapshotPath_)) watcher_.addPath(snapshotPath_);
        const auto onSnapshot = [this] {
            if (QApplication::activeModalWidget()) pendingRefresh_ = true;
            else refreshDevices();
        };
        connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, onSnapshot);
        connect(&watcher_, &QFileSystemWatcher::fileChanged, this, onSnapshot);
        connect(qApp, &QApplication::focusChanged, this, [this] {
            if (pendingRefresh_)
                QTimer::singleShot(0, this, [this] {
                    if (pendingRefresh_ && !QApplication::activeModalWidget()) refreshDevices();
                });
        });
        refreshDevices();
        rebuildPresets();
        if (!writable_) QMessageBox::warning(this, "personalAPO", u"초안 저장 파일을 읽을 수 없어 덮어쓰기를 차단했습니다."_s);
    }

    void activate(const QString& request)
    {
        if (QApplication::activeModalWidget()) return;
        if (request == "--settings") pages_->setCurrentIndex(2);
        else if (request.startsWith("O:") || request.startsWith("I:"))
        {
            pages_->setCurrentIndex(0);
            preferred_ = request;
            refreshDevices();
        }
        showNormal();
        raise();
        activateWindow();
    }

private:
    void save()
    {
        data_["version"] = 1;
        if (!writable_ || !writeJson(documentPath_, data_))
            QMessageBox::warning(this, "personalAPO", u"초안 저장에 실패했습니다."_s);
    }

    void createDevicesPage()
    {
        auto* page = new QWidget;
        auto* layout = new QHBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* sidebar = new QScrollArea;
        sidebar->setObjectName("sidebar");
        sidebar->setWidgetResizable(true);
        sidebar->setMinimumWidth(215);
        sidebar->setMaximumWidth(285);
        sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* side = new QWidget;
        auto* lists = new QVBoxLayout(side);
        lists->setContentsMargins(10, 14, 10, 14);
        lists->setSpacing(8);
        outputs_ = new QListWidget;
        inputs_ = new QListWidget;
        for (auto* list : {outputs_, inputs_})
        {
            list->setObjectName("devices");
            list->setIconSize(QSize(18, 18));
            list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        lists->addWidget(heading(u"출력 장치"_s));
        lists->addWidget(outputs_);
        lists->addSpacing(6);
        lists->addWidget(heading(u"입력 장치"_s));
        lists->addWidget(inputs_);
        lists->addStretch();
        sidebar->setWidget(side);
        layout->addWidget(sidebar, 1);

        auto* right = new QScrollArea;
        right->setWidgetResizable(true);
        auto* content = new QWidget;
        details_ = new QVBoxLayout(content);
        details_->setContentsMargins(18, 14, 18, 14);
        title_ = heading({});
        registration_ = new QLabel;
        title_->setTextFormat(Qt::PlainText);
        registration_->setTextFormat(Qt::PlainText);
        registration_->setWordWrap(true);
        details_->addWidget(title_);
        details_->addWidget(registration_);
        detailControls_ = new QWidget;
        auto* controls = new QVBoxLayout(detailControls_);
        controls->setContentsMargins(0,0,0,0);
        auto* actions = new QHBoxLayout;
        auto* active = new QCheckBox(u"음향 처리 활성화 (준비 중)"_s);
        active->setEnabled(false);
        actions->addWidget(active);
        for (const auto& action : {u"APO 설치"_s, u"APO 제거"_s})
        {
            auto* button = new QPushButton(action);
            button->setEnabled(false);
            actions->addWidget(button);
        }
        actions->addStretch();
        controls->addLayout(actions);

        auto* presetRow = new QHBoxLayout;
        devicePresets_ = new QComboBox;
        presetRow->addWidget(new QLabel(u"장치 프리셋"_s));
        presetRow->addWidget(devicePresets_, 1);
        auto* load = new QPushButton(u"불러오기"_s);
        auto* store = new QPushButton(u"프리셋으로 저장"_s);
        presetRow->addWidget(load);
        presetRow->addWidget(store);
        controls->addLayout(presetRow);
        connect(load, &QPushButton::clicked, this, [this] { loadPreset(devicePresets_->currentText()); });
        connect(store, &QPushButton::clicked, this, [this] { createPreset(nodes_); });

        auto* tabs = new QTabWidget;
        auto* general = new QWidget;
        auto* editor = new QVBoxLayout(general);
        auto* toolbar = new QHBoxLayout;
        auto* add = new QToolButton;
        add->setText(u"+ 노드 추가"_s);
        add->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(add);
        for (int i = 0; i < kinds.size(); ++i)
            menu->addAction(kinds[i], this, [this, i] {
                auto next = nodes_;
                next.append(QJsonObject{{"kind", i}, {"name", kinds[i]}, {"enabled", true}});
                change(next);
            });
        add->setMenu(menu);
        toolbar->addWidget(add);
        tool(toolbar, u"붙여넣기"_s, [this] { pasteNode(); });
        tool(toolbar, u"실행 취소"_s, [this] { step(undo_, redo_); });
        tool(toolbar, u"다시 실행"_s, [this] { step(redo_, undo_); });
        tool(toolbar, u"APO 텍스트 가져오기"_s, [this] { importApo(); });
        toolbar->addStretch();
        editor->addLayout(toolbar);
        auto* note = new QLabel(u"초안 편집 · 실제 오디오에 적용되지 않음"_s);
        editor->addWidget(note);
        nodePanel_ = new NodePanel;
        auto* nodeStack = new QVBoxLayout(nodePanel_);
        nodeStack->setContentsMargins(0, 0, 0, 0);
        nodeStack->setSpacing(8);
        nodePanel_->moved = [this](int from, int to) { moveNode(from, to); };
        editor->addWidget(nodePanel_, 1);
        tabs->addTab(general, u"전체"_s);
        auto* apps = new QWidget;
        auto* appLayout = new QVBoxLayout(apps);
        auto* appNote = new QLabel(u"앱별 설정은 초안입니다. 앱 감지와 독립 음향 처리는 기술 검증 중입니다."_s);
        appNote->setWordWrap(true);
        appLayout->addWidget(appNote);
        appList_ = new QListWidget;
        appLayout->addWidget(appList_);
        auto* appActions = new QHBoxLayout;
        tool(appActions, u"프로그램 추가 및 프리셋 지정"_s, [this] { assignApp(); });
        tool(appActions, u"선택 프로그램 제거"_s, [this] {
            if (!appList_->currentItem()) return;
            auto apps = draft().value("apps").toObject();
            apps.remove(appList_->currentItem()->data(Qt::UserRole).toString());
            updateDraft("apps", apps);
            rebuildApps();
        });
        appActions->addStretch();
        appLayout->addLayout(appActions);
        tabs->addTab(apps, u"앱별 설정 · 실험적"_s);
        controls->addWidget(tabs, 1);
        details_->addWidget(detailControls_, 1);
        right->setWidget(content);
        layout->addWidget(right, 3);
        pages_->addWidget(page);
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

    template<class F>
    void tool(QHBoxLayout* layout, const QString& title, F clicked)
    {
        auto* button = new QPushButton(title);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, clicked);
    }

    void refreshDevices()
    {
        pendingRefresh_ = false;
        if (!watcher_.files().contains(snapshotPath_) && QFile::exists(snapshotPath_))
            watcher_.addPath(snapshotPath_);
        snapshot_ = readManager(snapshotPath_);
        const QSignalBlocker outputBlock(outputs_), inputBlock(inputs_);
        outputs_->clear();
        inputs_->clear();
        QListWidgetItem* choice = nullptr;
        QListWidgetItem* first = nullptr;
        for (const auto& device : snapshot_.devices)
        {
            auto* item = new QListWidgetItem(device.name + (device.isDefault ? u" · 기본"_s : QString{}),
                device.key.startsWith("O:") ? outputs_ : inputs_);
            item->setIcon(ui::glyph(device.key.startsWith("O:") ? ui::Glyph::speaker : ui::Glyph::mic));
            item->setData(Qt::UserRole, device.key);
            item->setToolTip(device.key.mid(2));
            if (!first) first = item;
            if (device.key == preferred_) choice = item;
        }
        for (auto* list : {outputs_, inputs_})
        {
            int height = 2 * list->frameWidth();
            for (int row = 0; row < list->count(); ++row) height += list->sizeHintForRow(row);
            list->setFixedHeight(height);
            list->setVisible(list->count() != 0);
        }
        if (!choice) choice = first;
        if (choice) choice->listWidget()->setCurrentItem(choice);
        select(choice ? choice->data(Qt::UserRole).toString() : QString{});
        diagnostics_->setPlainText(snapshot_.ready ? snapshot_.status : u"Manager 상태를 받을 수 없습니다."_s);
        statusBar()->showMessage(snapshot_.ready ? u"Manager 상태 수신 · 초안 편집 · 실제 DSP 작동 미검증"_s
            : u"Manager 상태 없음 · 프리셋과 환경 설정 사용 가능"_s);
    }

    void select(const QString& key)
    {
        const bool changed = key_ != key;
        key_ = key;
        detailControls_->setVisible(!key.isEmpty());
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
                    title_->setText(device.name);
                    registration_->setText(u"APO 슬롯: %1  ·  자동 복구 적용 대상: %2 (트레이에서 설정)"_s
                        .arg(device.slot, device.target ? u"지정됨"_s : u"지정되지 않음"_s));
                    break;
                }
        }
        if (changed)
        {
            nodes_ = draft().value("nodes").toArray();
            undo_.clear();
            redo_.clear();
            rebuildNodes();
            rebuildApps();
            rebuildDevicePresets();
        }
    }

    QJsonObject draft() const { return data_.value("devices").toObject().value(key_).toObject(); }
    void updateDraft(const QString& field, const QJsonValue& value)
    {
        if (key_.isEmpty()) return;
        auto devices = data_.value("devices").toObject();
        auto entry = draft();
        entry[field] = value;
        devices[key_] = entry;
        data_["devices"] = devices;
        save();
    }

    void change(const QJsonArray& next)
    {
        if (key_.isEmpty() || next == nodes_) return;
        if (undo_.size() == 50) undo_.removeFirst();
        undo_.append(nodes_);
        redo_.clear();
        nodes_ = next;
        updateDraft("nodes", nodes_);
        rebuildNodes();
    }

    void step(QList<QJsonArray>& from, QList<QJsonArray>& to)
    {
        if (key_.isEmpty() || from.isEmpty()) return;
        to.append(nodes_);
        nodes_ = from.takeLast();
        updateDraft("nodes", nodes_);
        rebuildNodes();
    }

    void replace(int index, const QJsonObject& node)
    {
        auto next = nodes_;
        next.replace(index, node);
        change(next);
    }

    void moveNode(int from, int insertion)
    {
        if (from < 0 || from >= nodes_.size() || insertion < 0 || insertion > nodes_.size()) return;
        auto next = nodes_;
        const auto node = next.takeAt(from);
        next.insert(insertion > from ? insertion - 1 : insertion, node);
        change(next);
    }

    void pasteNode()
    {
        const auto* mime = QApplication::clipboard()->mimeData();
        const auto doc = QJsonDocument::fromJson(mime->data("application/x-personalapo-node"));
        if (!doc.isObject() || !doc.object().contains("kind")) return;
        auto next = nodes_;
        next.append(doc.object());
        change(next);
    }

    void importApo()
    {
        const auto path = QFileDialog::getOpenFileName(this, u"APO 설정 복사본 가져오기"_s, {}, "APO (*.txt);;*");
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024)
        {
            QMessageBox::warning(this, "personalAPO", u"설정을 열 수 없습니다. (최대 2 MiB)"_s);
            return;
        }
        const auto bytes = file.readAll();
        auto next = nodes_;
        next.append(QJsonObject{{"kind", 11}, {"name", QFileInfo(path).fileName()}, {"enabled", true},
            {"sourcePath", path}, {"sourceBytes", QString::fromLatin1(bytes.toBase64())},
            {"text", QString::fromUtf8(bytes)}});
        change(next);
    }

    void rebuildNodes()
    {
        auto* panel = static_cast<QVBoxLayout*>(nodePanel_->layout());
        clearLayout(panel);
        for (int i = 0; i < nodes_.size(); ++i)
        {
            const auto node = nodes_[i].toObject();
            const int kind = node.value("kind").toInt(11);
            auto* card = new QWidget;
            card->setObjectName("node");
            auto* outer = new QVBoxLayout(card);
            outer->setContentsMargins(8, 6, 8, 6);
            auto* header = new QHBoxLayout;
            auto* handle = new DragHandle(i, nodePanel_);
            header->addWidget(handle);
            auto* enabled = new QCheckBox;
            enabled->setProperty("nodeControl", true);
            enabled->setChecked(node.value("enabled").toBool(true));
            enabled->setAccessibleName(u"노드 활성 상태"_s);
            header->addWidget(enabled);
            const auto title = node.value("name").toString(kinds.value(kind, kinds.last()));
            auto* name = new QLabel(title);
            name->setTextFormat(Qt::PlainText);
            header->addWidget(name);
            QString summary = node.value("text").toString().section(u'\n', 0, 0).left(55);
            if (kind == 0) summary = QString::number(node.value("gain").toDouble(), 'f', 1) + " dB";
            if (kind == 1) summary = u"필터 %1개"_s.arg(node.value("filters").toArray().size());
            auto* value = new QLabel(summary);
            value->setTextFormat(Qt::PlainText);
            value->setProperty("muted", true);
            header->addWidget(value);
            header->addStretch();
            auto* fold = new QToolButton;
            const bool expanded = node.value("expanded").toBool();
            fold->setProperty("nodeControl", true);
            fold->setIcon(ui::glyph(expanded ? ui::Glyph::collapse : ui::Glyph::expand));
            fold->setFocusPolicy(Qt::StrongFocus);
            fold->setAccessibleName(expanded ? u"접기"_s : u"펼치기"_s);
            header->addWidget(fold);
            auto* more = new QToolButton;
            more->setProperty("nodeControl", true);
            more->setIcon(ui::glyph(ui::Glyph::more));
            more->setFocusPolicy(Qt::StrongFocus);
            more->setAccessibleName(u"노드 메뉴"_s);
            more->setPopupMode(QToolButton::InstantPopup);
            auto* menu = new QMenu(more);
            more->setMenu(menu);
            header->addWidget(more);
            outer->addLayout(header);
            connect(fold, &QToolButton::clicked, this, [this, i, node, expanded]() mutable {
                auto updated = node;
                updated["expanded"] = !expanded;
                nodes_.replace(i, updated);
                updateDraft("nodes", nodes_);
                rebuildNodes();
            });
            connect(enabled, &QCheckBox::toggled, this, [this, i, node](bool checked) {
                auto updated = node;
                updated["enabled"] = checked;
                replace(i, updated);
            });
            menu->addAction(u"이름 변경"_s, this, [this, i, node, title] {
                bool ok = false;
                const auto name = QInputDialog::getText(this, u"이름 변경"_s, u"노드 이름"_s, QLineEdit::Normal, title, &ok);
                if (!ok || name.trimmed().isEmpty()) return;
                auto updated = node;
                updated["name"] = clipName(name);
                replace(i, updated);
            });
            menu->addAction(u"복제"_s, this, [this, i, node] {
                auto next = nodes_;
                next.insert(i + 1, node);
                change(next);
            });
            menu->addAction(u"복사"_s, this, [node] {
                auto* mime = new QMimeData;
                mime->setData("application/x-personalapo-node", QJsonDocument(node).toJson());
                QApplication::clipboard()->setMimeData(mime);
            });
            menu->addAction(u"위로 이동"_s, this, [this, i] { moveNode(i, i - 1); });
            menu->addAction(u"아래로 이동"_s, this, [this, i] { moveNode(i, i + 2); });
            menu->addAction(u"삭제"_s, this, [this, i] {
                auto next = nodes_;
                next.removeAt(i);
                change(next);
            });
            if (expanded) nodeDetails(outer, i, kind, node);
            panel->addWidget(card);
        }
        panel->addStretch();
    }

    void nodeDetails(QVBoxLayout* layout, int index, int kind, const QJsonObject& node)
    {
        if (kind == 0)
        {
            auto* gain = number(-100, 30, node.value("gain").toDouble(), " dB");
            layout->addWidget(gain);
            connect(gain, &QDoubleSpinBox::editingFinished, this, [this, index, gain, node] {
                auto updated = node;
                updated["gain"] = gain->value();
                replace(index, updated);
            });
        }
        else if (kind == 1)
        {
            const auto filters = node.value("filters").toArray();
            auto* plot = new ResponsePlot(node.value("enabled").toBool(true) ? filters : QJsonArray{}, nodePanel_);
            plot->pointMoved = [this, index, node, filters](int row, double hz, double gain) {
                auto next = filters;
                auto filter = next.at(row).toObject();
                filter["hz"] = hz;
                filter["gain"] = gain;
                next.replace(row, filter);
                auto updated = node;
                updated["filters"] = next;
                replace(index, updated);
            };
            layout->addWidget(plot);
            auto* table = new QTreeWidget;
            table->setRootIsDecorated(false);
            table->setHeaderLabels({u"상태"_s, u"유형"_s, "Hz", "dB", "Q"});
            table->setMinimumHeight(96);
            table->setMaximumHeight(185);
            const QStringList types{u"로우패스"_s, u"하이패스"_s, u"밴드패스"_s, u"노치"_s,
                u"올패스"_s, u"피킹"_s, u"로우셸프"_s, u"하이셸프"_s};
            for (const auto& val : filters)
            {
                const auto filter = val.toObject();
                new QTreeWidgetItem(table, {filter.value("enabled").toBool(true) ? u"켜짐"_s : u"꺼짐"_s,
                    types.value(filter.value("type").toInt(5)), QString::number(filter.value("hz").toDouble(1000)),
                    QString::number(filter.value("gain").toDouble()), QString::number(filter.value("q").toDouble(1))});
            }
            layout->addWidget(table);
            auto* buttons = new QHBoxLayout;
            tool(buttons, u"필터 추가"_s, [this, index, node, types] { editFilter(index, node, -1, types); });
            tool(buttons, u"선택 필터 편집"_s, [this, index, node, table, types] {
                const int row = table->indexOfTopLevelItem(table->currentItem());
                if (row >= 0) editFilter(index, node, row, types);
            });
            tool(buttons, u"선택 필터 삭제"_s, [this, index, node, filters, table] {
                const int row = table->indexOfTopLevelItem(table->currentItem());
                if (row < 0) return;
                auto next = filters;
                next.removeAt(row);
                auto updated = node;
                updated["filters"] = next;
                replace(index, updated);
            });
            buttons->addStretch();
            layout->addLayout(buttons);
        }
        else
        {
            auto* edit = new QPushButton(kind >= 10 ? u"텍스트 편집"_s : u"APO 명령어 텍스트 편집 (초안)"_s);
            layout->addWidget(edit);
            connect(edit, &QPushButton::clicked, this, [this, index, node] {
                bool ok = false;
                const auto command = QInputDialog::getMultiLineText(this, u"APO 텍스트"_s, u"명령어 또는 주석"_s,
                    node.value("text").toString(), &ok);
                if (!ok) return;
                auto updated = node;
                updated["text"] = command;
                replace(index, updated);
            });
        }
    }

    void editFilter(int index, const QJsonObject& node, int row, const QStringList& types)
    {
        auto filters = node.value("filters").toArray();
        const auto old = row >= 0 ? filters.at(row).toObject() : QJsonObject{};
        QDialog editor(this);
        editor.setWindowTitle(u"파라메트릭 EQ 필터"_s);
        QFormLayout fields(&editor);
        auto* enabled = new QCheckBox;
        enabled->setChecked(old.value("enabled").toBool(true));
        auto* type = new QComboBox;
        type->addItems(types);
        type->setCurrentIndex(old.value("type").toInt(5));
        auto* hz = number(20, 20000, old.value("hz").toDouble(1000), " Hz");
        auto* gain = number(-24, 24, old.value("gain").toDouble(), " dB");
        auto* q = number(0.1, 30, old.value("q").toDouble(1));
        fields.addRow(u"활성 상태"_s, enabled);
        fields.addRow(u"유형"_s, type);
        fields.addRow(u"주파수"_s, hz);
        fields.addRow(u"게인"_s, gain);
        fields.addRow("Q", q);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        fields.addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &editor, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &editor, &QDialog::reject);
        if (editor.exec() != QDialog::Accepted) return;
        const QJsonObject filter{{"enabled", enabled->isChecked()}, {"type", type->currentIndex()},
            {"hz", hz->value()}, {"gain", gain->value()}, {"q", q->value()}};
        if (row < 0) filters.append(filter);
        else filters.replace(row, filter);
        auto updated = node;
        updated["filters"] = filters;
        replace(index, updated);
    }

    QJsonObject presets() const { return data_.value("presets").toObject(); }
    void rebuildDevicePresets()
    {
        const auto selected = draft().value("preset").toString();
        devicePresets_->clear();
        devicePresets_->addItems(presets().keys());
        if (!selected.isEmpty()) devicePresets_->setCurrentText(selected);
    }

    void rebuildPresets()
    {
        presetList_->clear();
        const auto all = presets();
        for (auto it = all.begin(); it != all.end(); ++it)
        {
            auto* item = new QListWidgetItem((it.value().toObject().value("favorite").toBool() ? u"☆  "_s : QString{}) + it.key(), presetList_);
            item->setData(Qt::UserRole, it.key());
        }
        rebuildDevicePresets();
        rebuildApps();
    }

    QString currentPreset() const
    {
        return presetList_->currentItem() ? presetList_->currentItem()->data(Qt::UserRole).toString() : QString{};
    }

    void storePresets(const QJsonObject& all)
    {
        data_["presets"] = all;
        save();
        rebuildPresets();
    }

    QString newPresetName(const QString& initial = {})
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

    void createPreset(const QJsonArray& nodes)
    {
        const auto name = newPresetName();
        if (name.isEmpty()) return;
        auto all = presets();
        all[name] = QJsonObject{{"nodes", nodes}, {"favorite", false}};
        if (!key_.isEmpty() && pages_->currentIndex() == 0)
        {
            auto devices = data_.value("devices").toObject();
            auto entry = draft();
            entry["preset"] = name;
            devices[key_] = entry;
            data_["devices"] = devices;
        }
        storePresets(all);
    }

    void loadPreset(const QString& name)
    {
        if (key_.isEmpty() || name.isEmpty() || !presets().contains(name)) return;
        change(presets().value(name).toObject().value("nodes").toArray());
        updateDraft("preset", name);
    }

    void updatePresetReferences(const QString& old, const QString& replacement)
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
    }

    void createPresetPage()
    {
        auto* page = new QWidget;
        auto* layout = new QVBoxLayout(page);
        layout->addWidget(heading(u"프리셋"_s));
        auto* description = new QLabel(u"노드 전체를 저장한 초안을 장치 간에 공유합니다."_s);
        layout->addWidget(description);
        presetList_ = new QListWidget;
        layout->addWidget(presetList_);
        auto* tools = new QHBoxLayout;
        tool(tools, u"새 프리셋"_s, [this] { createPreset({}); });
        tool(tools, u"선택한 장치로 불러오기"_s, [this] { loadPreset(currentPreset()); });
        tool(tools, u"이름 변경"_s, [this] {
            const auto old = currentPreset();
            if (old.isEmpty()) return;
            const auto next = newPresetName(old);
            if (next.isEmpty()) return;
            auto all = presets();
            all[next] = all.take(old);
            updatePresetReferences(old, next);
            storePresets(all);
        });
        tool(tools, u"복제"_s, [this] {
            const auto old = currentPreset();
            if (old.isEmpty()) return;
            const auto name = newPresetName(old + u" 복사본"_s);
            if (name.isEmpty()) return;
            auto all = presets();
            all[name] = all.value(old);
            storePresets(all);
        });
        tool(tools, u"즐겨찾기"_s, [this] {
            const auto name = currentPreset();
            if (name.isEmpty()) return;
            auto all = presets();
            auto preset = all.value(name).toObject();
            preset["favorite"] = !preset.value("favorite").toBool();
            all[name] = preset;
            storePresets(all);
        });
        tool(tools, u"삭제"_s, [this] {
            const auto name = currentPreset();
            if (name.isEmpty() || QMessageBox::question(this, "personalAPO", u"선택한 프리셋을 삭제할까요?"_s) != QMessageBox::Yes)
                return;
            auto all = presets();
            all.remove(name);
            updatePresetReferences(name, {});
            storePresets(all);
        });
        layout->addLayout(tools);
        auto* transfer = new QHBoxLayout;
        tool(transfer, u"가져오기"_s, [this] {
            const auto path = QFileDialog::getOpenFileName(this, u"프리셋 가져오기"_s, {}, "personalAPO (*.json)");
            if (path.isEmpty()) return;
            const auto incoming = readJson(path).object();
            if (incoming.value("version").toInt() != 1 || !incoming.value("preset").toObject().value("nodes").isArray())
            {
                QMessageBox::warning(this, "personalAPO", u"지원하지 않는 프리셋 파일입니다."_s);
                return;
            }
            const auto name = newPresetName(incoming.value("name").toString());
            if (name.isEmpty()) return;
            auto all = presets();
            all[name] = incoming.value("preset");
            storePresets(all);
        });
        tool(transfer, u"내보내기"_s, [this] {
            const auto name = currentPreset();
            if (name.isEmpty()) return;
            const auto path = QFileDialog::getSaveFileName(this, u"프리셋 내보내기"_s, {}, "personalAPO (*.json)");
            if (!path.isEmpty() && !writeJson(path, {{"version", 1}, {"name", name}, {"preset", presets().value(name)}}))
                QMessageBox::warning(this, "personalAPO", u"프리셋을 내보내지 못했습니다."_s);
        });
        transfer->addStretch();
        layout->addLayout(transfer);
        pages_->addWidget(page);
    }

    void rebuildApps()
    {
        appList_->clear();
        const auto apps = draft().value("apps").toObject();
        for (auto it = apps.begin(); it != apps.end(); ++it)
        {
            const auto path = it.key();
            const auto preset = it.value().toString();
            auto* item = new QListWidgetItem(QFileInfo(path).fileName() + u" · "_s +
                (preset.isEmpty() ? u"기본 프리셋"_s : preset), appList_);
            item->setData(Qt::UserRole, path);
            item->setToolTip(path);
        }
    }

    void assignApp()
    {
        const auto path = QFileDialog::getOpenFileName(this, u"앱별 초안에 등록할 프로그램"_s, {}, "Windows (*.exe)");
        if (path.isEmpty()) return;
        auto choices = presets().keys();
        choices.prepend(u"(기본 프리셋)"_s);
        bool ok = false;
        const auto name = QInputDialog::getItem(this, "personalAPO", u"앱 프리셋"_s, choices, 0, false, &ok);
        if (!ok) return;
        auto apps = draft().value("apps").toObject();
        apps[QDir::cleanPath(path).toCaseFolded()] = name == choices.first() ? QString{} : name;
        updateDraft("apps", apps);
        rebuildApps();
    }

    void createSettingsPage()
    {
        auto* area = new QScrollArea;
        area->setWidgetResizable(true);
        auto* page = new QWidget;
        auto* layout = new QVBoxLayout(page);
        layout->addWidget(heading(u"환경 설정"_s));
        auto* options = new QFormLayout;
        theme_ = new QComboBox;
        theme_->addItems({"Light", "Dark"});
        options->addRow(u"테마"_s, theme_);
        for (const auto& label : {u"Windows 시작 시 Manager 실행"_s, u"창 닫기 시 트레이 동작 변경"_s, u"복구 알림 설정"_s})
        {
            auto* control = new QCheckBox(u"준비 중"_s);
            control->setEnabled(false);
            options->addRow(label, control);
        }
        options->addRow(u"자동 복구"_s, new QLabel(u"트레이의 자동 복구 검증 (Dry-run)에서 설정"_s));
        auto* path = new QLabel(QDir::toNativeSeparators(documentPath_));
        path->setWordWrap(true);
        path->setTextInteractionFlags(Qt::TextSelectableByMouse);
        options->addRow(u"초안 저장 경로"_s, path);
        options->addRow(u"버전"_s, new QLabel(u"Phase 4-2 · Equalizer APO 기반 1.4.2"_s));
        auto* backup = new QPushButton(u"준비 중"_s);
        backup->setEnabled(false);
        options->addRow(u"APO 설정 백업 및 복원"_s, backup);
        layout->addLayout(options);
        auto* toggle = new QToolButton;
        toggle->setText(u"Manager 진단"_s);
        toggle->setCheckable(true);
        toggle->setFocusPolicy(Qt::StrongFocus);
        toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        toggle->setIcon(ui::glyph(ui::Glyph::expand));
        layout->addWidget(toggle, 0, Qt::AlignLeft);
        auto* diagnosticPanel = new QWidget;
        auto* diagnosticLayout = new QVBoxLayout(diagnosticPanel);
        diagnosticLayout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(diagnosticPanel);
        diagnosticPanel->hide();
        layout->addStretch();
        connect(toggle, &QToolButton::toggled, diagnosticPanel, [toggle, diagnosticPanel](bool shown) {
            diagnosticPanel->setVisible(shown);
            toggle->setIcon(ui::glyph(shown ? ui::Glyph::collapse : ui::Glyph::expand));
        });
        diagnostics_ = new QPlainTextEdit;
        diagnostics_->setReadOnly(true);
        diagnostics_->setMinimumHeight(210);
        diagnosticLayout->addWidget(diagnostics_);
        auto* actions = new QHBoxLayout;
        tool(actions, u"상태 다시 읽기"_s, [this] { refreshDevices(); });
        tool(actions, u"진단 정보 복사"_s, [this] { QApplication::clipboard()->setText(diagnostics_->toPlainText()); });
        actions->addStretch();
        diagnosticLayout->addLayout(actions);
        area->setWidget(page);
        pages_->addWidget(area);
        connect(theme_, &QComboBox::activated, this, [this](int index) {
            dark_ = index == 1;
            data_["theme"] = dark_ ? "Dark" : "Light";
            ui::applyTheme(*this, dark_);
            save();
        });
    }

    QJsonObject data_;
    QString documentPath_, snapshotPath_, preferred_, key_;
    ManagerSnapshot snapshot_;
    QFileSystemWatcher watcher_;
    QJsonArray nodes_;
    QList<QJsonArray> undo_, redo_;
    bool dark_{}, writable_{}, pendingRefresh_{};
    QStackedWidget* pages_{};
    QListWidget *outputs_{}, *inputs_{}, *presetList_{}, *appList_{};
    QLabel *title_{}, *registration_{};
    QWidget* detailControls_{};
    QVBoxLayout* details_{};
    NodePanel* nodePanel_{};
    QComboBox *devicePresets_{}, *theme_{};
    QPlainTextEdit* diagnostics_{};
};
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    ui::setSystemFont();
    app.setWindowIcon(QIcon(":/theme/app.png"));
    const auto directory = dataDirectory();
    if (directory.startsWith('/') || !QDir().mkpath(directory + "/Manager")) return 1;
    DWORD session{};
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const auto instance = QString("personalAPO.ui.%1.%2").arg(session).arg(qHash(directory));
    const auto request = app.arguments().value(1);
    QLockFile lock(directory + "/ui.lock");
    if (!lock.tryLock())
    {
        QLocalSocket socket;
        socket.connectToServer(instance);
        if (!socket.waitForConnected(600)) return 1;
        socket.write((request + '\n').toUtf8());
        socket.flush();
        socket.waitForBytesWritten(600);
        return 0;
    }

    Window window(directory, directory + "/Manager/status-" + QString::number(session) + ".txt");
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(instance)) return 1;
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
        while (auto* socket = server.nextPendingConnection())
        {
            auto process = [socket, &window] {
                if (socket->bytesAvailable() > 8192) socket->abort();
                else if (socket->canReadLine())
                {
                    window.activate(QString::fromUtf8(socket->readLine()).trimmed());
                    socket->disconnectFromServer();
                }
            };
            QObject::connect(socket, &QLocalSocket::readyRead, &window, process);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(1000, socket, [socket] { socket->abort(); });
            process();
        }
    });
    window.activate(request);
    return app.exec();
}
