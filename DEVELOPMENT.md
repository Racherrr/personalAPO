# personalAPO 개발 절차

구현 위치는 [모듈 목록](MODULE_MAP.md), 구성 요소별 역할은 [아키텍처](ARCHITECTURE.md), 개발 및 검증 상태는 [로드맵](ROADMAP.md)에서 확인한다.

## Windows build and regression

개발 완료 시 저장소 루트에서 ".\scripts\windows\Build-OriginalX64.ps1 -Target UI"를 실행한다. Manager와 편집기를 빌드한 뒤 PersonalApoDefaults, PersonalApoConfig, PersonalApoAudition, PersonalApoCycle, ManagerAppLaunch, ManagerBootRecovery, BootFxWindows, PersonalApoLayout, PersonalApoOutputAnalysis를 실행한다. 아홉 테스트와 Qt 패키지 검증이 통과하면 x64\Release\personalAPO-app을 교체하고 SHA-256을 대조한다. 사용자는 해당 폴더의 personalAPO.exe를 직접 실행한다. -CompileOnly는 중간 빌드용이다.

BootFxWindows는 테스트 전용 임시 HKCU 키에서 제조사 효과와 하위 설정, 트랜잭션과 복원을 검증한다. 실제 등록된 출력이 있는 개발 PC에서만 별도로 .\scripts\windows\Test-LocalRegression.ps1 -Test BootEligibilityWindows를 실행한다. 이 검사는 장치를 변경하지 않고 승인 가능 목록을 두 번 비교한다. 보호된 도구 갱신, 자동 복구 승인 및 실제 재부팅 검증은 일반 앱 배포와 분리한다.

편집기가 닫힌 경우에만 같은 경로와 세션의 Manager에 정상 종료를 요청한다. 잠금이 계속되면 최대 60초 후 배포를 중단한다. 이 경우 초안을 저장하고 트레이에서 종료한 뒤 같은 명령을 다시 실행한다. 추가 파일은 새 폴더에도 복사한다. 교체나 검증 실패 시 이전 폴더를 복원한다. 백업은 x64\Release\personalAPO-stage-<GUID>-previous에 누적되며 실패한 스테이징 폴더도 진단용으로 남는다. 복원 자체가 차단되면 로그의 백업 경로를 확인한다. APO 등록과 보호 도구는 이 절차에서 제외한다.

Use the current checkout and installed VS 2022 v143, Windows SDK and Qt. Prepare missing dependencies only for the selected target.

~~~powershell
.\scripts\windows\Install-BuildDependencies.ps1 -Target UI -WhatIf
.\scripts\windows\Test-BuildEnvironment.ps1 -Target UI
.\scripts\windows\Build-OriginalX64.ps1 -Target UI -CompileOnly
.\scripts\windows\Test-LocalRegression.ps1 -Test PersonalApoConfig,PersonalApoDefaults
.\scripts\windows\Test-LocalRegression.ps1 -Test PersonalApoGraphs,PersonalApoComparison,PersonalApoAudition
.\scripts\windows\Test-LocalRegression.ps1 -Test PersonalApoLayout,PersonalApoToggle,PersonalApoInlineEditor
.\scripts\windows\Test-LocalRegression.ps1 -Test PersonalApoMigrationTransaction,ManagerEndpointMigration,ManagerSlotRepair
~~~

| x64 target | Output and requirements |
| --- | --- |
| UI | PersonalApoUI and Manager. Qt 6.7.2 Core/Gui/Widgets/Network and jom. Use CompileOnly to skip runtime deployment. Default builds stage both programs with windeployqt. |
| Manager, RecoveryHelper | Separate native processes. VS and Windows SDK. |
| Original, DeviceSelector | Original builds the APO DLL, Device Selector and Voicemeeter Client. DeviceSelector builds the selector and its Common dependency. Both use native audio libraries, Qt/MSBuild and lrelease. |
| Benchmark | Native DSP dependencies and TCLAP. |
| Installer | Native x64 development installer with Benchmark. Adds NSIS and three ANSI plug-ins. |

