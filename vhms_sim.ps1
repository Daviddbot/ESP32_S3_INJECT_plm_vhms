<#
  vhms_sim.ps1 - simulator controller VHMS (RS232-2, 19200 8N1) untuk bench OFA-PRO-V4-HD785.
  Menjawab 02 00 (ACK), C2 14 (ACK + machine_info) dan C2 E0 (ACK + nilai sensor).
  Format frame, tabel sensor, skenario uji dan keamanan data: docs/RS232_FRAMES.md (bagian 2 dan 3).
  Contoh (dari folder repo):
    powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\vhms_sim.ps1 -Port COM6
    powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\vhms_sim.ps1 -Port COM6 -Scenario StopAfter -StopAfterSec 60
#>
param(
    [string]$Port = 'COM5',
    [ValidateSet('Normal', 'Silent', 'BadCrc', 'StopAfter')]
    [string]$Scenario = 'Normal',
    [int]$StopAfterSec = 60
)

# Nilai RAW int32 per nama wire (lihat tabel sensor untuk skala JSON-nya)
$VhmsValues = @{
    'Live_Weight_Disp' = 9150;    'Gradient_deg' = -2;        'Vehicle_Speed' = 254;      'Standard_SMR' = 12345
    'Retarder_F_Oil_temp' = 85;   'Hyd_oil_temp' = 62;        'Cool_Temp' = 88;           'fuel_temp_pre' = 45
    'Eng_Oil_Temp' = 96;          'Fuel_Rail_Press' = 192;    'Blow_by_press' = 3;        'Eng_oil_press' = 45
    'Alternator_volt_VHMS' = 276; 'contami_volt' = 240;       'Eng_Speed' = 1850;         'Key_ON' = 1
    'TM_Shift_position' = 4;      'CM_Fuel_Rate' = 6520;      'Odometer_S' = 254300;      'Load_Count' = 5321
    'Empty_Vehicle_Weight' = 1080; 'Calc_Weight' = 9150;      'Body_Float' = 0;           'Body_Seating_VHMS' = 1
    'Hoist_Lever_Pos' = 0;        'Vehicle_State' = 2;        'Vehicle_State_Main' = 2;   'Retarder_ON' = 0
    'Retarder_Pos' = 0;           'Foot_Brake_Pos' = 0;       'F_Brake_Oil_press' = 120;  'R_Brake_Oil_press' = 118
    'TM_Oil_temp' = 80;           'TM_In_Speed' = 1800;       'TM_Out_Speed' = 900;       'Boost_temp' = 55
    'Ambient_air_temp' = 32;      'Eng_Torque' = 2500;        'TC_Out_TRQ' = 2400;        'Exh_temp_LBF' = 475
    'Sus_Press_FR_P' = 125;       'Sus_Press_FL_P' = 126;     'Sus_Press_RR_P' = 210;     'Sus_Press_RL_P' = 208
    'Fuel_Injection' = 123456789; 'Eng_Run_01sec' = 444420;   'TC_Oil_temp' = 85;         'Intake_Air_Temp' = 45
    'Boost_press' = 150;          'Atomos_press' = 100;       'Fuel_Rate_01L' = 652;      'Eng_Speed_pre' = 1845
}
# machine_info: 11 string (index 1+2 = model, 4 = serial, 9/10 = versi program)
$VhmsInfo = @('HD', 'HD785', '-7', '', 'SIM0001', 'SAA12V140E', '', '', '', 'SIM-1.0', 'SIM-1.0')

function Get-Crc16Kermit([byte[]]$Data, [int]$Count = -1) {
    if ($Count -lt 0) { $Count = $Data.Length }
    $c = 0
    for ($i = 0; $i -lt $Count; $i++) {
        $c = $c -bxor $Data[$i]
        for ($j = 0; $j -lt 8; $j++) {
            if ($c -band 1) { $c = ($c -shr 1) -bxor 0x8408 } else { $c = $c -shr 1 }
        }
    }
    return ($c -bxor 0xFFFF)
}

