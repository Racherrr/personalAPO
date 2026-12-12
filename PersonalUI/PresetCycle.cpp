#include "MainWindow.h"
#include "Theme.h"
#include "AuditionJournal.h"
#include "MigrationTransaction.h"
#include "Core/Presets/CyclePlan.h"
#include "Core/Settings/SettingsStore.h"
#include <QApplication>
#include <QCheckBox>
#include <QKeyEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTextEdit>
#include <QVBoxLayout>
#include <windows.h>
#include "Manager/CycleShortcut.h"

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
QString shortcutText(manager::CycleShortcut binding)
{
    const auto vk = binding.key();
    QStringList parts;
    if (binding.modifiers() & MOD_CONTROL) parts << "Ctrl";
    if (binding.modifiers() & MOD_ALT) parts << "Alt";
    if (binding.modifiers() & MOD_SHIFT) parts << "Shift";
    if (vk >= VK_F1 && vk <= VK_F24) parts << u"F%1"_s.arg(vk - VK_F1 + 1);
    else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) parts << u"Num %1"_s.arg(vk - VK_NUMPAD0);
    else if (vk >= VK_MULTIPLY && vk <= VK_DIVIDE)
        parts << u"Num %1"_s.arg(QStringLiteral("*+,-./").at(vk - VK_MULTIPLY));
    else if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        parts << QString(QChar(static_cast<ushort>(vk)));
    else if (vk)
    {
        const auto scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
        const auto flags = ((scan & 0xff) << 16) | ((scan & 0xff00) == 0xe000 ? (1u << 24) : 0u);
        wchar_t name[96]{};
        if (scan && GetKeyNameTextW(static_cast<LONG>(flags), name, ARRAYSIZE(name)))
            parts << QString::fromWCharArray(name);
        else parts << u"VK %1"_s.arg(vk);
    }
    return parts.join(" + ");
}

class ShortcutInput final : public QPushButton
{
public:
    manager::CycleShortcut binding;
    QLabel* hint{};
    ShortcutInput()
    {
        setAutoDefault(false);
        setCheckable(true);
        setFocusPolicy(Qt::StrongFocus);
        connect(this, &QPushButton::clicked, this, [this](bool active) {
            if (!active) return display(binding);
            setFocus();
            setText(u"키를 누르세요"_s);
            hint->setText(u"원하는 키 조합을 누르세요. Esc로 취소합니다."_s);
        });
    }

    void display(manager::CycleShortcut next)
    {
        binding = next;
        setChecked(false);
        setText(shortcutText(next));
        if (next.key() == VK_F12)
            hint->setText(u"F12는 다른 앱에도 전달되어 그 앱의 기능이 함께 실행될 수 있습니다."_s);
        else if (next.modifiers() == MOD_SHIFT)
            hint->setText(u"다른 앱에서 이 Shift 조합을 눌러도 프리셋이 바뀝니다."_s);
        else hint->setText(u"위 버튼을 클릭한 후 새 단축키를 누르세요."_s);
    }

protected:
    void focusOutEvent(QFocusEvent* event) override
    {
        if (isChecked()) display(binding);
        QPushButton::focusOutEvent(event);
    }

    bool event(QEvent* event) override
    {
        if (isChecked() && event->type() == QEvent::ShortcutOverride)
        {
            event->accept();
            return true;
        }
        if (isChecked() && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease))
        {
            auto* e = static_cast<QKeyEvent*>(event);
            if (e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab)
                return QPushButton::event(event);
            if (e->isAutoRepeat()) return true;
            if (e->key() == Qt::Key_Escape) { display(binding); return true; }
            const auto m = e->modifiers();
            const unsigned mods = (m & Qt::ControlModifier ? MOD_CONTROL : 0) |
                (m & Qt::AltModifier ? MOD_ALT : 0) | (m & Qt::ShiftModifier ? MOD_SHIFT : 0);
            if (e->key() == Qt::Key_Control || e->key() == Qt::Key_Alt || e->key() == Qt::Key_Shift)
            {
                const unsigned flag = e->key() == Qt::Key_Control ? MOD_CONTROL :
                    e->key() == Qt::Key_Alt ? MOD_ALT : MOD_SHIFT;
                const auto held = event->type() == QEvent::KeyPress ? mods | flag : mods & ~flag;
                setText(held ? shortcutText({held << 8}) + u" + …"_s : u"키를 누르세요"_s);
                return true;
            }
            if (event->type() == QEvent::KeyRelease) return true;
            const auto vk = e->nativeVirtualKey();
            const manager::CycleShortcut next{vk | (mods << 8)};
            if (vk > 255 || !next.valid() || (m & Qt::MetaModifier))
            {
                setText(u"다시 입력하세요"_s);
                hint->setText(m & Qt::MetaModifier ? u"Windows 키 조합은 지원하지 않습니다."_s :
                    mods ? u"지원하지 않는 조합입니다. 다른 키를 누르거나 Esc로 취소하세요."_s :
                    u"문자·숫자·방향키에는 Shift, Ctrl 또는 Alt를 함께 누르세요."_s);
                return true;
            }
            display(next);
            return true;
        }
        return QPushButton::event(event);
    }
};

