#pragma once
#include "AudioStatus.h"
#include "UiMessage.h"
#include <deque>
#include <functional>

namespace manager
{
using Publish = std::function<void(const AudioStatus&, const std::vector<Target>&,
    const std::wstring&, const std::deque<std::wstring>&)>;
bool startIntegrated(Publish publish, std::function<void(const std::wstring&)> open,
    std::function<void()> quit);
void stopIntegrated();
UiReply requestIntegrated(UiRequest request);
}
