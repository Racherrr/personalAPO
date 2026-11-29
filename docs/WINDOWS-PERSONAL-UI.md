# personalAPO Phase 4-1 Windows UI

## 빌드 및 실행

Visual Studio 2022 v143, Windows SDK, MSVC x64용 Qt 6.7.2와 jom을 사용한다. UI 대상은 qmake로 빌드하며 개발용 Qt 런타임은 windeployqt로 배치한다. 필요하면 환경 점검과 UI 빌드에 동일한 `-QtRoot`를 전달한다.

~~~powershell
.\scripts\windows\Test-BuildEnvironment.ps1 -Target UI -SdkVersion 10.0.26100.0
.\scripts\windows\Build-OriginalX64.ps1 -Target Manager -SdkVersion 10.0.26100.0
.\scripts\windows\Build-OriginalX64.ps1 -Target UI -SdkVersion 10.0.26100.0
Start-Process .\x64\Release\PersonalApoManager.exe
Start-Process .\x64\Release\PersonalApoUI.exe
~~~

트레이의 ‘personalAPO 열기’를 사용해도 된다. UI를 닫으면 UI 프로세스가 끝난다. 트레이를 종료하면 Manager가 끝난다. UI는 Manager 없이도 프리셋과 환경 설정을 열 수 있다. 기존 Original, Benchmark, Manager, RecoveryHelper 대상은 각각 기존 명령으로 빌드한다.

## 구현 범위와 설정 파일

- 장치 설정, 프리셋, 환경 설정의 세 페이지를 사용한다. 장치 설정이 처음 열린다. 환경 설정과 트레이에 진단을 배치했다.
- Light와 Dark 테마의 색상은 `PersonalUI/main.cpp`의 `applyTheme()`에서 관리한다. 테마는 초안 파일에 보존한다. 트레이는 Windows 네이티브 메뉴를 사용하며 OS의 테마·접근성·DPI 동작을 따른다. 트레이 전용 색상과 선형 아이콘은 후속 디자인에서 검토한다.
- Manager가 활성 입력과 출력, 기본 장치 여부, APO 슬롯 및 적용 대상 여부, 전역 등록·설정 파일 상태와 최근 이벤트를 사용자·세션별 상태 파일에 게시한다. 임시 파일을 원자 교체하고 같은 내용의 쓰기는 생략한다. UI는 파일 변경 알림으로 갱신하며 Core Audio 감시를 중복하지 않는다. 상태 파일만으로는 실제 음향 처리 상태를 알 수 없다. 트레이 하위 메뉴의 장치를 선택하면 해당 장치의 프리셋 편집 화면이 열린다. 트레이 안에서 프리셋 이름을 조회하거나 즉시 전환하는 기능은 후속 작업이다.
- 사용자 UI만 `%LOCALAPPDATA%\personalAPO\ui-drafts.json`을 쓴다. 초안은 방향과 Endpoint ID를 키로 저장하며 연결 해제 시 보존한다. 프리셋은 노드 종류·이름·순서·활성화·편집 값·텍스트 및 참조 정보를 담는 복사본이다. 장치별로 불러올 수 있고 공유는 복사본 단위다. 앱별 화면은 사용자가 지정한 실행 파일 경로와 프리셋 관계만 저장한다.
- 변경은 `QSaveFile`로 원자 교체한다. 단일 UI 인스턴스가 파일 쓰기를 담당한다. 두 번째 실행은 사용자 범위 로컬 소켓으로 장치 선택이나 화면 열기 요청만 전달한다. 이 요청에는 관리자 작업이 없다. Manager의 적용 대상 파일은 Manager만 수정하며 기존 Recovery Helper는 수동 복구에서만 사용한다.
- 순차 노드는 추가·삭제·복제·이름 변경·복사·붙여넣기·활성화·접기·순서 변경과 실행 취소/다시 실행을 지원한다. 프리앰프와 파라메트릭 EQ를 구조화된 값으로 편집할 수 있다. EQ 미리보기는 48 kHz 기준으로 펼친 노드에서만 그리며, 프리앰프와 다른 노드는 합산하지 않는다. 피킹·셸프 포인트를 끌어 주파수와 게인을 바꿀 수 있다. 나머지 종류는 APO 명령 텍스트로 편집한다.
- 실제 음향 처리 전환, APO 설치·제거, Windows 시작 등록, 대체 창 닫기 동작, 복구 알림 설정 및 실설정 백업·복원은 준비 중이다. 기존 적용 대상 및 자동 복구 Dry-run 토글과 수동 복구는 트레이에 있다.

