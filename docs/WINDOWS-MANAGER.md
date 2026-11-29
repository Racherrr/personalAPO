# personalAPO Manager 설계 및 Windows 검증

## Phase 2 종료 기록

사용자 Windows 환경에서 원본 Equalizer APO 1.4.2 x64 Release를 빌드했다. DSP 기준 측정과 재측정은 각각 30회 PASS였고, 비교 도구는 WITHIN_MARGIN 9개와 SHORT_RETEST 1개를 반환했다. 원본 측정 파일 보관, TCLAP 1.2.4 탐지, NSIS 3.10 공식 로컬 설치 파일의 고정 SHA-256 검증과 설치, Original·Benchmark 환경 검사를 확인했다. NSIS ANSI 플러그인 3종과 패키징 검증은 기존 절차를 보존하고 Phase 6으로 이관한다. Bypass 재측정, 클린 빌드 및 실제 오디오 장치와 APO 동작 검증은 미완료다. [빌드 문서](WINDOWS-X64-BUILD.md) · [DSP 기준 기록](WINDOWS-DSP-BASELINE-20261129.md)

## 구현 범위

Manager는 별도 MSBuild 프로젝트와 일반 사용자 권한으로 실행되는 Win32 프로세스다. Windows SDK, MSVC v143, C++17을 사용한다. CRT를 정적으로 링크해 Manager 실행에 별도 VC 런타임 설치를 요구하지 않는다. 기존 DSP 라이브러리나 Qt를 링크하지 않는다. 트레이 메뉴에 장치 및 APO 상태, 수동 새로 고침, 최근 이벤트, 종료를 제공한다. 이름 있는 로컬 뮤텍스로 로그인 세션당 한 개만 실행한다. 숨겨진 최상위 창이 알림을 받아 Explorer의 트레이 재생성 메시지를 처리한다.

Core Audio 콜백은 이벤트 비트를 기록하고 메시지를 전달한다. 250ms 단발 타이머가 장치 추가·제거·상태·기본 출력·속성 변경을 모아 한 번 조회한다. 초기 확인, 수동 확인, 알림 처리 이후에는 메시지를 기다린다. 최근 32개 운영 로그는 메모리에만 보관한다. 종료 시 알림 등록을 해제하고 트레이 아이콘과 COM 리소스를 정리한다. 알림 등록 실패를 표시하고 수동 새로 고침에서 다시 등록을 시도할 수 있다.

Core Audio에서 DEVICE_STATE_ACTIVE인 입력과 출력을 별도 열거하고, 조회 중 비활성화된 장치도 제외한다. 각 방향의 멀티미디어 기본 장치는 활성 목록에서 같은 Endpoint ID가 확인될 때 목록 맨 위에 표시한다. 비활성 장치가 재연결되거나 활성화될 때도 알림 구독은 유지되므로 다음 이벤트 병합에서 관리 목록을 다시 만든다. APO 상태는 Pre/Post-mix 등록 키, COM 서버 등록 키, 활성 장치별 Render 또는 Capture의 알려진 FX 슬롯, 로컬 ConfigPath의 config.txt 존재 여부를 각각 표시한다. 경로 접근 실패와 확인 범위 밖인 상태는 별도로 표시한다. 등록과 파일 존재가 확인돼도 실제 DSP 로드, 설정 내용, 음향 출력은 미검증이다. 원본 GUID는 기존 RegistryHelper 헤더를 사용한다. 자동 복구, 시작 프로그램 등록 및 설치 통합은 이후 단계다.

## Windows 빌드·실행

~~~powershell
.\scripts\windows\Test-BuildEnvironment.ps1 -Target Manager -SdkVersion 10.0.26100.0
.\scripts\windows\Build-OriginalX64.ps1 -Target Manager -SdkVersion 10.0.26100.0
Start-Process .\x64\Release\PersonalApoManager.exe
~~~

