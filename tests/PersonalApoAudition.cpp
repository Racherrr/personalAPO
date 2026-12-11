#include "../PersonalUI/AuditionController.h"
#include "../Core/Config/ApoConfig.h"
#include "../Core/Config/ConfigImport.h"
#include "../Core/Settings/SettingsStore.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QSemaphore>
#include <cassert>
#include <atomic>

using namespace ui;

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QTemporaryDir folder;
    assert(folder.isValid());
    const auto path = folder.filePath("config.txt");
    const auto record = folder.filePath("eq-audition.json");
    const auto backup = folder.filePath("backups");
    const QString guid = "{00000000-0000-0000-0000-000000000001}";
    const QString other = "{00000000-0000-0000-0000-000000000002}";
    const auto scope = [&](const QByteArray& bytes) {
        return ConfigWrite{path, backup, "O:device", guid, {}, configHash(bytes), {}, {}, false, false, false};
    };
    const auto genesis = prepareConfig({}, {}, other, importNodes("Preamp: -8 dB"), true).bytes;
    const auto write = [&](const QByteArray& bytes) {
        QFile file(path);
        assert(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
    };
    const auto commands = [&](const QString& id) { return inspectManagedConfig(readConfig(path).bytes).blocks.value(id).commands; };
    const AuditionEdit first{importNodes("Preamp: -3 dB\nFilter: ON PK Fc 1000 Hz Gain -2 dB Q 3"), 2, true};
    auto second = first;
    second.nodes = importNodes("Preamp: -12 dB");

    write(genesis);
    {
        AuditionJournal journal;
        assert(journal.begin(record, scope(genesis), false).isEmpty());
        assert(journal.audition({{}, 0, false}).isEmpty());
        assert(!AuditionJournal::exists(record));
        assert(journal.audition(first).isEmpty() && AuditionJournal::exists(record));
        assert(commands(guid).contains("Preamp: 2 dB") && commands(guid).contains("Preamp: -3 dB"));
        assert(commands(other) == "Preamp: -8 dB\n");
        assert(journal.audition({{}, 0, false}).isEmpty() && readConfig(path).bytes == genesis);
        assert(journal.restore().isEmpty());
        assert(!AuditionJournal::exists(record));
    }
    const auto enabled = prepareConfig(genesis, configHash(genesis), guid, first.nodes, true).bytes;
    write(enabled);
    {
        AuditionJournal journal;
        assert(journal.begin(record, scope(enabled), true).isEmpty());
        assert(journal.audition({{}, 0, false}).isEmpty() && commands(guid).isEmpty());
        assert(journal.audition(second).isEmpty());
        const auto interrupted = readConfig(path).bytes;
        assert(AuditionJournal::recover(record, path, backup, {}).isEmpty());
        assert(readConfig(path).bytes == enabled);
        assert(journal.begin(record, scope(enabled), true).isEmpty());
        assert(journal.audition(second).isEmpty());
        write(interrupted + "# external\n");
        assert(!AuditionJournal::recover(record, path, backup, {}).isEmpty());
        assert(readConfig(path).bytes == interrupted + "# external\n" && AuditionJournal::exists(record));
        // An owned revision still requires the editor's committed metadata to agree.
        write(interrupted);
        const QJsonObject external{{"liveConfig", QJsonObject{{"path", path}, {"hash", QString(64, '0')}}}};
        assert(!AuditionJournal::recover(record, path, backup, external).isEmpty());
        assert(AuditionJournal::exists(record) && readConfig(path).bytes == interrupted);
        assert(AuditionJournal::recover(record, path, backup, {}).isEmpty());
    }
    {
        AuditionJournal journal;
        assert(journal.begin(record, scope(enabled), true).isEmpty());
        assert(journal.audition(first).isEmpty());
        const auto beforeFileWrite = readConfig(path).bytes;
        auto commit = journal.stageCommit(second.nodes);
        assert(commit.write.error.isEmpty());
        // Journal was flushed before the next replacement. Simulate a crash on each side.
        write(beforeFileWrite);
        assert(AuditionJournal::recover(record, path, backup, {}).isEmpty());
        assert(readConfig(path).bytes == enabled);
        AuditionJournal again;
        assert(again.begin(record, scope(enabled), true).isEmpty());
        assert(again.audition(first).isEmpty());
        commit = again.stageCommit(second.nodes);
        assert(commit.write.error.isEmpty());
        assert(AuditionJournal::recover(record, path, backup, {}).isEmpty());
        assert(readConfig(path).bytes == enabled);
    }
    {
        AuditionJournal journal;
        assert(journal.begin(record, scope(enabled), true).isEmpty());
        assert(journal.audition(second).isEmpty());
        const auto committed = journal.stageCommit(second.nodes);
        assert(committed.write.error.isEmpty());
        const auto hash = configHash(committed.write.after);
        const QJsonObject document{{"auditionCommit", committed.token}, {"liveConfig", QJsonObject{
            {"path", path}, {"hash", QString::fromLatin1(hash)}, {"devices", QJsonObject{{"O:device", ""}}}}}};
        assert(readConfig(backup + '/' + QString::fromLatin1(configHash(enabled)) + ".txt").bytes == enabled);
        assert(journal.confirmCommit().isEmpty());
        assert(journal.audition({first.nodes, 9, true}).isEmpty());
        assert(journal.restore(document).isEmpty());
        assert(readConfig(path).bytes == committed.write.after && !commands(guid).contains("9 dB"));
        AuditionJournal crash;
        assert(crash.begin(record, scope(committed.write.after), true).isEmpty());
        const auto next = crash.stageCommit(first.nodes);
        assert(next.write.error.isEmpty());
        auto witness = document;
        witness["auditionCommit"] = next.token;
        auto live = witness.value("liveConfig").toObject();
        live["hash"] = QString::fromLatin1(configHash(next.write.after));
        witness["liveConfig"] = live;
        assert(AuditionJournal::recover(record, path, backup, witness).isEmpty());
        assert(readConfig(path).bytes == next.write.after);
    }
    write(genesis);
    {
        std::atomic<bool> connected{true}, pauseNext{false};
        std::atomic<int> checks{};
        QSemaphore entered, release;
        AuditionController worker(record, scope(genesis), false, [&] {
            ++checks;
            if (pauseNext.exchange(false)) { entered.release(); release.acquire(); }
            return connected.load();
        });
        assert(worker.error().isEmpty());
        QEventLoop wait;
        QString status = "waiting";
        worker.finished = [&](const QString& error) { status = error; wait.quit(); };
        pauseNext = true;
        worker.submit(first);
        assert(entered.tryAcquire(1, 5000));
        for (int i = 0; i < 200; ++i) worker.submit(i % 2 ? first : AuditionEdit{{}, 0, false});
        worker.submit(second);
        release.release();
        QTimer::singleShot(5000, &wait, &QEventLoop::quit);
        wait.exec();
        assert(status.isEmpty() && commands(guid).contains("Preamp: -12 dB") && checks == 3);
        assert(commands(other) == "Preamp: -8 dB\n");
        connected = false;
        worker.submit(first);
        wait.exec();
        assert(!status.isEmpty() && commands(guid).contains("Preamp: -12 dB"));
        assert(worker.close({}).isEmpty() && readConfig(path).bytes == genesis);
    }
}
