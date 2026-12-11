# personalAPO architecture

## Process boundaries

```mermaid
flowchart LR
    CoreAudio[Windows Core Audio] --> Manager[personalAPO.exe]
    Manager -->|UTF-16 status snapshot and change notification| Editor[PersonalApoUI.exe]
    Editor -->|bounded Win32 requests| Manager
    Manager -->|interactive recovery| Helper[Recovery Helper]
    Editor -->|confirmed registration change| DeviceSelector[Protected Device Selector]
    Editor -->|serialized, atomic writes| Config[APO configuration]
    Config -->|existing reload mechanism| DSP[EqualizerAPO.dll]
```

All targets remain C++17 and Windows x64. The Manager uses Win32 and Core Audio. The editor uses Qt 6.7.2 Widgets. The DSP runs on the existing Windows audio path, independent of the lifetime of both user processes.

## Manager

`Manager.cpp` dispatches window messages, merges device notifications with the existing one-shot 250 ms timer, maintains a bounded log, and publishes status. `DeviceNotifications` owns the COM enumerator and callback. Callback delivery atomically merges event flags and posts a message to the Manager thread. Shutdown detaches the callback, unregisters it, and releases COM references before process COM teardown.

`Tray` reads theme, aliases, and configured EQ state on demand. Its menu drawing state exists only during the popup. `EditorProcess` owns the editor process handle and locates the editor window using the shared property in `UiMessage.h`. Manager coordinates the editor's close acknowledgement and its timeout. The snapshot and Windows messages retain the existing protocol and session location.

`RecoveryController.cpp` is part of the Manager coordinator. It owns the implementation of candidate assessment, approval scheduling, and manual recovery. The coordinator holds its status, timer, process, and wait handles. The elevated Helper independently validates the target and preserves the existing slot repair and rollback policy. The protected Device Selector holds the lifecycle mutex through scoped or batch registration, readback, and the restart covered by registration consent. Its `RegistrationActivation` module reuses the original endpoint operations and rechecks affected endpoints after restart. The SCM adapter stops active dependents before `AudioSrv` and restores previously running services in reverse order. Registration and restart results are independent of audio verification. Elevated processes exit after their operation.

Core Audio and registry notifications share a 250 ms one-shot window. Later events join the pending refresh without prolonging the window.

## Editor and persistence

PersonalUI owns widgets, navigation, document lifetime and worker coordination. It uses Core for configuration, presets, settings, device IPC and undo/redo. Core uses Qt Core, the Manager message contract and narrow Win32 helpers for registry and locking. Core imports no PersonalUI or Qt Widgets headers. The Window owns its live document, and Manager owns its published device snapshot.

Core/Config owns managed APO text, import/export and VST validation. Core/Presets uses configuration import/export and the legacy JSON reader from Core/Settings. Settings, presets and configuration backups share an atomic file writer. Live replacement retains its external-change check immediately before commit. Core/Devices reads Manager snapshots and revalidates endpoints. Core/Editing owns undo history. These sources build into the editor executable.

PersonalUI/Components/InlineControls contains the reused upstream widgets. The inline qmake manifest and resource file register their controls and assets. The native x64 installer cleans up the upstream update task during upgrade and uninstall. The local development packager stages the application and protected tools.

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


## EQ comparison workspace

The Editor owns one independent comparison window. Its four nonmodal tools operate on a shared session with stable slot IDs and separate working histories. Slot edits and predicted matching gains remain in memory. Display and warning preferences use the existing Editor JSON store. Only explicit preset saves go through the existing TXT export and file hash checks. The supported editable scope is one Preamp and a sequence of BiQuad filters. Scoped and unsupported commands remain in the general editor.

The graph reuses the existing response calculator and pointer controls. Adaptive frequency samples display curves and estimate maximum response. A shared 1/24-octave grid and 0.25 dB bins estimate relative comparison gain. The permanent response is the default display. The optional matched response display and temporary audition use the calculated comparison gain. The persisted EQ and final clipping check use permanent Preamp and filters. Handles are in parameter space, and the automatic symmetric gain axis freezes while dragging. The shared native caption handling preserves Windows hit-testing in both editor windows.

