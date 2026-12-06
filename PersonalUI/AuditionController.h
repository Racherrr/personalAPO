#pragma once

#include "AuditionJournal.h"
#include <QObject>
#include <QThread>
#include <functional>
#include <memory>

namespace ui
{
class AuditionController final : public QObject
{
public:
    AuditionController(const QString& record, ConfigWrite scope, bool powered, std::function<bool()> verify = {});
    ~AuditionController() override;

    QString error() const { return error_; }
    void submit(AuditionEdit edit);
    AuditionCommit stageCommit(const QJsonArray& nodes);
    QString confirmCommit();
    QString close(const QJsonObject& committed);
    std::function<void(const QString&)> finished;

private:
    struct Worker;
    std::unique_ptr<Worker> state_;
    QThread thread_;
    QObject* executor_{};
    QString error_;
};
}
