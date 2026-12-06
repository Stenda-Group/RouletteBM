# Downloads Microsoft's WebView2 SDK (headers and the 32-bit WebView2LoaderStatic.lib) into
# sdk\webview2, from NuGet: the one dependency of RouletteBM that is not in this repository.
# The roulette's window is a WebView2 view; the runtime itself comes with Windows 11 and Edge.
#
#   powershell -File tools\get_webview2.ps1
#   powershell -File tools\get_webview2.ps1 -Version 1.0.2903.40

param(
    [string]$Version = "1.0.2903.40"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$sdk = Join-Path $root "sdk"
$target = Join-Path $sdk "webview2"
$package = Join-Path $sdk "webview2.zip"
$temp = Join-Path $sdk "webview2-tmp"

Write-Host "WebView2 SDK $Version..."
Invoke-WebRequest "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/$Version" -OutFile $package
foreach ($folder in @($target, $temp)) { if (Test-Path $folder) { Remove-Item -Recurse -Force $folder } }
Expand-Archive $package -DestinationPath $temp
Remove-Item $package
New-Item -ItemType Directory -Force (Join-Path $target "include") | Out-Null
New-Item -ItemType Directory -Force (Join-Path $target "x86") | Out-Null
Copy-Item (Join-Path $temp "build\native\include\*") (Join-Path $target "include")
Copy-Item (Join-Path $temp "build\native\x86\WebView2LoaderStatic.lib") (Join-Path $target "x86")
Copy-Item (Join-Path $temp "LICENSE.txt") $target
Remove-Item -Recurse -Force $temp
Write-Host "WebView2 SDK in $target"
