# personalAPO Manager 설계 및 Windows 검증

## Phase 2 종료 기록

사용자 Windows 환경에서 원본 Equalizer APO 1.4.2 x64 Release를 빌드했다. DSP 기준 측정과 재측정은 각각 30회 PASS였고, 비교 도구는 WITHIN_MARGIN 9개와 SHORT_RETEST 1개를 반환했다. 원본 측정 파일 보관, TCLAP 1.2.4 탐지, NSIS 3.10 공식 로컬 설치 파일의 고정 SHA-256 검증과 설치, Original·Benchmark 환경 검사를 확인했다. NSIS ANSI 플러그인 3종과 패키징 검증은 기존 절차를 보존하고 Phase 6으로 이관한다. Bypass 재측정, 클린 빌드 및 실제 오디오 장치와 APO 동작 검증은 미완료다. [빌드 문서](WINDOWS-X64-BUILD.md) · [DSP 기준 기록](WINDOWS-DSP-BASELINE-20261129.md)

## 구현 범위

Manager는 별도 MSBuild 프로젝트와 일반 사용자 권한으로 실행되는 Win32 프로세스다. Windows SDK, MSVC v143, C++17을 사용한다. CRT를 정적으로 링크해 Manager 실행에 별도 VC 런타임 설치를 요구하지 않는다. 기존 DSP 라이브러리나 Qt를 링크하지 않는다. 트레이 메뉴에 장치 및 APO 상태, 수동 새로 고침, 최근 이벤트, 종료를 제공한다. 이름 있는 로컬 뮤텍스로 로그인 세션당 한 개만 실행한다. 숨겨진 최상위 창이 알림을 받아 Explorer의 트레이 재생성 메시지를 처리한다.

Core Audio 콜백은 이벤트 비트를 기록하고 메시지를 전달한다. 250ms 단발 타이머가 장치 추가·제거·상태·기본 출력·속성 변경을 모아 한 번 조회한다. 초기 확인, 수동 확인, 알림 처리 이후에는 메시지를 기다린다. 최근 32개 운영 로그는 메모리에만 보관한다. 종료 시 알림 등록을 해제하고 트레이 아이콘과 COM 리소스를 정리한다. 알림 등록 실패를 표시하고 수동 새로 고침에서 다시 등록을 시도할 수 있다.

Core Audio에서 DEVICE_STATE_ACTIVE인 출력만 열거하고, 조회 중 비활성화된 장치도 제외한다. 멀티미디어 기본 출력은 활성 목록에서 같은 엔드포인트 ID가 확인될 때 목록 맨 위에 표시한다. 비활성 장치가 재연결되거나 활성화될 때도 알림 구독은 유지되므로 다음 이벤트 병합에서 관리 목록을 다시 만든다. APO 상태는 Pre/Post-mix 등록 키, COM 서버 등록 키, 기본 출력의 알려진 FX 슬롯, 로컬 ConfigPath의 config.txt 존재 여부를 각각 표시한다. 경로 접근 실패와 확인 범위 밖인 상태는 별도로 표시한다. 등록과 파일 존재가 확인돼도 실제 DSP 로드, 설정 내용, 음향 출력은 미검증이다. 원본 GUID는 기존 RegistryHelper 헤더를 사용한다. 자동 복구, 시작 프로그램 등록 및 설치 통합은 이후 단계다.

## Windows 빌드·실행

~~~powershell
.\scripts\windows\Test-BuildEnvironment.ps1 -Target Manager -SdkVersion 10.0.26100.0
.\scripts\windows\Build-OriginalX64.ps1 -Target Manager -SdkVersion 10.0.26100.0
Start-Process .\x64\Release\PersonalApoManager.exe
~~~

1. 일반 사용자 세션에서 트레이 메뉴를 열고 Windows의 기본 출력 장치와 비교한다. 같은 실행 파일을 다시 시작하고 작업 관리자에 Manager가 한 개만 남는지 확인한다. APO를 설치하지 않은 테스트 환경에서는 등록 키가 없거나 확인할 수 없다고 표시되는지 확인한다.
2. 기존 설정을 바꿔도 되는 격리 환경에서 출력 장치 연결·해제, 기본 출력 변경, 장치 상태 변경을 한 번씩 수행한다. 트레이의 상태 및 최근 이벤트에서 갱신을 확인한다. 활성 장치가 나타나고 비활성 장치와 연결 해제 이력이 사라지는지 Windows 오디오 설정과 대조한다. 기본 출력이 목록 첫 행인지 확인하고 장치 상태를 원래대로 복구한다. 짧은 이벤트 묶음은 한 로그로 기록되고 오래된 로그는 32개 이후 밀려나야 한다.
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

수정본의 Windows 빌드, 장치 이름, 활성 목록과 기본 출력 순서, 장치 변경 후 자동 갱신, 등록 상태 표시, 단일 인스턴스와 COM 종료는 아직 재검증하지 않았다.