function ConvertTo-Slip([byte[]]$Raw) {
    $w = New-Object System.Collections.Generic.List[byte]
    foreach ($b in $Raw) {
        if     ($b -eq 0xC0) { $w.Add(0xDB); $w.Add(0xDC) }
        elseif ($b -eq 0xDB) { $w.Add(0xDB); $w.Add(0xDD) }
        else                 { $w.Add($b) }
    }
    $w.Add(0xC0)                                  # terminator saja, seperti controller Komatsu
    return ,$w.ToArray()
}

# Dekoder SLIP gaya firmware: frame mulai dari byte apa pun, C0 menutup frame, frame kosong dilewati
function New-SlipState { @{ Buf = New-Object System.Collections.Generic.List[byte]; Esc = $false } }
function Read-SlipFrames($Slip, [byte[]]$Bytes) {
    $frames = New-Object System.Collections.ArrayList
    foreach ($b in $Bytes) {
        if ($Slip.Esc) {
            $Slip.Esc = $false
            if     ($b -eq 0xDC) { $Slip.Buf.Add(0xC0) }
            elseif ($b -eq 0xDD) { $Slip.Buf.Add(0xDB) }
            else                 { $Slip.Buf.Clear() }        # escape rusak: buang frame
        }
        elseif ($b -eq 0xC0) {
            if ($Slip.Buf.Count -gt 0) { [void]$frames.Add($Slip.Buf.ToArray()); $Slip.Buf.Clear() }
        }
        elseif ($b -eq 0xDB) { $Slip.Esc = $true }
        else                 { $Slip.Buf.Add($b) }
    }
    return ,$frames
}

# Body request dari device (sudah di-unescape) -> objek
function Get-VhmsRequest([byte[]]$f) {
    if ($f.Length -lt 6) { return $null }
    $crcRx = [int]$f[$f.Length - 2] + 256 * [int]$f[$f.Length - 1]       # CRC LE
    $req = [pscustomobject]@{
        Op    = '{0:X2} {1:X2}' -f $f[0], $f[1]
        Pid   = 256 * [int]$f[2] + [int]$f[3]                             # pkt_id BE
        CrcOk = ($crcRx -eq (Get-Crc16Kermit $f ($f.Length - 2)))
        Names = @()
    }
    if ($req.Op -eq 'C2 E0') {
        $count = $f[13]; $start = 14; $names = @()
        for ($i = 14; $i -lt $f.Length - 2 -and $names.Count -lt $count; $i++) {
            if ($f[$i] -eq 0) { $names += [Text.Encoding]::ASCII.GetString($f, $start, $i - $start); $start = $i + 1 }
        }
        $req.Names = $names
    }
    return $req
}

function New-VhmsBody([byte]$Marker, [int]$PktId) {         # FF FE (ACK) / FF FF (DATA) + pkt_id BE
    $b = New-Object System.Collections.Generic.List[byte]
    $b.Add(0xFF); $b.Add($Marker)
    $b.Add([byte](($PktId -shr 8) -band 0xFF)); $b.Add([byte]($PktId -band 0xFF))
    return ,$b
}

function Complete-VhmsFrame([System.Collections.Generic.List[byte]]$Body, [bool]$BadCrc = $false) {
    $crc = Get-Crc16Kermit $Body.ToArray()
    if ($BadCrc) { $crc = $crc -bxor 0x0101 }                 # skenario uji: CRC sengaja salah
    $Body.Add([byte]($crc -band 0xFF))                        # CRC LE: byte rendah dulu
    $Body.Add([byte](($crc -shr 8) -band 0xFF))
    return ConvertTo-Slip $Body.ToArray()
}

function New-VhmsAck([int]$PktId) { Complete-VhmsFrame (New-VhmsBody 0xFE $PktId) }

