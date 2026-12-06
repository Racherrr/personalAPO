# personalAPO 개발 절차

프로젝트 작업 규정, 구현 위치 및 검증 상태는 각각 [AGENTS.md](AGENTS.md), [MODULE_MAP.md](MODULE_MAP.md), [ROADMAP.md](ROADMAP.md)에 정리한다.

## EQ 비교 작업 공간

장치 편집기에서 **EQ 비교**를 연다. 두 탭에서 시작하며 최대 16개까지 비교할 수 있다. 선택한 탭의 필터를 표 또는 그래프 핸들에서 편집한다. 보조 창은 각각 다시 열 수 있고 이미 입력한 내용과 탭의 작업 사본은 세션 안에서 유지된다. 프리셋 관리의 **저장**과 **다른 이름으로 저장**은 기존 TXT 저장 방식을 사용한다. 비교 탭을 제거해도 저장한 프리셋은 유지된다.

안전하게 표현할 수 있는 범위는 Preamp 한 개와 원본 BiQuad Filter 명령이다. Device, Stage, Channel, Include, VST, Graphic EQ 등은 일반 편집기에서 관리한다. 자동 보정은 20 Hz–20 kHz 공통 표본으로 추정한 임시 표시값이다. 응답과 최대값은 48 kHz 가정으로 계산한다. 최종 적용의 클리핑 경고는 임시 보정을 제외한 응답을 사용한다. 실제 소리의 피크나 왜곡 여부는 신호와 장치에 따라 달라진다.

Fletcher의 그래프 중심 화면과 CAGEq의 비교 흐름을 참고했다. 구현은 personalAPO와 원본 Equalizer APO의 기존 구성 요소를 재사용한다. [Fletcher](https://github.com/andrewsalinas09/Fletcher) · [CAGEq](https://github.com/michaelapel-80/CAGEq)

### Windows 빌드 및 실행

트레이에서 기존 앱을 완전히 종료하고 저장소 루트의 일반 x64 PowerShell에서 실행한다. UI 대상은 기존 스테이징 경로에 Manager와 편집기를 함께 배치한다. 기존 APO DLL과 보호 도구를 재사용한다.

```powershell
$ErrorActionPreference = 'Stop'
git pull --ff-only origin main
if ($LASTEXITCODE) { throw 'Git update failed' }
.\scripts\windows\Build-OriginalX64.ps1 -Target UI
Start-Process .\x64\Release\personalAPO-app\personalAPO.exe
```

### Windows 검증 대기

1. 2560×1440 및 작은 창과 고DPI에서 기본 Light/Dark 테마, 두 개와 세 개 이상 곡선의 표시, 색상, 핸들, 네 보조 창의 이동·크기 조절·재열기를 확인한다.
2. 표 수치 편집, 드래그와 다중 선택, 실행 취소·다시 실행, 탭 간 복사·붙여넣기, APO TXT 왕복을 확인한다. 숫자 또는 텍스트 입력 중에는 편집기 자체 단축키가 우선해야 한다.
3. 알려진 활성 APO의 관리 중인 독립 EQ 장치에서만 최종 적용을 시험한다. 경고 취소, 장치 해제·전환, 일반 편집기 변경, 외부 설정 변경 시 기록이 유지되는지 확인한다. 정상 적용은 대상 장치 EQ와 다른 장치 설정을 각각 비교하고 실제 음향을 확인한다.
4. 임시 청음과 Dry는 현재 비활성이다. 기존 최종 적용 경로에는 임시 구성의 중단 복구를 보장하는 영속 저널이 없다. 기존 구성·전원·Endpoint ID를 묶는 청음 기록과 충돌·프로세스 종료 복원 시험이 필요하다.
5. 실시간 스펙트럼 및 레벨은 비활성이다. on-demand WASAPI loopback이 비교 대상 장치와 처리 지점을 올바르게 측정하는지 확인한 뒤 연결한다.

주파수 자동 정렬, 밴드 Solo, 음악 재생·타임라인, Auto EQ Match, Dynamic EQ, 블라인드 ABX, 앱별 DSP와 복구 시스템 변경은 이번 범위에서 제외한다.
