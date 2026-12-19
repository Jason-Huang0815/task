param(
    [Parameter(Mandatory = $true)][string]$BaselineDir,
    [Parameter(Mandatory = $true)][string]$CandidateDir,
    [string[]]$Mask = @()
)
# Mask 可选：忽略依赖真实墙上时钟的区域，格式 "x0,y0,x1,y1;x0,y0,x1,y1"（像素坐标，含端点）。

# 逐像素比较两张仿真截图（BGRA 三通道，忽略 PNG 容器元数据/压缩差异）。
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$rects = @()
foreach ($m in $Mask) {
    foreach ($part in ($m -split ';')) {
        $v = $part.Split(',') | ForEach-Object { [int]$_ }
        if ($v.Count -ne 4) { throw "Mask must be x0,y0,x1,y1;...: $m" }
        $rects += ,@($v[0], $v[1], $v[2], $v[3])
    }
}
function Test-Masked([int]$x, [int]$y) {
    foreach ($r in $rects) {
        if ($x -ge $r[0] -and $x -le $r[2] -and $y -ge $r[1] -and $y -le $r[3]) { return $true }
    }
    return $false
}

function Get-PixelHash([string]$path) {
    $bmp = [System.Drawing.Bitmap]::new($path)
    try {
        $rect = [System.Drawing.Rectangle]::new(0, 0, $bmp.Width, $bmp.Height)
        $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                              [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
        try {
            $bytes = [byte[]]::new($bmp.Width * $bmp.Height * 3)
            $row = $bmp.Width * 3
            for ($y = 0; $y -lt $bmp.Height; $y++) {
                $src = [IntPtr]::Add($data.Scan0, $y * $data.Stride)
                [System.Runtime.InteropServices.Marshal]::Copy(
                    $src, $bytes, $y * $row, $row)
            }
        } finally {
            $bmp.UnlockBits($data)
        }
        return $bytes
    } finally {
        $bmp.Dispose()
    }
}

$total = 0
$identical = 0
foreach ($base in Get-ChildItem -LiteralPath $BaselineDir -Filter '*.png' | Sort-Object Name) {
    $cand = Join-Path $CandidateDir $base.Name
    if (-not (Test-Path -LiteralPath $cand)) {
        Write-Output ("MISSING {0}" -f $base.Name)
        $total++
        continue
    }
    $a = Get-PixelHash $base.FullName
    $b = Get-PixelHash $cand
    $total++
    if ($a.Length -ne $b.Length) {
        Write-Output ("SIZE    {0}" -f $base.Name)
        continue
    }
    $diff = 0
    $maskedDiff = 0
    $width = 800
    $minX = $width; $minY = 480; $maxX = -1; $maxY = -1
    for ($i = 0; $i -lt $a.Length; $i += 3) {
        if ($a[$i] -ne $b[$i] -or $a[$i + 1] -ne $b[$i + 1] -or $a[$i + 2] -ne $b[$i + 2]) {
            $diff++
            $p = [int]($i / 3)
            $x = $p % $width
            $y = [int][math]::Floor($p / $width)
            if ($rects.Count -eq 0 -or -not (Test-Masked $x $y)) {
                $maskedDiff++
                if ($x -lt $minX) { $minX = $x }
                if ($x -gt $maxX) { $maxX = $x }
                if ($y -lt $minY) { $minY = $y }
                if ($y -gt $maxY) { $maxY = $y }
            }
        }
    }
    if ($maskedDiff -eq 0) {
        $identical++
        Write-Output ("SAME    {0} (raw-diff-pixels={1}, outside-mask=0)" -f $base.Name, $diff)
    } else {
        Write-Output ("DIFF    {0}  raw-pixels={1} outside-mask={2} bbox=({3},{4})-({5},{6})" -f $base.Name, $diff, $maskedDiff, $minX, $minY, $maxX, $maxY)
    }
}
Write-Output ("total={0} identical={1}" -f $total, $identical)
