#include "ResponsePlot.h"
#include "ApoConfig.h"
#include "Theme.h"
#include "Programs.h"
#include "NodeHelp.h"
#include "InlineEditor.h"
#include "ConfigImport.h"
#include "TrustedVst.h"
#include "HelpButton.h"
#include "Manager/UiMessage.h"

#include <QApplication>
#include <QAbstractSpinBox>
#include <QTextEdit>
#include <QTextDocument>
#include <QTextBrowser>
#include <QUrl>
#include <QtMath>
#include <QWindow>
#include <QUuid>
#include <QPropertyAnimation>
#include <QGraphicsOpacityEffect>
#include <QKeyEvent>
#include <QScreen>
#include <QFutureWatcher>
#include <QPromise>
#include <QThreadPool>
#include <QRegularExpression>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCloseEvent>
#include <QSettings>
#include <QSet>
#include <QHash>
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
#include <QCursor>
#include <cmath>
#include <QPointer>
#include <QStringEncoder>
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
#include <QProcess>
#include <QScrollBar>
#include <QSaveFile>
#include <QScrollArea>
#include <QTableWidget>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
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
#ifdef Q_OS_WIN
#include <shellapi.h>
#include <QWinEventNotifier>
#endif
#include <functional>
#include <optional>
#include <utility>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
const QStringList kinds{u"Preamp"_s, u"Parametric EQ"_s, u"Graphic EQ"_s, u"Filter"_s,
    u"채널 선택"_s, u"채널 복사 및 믹싱"_s, u"Delay"_s, u"임펄스 응답 (컨볼루션)"_s, u"VST 플러그인"_s,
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
    QString guid{};
    bool operator==(const Endpoint& other) const
    {
        return key == other.key && name == other.name && slot == other.slot && guid == other.guid &&
            isDefault == other.isDefault && target == other.target;
    }
};

struct ManagerSnapshot
{
    QVector<Endpoint> devices;
    QString status;
    bool ready{};
    bool registrationReady{};
    bool deviceReadIncomplete{};
};


manager::UiReply requestManager(manager::UiRequest request)
{
#if defined(Q_OS_WIN)
    const auto target = FindWindowW(manager::ManagerWindowClass, nullptr);
    static const auto message = RegisterWindowMessageW(manager::UiMessageName);
    DWORD_PTR reply{};
    if (target && message && SendMessageTimeoutW(target, message, request, 0,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 700, &reply))
        return static_cast<manager::UiReply>(reply);
#else
    Q_UNUSED(request);
#endif
    return manager::Unavailable;
}

ManagerSnapshot readManager(const QString& path)
{
    ManagerSnapshot state;
    if (!FindWindowW(manager::ManagerWindowClass, nullptr)) return state;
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
    if (lines.isEmpty() || (lines.first() != "personalAPO-status-v1" && lines.first() != "personalAPO-status-v2") || decode.hasError()) return state;
    for (const auto& line : lines)
    {
        const auto fields = line.split(u'\t');
        if ((fields.size() == 7 || fields.size() == 8) && fields[0] == "D" && (fields[1] == "O" || fields[1] == "I"))
            state.devices.push_back({fields[1] + ':' + fields[2], fields[3], fields[4],
                fields[5] == "1", fields[6] == "1", fields.value(7)});
        else if (line == "R\t1") state.registrationReady = true;
        else if (line.startsWith("S\t")) state.status += line.mid(2) + '\n';
    }
    state.ready = true;
    return state;
}

class CommentText final : public QTextBrowser
{
public:
    explicit CommentText(const QString& text, QWidget* parent) : QTextBrowser(parent), original_(text)
    {
        setObjectName("commentText");
        setFrameShape(QFrame::NoFrame);
        setOpenLinks(false);
        setOpenExternalLinks(false);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        connect(document(), &QTextDocument::contentsChanged, this, [this] { fit(); });
        render();
    }
    std::function<void(const QString&)> saved;
    void finish()
    {
        if (isReadOnly() || !isVisible()) return;
        const auto next = toPlainText();
        if (next != original_ && saved) saved(next);
        original_ = next;
        render();
    }
protected:
    QVariant loadResource(int, const QUrl&) override { return {}; }
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (isReadOnly() && event->button() == Qt::LeftButton) begin();
        else QTextBrowser::mouseDoubleClickEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (isReadOnly() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_F2))
        {
            begin();
            return;
        }
        if (!isReadOnly() && event->key() == Qt::Key_Escape)
        {
            render();
            return;
        }
        QTextBrowser::keyPressEvent(event);
    }
    void focusOutEvent(QFocusEvent* event) override
    {
        QTextBrowser::focusOutEvent(event);
        if (event->reason() != Qt::PopupFocusReason) finish();
    }
    void resizeEvent(QResizeEvent* event) override
    {
        QTextBrowser::resizeEvent(event);
        fit();
    }
private:
    void begin()
    {
        setReadOnly(false);
        setPlainText(original_);
        setFocus();
        moveCursor(QTextCursor::End);
    }
    void render()
    {
        setReadOnly(true);
        // Markdown has no HTML interpretation, and the browser denies all resources.
        document()->setMarkdown(original_.isEmpty() ? tr("더블클릭하여 주석 작성") : original_,
            QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
        fit();
    }
    void fit()
    {
        if (document()->textWidth() != viewport()->width()) document()->setTextWidth(viewport()->width());
        const int height = qMax(30, qCeil(document()->size().height()) + 3);
        if (height != minimumHeight()) setFixedHeight(height);
    }
    QString original_;
};

QJsonArray audioNodes(const QJsonArray& nodes)
{
    QJsonArray audio;
    for (const auto& value : nodes)
        if (value.toObject().value("kind").toInt(-1) != 10 && value.toObject().value("enabled").toBool(true)) audio.append(value);
    return audio;
}

class AliasEdit final : public QLineEdit
{
protected:
    void focusOutEvent(QFocusEvent* event) override
    {
        QLineEdit::focusOutEvent(event);
        Q_EMIT editingFinished();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape)
        {
            setProperty("cancelled", true);
            Q_EMIT editingFinished();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }
};

const QStringList filterNames{u"Low-pass filter"_s, u"High-pass filter"_s, u"Band-pass filter"_s,
    u"Notch filter"_s, u"All-pass filter"_s, u"Peaking filter"_s, u"Low-shelf filter"_s, u"High-shelf filter"_s};

class NodePanel : public QWidget
{
public:
    NodePanel() { setAcceptDrops(true); }
    std::function<void(int, int)> moved;

    void dragRow(int row, const QPoint& pointer)
    {
        if (row < 0 || row >= layout()->count() || sourceRow_ >= 0) return;
        sourceRow_ = row;
        for (int i = 0; i < layout()->count(); ++i)
        {
            auto* item = layout()->itemAt(i)->widget();
            original_.append(item->geometry());
            widgets_.append(item);
        }
        auto* source = layout()->itemAt(row)->widget();
        auto* host = window();
        const QPoint origin = source->mapTo(host, QPoint{});
        const auto hotspot = source->mapFromGlobal(pointer);
        auto preview = source->grab();
        {
            QPainter painter(&preview);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(palette().color(QPalette::Accent), 2));
            painter.drawRoundedRect(QRectF(QPointF(1, 1), preview.deviceIndependentSize() - QSizeF(2, 2)), 8, 8);
        }
        auto* opacity = new QGraphicsOpacityEffect;
        opacity->setOpacity(1);
        source->setGraphicsEffect(opacity);
        auto* fade = new QPropertyAnimation(opacity, "opacity", source);
        fade->setDuration(100);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        fade->setEndValue(.14);
        fade->start(QAbstractAnimation::DeleteWhenStopped);

        const QPointer<NodePanel> guard(this);
        auto* drag = new QDrag(this);
        auto* mime = new QMimeData;
        mime->setData("application/x-personalapo-row", QByteArray::number(row));
        drag->setMimeData(mime);
        drag->setPixmap(preview);
        drag->setHotSpot(hotspot);
        const auto action = drag->exec(Qt::MoveAction);
        if (!guard) return;
        if (!sameRows())
        {
            for (const auto& motion : motions_)
                if (motion) { motion->stop(); motion->deleteLater(); }
            if (widgets_[row]) widgets_[row]->setGraphicsEffect(nullptr);
            motions_.clear();
            widgets_.clear();
            original_.clear();
            sourceRow_ = drop_ = -1;
            hover_ = -2;
            return;
        }
        const int insertion = action == Qt::MoveAction ? drop_ : -1;
        const bool changed = insertion >= 0 && insertion != row && insertion != row + 1;
        QPoint landing = origin;
        if (changed && insertion > row)
            landing.ry() += original_[insertion - 1].bottom() - original_[row].bottom();
        else if (changed)
            landing.ry() += original_[insertion].top() - original_[row].top();
        if (!changed) previewPositions(-1);
        else
        {
            for (const auto& motion : motions_)
                if (motion) { motion->stop(); motion->deleteLater(); }
            for (int i = 0; i < original_.size(); ++i)
                layout()->itemAt(i)->widget()->move(original_[i].topLeft());
            motions_.clear();
        }
        original_.clear();
        widgets_.clear();
        sourceRow_ = drop_ = -1;
        hover_ = -2;
        source->setGraphicsEffect(nullptr);
        if (changed && moved) moved(row, insertion);

        auto* ghost = new QLabel(host);
        ghost->setAttribute(Qt::WA_TransparentForMouseEvents);
        ghost->setPixmap(preview);
        ghost->resize(preview.deviceIndependentSize().toSize());
        ghost->move(host->mapFromGlobal(QCursor::pos()) - hotspot);
        ghost->raise();
        ghost->show();
        auto* settle = new QPropertyAnimation(ghost, "pos", ghost);
        settle->setDuration(180);
        settle->setEasingCurve(QEasingCurve::OutCubic);
        settle->setEndValue(landing);
        connect(settle, &QPropertyAnimation::finished, ghost, &QWidget::deleteLater);
        settle->start();
    }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->source() == this && sourceRow_ >= 0)
            event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event->source() != this || sourceRow_ < 0) return;
        previewPositions(insertion(event->position().y()));
        event->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent*) override { if (sourceRow_ >= 0) previewPositions(-1); }
    void dropEvent(QDropEvent* event) override
    {
        if (event->source() != this || sourceRow_ < 0) return;
        drop_ = insertion(event->position().y());
        event->acceptProposedAction();
    }
private:
    bool sameRows() const
    {
        if (layout()->count() != widgets_.size()) return false;
        for (int i = 0; i < widgets_.size(); ++i)
            if (!widgets_[i] || widgets_[i] != layout()->itemAt(i)->widget()) return false;
        return true;
    }
    int insertion(qreal y) const
    {
        int row = 0;
        while (row < original_.size() && y > original_[row].center().y()) ++row;
        return row;
    }
    void previewPositions(int to)
    {
        if (hover_ == to || !sameRows()) return;
        hover_ = to;
        const int spacing = static_cast<QVBoxLayout*>(layout())->spacing();
        const int step = original_[sourceRow_].height() + spacing;
        motions_.resize(original_.size());
        for (int i = 0; i < original_.size(); ++i)
        {
            if (i == sourceRow_) continue;
            auto* item = layout()->itemAt(i)->widget();
            QPoint goal = original_[i].topLeft();
            if (to >= 0 && i >= to && i < sourceRow_) goal.ry() += step;
            if (to >= 0 && i > sourceRow_ && i < to) goal.ry() -= step;
            if (motions_[i] && motions_[i]->endValue().toPoint() == goal && motions_[i]->state() == QAbstractAnimation::Running) continue;
            if (!motions_[i] && item->pos() == goal) continue;
            if (motions_[i])
            {
                motions_[i]->stop();
                motions_[i]->deleteLater();
            }
            auto* motion = new QPropertyAnimation(item, "pos", item);
            motions_[i] = motion;
            motion->setDuration(180);
            motion->setEasingCurve(QEasingCurve::OutCubic);
            motion->setEndValue(goal);
            motion->start(QAbstractAnimation::DeleteWhenStopped);
        }
    }
    int sourceRow_{-1};
    int drop_{-1};
    int hover_{-2};
    QList<QRect> original_;
    QList<QPointer<QWidget>> widgets_;
    QList<QPointer<QPropertyAnimation>> motions_;
};

