#pragma once

#include "Recovery.h"
#include <string_view>

namespace manager
{
inline constexpr char MigrationJournalName[] = "endpoint-migration.json";
inline constexpr std::size_t MigrationJournalLimit = 25 * 1024 * 1024;
inline constexpr std::string_view MigrationJournalPrefix = "R3-v2 ";

inline std::string migrationJournalHeader(std::string_view token)
{
    return std::string(MigrationJournalPrefix) + std::string(token) + '\n';
}

inline bool migrationJournalMatches(std::string_view prefix, std::string_view token)
{
    if (token.size() != 38) return false;
    const auto header = migrationJournalHeader(token);
    return prefix.size() >= header.size() && prefix.substr(0, header.size()) == header;
}

struct MigrationTicket
{
    std::wstring token, logicalId, oldId, oldGuid, newId, newGuid, name;
    Direction direction{};
    std::uint64_t expires{};
};

inline bool migrationSource(const Target& target)
{
    return target.intent == RegistrationIntent::registered && target.selected() &&
        !target.logicalId.empty() && !target.identity.guid.empty();
}

inline bool mappedElsewhere(const std::vector<Target>& targets, const Target& source,
    const std::wstring& id, const std::wstring& guid)
{
    for (const auto& target : targets)
        if (target.logicalId != source.logicalId && (target.id == id ||
            (!target.identity.guid.empty() && samePnpId(target.identity.guid, guid)))) return true;
    return false;
}

inline bool migrationEvidence(const Target& source, const std::wstring& id, const DeviceIdentity& live)
{
    if (!migrationSource(source) || live.guid.empty() ||
        (id == source.id && samePnpId(source.identity.guid, live.guid))) return false;
    const auto match = matchIdentity(true, false, source.identity, live);
    // The shared GUID is itself specific to the old endpoint. Retain the
    // existing stronger Stable ID / ancestry test for all replacements.
    return match == IdentityMatch::stableCandidate || match == IdentityMatch::hardwareCandidate;
}

enum class MigrationChoice { unique, ambiguous };
inline MigrationChoice considerMigration(bool alreadyFound, bool destinationMapped)
{
    return alreadyFound || destinationMapped ? MigrationChoice::ambiguous : MigrationChoice::unique;
}

enum class RecoveryRoute { none, slotRepair, reconstruction, migration, manual };
inline RecoveryRoute recoveryRoute(bool migrationCandidate, bool reconstructionCandidate,
    bool manual, bool missingSlots)
{
    if (migrationCandidate) return RecoveryRoute::migration;
    if (reconstructionCandidate) return RecoveryRoute::reconstruction;
    if (manual) return RecoveryRoute::manual;
    return missingSlots ? RecoveryRoute::slotRepair : RecoveryRoute::none;
}
}
