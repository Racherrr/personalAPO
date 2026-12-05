# personalAPO 개발 규정

## 목표 및 기술 스택

- 일반 Windows 사용자를 위한 한국어 음향 관리 프로그램을 개발한다. 사용성·안정성·유지보수 편의성을 개선하고 불필요한 기능과 설정은 UI에서 줄인다.
- Equalizer APO 1.4.2 공식 소스와 이력을 보존한다. 기존 C++17 DSP, 성능, APO 설정 파일 및 VST 호환성을 유지하며, 사용자 승인 없이 DSP 알고리즘을 수정하거나 제거하지 않는다.
- Windows x64와 VS 2022, MSVC v143, Windows SDK 10.0을 사용한다. UI는 C++·Qt 6.7.2 Widgets, Manager는 C++·Win32 API를 사용한다. 기존 NSIS를 사용하며 일반 배포는 x64로 제한한다.

## 코드 및 외부 구현

- 기존 구현을 먼저 분석하고 재사용한다. 근본 원인을 해결하고, 불필요한 의존성·연산·파일 접근·메모리·네트워크 사용을 줄인다. 사용자 요청 밖의 기능 변경을 피하고, 기술 스택·주요 아키텍처·개발 환경을 크게 바꾸기 전에는 근거와 승인을 확보한다.
- 외부 구현은 필요한 부분만 참고한다. 빌드·의존성 관리는 [EqualizerAPO-XT](https://github.com/115dkk/EqualizerAPO-XT)를 우선 참고한다. 기능별 후보는 [Equinox](https://github.com/visiuun/equinox), [AutoAPO Studio](https://github.com/NiceNeisan/autoapo-studio), [Fletcher](https://github.com/andrewsalinas09/Fletcher), [Neon Equalizer](https://github.com/IJustItay/Neon-Equalizer), [EQ Switch](https://github.com/matejarh/EQ-Switch), [AQUA](https://github.com/h39s/AQUA)다.
- 기존 GPL과 저작권 표시를 보존하고 외부 라이브러리·플러그인의 라이선스와 호환성을 각각 확인한다. 접근할 수 없는 구현은 추측하지 않는다.

## Manager 및 UI

- 진입점 personalAPO.exe는 Qt 미사용 Win32 Manager이며, 편집기는 별도 PersonalApoUI.exe로 실행한다. 편집기 종료 후 장치 감지와 트레이만 유지한다. DSP 및 관리자 도구는 독립적으로 유지한다. Manager는 유휴 상태에서 이벤트를 기다리며 로그인 실행, 트레이, 장치 연결·해제·변경 및 절전 복귀 감지와 APO 등록·설정 상태 확인을 담당한다. 상시 캡처·FFT·그래프 계산·UI 렌더링·인터넷 통신을 수행하지 않는다.
- 상태 확인과 복구는 필요한 경우로 제한한다. 관리자 권한 작업은 일반 Manager와 분리하는 방향을 우선 검토한다. 서비스 재시작 등 사용자 환경 변경에 안전장치를 마련하고, 실패를 알리며 재시도 횟수를 제한한다.
- UI가 편집, 분석·그래프, 프리셋·VST·백업 및 수동 진단을 담당한다. UI 종료 시 리소스를 해제하고 이미 적용된 음향 효과는 유지한다.

## 노드 편집과 실설정 적용

- 원본 위젯과 직렬화를 우선 재사용하고 연결부를 독립 모듈로 둔다. 원본 Editor 빌드와 저작권 표시를 유지하며 위젯을 표시하는 것만으로 초안을 다시 쓰지 않는다.
- 그래픽 편집과 직접 수치 입력을 연동한다. 엔진 범위와 정밀도를 보존하고 조작 범위나 축 변경으로 값을 자르지 않는다. 표현하기 어려운 명령과 표현식은 원문과 텍스트 편집을 지원한다.
- 노드 추가·삭제·복제·복사·이름 변경·활성화·접기·순서 변경 및 실행 취소·다시 실행을 유지한다. 그래프는 펼친 노드에서만 계산·표시하며 음향 신호를 상시 분석하지 않는다.
- 장치 범위와 명령 형식을 검증한다. 명시적으로 켠 장치만 연속 편집을 병합해 자동 적용한다. 지원하지 않는 원본 명령과 외부 변경을 보존하며 파일 교체와 DSP 동작은 따로 검증한다.

## 검증 방식

GPT가 지시를 정리하고 Codex가 코드와 정적 검토 결과를 전달한다. 사용자가 Windows 실기에서 확인한 결과를 다음 분석과 수정에 반영한다.

- Codex는 구현과 가벼운 문법·참조·의존성 검토를 담당한다. 전체 빌드, 반복 빌드, 대규모 회귀 테스트와 성능 측정은 사용자 Windows 실기 단계에서 수행한다.
- 별도 테스트 환경이나 의존성을 설치하지 않는다. 고비용 검증이 필요하면 이유를 설명하고, 관측하지 못한 결과는 미검증으로 구분한다.

## 빌드·검증 및 보고

- 본격적인 변경 전에 원본 빌드 환경을 확보하고 변경 범위에 맞춰 테스트한다. Linux 결과와 Windows 빌드·실기 검증을 구분한다. Benchmark는 개발 검증용으로 보존하고 일반 배포에서 제외한다.
- 기본 병합 경로는 작업 브랜치의 PR을 통한 `main` 병합이다. 사용자가 읽기 전용, 병합 보류 또는 다른 방식을 지정하면 그 지시와 저장소의 필수 검사를 따른다.
- 변경 경로와 핵심 변경, 검증 결과 및 미해결 항목, 주요 판단의 근거를 한국어로 보고한다. PR을 사용한 경우 PR 링크와 병합 커밋을 포함한다.

UI 안내는 한국어로 작성하며 Equalizer APO의 필터·DSP·플러그인 명칭과 Windows 장치명은 원문을 우선한다. 신규 내부 진단·로그·주석은 영어를 기본으로 한다.

## AI navigation and validation

1. Read AGENTS.md.
2. Find the task and entry points in MODULE_MAP.md.
3. Read the relevant sections of ARCHITECTURE.md.
4. Inspect the target module and its direct dependencies.
5. Expand the search only when ownership, compatibility, or the build requires it.

Keep state with the component that owns its lifetime. Prefer narrow interfaces and reuse the direct dependencies listed in the module map. Preserve idle behavior, audio correctness, data durability, and the existing privilege boundaries. Update the map and architecture when a relevant boundary, public entry point, or persistence contract changes.

Match validation to risk. Use focused syntax, build, and regression checks for refactoring; add failure-path and lifecycle verification when changing transactions or process boundaries. Record implementation and Windows validation separately. Do not infer runtime performance from file size or structural changes.
