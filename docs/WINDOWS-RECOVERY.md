# 장치 식별 및 승인형 복구 검증

기준 버전 `a516e6dc`에서 Windows 빌드와 보호 패키지 배치, EQ·프리셋, DAC 재연결, 스피커 등록·해제 및 v4 설정과 승인형 모드 유지를 확인했다. 세 장치에서 Stable ID와 Container ID를 수집했으나 부모·물리 장치·Hardware ID 등 PnP 속성은 비어 있었다. Render 두 장치의 기록과 파일 ACL을 확인했다. 이번 변경의 Windows 빌드, 상위 경로 ACL, 실제 R1 및 원상복구 검증은 대기 중이다. 실제 복구 시험은 복원 가능한 격리 환경에서 진행한다. [검증 기록](../ROADMAP.md)

## 통합 갱신

트레이에서 Manager와 편집기를 완전히 종료하고 일반 x64 PowerShell에서 실행한다. UI 대상에 Manager 빌드와 앱 폴더 배치가 포함된다. 기존 보호된 Device Selector와 DSP DLL을 사용한다.

```powershell
$ErrorActionPreference = 'Stop'
git pull --ff-only origin main
if ($LASTEXITCODE) { throw 'Git update failed' }
foreach ($target in 'UI','RecoveryHelper') {
    .\scripts\windows\Build-OriginalX64.ps1 -Target $target
}
$package = "build-dev-helper-recovery-$([guid]::NewGuid().ToString('N'))"
.\scripts\windows\New-DevApoPackage.ps1 -RecoveryHelperOnly -PackageDirectory $package
```

패키지와 검토한 `Update-DevApoDeviceSelector.ps1`, `DevApoLifecycle.ps1`을 일반 사용자가 쓸 수 없는 스테이징 폴더에 복사하고, 신뢰하는 별도 경로에서 매니페스트 해시를 확인한다. 관리자 x64 PowerShell에서 실행한다.

```powershell
Set-Location 'C:\staging'
$package = Read-Host '보호 스테이징에 복사한 Helper 패키지 폴더'
$hash = Read-Host '별도로 확인한 Helper 매니페스트 SHA-256'
.\Update-DevApoDeviceSelector.ps1 -RecoveryHelperOnly -PackageDirectory $package -ManifestSha256 $hash -WhatIf
.\Update-DevApoDeviceSelector.ps1 -RecoveryHelperOnly -PackageDirectory $package -ManifestSha256 $hash
```

일반 권한으로 `.\x64\Release\personalAPO-app\personalAPO.exe`를 연다. 기존 EQ, 별칭과 프리셋을 확인하고 DAC를 다시 연결한다. 정상 연결과 일반 EQ 편집을 확인하는 동안 승인 창이나 서비스 재시작이 나타나는지 확인한다. 트레이의 **수동 복구**에서 상황에 따라 슬롯 복구, 부분 등록 복구 또는 장치 이전을 확인할 수 있다.

## R3 장치 이전

예전에 등록한 장치의 연결 정보가 바뀌었고 동일한 교체 장치가 하나로 확인되면 트레이에 **장치 변경 감지 · 이전 내용 확인**이 표시된다. 친숙한 이름과 모델은 일치 근거에 포함하지 않는다. 대상에 설정·별칭·복구 대상이 이미 있거나 장치를 고유하게 확인할 수 없으면 기존 설정을 유지한다.

1. 수동 복구 메뉴에서 이전 내용을 확인한다. 교체 장치에 보호된 기록이 없으면 Device Selector가 현재 등록만 읽어서 확인한다. 이 단계의 변경 범위는 교체 장치의 보호된 확인 기록이다. 교체 장치에 검증된 등록이 없거나 기존 기록이 다른 Endpoint와 충돌하면 장치 관리에서 별도로 확인한다.
2. 이전 장치의 별칭 및 교체 장치를 확인하고 승인한다. 새 장치에서 기존 EQ 전원, 프리앰프·필터, 프리셋 및 프로그램 연결을 확인한다. 기존 장치의 APO 등록은 유지되며 오디오 서비스를 다시 시작하지 않는다. 실제 음향은 별도로 확인한다.
3. 격리 Windows에서는 여러 동일 모델, 기존 설정 충돌, 등록 확인 취소, 설정 저장 중 중단, 재실행 뒤 복원을 확인한다. 이전 처리 중 `endpoint-migration.json`이 남으면 Manager와 편집기를 다시 실행해 상태를 확인한다. 다른 변경과 충돌해 자동 정리를 할 수 없다면 해당 기록과 원본 백업을 보관하고 복원 가능한 체크포인트에서 검증한다.

