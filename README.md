# personalAPO

Windows x64용 시스템 EQ 편집기입니다. Equalizer APO 기반의 오디오 엔진과 편집기, 트레이 관리자를 한 설치 파일로 제공합니다.

[**Windows x64 설치 파일 다운로드 · 1.0.0 RC1**](https://github.com/Racherrr/personalAPO/releases/download/v1.0.0-rc1/personalAPO-Setup-1.0.0-rc1-x64.exe) · [릴리스 정보](https://github.com/Racherrr/personalAPO/releases/tag/v1.0.0-rc1)

> 사전 릴리스입니다. 설치 파일에 디지털 서명이 없으며 새 PC에서의 실제 장치 등록과 제거 후 복원은 추가 검증이 필요합니다. 비공개 저장소에서는 접근 권한이 있는 계정으로 로그인해야 다운로드할 수 있습니다.

## 주요 기능

- 출력 장치별 프리셋과 순환 순서 설정, 사용자 지정 단축키와 전환 오버레이
- 스튜디오에서 EQ 그래프 비교, 텍스트 필터 가져오기와 실시간 편집
- 편집기를 닫아도 트레이에서 EQ 제어
- 장치 관리, 수동 복구와 선택형 부팅 복구

## 설치와 첫 실행

1. 프리셋을 백업하고 편집 작업을 저장합니다. 실행 중인 personalAPO는 트레이 메뉴에서 종료합니다.
2. 위 설치 파일을 실행하고 관리자 권한 요청과 설치 안내를 확인합니다. 기존 Equalizer APO와는 병행 설치할 수 없습니다.
3. Windows 시작 메뉴에서 **personalAPO**를 검색해 실행합니다. 기존에 자동 시작을 사용했다면 설치본을 한 번 실행해 경로를 갱신합니다.
4. 처음 사용하는 경우 **장치 관리**에서 사용할 장치를 등록합니다. 적용 중 오디오가 잠시 끊길 수 있습니다.
5. **단축키**에서 사용할 프리셋을 체크하고 순서와 키를 지정합니다.

기존 personalAPO 엔진은 검증 후 재사용합니다. 새 엔진을 설치할 때는 Windows 오디오 보호 설정(`DisableProtectedAudioDG`)이 변경됩니다. 부팅 자동 복구는 별도 승인이 필요합니다. 외부 VST 플러그인은 포함되지 않습니다.

## 제거

트레이에서 앱을 종료한 뒤 **Windows 설정 → 앱 → 설치된 앱 → personalAPO → 제거**를 선택합니다. 설치 전부터 있던 엔진과 프리셋은 유지합니다. 이번 설치에서 추가한 엔진은 승인 후 장치 등록을 해제하고 기존 오디오 보호 설정을 복원합니다. 잠긴 파일이나 확인할 수 없는 장치가 있으면 상태를 점검한 후 다시 시도하세요.

## 파일 확인

다운로드 폴더에서 PowerShell로 다음 명령을 실행해 SHA-256을 비교할 수 있습니다.

```powershell
Get-FileHash .\personalAPO-Setup-1.0.0-rc1-x64.exe -Algorithm SHA256
```

`D3A8258E34A2C78D12A672A78C1B65834EFBC55180F0E500AC20D9D231772DDB`

## 개발 및 라이선스

[빌드 및 설치 패키지 제작](DEVELOPMENT.md) · [구조](ARCHITECTURE.md) · [장치 복구](docs/WINDOWS-RECOVERY.md) · [라이선스](License.txt)