#include "MainWindow.h"
#include "Core/Settings/SettingsStore.h"
#include "EditorLabels.h"
#include "Core/Config/ApoConfig.h"
#include "Theme.h"
#include <QApplication>
#include <QDir>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QDialog>
#include <QScreen>
#include <QScrollBar>
#include <QFileDialog>
#include <QWinEventNotifier>
#include "Manager/BootState.h"
#include "Manager/BootBenchmark.h"
#include <shellapi.h>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace ui
{
void Window::syncRecoveryMode()
{
    if (!recoveryMode_) return;
    const auto reply = requestManager(manager::ReadMode);
    const QSignalBlocker blocker(recoveryMode_);
    recoveryMode_->setEnabled(!recoveryModePending_ &&
        (reply == manager::ModeBoot || reply == manager::ModeOff || reply == manager::ModeApproval));
    recoveryMode_->setCurrentIndex(reply == manager::ModeBoot ? 2 :
        reply == manager::ModeApproval ? 1 : reply == manager::ModeOff ? 0 : -1);
}

void Window::changeRecoveryMode(int mode)
{
    if (recoveryModePending_) return;
    const auto current = requestManager(manager::ReadMode);
    const bool enable = mode == 2;
    const auto finish = [this, mode](DWORD error) {
        recoveryModePending_ = false;
        if (!error)
        {
            const auto result = requestManager(mode == 1 ? manager::ApprovalMode : manager::DisableMode);
            if (result == manager::Unavailable) error = ERROR_WRITE_FAULT;
            requestManager(manager::RefreshStatus);
        }
        syncRecoveryMode();
        if (!error || error == ERROR_CANCELLED) return;
        QString message;
        using namespace manager::boot;
        if (error == noTargets || error == ERROR_NOT_FOUND)
            message = u"복구 대상으로 지정된 출력이 없습니다. 장치 관리에서 출력의 등록 상태를 확인하세요."_s;
        else if (error == busyState)
            message = u"이전 복구 또는 장치 이전이 끝나지 않았습니다. 수동 복구에서 상태를 확인하세요."_s;
        else if (error == runtimeMissing)
            message = u"APO 설치 경로, 전역 등록 또는 설정 파일을 확인할 수 없습니다."_s;
        else if (error == unavailable)
            message = u"활성 출력 장치 목록을 읽지 못했습니다. 장치를 연결한 뒤 다시 시도하세요."_s;
        else if (error == mismatch)
            message = u"활성 출력과 저장된 장치 또는 APO 등록 위치가 일치하지 않습니다."_s;
        else if (error == invalidReceipt)
            message = u"현재 계정의 장치 식별 정보와 복구 기록을 대조할 수 없습니다. 장치 관리에서 복구 기록을 확인하세요."_s;
        else if (error == conflictingFx)
            message = u"기존 음향 효과를 안전하게 보존할 수 있는지 확인하지 못했습니다. 자동 복구를 보류합니다."_s;
        else if (error == invalidPolicy)
            message = u"복구 대상이 중복되거나 허용 개수(16개)를 넘었습니다."_s;
        else if (error == ERROR_FILE_NOT_FOUND || error == static_cast<DWORD>(manager::RepairResult::invalidRequest))
            message = u"부팅 복구를 사용하려면 보호된 복구 도구를 먼저 업데이트하세요."_s;
        else if (error == ERROR_BUSY)
            message = u"다른 장치 작업이 진행 중입니다. 작업이 끝난 뒤 다시 시도하세요."_s;
        else message = u"자동 복구 설정을 변경하지 못했습니다. 현재 설정을 확인하세요. (오류 %1)"_s.arg(error);
        QMessageBox::warning(settingsDialog_, u"APO 복구"_s, message);
    };
    if (current == manager::Unavailable) return finish(ERROR_NOT_READY);
    if (enable == (current == manager::ModeBoot))
    {
        if (enable) return syncRecoveryMode();
        return finish(0);
    }
    const auto dir = manager::authorization::bin();
    const auto helper = dir / L"PersonalApoRecovery.exe";
    const auto sid = recoveryUserSid();
    DWORD session{};
    if (dir.empty() || !manager::authorization::protectedObject(helper) || sid.empty() ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &session) || !session) return finish(ERROR_FILE_NOT_FOUND);
    const auto args = std::wstring(enable ? L"--boot-enable " : L"--boot-disable ") + sid + L" " + std::to_wstring(session);
    SHELLEXECUTEINFOW open{sizeof(open)};
    open.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    open.hwnd = reinterpret_cast<HWND>(settingsDialog_->winId());
    open.lpVerb = L"runas";
    open.lpFile = helper.c_str();
    open.lpDirectory = dir.c_str();
    open.lpParameters = args.c_str();
    open.nShow = SW_SHOWNORMAL;
    recoveryModePending_ = true;
    recoveryMode_->setEnabled(false);
    if (!ShellExecuteExW(&open)) return finish(GetLastError());
    if (!open.hProcess) return finish(ERROR_INVALID_HANDLE);
    auto* watcher = new QWinEventNotifier(open.hProcess, this);
    connect(watcher, &QObject::destroyed, [handle = open.hProcess] { CloseHandle(handle); });
    connect(watcher, &QWinEventNotifier::activated, this, [watcher, finish, handle = open.hProcess] {
        watcher->setEnabled(false);
        watcher->deleteLater();
        DWORD result{};
        if (!GetExitCodeProcess(handle, &result)) result = ERROR_INVALID_HANDLE;
        finish(result);
    });
}

