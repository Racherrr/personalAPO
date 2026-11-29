# Windows x64 원본 빌드

Equalizer APO 1.4.2의 Release x64 빌드를 준비하는 절차다. 64비트 Windows PowerShell 5.1 또는 PowerShell 7에서 저장소 최상위 경로를 기준으로 실행한다.

## 실행 순서

1. 원본 프로그램 의존성을 점검한다. 누락 항목은 아래 표와 로그에 표시된 경로를 기준으로 준비한다. Visual Studio 또는 개발 도구 설치에 관리자 권한이 필요한 경우 사용자 확인 후 진행한다.

   ~~~powershell
   .\scripts\windows\Test-BuildEnvironment.ps1
   ~~~

2. Benchmark 또는 원본 설치 프로그램을 만드는 경우 TCLAP을 준비한다. 첫 명령은 계획만 표시한다. 설치에 동의하면 두 번째 명령을 실행하고 PowerShell 확인 프롬프트에 응답한다. Git for Windows가 필요하다. 이미 헤더가 있으면 다운로드를 생략한다.

   ~~~powershell
   .\scripts\windows\Install-BuildDependencies.ps1 -WhatIf
   .\scripts\windows\Install-BuildDependencies.ps1 -Approved
   ~~~

3. 원하는 빌드 대상을 실행한다. 대상별 의존성 점검은 빌드에서도 다시 수행한다.

   ~~~powershell
   .\scripts\windows\Build-OriginalX64.ps1
   .\scripts\windows\Build-OriginalX64.ps1 -Target Benchmark
   .\scripts\windows\Build-OriginalX64.ps1 -Target Installer
   ~~~

| 대상 | 빌드 결과 |
| --- | --- |
| Original (기본값) | Common, EqualizerAPO DLL, DeviceSelector, VoicemeeterClient, UpdateChecker를 MSBuild로 빌드한다. Editor는 qmake와 jom으로 별도 빌드한다. |
| Benchmark | Common 및 Benchmark만 빌드한다. Qt와 NSIS가 필요 없다. 이 빌드 명령은 Benchmark를 실행하지 않는다. |
| Installer | 원본 NSIS 스크립트의 입력을 모두 빌드하고 Setup64.nsi로 개발 검증용 원본 설치 프로그램을 생성한다. 원본 패키지에는 Benchmark가 들어 있다. 일반 배포 패키지에는 개발 규정에 따라 Benchmark를 제외한다. |

MSBuild 산출물은 x64\Release, Editor는 build-Editor-Desktop_Qt_6_7_2_MSVC2022_64bit\release, 원본 설치 프로그램은 Setup\EqualizerAPO-x64-1.4.2.exe에 생성된다. 빌드가 하는 일은 컴파일·링크·선택적 패키징까지다. 설치 프로그램 실행, APO 등록 및 오디오 서비스 조작은 별도 작업이다.

### 경로 지정과 로그

- 점검·빌드에 각각 -QtRoot, -QtMsBuild, -SdkVersion을 전달할 수 있다. 예를 들어 -QtRoot 'D:\Qt\6.7.2\msvc2022_64' -QtMsBuild 'D:\QtMsBuild' -SdkVersion '10.0.22621.0'을 사용한다. SDK 버전을 생략하면 필요한 파일이 있는 가장 최신 10.0 계열을 선택한다.
- Qt는 QT_ROOT, QTDIR, 원본 기본 경로 및 PATH의 qmake에서 찾는다. Qt/MSBuild는 QtMsBuild 환경 변수, LOCALAPPDATA\QtMsBuild 및 프로젝트 폴더에서 찾는다. jom과 makensis의 경로는 각각 JOM_EXE와 MAKENSIS_EXE로 지정할 수 있다. 기본 위치와 PATH도 검사한다.
- build-windows-logs 아래에 실행별 로그가 남는다. 누락 항목, 실행한 명령, 표준 출력과 오류를 확인할 수 있다. 점검에서 누락이 있거나 빌드 단계가 실패하면 종료 코드가 0이 아니다. 자동 설치 파일과 로그는 원본 .gitignore의 /build-* 규칙에 해당한다.
- 같은 산출물 디렉터리를 쓰는 빌드는 한 번에 하나씩 실행한다. Qt 또는 도구 집합을 바꾼 뒤에는 이전 빌드의 중간 산출물이 섞이지 않도록 확인한다.

## 의존성 및 공식 출처

