#include "../PersonalUI/MigrationConfig.h"
#include "../Core/Config/ApoConfig.h"

#include <QStringConverter>
#include <cassert>

using namespace Qt::StringLiterals;

int main()
{
    const auto oldGuid = u"{00000000-0000-0000-0000-000000000001}"_s;
    const auto newGuid = u"{00000000-0000-0000-0000-000000000002}"_s;
    const auto unmodified = u"{00000000-0000-0000-0000-000000000003}"_s;
    const ui::EndpointMigration ticket{oldGuid, oldGuid, "O:old", oldGuid, "O:new", newGuid, "Speaker"};
    const auto block = [](const QString& guid, const QByteArray& setting) {
        const auto key = guid.toLatin1();
        return "# begin personalAPO " + key + "\r\nDevice: " + key + "\r\n" + setting +
            "\r\n# end personalAPO " + key + "\r\n";
    };
    const QByteArray header = "# Header\r\n# personalAPO managed blocks v1\r\n";
    const QByteArray unmodifiedBlock = block(unmodified, "Preamp: -4 dB");
    const auto config = header + block(oldGuid, "Preamp: -12 dB") + unmodifiedBlock;
    const QJsonObject draft{{"nodes", QJsonArray{QJsonObject{{"kind", 0}, {"gain", -12}}}},
        {"preset", "night"}, {"apps", QJsonObject{{"player", "night"}}}, {"futureField", 7}};
    QJsonObject live{{"path", "config.txt"}, {"hash", QString::fromLatin1(ui::configHash(config))},
        {"devices", QJsonObject{{"O:old", "night"}, {"O:unrelated", "flat"}}}, {"originalHash", "original"}};
    QJsonObject doc{{"version", 1}, {"liveConfig", live},
        {"devices", QJsonObject{{"O:old", draft}, {"O:unrelated", QJsonObject{{"preset", "flat"}}}}},
        {"presets", QJsonObject{{"night", draft}}}, {"programs", QJsonObject{{"player", "details"}}}};
    const QByteArray aliases = QStringEncoder(QStringEncoder::Utf16LE)(u"O:old\t기존\nO:unrelated\tkeep\n"_s);

    const auto result = ui::prepareMigration(ticket, doc, aliases, "config.txt", config);
    assert(result.error.isEmpty());
    assert(result.config == header + block(newGuid, "Preamp: -12 dB") + unmodifiedBlock);
    assert(result.document.value("presets") == doc.value("presets"));
    assert(result.document.value("programs") == doc.value("programs"));
    assert(result.document.value("devices").toObject().value("O:new").toObject() == draft);
    assert(result.document.value("devices").toObject().value("O:unrelated") == doc.value("devices").toObject().value("O:unrelated"));
    const auto migratedLive = result.document.value("liveConfig").toObject();
    assert(migratedLive.value("devices").toObject().contains("O:new") &&
        !migratedLive.value("devices").toObject().contains("O:old"));
    assert(migratedLive.value("hash").toString() == QString::fromLatin1(ui::configHash(result.config)));
    assert(migratedLive.value("originalHash") == live.value("originalHash"));
    assert(result.aliases == QByteArray(QStringEncoder(QStringEncoder::Utf16LE)(u"O:new\t기존\nO:unrelated\tkeep\n"_s)));

    auto collision = doc;
    auto devices = collision.value("devices").toObject();
    devices["O:new"] = QJsonObject{};
    collision["devices"] = devices;
    assert(!ui::prepareMigration(ticket, collision, aliases, "config.txt", config).error.isEmpty());
    assert(!ui::prepareMigration(ticket, doc, aliases, "external.txt", config).error.isEmpty());
    assert(!ui::prepareMigration(ticket, doc, aliases, "config.txt", config + "# external").error.isEmpty());

    const QJsonObject disabled{{"version", 1}, {"devices", QJsonObject{{"O:old", draft}}}};
    const auto off = ui::prepareMigration(ticket, disabled, aliases, "config.txt", header);
    assert(off.error.isEmpty() && off.config == header && !off.document.contains("liveConfig"));
    const auto configured = ui::prepareMigration(ticket, disabled, aliases, "config.txt", header + block(newGuid, "Preamp: 0 dB"));
    assert(!configured.error.isEmpty());
    assert(ui::migrationFileState("a", "a", "b") == ui::MigrationFileState::original);
    assert(ui::migrationFileState("b", "a", "b") == ui::MigrationFileState::switched);
    assert(ui::migrationFileState("external", "a", "b") == ui::MigrationFileState::conflict);
}
