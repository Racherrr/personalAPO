# personalAPO 개발 로드맵

## Phase 0. 초기 환경 구성

### 구현 완료 및 확인 기록

- [x] Equalizer APO 공식 소스코드 확보
- [x] GitHub 저장소 구성
- [x] Codex 연결
- [x] 클라우드 개발 환경 설정
- [x] 초기 개발 규정 및 로드맵 작성

## Phase 1. 기존 소스 분석

### 구현 완료 및 확인 기록

- [x] 전체 프로젝트 구조 분석
- [x] 프로젝트 간 의존 관계 분석
- [x] 빌드 환경 및 외부 라이브러리 분석
- [x] DSP 엔진 구조 분석
- [x] 장치 관리 및 복구 로직 분석
- [x] 기존 UI 구조 분석
- [x] 재활용 가능한 코드 분류
- [x] 불필요한 기능 및 의존성 분류
- [x] 개발 기술 스택 확정

## Phase 2. 원본 빌드 환경 구축

### 구현 완료 및 확인 기록

- [x] Windows 환경 점검 스크립트 작성
- [x] 승인 후 TCLAP을 준비하는 설치 스크립트 작성
- [x] x64 Release·Benchmark·NSIS 빌드 스크립트와 한국어 문서 작성
- [x] Windows 빌드 환경 구성 및 실환경 점검
- [x] VS Build Tools·Qt·외부 라이브러리 설치 자동화 스크립트 확장
- [x] Windows에서 VS Build Tools·기존 SDK·libsndfile·FFTW·muParserX 준비 확인
- [x] QtBase·Qt/MSBuild·jom 공식 배포 경로 및 SHA-256 확인
- [x] 수정된 Qt·Qt/MSBuild·jom 및 필수 의존성의 Windows 탐지 확인
- [x] muParserX C++17 준비와 UTF-8 빌드 로그 처리 구현
- [x] Windows에서 muParserX C++17, Common.lib, EqualizerAPO.dll 및 콘솔 한국어·영어 출력 확인
- [x] Qt Linguist 공식 배포 확인 및 자동 준비·실행 점검 구현
- [x] Windows에서 Qt Linguist 번역 리소스 생성 확인
- [x] Original / Release / x64 빌드 자동화 Windows 실행 검증
- [x] 원본 프로그램 빌드 (MSBuild 오류 0개, 경고 1개, 일부 캐시 재사용)
- [x] DSP 성능·정확도 기준 측정 도구와 NSIS·장치 검증 및 백업 절차 작성
- [x] Windows 순정 DSP 성능·정확도 기준 측정 및 중앙값 기록
- [x] 동일 조건 측정 비교 및 원본 파일 보관 도구 작성
- [x] Windows 순정 기준 원본 파일 Archive 복사 확인 및 후속 측정 PASS 기록
- [x] 비교 환경 정규화 및 NSIS 플러그인 고정 ZIP 설치 경로 구현
- [x] Windows DSP 비교 및 원본 Archive 검증 (WITHIN_MARGIN 9, SHORT_RETEST 1, 종료 코드 3)
- [x] Windows TCLAP 1.2.4 설치·탐지 및 기존 의존성 재사용·시험 링크 확인
- [x] Windows NSIS 3.10 공식 로컬 설치 파일 SHA-256 검증 및 설치 확인
- [x] Windows Original 및 Benchmark 환경 검사 통과

### Windows 검증 대기

- [ ] 원본 음향 처리 및 장치 관리 검증
- [ ] Bypass 짧은 처리 구간 재측정
- [ ] 원본 Benchmark 별도 실행

### 후속 개발

- [ ] PowerShell 5.1·7별 확인 및 클린 x64 Release 빌드

## Phase 3. 백그라운드 관리자

### 구현 완료 및 확인 기록