class DragHandle : public QLabel
{
public:
    DragHandle(int row, NodePanel* source) : QLabel(source), row_(row), source_(source)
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
        source_->dragRow(row_, event->globalPosition().toPoint());
    }
private:
    int row_;
    NodePanel* source_;
    QPoint start_;
};

QLabel* heading(const QString& text)
{
    auto* label = new QLabel(text);
    label->setProperty("heading", true);
    return label;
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
        if (writable_ && ui::migrateLegacyVst(data_)) save();
        const bool seedDeviceDefaults = writable_ && !QFile::exists(documentPath_);
        if (writable_ && !data_.value("bundlePresetsAdded").toBool())
        {
            auto all = data_.value("presets").toObject();
            const auto builtin = ui::builtinPresets();
            for (auto preset = builtin.begin(); preset != builtin.end(); ++preset)
                if (!all.contains(preset.key())) all.insert(preset.key(), preset.value());
            data_["presets"] = all;
            data_["bundlePresetsAdded"] = true;
            data_["bundleMapPending"] = seedDeviceDefaults;
            save();
        }
        loadAliases();
        setWindowTitle("personalAPO");
        setMinimumSize(880, 560);
        if (!restoreGeometry(QByteArray::fromBase64(data_.value("geometry").toString().toLatin1())))
        {
            // Sidebar, scroll bar and margins leave room for the channel matrix.
            const auto available = screen()->availableGeometry().size();
            resize(QSize(1120, 700).boundedTo(available));
        }


        auto* central = new QWidget;
        auto* body = new QVBoxLayout(central);
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(0);
        auto* header = new QWidget;
        header->setFixedHeight(40);
        header->setObjectName("surface");
        auto* nav = new QHBoxLayout(header);
        nav->setContentsMargins(14, 0, 0, 0);
        nav->setSpacing(12);
        nav->addWidget(heading("personalAPO"));
        pages_ = new QStackedWidget;
        auto* tabs = new QTabBar;
        tabs->setAccessibleName(u"페이지 이동"_s);
        tabs->setDrawBase(false);
        tabs->setFocusPolicy(Qt::StrongFocus);
        tabs->setExpanding(false);
        for (const auto& title : {u"장치 설정"_s, u"프로그램 설정"_s, u"환경 설정"_s}) tabs->addTab(title);
        nav->addWidget(tabs);
        nav->addStretch();
#ifdef Q_OS_WIN
        caption_ = header;
        const auto captionButton = [this](ui::Glyph icon, const QString& label, auto action) {
            auto* button = new QToolButton;
            button->setProperty("captionButton", true);
            button->setFixedSize(44, 40);
            button->setIcon(ui::glyph(icon));
            button->setIconSize(QSize(16, 16));
            button->setFocusPolicy(Qt::StrongFocus);
            button->setToolTip(label);
            button->setAccessibleName(label);
            connect(button, &QToolButton::clicked, this, action);
            return button;
        };
        // Keep the native window styles for the system menu, resize, and Snap.
        auto* controls = new QWidget;
        auto* buttons = new QHBoxLayout(controls);
        buttons->setContentsMargins(0, 0, 0, 0);
        buttons->setSpacing(0);
        auto* minimize = captionButton(ui::Glyph::minimize, u"최소화"_s, [this] { showMinimized(); });
        maximize_ = captionButton(ui::Glyph::maximize, u"최대화"_s, [this] { toggleMaximize(); });
        auto* closeButton = captionButton(ui::Glyph::close, u"닫기"_s, [this] { this->close(); });
        closeButton->setObjectName("captionClose");
        buttons->addWidget(minimize);
        buttons->addWidget(maximize_);
        buttons->addWidget(closeButton);
        nav->addWidget(controls);
#endif
        body->addWidget(header);
        body->addWidget(pages_, 1);
        connect(tabs, &QTabBar::currentChanged, pages_, &QStackedWidget::setCurrentIndex);
        connect(pages_, &QStackedWidget::currentChanged, tabs, &QTabBar::setCurrentIndex);

        createDevicesPage();
        programs_ = new ui::Programs(data_, [this] { save(); });
        pages_->addWidget(programs_);
        createSettingsPage();
        qApp->installEventFilter(this);
        backupIdle_.setSingleShot(true);
        backupIdle_.setInterval(1000);
        connect(&backupIdle_, &QTimer::timeout, this, [this] {
            if (gestureUndo_ && QApplication::mouseButtons().testFlag(Qt::LeftButton)) return;
            ++backupGeneration_;
            backedGeneration_.reset();
        });
        applyTimer_.setSingleShot(true);
        applyTimer_.setInterval(0);
        connect(&applyTimer_, &QTimer::timeout, this, [this] { applyPending(); });
        setCentralWidget(central);
#ifdef Q_OS_WIN
        SetWindowPos(reinterpret_cast<HWND>(winId()), nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        updateMaximizeButton();
#endif
        statusBar()->setSizeGripEnabled(false);
        dark_ = data_.value("theme").toString() == "Dark";
        theme_->setCurrentIndex(dark_ ? 1 : 0);
        applyEditorTheme();
        watcher_.addPath(QFileInfo(snapshotPath_).absolutePath());
        if (QFile::exists(snapshotPath_)) watcher_.addPath(snapshotPath_);
        const auto onSnapshot = [this] {
            if (QApplication::activeModalWidget()) pendingRefresh_ = true;
            else refreshDevices();
        };
        connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, onSnapshot);
        connect(&watcher_, &QFileSystemWatcher::fileChanged, this, onSnapshot);
        connect(qApp, &QApplication::focusChanged, this, [this] {
            if (pendingRefresh_ || !pendingApplies_.isEmpty() || closeAfterApply_)
                QTimer::singleShot(0, this, [this] {
                    if (!QApplication::activeModalWidget())
                    {
                        if (pendingRefresh_) refreshDevices();
                        if (!pendingApplies_.isEmpty()) applyTimer_.start();
                        else if (closeAfterApply_ && !applyInFlight_) this->close();
                    }
                });
        });
        refreshDevices();
        rebuildPresets();
        if (!writable_) QMessageBox::warning(this, "personalAPO", u"초안 저장 파일을 읽을 수 없어 덮어쓰기를 차단했습니다."_s);
    }

    void onManagerChanged()
    {
        if (QApplication::activeModalWidget()) pendingRefresh_ = true;
        else refreshDevices();
    }

    void closeForExit()
    {
        closeAfterApply_ = true;
        if (!QApplication::activeModalWidget()) close();
    }

#ifdef Q_OS_WIN
    void toggleMaximize()
    {
        if (isMaximized()) showNormal();
        else showMaximized();
    }

    void updateMaximizeButton()
    {
        if (!maximize_) return;
        const auto label = isMaximized() ? u"복원"_s : u"최대화"_s;
        maximize_->setIcon(ui::glyph(isMaximized() ? ui::Glyph::restore : ui::Glyph::maximize));
        maximize_->setToolTip(label);
        maximize_->setAccessibleName(label);
    }

    void changeEvent(QEvent* event) override
    {
        QMainWindow::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange) updateMaximizeButton();
    }

    int captionHit(const MSG& event) const
    {
        if (!caption_ || isFullScreen()) return HTCLIENT;
        POINT point{static_cast<short>(LOWORD(event.lParam)), static_cast<short>(HIWORD(event.lParam))};
        RECT bounds{};
        GetWindowRect(event.hwnd, &bounds);
        if (!IsZoomed(event.hwnd))
        {
            const auto dpi = GetDpiForWindow(event.hwnd);
            const int padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            const int x = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + padding;
            const int y = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + padding;
            const bool left = point.x < bounds.left + x, right = point.x >= bounds.right - x;
            if (point.y < bounds.top + y) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
            if (point.y >= bounds.bottom - y) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
        }
        ScreenToClient(event.hwnd, &point);
        const auto dpr = devicePixelRatioF();
        const QPoint local(qFloor(point.x / dpr), qFloor(point.y / dpr));
        if (maximize_ && maximize_->rect().contains(maximize_->mapFrom(this, local))) return HTMAXBUTTON;
        const auto at = caption_->mapFrom(this, local);
        if (!caption_->rect().contains(at)) return HTCLIENT;
        for (auto* child = caption_->childAt(at); child && child != caption_; child = child->parentWidget())
            if (qobject_cast<QTabBar*>(child) || qobject_cast<QAbstractButton*>(child)) return HTCLIENT;
        return HTCAPTION;
    }

    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override
    {
        const auto* event = static_cast<const MSG*>(message);
        if (caption_ && event->message == WM_NCCALCSIZE && event->wParam)
        {
            auto& area = reinterpret_cast<NCCALCSIZE_PARAMS*>(event->lParam)->rgrc[0];
            if (IsZoomed(event->hwnd))
            {
                MONITORINFO info{sizeof(MONITORINFO)};
                if (GetMonitorInfoW(MonitorFromWindow(event->hwnd, MONITOR_DEFAULTTONEAREST), &info))
                    area = info.rcWork;
            }
            *result = 0;
            return true;
        }
        if (caption_ && event->message == WM_NCACTIVATE)
        {
            *result = DefWindowProcW(event->hwnd, event->message, event->wParam, -1);
            return true;
        }
        if (caption_ && event->message == WM_NCHITTEST)
        {
            *result = captionHit(*event);
            return true;
        }
        if (caption_ && event->message == WM_NCLBUTTONDOWN && event->wParam == HTMAXBUTTON)
        {
            // Leave non-client hover to Windows for Snap Layouts.
            *result = 0;
            return true;
        }
        if (caption_ && event->message == WM_NCLBUTTONUP && event->wParam == HTMAXBUTTON)
        {
            toggleMaximize();
            *result = 0;
            return true;
        }
        if (event->message == WM_COPYDATA &&
            reinterpret_cast<HWND>(event->wParam) == FindWindowW(manager::ManagerWindowClass, nullptr))
        {
            const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(event->lParam);
            if (!data || data->dwData != manager::EditorCommand || !data->lpData ||
                data->cbData < sizeof(wchar_t) || data->cbData > 8192 || data->cbData % sizeof(wchar_t)) return false;
            const auto* text = static_cast<const wchar_t*>(data->lpData);
            const auto size = data->cbData / sizeof(wchar_t) - 1;
            if (text[size]) return false;
            const auto command = QString::fromWCharArray(text, size);
            QTimer::singleShot(0, this, [this, command] {
                if (command == "--quit")
                {
                    managerRequestedExit_ = true;
                    closeForExit();
                }
                else if (!managerRequestedExit_) activate(command);
            });
            *result = 1;
            return true;
        }
        return QMainWindow::nativeEvent(eventType, message, result);
    }

    bool managerRequestedExit() const { return managerRequestedExit_; }
