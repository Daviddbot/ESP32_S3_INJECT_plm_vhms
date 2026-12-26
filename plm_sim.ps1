<#
  plm_sim.ps1 - simulator controller PLM (RS232-1, 9600 8N1) untuk bench OFA-PRO-V4-HD785.
  Format frame, skenario uji dan keamanan data: docs/RS232_FRAMES.md (bagian 1 dan 3).
  Contoh (dari folder repo):
    powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\plm_sim.ps1 -Port COM5 -Count 3 -IntervalSec 60
    powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\plm_sim.ps1 -Port COM5 -Count 1 -Scenario BadBcc
#>
param(
    [string]$Port = 'COM5',
    [int]$Count = 3,
    [int]$IntervalSec = 60,
    [ValidateSet('Normal', 'BadBcc', 'Duplicate', 'Truncated')]
    [string]$Scenario = 'Normal'
)

$NAK = '02 15 31 03 25'

function ConvertTo-Bcd([int]$v) { [byte]((([int][math]::Floor($v / 10)) * 16) + ($v % 10)) }

function Set-Le16([byte[]]$buf, [int]$off, [int]$v) {
    $buf[$off]     = [byte]($v -band 0xFF)
    $buf[$off + 1] = [byte](($v -shr 8) -band 0xFF)
}

function ConvertTo-Hex([byte[]]$b) { ($b | ForEach-Object { $_.ToString('X2') }) -join ' ' }

# $c = nilai RAW per field (field x10 sudah dikali 10), lihat tabel offset
function New-PlmPayload([hashtable]$c) {
    $p = New-Object byte[] 39            # record HD785 39 byte; byte 1-2, 7-8, 31-38 = 0
    $p[0] = 0x4C                         # 'L'
    $p[3] = ConvertTo-Bcd $c.month
    $p[4] = ConvertTo-Bcd $c.day
    $p[5] = ConvertTo-Bcd $c.hour
    $p[6] = ConvertTo-Bcd $c.minute
    Set-Le16 $p 9  $c.pld
    Set-Le16 $p 11 $c.ett
    $p[13] = [byte]$c.etd
    $p[14] = [byte]$c.emts
    $p[15] = [byte]$c.eats
    Set-Le16 $p 16 $c.est
    Set-Le16 $p 18 $c.lt
    Set-Le16 $p 20 $c.ltt
    $p[22] = [byte]$c.ltd
    $p[23] = [byte]$c.lmts
    $p[24] = [byte]$c.lats
    Set-Le16 $p 25 $c.lst
    $p[27] = [byte]$c.dt
    $p[28] = [byte]$c.ls
    Set-Le16 $p 29 $c.cwc
    return ,$p
}

function New-PlmFrame([byte[]]$payload) {
    $w = New-Object System.Collections.Generic.List[byte]
    $w.Add(0x02)                                        # STX
    foreach ($b in $payload) {
        if ($b -eq 0x02 -or $b -eq 0x03 -or $b -eq 0x10) { $w.Add(0x10) }   # ESCIT
        $w.Add($b)
    }
    $w.Add(0x03)                                        # ETX
    $bcc = 0
    foreach ($b in $w) { $bcc = $bcc -bxor $b }         # XOR STX..ETX, termasuk 0x10
    $w.Add([byte]$bcc)                                  # BCC dikirim apa adanya
    return ,$w.ToArray()
}

# Satu siklus dummy: stempel BCD = jam PC (dianggap jam lokal truk), pld naik tiap siklus
function New-DummyCycle([int]$i) {
    $t = Get-Date
    @{ month = $t.Month; day = $t.Day; hour = $t.Hour; minute = $t.Minute
       pld = 880 + 7 * $i                 # 88.0 t, 88.7 t, ... (byte tinggi 0x03 -> ter-escape)
       ett = 85; etd = 23; emts = 41; eats = 27; est = 12; lt = 30; ltt = 112
       ltd = 19; lmts = 38; lats = 22; lst = 7; dt = 9; ls = 55; cwc = 0 }
}

# Tulis byte, lalu dengarkan balasan device selama $ListenMs. True = NAK diterima.
function Send-Bytes($Sp, [byte[]]$Bytes, [int]$ListenMs = 500) {
    $Sp.DiscardInBuffer()
    $Sp.Write($Bytes, 0, $Bytes.Length)
    Write-Host ('{0:HH:mm:ss.fff} TX {1} B: {2}' -f (Get-Date), $Bytes.Length, (ConvertTo-Hex $Bytes))
    Start-Sleep -Milliseconds $ListenMs
    $n = $Sp.BytesToRead
    if ($n -le 0) { return $false }
    $rx = New-Object byte[] $n
    [void]$Sp.Read($rx, 0, $n)
    $hex = ConvertTo-Hex $rx
    Write-Host ('{0:HH:mm:ss.fff} RX {1}' -f (Get-Date), $hex)
    return $hex.Contains($NAK)
}

# Seperti controller asli: bila di-NAK, kirim ulang maksimal 2 kali
function Send-PlmFrame($Sp, [byte[]]$Frame) {
    for ($try = 0; $try -le 2; $try++) {
        if (-not (Send-Bytes $Sp $Frame)) { return $true }
        Write-Host '  NAK -> kirim ulang'
    }
    Write-Warning 'masih NAK setelah 2x kirim ulang'
    return $false
}

function Invoke-PlmSim($Sp, [int]$Count, [int]$IntervalSec, [string]$Scenario) {
    for ($i = 0; $i -lt $Count; $i++) {
        $frame = New-PlmFrame (New-PlmPayload (New-DummyCycle $i))
        if ($Scenario -eq 'BadBcc') {                   # BCC sengaja salah -> device harus NAK
            $bad = [byte[]]$frame.Clone()
            $bad[$bad.Length - 1] = $bad[$bad.Length - 1] -bxor 0xFF
            if (Send-Bytes $Sp $bad) { Write-Host '  NAK diterima (BCC salah): OK' } else { Write-Warning 'tidak ada NAK' }
        }
        if ($Scenario -eq 'Truncated') {                # frame putus -> NAK setelah +-200 ms
            $half = [byte[]]$frame[0..20]
            if (Send-Bytes $Sp $half 600) { Write-Host '  NAK diterima (frame putus): OK' } else { Write-Warning 'tidak ada NAK' }
        }
        [void](Send-PlmFrame $Sp $frame)
        if ($Scenario -eq 'Duplicate') {                # record identik -> device mengabaikan
            [void](Send-PlmFrame $Sp $frame)
        }
        if ($i -lt $Count - 1) { Start-Sleep -Seconds $IntervalSec }
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    $sp = New-Object System.IO.Ports.SerialPort $Port, 9600, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
    $sp.Open()
    Write-Host "PLM simulator di $Port (9600 8N1), skenario $Scenario, $Count siklus."
    try { Invoke-PlmSim $sp $Count $IntervalSec $Scenario } finally { $sp.Close() }
}
