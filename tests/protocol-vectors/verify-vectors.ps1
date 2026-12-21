<#
.SYNOPSIS
    Verifica los vectores normativos del protocolo v1 (Fase 1).

.DESCRIPTION
    1. Construye el mensaje TRACKING de ejemplo campo a campo según shared/protocols/PROTOCOL.md §7
       usando BinaryWriter (little-endian) y lo compara con tracking_v1.hex.
    2. Comprueba que el bloque hexadecimal publicado en PROTOCOL.md es idéntico al archivo .hex.
    Las pruebas C++ y Kotlin de la Fase 2 usarán el mismo archivo .hex.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tests\protocol-vectors\verify-vectors.ps1
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Resolve-Path (Join-Path $here '..\..')
$failures = 0

function ConvertFrom-HexText {
    param([string]$Text)
    $clean = ($Text -replace '[^0-9A-Fa-f]', '')
    if ($clean.Length % 2 -ne 0) { throw 'Longitud hexadecimal impar' }
    $bytes = New-Object byte[] ($clean.Length / 2)
    for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = [Convert]::ToByte($clean.Substring($i * 2, 2), 16) }
    return , $bytes
}

function Format-Hex16 {
    param([byte[]]$Bytes)
    $lines = @()
    for ($i = 0; $i -lt $Bytes.Length; $i += 16) {
        $n = [Math]::Min(16, $Bytes.Length - $i)
        $lines += (($Bytes[$i..($i + $n - 1)] | ForEach-Object { $_.ToString('X2') }) -join ' ')
    }
    return ($lines -join "`n")
}

function Write-Result {
    param([string]$Name, [bool]$Pass, [string]$Detail = '')
    if ($Pass) { Write-Host "  PASS  $Name" -ForegroundColor Green }
    else { Write-Host "  FAIL  $Name  $Detail" -ForegroundColor Red; $script:failures++ }
}

Write-Host 'Vectores del protocolo Cardboard Racing VR v1' -ForegroundColor Cyan

# --- 1. Construcción campo a campo del mensaje TRACKING -------------------------------------
$payload = New-Object System.IO.MemoryStream
$pw = New-Object System.IO.BinaryWriter($payload)
$pw.Write([uint64]123456789012345)          # sampleTimeNs
$h = [single]0.70710677
$pw.Write([single]0); $pw.Write($h); $pw.Write([single]0); $pw.Write($h)   # orientation x,y,z,w
$pw.Write([single]0); $pw.Write([single]1.5); $pw.Write([single]0)          # angularVelocity
$pw.Write([uint32]3)                        # trackingFlags: válido | giroscopio calibrado
$pw.Write([uint32]42)                       # lastPresentedFrameIndex
$pw.Write([uint16]400)                      # sampleRateHz
$pw.Write([uint16]0)                        # reservado
$pw.Flush()
$payloadBytes = $payload.ToArray()

$msg = New-Object System.IO.MemoryStream
$mw = New-Object System.IO.BinaryWriter($msg)
$mw.Write([uint32]0x52565243)               # magic "CRVR"
$mw.Write([byte]1)                          # version
$mw.Write([byte]0x20)                       # type TRACKING
$mw.Write([uint16]0)                        # flags
$mw.Write([uint32]7)                        # seq
$mw.Write([uint32]$payloadBytes.Length)     # payloadLen
$mw.Write($payloadBytes)
$mw.Flush()
$built = $msg.ToArray()

Write-Result 'payload TRACKING = 48 bytes' ($payloadBytes.Length -eq 48) "obtenido $($payloadBytes.Length)"
Write-Result 'mensaje TRACKING = 64 bytes' ($built.Length -eq 64) "obtenido $($built.Length)"
Write-Result 'magic en memoria = "CRVR"' ([Text.Encoding]::ASCII.GetString($built, 0, 4) -eq 'CRVR')

$vectorFile = Join-Path $here 'tracking_v1.hex'
$vector = ConvertFrom-HexText (Get-Content -LiteralPath $vectorFile -Raw)
$same = ($built.Length -eq $vector.Length) -and (-not (Compare-Object $built $vector -SyncWindow 0))
Write-Result 'construido == tracking_v1.hex' $same ("`nconstruido:`n" + (Format-Hex16 $built))

# --- 2. El bloque publicado en PROTOCOL.md coincide con el archivo -----------------------------
$spec = Get-Content -LiteralPath (Join-Path $repo 'shared\protocols\PROTOCOL.md') -Raw -Encoding UTF8
$m = [regex]::Match($spec, 'Vector de prueba normativo `TRACKING`[\s\S]*?```\s*([\s\S]*?)```')
if (-not $m.Success) {
    Write-Result 'bloque hex encontrado en PROTOCOL.md' $false 'no se encontró'
} else {
    $docBytes = ConvertFrom-HexText $m.Groups[1].Value
    $sameDoc = ($docBytes.Length -eq $vector.Length) -and (-not (Compare-Object $docBytes $vector -SyncWindow 0))
    Write-Result 'PROTOCOL.md == tracking_v1.hex' $sameDoc
}

# --- 3. Decodificación inversa (lectura) --------------------------------------------------------
$r = New-Object System.IO.BinaryReader((New-Object System.IO.MemoryStream(, $vector)))
$magic = $r.ReadUInt32(); $ver = $r.ReadByte(); $type = $r.ReadByte(); $null = $r.ReadUInt16()
$seq = $r.ReadUInt32(); $len = $r.ReadUInt32(); $ts = $r.ReadUInt64()
$q = @($r.ReadSingle(), $r.ReadSingle(), $r.ReadSingle(), $r.ReadSingle())
$norm = [Math]::Sqrt(($q | ForEach-Object { $_ * $_ } | Measure-Object -Sum).Sum)
Write-Result 'lectura: cabecera' (($magic -eq 0x52565243) -and ($ver -eq 1) -and ($type -eq 0x20) -and ($seq -eq 7) -and ($len -eq 48))
Write-Result 'lectura: timestamp' ($ts -eq 123456789012345)
Write-Result 'lectura: cuaternión unitario' ([Math]::Abs($norm - 1.0) -lt 1e-6) "norma $norm"

Write-Host ''
if ($failures -eq 0) { Write-Host 'Todos los vectores son correctos.' -ForegroundColor Green; exit 0 }
Write-Host "$failures comprobación(es) fallida(s)." -ForegroundColor Red
exit 1