#endif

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
        if (isMinimized()) showNormal();
        else show();
        raise();
        activateWindow();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::KeyPress && pages_ && pages_->currentIndex() == 0 &&
            !key_.isEmpty() && !QApplication::activeModalWidget())
        {
            const auto* key = static_cast<QKeyEvent*>(event);
            bool textEditor = false;
            for (auto* focus = QApplication::focusWidget(); focus && focus != this; focus = focus->parentWidget())
                if (qobject_cast<QLineEdit*>(focus) || qobject_cast<QAbstractSpinBox*>(focus) ||
                    qobject_cast<QTextEdit*>(focus) || qobject_cast<QPlainTextEdit*>(focus))
                    textEditor = true;
            if (!textEditor)
            {
                const bool control = key->modifiers() == Qt::ControlModifier;
                const bool redo = (control && key->key() == Qt::Key_Y) ||
                    (key->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) && key->key() == Qt::Key_Z);
                if (redo) { step(redo_, undo_); return true; }
                if (control && key->key() == Qt::Key_Z) { step(undo_, redo_); return true; }
                if (control && key->key() == Qt::Key_V)
                {
                    const auto* clipboard = QApplication::clipboard()->mimeData();
                    if (clipboard && clipboard->hasFormat("application/x-personalapo-node"))
                    {
                        pasteNode();
                        return true;
                    }
                }
            }
        }
        if (event->type() == QEvent::MouseButtonPress) gestureUndo_ = false;
        else if (event->type() == QEvent::MouseButtonRelease && gestureUndo_) backupIdle_.start();
        return QMainWindow::eventFilter(watched, event);
    }

    void closeEvent(QCloseEvent* event) override
    {
        if (!closeAfterApply_ && data_.value("confirmClose").toBool() &&
            QMessageBox::question(this, "personalAPO", u"편집 창을 닫을까요? Manager는 계속 실행됩니다."_s) != QMessageBox::Yes)
            event->ignore();
        else
        {
            finishComment();
            applyPending();
            if (applyInFlight_ || !pendingApplies_.isEmpty())
            {
                closeAfterApply_ = true;
                event->ignore();
                return;
            }
            data_["geometry"] = QString::fromLatin1(saveGeometry().toBase64());
            if (writable_) save();
            event->accept();
        }
    }