`OutputAnalysis` owns the opt-in WASAPI worker. The worker captures the pinned render endpoint in shared loopback mode and publishes one bounded spectrum and meter snapshot. Reusable Hann and FFT tables support 4096 or 8192 samples. Stereo spectrum uses mean channel power. Other layouts use the first channel for spectrum and aggregate sample peak for the meter. The worker stops on closure, opt-out and device or format change. No audio is stored on disk. EQ calculation uses the observed output mix rate when available with a 48 kHz fallback. Loopback may contain other applications. The measurement point relative to APO and native Windows capture behavior remain unverified.

`AuditionController` runs config writes on a dedicated Qt worker and retains the Windows lifecycle mutex on that same thread for the session. The mailbox keeps at most one pending request. The worker revalidates the active Endpoint ID and GUID, registration and canonical config path before each write. The Editor defers its normal application, defaults and reconciliation while the worker owns configuration. Capture runs separately and is unaffected by preset switching.

The worker writes `eq-audition.json` in the Editor data directory before temporary replacement. It records the verified committed bytes and power state, the active scope, and the pre- and post-write hashes. Every audition is serialized from that committed baseline. Original audio removes the pinned EQ block only. A previously unpowered device returns to the exact original config when bypassed. Temporary Gain is included only in the generated audition block.

Final application stages the permanent config with a commit token, checkpoints the last committed file, and saves the same token with Editor metadata. The journal and configuration use the existing atomic file replacement primitives. They remain separate files. Startup reconciliation preserves a completed commit only when the document witness and actual config match. Otherwise it restores recognized temporary revisions after checking unrelated scopes. External edits, path changes and uncertain restoration preserve the journal and prevent further writes. Closing or disconnecting the comparison target restores the last committed bytes without requiring the device to be active.

## Registration intent and privilege

Manager persists bounded UTF-16 v4 targets with atomic replacement. Opening a registration transaction records a token before elevation. A confirmed result commits intent only after direction, active endpoint, GUID, identity and slot readback agree. Cancellation can clear its own token. Interrupted or partially failed batches stay ineligible until explicitly reconciled. Preferences cannot grant unattended access. Existing endpoint keys still index EQ settings. Registration and migration IPC require the Editor window in the Manager account and logon session. These ordinary-user messages provide no elevated authority.

Recovery compares direction, endpoint ID and GUID first and rejects contradictory properties. A changed endpoint with a matching Stable ID and ancestry, or matching container and ancestry, is a manual candidate. Names and location paths do not participate. Conflicting or multiple mappings leave existing records intact. No configuration or preset is transferred automatically.

The protected Device Selector issues per-direction/GUID receipts after upstream readback. The protected Helper reserves attempts and updates the existing receipt after recovery. Each receipt binds the approving SID, endpoint, hardware observations, approved slot mask and install-history digest. Before a change it invalidates any old receipt. Different-account elevation cannot approve R1 on the original user's behalf. R1 requires ordinary-user intent, a protected receipt, a live identity match, known empty slots and explicit administrative approval. A shared lifecycle mutex covers registration, repair, service activation and protected updates. The Helper reserves the attempt on disk before writing. A crash or uncertain restoration leaves a machine interlock; clean rollback permits one further attempt after 30 seconds. The Manager saves prompt suppression before launch.

R2 uses a read-only Manager preview and an explicitly approved operation in the protected Recovery Helper. R3 moves the logical mapping and Editor configuration after explicit consent for a uniquely matched, independently registered replacement. Fully automatic mode has no task, credential, or privileged worker. Enabling it requires a separately validated task security descriptor, caller/session binding and revocation transaction.


Core Audio supplies the opaque endpoint ID through GetId and exposes Stable ID, GUID and container through the endpoint property store. Resolve its instance ID through Configuration Manager and verify the devnode ID. If that path cannot identify a physical adapter, use the endpoint's unique DeviceTopology connector to resolve the connected adapter through SetupAPI or its IMMDevice instance property. The adapter mapping supplies physical evidence, while an immediate parent field requires direct devnode evidence. Node instances and PnP identifiers use case-insensitive comparison. Core Audio endpoint IDs and Stable IDs retain their original spelling.

