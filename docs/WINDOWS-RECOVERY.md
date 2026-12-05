# 장치 식별 및 승인형 복구 검증

기준 버전 b064063b에서 스피커 EQ의 무재부팅 등록·해제 및 같은 허브 내 DAC 재연결을 사용자 Windows에서 확인했다. 아래 명령과 새 R1 경로는 Windows 검증 대기다. 관리자 권한을 요구하는 시험은 복원 가능한 격리 환경에서만 승인한다.

## 갱신

트레이에서 완전히 종료하고 일반 x64 PowerShell에서 실행한다. 패키지 경로는 새 폴더를 사용한다.

```powershell
$ErrorActionPreference = 'Stop'
git pull --ff-only origin main
if ($LASTEXITCODE) { throw 'Git update failed' }
foreach ($target in 'DeviceSelector','RecoveryHelper','UI') {
    .\scripts\windows\Build-OriginalX64.ps1 -Target $target
}
.\scripts\windows\New-DevApoPackage.ps1 -DeviceSelectorOnly -PackageDirectory .\build-dev-selector-r1
.\scripts\windows\New-DevApoPackage.ps1 -RecoveryHelperOnly -PackageDirectory .\build-dev-helper-r1
.\tests\RecoveryPackage.ps1
```

UI 빌드에 Manager가 포함된다. DSP DLL 및 Qt 런타임은 기존 보호된 개발 설치를 재사용한다. 두 매니페스트 해시를 신뢰하는 빌드 경로에서 각각 검증한다. 패키지와 검토한 Update-DevApoDeviceSelector.ps1, DevApoLifecycle.ps1을 일반 사용자가 쓸 수 없는 스테이징 폴더에 복사한다. 관리자 x64 PowerShell에서 실행한다.

```powershell
Set-Location 'C:\staging'
$selector = Read-Host '별도로 확인한 Selector 매니페스트 SHA-256'
$helper = Read-Host '별도로 확인한 Helper 매니페스트 SHA-256'
.\Update-DevApoDeviceSelector.ps1 -PackageDirectory .\build-dev-selector-r1 -ManifestSha256 $selector -WhatIf
.\Update-DevApoDeviceSelector.ps1 -RecoveryHelperOnly -PackageDirectory .\build-dev-helper-r1 -ManifestSha256 $helper -WhatIf
.\Update-DevApoDeviceSelector.ps1 -PackageDirectory .\build-dev-selector-r1 -ManifestSha256 $selector
.\Update-DevApoDeviceSelector.ps1 -RecoveryHelperOnly -PackageDirectory .\build-dev-helper-r1 -ManifestSha256 $helper
```

## 재현 및 복원

1. 시험 VM의 체크포인트를 만들고 별도 복사본에서 복원이 가능한지 먼저 확인한다. 트레이를 종료하고 기존 대상 파일, config 디렉터리 및 프리셋을 보관한다. 테스트 전후 동일 Endpoint GUID로 아래 진단을 저장한다.
2. 일반 권한으로 앱을 실행한다. 장치 관리에서 시험 장치의 등록을 승인한다. 기존 등록 장치는 같은 모드로 명시적으로 적용해 보호된 등록 기록을 만든다. 거부·취소 시 레지스트리와 서비스가 유지되는지 확인한다. 다른 계정으로 관리자 자격을 입력하면 해당 기록은 원래 사용자의 R1 승인에 사용할 수 없다.
3. 사용 안 함이 기본인지 확인한 뒤 **승인 후 자동 복구**를 선택한다. 정상 재연결·EQ 편집·기본 장치 전환에서 UAC와 서비스 재시작이 없는지 확인한다. 가입 장치의 모든 FX 슬롯만 비어 있고 설치 이력이 유지된 사전 준비 시험 이미지에서 R1을 확인한다. 그런 이미지가 없으면 정상 장치의 레지스트리를 지우지 말고 이 시험을 보류한다.
4. R1을 취소해 Manager 재시작과 추가 알림 후에도 같은 사건의 승인 요청이 반복되지 않는지 확인한다. 원래 체크포인트로 돌아가 승인 경로를 시험한다. 슬롯, 설치 모드·제조사 구성, 오디오 서비스 복원, 출력 -12 dB 및 입력 녹음을 각각 확인한다. 원래 설정과 프리셋을 비교한다.
5. 알 수 없는 모드·변경된 설치 이력·부분 슬롯은 장치 관리에서 검토한다. 다른 Endpoint ID는 직접 확인 후 별도 장치로 등록하고 기존 프리셋을 명시적으로 선택한다. 동일 모델이 여럿이면 기존 매핑을 유지한다. 중단된 작업이나 일부 실패한 일괄 작업은 상태를 읽은 뒤 해당 장치만 재확인한다.
6. 보호된 설치 폴더의 repair.blocked는 중단되거나 결과가 불확실한 복구의 표시다. 서비스 상태·슬롯·장치 설정과 백업을 대조한다. 시험에서는 검증된 체크포인트로 복원한다. 표시 파일 삭제로 재시도하지 않는다.
7. 시험 후 같은 VM 체크포인트로 되돌려 등록 상태와 원래 음향이 복원됐는지 확인한다. 입력·일괄 등록, 절전·복귀, 동일 모델 교체, 롤백 실패 및 다중 사용자 검증을 따로 기록한다.

