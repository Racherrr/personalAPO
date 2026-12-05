# personalAPO architecture

## Process boundaries

```mermaid
flowchart LR
    CoreAudio[Windows Core Audio] --> Manager[personalAPO.exe]
    Manager -->|UTF-16 status snapshot and change notification| Editor[PersonalApoUI.exe]
    Editor -->|bounded Win32 requests| Manager
    Manager -->|confirmed manual recovery| Helper[Recovery Helper]
    Editor -->|confirmed registration change| DeviceSelector[Protected Device Selector]
    Editor -->|serialized, atomic writes| Config[APO configuration]
    Config -->|existing reload mechanism| DSP[EqualizerAPO.dll]
```

All targets remain C++17 and Windows x64. The Manager uses Win32 and Core Audio. The editor uses Qt 6.7.2 Widgets. The DSP runs on the existing Windows audio path, independent of the lifetime of both user processes.

## Manager

`Manager.cpp` dispatches window messages, merges device notifications with the existing one-shot 250 ms timer, maintains a bounded log, and publishes status. `DeviceNotifications` owns the COM enumerator and callback. Callback delivery atomically merges event flags and posts a message to the Manager thread. Shutdown detaches the callback, unregisters it, and releases COM references before process COM teardown.

`Tray` reads theme, aliases, and configured EQ state on demand. Its menu drawing state exists only during the popup. `EditorProcess` owns the editor process handle and locates the editor window using the shared property in `UiMessage.h`. Manager coordinates the editor's close acknowledgement and its timeout. The snapshot and Windows messages retain the existing protocol and session location.

`RecoveryController.cpp` is part of the Manager coordinator. It owns the implementation of candidate assessment, Dry-run scheduling, and approved manual recovery. The coordinator holds its status, timer, process, and wait handles. The elevated Helper independently validates the target and preserves the existing slot repair and rollback policy. The protected Device Selector holds the lifecycle mutex through scoped or batch registration, readback, and the optional user-approved restart. Its `RegistrationActivation` module reuses the original endpoint operations and rechecks affected endpoints after restart. The SCM adapter stops active dependents before `AudioSrv` and restores previously running services in reverse order. Registration and restart results are independent of audio verification. Elevated processes exit after their operation.

## Editor and persistence

The application entry point creates the instance lock and activation server. `Window` composes the pages and owns the live Qt widget tree, the in-memory settings document, and selected device context. Page and editor methods are grouped in separate translation units. Widget coordination stays on the main thread so modal flows, callbacks, and close ordering share the same lifetime.

`SettingsStore` handles the existing bounded, atomically written `ui-drafts.json` under LocalAppData. `ProgramSettings` narrows program records and device mapping access. `NodeHistory` owns history stacks and gesture grouping. `PresetStore` reads the existing JSON and TXT formats and atomically saves TXT files, protecting previously saved files with an expected hash. The editor document still stores preset associations and source metadata. Unknown fields and the original APO command formats remain compatible.

`NodeDetails` and `InlineEditor` wire original editor widgets to the draft model. `ResponseCalculator` caches sampled frequency/gain data for a filter set and sampling resolution. `ResponsePlot` projects it to screen coordinates and manages selection. Selection recalculates only the selected response. A geometry change at the same sampling resolution reprojects numerical data. Preview computations stay on the UI thread and run for displayed graphs.

## Live EQ transaction

1. The editor detects an audio-relevant draft change, persists it, then queues the latest request for its endpoint. The GUI-thread `LiveApplyState` groups timers, requests, generation checkpoints, and errors.
2. `LiveApply.cpp` verifies the device and registration, starts one worker, and passes an immutable `ConfigWrite`. Additional changes merge while a write is in flight.
3. `LiveConfigTransaction` reads and validates the expected config, generates the managed blocks, then independently rechecks the installed path and endpoint. `ApoConfig` provides backup, atomic file replacement, and external modification protection.
4. The GUI-thread completion records the config hash and applied device state. If saving metadata fails, existing rollback restores the prior bytes or reports that rollback failed. Closing waits for outstanding writes and queued work.

A valid managed block describes configured EQ. APO registration, configuration, and actual DSP operation are separate states. Windows audio and VST processing must be validated in a live session.

The [module map](MODULE_MAP.md) provides test and edit entry points. The [Windows app guide](docs/WINDOWS-INTEGRATED-APP.md) covers regression checks.
