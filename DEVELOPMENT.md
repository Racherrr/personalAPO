# personalAPO 개발 절차

프로젝트 작업 규정, 구현 위치 및 검증 상태는 각각 [AGENTS.md](AGENTS.md), [MODULE_MAP.md](MODULE_MAP.md), [ROADMAP.md](ROADMAP.md)에 정리한다.

## EQ 비교 작업 공간

장치 편집기에서 **EQ 비교**를 연다. 저장된 장치 EQ를 불러오며, EQ 전원이 꺼져 있거나 저장한 EQ가 없으면 **원본 오디오** 탭을 먼저 선택한다. 이 탭의 선택은 청음이나 장치 전원을 바꾸지 않는다. 최대 16개의 편집 탭과 독립 보조 창 네 개를 사용할 수 있다. 프리셋 관리의 **저장**과 **다른 이름으로 저장**은 기존 TXT 저장 방식을 사용한다. 비교 탭 제거는 저장 파일에 영향을 주지 않는다.

비교에서 편집할 수 있는 범위는 Preamp 한 개와 원본 BiQuad Filter 명령이다. Device, Stage, Channel, Include, VST, Graphic EQ 등은 일반 편집기에서 관리한다. 최종 적용은 확인된 활성 관리 장치의 선택한 프리셋에 한정한다. 유효 Preamp가 정확히 0 dB이면 비교 범위에서만 저장·적용 명령을 생략한다.

EQ 그래프는 20 Hz–20 kHz를 표시하며 기본 범위는 ±6 dB다. 핸들은 필터 자체의 Frequency와 Gain을 표시하고, 응답선은 활성 필터와 Preamp의 결과를 표시한다. 비교 Gain은 기본 응답과 최종 적용에서 분리한다. 장치의 출력 믹스 샘플레이트를 실제로 읽으면 그 값을 사용하고, 측정이 없으면 48 kHz를 가정한다. 표시 가능한 응답의 상한은 Nyquist 주파수 아래로 제한한다.

**비교 설정**에서 실시간·평균 스펙트럼(4096 또는 8192 FFT)과 출력 레벨 미터를 켤 수 있다. 선택한 출력 장치의 WASAPI 루프백을 사용한다. 스테레오의 스펙트럼은 두 채널의 전력을 합산 평균하며, 그 외 배치는 첫 번째 채널을 표시한다. 미터는 스테레오 L/R 또는 전체 채널의 최대값을 표시한다. 측정값은 sample peak이며, 입력 EQ의 이론 Gain이나 실제 클리핑 표시와는 구분된다. 같은 장치의 다른 앱 소리가 섞일 수 있으며 APO 전후의 정확한 측정 지점은 Windows 실기로 확인해야 한다. 끄거나 비교 창을 닫으면 캡처와 분석을 중지한다.

Fletcher의 그래프 중심 화면과 CAGEq의 비교 흐름을 참고했다. 구현은 personalAPO와 원본 Equalizer APO의 기존 구성 요소를 재사용한다. [Fletcher](https://github.com/andrewsalinas09/Fletcher) · [CAGEq](https://github.com/michaelapel-80/CAGEq)

### Windows 빌드 및 실행

트레이에서 기존 앱을 완전히 종료하고 저장소 루트의 일반 x64 PowerShell에서 실행한다. UI 대상은 기존 스테이징 경로에 Manager와 편집기를 함께 배치한다. 기존 APO DLL과 보호 도구를 재사용한다.

```powershell
# 실행 정책이 스크립트를 막는 경우 현재 프로세스에만 적용
# Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
$ErrorActionPreference = 'Stop'
git pull --ff-only origin main
if ($LASTEXITCODE) { throw 'Git update failed' }
.\scripts\windows\Build-OriginalX64.ps1 -Target UI
Start-Process .\x64\Release\personalAPO-app\personalAPO.exe
```

### Windows 검증 대기

1. 2560×1440과 고DPI에서 일반 창 위치·크기와 제목 표시줄 드래그, 가장자리 크기 조절, 그래프 분할선, 테마와 네 보조 창을 확인한다.
2. EQ를 켠 장치와 끈 장치에서 비교 창을 각각 연다. 원본 탭에서도 저장된 EQ를 편집 탭에서 확인한다. 다이얼 드래그·휠·Shift 정밀 조절, 숫자 입력, 다중 선택, 드래그 정렬, 실행 취소 및 탭 간 복사를 시험한다. 활성 필터 수·Q·Preamp가 바뀌어도 핸들의 파라미터 좌표가 유지되고, 드래그 중 세로 축이 움직이지 않는지 확인한다.
3. 선택한 출력으로 낮은 레벨의 일정한 사인파를 재생한다. 샘플레이트와 스펙트럼 피크 주파수, 좌우 신호의 크기를 비교한다. 무음·재생 중단·장치 분리·믹스 형식 변경 상태를 확인한다. 같은 재생 조건에서 작업 관리자의 `PersonalApoUI.exe` CPU와 메모리를 분석 꺼짐/켜짐 각각 60초 동안 기록한다. 비교 창을 닫고 캡처가 중지되며 자원이 줄어드는지 확인한다.
4. 활성 관리 장치의 순수 EQ에 대해 최종 적용, 경고 취소, EQ 외부 변경 거부 및 다른 장치 보존을 확인한다. 임시 청음은 비활성이므로 소리를 바꿔 듣거나 원복하는 절차는 이번 빌드에 없다. 후속 작업에는 영속 청음 저널과 중단·외부 변경 복원 시험이 필요하다.

주파수 자동 정렬, 밴드 Solo, 음악 재생·타임라인, Auto EQ Match, Dynamic EQ, 블라인드 ABX, 앱별 DSP와 복구 시스템 변경은 이번 범위에서 제외한다.
