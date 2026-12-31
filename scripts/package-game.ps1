# 使用现有导出资源与静态链接的 Release 播放器生成 Windows x64 分发包。
param(
    [string]$Pak = (Join-Path $PSScriptRoot "../build/dist/VitaminXGame/game.vxpak")
)

$ErrorActionPreference = "Stop"
$build = Join-Path $PSScriptRoot "../build/msvc-release"
$player = Join-Path $build "bin/vx_player.exe"
$cook = Join-Path $build "bin/vx_cook.exe"
if (!(Test-Path -LiteralPath $player) -or !(Test-Path -LiteralPath $cook)) {
    throw "请先执行 pwsh -NoProfile -File scripts/build.ps1 -Preset msvc-release -Test"
}
if (!(Test-Path -LiteralPath $Pak -PathType Leaf)) {
    throw "找不到游戏资源包，请先在编辑器中一键导出独立游戏，或通过 -Pak 指定资源包。"
}

# 使用本次构建的 MSVC 工具检查最终可执行文件，防止旧播放器混入分发包。
$linker = Select-String -LiteralPath (Join-Path $build "CMakeCache.txt") -Pattern '^CMAKE_LINKER:FILEPATH=(.+)$'
if (!$linker) { throw "未找到 MSVC 链接器路径，请重新配置 Release 构建。" }
$dumpbin = Join-Path (Split-Path $linker.Matches[0].Groups[1].Value) "dumpbin.exe"
$imports = & $dumpbin /nologo /dependents $player
if ($LASTEXITCODE -ne 0 -or !($imports -match 'KERNEL32\.dll')) { throw "无法检查播放器依赖。" }
$runtime = $imports -match '^\s*(?:VCRUNTIME|MSVCP\d|MSVCR\d|CONCRT|VCOMP|ucrtbased)[\w-]*\.dll\s*$'
if ($runtime) { throw "播放器仍依赖 VC++ 运行库，请重新构建：$runtime" }
& $cook verify $Pak
if ($LASTEXITCODE -ne 0) { throw "资源包校验失败。" }

# 只写入两个运行所需文件，保留已有的编辑器导出目录。
$dist = [System.IO.Directory]::CreateDirectory((Join-Path $PSScriptRoot "../build/dist")).FullName
$output = Join-Path $dist "VitaminXGame-win64.zip"
$temp = Join-Path $dist ([System.IO.Path]::GetRandomFileName())
try {
    $zip = [System.IO.Compression.ZipFile]::Open($temp, 'Create')
    try {
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $player, "VitaminXGame.exe")
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Resolve-Path -LiteralPath $Pak).Path, "game.vxpak")
    } finally {
        $zip.Dispose()
    }
    [System.IO.File]::Move($temp, $output, $true)
    Write-Host "已生成独立游戏分发包 $output"
} finally {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp }
}