1. 일반 사용자 세션에서 트레이 메뉴를 열고 Windows의 기본 출력 장치와 비교한다. 같은 실행 파일을 다시 시작하고 작업 관리자에 Manager가 한 개만 남는지 확인한다. APO를 설치하지 않은 테스트 환경에서는 등록 키가 없거나 확인할 수 없다고 표시되는지 확인한다.
2. 기존 설정을 바꿔도 되는 격리 환경에서 입력 및 출력 장치 각각에서 연결·해제, 기본 장치 변경, 사용 안 함과 재활성화를 한 번씩 수행한다. 트레이의 상태 및 최근 이벤트에서 갱신을 확인한다. 활성 장치가 나타나고 비활성 장치와 연결 해제 이력이 사라지는지 Windows 오디오 설정과 대조한다. 각 기본 장치가 해당 목록 첫 행인지 확인하고 장치 상태를 원래대로 복구한다. 250ms 이내 이벤트와 상태가 그대로인 중복 이벤트를 확인한다. 로그는 실제 상태 변경만 기록하고, 오래된 로그는 32개 이후 밀려나야 한다.
3. 종료 메뉴로 종료하고 프로세스와 트레이 아이콘이 사라지는지 확인한다. 재실행이 가능한지 확인한다. Explorer 재시작과 로그오프 흐름은 격리 환경에서 확인한다. 실제 음향 처리는 기존 장치 검증 절차에서 별도로 확인한다. [장치 검증 절차](WINDOWS-DSP-BASELINE.md)

## 유휴 CPU·메모리 측정

실행 직후 30초 동안 안정화를 기다린다. 장치 변경이나 메뉴 조작 없이 아래 명령으로 60초 동안 측정한다. CPU 비율은 한 논리 코어를 100%로 환산한다. 메모리는 구간 시작과 끝의 작업 집합 및 Private Bytes를 기록한다. 같은 PC에서 Windows 버전, 전원 계획, 커밋, 출력 장치 수와 함께 최소 세 번 기록한다.

~~~powershell
$process = Get-Process -Name PersonalApoManager -ErrorAction Stop
if (@($process).Count -ne 1) { throw 'Manager 한 개만 실행하십시오.' }
$timer = [Diagnostics.Stopwatch]::StartNew()
$before = [pscustomobject]@{ Cpu = $process.CPU; Working = $process.WorkingSet64; Private = $process.PrivateMemorySize64 }
Start-Sleep -Seconds 60
$after = Get-Process -Id $process.Id -ErrorAction Stop
[pscustomobject]@{
    Seconds = $timer.Elapsed.TotalSeconds
    CpuMs = ($after.CPU - $before.Cpu) * 1000
    OneCorePercent = 100 * ($after.CPU - $before.Cpu) / $timer.Elapsed.TotalSeconds
    WorkingSetStartMiB = $before.Working / 1MB
    WorkingSetEndMiB = $after.WorkingSet64 / 1MB
    PrivateStartMiB = $before.Private / 1MB
    PrivateEndMiB = $after.PrivateMemorySize64 / 1MB
}
~~~

## Windows 검증 기록

초기 Manager의 Windows x64 빌드와 실행, 트레이 상태 조회, 출력 장치 20개 열거 및 상태 표시가 성공했다. 당시 Working Set은 19.95 MiB, Private Bytes는 2.84 MiB였다. 이 값은 한 시점의 스냅샷이다. 유휴 CPU와 장시간 메모리는 아직 측정하지 않았다.

초기 구현의 장치 이름 키는 SDK의 FriendlyName GUID에 들어가는 80 20 바이트를 A8 02로 잘못 지정했다. 장치와 기본 출력의 이름이 모두 미확인으로 표시됐다. 수정본은 SDK의 PKEY_Device_FriendlyName, 읽기 전용 OpenPropertyStore, VT_LPWSTR 확인과 PropVariantClear를 사용한다. 이름 조회가 실패하면 단계별 HRESULT, 반환 타입 또는 빈 값 여부를 조회당 상세 8개와 생략 건수로 제한해 기존 최근 이벤트 로그에 남긴다. APO 등록 키가 모두 없을 때의 미설치 표시와 레지스트리 조회 실패를 구분한다.

커밋 c3d9627의 Windows x64 Release 빌드는 경고 0개, 오류 0개, 2.36초였다. 장치 이름, 활성 출력 2개, 기본 출력 우선, APO 미설치 표시를 확인했다. 실제 음향 처리, 장치 변경 이벤트 및 유휴 자원 사용량은 추가 검증이 필요하다.

## Phase 3-2 장치별 상태 추적

입출력 방향별 활성 목록에 Endpoint ID, 이름, 기본 장치 ID 및 APO 슬롯 조회 상태를 유지한다. 성공한 열거끼리 비교해 첫 활성화, 재연결·재활성화, 활성 목록 제외, 속성 변화 및 기본 장치 변경을 구분한다. 활성 목록을 벗어난 ID는 필요한 경우에만 한 번 조회해 연결 해제와 사용 안 함을 구분하며, 판단할 근거가 없으면 원인 미확인으로 기록한다. 열거가 불완전하면 이전 성공 목록을 기준으로 유지해 정상 장치를 제거됐다고 오인하지 않는다.

