// Link MigrationTransaction.cpp using this test's IPC and config path. Build
// ApoConfig.cpp separately with installedConfigPath renamed for this target.
#include "../PersonalUI/MigrationTransaction.h"
#include "../Core/Config/ApoConfig.h"
#include "../Manager/EndpointMigration.h"
#include "../Manager/TargetFormat.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <cassert>

using namespace Qt::StringLiterals;
using ui::MigrationOutcome;

namespace
{
QString configPath;
bool cancelDelivered = true;
int commits = 0;

void write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    assert(file.write(bytes) == bytes.size());
}

QByteArray read(const QString& path)
{
    QFile file(path);
    assert(file.open(QIODevice::ReadOnly));
    return file.readAll();
}
}

QString ui::installedConfigPath() { return configPath; }

std::optional<manager::MigrationReply> ui::requestMigration(QChar action, const QString&, quintptr)
{
    if (action == u'P') return manager::MigrationReady;
    if (action == u'C') ++commits; // Simulate a lost reply at the commit boundary.
    if (action == u'X' && cancelDelivered) return manager::MigrationCancelled;
    return std::nullopt;
}

int main()
{
    const QTemporaryDir temp;
    assert(temp.isValid());
    const auto directory = temp.path();
    assert(QDir(directory).mkdir("Manager"));
    configPath = directory + "/config.txt";
    const auto targetPath = directory + "/Manager/targets.txt";
    const auto journal = directory + '/' + manager::MigrationJournalName;
    const auto oldGuid = u"{00000000-0000-0000-0000-000000000001}"_s;
    const auto newGuid = u"{00000000-0000-0000-0000-000000000002}"_s;
    const ui::EndpointMigration ticket{oldGuid, oldGuid, "O:old", oldGuid, "O:new", newGuid, "Speaker"};
    const auto mapping = [&](bool committed) {
        manager::Target target{manager::Direction::output, committed ? L"new" : L"old", 20};
        target.identity.guid = (committed ? newGuid : oldGuid).toStdWString();
        target.logicalId = oldGuid.toStdWString();
        target.intent = manager::RegistrationIntent::registered;
        std::wstring encoded;
        assert(manager::targetFormat::encode({target}, false, encoded));
        write(targetPath, QStringEncoder(QStringEncoder::Utf16LE)(QString::fromStdWString(encoded)));
    };
    const QByteArray key = oldGuid.toLatin1();
    const QByteArray config = "# personalAPO managed blocks v1\n# begin personalAPO " + key +
        "\nDevice: " + key + "\nPreamp: -12 dB\n# end personalAPO " + key + '\n';
    const QJsonObject document{{"version", 1},
        {"devices", QJsonObject{{"O:old", QJsonObject{{"preset", "night"}, {"nodes", QJsonArray{}}}}}},
        {"liveConfig", QJsonObject{{"path", configPath}, {"hash", QString::fromLatin1(ui::configHash(config))},
            {"devices", QJsonObject{{"O:old", "night"}}}}}};
    const std::array<QString, 3> paths{configPath, directory + "/ui-drafts.json", directory + "/device-aliases.txt"};
    const std::array<QByteArray, 3> before{config, QJsonDocument(document).toJson(),
        QStringEncoder(QStringEncoder::Utf16LE)(u"O:old\tSpeaker\n"_s)};
    for (size_t i = 0; i < paths.size(); ++i) write(paths[i], before[i]);
    mapping(false);

    const auto preview = ui::previewMigration(directory, ticket, document);
    assert(preview.error.isEmpty());
    assert(ui::runMigration(directory, ticket, document, preview, 0).outcome == MigrationOutcome::pending);
    assert(commits == 1 && ui::hasMigrationJournal(directory));
    const auto evidence = read(journal);
    const std::array<QByteArray, 3> after{read(paths[0]), read(paths[1]), read(paths[2])};
    for (size_t i = 0; i < paths.size(); ++i) assert(after[i] != before[i]);

    const auto stage = [&](size_t written, bool committed, const QByteArray& record) {
        for (size_t i = 0; i < paths.size(); ++i) write(paths[i], i < written ? after[i] : before[i]);
        write(journal, record);
        mapping(committed);
    };
    for (size_t written = 0; written <= paths.size(); ++written)
    {
        stage(written, false, evidence);
        assert(ui::reconcileMigration(directory, 0).outcome == MigrationOutcome::refused);
        for (size_t i = 0; i < paths.size(); ++i) assert(read(paths[i]) == before[i]);
        assert(!ui::hasMigrationJournal(directory));
    }

    stage(paths.size(), true, evidence);
    assert(ui::reconcileMigration(directory, 0).outcome == MigrationOutcome::committed);
    for (size_t i = 0; i < paths.size(); ++i) assert(read(paths[i]) == after[i]);

    stage(paths.size() - 1, true, evidence);
    assert(ui::reconcileMigration(directory, 0).outcome == MigrationOutcome::pending);
    assert(read(journal) == evidence && read(paths[0]) == after[0]);

    stage(paths.size(), false, evidence);
    write(paths[2], "external");
    assert(ui::reconcileMigration(directory, 0).outcome == MigrationOutcome::pending);
    assert(read(journal) == evidence && read(paths[0]) == after[0] && read(paths[2]) == "external");

    auto corrupt = evidence;
    corrupt[manager::MigrationJournalPrefix.size() + 1] = '1';
    stage(paths.size(), false, corrupt);
    assert(ui::reconcileMigration(directory, 0).outcome == MigrationOutcome::pending);
    assert(read(journal) == corrupt && read(paths[0]) == after[0]);

    stage(paths.size(), false, evidence);
    cancelDelivered = false;
    assert(ui::reconcileMigration(directory, 0).outcome == MigrationOutcome::pending);
    assert(read(journal) == evidence && read(paths[0]) == after[0]);

    auto legacy = evidence.mid(evidence.indexOf('\n') + 1);
    legacy.replace("\"version\":2", "\"version\":1");
    stage(paths.size(), false, legacy);
    cancelDelivered = true;
    assert(ui::reconcileMigration(directory, 0).outcome == MigrationOutcome::refused);
    assert(!ui::hasMigrationJournal(directory) && read(paths[0]) == before[0]);
}
