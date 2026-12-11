# personalAPO development instructions

## Local workflow

- Inspect the local revision and status first. Preserve user changes and record recoverable local checkpoints when requested.
- Pulls, pushes, remote branches and GitHub updates require an explicit request. Preserve Git history.
- Use C++17, MSVC v143, Windows 10 SDK and Windows x64. The editor uses Qt 6.7.2 Widgets. The Manager uses Win32 and Core Audio. Preserve GPL notices, upstream technical references in Wiki and third-party attribution.
- Use Korean for UI copy, roadmap and reports. Use English for AI-facing navigation, code comments and internal diagnostics.

## Find the minimum context

1. Find the owner and entry point in [MODULE_MAP.md](MODULE_MAP.md).
2. Read the specific boundary in [ARCHITECTURE.md](ARCHITECTURE.md). Inspect that module and its immediate dependencies.
3. Expand the search for build registration, Qt MOC/UIC/RCC, IPC, COM and callbacks when relevant. Run the smallest sufficient build and fixture from [DEVELOPMENT.md](DEVELOPMENT.md).
4. Record build results, synthetic fixtures and user hardware results separately. Update the map when ownership or interfaces change.

Keep storage, configuration, IPC and history in Core. PersonalUI owns presentation and coordination. Preserve the Manager's event-driven idle behavior and the separate protected tools. Reuse the original filter controls and serialization, including raw commands and expressions. Displaying a control must preserve the draft.

## Protected work

- Keep comparison, audition, WASAPI analysis, response plot/calculator/range, program mappings and R1–R3 migration and recovery within their dedicated feature work. Preserve DSP algorithms, performance, the audio thread and VST compatibility.
- Keep live write, audition and migration transactions separate. Preserve device scope, file hashes, external-edit checks, backups and rollback.
- Use local artifacts and synthetic or read-only fixtures for structural checks. Use the dedicated Windows procedures for live EQ, APO registration, audio services, recovery receipts, listening, visuals, hardware and privileged recovery.
