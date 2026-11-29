# Windows 앱 갱신 및 검증

## 갱신과 실행

기존 앱의 트레이에서 완전 종료한다. 이전 별도 버전을 쓰는 경우 UI 창과 구버전 Manager를 각각 종료한다. 다음 빌드가 성공한 뒤 실행한다.

    .\scripts\windows\Build-OriginalX64.ps1 -Target UI
    Start-Process .\x64\Release\personalAPO-app\personalAPO.exe

UI 대상은 Qt 미사용 Win32 Manager인 personalAPO.exe와 편집기 PersonalApoUI.exe를 빌드한다. 두 빌드와 Qt 런타임 배포가 성공한 뒤 앱 디렉터리를 교체한다. 실패 시 이전 실행 폴더를 유지한다. 디렉터리 교체 전에 앱을 종료하면 Windows의 실행 파일 잠금을 피할 수 있다. -Target Manager만 사용하면 Qt 없이 Manager를 별도로 빌드할 수 있다.

일반 실행은 편집기까지 연다. 같은 앱을 다시 실행하거나 트레이를 클릭하면 기존 편집기를 활성화한다. 편집기 EXE를 직접 시작하면 필요한 경우 같은 폴더의 Manager를 백그라운드로 시작한다. 로그인 시 --background로 Manager만 실행한다. 편집기를 닫으면 해당 프로세스가 종료된다. 트레이의 완전 종료는 편집기에 쓰기 완료 및 닫기를 요청한 뒤 Manager를 종료한다. 편집기가 제한 시간 안에 응답하지 않으면 상태 보존을 위해 강제 종료 대신 안내한다.

장치 감지와 복구 정책은 이벤트 기반 Manager가 담당한다. 편집기는 Manager의 상태 파일 변경 알림을 구독하고, 활성화와 종료 명령은 Win32 메시지로 받는다. 상시 폴링은 추가하지 않았다.

설정, 프리셋, 백업 및 자동 복구 대상은 %LOCALAPPDATA%\personalAPO에 유지한다. 구버전 로그인 항목은 Manager를 실행하면 새 경로로 이전된다. 기존 구버전 EXE를 정리할 때는 앱 폴더 밖 이전 산출물의 경로를 지정하고 -WhatIf로 확인한다. 현재 앱 폴더의 PersonalApoUI.exe는 편집기 실행에 필요하다.

    Remove-Item -LiteralPath '.\x64\Release\PersonalApoManager.exe','.\x64\Release\PersonalApoUI.exe' -WhatIf

선택적으로 일반 사용자 앱 폴더를 개발 패키지에 포함한다.

    .\scripts\windows\New-DevApoPackage.ps1 -PackageDirectory .\build-dev-apo-app -IncludeApplication

이번 수정은 **Manager와 UI 재빌드**가 필요하다. DSP DLL 재빌드·재설치, APO 재등록 및 Device Selector 또는 수동 Recovery Helper 재배치는 필요 없다. 미설치된 관리자 도구는 기존 [장치 도구 및 VST 갱신](WINDOWS-DEVICES-VST.md) 절차를 따른다.

## 실기 검증

- --background 실행 시 personalAPO.exe만 있고, 일반 실행과 트레이는 편집기 하나를 연다. 편집기를 닫으면 PersonalApoUI.exe가 종료되고 Manager의 장치 감지는 지속된다. 완전 종료 시 편집 중 설정을 저장한 뒤 두 프로세스가 종료되는지 확인한다.
- 기본 창에서 목록 하단으로 스크롤한 뒤 노드 추가·삭제·수정·접기·펼치기를 확인한다. 기존 노드 순서와 스크롤을 유지하며 현재 콘텐츠보다 긴 위치는 스크롤 범위 안으로 제한된다.
- UI 빌드 로그에서 main.obj 충돌과 ResizingLineEdit 관련 LNK2019/LNK1120이 사라졌는지 확인한다. VST 승인 후 원본 설정창과 일반 파라미터 창을 각각 열어 실제 음향 적용과 프리셋 왕복을 확인한다.
- Manager만 상주할 때 이전 경량 Win32 Manager와 같은 PC에서 60초 동안 CPU 시간 차이, 작업 집합, 전용 메모리를 비교한다. UI 종료 뒤에도 PersonalApoUI.exe가 남아 있는지 함께 확인한다.

Windows 빌드, 실기 실행과 자원 측정은 검증 대기다.
