param(
    [ValidateSet("msvc-debug", "msvc-release", "macos-clang-debug")]
    [string]$Preset = "msvc-debug",
    [switch]$Test,
    [switch]$Clean,
    [switch]$RunDemo,
    [switch]$CaptureJump
)

$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
Push-Location $RepoRoot

function Find-VcVars64 {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $installPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($installPath) {
            $candidate = Join-Path $installPath "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $candidate) {
                return $candidate
            }
        }
    }

    $candidates = @(
        "D:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat",
        "D:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat",
        "D:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
        "D:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
    )

    foreach ($c in $candidates) {
        if (Test-Path $c) {
            return $c
        }
    }

    throw "Could not locate vcvars64.bat. Ensure Visual Studio C++ Build Tools are installed."
}

function Import-VcVarsEnv {
    param([string]$VcVarsPath)

    Write-Host "[VitaminX] Loading MSVC environment from: $VcVarsPath" -ForegroundColor Cyan
    $cmdLine = "`"$VcVarsPath`" >nul && set"
    $lines = cmd.exe /d /s /c $cmdLine
    if ($LASTEXITCODE -ne 0) {
        throw "vcvars64.bat failed with exit code $LASTEXITCODE"
    }

    foreach ($line in $lines) {
        $eqIndex = $line.IndexOf('=')
        if ($eqIndex -gt 0) {
            $name = $line.Substring(0, $eqIndex)
            $value = $line.Substring($eqIndex + 1)
            [System.Environment]::SetEnvironmentVariable($name, $value, "Process")
        }
    }
}

function Export-IntelliSenseCompileCommands {
    param(
        [string]$PresetBuildDir,
        [string]$OutputPath
    )

    $sourcePath = Join-Path $PresetBuildDir "compile_commands.json"
    if (-not (Test-Path $sourcePath)) {
        Write-Warning "[VitaminX] compile_commands.json not found at $sourcePath; skipping IntelliSense export."
        return
    }

    $clCmd = Get-Command cl.exe -ErrorAction SilentlyContinue
    $fullClPath = if ($clCmd) { $clCmd.Source.Replace('\', '/') } else { $null }

    $entries = Get-Content -Path $sourcePath -Raw -Encoding UTF8 | ConvertFrom-Json
    $resolveAbs = {
        param([string]$BaseDir, [string]$PathVal)
        $trimmed = $PathVal.Trim('"')
        $abs = if ([System.IO.Path]::IsPathRooted($trimmed)) {
            [System.IO.Path]::GetFullPath($trimmed)
        } else {
            [System.IO.Path]::GetFullPath((Join-Path $BaseDir $trimmed))
        }
        return $abs.Replace('\', '/')
    }

    foreach ($entry in $entries) {
        $cmd = [string]$entry.command
        $dir = [string]$entry.directory

        if ($fullClPath) {
            $cmd = [regex]::Replace($cmd, '^(?:"[^"]*cl\.exe"|\S*cl\.exe)', "`"$fullClPath`"", [System.Text.RegularExpressions.RegexOptions]::IgnoreCase)
        }

        $cmd = $cmd.Replace('-std:c++latest', '/std:c++latest')

        $cmd = [regex]::Replace($cmd, '@(?:"([^"]+\.modmap)"|(\S+\.modmap))', {
            param($m)
            $modmapRel = if ($m.Groups[1].Success) { $m.Groups[1].Value } else { $m.Groups[2].Value }
            $modmapPath = if ([System.IO.Path]::IsPathRooted($modmapRel)) {
                $modmapRel
            } else {
                Join-Path $dir $modmapRel
            }
            if (-not (Test-Path $modmapPath)) {
                return $m.Value
            }

            $expanded = New-Object System.Collections.Generic.List[string]
            foreach ($rawLine in (Get-Content -Path $modmapPath -Encoding UTF8)) {
                $line = $rawLine.Trim()
                if (-not $line) { continue }

                if ($line -eq '-interface') {
                    $expanded.Add('/interface')
                } elseif ($line -eq '-internalPartition') {
                    $expanded.Add('/internalPartition')
                } elseif ($line -match '^-ifcOutput\s+(.+)$') {
                    $absOut = & $resolveAbs $dir $Matches[1]
                    if ($absOut.Contains(' ')) {
                        $expanded.Add("/ifcOutput `"$absOut`"")
                    } else {
                        $expanded.Add("/ifcOutput $absOut")
                    }
                } elseif ($line -match '^-reference\s+([^=]+)=(.+)$') {
                    $modName = $Matches[1].Trim()
                    $absIfc = & $resolveAbs $dir $Matches[2]
                    $refVal = "$modName=$absIfc"
                    if ($refVal.Contains(' ')) {
                        $expanded.Add("/reference `"$refVal`"")
                    } else {
                        $expanded.Add("/reference $refVal")
                    }
                } elseif ($line -match '^-ifcSearchDir\s+(.+)$') {
                    $absDir = & $resolveAbs $dir $Matches[1]
                    if ($absDir.Contains(' ')) {
                        $expanded.Add("/ifcSearchDir `"$absDir`"")
                    } else {
                        $expanded.Add("/ifcSearchDir $absDir")
                    }
                } else {
                    $expanded.Add($line)
                }
            }
            return ($expanded -join ' ')
        })

        $entry.command = $cmd
    }

    $outDir = Split-Path -Parent $OutputPath
    if (-not (Test-Path $outDir)) {
        New-Item -ItemType Directory -Path $outDir -Force | Out-Null
    }
    $json = $entries | ConvertTo-Json -Depth 10
    [System.IO.File]::WriteAllText($OutputPath, $json, [System.Text.UTF8Encoding]::new($false))
    Write-Host "[VitaminX] Exported IntelliSense compile database: $OutputPath ($($entries.Count) entries)" -ForegroundColor Cyan
}

try {
    if ($Preset -eq "macos-clang-debug") {
        if (-not $IsMacOS) { throw "macos-clang-debug 需要 macOS 环境" }
        $buildArgs = @("--preset", $Preset)
        if ($Test) { $buildArgs += "--test" }
        if ($Clean) { $buildArgs += "--clean" }
        if ($CaptureJump) { $buildArgs += "--capture-jump" }
        if ($RunDemo) { $buildArgs += "--run-demo" }
        & bash (Join-Path $PSScriptRoot "build.sh") @buildArgs
        exit $LASTEXITCODE
    }

    $vcvars = Find-VcVars64
    Import-VcVarsEnv -VcVarsPath $vcvars

    $buildDir = Join-Path $RepoRoot "build\$Preset"
    if ($Clean -and (Test-Path $buildDir)) {
        Write-Host "[VitaminX] Cleaning $buildDir" -ForegroundColor Yellow
        Remove-Item -Recurse -Force $buildDir
    }

    Write-Host "[VitaminX] Configuring preset '$Preset'..." -ForegroundColor Cyan
    & cmake --preset $Preset
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    Write-Host "[VitaminX] Building preset '$Preset'..." -ForegroundColor Cyan
    & cmake --build --preset $Preset
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    $intellijCompileCommands = Join-Path $RepoRoot "build\compile_commands.json"
    Export-IntelliSenseCompileCommands -PresetBuildDir $buildDir -OutputPath $intellijCompileCommands

    if ($Test) {
        Write-Host "[VitaminX] Running tests for preset '$Preset'..." -ForegroundColor Cyan
        & ctest --preset $Preset --output-on-failure
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    if ($CaptureJump) {
        $outputDir = Join-Path $buildDir ("jump." + [guid]::NewGuid().ToString("N"))
        New-Item -ItemType Directory -Path $outputDir | Out-Null
        Write-Host "[VitaminX] 跳跃验证输出目录 $outputDir"
        $logPath = Join-Path $outputDir "editor.log"
        & (Join-Path $buildDir "bin/vx_editor.exe") "--capture-jump=$outputDir" 2>&1 | Tee-Object -FilePath $logPath
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        if (Select-String -LiteralPath $logPath -Pattern 'VUID-|Validation Error|\[ERROR\]' -Quiet) {
            throw "跳跃验证出现渲染错误"
        }
        for ($i = 0; $i -lt 60; $i++) {
            $frame = Join-Path $outputDir ("jump-{0:D3}.png" -f $i)
            if ((Get-Item -LiteralPath $frame).Length -eq 0) { throw "截图为空 $frame" }
        }
    }

    if ($RunDemo) {
        $demoExe = Join-Path $buildDir "examples\core_demo\vx_core_demo.exe"
        if (-not (Test-Path $demoExe)) {
            $demoExe = Get-ChildItem -Path $buildDir -Filter "vx_core_demo.exe" -Recurse | Select-Object -First 1 -ExpandProperty FullName
        }
        if (-not $demoExe -or -not (Test-Path $demoExe)) {
            throw "Demo executable vx_core_demo.exe not found in $buildDir"
        }
        Write-Host "[VitaminX] Running demo: $demoExe" -ForegroundColor Green
        & $demoExe
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
}
finally {
    Pop-Location
}