private:
    QString deviceName(const Endpoint& device) const
    {
        return aliases_.value(device.key).toString(device.name);
    }

    bool saveAlias(const QString& key, const QString& alias)
    {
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

    void loadAliases()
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

    QJsonObject aliases_;

    bool save()
    {
        data_["version"] = 1;
        if (writable_ && writeJson(documentPath_, data_)) return true;
        QMessageBox::warning(this, "personalAPO", u"초안 저장에 실패했습니다."_s);
        return false;
    }

    void createDevicesPage()
    {
        auto* page = new QWidget;
        auto* layout = new QHBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* sidebar = new QScrollArea;
        sidebar->setObjectName("sidebar");
        sidebar->setWidgetResizable(true);
        sidebar->setMinimumWidth(190);
        sidebar->setMaximumWidth(210);
        sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* side = new QWidget;
        auto* lists = new QVBoxLayout(side);
        lists->setContentsMargins(6, 8, 6, 8);
        lists->setSpacing(4);
        outputs_ = new QListWidget;
        inputs_ = new QListWidget;
        for (auto* list : {outputs_, inputs_})
        {
            list->setObjectName("devices");
            list->setSpacing(1);
            list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        auto* manage = new QPushButton(ui::glyph(ui::Glyph::devices), u"장치 관리"_s);
        connect(manage, &QPushButton::clicked, this, [this] { openBatchDevices(); });
        lists->addWidget(manage);
        lists->addWidget(heading(u"출력 장치"_s));
        lists->addWidget(outputs_);
        lists->addSpacing(2);
        lists->addWidget(heading(u"입력 장치"_s));
        lists->addWidget(inputs_);
        lists->addStretch();
        sidebar->setWidget(side);
        layout->addWidget(sidebar, 1);

        auto* right = nodeScroll_ = new QScrollArea;
        right->setWidgetResizable(true);
        auto* content = new QWidget;
        details_ = new QVBoxLayout(content);
        details_->setContentsMargins(16, 12, 16, 12);
        details_->setSpacing(8);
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
        liveStatus_ = new QLabel;
        liveStatus_->setWordWrap(true);
        controls->addWidget(liveStatus_);

        auto* presetRow = new QHBoxLayout;
        devicePresets_ = new QComboBox;
        presetRow->addWidget(devicePresets_, 1);
        auto* presetMenu = new QMenu(devicePresets_);
        connect(devicePresets_, &QComboBox::activated, this, [this](int row) {
            if (devicePresets_->itemData(row).toBool()) savePresetFile(true);
            else switchPreset(devicePresets_->itemText(row));
            rebuildDevicePresets();
        });
        addPresetActions(presetMenu);
        for (auto* action : presetMenu->actions())
        {
            if (action->isSeparator()) continue;
            auto* button = new QToolButton;
            button->setObjectName("presetAction");
            button->setDefaultAction(action);
            button->setToolButtonStyle(Qt::ToolButtonIconOnly);
            button->setIconSize(QSize(16, 16));
            button->setToolTip(action->text());
            button->setAccessibleName(action->text());
            presetRow->addWidget(button);
        }
        auto* saveButton = new QToolButton;
        saveButton->setObjectName("presetSave");
        saveButton->setIcon(ui::glyph(ui::Glyph::save));
        saveButton->setToolTip(u"프리셋 저장"_s);
        saveButton->setAccessibleName(saveButton->toolTip());
        saveButton->setPopupMode(QToolButton::MenuButtonPopup);
        auto* saveMenu = new QMenu(saveButton);
        saveMenu->addAction(u"다른 이름으로 저장"_s, this, [this] { savePresetFile(true); });
        saveButton->setMenu(saveMenu);
        connect(saveButton, &QToolButton::clicked, this, [this] { savePresetFile(false); });
        presetRow->addWidget(saveButton);
        devicePresets_->setMinimumHeight(32);
        presetRow->setSpacing(4);
        details_->addLayout(presetRow);

        auto* general = new QWidget;
        general->setObjectName("nodeContainer");
        auto* editor = new QVBoxLayout(general);
        auto* toolbar = new QHBoxLayout;
        auto* add = new QToolButton;
        add->setText(u"노드 추가"_s);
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
            });
        menu->addSeparator();
        menu->addAction(u"저장된 파일 불러오기"_s, this, [this] { importApo(); });
        add->setMenu(menu);
        toolbar->addStretch();
        editor->setContentsMargins(0, 0, 0, 0);
        nodePanel_ = new NodePanel;
        auto* nodeStack = new QVBoxLayout(nodePanel_);
        nodeStack->setContentsMargins(0, 0, 0, 0);
        nodeStack->setSpacing(6);
        nodePanel_->moved = [this](int from, int to) { moveNode(from, to); };
        editor->addWidget(nodePanel_);
        toolbar->insertWidget(0, add, 0, Qt::AlignLeft);
        editor->addLayout(toolbar);
        editor->addStretch();
        controls->addWidget(general, 1);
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

    void syncDryRun()
    {
        const auto reply = requestManager(manager::ReadDryRun);
        dryRun_->setEnabled(reply == manager::DryRunOn || reply == manager::DryRunOff);
        dryRun_->setChecked(reply == manager::DryRunOn);
    }

    void applyBundleDefaults()
    {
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
                endpoint.slot != u"연결 확인"_s || liveErrors_.contains(endpoint.key)) continue;
            const auto nodes = entry.value("nodes").toArray();
            const bool ready = std::all_of(nodes.cbegin(), nodes.cend(), [&](const QJsonValue& value) {
                const auto node = value.toObject();
                const auto file = node.value("pluginFile").toString();
                return node.value("kind").toInt() != 8 || !node.value("enabled").toBool(true) ||
                    !ui::trustedPluginPath(file).isEmpty();
            });
            if (ready && writingDevice_ != endpoint.key && !pendingApplies_.contains(endpoint.key))
                pendingApplies_.insert(endpoint.key, {true, true});
        }
        if (!pendingApplies_.isEmpty() && !applyInFlight_) applyTimer_.start();
    }

    void recoverManagedState()
    {
        if (!writable_ || applyInFlight_) return;
        auto live = data_.value("liveConfig").toObject();
        const auto path = ui::installedConfigPath();
        if (path.isEmpty() || (!live.value("path").toString().isEmpty() && live.value("path").toString() != path)) return;
        const bool recover = live.value("hash").toString().isEmpty();
        if (!recover && !live.contains("unmappedGuids")) return;
        const auto file = ui::readConfig(path);
        if (!file.error.isEmpty()) return;
        const auto hash = QString::fromLatin1(ui::configHash(file.bytes));
        if (!recover && live.value("hash").toString() != hash) return;
        const auto parsed = ui::inspectManagedConfig(file.bytes);
        if (!parsed.managed || !parsed.error.isEmpty()) return;

        auto applied = live.value("devices").toObject();
        auto devices = data_.value("devices").toObject();
        auto unmapped = live.value("unmappedGuids").toArray();
        if (recover)
        {
            applied = {};
            for (const auto& guid : parsed.blocks.keys()) unmapped.append(guid);
            if (live.value("path").toString() != path) live.remove("originalHash");
            live["path"] = path;
            live["hash"] = hash;
        }
        bool changed = recover;
        for (const auto& endpoint : snapshot_.devices)
        {
            const auto guid = endpoint.guid.toLower();
            if (std::count_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(), [&](const Endpoint& item) {
                return item.guid.compare(guid, Qt::CaseInsensitive) == 0;
            }) != 1) continue;
            for (qsizetype i = 0; i < unmapped.size(); ++i)
            {
                if (unmapped.at(i).toString() != guid || !parsed.blocks.contains(guid)) continue;
                auto draft = devices.value(endpoint.key).toObject();
                if (!draft.value("nodes").isArray())
                    draft["nodes"] = ui::importNodes(parsed.blocks.value(guid).commands);
                devices[endpoint.key] = draft;
                applied[endpoint.key] = draft.value("preset").toString();
                unmapped.removeAt(i);
                changed = true;
                break;
            }
        }
        if (!changed) return;
        if (unmapped.isEmpty()) live.remove("unmappedGuids");
        else live["unmappedGuids"] = unmapped;
        live["devices"] = applied;
        const auto previous = data_;
        data_["devices"] = devices;
        data_["liveConfig"] = live;
        if (!save()) data_ = previous;
    }

    void reconcileSavedEdits()
    {
        if (!writable_ || applyInFlight_ || !snapshot_.registrationReady) return;
        const auto live = data_.value("liveConfig").toObject();
        const auto expected = live.value("hash").toString().toLatin1();
        const auto path = ui::installedConfigPath();
        if (expected.isEmpty() || path.isEmpty() || live.value("path").toString() != path) return;
        const auto devices = data_.value("devices").toObject();
        const auto eligible = [&](const Endpoint& endpoint) {
            return powered(endpoint.key) && endpoint.slot == u"연결 확인"_s &&
                !startupReconciled_.contains(endpoint.key) && !pendingApplies_.contains(endpoint.key) &&
                devices.value(endpoint.key).toObject().value("nodes").isArray();
        };
        if (std::none_of(snapshot_.devices.cbegin(), snapshot_.devices.cend(), eligible)) return;
        const auto file = ui::readConfig(path);
        if (!file.error.isEmpty() || ui::configHash(file.bytes) != expected) return;
        const auto stored = ui::inspectManagedConfig(file.bytes);
        if (!stored.managed || !stored.error.isEmpty()) return;
        for (const auto& endpoint : snapshot_.devices)
        {
            if (!eligible(endpoint)) continue;
            startupReconciled_.insert(endpoint.key);
            const auto guid = endpoint.guid.toLower();
            if (!stored.blocks.contains(guid)) continue;
            const auto nodes = devices.value(endpoint.key).toObject().value("nodes").toArray();
            const auto candidate = ui::prepareConfig(file.bytes, expected, guid, nodes, true);
            if (!candidate.error.isEmpty())
            {
                liveErrors_.insert(endpoint.key, candidate.error);
                continue;
            }
            const auto proposed = ui::inspectManagedConfig(candidate.bytes);
            const auto activeCommands = [](const QByteArray& block) {
                QByteArray commands;
                for (const auto& line : block.split('\n'))
                {
                    const auto command = line.trimmed();
                    if (!command.isEmpty() && !command.startsWith('#')) commands += command + '\n';
                }
                return commands;
            };
            if (activeCommands(stored.blocks.value(guid).commands) != activeCommands(proposed.blocks.value(guid).commands))
                pendingApplies_.insert(endpoint.key, {true, true});
        }
        if (!pendingApplies_.isEmpty()) applyTimer_.start();
    }

    void refreshDevices()
    {
        pendingRefresh_ = false;
        syncDryRun();
        if (!watcher_.files().contains(snapshotPath_) && QFile::exists(snapshotPath_))
            watcher_.addPath(snapshotPath_);
        snapshot_ = readManager(snapshotPath_);
        recoverManagedState();
        reconcileSavedEdits();
        const QSignalBlocker outputBlock(outputs_), inputBlock(inputs_);
        applyBundleDefaults();
        powerButtons_.clear();
        outputs_->clear();
        inputs_->clear();
        QListWidgetItem* choice = nullptr;
        QListWidgetItem* first = nullptr;
        for (const auto& device : snapshot_.devices)
        {
            const auto caption = deviceName(device) + (device.isDefault ? u" · 기본"_s : QString{});
            auto* item = new QListWidgetItem(device.key.startsWith("O:") ? outputs_ : inputs_);
            item->setData(Qt::AccessibleTextRole, caption);
            item->setData(Qt::UserRole, device.key);
            item->setToolTip(deviceName(device) + '\n' + device.key.mid(2));
            auto* row = new QWidget;
            auto* layout = new QHBoxLayout(row);
            layout->setContentsMargins(2, 0, 3, 0);
            layout->setSpacing(4);
            auto* power = new QToolButton;
            power->setObjectName("devicePower");
            power->setFixedSize(26, 26);
            power->setIcon(ui::glyph(ui::Glyph::power));
            power->setIconSize(QSize(18, 18));
            power->setCheckable(true);
            power->setAccessibleName(u"%1 음향 처리 전원"_s.arg(deviceName(device)));
            power->setFocusPolicy(Qt::StrongFocus);
            powerButtons_.insert(device.key, power);
            layout->addWidget(power);
            auto* label = new QLabel(caption);
            label->setTextFormat(Qt::PlainText);
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            label->setMinimumWidth(0);
            label->setToolTip(item->toolTip());
            layout->addWidget(label, 1);
            row->setToolTip(item->toolTip());
            item->setSizeHint(QSize(0, 30));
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
                layout->addWidget(edit, 1);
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
                    label->setText(caption);
                    item->setData(Qt::AccessibleTextRole, caption);
                    item->setToolTip(name + u'\n' + device.key.mid(2));
                    label->setToolTip(item->toolTip());
                    row->setToolTip(item->toolTip());
                    power->setAccessibleName(u"%1 음향 처리 전원"_s.arg(name));
                    if (key_ == device.key) title_->setText(name);
                });
                connect(edit, &QLineEdit::returnPressed, edit, [edit] { Q_EMIT edit->editingFinished(); });
                edit->setFocus(Qt::OtherFocusReason);
                edit->selectAll();
            });
            if (!first) first = item;
            if (device.key == preferred_ || (preferred_.isEmpty() && device.key == key_)) choice = item;
        }
        for (auto* list : {outputs_, inputs_})
        {
            int height = 2 * list->frameWidth();
            for (int row = 0; row < list->count(); ++row) height += list->sizeHintForRow(row) + 2 * list->spacing();
            list->setFixedHeight(height);
            list->setVisible(list->count() != 0);
        }
        if (!choice) choice = first;
        if (choice) choice->listWidget()->setCurrentItem(choice);
        select(choice ? choice->data(Qt::UserRole).toString() : QString{});
        QList<QPair<QString, QString>> devices;
        for (const auto& endpoint : snapshot_.devices)
            devices.append({endpoint.key, (endpoint.key.startsWith("O:") ? u"출력 · "_s : u"입력 · "_s) + deviceName(endpoint)});
        programs_->refreshDevices(devices);
        diagnostics_->setPlainText(snapshot_.ready ? snapshot_.status : u"Manager 상태를 받을 수 없습니다."_s);
        if (!snapshot_.ready) statusBar()->showMessage(u"Manager 상태를 받을 수 없습니다."_s);
        else statusBar()->clearMessage();
    }

    void openBatchDevices(const QString& selected = {})
    {
        requestManager(manager::RefreshStatus);
        const auto current = readManager(snapshotPath_);
        const bool canApply = current.registrationReady && !ui::installedDevSelectorPath().isEmpty();
        QDialog dialog(this);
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
        advanced->setText(u"고급 설정 · 설치 모드"_s);
        advanced->setCheckable(true);
        advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        advanced->setArrowType(Qt::RightArrow);
        layout->addWidget(advanced);
        static const QRegularExpression guidSyntax(QStringLiteral(R"(\A\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}\z)"));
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
                auto* planned = new QLabel;
                const auto updatePlanned = [planned, enabled, installed] {
                    planned->setText(enabled->isChecked() == installed ? u"유지"_s :
                        enabled->isChecked() ? u"등록 예정"_s : u"해제 예정"_s);
                };
                updatePlanned();
                connect(enabled, &QCheckBox::toggled, planned, updatePlanned);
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
            advanced->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        });
        auto* actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        actions->button(QDialogButtonBox::Ok)->setEnabled(canApply && !current.devices.isEmpty());
        actions->button(QDialogButtonBox::Ok)->setText(u"적용"_s);
        actions->button(QDialogButtonBox::Cancel)->setText(u"취소"_s);
        layout->addWidget(actions);
        connect(actions, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(actions, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        dialog.setStyleSheet(styleSheet());
        if (dialog.exec() != QDialog::Accepted) return;
        QStringList operations;
        for (const auto& row : rows)
        {
            const bool requested = row.enabled->isChecked();
            const int mode = requested ? row.mode->currentIndex() : 0;
            if (!row.enabled->isEnabled() || (row.installed == requested && !mode)) continue;
            operations.append(QStringLiteral("%1,%2,%3,%4,%5")
                .arg(row.device.key.left(1), row.device.guid, row.installed ? "1" : "0", requested ? "1" : "0",
                    mode ? QString::number(mode - 1) : QStringLiteral("k")));
        }
        if (!operations.isEmpty()) openDeviceSelector({}, false, operations.join(';'));
        else statusBar()->showMessage(u"변경할 장치 등록이 없습니다."_s, 4000);
    }

    void openDeviceSelector(const QString& id, bool remove = false, const QString& batch = {})
    {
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
        if (!QFileInfo::exists(directory.filePath("EqualizerAPO.dll")) ||
            !QFileInfo::exists(directory.filePath("Qt6Core.dll")) ||
            !QFileInfo::exists(directory.filePath("Qt6Widgets.dll")) ||
            !QFileInfo::exists(directory.filePath("qt/platforms/qwindows.dll")))
        {
            QMessageBox::warning(this, "personalAPO",
                u"APO DLL 또는 Device Selector의 Qt 런타임이 없습니다. 개발용 패키지와 설치 경로를 확인하세요."_s);
            return;
        }
        if (QMessageBox::question(this, "personalAPO",
                u"선택한 장치의 APO 등록을 변경할까요? 적용에 관리자 승인이 필요합니다."_s,
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (path != ui::installedDevSelectorPath())
        {
            QMessageBox::warning(this, "personalAPO", u"설치 경로가 바뀌었습니다. 다시 시도하세요."_s);
            return;
        }
        const auto executable = QDir::toNativeSeparators(path).toStdWString();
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
        if (!ShellExecuteExW(&open))
        {
            const auto error = GetLastError();
            QMessageBox::information(this, "personalAPO", error == ERROR_CANCELLED
                ? u"장치 관리가 취소되었습니다."_s
                : u"Device Selector를 시작하지 못했습니다. Windows 오류: %1."_s.arg(error));
        }
        else if (open.hProcess)
        {
            auto* notifier = new QWinEventNotifier(open.hProcess, this);
            connect(notifier, &QObject::destroyed, [handle = open.hProcess] { CloseHandle(handle); });
            connect(notifier, &QWinEventNotifier::activated, this, [this, notifier, id, remove, handle = open.hProcess] {
                DWORD exitCode{};
                const bool completed = GetExitCodeProcess(handle, &exitCode) && exitCode == 0;
                notifier->setEnabled(false);
                notifier->deleteLater();
                const bool refreshed = requestManager(manager::RefreshStatus) == manager::Refreshed;
                refreshDevices();
                if (!completed)
                    statusBar()->showMessage(u"장치 등록 작업이 실패했거나 취소되었습니다."_s);
                else if (!refreshed)
                    statusBar()->showMessage(u"Device Selector가 종료되었습니다. Manager 상태를 새로 고침하세요."_s);
                else if (!id.isEmpty())
                {
                    const auto device = std::find_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(),
                        [&](const Endpoint& endpoint) { return endpoint.key == id; });
                    if (remove)
                    {
                        statusBar()->showMessage(device != snapshot_.devices.cend() && device->slot == u"연결 없음"_s
                            ? u"장치 슬롯 등록 해제 확인 · 실제 음향 처리는 미검증"_s
                            : u"장치 등록 해제 결과를 확인할 수 없습니다."_s);
                        return;
                    }
                    statusBar()->showMessage(device != snapshot_.devices.cend() && device->slot == u"연결 확인"_s
                        ? u"장치 슬롯 연결 확인 · 전원 버튼을 다시 눌러 자동 적용을 켜세요."_s
                        : u"선택 장치의 APO 슬롯 연결을 확인하지 못했습니다. 장치 선택 및 설치 결과를 확인하세요."_s);
                }
            });
        }
#else
        Q_UNUSED(id);
        Q_UNUSED(remove);
        Q_UNUSED(batch);
#endif
    }

    bool powered(const QString& id) const
    {
        return data_.value("liveConfig").toObject().value("devices").toObject().contains(id);
    }

    void queueApply()
    {
        if (key_.isEmpty() || (!powered(key_) && writingDevice_ != key_) ||
            (writingDevice_ == key_ && !writingEnabled_)) return;
        backupIdle_.start();
        if (!pendingApplies_.contains(key_)) pendingApplies_.insert(key_, {true, true});
        if (!applyInFlight_) applyTimer_.start();
    }

    void applyPending()
    {
        if (applyInFlight_ || pendingApplies_.isEmpty()) return;
        const auto* modal = QApplication::activeModalWidget();
        if (modal && modal->objectName() != "VSTPluginFilterGUIDialog") return;
        auto first = pendingApplies_.begin();
        const auto id = first.key();
        const auto request = first.value();
        pendingApplies_.erase(first);
        applyLive(request.first, id, request.second);
        if (!applyInFlight_ && !pendingApplies_.isEmpty()) applyTimer_.start();
        else if (!applyInFlight_ && closeAfterApply_ && !QApplication::activeModalWidget()) QTimer::singleShot(0, this, [this] { close(); });
    }

    void updateLiveControls()
    {
        const auto path = ui::installedConfigPath();
        const auto live = data_.value("liveConfig").toObject();
        const bool validPath = !path.isEmpty() && (live.isEmpty() || live.value("path").toString() == path);
        bool unchanged = validPath;
        if (validPath && !live.isEmpty())
        {
            const auto config = ui::readConfig(path);
            unchanged = config.error.isEmpty() &&
                ui::configHash(config.bytes) == live.value("hash").toString().toLatin1();
        }
        for (const auto& device : snapshot_.devices)
        {
            auto* button = powerButtons_.value(device.key);
            if (!button) continue;
            const bool linked = device.slot == u"연결 확인"_s;
            button->setEnabled(true);
            const QSignalBlocker block(button);
            button->setChecked(linked && snapshot_.registrationReady && unchanged && powered(device.key));
        }
        if (!liveStatus_) return;
        liveStatus_->setVisible((!validPath && !key_.isEmpty()) || (validPath && !unchanged) || liveErrors_.contains(key_));
        if (!validPath && !key_.isEmpty())
        {
            liveStatus_->setText(u"설치된 로컬 설정 경로를 확인하세요."_s);
            return;
        }
        if (validPath && !unchanged)
        {
            liveStatus_->setText(u"설정 파일이 외부에서 변경되었거나 읽을 수 없습니다."_s);
            return;
        }
        if (liveErrors_.contains(key_))
        {
            liveStatus_->setText(liveErrors_.value(key_));
            return;
        }
        liveStatus_->clear();
    }

    void applyLive(bool enabled, const QString& id, bool automatic = false)
    {
        if (applyInFlight_)
        {
            pendingApplies_.insert(id, {enabled, automatic});
            return;
        }
        const auto fail = [this, automatic, id](const QString& reason) {
            if (automatic) liveErrors_.insert(id, reason);
            updateLiveControls();
            if (automatic) statusBar()->showMessage(reason);
            else QMessageBox::warning(this, "personalAPO", reason);
        };
        const auto path = ui::installedConfigPath();
        auto live = data_.value("liveConfig").toObject();
        if (path.isEmpty() || !writable_ ||
            (!live.isEmpty() && live.value("path").toString() != path))
        {
            fail(!writable_ ? u"초안 파일을 쓸 수 없어 자동 적용을 시작할 수 없습니다."_s :
                u"설치된 로컬 설정 경로를 확인할 수 없거나 이전 설정 경로와 다릅니다."_s);
            return;
        }
        const auto available = [enabled](const ManagerSnapshot& snapshot, const QString& id) {
            if (enabled && !snapshot.registrationReady) return QString{};
            const auto selected = std::find_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
                [&](const Endpoint& device) { return device.key == id; });
            if (selected == snapshot.devices.cend() || selected->slot != u"연결 확인"_s ||
                selected->guid.isEmpty()) return QString{};
            const auto matches = std::count_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
                [&](const Endpoint& device) { return device.guid.compare(selected->guid, Qt::CaseInsensitive) == 0; });
            return matches == 1 ? selected->guid : QString{};
        };
        const auto entry = data_.value("devices").toObject().value(id).toObject();
        const auto latest = readManager(snapshotPath_);
        if (enabled && !latest.registrationReady)
        {
            fail(u"Manager에서 APO 전역 등록을 확인하지 못했습니다. 원본 설치 및 Manager 버전을 확인하세요."_s);
            return;
        }
        const auto guid = available(latest, id);
        if (guid.isEmpty())
        {
            fail(u"활성 장치의 APO 슬롯 또는 Endpoint GUID를 확인하지 못했습니다."_s);
            return;
        }
        auto applied = live.value("devices").toObject();
        if (!enabled && !applied.contains(id)) { updateLiveControls(); return; }
        const auto backup = backupDirectory();
        const auto expected = live.value("hash").toString().toLatin1();
        const auto originalHash = live.value("originalHash").toString().toLatin1();
        const auto generation = backupGeneration_;
        const bool checkpoint = !automatic || live.isEmpty() || !backedGeneration_;

        const auto nodes = entry.value("nodes").toArray();
        const auto snapshotPath = snapshotPath_;
        struct WriteResult { QString error; QByteArray before, after; };
        auto* worker = new QFutureWatcher<WriteResult>(this);
        applyInFlight_ = true;
        writingDevice_ = id;
        writingEnabled_ = enabled;
        connect(worker, &QFutureWatcher<WriteResult>::finished, this,
            [this, worker, fail, path, live, applied, enabled, id, entry, generation, checkpoint]() mutable {
                const auto result = worker->result();
                worker->deleteLater();
                if (!result.error.isEmpty()) fail(result.error);
                else
                {
                    if (checkpoint && result.before != result.after && generation == backupGeneration_)
                        backedGeneration_ = generation;
                    finishApply(path, live, applied, enabled, id, entry, result.before, result.after, fail);
                }
                applyInFlight_ = false;
                writingDevice_.clear();
                if (!pendingApplies_.isEmpty()) applyTimer_.start();
                else if (closeAfterApply_ && !QApplication::activeModalWidget()) QTimer::singleShot(0, this, [this] { close(); });
            });
        const auto write = [path, backup, expected, nodes, id, guid, enabled, snapshotPath, available, checkpoint, originalHash, first = live.isEmpty()] {
            const auto current = ui::readConfig(path);
            if (!current.error.isEmpty()) return WriteResult{current.error, {}, {}};
            const auto result = ui::prepareConfig(current.bytes, expected, guid, nodes, enabled);
            if (!result.error.isEmpty()) return WriteResult{result.error, {}, {}};
            if (ui::installedConfigPath() != path || available(readManager(snapshotPath), id) != guid)
                return WriteResult{u"설정 경로 또는 장치 상태가 변경되었습니다."_s, {}, {}};
            const auto error = current.bytes == result.bytes ? QString{} :
                ui::replaceConfig(path, backup, current.bytes, result.bytes, checkpoint,
                    first ? ui::configHash(current.bytes) : originalHash);
            return WriteResult{error, current.bytes, result.bytes};
        };
        QPromise<WriteResult> promise;
        worker->setFuture(promise.future());
        QThreadPool::globalInstance()->start([write, promise = std::move(promise)]() mutable {
            promise.start();
            promise.addResult(write());
            promise.finish();
        });
    }

    void finishApply(const QString& path, const QJsonObject& live, QJsonObject applied, bool enabled,
        const QString& id, const QJsonObject& entry, const QByteArray& before, const QByteArray& after,
        const std::function<void(const QString&)>& fail)
    {
        if (enabled) applied[id] = entry.value("preset").toString();
        auto devices = data_.value("devices").toObject();
        auto draftEntry = devices.value(id).toObject();
        const bool pending = draftEntry.contains("bundlePending");
        if (!enabled) applied.remove(id);
        if (pending)
        {
            draftEntry.remove("bundlePending");
            devices[id] = draftEntry;
            data_["devices"] = devices;
        }
        auto nextLive = QJsonObject{{"path", path}, {"hash", QString::fromLatin1(ui::configHash(after))},
            {"devices", applied}, {"originalHash", live.isEmpty()
                ? QString::fromLatin1(ui::configHash(before)) : live.value("originalHash").toString()}};
        if (live.contains("unmappedGuids")) nextLive["unmappedGuids"] = live.value("unmappedGuids");
        data_["liveConfig"] = nextLive;
        data_["lastBackupOriginal"] = data_.value("liveConfig").toObject().value("originalHash");
        if (data_.value("liveConfig").toObject() != live && !save())
        {
            const auto rollback = after == before ? QString{} : ui::replaceConfig(path, backupDirectory(), after, before, false);
            if (live.isEmpty()) data_.remove("liveConfig");
            else data_["liveConfig"] = live;
            fail(rollback.isEmpty() ? u"관리 정보 저장 실패로 이전 설정을 복원했습니다."_s :
                u"관리 정보 저장 및 설정 복원에 실패했습니다. 백업을 확인하십시오."_s);
            return;
        }
        liveErrors_.remove(id);
        updateLiveControls();

    }

    void finishComment()
    {
        for (auto* widget = QApplication::focusWidget(); widget && widget != this; widget = widget->parentWidget())
            if (auto* note = dynamic_cast<CommentText*>(widget))
            {
                if (isAncestorOf(note)) note->finish();
                break;
            }
    }

    void select(const QString& key)
    {
        const bool changed = key_ != key;
        if (changed) finishComment();
        key_ = key;
        detailControls_->setVisible(!key.isEmpty());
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
        registration_->setVisible(!registration_->text().isEmpty());
        if (changed)
        {
            renderedNodes_ = {};
            nodes_ = draft().value("nodes").toArray();
            undo_.clear();
            redo_.clear();
            rebuildNodes();
            rebuildDevicePresets();
        }
    }

    QJsonObject draft() const { return data_.value("devices").toObject().value(key_).toObject(); }
    void updateDraft(const QString& field, const QJsonValue& value)
    {
        if (key_.isEmpty()) return;
        auto devices = data_.value("devices").toObject();
        auto entry = draft();
        if (field == "nodes" || field == "preset") entry.remove("bundlePending");
        const bool audioChanged = field == "preset" ||
            (field == "nodes" && audioNodes(entry.value(field).toArray()) != audioNodes(value.toArray()));
        entry[field] = value;
        devices[key_] = entry;
        data_["devices"] = devices;
        if (save() && audioChanged) queueApply();
    }

    void change(const QJsonArray& next, bool rebuild = true, bool continuous = false)
    {
        if (key_.isEmpty() || next == nodes_) return;
        const bool gesture = continuous && QApplication::mouseButtons().testFlag(Qt::LeftButton);
        if (!gesture || !gestureUndo_)
        {
            if (undo_.size() == 50) undo_.removeFirst();
            undo_.append(nodes_);
        }
        gestureUndo_ = gesture;
        redo_.clear();
        nodes_ = next;
        updateDraft("nodes", nodes_);
        if (rebuild) rebuildNodes();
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

    QJsonObject readImportedPreset(const QString& path)
    {
        if (QFileInfo(path).suffix().compare("txt", Qt::CaseInsensitive) == 0)
        {
            auto nodes = ui::importFile(path);
            if (nodes.isEmpty()) return {};
            const auto source = nodes.takeAt(0).toObject();
            return {{"nodes", nodes}, {"sourceBytes", source.value("sourceBytes")},
                {"sourcePath", source.value("sourcePath")}};
        }
        const auto incoming = readJson(path).object();
        if (incoming.value("version").toInt() != 1) return {};
        auto preset = incoming.value("preset").toObject();
        if (!preset.value("nodes").isArray()) return {};
        preset.remove("savePath");
        preset.remove("saveHash");
        auto nodes = preset.value("nodes").toArray();
        for (qsizetype i = nodes.size(); i > 0;)
        {
            const auto node = nodes.at(--i).toObject();
            if (node.contains("sourceBytes") && node.contains("sourcePath") && node.value("kind").toInt() == 11)
            {
                preset["sourceBytes"] = node.value("sourceBytes");
                preset["sourcePath"] = node.value("sourcePath");
                nodes.removeAt(i);
            }
        }
        preset["nodes"] = nodes;
        QJsonObject imported{{"presets", QJsonObject{{"imported", preset}}}};
        ui::migrateLegacyVst(imported);
        return imported.value("presets").toObject().value("imported").toObject();
    }

    void importApo()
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

    void rebuildNodes()
    {
        auto* panel = static_cast<QVBoxLayout*>(nodePanel_->layout());
        auto* scroll = nodeScroll_->verticalScrollBar();
        const auto position = scroll->value();
        nodeScroll_->setUpdatesEnabled(false);
        auto discard = [panel](int index) {
            auto* item = panel->takeAt(index);
            item->widget()->hide();
            item->widget()->deleteLater();
            delete item;
        };
        while (panel->count() > nodes_.size()) discard(panel->count() - 1);
        for (int i = 0; i < nodes_.size(); ++i)
        {
            if (i < panel->count())
            {
                if (i < renderedNodes_.size() && renderedNodes_.at(i) == nodes_.at(i)) continue;
                discard(i);
            }
            const auto node = nodes_[i].toObject();
            const int kind = node.value("kind").toInt(11);
            auto* card = new QWidget;
            card->setObjectName("node");
            auto* outer = new QVBoxLayout(card);
            outer->setContentsMargins(8, 6, 8, 6);
            auto* header = new QHBoxLayout;
            auto* handle = new DragHandle(i, nodePanel_);
            header->addWidget(handle);
            if (kind == 10)
            {
                card->setObjectName("commentNode");
                auto* note = new CommentText(node.value("text").toString(), card);
                auto* remove = new QToolButton;
                remove->setIcon(ui::glyph(ui::Glyph::remove));
                remove->setToolTip(u"주석 삭제"_s);
                remove->setAccessibleName(remove->toolTip());
                header->addWidget(note, 1);
                header->addWidget(remove, 0, Qt::AlignTop);
                outer->addLayout(header);
                note->saved = [this, i](const QString& text) {
                    if (i >= nodes_.size() || nodes_.at(i).toObject().value("kind").toInt() != 10) return;
                    auto next = nodes_;
                    auto entry = next.at(i).toObject();
                    entry["text"] = text;
                    next.replace(i, entry);
                    change(next, false);
                    if (i < renderedNodes_.size()) renderedNodes_.replace(i, entry);
                };
                connect(remove, &QToolButton::clicked, this, [this, i] {
                    auto next = nodes_;
                    next.removeAt(i);
                    change(next);
                });
                panel->insertWidget(i, card);
                continue;
            }
            auto* enabled = new ui::ToggleSwitch;
            enabled->setProperty("nodeControl", true);
            enabled->setChecked(node.value("enabled").toBool(true));
            enabled->setAccessibleName(u"노드 활성 상태"_s);
            header->addWidget(enabled);
            const auto title = node.value("name").toString(kinds.value(kind, kinds.last()));
            auto* name = new QLabel(title);
            name->setProperty("nodeTitle", true);
            name->setProperty("inactive", !enabled->isChecked());
            connect(enabled, &QCheckBox::toggled, name, [name](bool on) {
                name->setProperty("inactive", !on);
                name->style()->unpolish(name);
                name->style()->polish(name);
            });
            name->setTextFormat(Qt::PlainText);
            header->addWidget(name);
            header->addWidget(new ui::HelpButton(ui::nodeHelp(kind, node.value("pluginFile").toString())));
            auto* value = new QLabel(ui::nodeSummary(node));
            value->setTextFormat(Qt::PlainText);
            value->setProperty("muted", true);
            if (kind != 8) header->addWidget(value);
            else value->hide();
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
                auto updated = nodes_.at(i).toObject();
                updated["expanded"] = !expanded;
                nodes_.replace(i, updated);
                updateDraft("nodes", nodes_);
                rebuildNodes();
            });
            connect(enabled, &QCheckBox::toggled, this, [this, i](bool checked) {
                auto next = nodes_;
                auto updated = next.at(i).toObject();
                updated["enabled"] = checked;
                next.replace(i, updated);
                change(next, false);

            });
            menu->addAction(ui::glyph(ui::Glyph::edit), u"이름 변경"_s, this, [this, i, node, title] {
                bool ok = false;
                const auto name = QInputDialog::getText(this, u"이름 변경"_s, u"노드 이름"_s, QLineEdit::Normal, title, &ok);
                if (!ok || name.trimmed().isEmpty()) return;
                auto updated = nodes_.at(i).toObject();
                updated["name"] = clipName(name);
                replace(i, updated);
            });
            menu->addAction(ui::glyph(ui::Glyph::copy), u"복제"_s, this, [this, i, node] {
                auto next = nodes_;
                next.insert(i + 1, nodes_.at(i));
                change(next);
            });
            menu->addAction(ui::glyph(ui::Glyph::copy), u"복사"_s, this, [this, i] {
                auto* mime = new QMimeData;
                mime->setData("application/x-personalapo-node", QJsonDocument(nodes_.at(i).toObject()).toJson());
                QApplication::clipboard()->setMimeData(mime);
            });
            menu->addAction(ui::glyph(ui::Glyph::up), u"위로 이동"_s, this, [this, i] { moveNode(i, i - 1); });
            menu->addAction(ui::glyph(ui::Glyph::down), u"아래로 이동"_s, this, [this, i] { moveNode(i, i + 2); });
            menu->addAction(ui::glyph(ui::Glyph::remove), u"삭제"_s, this, [this, i] {
                auto next = nodes_;
                next.removeAt(i);
                change(next);
            });
            card->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(card, &QWidget::customContextMenuRequested, menu, [card, menu](const QPoint& position) {
                menu->popup(card->mapToGlobal(position));
            });
            if (expanded) nodeDetails(outer, i, kind, node, value);
            panel->insertWidget(i, card);
        }
        renderedNodes_ = nodes_;
        panel->activate();
        nodeScroll_->widget()->layout()->activate();
        scroll->setValue(position);
        nodeScroll_->setUpdatesEnabled(true);
    }

    void vstDetails(QVBoxLayout* layout, int index, const QJsonObject& node)
    {
        const auto plugin = node.value("pluginFile").toString();
        const auto path = ui::trustedPluginPath(plugin);
        auto* select = new QPushButton(ui::glyph(ui::Glyph::folder), u"파일 선택"_s);
        select->setToolTip(path.isEmpty() ? plugin : QDir::toNativeSeparators(path));
        connect(select, &QPushButton::clicked, this, [this, index] {
            const auto root = ui::protectedVstRoot();
            if (root.isEmpty()) { QMessageBox::warning(this, "personalAPO", u"개발용 APO 설치를 확인하세요."_s); return; }
            const auto chosen = QFileDialog::getOpenFileName(this, u"VST2 x64 DLL 선택"_s, root, "VST2 (*.dll)");
            if (chosen.isEmpty()) return;
            const auto file = QDir(root).relativeFilePath(chosen);
            if (ui::trustedPluginPath(file).isEmpty())
            {
                QMessageBox::warning(this, "personalAPO", u"보호된 VSTPlugins 폴더의 x64 DLL을 선택하세요."_s);
                return;
            }
            auto updated = nodes_.at(index).toObject();
            if (updated.value("pluginFile").toString() != file) updated.remove("pluginState");
            updated["pluginFile"] = file;
            updated["name"] = QFileInfo(file).completeBaseName();
            replace(index, updated);
        });
        const auto store = [this, index, plugin](const QString& state) {
            if (index >= nodes_.size() || !ui::validPluginState(state)) return;
            auto next = nodes_;
            auto updated = next.at(index).toObject();
            if (updated.value("pluginFile").toString() != plugin) return;
            updated["pluginState"] = state;
            next.replace(index, updated);
            change(next, false, true);
        };
        if (!path.isEmpty() && ui::validPluginState(node.value("pluginState").toString()))
        {
            if (auto* editor = ui::inlineVst(path, node.value("pluginState").toString(), store))
                layout->addWidget(editor, 0, Qt::AlignLeft);
        }
        else
        {
            auto* settings = new QPushButton(ui::glyph(ui::Glyph::settings), u"플러그인 설정 열기"_s);
            settings->setObjectName("vstSettings");
            settings->setEnabled(!plugin.isEmpty());
            layout->addWidget(settings, 0, Qt::AlignLeft);
            connect(settings, &QPushButton::clicked, this, [this, plugin, path] {
                QMessageBox::warning(this, "personalAPO", path.isEmpty()
                    ? u"보호 경로에서 호환되는 VST2 x64 DLL을 찾지 못했습니다: %1"_s.arg(plugin)
                    : u"저장된 VST 파라미터 또는 ChunkData 형식이 유효하지 않습니다."_s);
            });
        }
        auto* row = new QHBoxLayout;
        const auto shownPath = QDir::toNativeSeparators(path.isEmpty() ? plugin : path);
        class ElidePath final : public QLabel
        {
        public:
            using QLabel::QLabel;
        protected:
            void paintEvent(QPaintEvent*) override
            {
                QPainter painter(this);
                painter.setPen(palette().color(foregroundRole()));
                painter.drawText(contentsRect(), Qt::AlignVCenter,
                    fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
            }
        };
        // Keep the path's full text for accessibility while painting only what fits.
        auto* pathLabel = new ElidePath(shownPath.isEmpty() ? u"선택한 파일 없음"_s : shownPath);
        pathLabel->setObjectName("vstPath");
        pathLabel->setTextFormat(Qt::PlainText);
        pathLabel->setToolTip(shownPath);
        pathLabel->setAccessibleName(shownPath);
        pathLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        row->addWidget(pathLabel, 1);
        row->addWidget(select);
        layout->addLayout(row);
    }

    void nodeDetails(QVBoxLayout* layout, int index, int kind, const QJsonObject& node, QLabel* summary)
    {
        if (auto* editor = ui::inlineEditor(node, ui::installedConfigPath(),
            [this, index, summary, owner = layout->parentWidget()](const QJsonObject& edited) {
                if (owner->isHidden() || index >= nodes_.size()) return;
                auto next = nodes_;
                auto latest = next.at(index).toObject();
                latest["editorParameters"] = edited.value("editorParameters");
                if (latest.contains("text")) latest["legacyText"] = latest.take("text");
                next.replace(index, latest);
                change(next, false, true);
                summary->setText(ui::nodeSummary(latest));
            }))
        {
            layout->addWidget(editor);
            return;
        }
        if (kind == 8) vstDetails(layout, index, node);
        else if (kind == 4)
        {
            auto* button = new QPushButton(u"대상 채널 선택"_s);
            layout->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, index, node] {
                QDialog dialog(this);
                dialog.setWindowTitle(u"채널 선택"_s);
                auto* rows = new QVBoxLayout(&dialog);
                rows->addWidget(new QLabel(u"선택 항목이 없으면 전체 채널을 사용합니다."_s));
                QList<QCheckBox*> options;
                for (const auto& name : ui::standardChannels())
                {
                    auto* item = new ui::KeyboardCheckBox(name);
                    item->setChecked(node.value("channels").toArray().contains(QJsonValue(name)));
                    rows->addWidget(item);
                    options.push_back(item);
                }
                auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                rows->addWidget(buttons);
                connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                if (dialog.exec() != QDialog::Accepted) return;
                QJsonArray channels;
                for (auto* option : options)
                    if (option->isChecked()) channels.append(option->text());
                auto updated = node;
                updated["channels"] = channels;
                if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                replace(index, updated);
            });
        }
        else if (kind == 5)
        {
            layout->addWidget(new QLabel(u"행은 대상, 열은 입력입니다. 모두 0인 행은 변경하지 않습니다."_s));
            const auto& channels = ui::standardChannels();
            const int count = static_cast<int>(channels.size());
            auto* matrix = new QTableWidget(count, count);
            matrix->setHorizontalHeaderLabels(channels);
            matrix->setVerticalHeaderLabels(channels);
            matrix->horizontalHeader()->setMinimumSectionSize(44);
            matrix->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            matrix->setMinimumHeight(220);
            layout->addWidget(matrix);
            const auto current = node.value("matrix").toObject();
            for (int row = 0; row < count; ++row)
                for (int column = 0; column < count; ++column)
                {
                    const auto target = channels.at(row);
                    const auto source = channels.at(column);
                    const auto value = current.value(target).toObject().value(source).toDouble();
                    auto* coefficient = number(-100, 100, value);
                    coefficient->setDecimals(6);
                    coefficient->setValue(value);
                    coefficient->setSingleStep(0.01);
                    coefficient->setKeyboardTracking(true);
                    matrix->setCellWidget(row, column, coefficient);
                    connect(coefficient, &QDoubleSpinBox::valueChanged, this, [this, index, target, source](double gain) {
                        auto next = nodes_;
                        auto updated = next.at(index).toObject();
                        auto routing = updated.value("matrix").toObject();
                        auto inputs = routing.value(target).toObject();
                        if (gain != 0) inputs[source] = gain;
                        else inputs.remove(source);
                        if (inputs.isEmpty()) routing.remove(target);
                        else routing[target] = inputs;
                        updated.remove("importedCopy");
                        updated["matrix"] = routing;
                        if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                        next.replace(index, updated);
                        change(next, false, true);
                    });
                }
        }
        else if ((kind == 1 || kind == 3) && !node.contains("text"))
        {
            const auto filters = node.value("filters").toArray();
            const auto editList = [this, index](auto edit, bool rebuild = true, bool continuous = false) {
                auto next = nodes_;
                auto latest = next.at(index).toObject();
                auto filters = latest.value("filters").toArray();
                edit(filters);
                latest["filters"] = filters;
                next.replace(index, latest);
                change(next, rebuild, continuous);
            };
            ResponsePlot* plot = nullptr;
            if (kind == 1)
            {
                plot = new ResponsePlot(filters, layout->parentWidget());
                plot->pointDeleted = [editList](int row) {
                    editList([&](QJsonArray& next) { if (row >= 0 && row < next.size()) next.removeAt(row); });
                };
                layout->addWidget(plot);
            }
            QList<QWidget*> editors;
            const auto add = [editList](int type, double hz, double gain) {
                editList([&](QJsonArray& next) {
                    next.append(ui::newFilter(type, hz, gain));
                });
            };
            if (kind == 1 || filters.isEmpty())
            {
                const auto chooseType = [this, add](double hz, double gain) {
                    QMenu menu(this);
                    for (int type = 0; type < filterNames.size(); ++type)
                        menu.addAction(filterNames[type], this, [add, type, hz, gain] { add(type, hz, gain); });
                    menu.exec(QCursor::pos());
                };
                if (plot) plot->pointAdded = chooseType;
                auto* addFilter = new QPushButton(ui::glyph(ui::Glyph::add), u"필터 추가"_s);
                connect(addFilter, &QPushButton::clicked, this, [chooseType] { chooseType(1000, 0); });
                layout->addWidget(addFilter, 0, Qt::AlignLeft);
            }
            auto* filterPanel = new NodePanel;
            auto* filterRows = new QVBoxLayout(filterPanel);
            filterRows->setContentsMargins(0, 0, 0, 0);
            filterRows->setSpacing(5);
            layout->addWidget(filterPanel);
            filterPanel->moved = [editList, count = filters.size()](int from, int to) {
                if (from < 0 || from >= count || to < 0 || to > count || from == to || from + 1 == to) return;
                editList([&](QJsonArray& next) { next.insert(to > from ? to - 1 : to, next.takeAt(from)); });
            };
            for (int row = 0; row < filters.size(); ++row)
            {
                const auto filter = filters.at(row).toObject();
                auto* filterCard = new QWidget;
                filterCard->setObjectName("filterCard");
                auto* filterLayout = new QVBoxLayout(filterCard);
                filterLayout->setContentsMargins(8, 5, 8, 7);
                filterLayout->setSpacing(4);
                auto* actions = new QHBoxLayout;
                auto* enabled = new ui::ToggleSwitch;
                const auto type = filter.value("type").toInt(5);
                enabled->setAccessibleName(filterNames.value(type) + u" 활성화"_s);
                enabled->setChecked(filter.value("enabled").toBool(true));
                actions->addWidget(enabled);
                actions->addWidget(new QLabel(filterNames.value(type)));
                connect(enabled, &QCheckBox::clicked, this, [editList, row, plot](bool on) {
                    editList([&](QJsonArray& next) {
                        auto entry = next.at(row).toObject();
                        entry["enabled"] = on;
                        next.replace(row, entry);
                        if (plot) plot->setFilters(next);
                    }, false);
                });
                actions->addStretch();
                auto* remove = new QToolButton;
                remove->setIcon(ui::glyph(ui::Glyph::remove));
                remove->setToolTip(u"필터 삭제"_s);
                remove->setAccessibleName(remove->toolTip());
                actions->addWidget(remove);
                connect(remove, &QToolButton::clicked, this, [editList, row] {
                    editList([&](QJsonArray& next) { next.removeAt(row); });
                });
                if (kind == 1) actions->addWidget(new DragHandle(row, filterPanel));
                filterLayout->addLayout(actions);
                auto* editor = ui::inlineFilter(filter, [editList, row, plot, owner = layout->parentWidget()](const QJsonObject& edited) {
                    if (owner->isHidden()) return;
                    editList([&](QJsonArray& next) {
                        auto merged = next.at(row).toObject();
                        for (auto field = edited.begin(); field != edited.end(); ++field)
                            if (field.key() != "enabled") merged[field.key()] = field.value();
                        next.replace(row, merged);
                        if (plot) plot->setFilters(next);
                    }, false, true);
                });
                filterLayout->addWidget(editor);
                filterRows->addWidget(filterCard);
                editors.append(editor);
            }
            if (plot) plot->pointMoved = [editors](int row, double hz, double gain) {
                if (row < 0 || row >= editors.size()) return;
                auto* editor = editors.at(row);
                editor->findChild<QDoubleSpinBox*>("freqSpinBox")->setValue(hz);
                auto* gainControl = editor->findChild<QDoubleSpinBox*>("gainSpinBox");
                if (gainControl->isEnabled() && !gainControl->isHidden()) gainControl->setValue(gain);
            };
        }
        else
        {
            if (kind == 7 || kind == 8 || kind == 9)
            {
                auto* selectFile = new QPushButton(kind == 7 ? u"임펄스 응답 파일 선택"_s : u"참조 파일 선택 (초안)"_s);
                layout->addWidget(selectFile);
                connect(selectFile, &QPushButton::clicked, this, [this, index, node, kind] {
                    const auto path = QFileDialog::getOpenFileName(this, u"참조 파일"_s, {},
                        kind == 7 ? "Impulse (*.wav *.flac)" : kind == 8 ? "VST (*.dll)" : "APO (*.txt)");
                    if (path.isEmpty()) return;
                    auto updated = node;
                    const QString command = kind == 7 ? "Convolution: " : kind == 8 ? "VSTPlugin: Library " : "Include: ";
                    updated["referencePath"] = path;
                    updated["text"] = command + path;
                    replace(index, updated);
                });
            }
            if (kind == 9)
            {
                auto* fileEdit = new QPushButton(u"Include 복사본 편집"_s);
                layout->addWidget(fileEdit);
                connect(fileEdit, &QPushButton::clicked, this, [this, index, node] {
                    auto content = node.value("includeDraft").toString();
                    if (!node.contains("includeDraft"))
                    {
                        QFile file(node.value("referencePath").toString());
                        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
                        {
                            QMessageBox::warning(this, "personalAPO", u"먼저 읽을 수 있는 설정 파일을 선택하세요."_s);
                            return;
                        }
                        content = QString::fromUtf8(file.readAll());
                    }
                    bool ok = false;
                    const auto draft = QInputDialog::getMultiLineText(this, u"Include 초안"_s,
                        u"원본 파일은 변경되지 않습니다."_s, content, &ok);
                    if (!ok) return;
                    auto updated = node;
                    updated["includeDraft"] = draft;
                    replace(index, updated);
                });
            }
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

    QJsonObject presets() const { return data_.value("presets").toObject(); }
    void rebuildDevicePresets()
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

    void rebuildPresets()
    {
        rebuildDevicePresets();
        programs_->refresh();
    }

    QString currentPreset() const
    {
        return draft().value("preset").toString();
    }

    bool storePresets(const QJsonObject& all)
    {
        data_["presets"] = all;
        const bool stored = save();
        rebuildPresets();
        return stored;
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

    void switchPreset(const QString& name)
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

    void addPresetActions(QMenu* menu)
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

    void savePresetFile(bool saveAs)
    {
        const auto selected = currentPreset();
        auto all = presets();
        const bool hasSelection = !selected.isEmpty() && all.contains(selected);
        saveAs = saveAs || !hasSelection;
        auto preset = hasSelection ? all.value(selected).toObject() : QJsonObject{};
        const auto name = saveAs ? newPresetName() : selected;
        if (name.isEmpty()) return;
        auto path = saveAs ? QString{} : preset.value("savePath").toString();
        if (path.isEmpty())
        {
            const auto folder = dataDirectory() + "/presets";
            if (!QDir().mkpath(folder))
            {
                QMessageBox::warning(this, "personalAPO", u"프리셋 폴더를 만들 수 없습니다."_s);
                return;
            }
            path = folder + '/' + QString::fromLatin1(ui::configHash(name.toUtf8())) + ".txt";
            if (QFileInfo::exists(path))
                path = folder + '/' + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".txt";
        }
        else
        {
            const auto previous = ui::readConfig(path);
            if (!previous.error.isEmpty() || ui::configHash(previous.bytes) != preset.value("saveHash").toString().toLatin1())
            {
                QMessageBox::warning(this, "personalAPO", u"원본 파일이 변경되었습니다. 다른 이름으로 저장하세요."_s);
                return;
            }
        }
        const QFileInfo dest(path);
        const QFileInfo live(ui::installedConfigPath());
        if (!live.filePath().isEmpty() && (dest.absoluteFilePath().compare(live.absoluteFilePath(), Qt::CaseInsensitive) == 0 ||
            (!dest.canonicalFilePath().isEmpty() && dest.canonicalFilePath().compare(live.canonicalFilePath(), Qt::CaseInsensitive) == 0)))
        {
            QMessageBox::warning(this, "personalAPO", u"현재 적용 중인 config.txt와 다른 경로를 선택하세요."_s);
            return;
        }
        preset["nodes"] = nodes_;
        const auto result = ui::exportPresetText(preset, path);
        QSaveFile file(path);
        if (!result.error.isEmpty() || !file.open(QIODevice::WriteOnly) ||
            file.write(result.bytes) != result.bytes.size() || !file.commit())
        {
            QMessageBox::warning(this, "personalAPO", result.error.isEmpty() ? u"프리셋을 저장하지 못했습니다."_s : result.error);
            return;
        }
        preset["savePath"] = path;
        preset["saveHash"] = QString::fromLatin1(ui::configHash(result.bytes));
        all[name] = preset;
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

    QString backupDirectory() const { return QFileInfo(documentPath_).absolutePath() + "/config-backups"; }

    void restoreOriginal()
    {
        if (applyInFlight_ || !pendingApplies_.isEmpty())
        {
            QMessageBox::warning(this, "personalAPO", u"설정 적용이 끝난 뒤 다시 복원하세요."_s);
            return;
        }
        const auto live = data_.value("liveConfig").toObject();
        const auto path = ui::installedConfigPath();
        const auto originalHash = live.value("originalHash").toString().toLatin1();
        const auto expected = live.value("hash").toString().toLatin1();
        const auto fail = [this](const QString& message) { QMessageBox::warning(this, "personalAPO", message); };
        if (!writable_ || path.isEmpty() || live.value("path").toString() != path || originalHash.size() != 64 ||
            QByteArray::fromHex(originalHash).toHex() != originalHash || expected.size() != 64)
        {
            fail(u"이 UI가 처음 적용할 때 보관한 원본을 확인할 수 없습니다."_s);
            return;
        }
        const auto original = ui::readConfig(backupDirectory() + '/' + QString::fromLatin1(originalHash) + ".txt");
        const auto current = ui::readConfig(path);
        if (!original.error.isEmpty() || !current.error.isEmpty() || ui::configHash(original.bytes) != originalHash ||
            ui::configHash(current.bytes) != expected)
        {
            fail(u"원본 백업 또는 현재 설정의 내용이 달라 복원을 중단했습니다."_s);
            return;
        }
        if (QMessageBox::question(this, "personalAPO", u"personalAPO가 처음 적용하기 전 설정으로 복원할까요?"_s,
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (ui::installedConfigPath() != path) { fail(u"설정 경로가 변경되었습니다."_s); return; }
        const auto result = ui::replaceConfig(path, backupDirectory(), current.bytes, original.bytes, true, originalHash);
        if (!result.isEmpty()) { fail(result); return; }
        data_.remove("liveConfig");
        save();
        updateLiveControls();
    }

    void applyEditorTheme()
    {
        ui::applyTheme(*this, dark_);
        // A one-byte preference also works while the editor is closed.
        const auto path = dataDirectory() + "/tray-theme";
        const QByteArray mode = dark_ ? "D" : "L";
        QFile previous(path);
        if (previous.open(QIODevice::ReadOnly) && previous.read(2) == mode) return;
        previous.close();
        QSaveFile output(path);
        if (output.open(QIODevice::WriteOnly) && output.write(mode) == 1) output.commit();
    }

    void createSettingsPage()
    {
        auto* area = new QScrollArea;
        area->setWidgetResizable(true);
        auto* page = new QWidget;
        auto* layout = new QVBoxLayout(page);
        auto section = [&](const QString& title) {
            layout->addWidget(heading(title));
            auto* card = new QWidget;
            card->setObjectName("filterCard");
            auto* form = new QFormLayout(card);
            form->setVerticalSpacing(10);
            form->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
            layout->addWidget(card);
            return form;
        };
        auto* options = section(u"일반"_s);
        auto* appearance = section(u"외형"_s);
        theme_ = new QComboBox;
        theme_->addItems({"Light", "Dark"});
        appearance->addRow(u"테마"_s, theme_);
        auto* startup = new ui::ToggleSwitch;
        startup->setAccessibleName(u"Windows 로그인 시 Manager 실행"_s);
#ifdef Q_OS_WIN
        const auto managerExe = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/personalAPO.exe");
        const auto entry = '"' + managerExe + "\" --background";
        auto* startupSettings = new QSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            QSettings::NativeFormat, startup);
        constexpr auto startupKey = "personalAPO";
        startup->setChecked(startupSettings->contains(startupKey));
        connect(startup, &QCheckBox::clicked, this, [this, startup, startupSettings, entry, startupKey](bool on) {
            if (on) startupSettings->setValue(startupKey, entry);
            else startupSettings->remove(startupKey);
            startupSettings->sync();
            if (startupSettings->status() != QSettings::NoError)
            {
                startup->setChecked(startupSettings->contains(startupKey));
                QMessageBox::warning(this, "personalAPO", u"시작 프로그램 설정을 저장하지 못했습니다."_s);
            }
        });
#else
        startup->setEnabled(false);
#endif
        startup->setAccessibleName(u"Windows 로그인 시 personalAPO 백그라운드 실행"_s);
        options->addRow(u"Windows 로그인 시 백그라운드 실행"_s, startup);
        auto* confirmClose = new ui::ToggleSwitch;
        confirmClose->setAccessibleName(u"편집 창을 닫을 때 확인"_s);
        confirmClose->setChecked(data_.value("confirmClose").toBool());
        connect(confirmClose, &QCheckBox::clicked, this, [this](bool enabled) {
            data_["confirmClose"] = enabled;
            save();
        });
        options->addRow(u"편집 창을 닫을 때 확인"_s, confirmClose);
        options = section(u"복구"_s);
        dryRun_ = new ui::ToggleSwitch(u"자동 복구 검증 (Dry-run)"_s);
        dryRun_->setToolTip(u"복구 조건만 검증합니다. 실제 자동 복구는 준비 중입니다."_s);
        options->addRow(u"자동 복구"_s, dryRun_);
        connect(dryRun_, &QCheckBox::clicked, this, [this](bool enabled) {
            const auto reply = requestManager(enabled ? manager::EnableDryRun : manager::DisableDryRun);
            syncDryRun();
            if (reply == manager::Unavailable)
                QMessageBox::warning(this, "personalAPO", u"Manager에 연결할 수 없거나 설정을 저장하지 못했습니다."_s);
        });
        options = section(u"장치 및 APO 관리"_s);
        auto* manageDevices = new QPushButton(u"장치 관리"_s);
        connect(manageDevices, &QPushButton::clicked, this, [this] { openBatchDevices({}); });
        options->addRow(manageDevices);
        auto* path = new QLabel(QDir::toNativeSeparators(documentPath_));
        path->setWordWrap(true);
        path->setTextInteractionFlags(Qt::TextSelectableByMouse);
        options->addRow(u"초안 저장 경로"_s, path);
        options->addRow(u"버전"_s, new QLabel(u"Equalizer APO 1.4.2"_s));
        auto* installedPath = new QLabel(ui::installedConfigPath().isEmpty() ? u"확인되지 않음"_s : ui::installedConfigPath());
        installedPath->setWordWrap(true);
        installedPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
        options->addRow(u"APO 설정 경로"_s, installedPath);
        auto* backup = new QPushButton(u"첫 적용 전 원본 복원"_s);
        connect(backup, &QPushButton::clicked, this, [this] { restoreOriginal(); });
        options->addRow(u"APO 설정 백업 및 복원"_s, backup);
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
        tool(actions, u"이전 백업 정리"_s, [this] {
            if (QMessageBox::question(this, "personalAPO", u"최초 원본과 최신 일반 백업 5개를 보존하고 이전 백업을 정리할까요?"_s,
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
            const auto hash = data_.value("liveConfig").toObject().value("originalHash")
                .toString(data_.value("lastBackupOriginal").toString());
            const auto error = ui::cleanConfigBackups(backupDirectory(), hash.toLatin1());
            if (error.isEmpty()) statusBar()->showMessage(u"이전 백업 정리 완료"_s, 4000);
            else QMessageBox::warning(this, "personalAPO", error);
        });
        actions->addStretch();
        diagnosticLayout->addLayout(actions);
        area->setWidget(page);
        pages_->addWidget(area);
        connect(theme_, &QComboBox::activated, this, [this](int index) {
            dark_ = index == 1;
            data_["theme"] = dark_ ? "Dark" : "Light";
            applyEditorTheme();
            save();
        });
    }

    QJsonObject data_;
    QString documentPath_, snapshotPath_, preferred_, key_;
    ManagerSnapshot snapshot_;
    QFileSystemWatcher watcher_;
    QJsonArray nodes_, renderedNodes_;
    QScrollArea* nodeScroll_{};
    bool managerRequestedExit_{};
    QList<QJsonArray> undo_, redo_;
    bool dark_{}, writable_{}, pendingRefresh_{};
#ifdef Q_OS_WIN
    QWidget* caption_{};
    QToolButton* maximize_{};
#endif
    QStackedWidget* pages_{};
    QListWidget *outputs_{}, *inputs_{};
    ui::Programs* programs_{};
    QLabel *title_{}, *registration_{};
    QWidget* detailControls_{};
    QLabel* liveStatus_{};
    QCheckBox* dryRun_{};
    QTimer applyTimer_, backupIdle_;
    unsigned backupGeneration_{};
    std::optional<unsigned> backedGeneration_;
    bool gestureUndo_{};
    QHash<QString, QPair<bool, bool>> pendingApplies_;
    bool applyInFlight_{}, closeAfterApply_{};
    QString writingDevice_;
    bool writingEnabled_{};
    QHash<QString, QString> liveErrors_;
    QSet<QString> startupReconciled_;
    QHash<QString, QToolButton*> powerButtons_;
    QVBoxLayout* details_{};
    NodePanel* nodePanel_{};
    QComboBox *devicePresets_{}, *theme_{};
    QPlainTextEdit* diagnostics_{};
};
}

int main(int argc, char** argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    ui::installEditorLabels();
    ui::installStyle();
    ui::setSystemFont();
    app.setWindowIcon(QIcon(":/theme/app.png"));
    const auto directory = dataDirectory();
    if (directory.startsWith('/') || !QDir().mkpath(directory + "/Manager")) return 1;
    DWORD session{};
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const auto instance = QString("personalAPO.ui.%1.%2").arg(session).arg(qHash(directory));
    const bool launchedByManager = app.arguments().value(1) == "--managed";
    const auto request = app.arguments().value(launchedByManager ? 2 : 1);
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

#ifdef Q_OS_WIN
    if (!FindWindowW(manager::ManagerWindowClass, nullptr))
    {
        if (launchedByManager) return 0;
        const auto managerExe = QCoreApplication::applicationDirPath() + "/personalAPO.exe";
        if (!QProcess::startDetached(managerExe, {"--background"}, QCoreApplication::applicationDirPath()))
        {
            QMessageBox::warning(nullptr, "personalAPO", u"같은 폴더의 personalAPO.exe를 시작할 수 없습니다."_s);
            return 1;
        }
    }
#endif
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
#ifdef Q_OS_WIN
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!SetPropW(hwnd, manager::EditorWindowProperty, reinterpret_cast<HANDLE>(1))) return 1;
    if (const auto managerWindow = FindWindowW(manager::ManagerWindowClass, nullptr))
        PostMessageW(managerWindow, RegisterWindowMessageW(manager::UiMessageName), manager::EditorReady, 0);
    else if (launchedByManager) return 0;
#endif
    window.activate(request);
    const auto result = app.exec();
#ifdef Q_OS_WIN
    RemovePropW(hwnd, manager::EditorWindowProperty);
    if (window.managerRequestedExit())
        if (const auto managerWindow = FindWindowW(manager::ManagerWindowClass, nullptr))
            PostMessageW(managerWindow, RegisterWindowMessageW(manager::UiMessageName), manager::EditorClosed, 0);
#endif
    return result;
}