R3는 별칭·편집기 설정·APO 설정을 검증한 뒤 개별 파일을 교체하고 Manager 매핑을 마지막에 저장한다. 여러 파일이 동시에 바뀌는 트랜잭션은 제공되지 않는다. 중간 종료 시 저널로 기존 매핑 기준의 복원을 시도하고, 승인 후 다른 변경이 발견되면 파일을 덮어쓰지 않는다. 실제 R1·R2·R3 및 서비스 실패 시험은 격리 환경에서 진행한다.

## R2 미리보기 및 격리 검증

- 실제 등록 변경 없이 현재 장치의 FX 값과 형식, 처리 모드, 보호 기록과 기존 Child APO 이력을 확인한다. 아래의 `Get-DevApoDiagnostics.ps1 -Recovery`와 트레이의 **수동 복구** 메뉴를 사용한다. 정상 Render 마스크 20은 R2 후보가 없어야 한다. Criter CRT Capture 마스크 4는 수동 관리로 표시되어야 한다.
- 확인된 Render SFX/MFX(12) 또는 SFX/EFX(20)에서 한 슬롯만 비어 있는 시험 이미지를 준비하고 복원 가능한 체크포인트를 확인한다. 트레이에서 **등록 재구성 미리보기**를 열어 장치와 추가될 한 값을 확인하고, 우선 미리보기에서 취소한다. 다음 시험에서 UAC를 거부하고, 별도 시험에서 UAC 통과 후 Helper 확인을 취소한다. 각 경우에 FX·이력·오디오 서비스 상태를 대조한다.
- 승인 경로에서는 기존 값과 ACL·Child APO 이력·설정·프리셋이 유지됐는지 확인한다. 추가된 값은 화면에서 승인한 개인 APO GUID 한 개여야 한다. 서비스 재시작은 한 번 관찰하고, 실제 EQ의 청감 변화는 별도로 검증한다.
- 격리 시험에서 승인 전후 상태가 바뀐 경우 적용이 중단되는지 확인한다. 실패와 원상복구 시 기존 FX 값의 형식·데이터를 대조한다. 결과를 확정할 수 없는 경우 `repair.blocked`가 유지되어야 한다. 레지스트리를 수동으로 지우거나 원상복구용 표시 파일을 삭제하는 방식은 사용하지 않는다.
- 충돌한 제조사/타사 슬롯, 다중 APO, 알 수 없는 형식, 처리 모드·향상 기능 불일치, 누락·변경된 이력 또는 모호한 Capture 모드는 수동 관리한다. R2가 Device Selector의 기존 등록 상태와 같은 값을 표시하는지만 대조한다.

## 재현 및 복원

