# Check the installed files shared by the portable ZIP and Inno Setup.
$ErrorActionPreference = 'Stop'
$install = Join-Path $PSScriptRoot '../build/install'
if (Get-ChildItem -LiteralPath $install -Recurse -File -Filter 'hidapi.dll') {
    throw 'The release must not contain a separate hidapi.dll'
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$dumpbin = & $vswhere -latest -products * -find 'VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe' |
    Select-Object -First 1
if (!$dumpbin) { throw 'Cannot find dumpbin.exe to check hidapi linkage' }
$dependencies = & $dumpbin /nologo /dependents "$install/bin/QontrolPanel.exe"
if ($LASTEXITCODE -ne 0) { throw 'Cannot inspect QontrolPanel.exe dependencies' }
if ($dependencies -match '^\s*hidapi\.dll\s*$') {
    throw 'QontrolPanel.exe still imports hidapi.dll'
}