void editOrder(QDialog& parent, QStringList& order)
{
    QDialog dialog(&parent);
    dialog.setObjectName("presetOrder");
    dialog.setWindowTitle(u"순환 순서 변경"_s);
    dialog.resize(344, parent.height());
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    layout->addWidget(new QLabel(u"끌어 놓거나 위로·아래로 이동하세요."_s));
    auto* list = new QListWidget;
    list->setObjectName("cycleSteps");
    list->setAccessibleName(dialog.windowTitle());
    list->setDragDropMode(QAbstractItemView::InternalMove);
    const auto power = glyphSize(Glyph::power, list->font());
    const auto grip = glyphSize(Glyph::grip, list->font());
    list->setIconSize(power.expandedTo(grip));
    layout->addWidget(list);
    for (const auto& item : order)
    {
        const bool off = item.isEmpty();
        auto* step = new QListWidgetItem(off ? u"EQ 꺼짐"_s : item, list);
        const auto icon = glyph(off ? Glyph::power : Glyph::grip);
        step->setIcon(QIcon(icon.pixmap(off ? power : grip, parent.devicePixelRatioF())));
        step->setData(Qt::UserRole, item);
        step->setFlags(step->flags() & ~Qt::ItemIsUserCheckable);
    }
    list->setCurrentRow(0);
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    for (int delta : {-1, 1})
    {
        auto* button = new QPushButton(delta < 0 ? u"위로"_s : u"아래로"_s);
        button->setObjectName(delta < 0 ? "cycleUp" : "cycleDown");
        button->setAutoDefault(false);
        row->addWidget(button);
        QObject::connect(button, &QPushButton::clicked, &dialog, [list, delta] {
            const int from = list->currentRow(), to = from + delta;
            if (from < 0 || to < 0 || to >= list->count()) return;
            list->insertItem(to, list->takeItem(from));
            list->setCurrentRow(to);
        });
    }
    row->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(u"확인"_s);
    buttons->button(QDialogButtonBox::Cancel)->setText(u"취소"_s);
    row->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const auto area = parent.screen()->availableGeometry();
    const auto anchor = parent.frameGeometry();
    const int width = dialog.width() + anchor.width() - parent.width();
    int x = anchor.right() + 12;
    if (x + width > area.right()) x = anchor.left() - width - 12;
    if (x < area.left() && area.width() >= width + anchor.width() + 12)
    {
        parent.move(area.left() + (area.width() - width - anchor.width() - 12) / 2, anchor.top());
        x = parent.frameGeometry().right() + 12;
    }
    dialog.move(qBound(area.left(), x, qMax(area.left(), area.right() - width)), anchor.top());
    if (dialog.exec() != QDialog::Accepted) return;
    order.clear();
    for (int i = 0; i < list->count(); ++i) order.append(list->item(i)->data(Qt::UserRole).toString());
}
}

