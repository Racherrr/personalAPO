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

- [ ] Phase 3-4 Helper Windows 빌드·UAC·실제 슬롯 복구 및 원상복구 통합 검증 (별도 승인과 격리 환경 필요)
- [ ] Phase 3-5 Windows 빌드·재연결·설치 환경 Dry-run 및 장시간 자원 측정
- [ ] Windows 단일 인스턴스 및 COM 정상 종료 검증
- [ ] Windows에서 장치 변경 감지 및 APO 읽기 전용 표시 확인
- [ ] Windows에서 이벤트 병합 및 제한 로그 확인
- [ ] 후속 수정본 유휴 CPU와 장시간 메모리 실측 및 백그라운드 리소스 최적화

### 후속 개발

- [ ] Phase 3-3 실제 장치 재연결, APO 설치 환경 Dry-run 및 장시간 자원 측정
- [ ] 자동 실행
- [ ] 설정 유지 및 복구

### 보류

- [ ] 자동 복구 권한 설정 및 실제 시스템 변경 통합 검증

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

### 후속 개발

- [ ] 기존 기능의 사용성 개선
- [ ] 일반 사용자 중심 기능 선별
- [ ] 자동 프리앰프 계산
- [ ] 공간감 조절 개선
- [ ] 추가 음향 기능 검토

## Phase 6. 최적화 및 배포

### Windows 검증 대기

- [ ] CPU 및 메모리 사용량 측정
- [ ] 장치 재연결 테스트
- [ ] 절전 및 재부팅 테스트
- [ ] 자동 복구 안정성 검증
- [ ] 기존 APO 대비 성능 비교

### 후속 개발

- [ ] 라이선스 및 배포 조건 확인

### 보류

- [ ] NSIS ANSI 플러그인 3종 준비 및 원본 검증용 패키징·격리 환경 검증 (Phase 2에서 이관)
- [ ] NSIS 공식 미러 경로 Windows 검증
- [ ] 통합 설치 프로그램 제작
