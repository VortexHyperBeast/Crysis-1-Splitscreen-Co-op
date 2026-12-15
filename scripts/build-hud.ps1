param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [string]$SourceGame,
    [string]$Ffdec
)
# Builds the downed-player panel from the game's own combat area warning
# (HUD_Area_Warning). Its text fields get variables the mod fills, so every
# animated copy of a line shows the same text. The game file is read from the
# paks and never stored in Git.
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
if (-not $SourceGame) { . (Join-Path $PSScriptRoot 'source-game.ps1'); $SourceGame = Get-CrysisSourceGame $repoRoot }
if (-not $Ffdec) { $Ffdec = Join-Path $repoRoot 'runtime\tools\ffdec\ffdec-cli.jar' }
if (-not (Test-Path -LiteralPath $Ffdec)) { throw "JPEXS FFDec was not found: $Ffdec" }
if (-not (Get-Command java -ErrorAction SilentlyContinue)) { throw 'Java is required to run FFDec.' }
$work = Join-Path $repoRoot "build\x64-$Configuration\hud"
$output = Join-Path $repoRoot "build\x64-$Configuration\package\CrysisCoop\Game\Libs\UI\HUD_CoopDowned.gfx"
New-Item -ItemType Directory -Path $work, (Split-Path $output) -Force | Out-Null

Add-Type -AssemblyName System.IO.Compression.FileSystem
$sourcePath = 'Libs/UI/HUD_Area_Warning.gfx'
$original = Join-Path $work 'HUD_Area_Warning.swf'
$found = $false
foreach ($pak in @('ZPatch1.pak', 'GameData.pak')) {
    $archive = [IO.Compression.ZipFile]::OpenRead((Join-Path $SourceGame "Game\$pak"))
    try {
        $entry = $archive.Entries | Where-Object { $_.FullName -eq $sourcePath } | Select-Object -First 1
        if ($entry) { [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $original, $true); $found = $true }
    } finally { $archive.Dispose() }
    if ($found) { break }
}
if (-not $found) { throw "The game paks do not contain $sourcePath." }

function Invoke-Ffdec([string[]]$Arguments) {
    $log = & java -jar $Ffdec @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) { $log | Write-Output; throw "FFDec failed: $($Arguments[0])" }
}
$xmlPath = Join-Path $work 'HUD_Area_Warning.xml'
Invoke-Ffdec @('-swf2xml', $original, $xmlPath)
$doc = New-Object Xml.XmlDocument
$doc.PreserveWhitespace = $false
$doc.Load($xmlPath)

# Text field -> the variable it shows: the WARNING heading (every frame of its
# animation), the RETURN TO COMBAT AREA body and the GO BACK line.
$fields = [ordered]@{ '@ui_WARNING' = '_root.CoopTitle'; '@ui_RETURN' = '_root.CoopBody'; '@ui_GO_BACK' = '_root.CoopStatus' }
foreach ($text in $fields.Keys) {
    $nodes = @($doc.SelectNodes("//item[@type='DefineEditTextTag' and @initialText='$text']"))
    if ($nodes.Count -eq 0) { throw "The pinned combat area warning no longer has $text." }
    foreach ($node in $nodes) {
        $node.SetAttribute('variableName', $fields[$text])
        $node.SetAttribute('initialText', '')
    }
}

$settings = New-Object Xml.XmlWriterSettings
$settings.Encoding = New-Object Text.UTF8Encoding($false)
$settings.Indent = $true
$coopXml = Join-Path $work 'HUD_CoopDowned.xml'
$writer = [Xml.XmlWriter]::Create($coopXml, $settings)
try { $doc.Save($writer) } finally { $writer.Dispose() }
$built = Join-Path $work 'HUD_CoopDowned.swf'
Invoke-Ffdec @('-xml2swf', $coopXml, $built)
Copy-Item -LiteralPath $built -Destination $output -Force
Write-Output "Downed HUD: $output"