void Window::configureCycle()
{
    if (!key_.startsWith("O:") || !writable_ || configurationReserved()) return;
    const auto id = key_;
    QDialog dialog(this);
    dialog.setObjectName("presetCycle");
    dialog.setWindowTitle(u"프리셋 순환 단축키"_s);
    auto* layout = new QVBoxLayout(&dialog);
    const manager::CycleShortcut current{readCycleShortcut()};
    const auto state = requestManager(manager::ReadCycle);
    if (!current.valid() || state == manager::Unavailable)
    {
        QMessageBox::warning(this, "personalAPO", u"Manager 단축키 설정을 읽지 못했습니다. 앱을 다시 실행하세요."_s);
        return;
    }
    auto* enabled = new QCheckBox(u"전역 단축키 사용 (모든 출력 장치)"_s);
    enabled->setChecked(current.enabled());
    layout->addWidget(enabled);
    auto* shortcutRow = new QHBoxLayout;
    layout->addLayout(shortcutRow);
    auto* key = new ShortcutInput;
    key->setObjectName("shortcutInput");
    key->setAccessibleName(u"순환 단축키 입력"_s);
    key->setMinimumHeight(32);
    key->setCursor(Qt::PointingHandCursor);
    shortcutRow->addWidget(key, 1);
    auto* reset = new QPushButton(u"기본값 (F13)"_s);
    reset->setAutoDefault(false);
    shortcutRow->addWidget(reset);
    key->hint = new QLabel;
    key->hint->setProperty("muted", true);
    key->hint->setWordWrap(true);
    layout->addWidget(key->hint);
    key->display(current);
    connect(reset, &QPushButton::clicked, &dialog, [key] { key->display({}); });
    if (state == manager::CycleConflict) key->hint->setText(u"사용 중인 단축키입니다. 다른 조합을 입력하세요."_s);
    dialog.resize(416, 462);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);
    auto* heading = new QHBoxLayout;
    auto* device = new QLabel;
    device->setTextFormat(Qt::PlainText);
    device->setObjectName("sectionTitle");
    device->setText(device->fontMetrics().elidedText(title_->text(), Qt::ElideRight, 245));
    device->setToolTip(title_->text());
    heading->addWidget(device, 1);
    auto* reorder = new QPushButton(glyph(Glyph::cycle), u"순서 변경"_s);
    reorder->setIconSize(glyphSize(Glyph::cycle, reorder->font()));
    reorder->setObjectName("presetOrderAction");
    reorder->setAutoDefault(false);
    heading->addWidget(reorder);
    layout->addLayout(heading);
    auto* choices = new QListWidget;
    choices->setAccessibleName(u"순환할 프리셋 선택"_s);
    choices->setObjectName("cycleChoices");
    layout->addWidget(choices);
    const auto library = presets();
    auto pending = cycleSteps(draft(), library);
    for (const auto& name : presetDisplayOrder(draft(), library))
    {
        if (name.isEmpty()) continue;
        auto* choice = new QListWidgetItem(name, choices);
        choice->setCheckState(pending.contains(name) ? Qt::Checked : Qt::Unchecked);
    }
    auto syncSelection = [&] {
        QStringList selected;
        for (int i = 0; i < choices->count(); ++i)
            if (choices->item(i)->checkState() == Qt::Checked) selected.append(choices->item(i)->text());
        auto order = pending;
        order.removeIf([&](const QString& name) { return !name.isEmpty() && !selected.contains(name); });
        for (const auto& name : selected)
            if (!order.contains(name)) order.insert(order.size() - (order.last().isEmpty() ? 1 : 0), name);
        return order;
    };
    const auto enableOrder = [&] { reorder->setEnabled(syncSelection().size() > 1); };
    connect(choices, &QListWidget::itemChanged, &dialog, enableOrder);
    enableOrder();
    connect(reorder, &QPushButton::clicked, &dialog, [&] {
        auto order = syncSelection();
        editOrder(dialog, order);
        pending = order;
    });
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(u"저장"_s);
    buttons->button(QDialogButtonBox::Cancel)->setText(u"취소"_s);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (id != key_ || !writable_ || configurationReserved()) return dialog.reject();
        if (library != presets()) return dialog.reject();
        const manager::CycleShortcut next{(key->binding.value & ~manager::CycleShortcut::Enabled) |
            (enabled->isChecked() ? manager::CycleShortcut::Enabled : 0u)};
        const auto reply = setCycleShortcut(next.value);
        if (reply != (next.enabled() ? manager::CycleOn : manager::CycleOff))
        {
            QMessageBox::warning(&dialog, "personalAPO", reply == manager::CycleConflict ?
                u"이 단축키는 사용할 수 없습니다. 다른 조합을 선택하세요."_s :
                u"Manager에 단축키 설정을 저장하지 못했습니다."_s);
            return;
        }
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    QJsonArray next;
    for (const auto& name : syncSelection())
        next.append(name.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(name));
    const auto previous = data_;
    auto devices = data_.value("devices").toObject();
    auto entry = draft();
    entry["cycle"] = next;
    devices[id] = entry;
    data_["devices"] = devices;
    if (id == key_ && save()) return;
    data_ = previous;
    if (setCycleShortcut(current.value) != (current.enabled() ? manager::CycleOn : manager::CycleOff))
        QMessageBox::warning(this, "personalAPO", u"단축키 복원에 실패했습니다. 설정을 확인하세요."_s);
}

