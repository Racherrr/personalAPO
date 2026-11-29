#include "../Manager/AutoRecovery.h"

#include <cstdlib>

using namespace manager;

namespace
{
void require(bool condition)
{
    if (!condition) std::abort();
}
}

int main()
{
    const Target output{Direction::output, L"test-output", 3};
    const Target input{Direction::input, L"test-input", 1};

    AutoRecovery preview;
    require(preview.begin(output, 0) == AutoState::ready);
    require(preview.begin(output, 0) == AutoState::running);
    require(preview.begin(input, 0) == AutoState::running);
    preview.finish(RepairResult::success, true);
    require(preview.begin(output, 60000) == AutoState::previewed);
    preview.disconnected(output);
    require(preview.begin(output, 61000) == AutoState::ready);
    preview.finish(RepairResult::success, true);
    preview.healthy(output);
    require(preview.begin(output, 62000) == AutoState::ready);
    preview.finish(RepairResult::success);
    preview.disconnected(output);
    require(preview.begin(output, 63000) == AutoState::completed);

    AutoRecovery retry;
    require(retry.begin(input, 1) == AutoState::ready);
    retry.finish(RepairResult::rolledBack);
    retry.disconnected(input);
    require(retry.begin(input, 30000) == AutoState::cooldown);
    require(retry.begin(input, 30001) == AutoState::ready);
    retry.finish(RepairResult::rolledBack);
    require(retry.begin(input, 100000) == AutoState::paused);
    retry.retain({output});
    require(retry.begin(input, 100001) == AutoState::ready);
    retry.retain({output}); // Removing an active target does not release the in-flight lock.
    require(retry.begin(output, 100002) == AutoState::running);
    retry.finish(RepairResult::rollbackFailed);
    require(retry.begin(output, 100003) == AutoState::stopped);
    require(retry.begin(input, 200000) == AutoState::stopped);
}
