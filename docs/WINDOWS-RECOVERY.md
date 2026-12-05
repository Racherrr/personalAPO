# 장치 식별 및 승인형 복구 검증

## 확인된 Windows 결과

기준 커밋 `49e28b2800b0e231e372895f3292ba0c8d133fd2`에서 사용자는 Windows x64 빌드와 UI·Manager·Device Selector·Recovery Helper 보호 배치를 완료했다.

- 기본 회귀 7개 통과. 앱 시작, 기존 EQ와 전원 상태 유지, 장치 별칭과 프리셋 유지, DAC 분리·재연결, 불필요한 복구 승인 없음, 수동 복구 트레이 메뉴 동작, Device Selector 시작·취소를 확인했다.
- Windows 네이티브 `RegistryWatcherWindows`와 `RecoveryAuthorizationWindows` 통과.

승인형 R1·R2·R3 구현과 검토 범위의 보안 보강을 완료했다. 실제 복구 성공 여부는 아래 격리 Windows 체크리스트에서 별도로 검증하며, 출시 전 통과가 필요하다. 이번 최종 정리는 문서 갱신으로 기존 바이너리를 계속 사용한다. [로드맵](../ROADMAP.md)

## 통합 갱신

아래 명령은 새 시험 환경을 준비하거나 실행 파일 변경을 배치할 때 사용한다.

트레이에서 Manager와 편집기를 완전히 종료한다. 저장소 루트의 일반 x64 PowerShell에서 실행한다. UI 대상이 Manager도 빌드한다. 세 대상의 빌드가 성공한 뒤에만 새 패키지 두 개를 생성한다. 기존 DSP DLL, Qt 런타임 및 설정을 사용한다.

```powershell
$ErrorActionPreference = 'Stop'
git pull --ff-only origin main
if ($LASTEXITCODE) { throw 'Git update failed' }
foreach ($target in 'UI','DeviceSelector','RecoveryHelper') {
    .\scripts\windows\Build-OriginalX64.ps1 -Target $target
}
$batch = "build-dev-recovery-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $batch | Out-Null
.\scripts\windows\New-DevApoPackage.ps1 -DeviceSelectorOnly -PackageDirectory "$batch\selector"
.\scripts\windows\New-DevApoPackage.ps1 -RecoveryHelperOnly -PackageDirectory "$batch\helper"
```

두 하위 폴더와 검토한 `Update-DevApoDeviceSelector.ps1`, `DevApoLifecycle.ps1`을 일반 사용자가 쓸 수 없는 스테이징 폴더로 복사한다. 별도로 확인한 각 매니페스트 SHA-256을 준비하고 아래를 **한 번의 관리자 x64 PowerShell 세션**에서 실행한다. 둘 다 갱신한 후 앱을 연다. 새 Manager와 Helper는 실행 요청에 계정과 세션을 함께 확인한다.

```powershell
$ErrorActionPreference = 'Stop'
Set-Location 'C:\staging'
$selectorHash = Read-Host '별도로 확인한 Device Selector 매니페스트 SHA-256'
$helperHash = Read-Host '별도로 확인한 Recovery Helper 매니페스트 SHA-256'
foreach ($preview in $true,$false) {
    .\Update-DevApoDeviceSelector.ps1 -PackageDirectory .\selector -ManifestSha256 $selectorHash -WhatIf:$preview
    .\Update-DevApoDeviceSelector.ps1 -RecoveryHelperOnly -PackageDirectory .\helper -ManifestSha256 $helperHash -WhatIf:$preview
}
```

저장소의 **일반 권한** PowerShell에서 `Start-Process .\x64\Release\personalAPO-app\personalAPO.exe`를 실행한다. 기존 EQ 전원과 설정, 별칭, 프리셋을 확인한다. 평소 사용하는 DAC를 다시 연결하고 정상 재연결과 EQ 편집 중 복구 승인이 뜨지 않는지 확인한다. 트레이의 **수동 복구**를 열어 상태를 확인한다. 일반 확인에는 실제 복구를 실행할 필요가 없다.

## 격리 Windows 통합 검증 체크리스트

아래는 모두 미검증이며 출시 전에 통과해야 한다. 복원 가능한 VM 또는 격리 Windows 시험 PC에 준비된 시험 이미지에서만 수행한다. 시작 전에 체크포인트를 만들고 별도 복사본에서 복원을 확인한다. 기존 대상 파일, config 디렉터리와 프리셋을 보관한다. 각 사례 전후에 같은 Endpoint GUID의 상태를 비교하고, 다음 시험 전에 체크포인트로 되돌린다. 실제 복구용 이미지와 장애 주입 수단은 준비된 격리 환경에서만 사용한다. 작업 중단 표시인 `repair.blocked`나 이전 저널이 남으면 증거를 보관하고 검증된 체크포인트로 복원한다.

