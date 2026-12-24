param(
  [string]$InputDir = (Join-Path (Split-Path $PSScriptRoot -Parent) "input")
)

$expectedSha1 = "B03F8B477AA1AF88D386D79F83C28277A47588A0"
$expectedSha256 = "981A57143B0A665B2220F72366E1368C5374B91C77A22D93945439D51A2CD28F"
$requiredFiles = @("default.xex", "0A", "0B", "1A", "1B")

$ok = $true
foreach ($name in $requiredFiles) {
  $path = Join-Path $InputDir $name
  if (-not (Test-Path $path -PathType Leaf)) {
    Write-Host "MISSING: $path" -ForegroundColor Red
    $ok = $false
  } else {
    $len = (Get-Item $path).Length
    Write-Host ("OK: {0,-12} ({1:N0} bytes)" -f $name, $len) -ForegroundColor Green
  }
}

$xex = Join-Path $InputDir "default.xex"
if (Test-Path $xex -PathType Leaf) {
  $sha1 = (Get-FileHash $xex -Algorithm SHA1).Hash.ToUpper()
  $sha256 = (Get-FileHash $xex -Algorithm SHA256).Hash.ToUpper()
  if ($sha1 -eq $expectedSha1) {
    Write-Host "SHA-1 MATCH:   $sha1" -ForegroundColor Green
  } else {
    Write-Host "SHA-1 MISMATCH: $sha1 (expected $expectedSha1)" -ForegroundColor Red
    $ok = $false
  }
  if ($sha256 -eq $expectedSha256) {
    Write-Host "SHA-256 MATCH: $sha256" -ForegroundColor Green
  } else {
    Write-Host "SHA-256 MISMATCH: $sha256 (expected $expectedSha256)" -ForegroundColor Red
    $ok = $false
  }
}

if (-not $ok) {
  exit 1
}
Write-Host "Disc dump matches All-Pro Football 2K8 (Xbox 360, USA, title 54540807, rev 0.0.0.2)." -ForegroundColor Cyan
