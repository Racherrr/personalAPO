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
#include <QStackedWidget>
#include <QStatusBar>
#include <QStandardItemModel>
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
    recoveryMode_->setEnabled(reply == manager::ModeOff || reply == manager::ModeApproval);
    recoveryMode_->setCurrentIndex(reply == manager::ModeApproval ? 1 : reply == manager::ModeOff ? 0 : -1);
}

void Window::applyEditorTheme()
{
    ui::applyTheme(*this, dark_);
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

void Window::createSettingsPage()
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
    recoveryMode_ = new QComboBox;
    recoveryMode_->addItems({u"사용 안 함"_s, u"승인 후 자동 복구"_s, u"완전 자동 복구"_s});
    if (auto* model = qobject_cast<QStandardItemModel*>(recoveryMode_->model())) model->item(2)->setEnabled(false);
    recoveryMode_->setToolTip(u"승인 후 복구는 보호된 등록 기록이 있는 장치에만 적용됩니다. 복구 중 재생·녹음·통화가 잠시 중단됩니다. 무인 복구는 사용할 수 없습니다."_s);
    options->addRow(u"자동 복구"_s, recoveryMode_);
    connect(recoveryMode_, &QComboBox::activated, this, [this](int mode) {
        const auto reply = requestManager(mode == 1 ? manager::ApprovalMode : manager::DisableMode);
        syncRecoveryMode();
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
}
