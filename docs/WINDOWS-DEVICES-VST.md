# Windows 장치 일괄 관리와 VST2 프리셋

이전 Phase 5-2의 그래프 표시, 조작 중 실제 음향 변화, 최종값 및 전환 안정성을 사용자 Windows 실기에서 확인했다. 이번 변경의 검증 상태는 로드맵을 따른다.

## 기존 설치 갱신

일반 PowerShell에서 이전 개발용 설치에 사용한 DSP와 런타임 빌드 결과를 보존한 채 실행한다.

    .\scripts\windows\Build-OriginalX64.ps1 -Target UI
    .\scripts\windows\Build-OriginalX64.ps1 -Target DeviceSelector
    .\scripts\windows\New-DevApoPackage.ps1 -PackageDirectory .\build-dev-apo-update

검토한 스크립트와 공통 DevApoLifecycle.ps1을 관리자 전용 폴더에 배치한다. 관리자 PowerShell에서 승인한 새 매니페스트 SHA-256으로 실행한다. 기존 설치와 새 매니페스트의 나머지 파일이 모두 일치할 때만 보호된 Device Selector를 바꾼다. APO 등록, DSP DLL, Manager와 config.txt는 유지한다. 기존 빌드 결과물이 없다면 승인된 개발용 패키지로 새 설치를 준비한다. [개발용 설치 절차](WINDOWS-DEV-APO.md)

    .\Update-DevDeviceSelector.ps1 -PackageDirectory 'C:\staging\build-dev-apo-update' -ManifestSha256 '<승인된 SHA-256>'

첨부 ZIP을 풀고 관리자 PowerShell에서 VSTPlugins 원본 폴더를 지정한다. 스크립트는 지정한 다섯 DLL의 고정 SHA-256과 AMD64 헤더를 확인하며 기존 DLL을 덮어쓰지 않는다. 앱은 로드 전에 보호된 경로, PE64 DLL, VSTPluginMain export를 확인한다. 다른 플러그인도 관리자가 검토해 같은 보호 경로에 배치한 경우 UI에서 선택할 수 있다. 보호된 폴더에 배치하고 검증을 통과한 DLL은 VST 노드에서 바로 선택할 수 있다. 파일 가져오기는 DLL을 로드하지 않으며, 활성 노드를 실제 적용하거나 전용 설정창을 열 때 DLL이 사용된다. 저장소에는 플러그인 바이너리가 없다.

    .\Install-DevVstPlugins.ps1 -SourceDirectory 'C:\staging\EqualizerAPO\VSTPlugins'

## 장치와 원본 프리셋

일반 권한으로 [통합 personalAPO.exe](WINDOWS-INTEGRATED-APP.md)를 실행한다. 장치 관리에서 활성 입출력 장치를 나누어 확인하고 체크 상태를 변경한 뒤 적용한다. 설치 모드는 접힌 고급 설정에서 고른다. 취소하면 변경 작업을 실행하지 않는다. 실제 변경 시에만 보호된 도구를 관리자 권한으로 실행한다. 도구는 활성 상태와 기존 등록을 재확인하고 원본 DeviceAPOInfo 설치·제거·재설치를 사용한다. 제조사 APO 복원과 장치별 실패를 확인한다. 도구 종료 뒤 UI가 Manager 상태를 새로 고친다. 오디오 앱 재실행부터 확인하고 필요하면 수동으로 재부팅한다.

| 프리셋 | ZIP 원본 | 장치 및 초기 상태 |
| --- | --- | --- |
| 스피커 기본 | config/music/test.txt | Realtek, 활성 |
| 스피커 대체 | config/music/speaker.txt | 대체 프리셋, 비활성 |
| 이어폰 기본 | config/music/earphone.txt | GO link Max, 비활성 |
| 공간감 보정 | config/music/space_enhance.txt | 추가 프리셋, 비활성 |
| 마이크 기본 | config/mic.txt | Criter CRT, 활성 요청. 보호 경로 검증 전까지 대기 |

다섯 설정 파일은 ZIP의 원본 바이트를 앱에 포함한다. 등록 시 기존과 이름이 겹치는 프리셋이나 장치 초안을 유지하며 한 번만 추가한다. 새 UI 사용자에서만 이름과 방향이 유일하게 일치하는 장치를 연결한다. 장치가 없거나 중복되면 원하는 장치를 선택하고 프리셋을 수동 지정한다. 활성 프리셋은 등록과 파일·VST 검증 조건을 통과할 때 적용된다. 실제 장치에 파일 저장 충돌이 있으면 기존 설정을 유지한다. Device GUID는 현재 Manager에서 읽는다.

