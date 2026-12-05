# Windows x64 개발용 APO 설치 및 검증

격리된 Windows x64 환경에서 실행한다. 원본 DLL의 COM·APO 등록과 Device Selector의 장치 등록 및 제조사 효과 복원 코드를 사용한다. 공식 Equalizer APO와 CLSID를 공유하므로 병행 설치를 차단한다. 승인형 장치 복구를 사용하려면 보호된 Helper도 배치한다. [복구 검증 절차](WINDOWS-RECOVERY.md)

## 빌드 및 패키지 승인

일반 PowerShell에서 저장소 루트를 사용한다. [빌드 환경](WINDOWS-X64-BUILD.md)

    .\scripts\windows\Build-OriginalX64.ps1
    .\scripts\windows\Build-OriginalX64.ps1 -Target Manager
    .\scripts\windows\Build-OriginalX64.ps1 -Target UI
    .\scripts\windows\New-DevApoPackage.ps1 -PackageDirectory .\build-dev-apo

마지막 명령은 매니페스트 SHA-256을 출력한다. 관리자가 신뢰하는 빌드와 검토 경로를 통해 이 값을 확보한다. 설치·제거 스크립트와 공통 DevApoLifecycle.ps1을 검토하고 일반 사용자가 수정할 수 없는 디렉터리에 보관한다. 해당 디렉터리에서 관리자 PowerShell로 실행한다.

    .\Install-DevApo.ps1 -PackageDirectory 'C:\staging\build-dev-apo' -ManifestSha256 '<승인된 SHA-256>' -WhatIf
    .\Install-DevApo.ps1 -PackageDirectory 'C:\staging\build-dev-apo' -ManifestSha256 '<승인된 SHA-256>'

설치 경로는 %ProgramFiles%\personalAPO-Dev\bin, 설정 경로는 %ProgramFiles%\personalAPO-Dev\config다. 동일 패키지 재실행 시 보호된 파일과 등록을 점검한다. 원본 NSIS와 동일하게 DisableProtectedAudioDG를 설정하고 실패 또는 제거 시 기존 값을 복원한다. 바이너리의 해시와 AMD64 PE 헤더를 검증한다. 개발용 패키지는 관리자가 명령에서 직접 설치를 승인한다.

## 설치된 Device Selector만 갱신

트레이에서 앱을 종료하고 Device Selector 창을 닫는다. 일반 PowerShell에서 저장소를 갱신하고 Device Selector를 빌드한다. 편집기의 새 결과 메시지를 사용하려면 UI도 빌드한다.

    git pull --ff-only
    .\scripts\windows\Build-OriginalX64.ps1 -Target DeviceSelector
    .\scripts\windows\Build-OriginalX64.ps1 -Target UI
    .\scripts\windows\New-DevApoPackage.ps1 -DeviceSelectorOnly -PackageDirectory .\build-dev-selector

출력된 매니페스트 SHA-256을 검토 후 승인한다. 새 패키지와 Update-DevApoDeviceSelector.ps1, DevApoLifecycle.ps1을 일반 사용자가 쓸 수 없는 관리자 스테이징 폴더에 보관한다. 스크립트가 있는 폴더에서 관리자 x64 PowerShell로 실행한다.

    .\Update-DevApoDeviceSelector.ps1 -PackageDirectory 'C:\staging\build-dev-selector' -ManifestSha256 '<승인된 SHA-256>' -WhatIf
    .\Update-DevApoDeviceSelector.ps1 -PackageDirectory 'C:\staging\build-dev-selector' -ManifestSha256 '<승인된 SHA-256>'

갱신은 기존 개발 설치, 경로와 ACL, 승인된 매니페스트 및 AMD64 파일을 검증한다. 공유 작업 뮤텍스를 잡고 보호된 EXE만 교체하며 실패 시 이전 파일 복원을 시도한다. DSP DLL, 설정, COM 등록과 장치 슬롯은 그대로 유지된다. 최초 설치에는 전체 패키지 승인 절차를 사용한다.

## 등록 변경 후 오디오 다시 시작

원본 DeviceTestThread는 등록 후 AudioSrv를 다시 시작하고 공유 모드 스트림을 초기화해 APO 테스트 메시지를 받는다. 이전 personalAPO 경로는 등록 확인 후 종료했다. 재부팅 의존성의 정확한 런타임 원인은 실기 확인이 필요하다.

단일·일괄 등록, 해제, 모드 변경을 승인할 때 오디오 중단을 함께 안내한다. 실제 변경을 확인하면 AudioSrv와 현재 실행 중인 종속 서비스를 일괄 작업당 한 번 재시작한다. 재생·녹음·통화가 일시적으로 끊길 수 있다. 상태 전이 대기 시간을 제한하고, 일부 중지·시작 실패 시 이 작업이 영향을 준 기존 실행 서비스의 복원을 시도한다.