void Window::applyEditorTheme()
{
    ui::applyTheme(*this, dark_);
    const auto setIcon = [this](const QString& name, Glyph symbol) {
        if (auto* label = workspace_->findChild<QLabel*>(name))
            label->setPixmap(glyph(symbol).pixmap(QSize(18, 18), devicePixelRatioF()));
    };
    setIcon("outputIcon", Glyph::speaker);
    setIcon("inputIcon", Glyph::mic);
    themeComparison();
    // A one-byte preference also works while the editor is closed.
    const auto path = dataDirectory() + "/tray-theme";
    const QByteArray mode = dark_ ? "D" : "L";
    QFile previous(path);
    if (previous.open(QIODevice::ReadOnly) && previous.read(2) == mode) return;
    previous.close();
    QSaveFile output(path);
    if (output.open(QIODevice::WriteOnly) && output.write(mode) == 1) output.commit();
}

void Window::openSettings()
{
    if (comparisonOwnsConfig_ || QApplication::activeModalWidget()) return;
    if (!settingsDialog_) createSettingsDialog();
    syncRecoveryMode();
    diagnostics_->setPlainText(snapshot_.ready ? snapshot_.status : u"Manager 상태를 받을 수 없습니다."_s);
    settingsDialog_->open();
}

void Window::createSettingsDialog()
{
    settingsDialog_ = new QDialog(this);
    settingsDialog_->setObjectName("preferencesDialog");
    settingsDialog_->setWindowTitle(u"환경 설정"_s);
    settingsDialog_->resize(QSize(480, 438).boundedTo(screen()->availableGeometry().size() - QSize(24, 56)));
    auto* root = new QVBoxLayout(settingsDialog_);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* area = new QScrollArea;
    root->addWidget(area, 1);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(18, 16, 18, 10);
    layout->setSpacing(10);
    auto section = [&](const QString& title) {
        layout->addWidget(heading(title));
        auto* card = new QWidget;
        card->setObjectName("filterCard");
        auto* form = new QFormLayout(card);
        form->setContentsMargins(16, 14, 16, 14);
        form->setVerticalSpacing(12);
        form->setHorizontalSpacing(18);
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        layout->addWidget(card);
        return form;
    };
    const auto addOption = [](QFormLayout* form, const QString& text, QWidget* control) {
        auto* caption = new QLabel(text);
        caption->setMinimumWidth(190);
        caption->setBuddy(control);
        form->addRow(caption, control);
    };
    auto* options = section(u"일반"_s);
    auto* theme = new QComboBox;
    theme->addItems({u"라이트"_s, u"다크"_s});
    theme->setCurrentIndex(dark_ ? 1 : 0);
    addOption(options, u"테마"_s, theme);
    auto* startup = new ui::ToggleSwitch;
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
    addOption(options, u"로그인 시 백그라운드 실행"_s, startup);
    auto* confirmClose = new ui::ToggleSwitch;
    confirmClose->setAccessibleName(u"편집 창을 닫을 때 확인"_s);
    confirmClose->setChecked(data_.value("confirmClose").toBool());
    connect(confirmClose, &QCheckBox::clicked, this, [this](bool enabled) {
        data_["confirmClose"] = enabled;
        save();
    });
    addOption(options, u"편집 창을 닫을 때 확인"_s, confirmClose);
    options = section(u"APO 복구"_s);
    recoveryMode_ = new QComboBox;
    recoveryMode_->setObjectName("recoveryMode");
    recoveryMode_->addItems({u"사용 안 함"_s, u"부팅 시 승인 후 복구"_s, u"부팅 시 자동 복구"_s});
    recoveryMode_->setToolTip(u"자동 복구는 처음 승인한 출력 장치를 로그인 전에 한 번 확인합니다. 로그인 후에는 수동 복구만 가능합니다. 승인 후 복구는 Windows 시작 프로그램 실행 시에만 확인합니다."_s);
    addOption(options, u"복구 방식"_s, recoveryMode_);
    connect(recoveryMode_, &QComboBox::activated, this, &Window::changeRecoveryMode);
#ifndef PERSONALAPO_NO_BOOT_BENCHMARK
    auto* exportLog = new QPushButton(u"CSV 내보내기"_s);
    exportLog->setObjectName("bootBenchmarkExport");
    exportLog->setToolTip(u"부팅 복구 성능 기록을 최대 32회까지 저장합니다. 장치명·오디오·프리셋은 포함하지 않으며 자동으로 전송하지 않습니다."_s);
    addOption(options, u"부팅 복구 벤치마크"_s, exportLog);
    connect(exportLog, &QPushButton::clicked, this, [this] {
        const auto dir = manager::authorization::bin();
        std::wstring log;
        if (dir.empty() || !manager::authorization::readProtectedText(dir / manager::boot::Metrics, log) ||
            !manager::boot::validLog(log))
        {
            QMessageBox::warning(settingsDialog_, u"벤치마크"_s, u"내보낼 기록이 없습니다. 부팅 자동 복구를 켠 뒤 Windows를 다시 시작하세요."_s);
            return;
        }
        QFileDialog dialog(settingsDialog_, u"부팅 복구 기록 내보내기"_s, {}, "CSV (*.csv)");
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix("csv");
        dialog.selectFile("personalAPO-boot.csv");
        if (!dialog.exec() || dialog.selectedFiles().isEmpty()) return;
        const auto path = dialog.selectedFiles().first();
        const auto bytes = QString::fromStdWString(log).toUtf8();
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            QMessageBox::warning(settingsDialog_, u"벤치마크"_s, u"기록을 저장할 수 없습니다."_s);
    });
#endif
    auto* backup = new QPushButton(u"첫 적용 전 원본 복원"_s);
    connect(backup, &QPushButton::clicked, this, [this] { restoreOriginal(); });
    addOption(options, u"설정 백업"_s, backup);
    auto* toggle = new QToolButton;
    toggle->setText(u"진단 정보 및 저장 경로"_s);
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
    auto* paths = new QFormLayout;
    paths->setRowWrapPolicy(QFormLayout::WrapLongRows);
    const auto addPath = [paths](const QString& name, const QString& text) {
        auto* value = new QLabel(QDir::toNativeSeparators(text));
        value->setTextFormat(Qt::PlainText);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        value->setWordWrap(true);
        paths->addRow(name, value);
    };
    addPath(u"초안"_s, documentPath_);
    const auto config = installedConfigPath();
    addPath(u"APO 설정"_s, config.isEmpty() ? u"확인되지 않음"_s : config);
    paths->addRow(u"버전"_s, new QLabel("Equalizer APO 1.4.2"));
    diagnosticLayout->addLayout(paths);
    connect(toggle, &QToolButton::toggled, diagnosticPanel, [toggle, diagnosticPanel, area](bool shown) {
        diagnosticPanel->setVisible(shown);
        QTimer::singleShot(0, area, [area, toggle, shown] {
            if (shown) area->verticalScrollBar()->setValue(toggle->y());
            else area->verticalScrollBar()->setValue(0);
        });
        toggle->setIcon(ui::glyph(shown ? ui::Glyph::collapse : ui::Glyph::expand));
    });
    diagnostics_ = new QPlainTextEdit;
    diagnostics_->setReadOnly(true);
    diagnostics_->setMinimumHeight(210);
    diagnosticLayout->addWidget(diagnostics_);
    auto* actions = new QHBoxLayout;
    const auto tool = [this](QHBoxLayout* layout, const QString& title, auto clicked) {
        auto* button = new QPushButton(title);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, clicked);
    };
    tool(actions, u"상태 다시 읽기"_s, [this] { refreshDevices(); });
    tool(actions, u"진단 정보 복사"_s, [this] { QApplication::clipboard()->setText(diagnostics_->toPlainText()); });
    tool(actions, u"이전 백업 정리"_s, [this] {
        if (QMessageBox::question(this, "personalAPO", u"최초 원본과 최신 일반 백업 5개를 보존하고 이전 백업을 정리할까요?"_s,
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        const auto hash = data_.value("liveConfig").toObject().value("originalHash")
            .toString(data_.value("lastBackupOriginal").toString());
        const auto error = ui::cleanConfigBackups(backupDirectory(), hash.toLatin1());
        if (!error.isEmpty()) QMessageBox::warning(this, "personalAPO", error);
    });
    actions->addStretch();
    diagnosticLayout->addLayout(actions);
    area->setWidget(page);
    auto* footer = new QHBoxLayout;
    footer->setContentsMargins(18, 8, 18, 14);
    auto* close = new QPushButton(u"닫기"_s);
    close->setDefault(true);
    close->setObjectName("primaryAction");
    close->setMinimumWidth(80);
    connect(close, &QPushButton::clicked, settingsDialog_, &QDialog::accept);
    footer->addStretch();
    footer->addWidget(close);
    root->addLayout(footer);
    connect(theme, &QComboBox::activated, this, [this](int index) {
        dark_ = index == 1;
        data_["theme"] = dark_ ? "Dark" : "Light";
        applyEditorTheme();
        save();
    });
}
}
