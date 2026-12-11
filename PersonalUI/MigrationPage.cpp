#include "MainWindow.h"
#include "MigrationTransaction.h"
#include "Core/Settings/SettingsStore.h"
#include "Programs.h"

#include <QFileInfo>
#include <QApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>

using namespace Qt::StringLiterals;

namespace ui
{
void Window::reloadMigratedSettings(const QString& preferred)
{
    const auto saved = readJson(documentPath_);
    writable_ = saved.isObject() && saved.object().value("version").toInt() == 1;
    if (!writable_) return;
    data_ = saved.object();
    aliases_ = {};
    loadAliases();
    preferred_ = preferred;
    key_.clear();
    nodes_ = {};
    renderedNodes_ = {};
    history_.reset();
    rebuildNodes();
    live_.startupReconciled.clear();
    live_.liveErrors.clear();
    programs_->refresh();
    refreshDevices();
}

bool Window::restoreMigration()
{
    if (configurationReserved()) return false;
    const auto result = reconcileMigration(QFileInfo(documentPath_).absolutePath(), winId());
    if (result.outcome != MigrationOutcome::pending) reloadMigratedSettings();
    statusBar()->showMessage(result.message, result.outcome == MigrationOutcome::pending ? 0 : 8000);
    return result.outcome != MigrationOutcome::pending;
}

void Window::migrateEndpoint(const QString& verifiedTicket)
{
    if (configurationReserved()) return;
    const auto snapshot = readManager(snapshotPath_);
    const auto ticket = snapshot.migration;
    if (QApplication::activeModalWidget() || !validMigration(ticket) || !writable_ || (!verifiedTicket.isEmpty() && verifiedTicket != ticket.token)) return;
    const auto abandon = [this, &ticket] { requestMigration(u'X', ticket.token, winId()); };
    finishComment();
    if (live_.applyInFlight || !live_.pendingApplies.isEmpty() || live_.closeAfterApply)
    {
        abandon();
        statusBar()->showMessage(u"음향 적용이 끝난 뒤 수동 복구에서 다시 선택하세요."_s, 8000);
        return;
    }
    const auto directory = QFileInfo(documentPath_).absolutePath();
    const auto preview = previewMigration(directory, ticket, data_);
    if (!preview.error.isEmpty())
    {
        abandon();
        QMessageBox::information(this, u"수동 확인 필요"_s, preview.error);
        return;
    }
    const auto preflight = requestMigration(u'P', ticket.token, winId());
    if (preflight == manager::MigrationNeedsReceipt)
    {
        if (!verifiedTicket.isEmpty())
        {
            abandon();
            statusBar()->showMessage(u"보호된 등록 기록을 확인할 수 없습니다. 기존 설정을 유지했습니다."_s, 8000);
            return;
        }
        QMessageBox verify(QMessageBox::Question, u"교체 장치 등록 확인"_s,
            u"%1의 현재 APO 등록을 관리자 도구에서 확인할까요? 기존 등록과 음향은 유지됩니다."_s.arg(ticket.name),
            QMessageBox::Yes | QMessageBox::No, this);
        verify.setTextFormat(Qt::PlainText);
        verify.setDefaultButton(QMessageBox::No);
        if (verify.exec() == QMessageBox::Yes)
        {
            const auto batch = ticket.newKey.left(1) + ',' + ticket.newGuid + ",1,1,v";
            openDeviceSelector({}, false, batch, ticket.token);
        }
        else abandon();
        return;
    }
    if (preflight != manager::MigrationReady)
    {
        abandon();
        statusBar()->showMessage(u"교체 장치 또는 보호된 등록을 확인할 수 없습니다."_s, 8000);
        return;
    }

    const auto previous = aliases_.value(ticket.oldKey).toString(u"기존 연결 장치"_s);
    QMessageBox approval(QMessageBox::Question, u"장치 이전 내용 확인"_s,
        u"%1의 별칭, EQ, 프리셋 및 프로그램 연결을 %2에 옮길까요?\n현재 EQ 전원 상태도 함께 이전합니다. 오디오 서비스는 계속 실행되며 이전 장치의 APO 등록은 유지됩니다."_s
            .arg(previous, ticket.name), QMessageBox::Yes | QMessageBox::No, this);
    approval.setTextFormat(Qt::PlainText);
    approval.setDefaultButton(QMessageBox::No);
    approval.setDetailedText(u"기존 Endpoint: %1 (%2)\n교체 Endpoint: %3 (%4)"_s
        .arg(ticket.oldKey, ticket.oldGuid, ticket.newKey, ticket.newGuid));
    if (approval.exec() != QMessageBox::Yes || live_.applyInFlight || !live_.pendingApplies.isEmpty())
    {
        abandon();
        return;
    }

    const auto result = runMigration(directory, ticket, data_, preview, winId());
    if (result.outcome == MigrationOutcome::committed) reloadMigratedSettings(ticket.newKey);
    else if (result.outcome == MigrationOutcome::pending) writable_ = false;
    else abandon();
    statusBar()->showMessage(result.message, result.outcome == MigrationOutcome::pending ? 0 : 8000);
}
}