새 공유 스트림을 열었다는 사실만으로 APO 초기화를 확인할 수 없다. 원본 테스트 파이프는 발신자 신원을 제한하지 않아 새 승인 경로에서 초기화 증거로 사용하지 않는다. 결과에 초기화와 실제 음향 적용을 미검증으로 표시한다. 효과가 들리지 않으면 아래 진단 절차에서 같은 시간대의 Endpoint GUID, 초기화 로그, ConfigPath 및 설정 로드 결과를 비교한다.

## 장치 등록과 실제 음향 확인

저장소 루트의 일반 PowerShell에서 실행한다.

    Start-Process .\x64\Release\personalAPO-app\personalAPO.exe

1. Manager를 갱신하고 전역 등록을 확인한다. 출력 장치 전원 버튼을 눌러 해당 장치 등록을 승인한 뒤 슬롯 연결을 확인한다. 먼저 변경을 취소해 등록 상태가 유지되는지 확인한다. 테스트 장치에서 등록 해제와 재등록을 승인하고 각 작업 결과를 확인한다. 완료 메시지를 확인한 후 재생 앱을 다시 연다.
2. 전원 버튼을 다시 눌러 실설정 적용을 승인한다. 기존 프리셋을 저장하고 같은 테스트 트랙과 시스템 볼륨에서 프리앰프 -12 dB의 실제 음량 감소를 확인한다. 재부팅 없이 검증한 뒤 원래 프리셋을 복원한다. 일반 EQ 편집 중 서비스 재시작 창이 열리지 않는지도 확인한다. OFF로 원래 음량이 복원되고 슬롯은 유지되는지 확인한다. 다시 켠 뒤 UI를 닫아 효과가 유지되는지 확인한다.
3. 입력 장치도 등록하고 동일한 녹음 조건에서 변경 전후를 비교한다. 일괄 등록·해제의 재시작이 최대 한 번인지 확인한다. 프리셋 전환, 설정 백업, 장치 재연결 및 트레이 갱신도 확인한다. 슬롯 확인과 파일 저장은 실제 음향 측정과 별개다.
4. 전원을 끄고 우클릭 메뉴에서 등록을 해제한다. 제조사 APO 슬롯과 기존 효과가 복원되는지 확인한다. 모든 장치의 등록을 해제한 뒤 관리자 PowerShell에서 제거한다.

    .\Uninstall-DevApo.ps1 -WhatIf
    .\Uninstall-DevApo.ps1

등록 정보가 남은 장치는 다시 연결해 해제한다. 제거 후 재설치하여 config가 보존되는지 확인한다. 테스트 환경 스냅샷을 사용해 권한 취소, 공식 설치 충돌, 중복 설치, 부분 실패 시 결과를 확인한다. 장치별 쓰기는 원본 Device Selector의 백업·복원 경로를 사용한다. 오디오 서비스 재시작은 별도 수동 승인 후 진행한다.

[DSP Baseline](WINDOWS-DSP-BASELINE.md)도 같은 기준으로 다시 측정한다.

    .\scripts\windows\Measure-DspBaseline.ps1 -SampleRate 48000 -Channels 2 -BlockFrames 256 -Seconds 5 -Trials 5
    .\scripts\windows\Compare-DspBaseline.ps1

개발용 설치·장치 변경·제거와 실제 음향은 Windows 검증 대기 상태다.

## DLL 등록 실패 진단

초기 Windows 실기에서 빌드, 패키지 생성과 매니페스트 확인을 통과한 뒤 등록이 종료 코드 1로 실패했다. 이전 스크립트는 단일 옵션을 문자열로 받아 `/s"C:\Program Files\…\EqualizerAPO.dll"`처럼 전달했다. 수정된 기본 등록은 원본 NSIS와 같이 `/s "DLL 경로"`를 사용한다. 네이티브 64비트 PowerShell의 시스템 디렉터리에 있는 regsvr32.exe를 실행하며 작업 디렉터리는 설치된 bin 폴더다.

원본 NSIS는 런타임을 먼저 배치하고 InstallPath, ConfigPath 및 DisableProtectedAudioDG를 설정한 뒤 DLL을 등록한다. 이 순서는 개발용 설치에도 반영되어 있다. 원본의 UCRT 로드 검사는 Windows 10 이전 환경에만 적용된다. 원본 DLL은 두 RegisterAPO 호출의 실패 HRESULT를 반환하며, 이후 COM 키 작성에 실패하면 E_FAIL을 반환한다. 실제 Windows 재등록 결과는 검증 대기다.

같은 관리자 전용 폴더에서 최신 스크립트와 이전에 승인된 패키지·해시를 사용한다. 진단 모드는 등록 시 /s를 생략한다. RegSvr32 대화상자의 전체 문구와 HRESULT가 있다면 기록하고 창을 닫는다. 실패 후 출력되는 롤백 결과와 남은 키도 함께 기록한다. 롤백이 중단됐다면 남은 파일이나 등록을 수동으로 삭제하기 전에 상태를 보존한다.

    .\Install-DevApo.ps1 -PackageDirectory 'C:\staging\build-dev-apo' -ManifestSha256 '<승인된 SHA-256>' -RegistrationDiagnostics