1. 시험 VM의 체크포인트를 만들고 별도 복사본에서 복원이 가능한지 먼저 확인한다. 트레이를 종료하고 기존 대상 파일, config 디렉터리 및 프리셋을 보관한다. 테스트 전후 동일 Endpoint GUID로 아래 진단을 저장한다.
2. 일반 권한으로 앱을 실행한다. 장치 관리에서 시험 장치의 등록을 승인한다. 기존 등록 장치는 장치 관리의 고급 옵션에서 **복구 기록 확인**을 선택하고 적용한다. 관리자 승인 후 현재 슬롯과 설치 이력을 확인해 기록을 보완한다. 이 작업은 등록 모드를 바꾸거나 오디오를 다시 시작하지 않는다. 거부·취소 시 레지스트리와 서비스가 유지되는지 확인한다. 다른 계정으로 관리자 자격을 입력하면 해당 기록은 원래 사용자의 R1 승인에 사용할 수 없다.
3. 사용 안 함이 기본인지 확인한 뒤 **승인 후 자동 복구**를 선택한다. 정상 재연결·EQ 편집·기본 장치 전환에서 UAC와 서비스 재시작이 없는지 확인한다. 가입 장치의 모든 FX 슬롯만 비어 있고 설치 이력이 유지된 사전 준비 시험 이미지에서 R1을 확인한다. 그런 이미지가 없으면 정상 장치의 레지스트리를 지우지 말고 이 시험을 보류한다.
4. 첫 시험에서는 UAC에서 취소한다. 다음 시험에서는 체크포인트 복원 후 UAC를 통과하고 Helper의 장치별 확인에서 취소한다. 각 시험에서 Manager를 다시 시작하거나 알림을 받아도 같은 사건을 다시 묻지 않는지 확인한다. UAC는 Helper 실행 권한을, Helper 확인은 표시된 장치의 슬롯 복구와 오디오 중단을 승인한다. 원래 체크포인트로 돌아가 승인 경로를 시험한다. 슬롯, 설치 모드·제조사 구성, 오디오 서비스 복원, 출력 -12 dB 및 입력 녹음을 각각 확인한다. 원래 설정과 프리셋을 비교한다.
5. 알 수 없는 모드·변경된 설치 이력·부분 슬롯은 장치 관리에서 검토한다. 다른 Endpoint ID는 직접 확인 후 별도 장치로 등록하고 기존 프리셋을 명시적으로 선택한다. 동일 모델이 여럿이면 기존 매핑을 유지한다. 중단된 작업이나 일부 실패한 일괄 작업은 상태를 읽은 뒤 해당 장치만 재확인한다.
6. 보호된 설치 폴더의 repair.blocked는 중단되거나 결과가 불확실한 복구의 표시다. 서비스 상태·슬롯·장치 설정과 백업을 대조한다. 시험에서는 검증된 체크포인트로 복원한다. 표시 파일 삭제로 재시도하지 않는다.
7. 시험 후 같은 VM 체크포인트로 되돌려 등록 상태와 원래 음향이 복원됐는지 확인한다. 입력·일괄 등록, 절전·복귀, 동일 모델 교체, 롤백 실패 및 다중 사용자 검증을 따로 기록한다.

```powershell
Start-Process .\x64\Release\personalAPO-app\personalAPO.exe
$endpoint = [guid](Read-Host '시험 장치 Endpoint GUID')
.\scripts\windows\Get-DevApoDiagnostics.ps1 -Direction Render -EndpointGuid $endpoint
```

## 장치 식별 및 입력 모드 확인

`DeviceAPOInfo::install()`은 Capture의 LFX일 때 슬롯 1, SFX/MFX 또는 SFX/EFX일 때 슬롯 5에 Pre-mix를 기록한다. Capture에는 Post-mix를 기록하지 않으므로 슬롯 5만으로 선택했던 현대 모드를 구분할 수 없다. 이전 Manager는 지원 범위 밖의 조합을 `00`으로 저장했다. Criter CRT가 실제로 슬롯 5를 사용하는지는 아래 읽기 전용 진단으로 확인한다. 슬롯 5는 수동 관리로 분류한다. 기존 Capture 슬롯 1과 Render 모드는 이전 R1 허용 범위를 사용한다. R1은 지정된 FX 슬롯이 모두 비어 있고 처리 모드·향상 기능·버전 2 설치 이력이 일치해야 한다.

일반 x64 PowerShell에서 저장된 v4 식별 정보, 보호된 R1 기록과 ACL, 현재 슬롯·처리 모드를 비교한다. 출력에는 장치·계정 식별자가 들어 있다.

```powershell
$endpoint = [guid](Read-Host '시험 장치 Endpoint GUID')
.\scripts\windows\Get-DevApoDiagnostics.ps1 -Direction Capture -EndpointGuid $endpoint -Recovery
```

PnP 진단은 일반 권한 x64 Native Tools Developer PowerShell에서 실행한다. `Capture`와 `Render` 중 시험 장치의 방향을 사용한다.

