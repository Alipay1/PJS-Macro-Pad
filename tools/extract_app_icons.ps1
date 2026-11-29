param([string]$OutputDirectory = (Join-Path $PSScriptRoot '../examples/software-deck/macropad-apps'))
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
if (-not ('MacroPadIcons' -as [type])) {
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class MacroPadIcons {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern uint PrivateExtractIconsW(string file, int index, int width, int height, out IntPtr icon, out uint id, uint count, uint flags);
    [DllImport("user32.dll")] public static extern bool DestroyIcon(IntPtr icon);
}
"@
}
$pf = $env:ProgramFiles
$office = Join-Path $pf 'Microsoft Office/root/Office16'
$paths = [ordered]@{
    altium     = (Get-ChildItem "$pf/Altium/*/X2.exe" | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
    solidcraft = "$pf/SolidCraft/solidcraft.exe"
    kicad      = (Get-ChildItem "$pf/KiCad/*/bin/kicad.exe" | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
    word       = "$office/WINWORD.EXE"
    powerpoint = "$office/POWERPNT.EXE"
    excel      = "$office/EXCEL.EXE"
}
$dir = (New-Item -ItemType Directory -Force $OutputDirectory).FullName
foreach ($name in $paths.Keys) {
    $exe = Get-Item -LiteralPath $paths[$name]
    $handle = [IntPtr]::Zero; $id = [uint32]0
    if ([MacroPadIcons]::PrivateExtractIconsW($exe.FullName, 0, 64, 64, [ref]$handle, [ref]$id, 1, 0) -ne 1 -or $handle -eq [IntPtr]::Zero) { throw "Missing application icon: $exe" }
    try {
        $icon = [Drawing.Icon]::FromHandle($handle)
        $bmp = $icon.ToBitmap()
        try { $bmp.Save((Join-Path $dir "$name.png"), [Drawing.Imaging.ImageFormat]::Png) } finally { $bmp.Dispose(); $icon.Dispose() }
    } finally { [void][MacroPadIcons]::DestroyIcon($handle) }
    Write-Output ("{0}.png <- {1} ({2})" -f $name, $exe.FullName, $exe.VersionInfo.ProductVersion)
}
