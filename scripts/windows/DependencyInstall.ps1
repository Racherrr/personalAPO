function Get-OfficialArchive([string[]]$Urls) {
    $lastError = $null
    foreach ($url in $Urls) {
        try {
            $response = Invoke-WebRequest -UseBasicParsing -Uri "$url.sha256"
            $content = if ($response.Content -is [byte[]]) { [Text.Encoding]::UTF8.GetString($response.Content) } else { [string]$response.Content }
            $checksum = [regex]::Match($content, '(?im)^\s*([a-f0-9]{64})(?:\s|$)').Groups[1].Value
            if (!$checksum) { throw "공식 SHA-256을 읽을 수 없습니다: $url.sha256" }
            break
        } catch { $lastError = $_ }
    }
    if (!$checksum) { throw "공식 SHA-256을 확인하지 못했습니다. $lastError" }

    Get-VerifiedFile $url $checksum
}

function Get-VerifiedFile($url, $checksum) {
    $extension = [IO.Path]::GetExtension(([uri]$url).AbsolutePath)
    $file = Join-Path $cache "$checksum$extension"
    if (!(Test-Path -LiteralPath $file -PathType Leaf) -or (Get-FileHash -LiteralPath $file).Hash -ne $checksum) {
        $partial = "$file.$PID.partial"
        try {
            Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $partial
            if ((Get-FileHash -LiteralPath $partial).Hash -ne $checksum) { throw "SHA-256 불일치: $url" }
            Move-Item -LiteralPath $partial -Destination $file -Force
        } finally {
            if (Test-Path -LiteralPath $partial) { Remove-Item -LiteralPath $partial }
        }
    }
    Write-BuildLog $log "SHA-256 $checksum $url"
    return $file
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

function Install-QtBuildTools {
    if ('qt' -in $missing) {
        $updatesUrl = "$($manifest.QtRepository)/Updates.xml"
        $response = Invoke-WebRequest -UseBasicParsing -Uri $updatesUrl
        [xml]$updates = if ($response.Content -is [byte[]]) { [Text.Encoding]::UTF8.GetString($response.Content) } else { [string]$response.Content }
        $package = @($updates.Updates.PackageUpdate | Where-Object { $_.Name -eq $manifest.QtPackage })
        if ($package.Count -ne 1 -or $package[0].Version -notmatch '^6\.7\.2(?:-[0-9]+)+$') {
            throw "Qt 6.7.2 MSVC2022 x64 메타데이터를 찾지 못했습니다: $updatesUrl"
        }
        $pkg = $package[0]
        $archives = @($pkg.DownloadableArchives -split '\s*,\s*' | Where-Object { $_ -match '^qtbase(?:-[a-zA-Z0-9_.-]+)?\.7z$' })
        if ($archives.Count -ne 1) { throw "QtBase 아카이브가 하나여야 합니다: $updatesUrl" }
        $url = "$($manifest.QtRepository)/$($pkg.Name)/$($pkg.Version)$($archives[0])"
        $destination = Join-Path $stage 'qt-extract'
        Expand-DependencyArchive (Get-OfficialArchive @($url)) $destination
        $qt = Find-ArchiveRoot $destination 'qmake.exe' 2
        Set-Content -LiteralPath (Join-Path $qt 'bin\qt.conf') -Encoding Ascii -Value @('[Paths]','Prefix=..')
        $reported = & (Join-Path $qt 'bin\qmake.exe') -query QT_VERSION
        if ($LASTEXITCODE -ne 0 -or $reported -ne '6.7.2' -or
            !(Select-String -LiteralPath (Join-Path $qt 'mkspecs\qconfig.pri') -Pattern '^QT_ARCH\s*=\s*x86_64\s*$' -Quiet)) {
            throw '추출한 Qt의 버전 또는 아키텍처가 일치하지 않습니다.'
        }
        Publish-Dependency $qt 'qt-6.7.2-msvc2022_64' @('bin\qmake.exe','lib\Qt6Core.lib','lib\Qt6Gui.lib','lib\Qt6Widgets.lib','lib\Qt6Network.lib')
    }
    if ('qtmsbuild' -in $missing) {
        $destination = Join-Path $stage 'qt-msbuild'
        Expand-DependencyArchive (Get-OfficialArchive $manifest.QtMSBuild) $destination
        $path = Find-ArchiveRoot $destination 'qt_defaults.props' 1
        Publish-Dependency $path 'qt-msbuild-3.3.1' @('Qt.props','qt.targets','qt_defaults.props','qt_tasks.targets')
    }
    if ('jom' -in $missing) {
        $destination = Join-Path $stage 'jom'
        Expand-DependencyArchive (Get-OfficialArchive @($manifest.Jom)) $destination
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
    $checkout = Join-Path $stage $Dependency.Directory
    Get-PinnedSource $manifest.Sources.muparserx $checkout
    $parser = Join-Path $checkout 'parser'
    if (!(Select-String -LiteralPath (Join-Path $parser 'mpDefines.h') -Pattern 'MUP_PARSER_VERSION.*3\.0\.1\b' -Quiet)) {
        throw 'muParserX 소스 버전이 3.0.1이 아닙니다.'
    }
    $obj = New-Item -ItemType Directory -Path (Join-Path $stage 'mu-objects')
    $lib = New-Item -ItemType Directory -Path (Join-Path $checkout 'lib64')
    $cl = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\cl.exe'
    $librarian = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\lib.exe'
    $files = @(Get-ChildItem -LiteralPath $parser -Filter '*.cpp' -File | Where-Object Name -ne 'mpTest.cpp')
    Push-Location $obj.FullName
    try {
        Invoke-BuildTool $cl (@('/nologo','/c','/EHsc','/O2','/MD','/std:c++14','/DNDEBUG','/DUNICODE',
            '/D_UNICODE','/D_CRT_SECURE_NO_WARNINGS') + $files.FullName) $log
        $objects = @(Get-ChildItem -Filter '*.obj' -File | ForEach-Object Name)
        if ($objects.Count -ne $files.Count) { throw 'muParserX 오브젝트 파일 수가 소스 수와 다릅니다.' }
        Invoke-BuildTool $librarian (@('/NOLOGO','/MACHINE:X64',"/OUT:$($lib.FullName)\muparserx.lib") + $objects) $log
    } finally { Pop-Location }
    Publish-Dependency $checkout $Dependency.Directory $Dependency.Files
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
        Invoke-WebRequest -UseBasicParsing -Uri $manifest.BuildTools -OutFile $exe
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