```powershell
$repo = (Get-Location).Path
$testDir = New-Item -Type Directory (Join-Path $env:TEMP ([guid]::NewGuid().ToString()))
Push-Location $testDir
try {
    cl /nologo /EHsc /std:c++17 /D_WIN32_WINNT=0x0A00 "$repo\tests\RecoveryIdentityWindows.cpp" "$repo\Manager\IdentityProperties.cpp" "$repo\Manager\SlotObservation.cpp" ole32.lib uuid.lib advapi32.lib cfgmgr32.lib setupapi.lib
    if ($LASTEXITCODE) { throw 'Identity diagnostic build failed' }
    .\RecoveryIdentityWindows.exe Capture $endpoint.ToString('B')
    if ($LASTEXITCODE) { throw 'Endpoint identity could not be verified' }
} finally { Pop-Location }
```

직접 경로는 Endpoint InstanceId의 속성 형식, CM 호출 결과와 노드 ID 되읽기를 검사한다. 보조 경로는 해당 엔드포인트의 유일한 DeviceTopology 연결이 가리키는 어댑터를 식별한다. 연결이 모호하거나 확인할 수 없으면 추정하지 않는다. 보조 경로는 연결 어댑터 증거를 제공하며, 직접 확인할 수 없는 즉시 부모 항목은 비어 있을 수 있다. 기존 PnP 증거가 충돌하면 보존하고 수동 확인을 요청한다. [Microsoft Device Properties](https://learn.microsoft.com/windows/win32/coreaudio/device-properties) · [Microsoft DeviceTopology](https://learn.microsoft.com/windows/win32/coreaudio/using-the-ikscontrol-interface-to-access-audio-properties)

## 유휴 자원 측정

`fc99bc9` 사용자 Windows 결과다.

| 회차 | 시간 (초) | CPU (ms) | Working Set 시작 / 끝 (MiB) | Private Bytes 시작 / 끝 (MiB) |
|---|---:|---:|---:|---:|
| 1 | 60.005 | 0 | 21.574 / 21.781 | 2.793 / 2.824 |
| 2 | 60.018 | 0 | 21.781 / 21.895 | 2.824 / 2.887 |
| 3 | 60.007 | 0 | 21.895 / 21.844 | 2.887 / 2.797 |


 같은 전원 구성과 연결 장치 수에서 이전 버전과 현재 버전의 60초 유휴 CPU, Working Set, Private Bytes를 비교한다. 동일한 DAC 연결·해제 횟수와 관측 시간을 기록해 이벤트 처리 구간의 CPU 시간도 비교한다. [Manager 측정 명령](WINDOWS-MANAGER.md)

## Windows 전용 테스트

저장소 루트에서 **일반 권한 x64 Native Tools Developer PowerShell**로 실행한다. 두 테스트는 HKCU의 임의 이름 휘발성 테스트 키만 생성·정리한다. 실제 APO 키는 건드리지 않는다.

```powershell
$repo = (Get-Location).Path
$testDir = New-Item -Type Directory (Join-Path $env:TEMP ([guid]::NewGuid().ToString()))
Push-Location $testDir
try {
    cl /nologo /EHsc /std:c++17 /D_WIN32_WINNT=0x0A00 "$repo\tests\RegistryWatcherWindows.cpp" "$repo\Manager\RegistryWatcher.cpp" advapi32.lib user32.lib ole32.lib
    if ($LASTEXITCODE) { throw 'Watcher test build failed' }
    .\RegistryWatcherWindows.exe
    if ($LASTEXITCODE) { throw 'Watcher test failed' }
    cl /nologo /EHsc /std:c++17 /D_WIN32_WINNT=0x0A00 "$repo\tests\RecoveryAuthorizationWindows.cpp" advapi32.lib ole32.lib bcrypt.lib shell32.lib
    if ($LASTEXITCODE) { throw 'Authorization test build failed' }
    .\RecoveryAuthorizationWindows.exe
    if ($LASTEXITCODE) { throw 'Authorization test failed' }
} finally { Pop-Location }
```

완전 자동 복구는 비활성이다. 승인형 R1 및 R2의 통합 검증과 R3 장치 이전 개발이 남아 있다. 무인 권한 위임은 주 로드맵 완료 또는 사용자 명시 요청 이후 검토한다.
