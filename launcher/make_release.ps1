# Builds the Recomp Launcher release zip: dist/OpenJamboree-v<version>-Windows-x64.zip
# Contents: the tracked source (git ls-files), recomplauncher.json at the top, the embedded Python
# (python/, from nuget, hash-checked by setup.py --python) and tools/nsp_extract.exe. No game files, keys or GCC.
#   powershell -File launcher/make_release.ps1 -Version 0.1.0
param([Parameter(Mandatory)][string]$Version, [string]$Dotnet = 'dotnet')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
if (-not (Test-Path 'python\python.exe')) { & python setup.py --python --deps-only; if ($LASTEXITCODE) { throw 'setup.py failed' } }

& $Dotnet publish tools\nsp_extract -c Release -r win-x64 -o tools\nsp_extract\out -v q
if ($LASTEXITCODE) { throw 'nsp_extract build failed' }

$stage = Join-Path $root "dist\OpenJamboree-v$Version"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $stage | Out-Null
foreach ($f in (git ls-files)) {
    $dst = Join-Path $stage $f
    New-Item -ItemType Directory -Force (Split-Path -Parent $dst) | Out-Null
    Copy-Item -LiteralPath $f $dst
}
# the version in the launcher's done file, so an update runs the setup step again (bug 45)
$mf = Join-Path $stage 'recomplauncher.json'
[IO.File]::WriteAllText($mf, ([IO.File]::ReadAllText($mf)).Replace('0.0.0-dev', $Version))
Copy-Item -Recurse python (Join-Path $stage 'python')
Get-ChildItem (Join-Path $stage 'python') -Recurse -Directory -Filter __pycache__ | Remove-Item -Recurse -Force
Copy-Item tools\nsp_extract\out\nsp_extract.exe (Join-Path $stage 'tools\nsp_extract.exe')
# SDL3 (zlib) for PlayStation / Xbox pads, with its license: the official 3.4.20 build, checked by sha256
if (-not (Test-Path tools\sdl3\SDL3.dll)) {
    $z = Join-Path $env:TEMP 'SDL3-3.4.20-win32-x64.zip'
    Invoke-WebRequest 'https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20-win32-x64.zip' -OutFile $z
    if ((Get-FileHash $z -Algorithm SHA256).Hash.ToLower() -ne '368bed8b24e44ad9ea372990814f2343fcfb9e468abb7f8f4a3bc146c7304752') { throw 'SDL3 download is damaged (checksum)' }
    Expand-Archive -Force $z tools\sdl3
}
Copy-Item tools\sdl3\SDL3.dll (Join-Path $stage 'tools\SDL3.dll')
Copy-Item tools\sdl3\LICENSE.txt (Join-Path $stage 'tools\SDL3-LICENSE.txt')

# nothing from the game may be in the zip
$bad = Get-ChildItem $stage -Recurse -File | Where-Object { $_.Extension -in '.nsp','.nca','.xci','.nso','.nro','.keys' -or $_.Name -in 'main','main.npdm' }
if ($bad) { throw "game files in the release: $($bad.FullName -join ', ')" }
# the zip has no .exe of its own: the Recomp Launcher runs these, and README.txt tells a player so (bug 53)
foreach ($f in 'recomplauncher.json', 'README.txt', 'python\python.exe', 'launcher\prepare.py', 'tools\nsp_extract.exe') {
    if (-not (Test-Path -LiteralPath (Join-Path $stage $f))) { throw "the release is missing $f" }
}
if (-not (Select-String -Quiet -SimpleMatch 'HOW TO START' (Join-Path $stage 'README.txt'))) { throw 'README.txt lost its HOW TO START section' }

$zip = Join-Path $root "dist\OpenJamboree-v$Version-Windows-x64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip
Write-Output $zip