Build UI before running a Qt fixture after a source change. The regression script links to the existing UI build and runs Qt offscreen. Native logic fixtures use VS/SDK only. DevApoRegistration.ps1 and RecoveryPackage.ps1 verify packaging contracts with mocks. Hardware and privileged validation use the dedicated procedures.

Keep build-windows-deps for dependency installs and verified downloads. The installer removes GUID-named staging directories under its exclusive lock. Retain useful incremental outputs in x64 and build-PersonalApoEditor. Regression binaries and logs are generated in build-windows-tests and build-windows-logs. Close an application running from a staged directory before cleaning that directory. [Detailed dependency and build instructions](docs/WINDOWS-X64-BUILD.md)

For UI checks, PersonalApoLayout uses mock endpoints and a temporary settings directory. Set PERSONALAPO_CAPTURE_LAYOUT=1 for synthetic screenshots or PERSONALAPO_BENCH_UI=1 to time status-only refreshes and PersonalApoGraphs spectrum updates. For a Windows 11 caption check, run the compiled PersonalApoLayout.exe with --native-captions and the build Qt bin and plugins on the process paths (QT_QPA_PLATFORM=windows, high contrast off). This checks the DWM dark mode flag on hidden windows, without applying device changes.

## Phase 5-D UI/UX Redesign & EQ Studio

### Approved design contract