장치가 떠난 이력은 방향별 최근 32개 ID만 보관한다. 상태가 같은 반복 알림은 기록하지 않는다. APO 전역 등록, 장치별 슬롯 연결 및 조회 실패와 실제 음향 처리 미검증을 따로 표시한다. Phase 3-2에서 사용자 Windows 빌드 및 실행에 성공했다. 활성 출력 2개와 입력 1개, 각 목록의 기본 장치 우선 표시, 장치별 APO 슬롯 및 전역 미설치 표시를 확인했다. 60초 유휴 구간의 한 코어 기준 CPU는 0%, Working Set은 19.27 → 19.23 MiB, Private Bytes는 2.65 → 2.59 MiB였다. 실제 재연결 이벤트, 장시간 자원 사용량, APO 설치 환경의 상태는 미검증이다.

## Phase 3-3 적용 대상 및 Dry-run 검증

트레이의 **APO 적용 대상 (Dry-run)** 에서 장치를 선택하거나 해제한다. 첫 실행에는 적용 대상이 비어 있다. Manager는 방향과 전체 Endpoint ID 조합을 사용자 설정 파일 `%LOCALAPPDATA%\personalAPO\Manager\targets.txt`에 저장한다. 활성 목록에서 사라진 대상도 저장되며 트레이에서 해제할 수 있다. 이름이 같아도 ID가 다르면 별도 대상이다. 설정 읽기에 실패하면 덮어쓰기를 막고 최근 이벤트에 기록한다. 저장 대상은 최대 64개이며, 최근 이벤트 보관 한도는 32개다.

Dry-run은 지정된 장치의 활성 상태, 전역 등록, 장치 FX 슬롯 및 로컬 config.txt 존재 여부를 확인한다. 미지정 장치는 판단에서 제외한다. 비활성 대상, 전역 미설치, 일부 등록, 조회 실패 및 연결 확인을 구분한다. 전역 등록이 확인되고 슬롯 또는 파일 누락을 확인했을 때만 재확인한다. 같은 누락이 1초 뒤에도 확인돼야 복구 필요 후보로 표시한다. 한 번 더 확인할 여유를 두어 초기화 중 상태가 확정되는 시간을 확보하며, 결과가 그대로면 추가 재확인이나 로그를 반복하지 않는다. 등록은 키, 슬롯 및 파일 존재 범위의 확인이며 실제 음향 처리는 별도 검증 대상이다.

1. 위 Manager 빌드 명령으로 Phase 3-3 빌드를 확인한다. 새 Windows 사용자 프로필에서 트레이 상태의 지정 대상이 비어 있는지 확인한다.
2. 활성 입력과 출력을 하나씩 지정한 뒤 Manager를 재시작해 체크가 유지되는지 확인한다. 하나를 해제한 뒤 재시작해 해당 장치가 판단에서 제외되는지 확인한다.
3. 지정 대상의 실제 장치 연결을 해제할 수 있는 환경에서 활성 목록에서 빠지고 Dry-run에 비활성 대상으로 남는지 확인한다. 같은 ID로 재연결하면 자동으로 상태를 다시 판단하는지 확인한다. 같은 이름의 다른 ID는 별도 장치로 표시되어야 한다.
4. 기존 APO 미설치 환경에서 전역 미설치가 후보로 바뀌지 않는지 확인한다. 이미 APO가 설치된 별도 환경에서는 기존 등록과 슬롯 및 파일 상태를 대조한다. 기존 슬롯이나 파일이 빠진 테스트 환경이 있다면 재확인 대기에서 후보로 한 번 전환되는지 확인한다. 이 검증을 위해 APO 등록, 서비스 또는 장치 설정을 수정할 필요는 없다.
5. 같은 상태의 반복 이벤트가 최근 이벤트를 채우지 않는지 확인한다. 메뉴 조작 없이 위 60초 측정을 반복하고, 장시간 확인에서는 측정 간격·전체 구간 및 자원 최대값을 별도로 기록한다.

사용자 Windows에서 Phase 3-3 빌드·실행, 대상 지정·해제, 재시작 후 체크 유지, 전역 미설치 판단 및 최근 이벤트를 확인했다. 실제 재연결, APO 설치 환경의 후보 판단 및 장시간 자원 측정은 미검증이다.

## Phase 3-4 수동 슬롯 복구

`DeviceSelector/DeviceSelector.cpp`는 `DeviceAPOInfo::install()`, `uninstall()`, `reinstall()`을 사용한다. 원본 재설치는 먼저 제거하고 다시 등록한다. 그 과정에서 Child APOs 설정, 다른 FX 슬롯, 향상 기능 설정까지 바뀔 수 있다. Manager와 Helper는 원본의 APO GUID, Endpoint GUID 및 Render/Capture 경로, 슬롯 번호와 단일 GUID의 REG_SZ 형식을 공유해 빈 슬롯만 복구한다.

