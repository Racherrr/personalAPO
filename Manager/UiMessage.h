#pragma once

namespace manager
{
// Same-session requests carry no pointers, paths, or elevated operations.
inline constexpr wchar_t UiMessageName[] = L"personalAPO.Manager.Ui.v1";
enum UiRequest { ReadDryRun = 1, DisableDryRun, EnableDryRun, RefreshStatus };
enum UiReply { Unavailable = 0, DryRunOff, DryRunOn, Refreshed };
}