Manager may supplement empty v4 fields on a healthy unique endpoint. Device Selector performs explicit receipt verification without changing registration or restarting audio. Refresh preserves the receipt SID, endpoint, observed slot scope, installation-history digest and retry state. Identity conflicts halt refresh. Receipt filenames continue to scope records to direction and GUID. The observed slot mask can represent unsupported combinations. Capture FX 5 uses a shared SFX slot for both upstream modern mode choices and stays manual-only. Existing capture FX 1 and render eligibility are preserved.

R1 uses Windows UAC followed by the protected Helper's device-specific confirmation. The Helper independently validates its source account and session, installation paths, endpoint, receipt and empty FX state. The exact FX values, ACL and receipt history are pinned before approval and checked again before mutation. The launcher and scoped Device Selector check the protected installation and packaged Qt runtime. Scoped operation arguments are processed outside Qt's command-line parser. Protected receipt ACL, type and contents are obtained from the same file handle. Unattended recovery is deferred.

### R2 reconstruction

R2 accepts a registered, uniquely identified active Render endpoint with one surviving single APO slot in a protected mask 12 (SFX/MFX) or 20 (SFX/EFX). The other slot must be absent, the relevant processing modes valid, the version 2 history identical to the receipt, and the other known effect slots empty. Capture SFX, foreign or multi-APO slots, missing or stale history, and incompatible modes remain manual cases.

The preview token pins the bounded FX value/ACL fingerprint, protected history digest and slot masks. It conveys the selected state to the Helper. The Helper recomputes the plan under the lifecycle lock, validates the account and machine prerequisites, and repeats comparison after elevated consent and within a registry transaction. R2 follows upstream slot GUID and processing mode semantics. DeviceAPOInfo reinstall would restore historical effects, recreate history, and may change permissions and write registry backups, so this path performs only the single approved slot insertion.

R1 and R2 share the transaction policy. The before-image for each additional slot is absence. Other FX values and history are compared byte-for-byte by digest. Post-commit rollback requires the complete expected post-image before deleting the inserted values. An aborted transaction is reported as restored only when its live before-image can be read back. The protected receipt is blocked during the operation and renewed only after verified slot, identity, history and service checks. Uncertain restoration retains the interlock. Service failure is reported separately from a completed registry change and holds the interlock for inspection. Existing EQ, presets, aliases and intent are owned by their current stores.

### R3 endpoint migration

The common tray presents a single route per incident. Only R1 can request approval from a background event. For R3, Manager checks an active replacement in the same direction against Stable ID/ancestry or Container ID/ancestry. Conflicting evidence, a live original endpoint, multiple plausible endpoints and destination target collisions stop the operation. The Editor independently checks for collisions in aliases, device drafts, applied state and managed configuration blocks.

The replacement must already have a supported verified registration. The existing protected Device Selector can verify that endpoint and create its own receipt on explicit approval. Migration transfers no OEM history or old receipt and performs no registry writes or service restart. An unregistered or unsupported endpoint is handled separately. A receipt for a different endpoint cannot be used as authority, including when the GUID was retained.

The ordinary Editor owns the migration journal and takes the shared lifecycle lock. It fingerprints the three input files for preview and rechecks them before writes. It journals before-images, expected post-image hashes and the source/destination logical identity, then atomically replaces each changed file. With the Editor's single-instance lock in force, it requests the Manager to validate the live identity, receipt and target mapping again and commit targets.txt last. The approval token expires after ten minutes, never elevates a process, and must match the bounded v2 journal prefix at commit. The Editor can still reconcile a legacy v1 journal. Manager and Helper defer repairs while the journal exists.

There is no cross-file atomic commit. At startup the Editor cancels any outstanding approval token before reading the logical mapping. If the old mapping remains, it restores only matching migration post-images. If the new mapping is committed, all post-images must still match. Any ambiguous state leaves the journal in place and pauses writes until reviewed. The protected interlock remains responsible for uncertain privileged R1/R2 transactions.

### Recovery validation status

Approval-based R1, R2 and R3 implementation and security hardening are complete within the reviewed scope. The user verified the `49e28b2` Windows x64 build, protected deployment of all four components, seven basic regressions and the native RegistryWatcherWindows and RecoveryAuthorizationWindows tests. Actual R1, R2 and R3 operations and their failure paths remain a release gate on recoverable isolated Windows installations. Unattended recovery remains disabled. [Windows verification and release checklist](docs/WINDOWS-RECOVERY.md#격리-windows-통합-검증-체크리스트)