설치가 정상인 동안 해당 장치를 트레이에서 적용 대상으로 선택하면 실제로 확인한 슬롯 조합을 저장한다. 기존 v1 대상도 계속 읽을 수 있다. 이전 슬롯 기록이 없는 대상을 보호하려면 설치가 확인된 상태에서 적용 대상을 해제한 후 다시 지정한다. LFX/GFX 또는 MFX·EFX 중 하나로 구분할 수 있는 구성만 복구한다. SFX만 관찰돼 모드를 구분할 수 없는 경우(예: 일부 입력 장치), 다중 슬롯 배치, 슬롯 충돌, 향상 기능 비활성 또는 필요한 처리 모드 값이 없으면 작업을 중단한다. 슬롯이 전부 비어 있는 경우에만 쓰기를 시도하므로 일부 슬롯이 남아 있는 구성은 이 단계의 복구 범위 밖이다.

트레이는 슬롯만 누락된 후보에서 사용자 확인 후 같은 폴더의 Helper를 UAC로 실행한다. 작업 종류, 방향, Endpoint ID 및 계정 SID만 전달한다. Helper는 동일 계정의 저장된 대상, 활성 상태·방향, 기기별 Child APOs 설치 기록, 전역 등록 및 config.txt 존재를 다시 읽고 변경할 슬롯 번호를 보여 준다. 다른 계정의 관리자 자격 증명을 사용하면 중단한다. Manager는 프로세스 종료 알림으로 결과를 받아 표시한다.

Helper는 Windows 레지스트리 트랜잭션에서 슬롯의 변경 전 상태(값 없음)를 확인하고 보존한다. 쓰기나 커밋 검증이 실패하면 트랜잭션을 롤백한다. 커밋 후 재확인이 실패하면 자신이 쓴 슬롯 값이 그대로 남아 있는 경우에만 새 트랜잭션으로 원상복구를 시도하며, 확인 실패를 별도로 표시한다. Windows에서 트랜잭션 충돌과 실패 처리는 아직 미검증이다. 별도의 영구 백업 파일은 생성하지 않는다. 서비스 자동 재시작은 없으며 슬롯 복구 확인과 실제 음향 처리 검증은 별개다.

### 빌드와 모의 테스트

~~~powershell
.\scripts\windows\Build-OriginalX64.ps1 -Target Manager -SdkVersion 10.0.26100.0
.\scripts\windows\Build-OriginalX64.ps1 -Target RecoveryHelper -SdkVersion 10.0.26100.0
Start-Process .\x64\Release\PersonalApoManager.exe
~~~

테스트용 C++17 환경에서 `tests/ManagerSlotRepair.cpp`를 컴파일해 실행한다. 정상 복구, 기존 슬롯 충돌, 부분 쓰기 실패, 검증·커밋 실패, 커밋 이후 원상복구와 원상복구 실패를 모의 레지스트리로 검증한다. 이 테스트는 실제 레지스트리에 접근하지 않는다.

### 실제 Windows 검증 절차

1. 실제 쓰기 검증은 별도 사용자 승인을 받은 격리 환경에서만 수행한다. 이미 APO가 설치된 VM의 스냅샷을 만들고, 대상의 FX 슬롯과 제조사 효과, Child APOs 및 config.txt 상태를 기록한다.
2. 정상 등록 상태에서 테스트 장치를 지정해 슬롯 조합을 저장한다. 빈 슬롯 누락이 있는 테스트 상태를 마련한 후 Dry-run 판단 근거를 확인한다.
3. Manager 확인, UAC, Helper 확인을 각각 취소해 변경이 없음을 대조한다. 다른 계정의 UAC, 동시 요청, 미지정 및 비활성 대상, 설정 파일 누락과 기존 슬롯 충돌에서도 쓰기 없이 종료하는지 확인한다.
4. 승인한 정상 경로에서만 수동 복구를 실행한다. 변경 범위가 기록된 빈 슬롯으로 한정되고, 제조사 효과와 기존 설정이 보존되는지 비교한다. 실패 경로의 슬롯 원상복구와 결과 표시를 확인하고 테스트 종료 후 VM 스냅샷을 복원한다. 실제 음향 처리는 별도로 확인한다.

Phase 3-4 Windows 빌드와 실환경 테스트는 실행하지 않았다.