연속 Filter만 그룹화한다. 순차 Copy를 유지하고 Channel을 다른 명령과 별도로 보존한다. 일반 파일 가져오기는 상대 Include를 제한된 깊이와 크기까지 따라가 원본 텍스트 및 참조 트리를 초안으로 보존한다. 전체 Device/Stage 범위를 다른 장치에 재해석하거나 임의 Include를 실행하지 않는다. 프리셋에 저장한 파라미터 문자열과 ChunkData는 원본 그대로 유지된다. 플러그인 설정창으로 저장하면 플러그인이 반환한 새 상태를 기록한다.

## 마이크 도움말

체인 순서는 LoudMax, RNNoise mono, ATKExpander, ReverbSolo(꺼짐), GSnap(꺼짐), LoudMax다. LoudMax 두 인스턴스의 설정은 독립적으로 저장한다. 아래는 조작 의미이며, 원본 파일의 정규화 값을 표시 단위로 추정 변환하지 않는다.

- LoudMax의 Threshold는 제한과 음량 조절 기준, Output은 출력 상한이다. Link는 두 조작을 연동하고 ISP는 샘플 사이 피크를 감지한다. [LoudMax 제작자](https://loudmax.blogspot.com/)
- RNNoise는 음성 중심 잡음 제거다. VAD 임계값은 음성 통과 기준이고 Grace Period는 마지막 음성을 감지한 뒤 신호를 유지하는 시간이다. Retroactive Grace는 말머리를 살리는 대신 지연이 늘 수 있다. [RNNoise VST 호스트 문서](https://github.com/werman/noise-suppression-for-voice)
- ATKExpander는 기준보다 작은 신호를 줄인다. Attack과 Release는 반응 속도, Threshold는 기준, Slope와 Softness는 감쇠 비율과 기준 부근의 전환을 조절한다. [Audio ToolKit 플러그인 소스](https://github.com/mbrucher/ATK-plugins)
- ReverbSolo는 주 조작으로 공간감을 바꾸고 Wet/Dry로 효과와 원음을 섞는다. [Reverb 및 Acon Digital 설명](https://reverb.com/news/video-acon-digital-reverb-solo-plugin)
- GSnap의 검출 범위와 Speed는 음정 감지에, Amount와 Attack·Release는 보정 강도와 반응에 영향을 준다. 목표 음은 스케일 또는 MIDI로 지정할 수 있다. [GVST GSnap 설명서](https://www.gvst.co.uk/Content/Doc/GSnapManual.pdf)

## Windows 검증 및 복구

1. 출력과 입력 두 개 이상을 체크하고 한 장치를 해제한다. 적용 취소, 부분 실패의 개별 메시지, 장치별 모드와 제조사 APO 복원 및 Manager 갱신을 확인한다.
2. 기본 창과 넓은 창 모두 그래픽 EQ의 그래프가 위에 표시되는지 확인한다. 개별 필터에서는 다이얼·수치 입력과 실제 필터 효과를 확인한다.
3. 마이크에서 보호 경로의 활성 DLL 셋을 준비한 뒤 공유 모드로 녹음한다. 원본 플러그인 창에서 값을 바꾸면서 재생을 듣고, 노드 ON/OFF·복제·순서 변경·프리셋 왕복 및 UI 종료 후 효과를 확인한다. 모노·스테레오, 샘플레이트별 채널 처리와 지연, 편집 중 재초기화 비용은 실측 대기다.
4. 보호 경로를 벗어난 설정, 누락 DLL, 잘못된 아키텍처, export 불일치가 설정 교체를 중단하는지 확인한다. 원본 APO 로그에서 실제 플러그인 로드와 실패 메시지를 확인하고 EnableTrace 설정을 복원한다. UI 또는 오디오 엔진이 종료되면 장치 전원을 끄거나 저장된 설정을 복원하고 문제 DLL을 비활성화한다. 플러그인 호스트는 기존 방식으로 UI 또는 오디오 프로세스 내에서 동작한다. 별도 충돌 격리나 플러그인 상태만 교체하는 API는 이번 범위에서 검증되지 않았다.
