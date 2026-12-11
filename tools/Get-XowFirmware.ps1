[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$UsbRoot,
    [switch]$AcceptMicrosoftTerms
)

# Installs the Xbox Wireless Adapter firmware on a DoveOS USB on the user's own PC.
# DoveOS cannot redistribute this Microsoft file; upstream xow downloads it the same
# way (third_party/xow/install/firmware.sh.in). The SHA-256 below is upstream's.

$ErrorActionPreference = 'Stop'
$termsUrl = 'https://www.microsoft.com/en-us/legal/terms-of-use'
$cabUrl = 'http://download.windowsupdate.com/c/msdownload/update/driver/drvs/2017/07/1cd6a87c-623f-4407-a52d-c31be49e925c_e19f60808bdcbfbd3c3df6be3e71ffc52e43261e.cab'
$expectedHash = '48084D9FA53B9BB04358F3BB127B7495DC8F7BB0B3CA1437BD24EF2B6EABDF66'

$xowDir = Join-Path $UsbRoot 'DrMoSa\xow'
$manifest = Join-Path $xowDir 'wireless.sha256'
if (-not (Test-Path -LiteralPath $manifest)) { throw "Not a DoveOS USB with the Xbox driver: $manifest is missing." }

if (-not $AcceptMicrosoftTerms) {
    Write-Host "The adapter firmware is distributed under the Microsoft Terms of Use:"
    Write-Host $termsUrl
    $answer = Read-Host 'Do you accept the terms? [y/N]'
    if ($answer -notmatch '^(y|yes)$') { throw 'Terms not accepted; nothing was changed.' }
}

$work = Join-Path ([IO.Path]::GetTempPath()) ('doveos-xow-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
try {
    $cab = Join-Path $work 'driver.cab'
    Invoke-WebRequest -Uri $cabUrl -OutFile $cab -UseBasicParsing
    & "$env:WINDIR\System32\expand.exe" $cab '-F:FW_ACC_00U.bin' $work | Out-Null
    $extracted = Join-Path $work 'FW_ACC_00U.bin'
    if (-not (Test-Path -LiteralPath $extracted)) { throw 'FW_ACC_00U.bin was not found in the driver package.' }
    $hash = (Get-FileHash -LiteralPath $extracted -Algorithm SHA256).Hash
    if ($hash -ne $expectedHash) { throw "Firmware checksum mismatch ($hash); nothing was changed." }

    # Replace the firmware and its manifest line; the dock service verifies both.
    Copy-Item -LiteralPath $extracted -Destination (Join-Path $xowDir 'firmware.bin') -Force
    $lines = [IO.File]::ReadAllLines($manifest) | Where-Object { $_ -notmatch '\s+firmware\.bin$' }
    $lines += ($hash.ToLowerInvariant() + '  firmware.bin')
    [IO.File]::WriteAllText($manifest, (($lines -join "`n") + "`n"), [Text.Encoding]::ASCII)
    Write-Host "Installed firmware.bin ($($hash.ToLowerInvariant())) in $xowDir"
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