- [x] Phase 3-1 독립 Win32 Manager, 단일 인스턴스, 트레이 및 숨겨진 메시지 창 구현
- [x] Core Audio 알림 병합, 출력 목록, 읽기 전용 APO 상태 및 제한 로그 구현
- [x] Manager 빌드 대상 및 Windows 검증 절차 작성
- [x] 초기 Manager Windows x64 빌드·실행·트레이 상태 조회 확인 (출력 20개, 장치 이름 조회 오류 발견)
- [x] SDK 장치 이름 키, 활성 출력 한정 및 기본 출력 우선 표시 수정
- [x] c3d9627 Windows x64 Release 빌드 (경고·오류 0, 2.36초), 이름·활성 출력 2개·기본 장치 순서·APO 미설치 표시 확인
- [x] Phase 3-2 활성 입력·출력 목록 및 Endpoint ID 기반 상태 추적 구현
- [x] Phase 3-2 Windows 빌드·실행, 활성 출력 2개·입력 1개, 기본 장치 우선 및 장치별 APO 슬롯·전역 미설치 표시 확인
- [x] Phase 3-2 Windows 60초 유휴 측정 (한 코어 기준 CPU 0%, Working Set 19.27 → 19.23 MiB, Private Bytes 2.65 → 2.59 MiB)
- [x] Phase 3-3 Endpoint ID 기반 적용 대상 저장 및 읽기 전용 Dry-run 판단 구현
- [x] Phase 3-3 Windows 빌드·실행, 적용 대상 지정·해제, Manager 재시작 후 설정 재로드, APO 미설치 판단 및 최근 이벤트 확인
- [x] Phase 3-4 수동 슬롯 복구 Helper, 사용자 승인, 트레이 결과 표시 및 모의 원상복구 테스트
- [x] Phase 3-4 Windows Manager 실행, 수동 복구 메뉴 및 미설치 환경 후보 없음 확인
- [x] Phase 3-5 기본 비활성 자동 복구 Dry-run, 이벤트 기반 재확인 및 상태 머신 모의 검증
- [x] 초기 Windows 메모리 스냅샷 기록 (Working Set 19.95 MiB, Private Bytes 2.84 MiB)

### Windows 검증 대기

- [ ] Helper UAC·실제 슬롯 복구 및 원상복구 통합 검증. Windows 빌드 완료 기록과 격리 시험은 아래 승인형 복구 항목에 정리.
- [ ] Phase 3-5 설치 환경의 후보 판단과 장시간 자원 측정. 최신 Windows 빌드·정상 재연결은 아래 승인형 복구 항목에 기록.
- [ ] Windows 단일 인스턴스 및 COM 정상 종료 검증
- [ ] Windows에서 장치 변경 감지 및 APO 읽기 전용 표시 확인
- [ ] Windows에서 이벤트 병합 및 제한 로그 확인
- [ ] 장시간 메모리 실측. 최신 단기 유휴 CPU·메모리 수치는 아래 승인형 복구 항목에 기록.

### 후속 개발

- [ ] 자동 실행
- [ ] 설정 유지 및 복구

### 보류

- [ ] 무인 복구 권한 설정. 승인형 복구의 실제 시스템 변경 검증은 통합 체크리스트에 이관.

## Phase 4. 사용자 인터페이스

### 구현 완료 및 확인 기록

- [x] Phase 4-1 한국어 Qt Widgets 기본 화면과 Light/Dark 테마 저장
- [x] 장치 중심 UI · 활성 입력/출력 동등 표시 · Manager 상태 연동
- [x] 순차 노드 편집, 프리앰프·파라메트릭 EQ 미리보기 및 장치별 초안 프리셋
- [x] 실험적 앱별 프리셋 초안, 트레이 메뉴 개편 및 환경 설정에 진단 통합
- [x] Phase 4-1 사용자 Windows 빌드·UI 실행 확인
- [x] Phase 4-2 테마 스타일 분리, 탭·장치·노드 레이아웃 개선 및 임시 Lucide 아이콘 적용
- [x] Phase 4-2 사용자 Windows UI 실행 확인
- [x] Phase 4-3 둥근 UI, 프리앰프·개별 필터·그래픽 EQ·지연 상세 편집
- [x] Phase 4-3 빈/주석 설정 및 관리 설정 한정 장치별 적용·백업·복원 구현
- [x] Phase 4-3 통합 장치·프로그램·환경 설정 페이지, 장치 프리셋 관리와 프로세스 선택 기반 등록
- [x] 노드 도움말, 그래프 조작·자동 축 확장, 채널 믹싱 매트릭스와 제한된 라이브 변환
- [x] Phase 4-4 원본 프리앰프·지연·BiQuad·그래픽 EQ 위젯 노드 이식과 명령 검증
- [x] Phase 4-4 장치 목록 전원 동작, 장치별 지연 자동 저장, 프리셋과 노드 컨테이너 개선
- [x] Phase 4-4 후속 전원 설치 안내·상태 재조회, 원본 명령 요약 수정, 도움말과 환경 설정 Dry-run 연동
- [x] Phase 4-5 미사용 리소스와 중복 규칙·문서 1차 정리