## 원본 설정 및 Editor 재사용

UI 그래프는 원본 `filters/BiQuad.cpp`의 `BiQuad::gainAt()`을 직접 사용한다. 기존 Editor의 `PreampFilterGUI::store()`, `BiQuadFilterGUI::store()`, `FilterTable`은 명령 표현·순서 편집 검토에 참고했다. `Editor/AnalysisThread.cpp`는 장치 조건의 `FilterEngine`을 초기화해 테스트 버퍼를 처리한다. 초기 UI는 개별 파라메트릭 노드 응답만 계산하므로 전체 엔진·VST·FFT 분석 경로를 가져올 필요가 없다.

`FilterEngine::loadConfigFile()`과 개별 팩터리는 파일 순서, Device/Channel 범위, Include, If 및 표현식을 해석한다. 상대 경로의 기준은 참조하는 설정 파일 위치로 유지해야 한다. 순차 노드로 편집할 때 범위 명령을 옮기거나 여러 줄을 개별적으로 끄면 뒤따르는 명령의 의미가 달라질 수 있다. 따라서 초기 가져오기는 명령을 분할하거나 평가하지 않고 전체 파일을 하나의 사용자 명령 초안으로 복사한다. 원본 바이트와 출처 경로는 별도 필드로 보관한다. 텍스트 표시는 UTF-8이며 다른 인코딩은 표시 품질을 별도 검증해야 한다. 상대 참조의 파일은 자동 복사하지 않으므로 다른 PC에서는 프리셋과 함께 자산을 옮겨야 한다.

라이브 내보내기 전에 원본 바이트의 무손실 왕복, BOM과 줄바꿈, Device/Channel/Stage 범위, Include 기준 경로, 조건문, 표현식, 미인식 명령, 다중 명령 노드 비활성화를 검증해야 한다. 실설정을 변경할 때는 기존 원본과 Include 묶음의 백업, 사용자 확인, 임시 파일 검증 후 같은 볼륨의 원자 교체와 실패 시 복원을 적용할 계획이다. 현재 UI의 저장 대상은 초안과 사용자가 내보내는 JSON 프리셋이다.

## Windows 검증 순서

1. Manager 없이 UI를 시작하고 프리셋 및 환경 설정을 사용한다. Light/Dark를 번갈아 적용하고 UI를 닫았다 다시 열어 복원을 확인한다.
2. Manager를 시작한 뒤 입력·출력 장치 이름 및 기본 장치 표시를 Windows 소리 설정과 대조한다. 장치 해제·재연결 시 같은 ID의 초안이 복원되고, 이름이 같아도 ID가 다르면 초안이 분리되는지 확인한다.
3. 프리앰프, 파라메트릭 EQ와 사용자 명령 노드를 추가한다. 두 노드를 동시에 펼치고 그래프 포인트, 복사·붙여넣기, 드래그 순서 변경, 접기, 실행 취소를 확인한다.
4. 장치별 프리셋과 수동 앱 매핑을 저장한다. 다른 장치에 프리셋을 불러오고, JSON 내보내기·가져오기, 이름 변경, 원본 APO 텍스트 보존을 확인한다.
5. 트레이 좌클릭, 우클릭, 장치별 열기, 환경 설정, 진단과 수동 복구 메뉴를 확인한다. UI만 닫아 Manager와 기존 음향 처리가 유지되는지 확인한다. 트레이의 OS 테마, DPI 배율과 다중 모니터 동작을 확인한다.
6. 원본 빌드 및 DSP 기준 측정을 다시 실행할 때 [기존 기준 비교 절차](WINDOWS-DSP-BASELINE.md)를 사용한다. 기존 실설정에 대한 쓰기는 통합 검증에서 별도 승인 후 수행한다.
