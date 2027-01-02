# Read only. Which programs and libraries Steam's Crysis starts with. Run: powershell -ExecutionPolicy Bypass -File exe-facts.ps1
param([string]$Root = 'C:\Program Files (x86)\Steam\steamapps\common\Crysis')
$ErrorActionPreference = 'Continue'
function Imports([string]$Path) {
    $b = [IO.File]::ReadAllBytes($Path); $pe = [BitConverter]::ToInt32($b, 0x3C)
    $n = [BitConverter]::ToUInt16($b, $pe + 6); $opt = [BitConverter]::ToUInt16($b, $pe + 20); $x64 = [BitConverter]::ToUInt16($b, $pe + 24) -eq 0x20B
    $sec = @(); for ($i = 0; $i -lt $n; ++$i) { $s = $pe + 24 + $opt + 40 * $i; $sec += , @([Text.Encoding]::ASCII.GetString($b, $s, 8).Trim("`0"), [BitConverter]::ToUInt32($b, $s + 12), [BitConverter]::ToUInt32($b, $s + 8), [BitConverter]::ToUInt32($b, $s + 20), [BitConverter]::ToUInt32($b, $s + 16)) }
    $off = { param($rva) foreach ($s in $sec) { if ($rva -ge $s[1] -and $rva -lt $s[1] + [Math]::Max($s[2], $s[4])) { return [long]$rva - $s[1] + $s[3] } }; return -1 }
    $dir = $pe + 24 + $(if ($x64) { 112 } else { 96 }) + 8
    $names = @(); $at = & $off ([BitConverter]::ToUInt32($b, $dir))
    while ($at -gt 0 -and $at + 20 -lt $b.Length) { $r = [BitConverter]::ToUInt32($b, $at + 12); if (-not $r) { break }; $o = & $off $r; if ($o -lt 0) { break }; $e = $o; while ($b[$e]) { ++$e }; $names += [Text.Encoding]::ASCII.GetString($b, $o, $e - $o); $at += 20 }
    $sig = (Get-AuthenticodeSignature $Path).Status
    "{0}  {1} bytes  x64={2} sig={3} md5={4}`n   sections: {5}`n   imports: {6}" -f $Path.Substring($Root.Length), $b.Length, $x64, $sig, (Get-FileHash $Path -Algorithm MD5).Hash, (($sec | % { $_[0] }) -join ' '), ($names -join ' ')
}
foreach ($bin in 'Bin32', 'Bin64') {
    "== $bin"; (Get-ChildItem "$Root\$bin" -File -ErrorAction SilentlyContinue | % Name) -join ' '
    foreach ($f in 'Crysis.exe', 'CrySystem.dll', 'CryInput.dll') { if (Test-Path "$Root\$bin\$f") { Imports "$Root\$bin\$f" } }
}
'== game folder'; (Get-ChildItem $Root | % Name) -join ' '
'== launch entries Steam knows for Crysis'
$steam = Split-Path (Split-Path (Split-Path $Root)); $info = "$steam\appcache\appinfo.vdf"
if (Test-Path $info) { $t = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($info)); foreach ($m in [regex]::Matches($t, '(?i)bin(32|64)?[\\/][\w ]*crysis\w*\.exe')) { $a = [Math]::Max(0, $m.Index - 60); ($t.Substring($a, [Math]::Min(260, $t.Length - $a)) -replace '[^\x20-\x7E]+', '|') } }
'== running game process right now, if any'
Get-CimInstance Win32_Process -Filter "Name like 'Crysis%'" | % { "$($_.ExecutablePath) :: $($_.CommandLine)" }