- [ ] **기록 확인과 정상 경로** · 기존 등록 장치에서 Device Selector의 **복구 기록 확인**을 실행한다. 기록만 갱신할 때 음향이 유지되는지, 정상 재연결·EQ 편집·기본 장치 전환 시 UAC와 서비스 재시작이 없는지 확인한다. 다른 계정으로 승인한 기록과 조회 불가능한 기록은 현재 사용자 복구에 사용되지 않아야 한다.
- [ ] **R1 실제 슬롯 복구** · 지원되는 Render 또는 Capture Legacy에서 기존 설치 이력과 보호 기록이 유지되고 관련 FX 슬롯이 비어 있는 시험 이미지를 사용한다. 승인한 슬롯만 복구하고 기존 설치 모드·제조사 데이터·FX 권한·설정과 프리셋이 유지되는지 확인한다.
- [ ] **R2 실제 부분 슬롯 복구** · Render SFX/MFX(12) 또는 SFX/EFX(20)의 한 슬롯 누락 시험 이미지에서 미리보기의 단일 값만 추가되는지 확인한다. 처리 모드, 다른 값과 ACL, Child APO 이력을 비교한다. 정상 Render 마스크 20은 후보가 없어야 하고 Capture 마스크 4, OEM 충돌, 다중 APO, 형식·처리 모드·향상 기능 불일치와 변경된 이력은 수동 관리로 남아야 한다.
- [ ] **R3 실제 장치 이전** · 고유 교체 장치에 독립적으로 확인된 등록이 있는 경우, 논리 ID·별칭·EQ 전원·필터·프리셋·프로그램 연결이 유지되는지 확인한다. 기존 등록·제조사 이력·보호 기록과 오디오 서비스 상태는 그대로여야 한다. 목적지 설정 충돌, 등록 확인 실패, 등록 확인 취소와 동일 후보 중복 시 이전을 거부해야 한다.
- [ ] **UAC·작업 취소와 승인 후 상태 변경** · R2 미리보기와 R1·R2의 UAC 및 Helper 확인에서 각각 취소한다. R1의 **승인 후 자동 복구** 경로도 시험한다. 장치·슬롯·서비스가 유지되고 같은 사건의 승인 요청이 반복되지 않아야 한다. 승인 후 장치, FX 값·권한 또는 설치 이력이 바뀌면 쓰기를 중단해야 한다. 동시 요청, 미지정·비활성 장치와 설정 파일 누락에서도 차단을 확인한다. R3는 만료·불일치 토큰과 승인 후 바뀐 파일에 매핑을 저장하지 않아야 한다.
- [ ] **중단·롤백·복원 실패** · R1·R2의 부분 쓰기, 종료, 정상 롤백, 복원 확인 실패를 구분해 검증한다. 복원 상태를 확정할 수 없으면 interlock이 유지되어야 한다. R3는 저널 생성, 설정·초안·별칭 각각의 저장, Manager 매핑 저장, 응답 유실 직후를 나누어 재실행한다. 옛 매핑이면 복원하고 새 매핑이면 새 파일을 대조하며, 충돌·손상 시 저널과 외부 변경을 보존해야 한다.
- [ ] **서비스 실패와 실제 DSP** · 확인된 R1·R2 변경 뒤 오디오 서비스 전이 및 이전에 실행 중이던 종속 서비스의 복원을 확인한다. 서비스 재시작 실패 시 별도 실패 상태와 interlock을 확인한다. 실제 처리 확인은 출력의 고정 신호와 프리앰프 -12 dB 변화, 입력의 테스트 녹음으로 수행한다. R3 이후에도 교체 장치에서 실제 EQ 변화를 청감 또는 신호로 확인한다.
- [ ] **하드웨어·세션·장시간 안정성** · 내장 출력, USB DAC, 입력 Legacy, 입력·출력 일괄 등록, USB 연결 위치와 드라이버 변경, 동일 모델 여러 대, 절전·복귀 및 다른 로그인 세션을 구분해 기록한다. 장시간 메모리와 반복 장치 이벤트를 확인하고, 이전 빌드와 동일 조건에서 재연결 비용을 비교한다.
- [ ] **보호 파일 변조 저항성** · 격리 스테이징에서 매니페스트나 페이로드가 불일치할 때 보호 갱신을 거부하는지 확인한다. 보호된 실행 파일·Qt 구성 요소·복구 기록의 경로, 소유권·ACL 또는 재분석 지점 검사가 실패할 때 승인형 쓰기가 진행되지 않아야 한다.