DLL 로드 또는 진입점 오류라면 일반 권한의 x64 Visual Studio 개발자 PowerShell에서 실제 패키지의 PE 헤더, export, DLL 의존성을 확인한다. exports에 DllRegisterServer와 DllUnregisterServer가 있어야 한다. dependents에 나오는 비시스템 DLL은 패키지에 있는지 확인한다. API-set 이름은 Windows가 해석한다. 대상 DLL 내부의 누락된 진입점은 /imports로 비교할 수 있다.

    $dll = 'C:\staging\build-dev-apo\EqualizerAPO.dll'
    dumpbin /headers /exports /dependents $dll
    dumpbin /imports $dll

## config.txt 저장 후에도 음량이 바뀌지 않을 때

Windows에서 자체 설치 및 전역 등록, 노드 입력 동기화와 자동 저장을 확인했다. 첫 시도에서는 음량 변화가 없었고 Windows 재부팅 후 실제 효과가 확인됐다. 재부팅 전 로드 지연의 정확한 원인은 확인되지 않았다.

원본 DeviceFilterFactory::matchDevice는 중괄호가 있는 패턴을 장치 문자열 전체에서 대소문자 구분 없이 찾는다. DeviceAPOInfo::getDeviceString에는 장치 GUID가 포함된다. Manager와 APO Initialize 모두 PKEY_AudioEndpoint_GUID를 사용한다. 따라서 제공된 Device 구문은 유효하다. 전체 MMDevice Endpoint ID를 Device에 넣지 않는다. 실제 재생 경로가 같은 장치인지와 오디오 엔진이 해당 APO를 불러오는지는 별도로 확인한다.

1. Windows 출력 장치와 재생 앱의 실제 출력 장치를 일치시킨다. 오디오 향상 기능을 켜고 일반 공유 모드로 재생한다. 아래 읽기 전용 명령으로 장치 GUID, 활성 상태(1), FX 슬롯, 처리 모드, 향상 기능 비활성화 값, COM DLL 및 ConfigPath를 함께 확인한다. Capture 장치에는 -Direction Capture를 사용한다.

       .\scripts\windows\Get-DevApoDiagnostics.ps1 -Direction Render -EndpointGuid '{c6973f18-fa20-40a3-992a-ce955f33b0a2}'

2. 진단에 나온 GUID와 config.txt의 Device 행을 비교한다. 시험 음원 재생 중 활성 프리앰프를 -20 dB로 저장한 뒤 OFF/ON의 청감 차이를 확인한다. 실제 장치의 COM DLL 경로가 이번 설치 경로인지, 설치 모드가 예상과 같은지 확인한다. 등록 직후 효과가 로드되지 않으면 재생 앱을 닫았다 다시 열고 필요하면 테스트 PC를 수동으로 재부팅한다. GUID나 슬롯을 추측해 바꾸지 않는다. 설정 경로의 접근 오류가 있으면 config 디렉터리와 자동 저장 후 config.txt의 ACL을 icacls로 조회해 오디오 엔진 계정의 읽기 권한을 확인한다.
3. 로드 증거가 필요하면 관리자 PowerShell에서 HKLM:\SOFTWARE\EqualizerAPO의 기존 EnableTrace 값과 유형을 기록한 뒤, 임시로 REG_SZ true를 설정한다. LogHelper는 프로세스에서 처음 로그를 기록할 때 값을 읽으므로 새 오디오 엔진 프로세스에서 재현한다. 검증 뒤 원래 값을 복원하거나 기존에 없던 값을 제거한다. 로그의 위치는 오디오 엔진 계정의 임시 폴더에 따라 달라진다. 진단 명령은 LocalService, Windows Temp 및 현재 사용자 Temp의 최근 로그를 조회한다. 없거나 접근할 수 없다면 프로세스 계정과 로그 파일 쓰기 권한을 확인한다.
4. 같은 시간대의 Endpoint GUID, Input format in LockForProcess, Loading configuration from, Matching pattern 또는 Not matching pattern, Finished loading configuration을 순서대로 비교한다. FilterEngine은 ConfigPath의 config.txt를 읽고 파일 이름·쓰기 변경 알림에서 다시 로드한다. -20 dB 저장 전후에 로드 기록이 생기는지 확인한다. 출력의 두 단계가 등록되면 원본의 기본 Stage 규칙은 post-mix에서 효과를 적용한다. pre-mix의 기록만으로 전체 동작을 판단하지 않는다.

UI 변경만 다시 빌드하려면 다음을 실행한다. DSP DLL 재설치는 필요 없다.

    .\scripts\windows\Build-OriginalX64.ps1 -Target UI
    Start-Process .\x64\Release\personalAPO-app\personalAPO.exe