void Window::cyclePreset()
{
    // A registered hotkey is delivered by Manager instead of a Qt key press.
    if (auto* dialog = QApplication::activeModalWidget(); dialog && dialog->objectName() == "presetCycle")
    {
        if (auto* input = dynamic_cast<ShortcutInput*>(QApplication::focusWidget()); input && input->isChecked())
        {
            const manager::CycleShortcut registered{readCycleShortcut()};
            if (registered.valid() && registered.enabled() && registered.key() != VK_F12)
                input->display(registered);
        }
        return;
    }
    if (!workspace_) data_ = readJson(documentPath_).object();
    const auto directory = QFileInfo(documentPath_).absolutePath();
    auto* focus = QApplication::focusWidget();
    const auto blocked = [this](const QString& reason) { showCycleNotice(u"프리셋 전환 보류"_s, reason); };
    if (requestManager(manager::ReadCycle) != manager::CycleOn)
        return blocked(u"프리셋 순환 단축키 설정을 확인하세요."_s);
    if (configurationReserved() || QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
        live_.applyInFlight || live_.closeAfterApply || !live_.pendingApplies.isEmpty() ||
        (workspace_ && !writable_) || hasMigrationJournal(directory) || AuditionJournal::exists(directory + "/eq-audition.json"))
        return blocked(u"편집 또는 적용 작업을 마친 뒤 다시 시도하세요."_s);
    if (data_.value("version").toInt() != 1) return blocked(u"장치 설정을 먼저 저장하세요."_s);
    auto plan = planCycle(data_, readManager(snapshotPath_));
    if (!plan.error.isEmpty()) return blocked(plan.error);
    if (plan.output.key == key_ && (QApplication::mouseButtons() || qobject_cast<QLineEdit*>(focus) ||
        qobject_cast<QTextEdit*>(focus) || qobject_cast<QPlainTextEdit*>(focus)))
        return blocked(u"입력을 마친 뒤 다시 시도하세요."_s);
    const auto error = commitCycle(plan, data_, documentPath_, snapshotPath_);
    if (!error.isEmpty()) return blocked(error);
    data_ = plan.document;
    if (workspace_)
    {
        live_.liveErrors.remove(plan.output.key);
        if (plan.enabled && key_ == plan.output.key)
        {
            nodes_ = draft().value("nodes").toArray();
            history_.reset();
            rebuildNodes();
            rebuildDevicePresets();
        }
        updateLiveControls();
    }
    showCycleNotice(plan.name, u"%1 / %2   ·   %3"_s.arg(plan.index + 1).arg(plan.count).arg(plan.output.name));
}

class CycleNotice final : public QLabel
{
public:
    using QLabel::QLabel;
    QPalette colors;

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(colors.color(QPalette::Base));
        auto edge = colors.color(QPalette::Accent);
        const auto base = colors.color(QPalette::Base);
        if (base.lightness() > 128)
            edge = QColor::fromRgbF((base.redF() * 3 + edge.redF()) / 4,
                (base.greenF() * 3 + edge.greenF()) / 4, (base.blueF() * 3 + edge.blueF()) / 4);
        painter.setPen(edge);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
        painter.end();
        QLabel::paintEvent(event);
    }
};

void Window::hideCycleNotice()
{
    if (cycleNotice_) cycleNotice_->hide();
}

void Window::showCycleNotice(const QString& title, const QString& detail)
{
    if (!cycleNotice_)
    {
        cycleNotice_ = new CycleNotice(this, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
            Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        cycleNotice_->setAttribute(Qt::WA_ShowWithoutActivating);
        cycleNotice_->setAttribute(Qt::WA_TranslucentBackground);
        cycleNotice_->setAttribute(Qt::WA_TransparentForMouseEvents);
        cycleNotice_->setAttribute(Qt::WA_QuitOnClose, false);
        cycleNotice_->setTextFormat(Qt::RichText);
        cycleNotice_->setObjectName("cycleNotice");
        cycleNotice_->setStyleSheet("QLabel { background:transparent; padding:15px 21px; border:none; font-size:14px; }");
    }
    const auto colors = editorPalette(data_.value("theme").toString() == "Dark");
    cycleNotice_->colors = colors;
    auto* screen = QApplication::primaryScreen();
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &monitor))
        for (auto* candidate : QApplication::screens())
            if (candidate->name() == QString::fromWCharArray(monitor.szDevice)) screen = candidate;
    const auto area = screen->availableGeometry();
    auto elide = [&](const QString& text) {
        return cycleNotice_->fontMetrics().elidedText(text.simplified(), Qt::ElideRight,
            qMin(410, (area.width() - 96) / 2)).toHtmlEscaped();
    };
    cycleNotice_->setText(u"<b style='font-size:19px;color:%1'>%2</b><br><span style='color:%3'>%4</span>"_s.arg(
        colors.color(QPalette::Text).name(), elide(title), colors.color(QPalette::Accent).name(), elide(detail)));
    cycleNotice_->adjustSize();
    cycleNotice_->move(area.right() - cycleNotice_->width() - 24, area.top() + 24);
    cycleNotice_->show();
    cycleTimer_.start(1500);
}
}
