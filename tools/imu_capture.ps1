param(
    [string]$Port = "",
    [int]$Baud = 115200,
    [int]$Seconds = 6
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

$out = [Console]::OpenStandardOutput()
$buf = New-Object byte[] 4096
$drainUntil = (Get-Date).AddMilliseconds(3000)
while ((Get-Date) -lt $drainUntil) {
    $n = $sp.BytesToRead
    if ($n -gt 0) {
        $r = $sp.Read($buf, 0, [Math]::Min($n, $buf.Length))
        $out.Write($buf, 0, $r); $out.Flush()
    }
    Start-Sleep -Milliseconds 10
}

$sp.Write("`r")
Start-Sleep -Milliseconds 150
# send slowly: console_poll may miss bytes while the boot help is printing
foreach ($ch in ("imu cap $Seconds`r").ToCharArray()) {
    $sp.Write([string]$ch)
    Start-Sleep -Milliseconds 25
}

$deadline = (Get-Date).AddSeconds($Seconds + 2)
while ((Get-Date) -lt $deadline) {
    $n = $sp.BytesToRead
    while ($n -gt 0) {
        $r = $sp.Read($buf, 0, [Math]::Min($n, $buf.Length))
        $out.Write($buf, 0, $r); $out.Flush()
        $n = $sp.BytesToRead
    }
    Start-Sleep -Milliseconds 10
}
if ($sp.IsOpen) { $sp.Close() }
