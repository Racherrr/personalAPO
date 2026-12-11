# personalAPO 개발 절차

프로젝트 작업 규정, 구현 위치 및 검증 상태는 각각 [AGENTS.md](AGENTS.md), [MODULE_MAP.md](MODULE_MAP.md), [ROADMAP.md](ROADMAP.md)에 정리한다.

## Windows build and regression

Use the current checkout and installed VS 2022 v143, Windows SDK and Qt. Prepare missing dependencies only for the selected target.

~~~powershell
.\scripts\windows\Install-BuildDependencies.ps1 -Target UI -WhatIf
.\scripts\windows\Test-BuildEnvironment.ps1 -Target UI
.\scripts\windows\Build-OriginalX64.ps1 -Target UI -CompileOnly
.\scripts\windows\Test-LocalRegression.ps1 -Test PersonalApoConfig,PersonalApoDefaults
.\scripts\windows\Test-LocalRegression.ps1 -Test PersonalApoGraphs,PersonalApoComparison,PersonalApoAudition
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

## EQ 비교 작업 공간

장치 편집기에서 **EQ 비교**를 연다. 저장된 장치 EQ를 불러오며, EQ 전원이 꺼져 있거나 저장한 EQ가 없으면 **원본 오디오** 탭을 먼저 선택한다. 이 탭은 대상 EQ를 임시로 우회한다. 편집 탭을 선택하면 저장된 장치 전원이 꺼져 있어도 청음 중에는 해당 EQ를 적용한다. 최대 16개의 편집 탭과 독립 보조 창 네 개를 사용할 수 있다. 프리셋 관리의 **저장**과 **다른 이름으로 저장**은 기존 TXT 저장 방식을 사용한다. 비교 탭 제거는 저장 파일에 영향을 주지 않는다.

비교에서 편집할 수 있는 범위는 Preamp 한 개와 원본 BiQuad Filter 명령이다. Device, Stage, Channel, Include, VST, Graphic EQ 등은 일반 편집기에서 관리한다. 청음과 최종 적용은 APO 등록이 확인되고 독립 EQ 범위를 확인할 수 있는 장치에 한정한다. 유효 Preamp가 정확히 0 dB이면 비교 범위에서만 저장·적용 명령을 생략한다.

EQ 그래프는 20 Hz–20 kHz를 표시하며 기본 범위는 ±6 dB다. 핸들은 필터 자체의 Frequency와 Gain을 표시하고, 응답선은 활성 필터와 Preamp의 결과를 표시한다. 비교 Gain은 기본 응답과 최종 적용에서 분리한다. 장치의 출력 믹스 샘플레이트를 실제로 읽으면 그 값을 사용하고, 측정이 없으면 48 kHz를 가정한다. 표시 가능한 응답의 상한은 Nyquist 주파수 아래로 제한한다.

**비교 설정**에서 실시간·평균 스펙트럼(4096 또는 8192 FFT)과 출력 레벨 미터를 켤 수 있다. 선택한 출력 장치의 WASAPI 루프백을 사용한다. 스테레오의 스펙트럼은 두 채널의 전력을 합산 평균하며, 그 외 배치는 첫 번째 채널을 표시한다. 미터는 스테레오 L/R 또는 전체 채널의 최대값을 표시한다. 측정값은 sample peak이며, 입력 EQ의 이론 Gain이나 실제 클리핑 표시와는 구분된다. 같은 장치의 다른 앱 소리가 섞일 수 있으며 APO 전후의 정확한 측정 지점은 Windows 실기로 확인해야 한다. 끄거나 비교 창을 닫으면 캡처와 분석을 중지한다.

청음은 장치별 구성 범위를 고정하고 일반 편집기의 설정 쓰기를 잠시 막는다. Worker가 최신 요청을 병합하고 실제 config.txt를 원자적으로 교체한다. 임시 Gain은 프리셋과 최종 적용에 포함하지 않는다. 편집기 데이터 폴더의 `eq-audition.json`에는 마지막으로 확정한 파일과 쓰기 전후 해시가 남는다. 비교를 닫거나 장치가 바뀌면 마지막 확정 파일을 복원한다. 다음 실행에서는 자동으로 복원을 시도하되 다른 프로그램이 설정을 바꿨거나 경로가 달라졌으면 원본과 현재 파일, 기록을 보존하고 적용을 차단한다. 최종 적용에 성공한 경우 이후 청음은 새 확정 상태를 기준으로 복원한다.

Fletcher의 그래프 중심 화면과 CAGEq의 비교 흐름을 참고했다. 구현은 personalAPO와 원본 Equalizer APO의 기존 구성 요소를 재사용한다. [Fletcher](https://github.com/andrewsalinas09/Fletcher) · [CAGEq](https://github.com/michaelapel-80/CAGEq)

### Windows 빌드 및 실행

트레이에서 기존 앱을 완전히 종료하고 저장소 루트의 일반 x64 PowerShell에서 실행한다. UI 대상은 기존 스테이징 경로에 Manager와 편집기를 함께 배치한다. 기존 APO DLL과 보호 도구를 재사용한다.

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
