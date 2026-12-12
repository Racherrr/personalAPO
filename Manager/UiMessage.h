#pragma once

namespace manager
{
// Same-session requests carry no pointers, paths, or elevated operations.
inline constexpr wchar_t UiMessageName[] = L"personalAPO.Manager.Ui.v1";
inline constexpr wchar_t ManagerWindowClass[] = L"personalAPO.Manager.Window";
inline constexpr wchar_t EditorWindowProperty[] = L"personalAPO.Editor.Window.v1";
inline constexpr wchar_t ReadyEvent[] = L"Local\\personalAPO.Manager.Ready.v1";
inline constexpr unsigned EditorCommand = 0x5041504f;
inline constexpr unsigned IntentMessage = 0x50414934;
inline constexpr unsigned MigrationMessage = 0x50414d33;
enum MigrationReply { MigrationUnavailable, MigrationReady, MigrationNeedsReceipt, MigrationCommitted, MigrationCancelled };
enum UiRequest { ReadDryRun = 1, DisableDryRun, EnableDryRun, RefreshStatus, OpenEditor, EditorReady, EditorClosed, ReadMode, DisableMode, ApprovalMode, ReadCycle, EnableCycle, DisableCycle, ReadCycleShortcut, SetCycleShortcut };
enum UiReply { Unavailable = 0, DryRunOff, DryRunOn, Refreshed, ModeOff, ModeApproval, CycleOff, CycleOn, CycleConflict, ModeBoot };
}
