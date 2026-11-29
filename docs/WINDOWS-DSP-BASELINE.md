# Windows DSP 기준 측정 및 장치 검증

원본 빌드의 소스 커밋과 도구 버전은 [Windows 빌드 문서](WINDOWS-X64-BUILD.md)에 기록했다. 2026-11-29 순정 DSP 측정이 Windows에서 완료됐다. 원본 Benchmark 별도 실행, NSIS 패키징, 장치 검증 및 복구 연습은 미실행 상태다. [순정 DSP 기준 측정 기록](WINDOWS-DSP-BASELINE-20261129.md)

## Benchmark와 고정 입력 테스트

원본 Benchmark는 입력 WAV를 읽거나 선형 사인 스윕을 생성하고, 등록된 ConfigPath의 config.txt에 있는 필터를 실행한다. 초기화 시간, 처리 시간, 단일 코어 기준 실시간 CPU 환산치, 최대 출력 및 클리핑을 출력한다. 입력 WAV를 주면 그 파일의 샘플레이트와 채널 수를 사용하며, 출력 WAV는 PCM 16-bit다. Benchmark에는 독립 설정 경로 인자가 없으므로 기본·Preamp·EQ·다중 필터·Convolution을 비교하기 위해 활성 설정 파일을 교체할 필요가 없는 별도 기준 도구를 준비했다. [Benchmark 원본](../Benchmark/Benchmark.cpp)

저장소 루트에서 다음 명령으로 Benchmark를 개발용으로 빌드한다.

~~~powershell
.\scripts\windows\Install-BuildDependencies.ps1 -Approved -IncludeBenchmark
.\scripts\windows\Build-OriginalX64.ps1 -Target Benchmark -SdkVersion 10.0.26100.0
~~~

원본 Benchmark를 실행하려면 설치된 Equalizer APO의 활성 설정과 참조 파일을 먼저 확인한다. 신뢰할 수 있는 설정에서만 실행한다. VST나 외부 파일이 있는 경우 Benchmark도 그 설정을 읽고 플러그인을 실행할 수 있다. 설정이 적합하면 짧은 스윕을 별도 디렉터리로 출력한다. Benchmark 실행 파일이 같은 빌드에 맞는 런타임을 찾도록 Setup/lib64를 이 PowerShell 프로세스의 PATH에만 추가한다. 출력 파일은 기존 결과와 충돌하지 않는 새 이름으로 정한다.

~~~powershell
$previousPath = $env:Path
try {
    $env:Path = "$(Resolve-Path .\Setup\lib64);$previousPath"
    $wav = Join-Path $env:TEMP ("equalizerapo-benchmark-" + [guid]::NewGuid() + ".wav")
    .\x64\Release\Benchmark.exe --nopause --rate 48000 --channels 2 --batchsize 256 --length 5 --output $wav
    if ($LASTEXITCODE -ne 0) { throw "Benchmark 실패 ($LASTEXITCODE)" }
} finally { $env:Path = $previousPath }
~~~

### 비교용 기준 도구

같은 소스에서 Original 또는 Benchmark Release x64를 빌드해 Common.lib를 만든 뒤 기준 도구를 실행한다. Benchmark나 NSIS는 기준 도구 자체에 필요하지 않다.

~~~powershell
.\scripts\windows\Measure-DspBaseline.ps1 -SampleRate 48000 -Channels 2 -BlockFrames 256 -Seconds 5 -Trials 5
~~~

