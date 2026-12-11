# The caller holds install.lock throughout staging and cleanup.
function Remove-DependencyStage($Root, $Path) {
    $rootPath = [IO.Path]::GetFullPath($Root).TrimEnd('\')
    $stagePath = [IO.Path]::GetFullPath($Path)
    if ([IO.Path]::GetDirectoryName($stagePath) -ne $rootPath -or
        [IO.Path]::GetFileName($stagePath) -notmatch '^stage-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$') {
        throw "Invalid dependency staging path: $stagePath"
    }
    foreach ($directory in $rootPath,$stagePath) {
        $attributes = [IO.File]::GetAttributes($directory)
        if (!($attributes -band [IO.FileAttributes]::Directory) -or
            ($attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Unexpected staging directory type: $directory"
        }
    }
    $extendedPath = if ($stagePath.StartsWith('\\')) { '\\?\UNC\' + $stagePath.Substring(2) }
                    else { '\\?\' + $stagePath }
    Remove-StagedEntry $extendedPath
}

function Remove-StagedEntry([string]$Path) {
    $attributes = [IO.File]::GetAttributes($Path)
    $isLink = $attributes -band [IO.FileAttributes]::ReparsePoint
    if ($attributes -band [IO.FileAttributes]::Directory) {
        if (!$isLink) {
            foreach ($entry in [IO.Directory]::EnumerateFileSystemEntries($Path)) { Remove-StagedEntry $entry }
        }
        [IO.Directory]::Delete($Path)
    } else {
        if (!$isLink -and ($attributes -band [IO.FileAttributes]::ReadOnly)) {
            [IO.File]::SetAttributes($Path, ($attributes -band (-bnot [IO.FileAttributes]::ReadOnly)))
        }
        [IO.File]::Delete($Path)
    }
}

function Receive-DependencyFile($Url, $Destination) {
    Write-BuildLog $log "다운로드: $Url"
    try {
        Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $Destination -ErrorAction Stop
    } catch {
        $failure = $_
        $response = $failure.Exception.Response
        $status = if ($null -ne $response -and $null -ne $response.StatusCode) {
            "HTTP $([int]$response.StatusCode) ($($response.StatusCode))"
        } else {
            'HTTP 응답 없음'
        }
        $detail = $failure.Exception.Message
        $body = [string]$failure.ErrorDetails.Message
        if ($body -match '(?i)cloudflare|cf-chl|challenge-platform' -or
            $detail -match '(?i)cloudflare|cf-chl|challenge-platform') {
            $detail = 'Cloudflare 브라우저 확인 응답'
        } elseif ($detail -match '<(?:!doctype|html|head|body)\b') {
            $detail = 'HTML 오류 페이지 반환'
        } else {
            $detail = (($detail -split '\r?\n', 2)[0]).Trim()
            if ($detail.Length -gt 200) { $detail = $detail.Substring(0,200) }
        }
        $message = "[다운로드 실패] $status | $Url | $detail"
        Write-BuildLog $log $message
        throw $message
    }
}

function Get-VerifiedFile([string[]]$Urls, [string]$Checksum, [string]$LocalPath) {
    if ($Checksum -notmatch '^[0-9a-fA-F]{64}$') { throw '유효한 고정 SHA-256이 없습니다.' }
    $extension = [IO.Path]::GetExtension(([uri]$Urls[0]).AbsolutePath)
    $file = Join-Path $cache "$($Checksum.ToUpperInvariant())$extension"
    $partial = "$file.$PID.partial"

    if ($LocalPath) {
        $local = Get-Item -LiteralPath $LocalPath
        if ($local.PSIsContainer) { throw "로컬 파일을 지정하십시오: $LocalPath" }
        $actual = (Get-FileHash -LiteralPath $local.FullName).Hash
        if ($actual -ne $Checksum) { throw "로컬 파일 SHA-256 불일치: $LocalPath | 예상 $Checksum | 실제 $actual" }
    }
    if ((Test-Path -LiteralPath $file -PathType Leaf) -and (Get-FileHash -LiteralPath $file).Hash -eq $Checksum) {
        Write-BuildLog $log "SHA-256 확인 | 캐시 재사용: $file"
        return $file
    }

    # When a local file was explicitly supplied, verify it without making network requests.
    $sources = if ($LocalPath) { @($local.FullName) } else { @($Urls | Select-Object -Unique) }
    $lastError = $null
    foreach ($source in $sources) {
        try {
            if ($LocalPath) { Copy-Item -LiteralPath $source -Destination $partial }
            else { Receive-DependencyFile $source $partial }
            $actual = (Get-FileHash -LiteralPath $partial).Hash
            if ($actual -ne $Checksum) {
                throw "SHA-256 불일치: $source | 예상 $Checksum | 실제 $actual (HTML 등 다른 응답 가능)"
            }
            Move-Item -LiteralPath $partial -Destination $file -Force
            Write-BuildLog $log "SHA-256 $Checksum $source"
            return $file
        } catch {
            $lastError = $_.Exception.Message
            if (!$lastError.StartsWith('[다운로드 실패]')) { Write-BuildLog $log $lastError }
        } finally {
            if (Test-Path -LiteralPath $partial) { Remove-Item -LiteralPath $partial }
        }
    }
    throw "검증된 파일을 준비하지 못했습니다. $lastError"
}

function Get-PinnedSource($Source, $Destination) {
    Write-BuildLog $log "Git $($Source.Url) @ $($Source.Commit)"
    Invoke-BuildTool $git.Source @('init','--quiet',$Destination) $log
    Invoke-BuildTool $git.Source @('-C',$Destination,'fetch','--depth','1',$Source.Url,$Source.Commit) $log
    Invoke-BuildTool $git.Source @('-C',$Destination,'-c','advice.detachedHead=false','checkout','--detach','FETCH_HEAD') $log
    $revision = & $git.Source -C $Destination rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $revision -ne $Source.Commit) { throw "고정 커밋 불일치: $Destination" }
}

function Publish-Dependency($Source, $Name, $RequiredFiles) {
    if (!(Test-Files $Source $RequiredFiles)) { throw "준비된 파일이 누락되었습니다: $Name" }
    $destination = Join-Path $DependencyRoot $Name
    if (Test-Path -LiteralPath $destination) {
        throw "대상 경로가 이미 있습니다. 기존 파일을 확인하십시오: $destination"
    }
    [IO.Directory]::Move($Source, $destination)
    Write-BuildLog $log "준비 완료: $destination"
}

function Expand-DependencyArchive($Path, $Destination) {
    New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    if ($Path.EndsWith('.zip')) {
        Expand-Archive -LiteralPath $Path -DestinationPath $Destination
    } else {
        $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
        Invoke-BuildTool $tar @('-xf',$Path,'-C',$Destination) $log
    }
}

function Find-ArchiveRoot($Directory, $File, $Parents) {
    $matches = @(Get-ChildItem -LiteralPath $Directory -Recurse -File -Filter $File)
    if ($matches.Count -ne 1) { throw "압축 파일에서 $File 위치를 하나로 결정할 수 없습니다." }
    $path = $matches[0].FullName
    for ($index = 0; $index -lt $Parents; $index++) { $path = Split-Path $path }
    return $path
}

function Install-QtLinguistTools($QtRoot) {
    $qtBin = Join-Path $QtRoot 'bin'
    $toolsArchive = Join-Path $stage 'qttools-extract'
    Expand-DependencyArchive (Get-VerifiedFile $manifest.QtTools.Url $manifest.QtTools.Sha256) $toolsArchive
    $toolsBin = Find-ArchiveRoot $toolsArchive 'lrelease.exe' 1
    $stagingBin = (New-Item -ItemType Directory -Path (Join-Path $stage 'linguist-bin')).FullName
    $pending = [Collections.Generic.Queue[string]]::new()
    $newFiles = [Collections.Generic.List[string]]::new()
    $release = 'lrelease.exe'
    $installed = Join-Path $qtBin $release
    if (Test-Path -LiteralPath $installed -PathType Leaf) {
        Copy-Item -LiteralPath $installed -Destination $stagingBin
    } else {
        Copy-Item -LiteralPath (Join-Path $toolsBin $release) -Destination $stagingBin
        $newFiles.Add($release)
    }
    $pending.Enqueue((Join-Path $stagingBin $release))

    $dumpbin = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\dumpbin.exe'
    $declarativeBin = $null
    $seen = @{}
    while ($pending.Count -gt 0) {
        $binary = $pending.Dequeue()
        $result = Invoke-NativeCapture $dumpbin ("/nologo /dependents " + (ConvertTo-NativeArgument $binary))
        if ($result.ExitCode -ne 0) {
            throw "Qt 도구 DLL 검사 실패: $binary | $($result.ExitCode) | $($result.StdOut) $($result.StdErr)"
        }
        foreach ($line in ($result.StdOut -split '\r?\n')) {
            if ($line -notmatch '^\s+([\w.-]+\.dll)\s*$') { continue }
            $dll = $Matches[1]
            if ($seen.ContainsKey($dll)) { continue }
            $seen[$dll] = $true
            if (Test-Files $qtBin @($dll)) {
                if ($dll -match '^Qt6') { $pending.Enqueue((Join-Path $qtBin $dll)) }
                continue
            }
            $source = Find-File @((Join-Path $toolsBin $dll))
            if (!$source -and $dll -match '^Qt6Qml') {
                if (!$declarativeBin) {
                    $declarativeArchive = Join-Path $stage 'qtdeclarative-extract'
                    Expand-DependencyArchive (Get-VerifiedFile $manifest.QtDeclarative.Url $manifest.QtDeclarative.Sha256) $declarativeArchive
                    $declarativeBin = Find-ArchiveRoot $declarativeArchive 'Qt6Qml.dll' 1
                }
                $source = Find-File @((Join-Path $declarativeBin $dll))
            }
            if (!$source) {
                if ($dll -match '^Qt6') { throw "Qt Linguist의 Qt DLL을 찾지 못했습니다: $dll" }
                continue # Windows and VC runtime dependencies are checked by actually launching the tools.
            }
            Write-BuildLog $log "Qt Linguist 의존 DLL 추가: $dll"
            Copy-Item -LiteralPath $source -Destination $stagingBin
            $newFiles.Insert(0, $dll)
            $pending.Enqueue((Join-Path $stagingBin $dll))
        }
    }

    # The staged programs can resolve already-installed Qt Base DLLs without replacing them.
    $oldPath = $env:PATH
    try {
        $env:PATH = "$qtBin;$oldPath"
        $probe = Test-QtLinguistTool $stagingBin 'lrelease'
        Write-BuildLog $log "Qt Linguist 실행 점검: $($probe.Detail)"
        if (!$probe.Path) { throw 'lrelease 실행 실패. 기존 Qt 파일과 VC 런타임을 확인하십시오.' }
    } finally { $env:PATH = $oldPath }

    foreach ($name in $newFiles) {
        [IO.File]::Copy((Join-Path $stagingBin $name), (Join-Path $qtBin $name), $false)
        Write-BuildLog $log "Qt Linguist 파일 추가: $(Join-Path $qtBin $name)"
    }
}

function Install-QtBuildTools {
    $qtRoot = $config.Qt
    if ('qt' -in $missing) {
        $destination = Join-Path $stage 'qt-extract'
        Expand-DependencyArchive (Get-VerifiedFile $manifest.QtBase.Url $manifest.QtBase.Sha256) $destination
        $qt = Find-ArchiveRoot $destination 'qmake.exe' 2
        Set-Content -LiteralPath (Join-Path $qt 'bin\qt.conf') -Encoding Ascii -Value @('[Paths]','Prefix=..')
        $reported = & (Join-Path $qt 'bin\qmake.exe') -query QT_VERSION
        if ($LASTEXITCODE -ne 0 -or $reported -ne '6.7.2' -or
            !(Select-String -LiteralPath (Join-Path $qt 'mkspecs\qconfig.pri') -Pattern '^QT_ARCH\s*=\s*x86_64\s*$' -Quiet)) {
            throw '추출한 Qt의 버전 또는 아키텍처가 일치하지 않습니다.'
        }
        Publish-Dependency $qt 'qt-6.7.2-msvc2019_64' @('bin\qmake.exe','lib\Qt6Core.lib','lib\Qt6Gui.lib','lib\Qt6Widgets.lib','lib\Qt6Network.lib')
        $qtRoot = Join-Path $DependencyRoot 'qt-6.7.2-msvc2019_64'
    }
    if ('lrelease' -in $missing) {
        Install-QtLinguistTools $qtRoot
    }
    if ('qtmsbuild' -in $missing) {
        $destination = Join-Path $stage 'qt-msbuild'
        Expand-DependencyArchive (Get-VerifiedFile $manifest.QtMSBuild.Url $manifest.QtMSBuild.Sha256) $destination
        $path = Find-ArchiveRoot $destination 'qt_defaults.props' 1
        Publish-Dependency $path 'qt-msbuild-3.3.1' @('Qt.props','qt.targets','qt_defaults.props','qt_tasks.targets')
    }
    if ('jom' -in $missing) {
        $destination = Join-Path $stage 'jom'
        Expand-DependencyArchive (Get-VerifiedFile $manifest.Jom.Url $manifest.Jom.Sha256) $destination
        $path = Find-ArchiveRoot $destination 'jom.exe' 1
        Publish-Dependency $path 'jom-1.1.3' @('jom.exe')
    }
}

function Install-ImportLibrary($Dependency, $Source) {
    $bundle = Join-Path $PersonalApoRoot "Setup\lib64\$($Source.Dll)"
    if ((Get-FileHash -LiteralPath $bundle).Hash -ne $Source.DllSha256) { throw "원본 배포 DLL의 SHA-256 불일치: $bundle" }
    $dumpbin = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\dumpbin.exe'
    $lines = & $dumpbin /nologo /headers /exports $bundle
    if ($LASTEXITCODE -ne 0 -or !($lines -match '(?i)^\s*8664\s+')) { throw "x64 DLL 확인 실패: $bundle" }
    foreach ($symbol in $Source.Exports) {
        if (!($lines -match ("\s" + [regex]::Escape($symbol) + "\s*$"))) { throw "$bundle 내 export 누락: $symbol" }
    }
    Write-BuildLog $log "x64 export 확인 / SHA-256 $($Source.DllSha256) $bundle"
    $checkout = Join-Path $stage "$($Dependency.Id)-source"
    Get-PinnedSource $Source $checkout
    $payload = Join-Path $stage $Dependency.Id
    $include = New-Item -ItemType Directory -Path (Join-Path $payload 'include') -Force
    $library = New-Item -ItemType Directory -Path (Join-Path $payload 'lib') -Force
    Copy-Item -LiteralPath (Join-Path $checkout $Source.Header) -Destination $include.FullName
    if ($Source.ExtraHeader) {
        Copy-Item -LiteralPath (Join-Path $checkout $Source.ExtraHeader) -Destination $include.FullName
    }
    Copy-Item -LiteralPath (Join-Path $checkout $Source.License) -Destination $payload
    $def = Join-Path $stage "$($Dependency.Id).def"
    @("LIBRARY $($Source.Dll)", 'EXPORTS') + $Source.Exports | Set-Content -LiteralPath $def -Encoding Ascii
    $output = Join-Path $payload $Dependency.Files[1]
    $librarian = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\lib.exe'
    Invoke-BuildTool $librarian @('/NOLOGO','/MACHINE:X64',"/DEF:$def","/OUT:$output") $log
    Confirm-ImportLibrary $Dependency $Source $payload
    Publish-Dependency $payload $Dependency.Directory $Dependency.Files
}

function Confirm-ImportLibrary($Dependency, $Source, $Directory) {
    $bundle = Join-Path $PersonalApoRoot "Setup\lib64\$($Source.Dll)"
    if ((Get-FileHash -LiteralPath $bundle).Hash -ne $Source.DllSha256) { throw "원본 배포 DLL의 SHA-256 불일치: $bundle" }
    $dumpbin = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\dumpbin.exe'
    $cl = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\cl.exe'
    $cpp = Join-Path $stage "$($Dependency.Id)-probe.cpp"
    $obj = Join-Path $stage "$($Dependency.Id)-probe.obj"
    $exe = Join-Path $stage "$($Dependency.Id)-probe.exe"
    $header = Split-Path $Source.Header -Leaf
    $body = foreach ($symbol in $Source.Exports) { "    auto volatile import_$symbol = &$symbol;" }
    @("#include <windows.h>", "#include <$header>",'int main() {') + $body + @('    return 0;', '}') |
        Set-Content -LiteralPath $cpp -Encoding Ascii
    Invoke-BuildTool $cl @('/nologo','/EHsc','/MD','/Od',"/I$(Join-Path $Directory $Dependency.Headers)",
        "/Fo$obj","/Fe$exe",$cpp,(Join-Path $Directory $Dependency.Files[1])) $log
    $imports = & $dumpbin /nologo /imports $exe
    if ($LASTEXITCODE -ne 0 -or !($imports -match ("^\s+" + [regex]::Escape($Source.Dll) + "\s*$"))) {
        throw "import library가 원본 패키지의 DLL 이름을 참조하지 않습니다: $Directory / $($Source.Dll)"
    }
    $exports = & $dumpbin /nologo /headers /exports $bundle
    if ($LASTEXITCODE -ne 0 -or !($exports -match '(?i)^\s*8664\s+')) { throw "x64 DLL 확인 실패: $bundle" }
    foreach ($symbol in $Source.Exports) {
        $pattern = '\s' + [regex]::Escape($symbol) + '\s*$'
        if (!($imports -match $pattern) -or !($exports -match $pattern)) { throw "시험 링크 import/export 누락: $symbol" }
    }
    Write-BuildLog $log "시험 링크 및 x64 배포 DLL 검증: $($Source.Dll) SHA-256 $($Source.DllSha256)"
}

function Install-MuParserX($Dependency) {
    $directory = Get-MuParserDirectory $config.Toolset
    $checkout = Join-Path $stage $directory
    Get-PinnedSource $manifest.Sources.muparserx $checkout
    $parser = Join-Path $checkout 'parser'
    if (!(Select-String -LiteralPath (Join-Path $parser 'mpDefines.h') -Pattern 'MUP_PARSER_VERSION.*3\.0\.1\b' -Quiet)) {
        throw 'muParserX 소스 버전이 3.0.1이 아닙니다.'
    }
    $header = Join-Path $parser 'suSortPred.h'
    # ASCII-only replacement keeps unrelated source text and original line endings.
    $encoding = [Text.Encoding]::GetEncoding(28591)
    $source = $encoding.GetString([IO.File]::ReadAllBytes($header))
    $pattern = '(?m)^[ \t]*:public std::binary_function<TString, TString, bool>(\r?\n)([ \t]*\{)'
    if ([regex]::Matches($source, $pattern).Count -ne 1) { throw 'muParserX 비교자 원본과 패치가 일치하지 않습니다.' }
    $patched = [regex]::Replace($source, $pattern, [Text.RegularExpressions.MatchEvaluator]{
        param($match)
        $newline = $match.Groups[1].Value
        $match.Groups[2].Value + $newline +
            '      using first_argument_type = TString;' + $newline +
            '      using second_argument_type = TString;' + $newline +
            '      using result_type = bool;'
    })
    [IO.File]::WriteAllBytes($header, $encoding.GetBytes($patched))
    Write-BuildLog $log 'muParserX suSortPred.h C++17 패치 적용 (비교 동작 및 타입 별칭 유지)'
    $obj = New-Item -ItemType Directory -Path (Join-Path $stage 'mu-objects')
    $lib = New-Item -ItemType Directory -Path (Join-Path $checkout 'lib64')
    $cl = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\cl.exe'
    $librarian = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\lib.exe'
    $files = @(Get-ChildItem -LiteralPath $parser -Filter '*.cpp' -File | Where-Object Name -ne 'mpTest.cpp')
    $flags = @('/nologo','/EHsc','/O2','/MD','/std:c++17','/DNDEBUG','/DUNICODE',
        '/D_UNICODE','/D_CRT_SECURE_NO_WARNINGS')
    Push-Location $obj.FullName
    try {
        Invoke-BuildTool $cl ($flags + @('/c') + $files.FullName) $log
        $objects = @(Get-ChildItem -Filter '*.obj' -File | ForEach-Object Name)
        if ($objects.Count -ne $files.Count) { throw 'muParserX 오브젝트 파일 수가 소스 수와 다릅니다.' }
        Invoke-BuildTool $librarian (@('/NOLOGO','/MACHINE:X64',"/OUT:$($lib.FullName)\muparserx.lib") + $objects) $log
    } finally { Pop-Location }
    $probe = Join-Path $stage 'muparserx-probe.cpp'
    @(
        '#include <suSortPred.h>'
        '#include <mpParser.h>'
        '#include <string>'
        '#include <type_traits>'
        'static_assert(std::is_same<mup::string_type, std::wstring>::value, "Unicode ABI");'
        'int main() {'
        '    su::pred::SortByLength<std::wstring> compare;'
        '    mup::ParserX parser;'
        '    parser.SetExpr(L"1 + 2");'
        '    return compare(L"a", L"bc") && parser.Eval().GetFloat() == 3.0 ? 0 : 1;'
        '}'
    ) | Set-Content -LiteralPath $probe -Encoding Ascii
    $exe = Join-Path $stage 'muparserx-probe.exe'
    Invoke-BuildTool $cl ($flags + @("/I$parser", "/Fo$(Join-Path $stage 'muparserx-probe.obj')",
        "/Fe$exe", $probe, (Join-Path $lib.FullName 'muparserx.lib'))) $log
    Invoke-BuildTool $exe @() $log
    Write-BuildLog $log 'muParserX C++17 헤더 포함·정적 링크·시험 실행 통과'
    Publish-Dependency $checkout $directory $Dependency.Files
}

function Assert-MicrosoftExecutable($Path) {
    $signature = Get-AuthenticodeSignature -LiteralPath $Path
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch '(?i)(?:^|,\s*)CN=Microsoft Corporation(?:,|$)') {
        throw "Microsoft Authenticode 서명을 검증하지 못했습니다: $Path"
    }
    Write-BuildLog $log "Microsoft Authenticode 확인 / SHA-256 $((Get-FileHash -LiteralPath $Path).Hash) $Path"
}

function Install-VisualStudioBuildTools {
    $installerRoot = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio\Installer'
    $vswhere = Join-Path $installerRoot 'vswhere.exe'
    $existing = $null
    if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
        $existing = & $vswhere -latest -products Microsoft.VisualStudio.Product.BuildTools -version '[17.0,18.0)' -property installationPath |
            Select-Object -First 1
    }
    $setupArgs = @('--quiet','--wait','--norestart')
    if ($existing) {
        $exe = Join-Path $installerRoot 'setup.exe'
        $setupArgs = @('modify','--installPath',('"{0}"' -f $existing),'--quiet','--norestart')
    } else {
        $exe = Join-Path $stage 'vs_BuildTools.exe'
        Write-BuildLog $log "Visual Studio 2022 Build Tools: $($manifest.BuildTools)"
        Receive-DependencyFile $manifest.BuildTools $exe
    }
    Assert-MicrosoftExecutable $exe
    foreach ($id in $manifest.Components) { $setupArgs += @('--add',$id) }
    Write-BuildLog $log "설치 명령: $exe $($setupArgs -join ' ')"
    try {
        $process = Start-Process -FilePath $exe -ArgumentList $setupArgs -Wait -PassThru -Verb RunAs
    } catch { throw "Build Tools 설치를 시작하지 못했습니다. 관리자 승인 및 설치 로그를 확인하십시오. $_" }
    Write-BuildLog $log "Visual Studio 설치 종료 코드: $($process.ExitCode)"
    return $process.ExitCode
}

function Install-NsisPlugin($Name, $Pin, $LocalArchive) {
    if (!$Pin.version -or $Pin.sha256 -notmatch '^[0-9a-fA-F]{64}$') {
        throw "$Name ZIP의 버전과 신뢰할 수 있는 SHA-256을 지정하십시오."
    }
    $dllEntry = ([string]$Pin.dllEntry).Replace('\','/')
    if (($dllEntry -split '/')[-1] -ine "$Name.dll" -or
        $dllEntry -match '(?i)unicode|amd64|x64|arm64|i686-unicode') {
        throw "$Name ZIP에서 배포자가 명시한 x86 ANSI DLL의 정확한 경로를 지정하십시오."
    }

    Write-BuildLog $log "NSIS $Name $($Pin.version): $($manifest.NSISPlugins[$Name])"
    $archive = Get-VerifiedFile $manifest.NSISPlugins[$Name] $Pin.sha256 $LocalArchive
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $payload = Join-Path $stage "nsis-$Name"
    $null = New-Item -ItemType Directory -Path $payload
    $files = @(@{ Entry=$dllEntry; Name="$Name.dll"; Directory='Plugins\x86-ansi' })
    if ($Name -in 'NSISpcre','nsArray') {
        $include = ([string]$Pin.includeEntry).Replace('\','/')
        if (($include -split '/')[-1] -ine "$Name.nsh") { throw "$Name.nsh의 정확한 ZIP 경로를 지정하십시오." }
        $files += @{ Entry=$include; Name="$Name.nsh"; Directory='Include' }
    }
    $zip = [IO.Compression.ZipFile]::OpenRead($archive)
    try {
        foreach ($file in $files) {
            $entries = @($zip.Entries | Where-Object { $_.FullName.Replace('\','/') -ceq $file.Entry })
            if ($entries.Count -ne 1) { throw "ZIP에 지정한 항목이 하나 있어야 합니다: $($file.Entry)" }
            $local = Join-Path $payload $file.Name
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entries[0],$local)
        }
    } finally { $zip.Dispose() }

    if (!(Test-NsisX86Dll (Join-Path $payload "$Name.dll"))) { throw "$Name DLL이 x86 PE32 DLL이 아닙니다." }
    foreach ($file in $files) {
        $destination = (New-Item -ItemType Directory -Force -Path (Join-Path $NsisPluginRoot $file.Directory)).FullName
        $targetFile = Join-Path $destination $file.Name
        $local = Join-Path $payload $file.Name
        if (Test-Path -LiteralPath $targetFile) {
            if ((Get-FileHash -LiteralPath $targetFile).Hash -ne (Get-FileHash -LiteralPath $local).Hash) {
                throw "기존 플러그인 파일과 충돌합니다: $targetFile"
            }
            continue
        }
        [IO.File]::Copy($local,$targetFile,$false)
        Write-BuildLog $log "NSIS 파일 추가: $targetFile"
    }
}