격리 환경의 일반 x64 PowerShell에서 시험 장치에 대해 등록 근거를 읽을 수 있다. 입력 장치는 `-Direction Capture`를 사용한다.

```powershell
$endpoint = [guid](Read-Host '시험 장치 Endpoint GUID')
.\scripts\windows\Get-DevApoDiagnostics.ps1 -Direction Render -EndpointGuid $endpoint -Recovery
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

`49e28b2` 사용자 Windows 실측이다.

| 활동 | 시간 (초) | CPU (ms) | Working Set 시작 / 끝 (MiB) | Private Bytes 시작 / 끝 (MiB) |
|---|---:|---:|---:|---:|
| 유휴 1 | 60.018 | 0 | 27.918 / 27.918 | 3.563 / 3.563 |
| 유휴 2 | 60.005 | 0 | 27.918 / 28.145 | 3.563 / 3.625 |
| 유휴 3 | 60.006 | 15.625 | 28.145 / 28.246 | 3.625 / 3.656 |
| DAC 재연결 | 42.007 | 0 | 28.246 / 28.293 | 3.656 / 3.652 |

유휴 180.029초 동안 한 논리 코어 기준 평균 CPU는 약 0.0087%였다. 유휴 구간 종료 평균은 Working Set 28.10 MiB, Private Bytes 3.61 MiB였다. DAC 재연결은 성공했다. CPU 0 ms는 측정값이며 실제 처리 비용은 측정 해상도보다 작을 수 있다. DAC 구간 42.007초에는 사용자의 조작 시간이 포함된다.

이전 `fc99bc9` 사용자 측정은 참고값이다. 유휴 세 구간의 기록상 CPU는 0 ms였고, 구간 종료 평균은 Working Set 21.84 MiB, Private Bytes 2.84 MiB였다. 메모리 관측값은 과거 기록보다 높지만 원인과 장시간 추세는 확인되지 않았다. 이전 버전의 동일 조건 재연결 비용과 장시간 메모리 안정성은 미검증이다. 현재 짧은 측정 결과만으로 추가 최적화에 착수할 근거는 부족하다.

| 회차 | 시간 (초) | CPU (ms) | Working Set 시작 / 끝 (MiB) | Private Bytes 시작 / 끝 (MiB) |
|---|---:|---:|---:|---:|
| 1 | 60.005 | 0 | 21.574 / 21.781 | 2.793 / 2.824 |
| 2 | 60.018 | 0 | 21.781 / 21.895 | 2.824 / 2.887 |
| 3 | 60.007 | 0 | 21.895 / 21.844 | 2.887 / 2.797 |


같은 PC·전원 모드와 연결 상태에서 편집기를 닫고 Manager만 실행한다. 30초 안정화 후 유휴 60초를 세 번 측정하고, 재연결 구간에서는 같은 DAC를 한 번 분리·연결하고 트레이에서 복귀를 확인한다. 기준과 새 버전에 같은 절차를 사용한다.

```powershell
$manager = Get-Process -Name personalAPO | Where-Object SessionId -eq (Get-Process -Id $PID).SessionId
if (@($manager).Count -ne 1) { throw 'Start one personalAPO Manager in this session.' }
function Measure-RecoveryWindow($Label, [scriptblock]$Activity) {
    $before = Get-Process -Id $manager.Id
    $cpu = $before.CPU
    $working = $before.WorkingSet64
    $private = $before.PrivateMemorySize64
    $watch = [Diagnostics.Stopwatch]::StartNew()
    & $Activity
    $watch.Stop()
    $after = Get-Process -Id $manager.Id
    [pscustomobject]@{
        Activity = $Label; Seconds = $watch.Elapsed.TotalSeconds
        CpuMs = ($after.CPU - $cpu) * 1000
        WorkingStartMiB = $working / 1MB; WorkingEndMiB = $after.WorkingSet64 / 1MB
        PrivateStartMiB = $private / 1MB; PrivateEndMiB = $after.PrivateMemorySize64 / 1MB
    }
}
Start-Sleep -Seconds 30
1..3 | ForEach-Object { Measure-RecoveryWindow "Idle $_" { Start-Sleep -Seconds 60 } }
Measure-RecoveryWindow 'DAC reconnect' {
    [void](Read-Host 'DAC를 한 번 분리·재연결하고 트레이 상태가 복귀한 뒤 Enter')
}
```

재연결 시간에는 사람의 조작 시간이 포함된다. CPU 시간과 함께 연결 직후 상태 갱신, 중복 알림 및 불필요한 승인 여부를 기록한다.

## Windows 전용 테스트

기준 `49e28b2`에서 두 테스트 모두 통과했다. 아래는 재현용 명령이다.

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