기준 도구는 원본 Common.lib를 링크하고, 새 build-dsp-baseline 하위 디렉터리의 테스트 설정만 명시적으로 사용한다. 원본 FilterEngine 초기화는 별도 설정 파일을 넘겨도 ConfigPath를 먼저 확인한다. 측정 스크립트는 RegistryHelper.cpp의 측정 전용 사본을 생성해 이 조회만 실행별 테스트 디렉터리로 연결한다. 원본 소스와 Common.lib의 DSP 엔진을 재사용하며, 설치된 Equalizer APO 없이 실행할 수 있도록 구성했다. 레지스트리와 활성 설정을 수정하거나 오디오 장치를 열지 않는다. 실제 APO 등록 상태와 설치한 APO의 동작은 장치 검증에서 확인한다. [원본 초기화](../FilterEngine.cpp#L141)

| 시나리오 | 비교 기준 |
| --- | --- |
| Bypass | 입력과 출력의 동일성 |
| Preamp | −6 dB의 선형 게인 |
| Parametric EQ | 1 kHz 피크 필터의 독립 배정밀도 biquad 참조 |
| 다중 필터 | −6 dB Preamp와 두 피크 필터의 순차 처리 참조 |
| Convolution | 같은 샘플레이트의 모노 3탭 float WAV와 채널별 직접 FIR 참조 |

입력은 채널별 주파수가 다른 두 사인 성분과 첫 프레임의 임펄스로 생성한다. 전체 프레임은 블록의 배수로 올림한다. 각 시나리오의 첫 실행(trial 0)은 워밍업으로 별도 기록한다. 나머지 trial들의 처리 시간 중앙값을 비교하고, 초기화 시간은 별도로 본다. 정확도는 모든 출력 샘플의 최대 절대 오차와 RMS 오차를 기록하며 최대 절대 오차 2e-5를 초기 허용값으로 사용한다. NaN 또는 무한대와 기준 초과는 실패로 보고한다. 순정 기준에서 워밍업을 포함한 30회가 이 허용값을 모두 통과했다.

measurements.csv에는 샘플레이트, 채널 수, 블록·전체 프레임, 초기화·처리 시간, 단일 코어 실시간 사용률 환산치 및 정확도 결과가 남는다. metadata.json에는 소스 커밋과 작업트리 상태, CPU, 전원 구성, Windows 및 도구 버전과 관련 파일 해시가 남는다. 실행 명령 및 진단은 build-windows-logs에 기록된다. 같은 PC, 전원 구성, 샘플레이트, 채널 수, 블록, 시간과 반복 횟수를 유지한다. 예를 들어 44.1 kHz 모노·128 프레임과 96 kHz 스테레오·512 프레임을 별도 실행할 수 있다. 이 수치는 오프라인 처리 비용이며 오디오 장치의 전체 시스템 지연이나 CPU 사용량은 장치 검증에서 별도로 기록한다.

## NSIS 패키징 및 장치 검증

1. 원본 Setup64.nsi가 x64 Release 산출물, Editor 및 Setup/lib64를 참조하는 것을 확인했다. Setup.nsi는 ANSI 모드이며 NSISpcre·AccessControl·nsArray 및 NSISpcre.nsh·nsArray.nsh가 필요하다. [빌드 문서](WINDOWS-X64-BUILD.md)의 경로에 준비한 뒤 개발 검증용 파일만 생성한다. 산출물은 Setup/EqualizerAPO-x64-1.4.2.exe다. 원본 NSIS 스크립트는 Benchmark를 포함하므로 이 파일은 내부 기준 검증에만 사용한다. 최종 사용자용 배포에는 Benchmark와 별도 기준 도구를 제외해야 한다.

   ~~~powershell
   .\scripts\windows\Install-BuildDependencies.ps1 -Approved -IncludeInstaller
   .\scripts\windows\Test-BuildEnvironment.ps1 -Target Installer -SdkVersion 10.0.26100.0
   .\scripts\windows\Build-OriginalX64.ps1 -Target Installer -SdkVersion 10.0.26100.0
   Get-FileHash .\Setup\EqualizerAPO-x64-1.4.2.exe -Algorithm SHA256
   ~~~

2. 기존 사용 환경에서는 현재 장치 설정과 적용 상태를 읽어 기록한다. 장치 모델·드라이버·샘플레이트·채널 수, 이미 적용 중인 설정, 테스트 신호와 기존 재생 경로를 기록한다. 낮은 음량의 고정 신호를 재생하고 기존 효과가 반영되는지 확인한다. 필요하면 Windows 공유 모드 루프백의 측정 위치에 APO 효과가 포함되는지 먼저 확인한다. 장치 형식, 효과 토글, 서비스, APO 등록은 그대로 둔다.
3. 새 산출물의 설치·제거 및 효과 전환은 별도 승인 후 스냅샷이 있는 Windows VM 또는 예비 PC에서 검증한다. VM에서 패키지 설치·제거와 파일·등록 상태를 확인하고, OEM APO나 Bluetooth 등 실제 장비 검증은 별도 테스트 PC에서 수행한다. 설치 후 동일한 테스트 신호로 bypass와 Preamp/EQ의 실제 출력 차이를 확인하고, 장치 재연결과 절전 복귀를 검증한다. 실행 로그, 장치 정보, 실제 출력, 제거 후 상태를 기록한다.

## 기존 설정 백업 및 복구

1. Editor에서 저장을 마친 뒤 닫고, 64비트 PowerShell에서 기존 설정 경로를 읽는다. 경로에 접근할 수 없는 경우 복사를 중단한다. 설정 폴더와 별도로 관리되는 Include, 임펄스 응답, VST 파일의 위치와 사용 권한도 목록으로 남긴다. 라이선스가 허용하는 개인 설정과 외부 참조 파일은 별도 폴더에 복사한다.

   ~~~powershell
   $configPath = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\EqualizerAPO' -Name ConfigPath).ConfigPath
   if (!(Test-Path -LiteralPath (Join-Path $configPath 'config.txt') -PathType Leaf)) {
       throw '기존 config.txt를 확인할 수 없습니다.'
   }
   $backup = Join-Path $env:USERPROFILE ('EqualizerAPO-backup-' + [guid]::NewGuid())
   robocopy $configPath $backup /E /XJ /R:1 /W:1
   if ($LASTEXITCODE -ge 8) { throw "백업 복사 실패 ($LASTEXITCODE)" }
   Get-ChildItem -LiteralPath $backup -File -Recurse |
       Get-FileHash -Algorithm SHA256 |
       Export-Csv -LiteralPath "$backup.sha256.csv" -NoTypeInformation -Encoding UTF8
   ~~~

2. 복구 연습은 별도 빈 폴더에 백업을 복사하고 해시와 Include·IR 참조를 대조한다. 활성 설정을 복구해야 할 경우 별도 사용자 승인 후 현재 상태를 새로 백업하고, 검증한 설정과 참조 파일을 원래 경로에 복사한다. 활성 파일을 바꾸면 원본 APO가 자동으로 설정을 다시 읽을 수 있다. 전체 레지스트리 가져오기, 서비스 재시작, APO 재등록은 이 설정 복구 절차에 포함하지 않는다.

   다음 명령은 위 백업을 별도 위치에 복원해 기록된 파일 해시를 확인한다. 외부 참조는 복구본의 설정을 열어 수동으로 확인한다.

   ~~~powershell
   $restore = Join-Path $env:USERPROFILE ('EqualizerAPO-restore-check-' + [guid]::NewGuid())
   robocopy $backup $restore /E /XJ /R:1 /W:1
   if ($LASTEXITCODE -ge 8) { throw "복구본 복사 실패 ($LASTEXITCODE)" }

   $prefix = (Resolve-Path -LiteralPath $backup).Path.TrimEnd('\') + '\'
   foreach ($entry in Import-Csv -LiteralPath "$backup.sha256.csv") {
       if (!$entry.Path.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) {
           throw "백업 목록 경로 오류: $($entry.Path)"
       }
       $restoredFile = Join-Path $restore ($entry.Path.Substring($prefix.Length))
       if (!(Test-Path -LiteralPath $restoredFile -PathType Leaf) -or
           (Get-FileHash -LiteralPath $restoredFile -Algorithm SHA256).Hash -ne $entry.Hash) {
           throw "복구본 검증 실패: $restoredFile"
       }
   }
   ~~~
