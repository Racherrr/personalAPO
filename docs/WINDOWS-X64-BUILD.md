# Windows x64 빌드

Equalizer APO 1.4.2 Release x64 빌드를 준비한다. 저장소 루트에서 64비트 Windows PowerShell 5.1 또는 PowerShell 7을 사용한다.

## 설치 계획, 승인 및 빌드

1. 기존 Windows SDK **10.0.26100.0**을 재사용한다. 다른 SDK 10.0 버전을 사용하려면 설치·점검·빌드 명령에 같은 -SdkVersion 값을 지정한다. Git for Windows는 고정 커밋을 받아올 때 필요하다.
2. 먼저 설치 계획을 확인한다. 계획 모드에서는 의존성을 탐지하고 작업 목록만 표시한다. Benchmark가 필요하면 두 설치 명령에 -IncludeBenchmark를, 원본 NSIS 패키징까지 필요하면 -IncludeInstaller를 추가한다. -IncludeInstaller는 Benchmark를 포함한다.

   ~~~powershell
   .\scripts\windows\Install-BuildDependencies.ps1 -WhatIf
   .\scripts\windows\Install-BuildDependencies.ps1 -Approved
   ~~~

   -Approved와 확인 프롬프트에 동의하면 설치가 시작된다. VS 2022 Build Tools가 필요할 때 Windows UAC 승인도 필요하다. 자동 재부팅은 하지 않는다. VS 설치가 재부팅 필요 코드 3010 또는 1641을 반환하면 스크립트는 부팅 시각을 기록하고 3010으로 종료한다. Windows를 재시작한 뒤 같은 승인 명령을 다시 실행한다. 재개 시 현재 설치 상태를 다시 탐지하고 완성된 항목을 재사용한다.

3. 설치 마지막에 환경 점검이 실행된다. 별도로 점검할 때는 아래 첫 명령을 사용한다. 설치 프로그램이나 Benchmark를 점검하려면 -Target Installer 또는 -Target Benchmark를 지정한다.

   ~~~powershell
   .\scripts\windows\Test-BuildEnvironment.ps1 -SdkVersion 10.0.26100.0
   .\scripts\windows\Build-OriginalX64.ps1 -SdkVersion 10.0.26100.0
   .\scripts\windows\Build-OriginalX64.ps1 -Target Benchmark -SdkVersion 10.0.26100.0
   .\scripts\windows\Build-OriginalX64.ps1 -Target Installer -SdkVersion 10.0.26100.0
   ~~~

   기본 빌드는 APO DLL, DeviceSelector, VoicemeeterClient, UpdateChecker와 Editor를 만든다. Benchmark는 Common과 Benchmark만 빌드한다. Installer는 원본 Setup64.nsi로 **개발 검증용** 설치 파일을 생성한다. 원본 패키지에는 Benchmark가 포함되고, 일반 배포에서는 개발 규정에 따라 제외한다.

MSBuild 산출물은 x64\Release, Editor는 build-Editor-Desktop_Qt_6_7_2_MSVC2022_64bit\release, 원본 설치 프로그램은 Setup\EqualizerAPO-x64-1.4.2.exe에 생성된다. 패키징은 설치 프로그램 파일을 생성하는 단계이며, APO 등록과 오디오 서비스 조작은 포함하지 않는다.

### Manager, RecoveryHelper 및 UI

Manager와 RecoveryHelper는 별도 MSBuild 프로젝트를 사용한다. UI는 Qt 6.7.2 x64와 jom을 사용해 qmake로 빌드하고 windeployqt로 런타임을 배치한다. 별도 Qt 경로가 필요하면 UI 점검과 빌드에 같은 `-QtRoot`를 전달한다.

~~~powershell
.\scripts\windows\Test-BuildEnvironment.ps1 -Target Manager -SdkVersion 10.0.26100.0
.\scripts\windows\Test-BuildEnvironment.ps1 -Target UI -SdkVersion 10.0.26100.0
.\scripts\windows\Build-OriginalX64.ps1 -Target Manager -SdkVersion 10.0.26100.0
.\scripts\windows\Build-OriginalX64.ps1 -Target UI -SdkVersion 10.0.26100.0
Start-Process .\x64\Release\personalAPO-app\personalAPO.exe
~~~