```powershell
Start-Process .\x64\Release\personalAPO-app\personalAPO.exe
$endpoint = [guid](Read-Host '시험 장치 Endpoint GUID')
.\scripts\windows\Get-DevApoDiagnostics.ps1 -Direction Render -EndpointGuid $endpoint
```

입력은 Capture를 사용한다. 부분 등록, 모호한 SFX 단독 모드, 읽기 실패 및 변경된 OEM 이력에는 R1을 적용하지 않는다. 유효한 관리자 등록 기록이 없는 기존 설치에서는 장치 관리에서 본인이 확인한 설치 모드를 명시적으로 적용해야 한다. 같은 전원 구성과 연결 장치 수에서 이전 버전과 현재 버전의 60초 유휴 CPU, Working Set, Private Bytes를 비교한다. 동일한 DAC 연결·해제 횟수와 관측 시간을 기록해 이벤트 처리 구간의 CPU 시간도 비교한다. [Manager 측정 명령](WINDOWS-MANAGER.md)

## Windows 전용 테스트

저장소 루트에서 **일반 권한 x64 Native Tools Developer PowerShell**로 실행한다. 첫 테스트는 HKCU의 임의 이름 휘발성 테스트 키만 생성·정리하고, 두 번째 테스트는 읽기 전용이다.

```powershell
$repo = (Get-Location).Path
$testDir = New-Item -Type Directory (Join-Path $env:TEMP ([guid]::NewGuid().ToString()))
Push-Location $testDir
try {
    cl /nologo /EHsc /std:c++17 /D_WIN32_WINNT=0x0A00 "$repo\tests\RegistryWatcherWindows.cpp" "$repo\Manager\RegistryWatcher.cpp" advapi32.lib user32.lib ole32.lib
    if ($LASTEXITCODE) { throw 'Watcher test build failed' }
    .\RegistryWatcherWindows.exe
    if ($LASTEXITCODE) { throw 'Watcher test failed' }
    cl /nologo /EHsc /std:c++17 /D_WIN32_WINNT=0x0A00 "$repo\tests\RecoveryAuthorizationWindows.cpp" advapi32.lib ole32.lib bcrypt.lib
    if ($LASTEXITCODE) { throw 'Authorization test build failed' }
    .\RecoveryAuthorizationWindows.exe
    if ($LASTEXITCODE) { throw 'Authorization test failed' }
} finally { Pop-Location }
```

완전 자동 모드는 비활성이다. 작업 스케줄러 권한과 다중 세션 호출자 검증·철회가 준비되지 않아 예약 작업을 생성하지 않는다. Windows 빌드, 실제 승인·거부 및 복구 검증 전에는 배포 승인을 보류한다.
