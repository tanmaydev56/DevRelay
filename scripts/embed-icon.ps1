# Puts assets/devrelay.ico into the exe as icon group 1. Blood 0.0.26 cannot link .res files.
param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$Icon)
$ErrorActionPreference = 'Stop'
Add-Type -Namespace DevRelay -Name Res -MemberDefinition @'
[DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] public static extern IntPtr BeginUpdateResourceW(string file, bool deleteExisting);
[DllImport("kernel32", SetLastError = true)] public static extern bool UpdateResourceW(IntPtr h, IntPtr type, IntPtr name, ushort lang, byte[] data, int size);
[DllImport("kernel32", SetLastError = true)] public static extern bool EndUpdateResourceW(IntPtr h, bool discard);
'@
$ico = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Icon).Path)
$count = [BitConverter]::ToUInt16($ico, 4)
$h = [DevRelay.Res]::BeginUpdateResourceW((Resolve-Path -LiteralPath $Exe).Path, $false)
if ($h -eq [IntPtr]::Zero) { throw 'Could not open the exe. Is it running?' }
$group = New-Object System.Collections.Generic.List[byte]
$group.AddRange([byte[]]$ico[0..5])
for ($i = 0; $i -lt $count; $i++) {
    $entry = 6 + 16 * $i
    $size = [BitConverter]::ToInt32($ico, $entry + 8)
    $image = New-Object byte[] $size
    [Array]::Copy($ico, [BitConverter]::ToInt32($ico, $entry + 12), $image, 0, $size)
    if (-not [DevRelay.Res]::UpdateResourceW($h, [IntPtr]3, [IntPtr]($i + 1), 0, $image, $size)) { throw 'Could not add an icon image.' }
    $group.AddRange([byte[]]$ico[$entry..($entry + 11)])
    $group.AddRange([BitConverter]::GetBytes([uint16]($i + 1)))
}
$g = $group.ToArray()
if (-not [DevRelay.Res]::UpdateResourceW($h, [IntPtr]14, [IntPtr]1, 0, $g, $g.Length)) { throw 'Could not add the icon group.' }
if (-not [DevRelay.Res]::EndUpdateResourceW($h, $false)) { throw 'Could not write the icon.' }
