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


## 장치별 설정 저장 재검증

UI를 재시작한 뒤 기존 관리 블록의 장치는 이전 EQ 전원 상태를 유지해야 한다. 저장 해시가 있는 파일이 외부에서 바뀌면 적용을 중단한다. 해시가 없는 경우에는 고유한 GUID와 Device·블록 경계가 일치하는 지원 명령 블록만 인식한다. 외부 명령이 섞여 있으면 설정 불러오기로 복사하고 원래 파일을 보존한다.

1. GO link Max에서 Preamp −20 dB와 Parametric EQ를 적용하고 config.txt에서 해당 GUID 블록만 바뀌었는지 확인한다. 전원을 끈 뒤 노드를 유지하고, 다시 켜면 같은 설정이 복원되는지 확인한다.
2. Realtek(R) Audio와 Criter CRT에서 각각 다른 설정을 적용한다. Ctrl+Win+V로 기본 장치를 반복 변경한 뒤 세 GUID 블록 및 전원 상태를 확인한다. 등록 슬롯, EQ 전원, 자동 복구 대상과 실제 효과는 각각 확인한다.
3. 장치 관리에서 변경 없이 적용할 경우 관리자 요청이 발생하지 않는다. 변경을 선택한 일반 사용자와 이미 상승한 콘솔의 동작을 각각 확인하고 실제 슬롯 값을 비교한다.
4. VST 설정 열기에서 플러그인 자체 GUI 또는 전용 GUI가 없는 플러그인의 파라미터 편집창을 확인한다. 내보낸 TXT는 원본 Equalizer APO에서 열어 필터 순서와 ChunkData 및 상대 Include를 확인한다.
5. Light/Dark와 100%, 125%, 150% 배율에서 기본 창과 좁은 창을 확인한다. 수치 입력 위의 휠은 값 대신 화면을 스크롤해야 한다.

이 수정의 Windows UI와 실제 음향은 실기 확인이 필요하다. 새 APO 등록 직후의 오디오 엔진 재초기화는 후속 과제다.


## 재실행 뒤 EQ와 편집기 확인

1. 편집기 종료 직전과 다시 실행한 직후에 config.txt의 대상 GUID 블록과 화면의 저장값을 비교한다. 저장 해시가 일치하는 활성 블록만 검사하며, 저장값과 활성 명령이 다를 때에만 적용한다. 일치하는 파일은 교체하지 않는다. 편집기를 닫거나 로그인 시 Manager만 시작하는 동안에도 기존 config.txt를 유지한다.
2. 파일·해시와 화면값이 일치하는데 실제 효과가 없다면 APO 로그에서 초기 설정 로드 및 Device GUID 매칭을 확인한다. 재실행 문제를 신규 APO 등록 직후의 오디오 세션 문제와 구분한다.
3. 기존 VST 텍스트 노드가 설정 창을 여는 VST 노드로 보이는지 확인한다. 보호 경로의 VST 자체 GUI에서 값 변경과 원문 ChunkData 유지 여부를 확인한다.
4. 이전 창 크기가 저장된 프로필과 새 프로필에서 Parametric EQ의 세 번째 입력열까지 확인한다. 배율을 바꾸어 필드 휠 스크롤, 프리셋 아이콘, Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z / Ctrl+V와 텍스트 입력 단축키를 확인한다. Graphic EQ 확대·축소는 Ctrl+휠을 사용한다.
