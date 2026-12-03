param(
    [string]$Address,
    [string]$Code,
    [string]$Firmware = (Join-Path $PSScriptRoot '.pio\build\V1\firmware.bin')
)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $Firmware -PathType Leaf)) {
    throw 'Build the V1 project first: firmware.bin was not found.'
}
if (-not $Address) { $Address = Read-Host 'Device IP shown in NETWORK > UPDATE' }
if (-not $Code) { $Code = Read-Host 'Eight-character update code' }
$Code = $Code.Trim().ToUpperInvariant()
if ($Code -notmatch '^[0-9A-F]{8}$') { throw 'The update code must contain eight hexadecimal characters.' }
$Address = $Address.Trim() -replace '^http://', ''
if ($Address -notmatch '^[A-Za-z0-9.-]+(:[0-9]{1,5})?$') { throw 'Enter a device IP or hostname without a path.' }
$firmwareFile = Get-Item -LiteralPath $Firmware
$hashAlgorithm = [System.Security.Cryptography.MD5]::Create()
$firmwareStream = [System.IO.File]::OpenRead($firmwareFile.FullName)
try {
    $checksum = [BitConverter]::ToString($hashAlgorithm.ComputeHash($firmwareStream)).Replace('-', '').ToLowerInvariant()
} finally {
    $firmwareStream.Dispose()
    $hashAlgorithm.Dispose()
}
$checkArgs = @('--fail-with-body','--show-error','--silent','--connect-timeout','10','--max-time','15',
    '--header',"X-Update-Code: $Code","http://$Address/check")
$checkResult = & curl.exe @checkArgs
if ($LASTEXITCODE -ne 0) { throw "Update code was rejected or the device is unavailable: $checkResult" }
$curlArgs = @('--fail-with-body','--show-error','--silent','--connect-timeout','10','--max-time','180',
    '--header',"X-Update-Code: $Code",'--header',"X-Firmware-Size: $($firmwareFile.Length)",
    '--header',"X-Firmware-MD5: $checksum",'--header','Content-Type: application/octet-stream',
    '--data-binary',"@$($firmwareFile.FullName)","http://$Address/update")
& curl.exe @curlArgs
if ($LASTEXITCODE -ne 0) { throw "Update failed (curl exit $LASTEXITCODE). Check the device before retrying." }
Write-Host 'Firmware uploaded. The device will restart.'
