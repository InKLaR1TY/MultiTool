$ErrorActionPreference = 'Stop'

function New-MarkBitmap([int]$Size) {
    $bitmap = [IO.MemoryStream]::new()
    $writer = [IO.BinaryWriter]::new($bitmap)
    try {
        $maskStride = [int]([Math]::Ceiling($Size / 32.0) * 4)
        $writer.Write([uint32]40)
        $writer.Write([int]$Size)
        $writer.Write([int]($Size * 2))
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]0)
        $writer.Write([uint32]($Size * $Size * 4 + $maskStride * $Size))
        $writer.Write([int]0)
        $writer.Write([int]0)
        $writer.Write([uint32]0)
        $writer.Write([uint32]0)

        $mask = [byte[]]::new($maskStride * $Size)
        for ($row = 0; $row -lt $Size; $row++) {
            for ($column = 0; $column -lt $Size; $column++) {
                $coverage = 0
                for ($dy = 0; $dy -lt 4; $dy++) {
                    for ($dx = 0; $dx -lt 4; $dx++) {
                        $x = ($column + ($dx + 0.5) / 4) * 32 / $Size
                        $y = (32 - ($row + ($dy + 0.5) / 4) * 32 / $Size)
                        $stem = ($x -ge 4 -and $x -lt 10) -or ($x -ge 22 -and $x -lt 28)
                        $peak = [Math]::Abs($x - 16) + $y
                        $middle = $x -ge 8 -and $x -lt 24 -and $peak -ge 14 -and $peak -lt 22
                        if ($y -ge 5 -and $y -lt 27 -and ($stem -or $middle)) {
                            $coverage++
                        }
                    }
                }
                if ($coverage -eq 0) {
                    $offset = $row * $maskStride + ($column -shr 3)
                    $mask[$offset] = $mask[$offset] -bor (128 -shr ($column -band 7))
                }
                $writer.Write([byte]255)
                $writer.Write([byte]77)
                $writer.Write([byte]124)
                $writer.Write([byte][Math]::Round($coverage * 255 / 16.0))
            }
        }
        $writer.Write($mask)
        return ,$bitmap.ToArray()
    } finally {
        $writer.Dispose()
    }
}

$sizes = @(16, 24, 32, 48, 64, 128)
$images = foreach ($size in $sizes) { ,(New-MarkBitmap $size) }
$icon = Join-Path (Split-Path -Parent $PSScriptRoot) 'assets\icons\multitool.ico'
$stream = [IO.File]::Open($icon, [IO.FileMode]::Create)
$writer = [IO.BinaryWriter]::new($stream)
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$sizes.Count)
    $offset = 6 + 16 * $sizes.Count
    for ($index = 0; $index -lt $sizes.Count; $index++) {
        $writer.Write([byte]$sizes[$index])
        $writer.Write([byte]$sizes[$index])
        $writer.Write([byte]0)
        $writer.Write([byte]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$images[$index].Length)
        $writer.Write([uint32]$offset)
        $offset += $images[$index].Length
    }
    foreach ($image in $images) {
        $writer.Write([byte[]]$image)
    }
} finally {
    $writer.Dispose()
}