function New-VhmsPollData([int]$PktId, [int[]]$Values, [bool]$BadCrc = $false) {
    $b = New-VhmsBody 0xFF $PktId
    for ($i = 0; $i -lt 6; $i++) { $b.Add(0) }                # 6 x 00 (tidak dibaca device)
    $b.Add([byte](($Values.Count -shr 8) -band 0xFF))         # count u16 BE
    $b.Add([byte]($Values.Count -band 0xFF))
    foreach ($v in $Values) {
        $x = [BitConverter]::GetBytes([int32]$v); [Array]::Reverse($x)   # int32 BE
        $b.AddRange($x)
    }
    Complete-VhmsFrame $b $BadCrc
}

function New-VhmsInfoData([int]$PktId, [string[]]$Fields) {  # jawaban machine_info (11 string)
    $b = New-VhmsBody 0xFF $PktId
    for ($i = 0; $i -lt 7; $i++) { $b.Add(0) }                # pad 7 x 00
    $b.Add([byte]$Fields.Count)                               # 0x0B
    foreach ($s in $Fields) { $b.AddRange([Text.Encoding]::ASCII.GetBytes($s)); $b.Add(0) }
    Complete-VhmsFrame $b
}

# Satu request -> byte jawaban (ACK + DATA) siap tulis ke port
function Get-VhmsAnswer($Req, [hashtable]$Values, [string[]]$Info, [bool]$BadCrc = $false) {
    if (-not $Req.CrcOk) { return ,@() }                      # CRC request salah: diam
    $out = New-Object System.Collections.Generic.List[byte]
    switch ($Req.Op) {
        '02 00' { $out.AddRange([byte[]](New-VhmsAck $Req.Pid)) }
        'C2 14' { $out.AddRange([byte[]](New-VhmsAck $Req.Pid))
                  $out.AddRange([byte[]](New-VhmsInfoData $Req.Pid $Info)) }
        'C2 E0' { $vals = foreach ($n in $Req.Names) { if ($Values.ContainsKey($n)) { $Values[$n] } else { 0 } }
                  $out.AddRange([byte[]](New-VhmsAck $Req.Pid))
                  $out.AddRange([byte[]](New-VhmsPollData $Req.Pid ([int[]]@($vals)) $BadCrc)) }
    }
    return ,$out.ToArray()
}

function Invoke-VhmsSim($Sp, [hashtable]$Values, [string[]]$Info, [string]$Scenario, [int]$StopAfterSec) {
    $slip = New-SlipState
    $t0 = Get-Date
    while ($true) {
        $n = $Sp.BytesToRead
        if ($n -le 0) { Start-Sleep -Milliseconds 5; continue }
        $rx = New-Object byte[] $n
        [void]$Sp.Read($rx, 0, $n)
        foreach ($f in (Read-SlipFrames $slip $rx)) {
            $req = Get-VhmsRequest $f
            if ($null -eq $req) { continue }
            Write-Host ('{0:HH:mm:ss.fff} RX {1} pid={2} crcOk={3} names={4}' -f (Get-Date), $req.Op, $req.Pid, $req.CrcOk, $req.Names.Count)
            $quiet = ($Scenario -eq 'Silent') -or
                     ($Scenario -eq 'StopAfter' -and ((Get-Date) - $t0).TotalSeconds -gt $StopAfterSec)
            if ($quiet) { continue }
            $ans = Get-VhmsAnswer $req $Values $Info ($Scenario -eq 'BadCrc')
            if ($ans.Length -gt 0) { $Sp.Write($ans, 0, $ans.Length) }
        }
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    $sp = New-Object System.IO.Ports.SerialPort $Port, 19200, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
    $sp.Open()
    Write-Host "VHMS simulator di $Port (19200 8N1), skenario $Scenario. Ctrl+C untuk berhenti."
    try { Invoke-VhmsSim $sp $VhmsValues $VhmsInfo $Scenario $StopAfterSec } finally { $sp.Close() }
}