### Windows 검증 대기

- [ ] Phase 4-1 Windows 장치 이벤트·트레이·테마·프리셋 검증
- [ ] Phase 4-2 Windows 제목 표시줄·트레이·DPI·키보드·접근성 실환경 검증
- [ ] Phase 4-3 Windows 적용·설치 도구·로그인 등록·실제 오디오와 DSP 성능 검증
- [ ] Phase 4-4 후속 Windows 설치·프리앰프 실음향, 프리셋, 포커스·도움말, Dry-run 연동 검증
- [ ] Phase 4-4 Windows 라이브 음향, 재연결, 복원 및 DSP Baseline 검증

### 후속 개발

- [ ] 프로그램 전용 노드 편집, 세션·실행 상태, 전체 수치 범위 및 노드 플러그인 연동 완성
- [ ] 범위 보존형 기존 설정 가져오기, VST·채널·외부 파일 처리 및 장치별 설치/제거 Helper
- [ ] 트레이 독립 프리셋 전환, 앱 감지·독립 DSP 및 실제 자동 복구
- [ ] 실제 오디오 세션 기반 앱 감지 및 앱별 독립 처리 검증 (입력·출력, 동시 앱, 기본 프리셋과 독립 적용)
- [ ] 앱별 처리 성능 검증 (Manager 유휴 CPU 0.1% 미만, 앱 감지 추가 전용 메모리 5 MB 이내 목표)
- [ ] EQ 편집
- [ ] 음향 그래프
- [ ] VST 관리
- [ ] 유지보수 인터페이스
- [ ] 나머지 원본 노드와 전체 엔진 분석 그래프 이식, 전용 설치·제거 Helper
- [ ] 최종 UI 디자인과 한국어 도움말 확대, 장치·프리셋 관리 및 실설정 백업·복원 보완

### 보류

- [ ] 실제 기능 정상화 후 main.cpp·Manager.cpp 구조 분리 및 ResponsePlot 정리

## Phase 5. 음향 기능 개선

### Phase 5-1 구현

- [x] 개발용 x64 패키지, 매니페스트 검증, 전역 등록·제거 스크립트
- [x] 보호된 Device Selector를 사용한 활성 입출력 장치별 등록·해제 및 UI 연동

### Windows 검증 대기

- [x] 자체 패키지 설치 및 전역 APO 등록, 프리앰프 입력·헤더 동기화 및 config.txt 자동 저장 (사용자 Windows 실기)
- [x] Windows 재부팅 후 자체 APO의 슬롯 등록·설정 저장 및 실제 음향 적용 확인 (사용자 실기)
- [ ] 최초 장치 등록 직후 오디오 엔진에 반영되지 않은 정확한 원인 및 재부팅 없이 적용하는 절차 검증
- [ ] 설치 충돌·권한 거부·부분 실패·롤백·제거 검증
- [ ] 입출력 장치 등록과 제조사 효과 복원, 전원·프리셋·UI 종료 후 실제 음향 및 DSP Baseline 검증

[개발용 설치와 실기 검증](docs/WINDOWS-DEV-APO.md)

### Phase 5-2 구현 및 Windows 검증 대기

- [x] 응답 그래프 유지·반응형 그래픽 EQ 및 편집 중 최신 설정의 비동기 저장
- [x] 로컬 WAV·FLAC 임펄스 응답 명령 생성, 채널 믹싱 즉시 편집, 한국어 노드 도움말
- [x] 이전 Phase 5-2 그래프 표시, 조작 중 음향 반영, 최종값 및 음향 안정성 (사용자 Windows 실기)
- [ ] 후속 그래픽 EQ 상하 배치·개별 필터 실기 검증
- [ ] 재생 중 지연·최종값·잡음·장시간 자원과 Manager 유휴 성능 검증
- [x] 활성 입출력 장치 일괄 변경, 원본 설정 프리셋 5개, VST2 x64 경로 승인·편집 및 명령 연결 구현
- [ ] 장치 일괄 적용·부분 실패·제조사 APO 복원 및 기본 매핑의 Windows 검증
- [ ] VST2 실제 마이크 효과·GUI·독립 인스턴스·ChunkData 복원·지연·자원 사용량 검증
- [ ] Include 및 사용자 정의 명령의 장치 범위 격리와 자동 적용
- [ ] Windows DSP Baseline 비교 및 전체 노드의 실제 입출력 검증

