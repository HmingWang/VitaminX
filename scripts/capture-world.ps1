param(
    [ValidateSet('before', 'after')] [string]$Label = 'after',
    [ValidateRange(1, 600)] [int]$Frames = 10
)
$ErrorActionPreference = 'Stop'
$output = Join-Path $PSScriptRoot '../build'
$demo = Join-Path $output 'msvc-debug/examples/vx_seamless_world_demo.exe'
if (-not (Test-Path -LiteralPath $demo)) { throw '请先使用 scripts/build.ps1 构建 msvc-debug。' }
$views = [ordered]@{inn='石炉旅店'; meadow='草地'; coast='海岸'; reef='水下遗迹'}
foreach ($view in $views.Keys) {
    $png = Join-Path $output "$view-$Label.png"
    $log = Join-Path $output "$view-$Label.log"
    & $demo "--view=$view" "--capture=$png" "--frames=$Frames" *> $log
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $png) -or
        (Select-String -LiteralPath $log -Pattern 'VUID-|\[ERROR\]|Validation Error' -Quiet)) {
        throw "机位 $view 未通过验证，请检查 $log"
    }
    $bytes = [IO.File]::ReadAllBytes($png)
    if ($bytes.Length -lt 24 -or [BitConverter]::ToString($bytes,0,8) -ne '89-50-4E-47-0D-0A-1A-0A' -or
        [BitConverter]::ToString($bytes,16,8) -ne '00-00-03-C0-00-00-02-1C') { throw "无效的截图尺寸或格式 $png" }
    Write-Output "已验证 $png"
}
foreach ($view in $views.Keys) {
    foreach ($version in 'before','after') {
        if (!(Test-Path -LiteralPath (Join-Path $output "$view-$version.png"))) { return }
    }
}
$html = @'
<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>VitaminX · 大世界画面对比</title>
<style>
body{margin:5vh auto;padding:0 4vw;max-width:1080px;background:#10191e;color:#eff6f5;font:16px system-ui}
small{color:#94d8ba;letter-spacing:.12em}h1{margin:.5em 0}p{color:#b4c7c9}
button{font:inherit;border:1px solid #496365;color:inherit;background:none;border-radius:2em;padding:.4em 1em;margin:0 .45em .75em 0;cursor:pointer}
button[aria-pressed=true]{background:#94d8ba;color:#10211a}figure{margin:1em 0;position:relative;aspect-ratio:16/9;overflow:hidden;border-radius:10px}
img{position:absolute;width:100%;height:100%;inset:0}#before{clip-path:inset(0 calc(100% - var(--split)) 0 0)}
figure:after{content:'';position:absolute;left:var(--split);top:0;height:100%;width:2px;background:white}
input{accent-color:#94d8ba;width:100%;margin:0}footer{display:flex;justify-content:space-between;margin-top:.6em}
</style><small>VITAMINX　/　PHASE 31</small><h1>大世界画面对比</h1>
<p>切换机位，拖动滑块查看同一位置的升级前后画面。</p><nav>
'@
foreach ($view in $views.Keys) {
    $html += "<button data-view='$view'>$($views[$view])</button>"
}
$html += @'
</nav><figure style="--split:50%"><img id="after" alt="升级后"><img id="before" alt="升级前"></figure>
<input type="range" aria-label="升级前画面占比" value="50"><footer>升级前<span>升级后</span></footer>
<script>
const buttons=document.querySelectorAll('button');
for(const b of buttons)b.onclick=()=>{
    for(const a of buttons)a.setAttribute('aria-pressed',a===b);
    for(const img of document.images)img.src=b.dataset.view+'-'+img.id+'.png';
};
buttons[0].click();
document.querySelector('input').oninput=e=>document.querySelector('figure').style.setProperty('--split',e.target.value+'%');
</script></html>
'@
Set-Content -LiteralPath (Join-Path $output 'phase31-compare.html') -Value $html -Encoding utf8