수동 복구 도우미가 필요한 격리 검증에서는 `Build-OriginalX64.ps1 -Target RecoveryHelper -SdkVersion 10.0.26100.0`도 실행한다. [Manager 검증](WINDOWS-MANAGER.md) · [UI 실장치 검증](WINDOWS-PERSONAL-UI.md#phase-4-4-원본-위젯과-장치-전원)

## 자동 준비 항목과 검증 방식

| 항목 | 준비 방식 및 출처 |
| --- | --- |
| VS 2022 Build Tools | 이미 충분한 VS 2022 설치가 있으면 재사용한다. 필요 시 Microsoft의 서명된 17.x 부트스트래퍼로 MSBuild, C++ Core Build Tools, MSVC v143 x64/x86, ATL을 추가한다. 기존 Build Tools는 필요한 구성 요소만 추가하며 Windows SDK 설치 옵션은 전달하지 않는다. 17.x 서비스 채널의 서명과 실행 파일 SHA-256을 로그에 남긴다. [Microsoft Build Tools](https://aka.ms/vs/17/release/vs_BuildTools.exe) |
| Qt 6.7.2 MSVC x64 | 6.7.2의 공식 x64 QtBase 패키지 이름은 win64_msvc2019_64다. 기존 조회는 win64_msvc2022_64만 찾았으므로 이 패키지를 선택할 수 없었다. 공식 6.7.2 아카이브 URL과 게시된 SHA-256을 고정하고, Windows tar.exe로 푼 뒤 qmake 버전과 아키텍처를 확인한다. personalAPO는 VS 2022의 v143으로 빌드하며 MSVC v142와 v143의 바이너리 호환성을 활용한다. [QtBase 파일 및 SHA-256](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_672/qt.qt6.672.win64_msvc2019_64/6.7.2-0-202406110335qtbase-Windows-Windows_10_22H2-MSVC2019-Windows-Windows_10_22H2-X86_64.7z.mirrorlist) · [Microsoft 바이너리 호환성](https://learn.microsoft.com/en-us/cpp/porting/binary-compat-2015-2017?view=msvc-170) |
| Qt Linguist 6.7.2 | 같은 키트의 Qt Tools 아카이브에서 lrelease.exe와 lupdate.exe를 준비한다. 누락된 QML DLL이 실행 파일의 의존성으로 확인될 때만 Qt Declarative를 받는다. 두 아카이브는 공식 SHA-256으로 확인한다. [Qt Tools](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_672/qt.qt6.672.win64_msvc2019_64/6.7.2-0-202406110335qttools-Windows-Windows_10_22H2-MSVC2019-Windows-Windows_10_22H2-X86_64.7z.mirrorlist) · [Qt Declarative](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_672/qt.qt6.672.win64_msvc2019_64/6.7.2-0-202406110335qtdeclarative-Windows-Windows_10_22H2-MSVC2019-Windows-Windows_10_22H2-X86_64.7z.mirrorlist) |
| Qt/MSBuild 3.3.1, jom 1.1.3 | 공식 ZIP의 URL과 게시된 SHA-256을 고정해 검증한 뒤 저장소 안에 푼다. [Qt/MSBuild 파일 및 SHA-256](https://download.qt.io/official_releases/vsaddin/3.3.1/qt-vsaddin-msbuild-3.3.1.zip.mirrorlist) · [jom 파일 및 SHA-256](https://download.qt.io/official_releases/jom/jom_1_1_3.zip.mirrorlist) |
| libsndfile 1.2.2 | 공식 소스의 고정 커밋에서 sndfile.h와 sndfile.hh를 받는다. [libsndfile](https://github.com/libsndfile/libsndfile/tree/72f6af15e8f85157bd622ed45b979025828b7001) |
| FFTW 3.3.10 헤더 | 공식 소스의 고정 커밋에서 단정밀도 API를 선언한 fftw3.h를 받는다. 번들 FFTW DLL의 내부 버전 문자열은 3.3.9-sse2-avx다. 아래 시험 링크로 사용하는 심볼을 확인한다. [FFTW](https://github.com/FFTW/fftw3/tree/7184fc796279cfa70e4ba62519ac2938054584e6) |
| muParserX 3.0.1 | upstream 커밋의 버전 정의를 확인하고, 샘플과 테스트를 제외한 파서 소스를 v143 x64 Release, C++17, Unicode, /MD로 빌드해 정적 muparserx.lib를 준비한다. 원본 소스의 문장 구분자 동작을 유지하기 위해 3.0.1을 사용한다. [muParserX](https://github.com/beltoforion/muparserx/tree/06b928eedaaf0306b8dc010573436d4e62fa4875) |
| TCLAP 1.2.4 | Benchmark 또는 Installer 선택 시만 준비한다. 공식 배포본을 이미 설치했으면 재사용하고, 자동 설치는 고정된 GitHub 미러 커밋을 검증한다. [공식 배포](https://sourceforge.net/projects/tclap/files/) · [미러 커밋](https://github.com/mirror/tclap/tree/c7cbdcbc4d56560f73efc387d1f8cef07912f893) |
| NSIS 3.10 | -IncludeInstaller에서만, 누락 시 공식 설치 파일을 내려받고 WinGet 공식 매니페스트에서 확인한 고정 SHA-256으로 검증한다. 관리자 승인 후 NSIS 3.10을 설치한다. [NSIS 공식 배포](https://nsis.sourceforge.io/Download) |

**DLL 호환성 확인.** libsndfile·FFTW import library는 새 DLL을 내려받거나 교체하지 않고, 체크인된 Setup/lib64의 sndfile.dll과 fftw3f.dll에서 생성한다. SHA-256, x64 머신 타입과 원본 프로그램이 쓰는 export를 확인한 뒤 MSVC로 헤더·import library를 시험 링크하고, 실행 파일의 import 이름과 심볼을 확인한다. 기존 .lib가 있으면 같은 시험을 통과해야 재사용한다. 검증 실패 시 해당 라이브러리를 교체하거나 경로를 확인한 후 다시 실행한다. 시험 실행 파일은 실행하지 않는다.

## 수동 설치와 오류 확인

- Windows SDK 또는 Git이 누락된 환경에서는 공식 설치 관리자로 먼저 준비한다. Windows에 기본 tar.exe가 없거나 공식 아카이브 서버에 접속할 수 없는 환경에서는 Qt SDK와 도구를 공식 배포처에서 설치한다. 출처 검증에 실패한 아카이브는 자동 설치를 중단한다. [Windows SDK](https://developer.microsoft.com/windows/downloads/windows-sdk/) · [Git for Windows](https://git-scm.com/download/win) · [Qt 설치 관리자](https://www.qt.io/download-qt-installer-oss)
- **Installer 전용 플러그인**은 NSISpcre, AccessControl, nsArray다. 고정값 사용과 수동 준비는 아래 NSIS 플러그인 절차를 따른다. 원본 Setup.nsi가 ANSI 모드를 사용하므로 DLL은 NSIS의 Plugins\x86-ansi에, NSISpcre.nsh와 nsArray.nsh는 Include에 배치한다. 이 플러그인들의 배포 버전과 체크섬은 원본에서 고정되어 있지 않다. [NSISpcre](https://nsis.sourceforge.io/NSISpcre_plug-in) · [AccessControl](https://nsis.sourceforge.io/AccessControl_plug-in) · [nsArray](https://nsis.sourceforge.io/Arrays_in_NSIS)
- 자동 준비 파일은 build-windows-deps에, 실행별 로그는 build-windows-logs에 남는다. 다운로드 실패 시 URL, HTTP 상태와 오류 상세가 기록된다. 중단 후 같은 -Approved 명령을 재실행하면 준비된 구성 요소와 SHA-256이 일치하는 캐시를 재사용한다. 원본이 지정하는 C:\Program Files 아래 의존성 경로도 검사한다. 빌드 스크립트는 선택한 헤더·라이브러리 위치를 빌드 프로세스에 전달한다. Qt 또는 도구를 다른 곳에 설치했다면 QT_ROOT, QtMsBuild, JOM_EXE, MAKENSIS_EXE를 설정할 수 있다. 점검과 빌드에는 -QtRoot 및 -QtMsBuild 인자도 사용할 수 있다.
- Windows용 PowerShell 실행 정책은 스크립트가 변경하지 않는다. 스크립트를 다운로드받아 실행이 차단된 경우 먼저 파일 출처를 확인한다. Build Tools 오류는 설치 로그와 Windows TEMP의 dd_setup 로그를 함께 확인한다. 같은 저장소에서 설치나 빌드를 동시에 실행하지 않는다.

## 라이선스와 참고 범위

Equalizer APO의 GPL 및 기존 저작권 표시를 보존한다. libsndfile은 LGPL-2.1-or-later, FFTW는 GPL-2.0-or-later 또는 상용 라이선스, 이 버전의 muParserX는 BSD-2-Clause, TCLAP은 MIT다. Qt는 모듈별 LGPLv3·GPL 및 상용 조건을 확인한다. Qt VS Tools는 GPL-3.0-only에 Qt GPL 예외를 적용하거나 상용 조건을 사용한다. jom은 LGPL 계열이며 실제 배포본의 COPYING을 확인한다. VS·SDK는 Microsoft 약관을, NSIS 본체와 플러그인은 각각의 배포 조건을 확인한다. [Qt 라이선스](https://doc.qt.io/qt-6/licensing.html) · [Qt VS Tools 소스](https://github.com/qt-labs/vstools/tree/v3.3.1) · [NSIS 라이선스](https://nsis.sourceforge.io/License)

EqualizerAPO-XT에서 의존성 취득과 빌드를 분리하고, Qt 저장소 메타데이터와 검증된 자산으로 설치하는 방식을 참고했다. aqtinstall의 패키지 이름과 아카이브 경로 구성 방식도 확인했다. 고정 버전 아카이브는 공식 SHA-256을 직접 고정할 수 있어 aqtinstall과 Python을 설치 의존성에 추가하지 않았다. [aqtinstall 아카이브 선택 구현](https://github.com/miurahr/aqtinstall/blob/4c759852b1108cc801d8e24979136b895b5155d4/aqt/archives.py) [XT 로컬 의존성 문서](https://github.com/115dkk/EqualizerAPO-XT/blob/a778520f324158857d173bb60ca8278815a2e3a9/docs/LocalDependencySetup.md)

## muParserX C++17 전환 및 재개

원본 개발 문서는 설정식의 세미콜론 동작을 보존하기 위해 muParserX 3.0.1을 요구한다. Common은 C++17로 빌드하므로, 이전 설치가 C++14로 정적 라이브러리를 만들었어도 Common 컴파일러가 3.0.1 헤더를 C++17에서 다시 읽을 때 제거된 std::binary_function에서 실패한다. XT에서도 파서만 별도로 빌드하고 Release /MD로 링크하는 절차를 확인했다. XT의 별도 소스 자산과 문자열 매크로는 이 3.0.1 준비 경로에 적용하지 않았다. [원본 개발 문서](../Wiki/Developer.txt) · [XT 의존성 빌드](https://github.com/115dkk/EqualizerAPO-XT/blob/a778520f324158857d173bb60ca8278815a2e3a9/.github/scripts/Provisioning.psm1)

MSVC의 _HAS_AUTO_PTR_ETC=1은 제거된 표준 라이브러리 기능을 다시 노출하지만, 라이브러리와 소비자 모두에서 같은 매크로를 유지해야 한다. 대신 고정 커밋의 suSortPred.h에서 비교자의 빈 기본 클래스만 제거하고 타입 별칭과 비교 연산을 유지한다. 새 헤더와 정적 라이브러리를 같은 작업에서 준비하고, C++17·Unicode·Release /MD로 헤더 포함, ParserX 링크 및 간단한 식 평가를 검증한 뒤 게시한다. 소비자도 C++17로 빌드한다.

설치 명령을 다시 실행하면 현재 v143 도구 집합에 맞는 새 레시피 경로가 없을 때만 muParserX를 빌드한다. 구버전 폴더와 다른 의존성은 보존한다. Qt 6.7.2 msvc2019_64 배포본은 v143의 이전 MSVC 바이너리 호환 범위에 해당한다. 실제 Qt 앱 링크는 Windows에서 확인해야 한다. [Microsoft 바이너리 호환성](https://learn.microsoft.com/en-us/cpp/porting/binary-compat-2015-2017?view=msvc-170)

## 콘솔 및 로그 인코딩

Windows PowerShell 5.1과 PowerShell 7은 네이티브 파이프에서 외부 출력 문자열을 변환하는 방식과 기본 파일 인코딩이 다르다. 이제 공통 실행 함수가 stdout과 stderr를 바이트로 동시에 수집해 각 명령 종료 시 콘솔과 UTF-8 로그에 기록하고 종료 코드를 보존한다. 두 스트림은 각자 순서를 유지한다.

cmd의 환경 변수 출력은 /u로 UTF-16LE를 사용한다. 그 외 출력은 유효한 UTF-8을 우선 읽고, 실패하면 MSBuild와 Windows PowerShell은 시스템 OEM 코드 페이지, cl·qmake·jom은 시스템 ANSI 코드 페이지를 사용한다. MSBuild·MSVC에는 자식 프로세스 범위의 영어 진단 언어를 요청해 혼합 인코딩 가능성을 줄인다. 도구가 모두 같은 인코딩을 사용한다고 가정하지 않으며 시스템 언어와 코드 페이지는 변경하지 않는다.

## Qt 번역 도구

QtBase만 설치하면 lrelease와 lupdate가 빠져 있다. DeviceSelector와 UpdateChecker는 프로젝트의 QtTranslation 설정으로 lrelease를 호출하고, 생성된 .qm을 RCC에 전달한다. Qt/MSBuild 3.3.1의 QtWorkPrepare는 QtTranslation을 Qt 리소스 작업보다 먼저 호출한다. DeviceSelector에서는 lrelease가 없어 이 단계가 건너뛰어졌고, 그 결과 RCC가 DeviceSelector_de.qm을 열지 못했다. MSB4181은 RCC 작업 실패에 따른 후속 오류다.

기존 Qt 6.7.2가 있는 저장소에서는 동일한 Install-BuildDependencies.ps1 -Approved 명령을 실행한다. QtBase는 재사용하며, 선택된 Qt 경로의 bin에서 두 도구를 찾아 -version의 종료 코드와 6.7.2 버전을 확인한다. 빠진 경우 Qt Tools에서 실행 파일을 준비하고, dumpbin으로 DLL 의존성을 확인한 뒤 기존 파일과 겹치지 않는 항목만 추가한다. 추가 전 임시 폴더와 설치 후 환경 점검에서 실행을 확인한다. 다른 버전의 파일과 충돌하는 경우 자동으로 덮어쓰지 않는다. 외부 Qt를 사용한다면 해당 Qt의 bin에 파일을 추가할 쓰기 권한이 필요하다.

Editor는 qmake 프로젝트이며 현재 Editor.qrc가 참조하는 .qm을 저장소에 포함하고 있다. 향후 번역 변경에는 같은 lupdate·lrelease를 사용할 수 있다. 현재 Editor, DeviceSelector 및 UpdateChecker 소스에서 QML·Qt Quick 모듈 링크 요구는 확인되지 않았다. Qt Declarative는 lupdate의 바이너리 의존성이 필요할 때만 사용한다. Common, EqualizerAPO.dll 및 Benchmark에는 Qt 번역 도구가 필요하지 않다. [Qt Linguist lrelease](https://doc.qt.io/qt-6/linguist-lrelease.html) · [Qt Linguist lupdate](https://doc.qt.io/qt-6/linguist-lupdate.html)

## Windows 원본 빌드 기준점

사용자 Windows PC에서 Equalizer APO 1.4.2 **Original / Release / x64** 빌드가 성공했다. 검증 기준 소스는 Phase 2-4 번역 도구 수정 커밋 26825868e0d25f51bd56c87a9aa0f0792513c3fe다. 보고된 실행은 기존 빌드 캐시를 일부 사용했다. MSBuild는 오류 0개, 경고 1개, 15.48초였다. Common, EqualizerAPO, DeviceSelector, VoicemeeterClient, UpdateChecker와 Editor(qmake·jom) 빌드, Qt Linguist 번역 파일 생성이 성공했고 모든 빌드 명령은 종료 코드 0을 반환했다. 경고는 VoicemeeterRemote.h의 C4819 인코딩 경고였다. [기준 소스 커밋](https://github.com/Racherrr/personalAPO/commit/26825868e0d25f51bd56c87a9aa0f0792513c3fe)

| 항목 | 빌드 기준 |
| --- | --- |
| MSVC | Visual Studio 2022 Build Tools, v143 14.44.35207 |
| Windows SDK | 10.0.26100.0 x64 |
| Qt | 6.7.2 msvc2019_64, Qt Linguist 6.7.2, Qt/MSBuild 3.3.1, jom 1.1.3 |
| 사운드·FFT | libsndfile 1.2.2, FFTW 3.3.10 헤더, 저장소에 포함된 x64 sndfile.dll·fftw3f.dll 기준 import library |
| 표현식 파서 | muParserX 3.0.1, C++17 호환 패치, x64 Release Unicode /MD |
| 추가 검증 도구 | Benchmark는 TCLAP 1.2.4. 개발 검증용 NSIS 패키징은 NSIS 3.10 및 원본 ANSI 플러그인 필요. 두 대상은 이번 성공 보고의 범위 밖이다. |

이전 DeviceSelector 실패의 원인이었던 lrelease 누락은 번역 파일 생성 성공으로 해소되었다. muParserX의 이전 C4267 경고는 이력으로 남기며 이번 성공 실행의 C4819 경고와 구분한다. 순정 DSP 수치 기준 측정은 후속 검증에서 완료했다. 깨끗한 빌드, PowerShell 5.1·7별 로그 검증, 원본 Benchmark 별도 실행, NSIS와 실제 장치 검증은 아직 실행 결과가 없다. [DSP 기준 측정 및 장치 검증 절차](WINDOWS-DSP-BASELINE.md)

## NSIS 플러그인 준비

Install-BuildDependencies.ps1 -Approved -IncludeInstaller는 기존 TCLAP과 NSIS를 재사용한다. 누락 시 고정된 TCLAP 1.2.4 커밋과 SHA-256이 고정된 NSIS 3.10 설치 파일을 준비한다. 이 단계에서는 Equalizer APO 설치 프로그램을 실행하지 않는다.

NSIS 3.10은 기존 SourceForge 주소를 먼저 시도하고, 실패하면 공식 Pilotfiber와 NetIX 미러를 순서대로 한 번씩 시도한다. 모든 주소에 같은 고정 SHA-256을 사용한다. HTTP 429나 Cloudflare 확인 페이지가 반환되면 URL, HTTP 상태와 짧은 원인만 출력한다. 같은 주소에 반복 요청하지 않는다. 캐시가 유효하면 다운로드를 생략한다. [NSIS 3.10 파일 및 공식 체크섬](https://sourceforge.net/projects/nsis/files/NSIS%203/3.10/nsis-3.10-setup.exe/download) · [SourceForge 미러 목록](https://sourceforge.net/p/forge/documentation/Mirrors/)

미러도 실패하면 공식 페이지를 브라우저에서 열어 3.10 설치 파일을 받은 뒤 아래 방법으로 지정한다. 명시한 파일의 SHA-256이 일치할 때만 캐시에 넣고 재사용한다. 파일이 틀리면 네트워크로 전환하지 않고 중단한다.

~~~powershell
.\scripts\windows\Install-BuildDependencies.ps1 -Approved -IncludeInstaller -NsisInstallerPath "$env:USERPROFILE\Downloads\nsis-3.10-setup.exe"
~~~


NSISpcre, AccessControl, nsArray의 공식 Wiki ZIP 주소는 확인했다. 현재 작업 환경에서 ZIP 다운로드가 HTTP 403으로 차단돼 실제 배포 바이트와 SHA-256을 독립 검증할 수 없었다. 기본 설치는 이 세 ZIP을 승인된 해시 없이 내려받아 사용하지 않는다. 신뢰할 수 있는 배포본의 버전, SHA-256, ANSI DLL의 ZIP 내부 경로를 확인할 수 있는 경우, 아래 구조의 로컬 JSON을 통해 동일한 설치 명령으로 준비할 수 있다. 다음 값은 형식 예시다.

~~~json
{
  "NSISpcre": {
    "version": "검증한 배포 버전",
    "sha256": "독립적으로 확인한 64자리 SHA-256",
    "dllEntry": "ZIP 내부의 x86 ANSI NSISpcre.dll 경로",
    "includeEntry": "ZIP 내부의 NSISpcre.nsh 경로",
    "archivePath": "선택 사항인 로컬 NSISpcre.zip 경로"
  }
}
~~~

AccessControl은 dllEntry만 지정한다. nsArray는 includeEntry에 nsArray.nsh의 실제 ZIP 경로를 지정한다. archivePath를 지정하면 해당 로컬 ZIP만 사용하며 상대 경로는 JSON 파일 위치를 기준으로 한다. 생략하면 공식 Wiki 주소에서 내려받는다. 두 경우 모두 신뢰할 수 있는 SHA-256이 필요하고, 캐시는 검증 후 재사용한다. 경로에 Unicode 또는 다른 아키텍처 표기가 있으면 거부하고 PE32 x86 DLL 헤더를 확인한다. ANSI ABI는 파일 헤더만으로 구분할 수 없으므로 배포자가 지정한 ANSI 변형을 선택해야 한다. 검증된 파일은 저장소의 무시 디렉터리에 추가하고, 환경 점검과 NSIS 컴파일러가 이 위치를 사용한다. 기존 파일과 충돌하면 중단한다.

~~~powershell
.\scripts\windows\Install-BuildDependencies.ps1 -Approved -IncludeInstaller -NsisPluginPins '.\local-nsis-pins.json'
.\scripts\windows\Test-BuildEnvironment.ps1 -Target Installer
.\scripts\windows\Build-OriginalX64.ps1 -Target Installer
~~~

독립적으로 확인한 해시가 없다면 배포자의 공식 ZIP에서 ANSI 변형을 확인해 NSIS의 Plugins\x86-ansi에 넣고, NSISpcre.nsh와 nsArray.nsh는 Include에 수동 배치한다. 이 경우 설치 옵션에서 -NsisPluginPins를 생략한다. [NSISpcre](https://nsis.sourceforge.io/NSISpcre_plug-in) · [AccessControl](https://nsis.sourceforge.io/AccessControl_plug-in) · [nsArray](https://nsis.sourceforge.io/Arrays_in_NSIS)

Windows에서 TCLAP 1.2.4 설치·탐지 및 기존 의존성 재사용·시험 링크를 확인했다. NSIS 최초 다운로드는 HTTP 429로 중단됐다. 후속 Windows 확인에서 NSIS 3.10 공식 로컬 설치 파일의 고정 SHA-256 검증과 설치가 성공했고, Original 및 Benchmark 환경 검사를 통과했다. 미러 다운로드 경로는 미검증이다. ANSI 플러그인 3종 준비와 패키징 검증은 Phase 6으로 이관한다.

Phase 3-1의 별도 Manager 빌드와 실행 절차는 [백그라운드 관리자 설계 및 검증](WINDOWS-MANAGER.md)을 참조한다.

일반 앱 시작, 구버전 정리 및 패키징은 [통합 앱 절차](WINDOWS-INTEGRATED-APP.md)를 따른다.
