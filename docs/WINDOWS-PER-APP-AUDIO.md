# Windows 앱별 독립 음향 처리 기술 검토

목표는 같은 장치를 동시에 쓰는 두 앱에 서로 다른 프리셋을 적용하는 것이다. 등록되지 않은 앱은 장치 기본 프리셋을 사용한다. 등록된 앱에는 앱 프리셋 하나를 적용하며 장치 기본 프리셋을 이중 적용하지 않는다. 입력과 출력 모두 검증 대상이다.

## 앱 감지와 영구 식별

장치 활성화 시 Manager의 Core Audio 장치 정보에서 `IAudioSessionManager2` 활성화를 검토한다. 최초 세션 열거와 `IAudioSessionNotification` 등록을 조합해야 기존 세션과 나중에 생성된 세션을 모두 확인할 수 있다. Microsoft 문서에 따라 MTA 작업 스레드의 등록, 열거자 초기화, 콜백으로 받은 세션 수명 관리 및 `IAudioSessionEvents` 연결 해제를 실험한다. 이벤트에서는 새 세션 처리만 큐에 올리고 PID 조회와 경로 해석은 해당 워커에서 수행한다. 등록 후보는 시스템 사운드 세션을 제외하고 세션이 실제 사용 중인 장치와 함께 표시한다. [세션 알림 등록](https://learn.microsoft.com/windows/win32/api/audiopolicy/nf-audiopolicy-iaudiosessionmanager2-registersessionnotification) · [세션 목록과 알림 수명](https://learn.microsoft.com/windows/win32/api/audiopolicy/nf-audiopolicy-iaudiosessionmanager2-getsessionenumerator)

`IAudioSessionControl2::GetProcessId`의 PID는 실행 중 식별에만 사용한다. 해당 API는 여러 프로세스가 세션을 공유할 때 초기 프로세스 ID와 별도 성공 상태를 돌려줄 수 있다. Win32의 정규화된 실행 파일 경로, 패키지 앱의 패키지 패밀리 및 앱 식별자, 여러 브라우저 프로세스가 한 앱에 속하는 기준을 검증하고, 확인이 어려운 세션은 자동 결합하지 않는다. 사용자가 등록한 프로그램과 프리셋만 영구 저장한다. 현재 GUI는 실행 파일 경로를 직접 골라 만드는 초안이다. [GetProcessId](https://learn.microsoft.com/windows/win32/api/audiopolicy/nf-audiopolicy-iaudiosessioncontrol2-getprocessid)

## SFX 및 기존 APO의 범위

| 인터페이스 또는 지점 | 확인 결과 |
| --- | --- |
| SFX | 스트림마다 인스턴스가 있다. 출력은 믹스 이전, 입력은 분기 이후에 있어 스트림 단위 독립 처리가 가능한 위치다. |
| MFX | 동일 처리 모드의 스트림을 함께 다룬다. 앱별 프리셋의 독립 적용 지점으로 쓰기 어렵다. |
| EFX | 전체 엔드포인트 범위다. 앱마다 서로 다른 구성으로 분리하는 지점으로는 적합하지 않다. |
| APO 초기화 | SDK의 `APOInitSystemEffects`, `APOInitSystemEffects2`, `APOInitSystemEffects3`에는 앱 PID나 세션 식별자가 직접 포함되지 않는다. 최신 구조의 서비스 공급자가 지원하는 기능도 추가 확인이 필요하다. |
| 원본 엔진 | `EqualizerAPO/EqualizerAPO.cpp`의 `EqualizerAPO::Initialize()`는 기존 초기화 구조의 크기를 검사하며 장치 GUID를 읽는다. `FilterEngine::initialize()`는 장치와 기본 설정 경로를 사용한다. 이 경로에는 세션을 APO 인스턴스에 연결하는 로직이 없다. |

세션 PID를 얻는 것만으로 SFX와 정확히 연결할 수 있다는 근거는 없다. 여러 앱이 같은 포맷과 처리 모드를 사용할 수 있으므로 시각·생성 순서·포맷의 추정 매칭으로 프리셋을 적용하지 않는다. SDK 구조와 확장 서비스에서 안정된 식별자 전달 경로를 찾고 실제 다중 스트림으로 검증하는 것이 선행 조건이다. SFX는 RAW 스트림에 적용되지 않는 제약이 있으며, Exclusive 모드는 공유 모드와 같은 처리 경로를 보장할 수 없으므로 Windows·장치·드라이버 조합별로 확인해야 한다. 제조사 APO의 보존 및 순서 역시 별도로 검증한다. [APO 아키텍처](https://learn.microsoft.com/windows-hardware/drivers/audio/audio-processing-object-architecture) · [SDK 초기화 구조](https://github.com/microsoft/win32metadata/blob/main/generation/WinSDK/RecompiledIdlHeaders/um/audioenginebaseapo.h) · [확장 초기화 구조](https://github.com/microsoft/win32metadata/blob/main/generation/WinSDK/RecompiledIdlHeaders/um/audioengineextensionapo.h)

SFX 인스턴스 식별이 확인되면 기존 `FilterEngine`을 스트림별로 재사용할 수 있는지 측정한다. 프로필 준비와 교체는 실시간 스레드 밖에서 수행한다. 실시간 처리 함수에는 IPC 대기, 파일 접근, 프로세스 열거를 넣지 않는다. VST와 컨볼루션 인스턴스가 늘면 메모리 및 CPU도 늘 수 있다.

## 대안과 검증 계획

- 앱을 별도 실제 출력에 라우팅하면 엔드포인트별 프로필을 쓸 수 있으나, 동일한 물리 출력의 동시 앱 분리를 일반적으로 해결하지 못한다.
- 앱을 다른 가상 엔드포인트로 라우팅하고 처리 후 동일 물리 장치로 합치는 방법은 스트림 분리를 명시적으로 제어할 수 있다. 드라이버 서명·설치, 캡처 라우팅, 추가 버퍼·지연·클록 동기화 및 호환성 비용이 있다. 드라이버 설치, 후킹 또는 비공식 변경에는 사용자 승인이 선행된다.
- 실험은 동일 장치의 두 테스트 앱과 서로 다른 톤을 사용한다. 출력·입력 각각에서 동시 처리, 앱당 복수 스트림, 재시작으로 PID가 바뀌는 경우, 기본 프리셋 전환, 제조사 APO, RAW·Exclusive, UI 종료 후 유지 여부를 확인한다. 신뢰 가능한 매칭과 앱별 출력 분리가 확인되기 전에는 실제 적용 기능을 켜지 않는다.

Manager 유휴 CPU 0.1% 미만과 세션 감지 추가 전용 메모리 5 MB 이내는 목표값이다. 이전 Manager의 한 코어 기준 60초 결과 및 [원본 DSP 기준선](WINDOWS-DSP-BASELINE-20261129.md)과 비교하고, 세션 수를 늘려 자원 사용, 처리 시간, 지연 및 정확도를 재측정한다. 현재 단계에서는 Windows 세션 감지, 스트림 귀속, 실제 DSP 분리 및 성능 목표를 실측하지 않았다.


### Phase 4-2 추가 확인

Win32 SDK의 `audioengineextensionapo.h`에서 APO 확장 서비스 및 알림 인터페이스를 검토했다. 실시간 작업 큐와 로깅 서비스, APO 알림 등록 인터페이스에는 SFX 호출을 특정 앱 세션에 연결하는 메서드가 직접 정의되어 있지 않다. 이 확인의 범위는 공개 헤더이며, Windows에서 실제 지원되는 서비스와 스트림 귀속 가능성은 추가 검증 대상으로 유지한다. [SDK 확장 인터페이스](https://github.com/microsoft/win32metadata/blob/main/generation/WinSDK/RecompiledIdlHeaders/um/audioengineextensionapo.h)


### Phase 4-3 적용 경계

장치 설정의 라이브 변환은 Endpoint GUID별 전체 프리셋에만 적용한다. 앱 매핑과 앱이 재실행되는 시점은 이 변환의 입력이 아니다. 오디오 세션을 SFX 인스턴스에 안정적으로 연결할 수 있는 공식 방법과 실제 동시 재생·녹음 결과는 아직 확보하지 못했다. 세션 이벤트 감지 및 자원 사용량 측정도 미완료다.

통합 UI의 프로그램 선택기는 Toolhelp 프로세스 스냅샷과 이미지 경로를 등록 후보에 사용한다. 이 정보는 현재 프로세스 목록이며 오디오 세션이나 SFX에 대한 소유권 식별자가 아니다. 등록된 프로그램의 프리셋을 라이브 설정으로 변환하는 경로는 활성화하지 않았다.