실제 빌드 입력은 Common.vcxproj, 각 실행 파일의 .vcxproj, Editor/Editor.pro 및 Setup/Setup64.nsi를 기준으로 한다. 원본이 고정하지 않은 버전과 보관된 런타임 DLL에서 확인한 버전을 구분한다.

| 항목 | 준비 방식과 버전 | 라이선스 및 공식 출처 |
| --- | --- | --- |
| Visual Studio / MSVC | 수동. VS 2022 또는 VS 2022 Build Tools에서 Desktop development with C++ 및 MSVC v143 x64/x86 도구 설치. VS 설치 경로는 vswhere로 검색한다. | Microsoft 제품별 라이선스. [Visual Studio 다운로드](https://visualstudio.microsoft.com/downloads/) |
| Windows SDK | 수동. x64 Windows SDK 10.0 계열과 UCRT. 정확한 빌드 번호는 원본에서 미고정. APO 헤더와 audioeng.lib, AudioBaseProcessingObject.lib, audiomediatypecrt.lib, wmcodecdspuuid.lib가 필요하다. | Microsoft Windows SDK 라이선스. [Windows SDK 다운로드](https://developer.microsoft.com/windows/downloads/windows-sdk/) |
| Qt 및 Qt/MSBuild | 수동. Qt 6.7.2의 MSVC 2022 64-bit 키트, Core·Gui·Widgets·Network, Qt VS Tools의 Qt/MSBuild 파일. Qt 온라인 설치 관리자에서 필요한 키트를 선택한다. 배포본의 SVG DLL과 플랫폼·이미지·스타일·TLS 플러그인은 Setup/lib64에 들어 있다. Qt VS Tools 버전은 원본 미고정. | Qt 모듈별 LGPLv3·GPL 및 상용 조건을 확인한다. Qt VS Tools는 별도 라이선스다. [Qt 설치](https://www.qt.io/download-qt-installer-oss) · [Qt 라이선스](https://doc.qt.io/qt-6/licensing.html) · [Qt VS Tools](https://github.com/qt-labs/vstools) |
| jom | 수동. 원본 버전 미고정. Qt Creator 도구 또는 공식 아카이브에서 확보한다. | LGPL 계열. 사용한 버전의 COPYING 확인. [jom 프로젝트](https://wiki.qt.io/Jom) · [공식 아카이브](https://download.qt.io/official_releases/jom/) |
| libsndfile | 수동. 원본의 빌드 버전 미고정. 저장소의 x64 배포 DLL 버전은 **1.2.2**. C:\Program Files\libsndfile 아래 include\sndfile.h와 lib\sndfile.lib를 준비한다. import library의 DLL 이름이 배포본 sndfile.dll과 일치해야 한다. | LGPL-2.1-or-later. [공식 릴리스](https://github.com/libsndfile/libsndfile/releases) |
| FFTW | 수동. FFTW 3 단정밀도 x64. 원본 빌드 버전 미고정. 배포 DLL 내부 버전 문자열은 **3.3.9-sse2-avx**이며, 바이너리에 3.3.10 경로 문자열도 있어 소스 태그는 단정할 수 없다. C:\Program Files\fftw 아래 include\fftw3.h와 lib\fftw3f.lib를 준비한다. | GPL-2.0-or-later 또는 별도 상용 라이선스. [FFTW 공식 다운로드](https://www.fftw.org/download.html) · [Windows 안내](https://www.fftw.org/install/windows.html) |
| muParserX | 수동. **3.0.1** x64 Release. C:\Program Files\muparserx_v3_0_1 아래 parser의 전체 헤더와 lib64\muparserx.lib를 준비한다. 원본 개발 문서는 이후 버전에서 설정 표현식 기능이 빠졌다고 명시한다. MSVC v143으로 빌드하거나 동일 도구 집합 및 런타임과 호환되는 라이브러리를 사용한다. | 3.0.1 소스의 BSD 계열 라이선스 및 저작권 문구 확인. [원본 프로젝트](https://github.com/beltoforion/muparserx) · [Equalizer APO 개발 문서와 3.0.1 자산](https://sourceforge.net/p/equalizerapo/wiki/Developer%20documentation/) |
| TCLAP | 승인 후 자동 또는 수동. **1.2.4** 헤더, Benchmark 및 원본 패키징에만 필요. 공식 파일을 수동 설치할 때는 C:\Program Files\tclap-1.2.4\include\tclap에 배치한다. 자동 설치는 GitHub 미러의 v1.2.4를 내려받아 커밋 c7cbdcbc4d56560f73efc387d1f8cef07912f893을 확인한 뒤 저장소 안에 배치한다. | MIT. [TCLAP 공식 배포](https://sourceforge.net/projects/tclap/files/) · [고정한 미러의 COPYING](https://github.com/mirror/tclap/blob/c7cbdcbc4d56560f73efc387d1f8cef07912f893/COPYING) |
| NSIS | 수동. 원본 버전 미고정. Installer에만 필요. Setup.nsi가 Unicode false를 지정하므로 **x86 ANSI** NSISpcre·AccessControl·nsArray DLL을 Plugins\x86-ansi에 두고, NSISpcre.nsh와 nsArray.nsh를 Include에 둔다. | NSIS 본체는 zlib/libpng 계열이며 일부 구성 요소에 별도 조건이 있다. 플러그인의 ZIP에 포함된 라이선스를 개별 확인한다. NSISpcre는 PCRE의 BSD 계열 조건도 확인한다. AccessControl·nsArray의 실제 배포본 라이선스는 미확인이다. [NSIS 다운로드](https://nsis.sourceforge.io/Download) · [라이선스](https://nsis.sourceforge.io/License) · [NSISpcre](https://nsis.sourceforge.io/NSISpcre_plug-in) · [AccessControl](https://nsis.sourceforge.io/AccessControl_plug-in) · [nsArray](https://nsis.sourceforge.io/Arrays_in_NSIS) |
| Git for Windows | 자동 설치를 쓰는 경우 수동. 버전 미고정. 고정된 TCLAP 소스 조회에 사용한다. | GPLv2 및 부속 구성 요소의 개별 조건. [Git for Windows 공식 다운로드](https://git-scm.com/download/win) |

FFTW와 libsndfile의 공식 바이너리 배포본은 DLL이나 import library 이름이 원본과 다를 수 있다. 원본의 Setup/lib64 DLL로 실행할 산출물이라면, 해당 DLL의 export 목록을 검토한 .def 파일과 MSVC lib.exe의 /MACHINE:X64 /DEF 옵션으로 호환 import library를 준비할 수 있다. FFTW는 특히 fftwf_make_planner_thread_safe가 단정밀도 DLL에서 노출되어야 한다. .lib 파일 이름만 바꾸면 라이브러리에 들어 있는 DLL 참조 이름은 그대로다. 최종 링크와 import 이름은 Windows에서 dumpbin /DEPENDENTS 및 /IMPORTS로 확인한다.

저장소에 있는 libHybridConv-0.1.1, VST2 인터페이스 헤더, Voicemeeter Remote 선언은 기존 빌드 입력이다. 실제 VST 플러그인이나 Voicemeeter 설치는 원본 컴파일의 선행 조건이 아니다. 배포 시 Equalizer APO의 GPL 및 저작권 고지와 함께, 번들 DLL·헤더·플러그인의 버전별 재배포 조건을 검토한다.

## EqualizerAPO-XT 참고 범위

EqualizerAPO-XT의 a778520f324158857d173bb60ca8278815a2e3a9에서 로컬과 CI가 의존성 준비 절차를 공유하고, 자산·태그의 무결성을 확인한 뒤 MSBuild와 Qt 빌드를 나누어 실행하는 방식을 확인했다. personalAPO에서는 준비·점검·빌드를 분리하고 자동 취득하는 TCLAP의 커밋을 고정했다. XT의 스크립트나 소스 코드를 가져오지 않았다. XT의 SIMD 변형, 신규 SDK와 자체 프로젝트 구성은 이 원본 빌드에 적용하지 않는다. [로컬 의존성 문서](https://github.com/115dkk/EqualizerAPO-XT/blob/a778520f324158857d173bb60ca8278815a2e3a9/docs/LocalDependencySetup.md) · [Windows 빌드 워크플로](https://github.com/115dkk/EqualizerAPO-XT/blob/a778520f324158857d173bb60ca8278815a2e3a9/.github/workflows/build.yml)

## 검증 상태

Linux에서 PowerShell 구문과 원본 프로젝트 설정을 점검했다. 실제 Windows에서 도구 탐지, 의존성 설치, 컴파일·링크·NSIS 패키징, 실행과 장치 테스트를 확인해야 한다. 첫 검증에서 SDK 및 각 외부 라이브러리의 실제 버전, 설치 프로그램 입력의 DLL 이름, 빌드 로그, Benchmark 성능 결과를 기록한다.