[노드별 구현 및 실기 검증](docs/WINDOWS-NODE-EDITING.md)

### Phase 5-2 통합 후속

- [x] personalAPO.exe를 Win32 Manager 진입점으로 사용하고 편집기를 별도 프로세스로 실행하도록 변경
- [x] VST 편집기 링크 대상과 MOC 입력 보완, 별도 앱 폴더 배포 및 노드 위치 유지 구현
- [x] 장치 전체 선택·해제, 등록 예정 표시, TXT·JSON 노드 및 프리셋 불러오기, 백업 보존 정책 구현
- [x] VST2 기본 파라미터 창과 원본 편집창 연결 구현
- [ ] Windows 빌드·링크, 시작 항목 이전, 트레이 복원·완전 종료·각 프로세스 단일 인스턴스 검증
- [ ] 실제 VST GUI 플래그 및 음향, 장치 일괄 변경, 분리 구조의 유휴 CPU·메모리 실측

[Windows 통합 앱 갱신 및 검증](docs/WINDOWS-INTEGRATED-APP.md)

### Phase 5-2 장치 설정 복구

- [x] 관리 블록 검증, 로컬 해시·장치별 전원 상태 복구, 기본 TXT 내보내기 및 VST 설정 진입 정리
- [ ] Windows에서 Realtek·GO link Max·Criter CRT의 개별 적용, 기본 장치 반복 전환, VST 전용 창, UAC, DPI 검증
- [ ] 최우선 후속 과제. 신규 APO 등록 뒤 세션과 APO 인스턴스 상태 및 장치별 재초기화 조사. 오디오 서비스 재시작은 사용자 확인이 필요하다.

### Phase 5-2 재실행 및 UI 개편

- [x] 저장 해시가 일치하는 활성 장치의 초안과 관리 블록 대조, 변경분만 기존 쓰기 경로로 전달
- [x] 레거시 VST 텍스트 변환, 노드 키보드 작업, 프리셋 아이콘 작업과 간결한 EQ 레이아웃
- [x] 사용자 Windows 확인 (기준 커밋 `42fde3e`). 장치별 EQ 적용과 재실행 후 유지, 기본 장치 전환, VST 자체 창, 다중 장치 관리 정상.
- [x] 트레이에 기본 입출력과 관리 설정의 EQ 상태 표시, 수동 복구에서 대상 관리, 편집기와 Manager의 정상 종료 경로 연결.
- [x] 공통 라인 아이콘과 노브 스타일, 필터 카드와 EQ 그래프, VST 정보 표시 정리.
- [ ] Windows에서 트레이의 장치·EQ 상태, 저장 중 종료, UI 종료 후 음향 유지, Light/Dark·DPI·키보드·휠 및 VST 레이아웃 확인.

### Phase 5-2 그래프 및 조작 후속

- [x] EQ 표시를 화면 해상도와 필터 중심·대역폭에 맞춰 샘플링하고 노브의 가로 드래그를 값과 회전 방향에 일치시킴.
- [x] 필터 종류 고정 헤더와 핸들 정렬, 신규 노드 기본 펼침, 장치별 인라인 별칭 저장 및 트레이 공유.
- [ ] Windows에서 고Q 및 다중 필터 곡선, 드래그와 실시간 반영, 별칭 재시작·재연결, Light/Dark 및 DPI별 배치 확인.

### Phase 5-2 UI 구조 및 테마

- [x] Markdown 주석의 인라인 편집과 APO 호환 TXT 저장, VST 설정·경로 표시 분리.
- [x] Win32 네이티브 히트 테스트 기반 통합 타이틀바, Light 아이보리·코발트 테마, 공통 메뉴 및 장치 전원 스타일.
- [x] 프리셋 TXT 저장 분할 버튼, 그래프 ±24 dB 표시, 노드와 필터 드래그 미리보기 및 애니메이션.
- [ ] Windows에서 Snap Layout과 다중 DPI, 편집기 종료, Markdown TXT 재가져오기, VST 창, 프리셋 저장 및 드래그 동작 확인.

### Phase 5-2 UI/UX 집중 개선

