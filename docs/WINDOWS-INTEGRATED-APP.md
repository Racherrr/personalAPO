# Windows 통합 앱 갱신 및 검증

## 구버전에서 갱신

이전 UI 창을 닫고 구버전 Manager 트레이에서 종료한다. 기존 사용자 설정은 %LOCALAPPDATA%\personalAPO 아래 그대로 둔다. 다음 명령은 통합 앱과 Qt 런타임을 전용 폴더에 배치한다.

    .\scripts\windows\Build-OriginalX64.ps1 -Target UI
    Start-Process .\x64\Release\personalAPO-app\personalAPO.exe

처음 실행하면 기존 personalAPO Manager 로그인 항목이 켜져 있던 계정의 시작 프로그램을 통합 앱으로 이전한다. 설정에서 이를 켜고 끌 수 있다. 로그인 명령은 --background로 실행된다. 트레이 왼쪽 클릭으로 편집기를 열고 오른쪽 메뉴에서 앱, 설정 또는 완전 종료를 선택한다. 편집기를 닫으면 그래프와 편집 객체를 해제한다. 오디오 장치 변경 알림과 복구 Dry-run은 Win32 Manager 로직을 계속 사용한다. Manager 상태는 내부 이벤트로 전달하고 상태 파일을 사용하지 않는다.

구버전 프로세스가 모두 종료됐고 통합 앱 시작 항목이 확인되면, 이전의 개발 빌드 폴더에 남은 두 EXE만 정리할 수 있다. 같은 폴더를 legacy 측정 기준으로 쓸 경우 해당 파일을 보관한다.

    Get-Process PersonalApoUI,PersonalApoManager -ErrorAction SilentlyContinue
    Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
    Remove-Item -LiteralPath '.\x64\Release\PersonalApoUI.exe','.\x64\Release\PersonalApoManager.exe' -WhatIf

경로와 항목을 확인하고 -WhatIf를 떼어 지운다. DSP DLL, Recovery Helper, 설치된 Device Selector와 사용자 데이터는 이 정리 대상에 포함하지 않는다.

새 개발 패키지에 앱을 넣으려면 기존 DSP/등록 빌드 결과가 준비된 상태에서 다음을 실행한다. application 하위는 일반 사용자 앱이고 관리자 승인 매니페스트는 기존 APO 페이로드에만 적용된다.

    .\scripts\windows\New-DevApoPackage.ps1 -PackageDirectory .\build-dev-apo-combined -IncludeApplication

장치 일괄 변경에는 이전 단계에서 추가한 Device Selector가 설치돼 있어야 한다. 필요한 PC에서만 기존 승인 갱신 절차를 사용한다. 이번 변경에 DSP DLL 재빌드, APO 재등록 또는 별도 Manager 배포는 필요하지 않다. [장치 도구 및 VST 갱신](WINDOWS-DEVICES-VST.md)

수동 슬롯 복구를 사용하는 PC에서는 별도 Helper를 승인된 보호 경로에 배치한다. 기존 산출물이 있으면 재사용한다. 필요한 경우 일반 콘솔에서 빌드하고 SHA-256을 검토한 뒤 관리자 콘솔에서 승인한다.

    .\scripts\windows\Build-OriginalX64.ps1 -Target RecoveryHelper
    Get-FileHash .\x64\Release\PersonalApoRecovery.exe -Algorithm SHA256
    .\Install-DevRecoveryHelper.ps1 -Binary 'C:\staging\PersonalApoRecovery.exe' -Sha256 '<승인된 SHA-256>'

## 확인 절차

- --background로 시작해 창이 뜨지 않는지 확인한다. 두 번 시작해 프로세스 하나를 유지하고 일반 실행이나 트레이 클릭으로 편집기가 열리는지 확인한다. 창 닫기, 재열기, 장치 연결 변화 감지, 완전 종료와 자동 복구 Dry-run 유지 여부를 확인한다.
- 장치 관리의 현재/예정 상태, 전체 선택·해제, 등록 취소, UAC, 부분 실패 및 제조사 APO 복원을 확인한다.
- 노드 추가 메뉴의 설정 불러오기에서 TXT와 내보낸 JSON을 시험한다. 추가와 교체 결과를 확인한다. 프리셋 메뉴의 가져오기와 내장 원본 복원도 시험한다. 지원되지 않는 범위/명령은 보존하며 활성 상태에서는 적용을 차단할 수 있다.
- 마이크 프리셋에 포함된 LoudMax, RNNoise, ATKExpander, ReverbSolo, GSnap을 한 번씩 열어 플러그인이 보고한 VST2 편집창 플래그와 실제 창 동작을 기록한다. 전용 창이 없는 경우 일반 파라미터 창을 확인한다. 동일 DLL의 두 노드에서 값과 ChunkData가 독립적인지 확인하고, 창을 닫은 뒤 녹음으로 효과가 유지되는지 확인한다. 플러그인별 Windows GUI 및 음향 결과는 검증 대기다.
- 연속 편집 중 변경마다 백업 파일이 생성되지 않는지 확인한다. 마지막 수정 뒤 1초가 지나면 다음 편집 구간으로 구분한다. 검증 가능한 최신 일반 백업 5개와 최초 원본을 보존한다. 환경 설정 진단의 이전 백업 정리는 이름과 내용의 SHA-256이 일치하는 백업만 대상으로 하며 최초 원본이 누락되면 중단한다.

구버전 Manager만 상주한 상태와, 통합 앱을 백그라운드로 시작한 상태 및 편집기 한 번을 열었다 닫은 상태를 같은 PC에서 각각 60초 측정한다.

    function Measure-PapoIdle([string]$Name) {
        $before = Get-Process -Name $Name -ErrorAction Stop
        if (@($before).Count -ne 1) { throw 'Run exactly one test instance.' }
        $clock = [Diagnostics.Stopwatch]::StartNew()
        Start-Sleep -Seconds 60
        $after = Get-Process -Id $before.Id -ErrorAction Stop
        [pscustomobject]@{
            Process = $Name
            CpuPercentOneCore = 100 * ($after.CPU - $before.CPU) / $clock.Elapsed.TotalSeconds
            WorkingSetMiB = $after.WorkingSet64 / 1MB
            PrivateBytesMiB = $after.PrivateMemorySize64 / 1MB
        }
    }
    Measure-PapoIdle PersonalApoManager  # 구버전만 실행한 경우
    Measure-PapoIdle personalAPO        # 구버전을 종료하고 통합 앱만 실행한 경우

Qt 런타임은 창을 닫은 뒤에도 프로세스에 남으므로 통합 앱의 유휴 메모리는 실측 비교가 필요하다. Windows 빌드·실행, 백그라운드 자원 및 실제 음향은 이번 작업 환경에서 검증하지 않았다.
