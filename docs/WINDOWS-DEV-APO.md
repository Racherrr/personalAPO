# Windows x64 개발용 APO 설치 및 검증

격리된 Windows x64 환경에서 실행한다. 원본 DLL의 COM·APO 등록과 Device Selector의 장치 등록 및 제조사 효과 복원 코드를 사용한다. 공식 Equalizer APO와 CLSID를 공유하므로 병행 설치를 차단한다. 기존 자동 복구는 Dry-run을 유지한다.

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

## 장치 등록과 실제 음향 확인

저장소 루트의 일반 PowerShell에서 실행한다.

    Start-Process .\x64\Release\PersonalApoManager.exe
    Start-Process .\x64\Release\PersonalApoUI.exe

1. Manager를 갱신하고 전역 등록을 확인한다. 출력 장치 전원 버튼을 눌러 해당 장치 등록을 승인한 뒤 슬롯 연결을 확인한다. 효과가 로드되지 않으면 앱을 다시 열거나 테스트 PC를 수동으로 재부팅한다.
2. 전원 버튼을 다시 눌러 실설정 적용을 승인한다. 같은 음원과 시스템 볼륨에서 프리앰프 -12 dB의 실제 음량 감소와 EQ 변경을 확인한다. OFF로 원래 음량이 복원되고 슬롯은 유지되는지 확인한다. 다시 켠 뒤 UI를 닫아 효과가 유지되는지 확인한다.
3. 입력 장치도 등록하고 동일한 녹음 조건에서 변경 전후를 비교한다. 프리셋 전환, 기존 설정 백업, 장치 재연결도 확인한다. 슬롯 확인과 파일 저장은 실제 음향 측정과 별개다.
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