- [x] 비활성 노드 미리보기와 개별 필터 합산 분리, 합산 응답 위 조절점, 그래프의 선택 필터 삭제.
- [x] 선택 프리셋 즉시 저장, 아이보리·녹색 테마, 키보드 포커스, 프로그램 검색과 관리 메뉴, 설정 그룹화.
- [x] Win32 트레이 메뉴 행 그리기 및 사용자 테마 공유. 고대비 설정은 시스템 메뉴 사용.
- [x] Linux Qt 오프스크린에서 화면 렌더링, 테마 저장, TXT 프리셋 저장, 그래프 드래그 및 비활성 필터 삭제 확인.
- [x] Windows x64 Release 기준점 `bba74ca660c50167cc9124a1c5200006d05ecfe8` 사용자 검증. Light/Dark, 전반적인 UI, EQ 그래프 조작, Delete·Undo/Redo, 프리셋 저장·다른 이름으로 저장, 트레이, VST GUI 및 실제 EQ 적용 확인.
- [ ] 다중 DPI·트레이 접근성, 비활성 편집 및 팝업 키보드 포커스 별도 확인.

## 구조 개선과 남은 개발 순서

1. 전반 구조 개선 및 최적화.
2. Windows 재부팅 없이 APO 활성화.
3. 승인형 복구 및 Manager 안정화 완료. 격리 Windows 통합 검증은 출시 전 필수.
4. EQ 편집·비교 작업 공간과 보조 창을 우선 구현. 임시 청음 복원과 실제 오디오 분석은 대상 Windows 환경에서 별도 검증.
5. 이후 프로그램별 독립 EQ의 가능성 검증. 실제 오디오 세션에서 입력·출력과 동시 실행 앱을 구분할 수 있는지 먼저 확인.
6. 기존 음향 기능 완성.
7. 최종 성능 및 안정성 검증.
8. 최종 설치 프로그램 제작 및 배포.

### 구조 개선

- [x] Phase 5-R로 설정·프리셋·장치 IPC·편집 이력을 Core에 모으고 단순 원자적 파일 저장을 공유.
- [x] 독립 Editor와 UpdateChecker, x86·ARM64 패키지 및 프로젝트 구성 제거. 재사용 Qt 컨트롤·라이선스와 Voicemeeter·x64 실행 의존성 유지.
- [x] 대상별 의존성 탐지, 긴 경로의 임시 파일 정리, UI 컴파일 전용 옵션과 선택 회귀 실행 명령 정리.
- [x] Windows x64 UI·Manager·APO·Device Selector·Voicemeeter Client·Recovery Helper 빌드, C++ 회귀 19개, 개발용 패키지 생성과 모의 배치 검증.
- [ ] TCLAP과 NSIS 의존성을 준비한 환경에서 Benchmark·NSIS 빌드, 기존 업데이트 예약 작업이 있는 상태에서 업그레이드·제거 검증. 실제 청음·DPI·장치·권한 복구는 아래 기능별 항목에서 확인.

- [x] R1 편집기 진입점, 페이지, 노드 편집·이력, 설정·프리셋 파일 처리 및 실설정 트랜잭션 분리.
- [x] R2 장치 알림, 트레이, 편집기 프로세스 소유권 분리 및 Manager 복구 조율 분리.
- [x] R3 그래프 수치 응답과 렌더링 캐시 분리. 프리셋 갱신 시 프로그램 아이콘과 목록을 유지.
- [x] MODULE_MAP.md, ARCHITECTURE.md 및 AI 탐색 지침 정리.
- [x] 리팩터링 기준점 `8aabb639` Windows x64 Release 빌드 및 일반 기능 회귀 검증 (사용자 실기).
- [ ] 리팩터링 기준점 장치 등록·재연결, 실패·원상복구 및 Manager 유휴 자원 비교.

### 재부팅 없이 APO 활성화

- [x] 등록·해제 및 모드 변경 확인 후 승인형 오디오 서비스 재시작과 장치 상태 재확인 구현.
- [x] 보호된 Device Selector 전용 갱신 패키지 및 서비스 순서·부분 실패 모의 검증.
- [x] `b064063b` 사용자 Windows x64 빌드 및 보호된 Device Selector 배치. 활성 스피커 등록 해제 시 EQ 소실, 다시 등록 시 재부팅 없이 EQ 복귀.
- [x] 같은 기준에서 이어폰 DAC 분리 시 스피커 전환, 재연결 시 DAC EQ 복귀. 시험한 USB 허브 안에서 포트를 바꿔도 Endpoint GUID, Container ID 및 부모 식별자 유지.
- [ ] 입력·일괄 등록, 임의 USB 토폴로지·드라이버 교체, 실패 복구 및 성능 회귀는 실기 검증 대기.

