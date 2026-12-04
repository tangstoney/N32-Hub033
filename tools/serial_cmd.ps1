param(
    [string]$Port = "",
    [string]$Cmd = "",
    [int]$Baud = 115200,
    [int]$WaitMs = 1500,
    [int]$ReadMs = 3000
)

if (-not $Port) {
    $base = 'HKLM:\SYSTEM\CurrentControlSet\Enum\USB\VID_19F5&PID_3106&MI_00'
    $children = Get-ChildItem $base -ErrorAction SilentlyContinue
    foreach ($c in $children) {
        if ($Port) { break }
        $pn = (Get-ItemProperty -Path (Join-Path $c.PSPath 'Device Parameters') -ErrorAction SilentlyContinue).PortName
        if ($pn) { $Port = $pn }
    }
}
if (-not $Port) { Write-Host "no NS-Link VCP found"; exit 1 }

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, `
    ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$sp.Handshake = [System.IO.Ports.Handshake]::None
$sp.ReadTimeout = 500
try { $sp.Open() } catch { Write-Host ("open {0} failed: {1}" -f $Port, $_.Exception.Message); exit 1 }
$sp.DiscardInBuffer()
$sp.DiscardOutBuffer()

$out = [Console]::OpenStandardOutput()
$buf = New-Object byte[] 4096
$t0 = (Get-Date).AddMilliseconds($WaitMs)
while ((Get-Date) -lt $t0) {
    $n = $sp.BytesToRead
    if ($n -gt 0) {
        $r = $sp.Read($buf, 0, [Math]::Min($n, $buf.Length))
        $out.Write($buf, 0, $r); $out.Flush()
    }
    Start-Sleep -Milliseconds 10
}

if ($Cmd) {
    $sp.Write("`r")
    Start-Sleep -Milliseconds 200
    foreach ($ch in ("$Cmd`r").ToCharArray()) {
        $sp.Write([string]$ch)
        Start-Sleep -Milliseconds 30
    }
}

$t1 = (Get-Date).AddMilliseconds($ReadMs)
while ((Get-Date) -lt $t1) {
    $n = $sp.BytesToRead
    while ($n -gt 0) {
        $r = $sp.Read($buf, 0, [Math]::Min($n, $buf.Length))
        $out.Write($buf, 0, $r); $out.Flush()
        $n = $sp.BytesToRead
    }
    Start-Sleep -Milliseconds 10
}
if ($sp.IsOpen) { $sp.Close() }