- Keep one main device editor with a sidebar, fixed device name and preset toolbar, and a scrolling list of editable nodes. Retain the existing controls and import workflow. Open preferences from **설정**, `Ctrl+,` or the tray command `--settings`. Exclude the per-program page from the build and preserve existing draft metadata.
- EQ Studio: professional audio workspace for precise EQ editing, analysis and optional comparison. Rename user-facing EQ comparison labels to EQ 스튜디오 (EQ Studio); existing Comparison* code and persisted keys can remain. A single EQ must be usable without adding comparison presets. Keep the existing device EQ as the source and commit destination.
- Design: graph-led visual hierarchy, compact workspace, graph editing and knobs/direct numeric input as equally capable editing paths (not a mandatory 50:50 pixel split). Keep essential tools visible; expose advanced analysis and settings on demand. Preserve original audio, comparison tabs, preset management, import, editing, analysis, meter and apply/restore behavior.
- Window: independent, resizable, with a usable maximize/restore control. Increase working space if helpful; no fixed new initial size has been approved. Keep the relative location/order of primary controls across sizes; adapt spacing and panel dimensions, scroll the relevant content only, and avoid clipping or moving essential actions into unpredictable menus. Verify small, normal, maximized and high-DPI layouts.
- Themes: retain ivory-based light and dark themes with coherent typography, control states and accent use. Use restrained but effective blur, transparency, shadows and transitions where they improve polish without materially affecting responsiveness, audio performance or idle resources. Avoid continuous decorative rendering, heavy dependencies and a new UI framework. Reuse existing Theme and controls where practical.
- Use [FabFilter Pro-Q 4](https://prod.fabfilter.com/help/pro-q/using/overview) as a reference for keeping preset controls accessible during EQ edits and [SoundSource](https://www.rogueamoeba.com/support/manuals/soundsource/?page=system-devices) for grouping input and output controls. Keep personalAPO artwork and visual identity independent.
- Copy: short natural Korean status labels, clear actions and contextual tooltips instead of persistent technical paragraphs. Keep meaningful failure, conflict and restoration warnings. Do not claim audio processing succeeded merely because the config file was written; distinguish temporary audition, unapplied edits and confirmed configuration. Closing without final apply restores the last committed EQ under the existing transaction policy.
- Scope: one Preamp and supported parametric/BiQuad filters in the studio. Graphic EQ, VST, Delay, Channel, Stage, Include and other unsupported commands remain in the general editor; no automatic lossy conversion or new DSP engine. Preserve device scope and unrelated configuration. Do not change audition, recovery, IPC, storage, WASAPI or response math for visual work.
- Later feature work: filter Solo and Gain Match refinement after studio stabilization. Existing estimated/manual comparison gain remains separate from permanent EQ. Graphic EQ integration, Auto EQ Match and Dynamic EQ are deferred; automatic Preamp is not planned. ABX and other audio test features remain lowest priority and surface only on explicit request or when the existing roadmap is complete.

### Acceptance and validation

Check the main editor at 1120 × 700 and its 880 × 560 minimum in ivory light and dark themes. Verify long device names, preset access while scrolling, keyboard focus, and return from settings without losing the selected device or edits. Run the local UI build and regression workflow above. User validates appearance, graph/knob parity, all existing general editor operations, one-EQ editing, comparison and final apply/restore, output analysis and resource usage on Windows. Keep real hardware results separate from source inspection and synthetic tests. Do not change active audio configuration or privileged tools for a visual review.

## EQ 비교 작업 공간

장치 편집기에서 **EQ 스튜디오**를 연다. 저장된 장치 EQ를 불러오며, EQ 전원이 꺼져 있거나 저장한 EQ가 없으면 **원본 오디오** 탭을 먼저 선택한다. 이 탭은 대상 EQ를 임시로 우회한다. 편집 탭을 선택하면 저장된 장치 전원이 꺼져 있어도 청음 중에는 해당 EQ를 적용한다. 최대 16개의 편집 탭과 독립 보조 창 네 개를 사용할 수 있다. 프리셋 관리의 **저장**과 **다른 이름으로 저장**은 기존 TXT 저장 방식을 사용한다. 비교 탭 제거는 저장 파일에 영향을 주지 않는다.

비교에서 편집할 수 있는 범위는 Preamp 한 개와 원본 BiQuad Filter 명령이다. Device, Stage, Channel, Include, VST, Graphic EQ 등은 일반 편집기에서 관리한다. 청음과 최종 적용은 APO 등록이 확인되고 독립 EQ 범위를 확인할 수 있는 장치에 한정한다. 유효 Preamp가 정확히 0 dB이면 비교 범위에서만 저장·적용 명령을 생략한다.

EQ 그래프는 20 Hz–20 kHz를 표시하며 기본 범위는 ±6 dB다. 핸들은 필터 자체의 Frequency와 Gain을 표시하고, 응답선은 활성 필터와 Preamp의 결과를 표시한다. 비교 Gain은 기본 응답과 최종 적용에서 분리한다. 장치의 출력 믹스 샘플레이트를 실제로 읽으면 그 값을 사용하고, 측정이 없으면 48 kHz를 가정한다. 표시 가능한 응답의 상한은 Nyquist 주파수 아래로 제한한다.

**스튜디오 설정**에서 실시간·평균 스펙트럼(4096 또는 8192 FFT)과 출력 레벨 미터를 켤 수 있다. 새 설정의 기본값은 실시간·8192 FFT이며, 저장된 선택은 유지한다. 분석 및 UI 갱신은 16 ms 목표 간격으로 동작한다. 표시용 스펙트럼에 1/24 옥타브 전력 평활화(960개 로그 주파수 표시 지점)와 30 ms attack / 200 ms release를 적용하며 원본 FFT 측정값과 EQ 계산은 변경하지 않는다. 그래프 우측에 EQ Gain과 독립적인 -90~0 dBFS 눈금을 표시하며 창 높이에 따라 15 또는 30 dB 간격을 사용한다. 선택한 출력 장치의 WASAPI 루프백을 사용한다. 스테레오의 스펙트럼은 두 채널의 전력을 합산 평균하며, 그 외 배치는 첫 번째 채널을 표시한다. 미터는 스테레오 L/R 또는 전체 채널의 최대값을 표시한다. 측정값은 sample peak이며, 입력 EQ의 이론 Gain이나 실제 클리핑 표시와는 구분된다. 같은 장치의 다른 앱 소리가 섞일 수 있으며 APO 전후의 정확한 측정 지점은 Windows 실기로 확인해야 한다. 끄거나 비교 창을 닫으면 캡처와 분석을 중지한다.

청음은 장치별 구성 범위를 고정하고 일반 편집기의 설정 쓰기를 잠시 막는다. Worker가 최신 요청을 병합하고 실제 config.txt를 원자적으로 교체한다. 임시 Gain은 프리셋과 최종 적용에 포함하지 않는다. 편집기 데이터 폴더의 `eq-audition.json`에는 마지막으로 확정한 파일과 쓰기 전후 해시가 남는다. 비교를 닫거나 장치가 바뀌면 마지막 확정 파일을 복원한다. 다음 실행에서는 자동으로 복원을 시도하되 다른 프로그램이 설정을 바꿨거나 경로가 달라졌으면 원본과 현재 파일, 기록을 보존하고 적용을 차단한다. 최종 적용에 성공한 경우 이후 청음은 새 확정 상태를 기준으로 복원한다.

Fletcher의 그래프 중심 화면과 CAGEq의 비교 흐름을 참고했다. 구현은 personalAPO와 원본 Equalizer APO의 기존 구성 요소를 재사용한다. [Fletcher](https://github.com/andrewsalinas09/Fletcher) · [CAGEq](https://github.com/michaelapel-80/CAGEq)

### Windows 빌드 및 실행

편집기에서 초안을 저장하고 창을 닫은 뒤 저장소 루트의 일반 x64 PowerShell에서 실행한다. UI 대상은 기존 스테이징 경로에 Manager와 편집기를 함께 배치한다. 기존 APO DLL과 보호 도구를 재사용한다.

```powershell
# 실행 정책이 스크립트를 막는 경우 현재 프로세스에만 적용
# Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
$ErrorActionPreference = 'Stop'
.\scripts\windows\Build-OriginalX64.ps1 -Target UI
Start-Process .\x64\Release\personalAPO-app\personalAPO.exe
```

### Windows 검증 대기

1. 등록이 확인된 출력 장치에서 공유 모드 재생을 시작한다. 비교 창에서 Preamp를 -12 dB로 조절하고 Gain·Q·켜짐 상태를 바꿔 **최종 적용 전에** 음량과 음색이 바뀌는지 확인한다. 원본 오디오와 두 편집 탭을 오가고, EQ 전원이 꺼진 장치에서도 시작 탭과 임시 적용을 확인한다.
2. 창을 닫아 기존 소리가 돌아오는지 확인한다. 격리 시험에서 임시 적용 후 편집기 강제 종료와 재실행을 시험한다. 다음에는 최종 적용하고 추가 임시 편집을 한 뒤 닫아 새 확정 상태가 유지되는지 확인한다. 외부 수정 충돌 시험에서는 현재 파일이 유지되고 복원 기록이 남아야 한다.
3. 고DPI 또는 작은 창에서 제목 표시줄, 분할선, 다이얼·직접 입력·다중 선택을 확인한다. 일반 편집기의 노드와 비교 탭의 개별 필터를 끄고 축과 핸들이 유지되는지 본다.
4. 낮은 레벨의 일정한 사인파로 스펙트럼과 좌우 레벨을 확인한다. 시작·중단·장치 분리, 분석 켜짐·꺼짐 각 60초의 CPU·메모리, 비교 창 종료 후 캡처 중지를 기록한다.

주파수 자동 정렬, 밴드 Solo, 음악 재생·타임라인, Auto EQ Match, Dynamic EQ, 블라인드 ABX, 앱별 DSP와 복구 시스템 변경은 이번 범위에서 제외한다.


## Windows 설치 프로그램

Windows x64에서 Inno Setup 6.7.3과 기존 빌드 환경을 사용한다. 아래 명령은 저장소 루트에서 실행한다.

~~~powershell
.\scripts\windows\Build-PersonalSetup.ps1 -SmokeTest -Compiler 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'
~~~

기본 컴파일러 위치는 build-windows-deps\inno-6.7.3\ISCC.exe다. 이 위치에 준비하면 -Compiler를 생략한다. 기본 빌드는 Original, RecoveryHelper, UI 순서로 빌드하고 UI 회귀 테스트와 로컬 배포를 포함한다. 기존 검증된 릴리스로 패키지만 다시 생성하려면 -UseExistingBuild를 추가한다. 결과는 build-personal-setup\personalAPO-Setup-1.0.0-rc2-x64.exe다. 기존 Build-OriginalX64.ps1의 Installer 대상은 원본 NSIS 전용이다.

- 설치 전 편집 작업을 저장하고 트레이에서 종료한다. 설치 후 Windows 검색에서 personalAPO를 실행하면 편집기가 열린다. 시작 프로그램 사용자는 설치본을 한 번 실행하면 Manager가 기존 로그인 실행 경로를 갱신한다.
- 앱은 Program Files\personalAPO에 설치한다. 엔진은 장치 도구에서 검증하는 Program Files\personalAPO-Dev에 둔다. 기존 personalAPO 엔진은 검증하고 그대로 사용한다. 원본 Equalizer APO와 병행 설치하지 않는다. 새 설치에서는 엔진 등록과 DisableProtectedAudioDG 변경에 관리자 승인이 필요하다. 장치 등록과 부팅 복구는 앱에서 별도로 선택한다.
- Windows 설정의 설치된 앱에서 제거한다. 기존 엔진과 프리셋은 유지한다. 설치 프로그램이 추가한 엔진은 소유권을 검증하고 부팅 복구와 장치 해제를 확인한 뒤 제거한다. 개별 승인 작업은 이미 반영됐을 수 있으므로 중단 후 상태를 재확인한다. 추가 플러그인, 연결 해제된 장치, 복구 잠금, 파일 잠금은 해소한 뒤 재시도한다.
- -SmokeTest는 HKLM, 오디오 장치와 실제 시작 메뉴를 변경하지 않는 별도 설치본으로 패키지 손상, 설치와 재설치, 바로가기, 제거 취소와 제거 결과를 검사한다. 새 Windows VM에서 UAC, 등록과 재부팅, 검색 실행, 장치 복원, 제거 후 재설치를 별도로 확인한다. 공개 배포 전에 서명, 소스와 외부 구성 요소의 라이선스 및 고지를 검토한다.

## 게임 단축키 검증

RC2의 Manager 및 UI 빌드는 PersonalApoShortcut.exe를 함께 컴파일한다. 설치 패키지에는 이 파일과 GameShortcut.ps1을 포함한다. 로컬 빌드 폴더에서 실행할 때는 관리자 권한 기능이 활성화되지 않는다.

1. 일반 권한으로 설치한 앱을 열고 첫 실행 안내에서 게임 단축키를 선택한다. 같은 Windows 관리자 계정으로 승인한다.
2. 작업 스케줄러에서 현재 계정의 personalAPO.Shortcut 작업이 보호된 설치 경로의 PersonalApoShortcut.exe만 실행하는지 확인한다.
3. 일반 창과 관리자 권한 게임에서 각각 지정한 단축키로 프리셋이 한 단계씩 전환되는지 확인한다. 길게 누르기, 조합키 변경과 잘못된 조합도 시험한다.
4. 트레이 종료 시 모듈이 함께 끝나고 Manager를 다시 실행하면 추가 승인 없이 시작되는지 확인한다.
5. 트레이에서 게임 단축키를 끈 뒤 예약 작업이 제거되고 일반 단축키는 작동하는지 확인한다. 설치 제거 시험은 별도 Windows 환경에서 실시한다.

회귀 테스트는 .\scripts\windows\Test-LocalRegression.ps1 -Test ManagerCycleInput,ManagerTray,ManagerAppLaunch,ManagerBootRecovery,ManagerAutoRecovery 로 실행한다.