### 장치 식별 및 승인형 자동 복구

초기 공개 버전의 복구는 관리자 승인형이다. R1·R2·R3 구현과 검토 범위의 보안 보강, 기본 Windows 회귀 검증을 완료했다. 실제 복구의 격리 Windows 통합 검증은 출시 전 필수다.

- [x] `a516e6dc` Windows x64 빌드, 보호된 Device Selector·Recovery Helper 패키지 생성과 배치, 프로그램 시작 확인.
- [x] 기존 EQ·별칭·프리셋 유지, EQ 전원·실시간 편집, DAC 다시 연결 및 기본 장치 전환 확인.
- [x] 복구 선택지 3개 표시, 기본 꺼짐, 승인형 설정 유지 및 완전 자동 복구 비활성 확인.
- [x] 별도 재시작 확인 없이 스피커 해제 시 EQ 소실, 재등록 시 재부팅 없이 복귀, 완전 종료·재실행 후 등록 유지 확인.
- [x] v4 이전 및 시험 장치 3대의 논리 ID·Endpoint ID·GUID·Stable ID·Container ID 수집. Render 2대에서 보호된 기록 생성 및 파일 ACL 확인. 소유자는 Administrators, SYSTEM과 Administrators는 모든 권한, Users는 읽기와 동기화 권한.
- [x] `a516e6dc`의 Windows 사용자 회귀 10개 항목 통과. EQ 편집·전원·프리셋·별칭·DAC 재연결·등록/해제·재시작 후 유지 포함.
- [x] `fc99bc9` Windows x64 빌드 및 보호 실행 파일 배치. 패키지 범위·매니페스트·변조 차단·읽기 전용 미리보기와 RegistryWatcher·RecoveryAuthorization 테스트 통과.
- [x] 기존 논리 ID·Endpoint ID·GUID·Stable ID·Container ID 유지. 물리 ID·Hardware ID·인터페이스 함수 및 가능한 USB 인스턴스 접미사 수집. Render 기록 보완 및 설치 디렉터리·소유권 표식·실행 파일·의존성·기록 ACL 점검 통과.
- [x] 시험 장치 세 대 모두 Endpoint InstanceId는 VT_EMPTY, SetupAPI 오류는 3758096933. DeviceTopology와 Configuration Manager 보조 경로로 물리 ID 확인. 즉시 부모 ID는 보조 경로에서 제공되지 않음.
- [x] Realtek과 GO link Max의 Render 마스크 20은 R1 지원 유형. Criter CRT의 Capture 마스크 4는 슬롯 5 수동 관리 유형. 세 장치 모두 설치 이력 버전 2 확인.
- [x] Manager 60초 유휴 실기 3회 측정. [측정값](docs/WINDOWS-RECOVERY.md#유휴-자원-측정)
- [x] R2 대화형 등록 재구성 구현. 살아 있는 Render SFX/MFX·SFX/EFX 조합에서 한 슬롯이 빈 경우만 지원.
- [x] `7991d23` Windows 빌드·보호 Helper 배치·패키지 무결성 확인. 앱 시작, 기존 EQ, DAC 분리·재연결, 정상 장치에 불필요한 승인 없음, 수동 복구 트레이 메뉴 확인.
- [x] R3 대화형 Endpoint 이전 및 공통 복구 메뉴 구현. 고유하게 식별되고 독립적으로 등록이 확인된 교체 장치에 한해 설정·별칭·논리 ID를 이전한다.
- [x] `189fc9317d0554cb3b71ae3de745f7bc7cc233df`의 사용자 Windows 빌드·배치 및 보호된 Helper 패키지 무결성 확인. 앱 시작, EQ 및 전원 상태 유지, 별칭·프리셋 유지, DAC 재연결, 불필요한 승인 없음, 수동 복구 트레이 메뉴 확인.
- [x] R1·R2·R3 경계 검토 및 보강. 보호된 파일 핸들 검증, 동일 계정·세션 확인, R1·R2 승인 시점과 원상복구의 FX·이력 대조, R3 저널 토큰 대조 및 250ms 장치 이벤트 병합을 적용했다.
- [x] `49e28b2` Windows x64 빌드 및 UI·Manager·Device Selector·Recovery Helper 보호 배치 확인. 앱 시작, EQ와 전원, 별칭과 프리셋, DAC 재연결, 불필요한 승인 없음, 수동 복구 메뉴, Device Selector 시작·취소의 기본 회귀 7개 통과.
- [x] 같은 기준의 Windows 네이티브 `RegistryWatcherWindows`와 `RecoveryAuthorizationWindows` 통과.
- [x] 같은 기준의 Manager 유휴 180.029초 동안 한 논리 코어 기준 평균 CPU 0.0087%. 구간 종료 평균 Working Set 28.10 MiB, Private Bytes 3.61 MiB. DAC 재연결 성공. [실측값과 비교 한계](docs/WINDOWS-RECOVERY.md#유휴-자원-측정)
- [ ] **출시 전 필수** · 격리 Windows에서 R1·R2 실제 복구, R3 실제 이전, 권한·작업 취소, 상태 변경·중단과 복원, 서비스 실패와 실제 음향, 장시간 안정성, 절전·복귀, 동일 장치·다중 세션·하드웨어 호환성 및 파일시스템 변조 저항성 검증. [통합 체크리스트](docs/WINDOWS-RECOVERY.md#격리-windows-통합-검증-체크리스트)

승인형 복구 기능 개발을 마무리하고 기존 로드맵으로 복귀한다. 무인 복구는 비활성 상태로 최하위 순위에 둔다.

### 후속 개발

- [ ] 기존 기능의 사용성 개선
- [ ] 일반 사용자 중심 기능 선별
- [ ] 자동 프리앰프 계산
- [ ] 공간감 조절 개선
- [ ] 추가 음향 기능 검토

### EQ 비교 작업 공간

- [x] 장치 편집기에서 독립 비교 창, 프리셋·APO 텍스트·응답 분석·비교 설정 보조 창과 다중 작업 탭 구현.
- [x] 기존 응답 계산기로 색상 곡선·필터 편집·추정 비교 Gain·최종 적용 전 0 dB 초과 확인을 구현. Preamp·Filter만 포함한 EQ 범위에서 저장 및 최종 적용 연결.
- [x] 통합 제목 표시줄, 원본 오디오 선택, 필터 다이얼과 고정 Preamp, 공통 그래프의 파라미터 핸들과 자동 Gain 범위 구현.
- [x] 선택한 출력 장치의 on-demand WASAPI 루프백, 실시간·평균 스펙트럼 및 peak 미터 구현. 합성 신호와 Qt 회귀 검증은 Windows 캡처와 별도 기록.
- [x] 실시간 비교 청음, 원본 오디오 우회, 임시 Gain, 복원 기록과 최종 커밋 확인을 기존 APO 설정 경로에 연결.
- [x] 장치별 작업 사본 보존, 노드가 꺼진 경우의 그래프 편집, ±24 dB Preamp 슬라이더 및 비교 창 크기 개선.
- [ ] Windows x64에서 실제 청음·우회·최종 적용과 재실행 복원, 장치 변경, 창·DPI·편집, 스펙트럼·레벨·측정 지점과 자원 실측.
- 보류 · 주파수 자동 정렬, 밴드 Solo, 음악 재생, Auto EQ Match, Dynamic EQ, 블라인드 ABX 및 앱별 DSP. [개발·검증 절차](DEVELOPMENT.md#eq-비교-작업-공간)


## Phase 6. 최적화 및 배포

### Windows 검증 대기

- [ ] 장시간 CPU·메모리와 동일 조건의 이전 버전 대비 재연결 비용 측정
- [ ] 다양한 장치 구성에서 재연결·절전·재부팅 검증
- [ ] 승인형 복구 출시 검증. [통합 체크리스트](docs/WINDOWS-RECOVERY.md#격리-windows-통합-검증-체크리스트)
- [ ] 기존 APO 대비 성능 비교

### 후속 개발

- [ ] 라이선스 및 배포 조건 확인

### 보류

- [ ] NSIS ANSI 플러그인 3종 준비 및 원본 검증용 패키징·격리 환경 검증 (Phase 2에서 이관)
- [ ] NSIS 공식 미러 경로 Windows 검증
- [ ] 통합 설치 프로그램 제작
