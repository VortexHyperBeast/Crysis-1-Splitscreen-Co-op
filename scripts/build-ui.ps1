param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [string]$SourceGame,
    [string]$Ffdec
)
# Builds the co-op screen into the game's own MultiPlayer menu from UI\MultiPlayer.
# The menu file itself is read from the game paks and never stored in Git.
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
if (-not $SourceGame) { . (Join-Path $PSScriptRoot 'source-game.ps1'); $SourceGame = Get-CrysisSourceGame $repoRoot }
if (-not $Ffdec) { $Ffdec = Join-Path $repoRoot 'runtime\tools\ffdec\ffdec-cli.jar' }
if (-not (Test-Path -LiteralPath $Ffdec)) { throw "JPEXS FFDec was not found: $Ffdec" }
$localJava = Join-Path $repoRoot 'runtime\tools\jre\bin'
if (-not (Get-Command java -ErrorAction SilentlyContinue) -and (Test-Path -LiteralPath (Join-Path $localJava 'java.exe'))) { $env:PATH = "$localJava;$env:PATH" }
if (-not (Get-Command java -ErrorAction SilentlyContinue)) { throw 'Java is required to run FFDec (install it or unpack a JRE into runtime\tools\jre).' }
$work = Join-Path $repoRoot "build\x64-$Configuration\ui"
$output = Join-Path $repoRoot "build\x64-$Configuration\package\CrysisCoop\Game\Libs\UI\FrontEnd\MultiPlayer.gfx"
New-Item -ItemType Directory -Path $work, (Split-Path $output) -Force | Out-Null

Add-Type -AssemblyName System.IO.Compression.FileSystem
$menuPath = 'Libs/UI/FrontEnd/MultiPlayer.swf'
$original = Join-Path $work 'MultiPlayer.original.swf'
$found = $false
# ZPatch1 holds the patched menu and wins over GameData.
foreach ($pak in @('ZPatch1.pak', 'GameData.pak')) {
    $archive = [IO.Compression.ZipFile]::OpenRead((Join-Path $SourceGame "Game\$pak"))
    try {
        $entry = $archive.Entries | Where-Object { $_.FullName -eq $menuPath } | Select-Object -First 1
        if ($entry) { [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $original, $true); $found = $true }
    } finally { $archive.Dispose() }
    if ($found) { break }
}
if (-not $found) { throw "The game paks do not contain $menuPath." }

function Invoke-Ffdec([string[]]$Arguments) {
    $log = & java -jar $Ffdec @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) { $log | Write-Output; throw "FFDec failed: $($Arguments[0])" }
}
$xmlPath = Join-Path $work 'MultiPlayer.xml'
Invoke-Ffdec @('-swf2xml', $original, $xmlPath)
$doc = New-Object Xml.XmlDocument
$doc.PreserveWhitespace = $false
$doc.Load($xmlPath)
$tags = $doc.SelectSingleNode('/swf/tags')

function Get-Character([int]$Id) {
    $node = $tags.SelectSingleNode("item[@characterID='$Id' or @spriteId='$Id' or @buttonId='$Id' or @shapeId='$Id']")
    if (-not $node) { throw "The pinned menu no longer has character $Id." }
    $node
}
$nextId = 1 + (@($doc.SelectNodes('//item/@characterID | //item/@spriteId | //item/@buttonId | //item/@shapeId | //item/@fontId') | ForEach-Object { [int]$_.Value }) | Measure-Object -Maximum).Maximum

function Get-Bits([int[]]$Values) {
    $bits = 0
    foreach ($value in $Values) {
        $magnitude = if ($value -lt 0) { -$value - 1 } else { $value }
        $needed = 1
        while ($magnitude -gt 0) { $needed++; $magnitude = $magnitude -shr 1 }
        if ($value -ne 0 -and $needed -gt $bits) { $bits = $needed }
    }
    $bits
}
function New-Place([int]$Character, [int]$Depth, [double]$X, [double]$Y, [string]$Name, [int]$ClipDepth, [double]$ScaleX = 1) {
    $place = $doc.CreateElement('item')
    $attributes = [ordered]@{ type = 'PlaceObject2Tag'; characterId = $Character; depth = $Depth; forceWriteAsLong = 'true'
        placeFlagHasCharacter = 'true'; placeFlagHasClipActions = 'false'; placeFlagHasClipDepth = $(if ($ClipDepth) { 'true' } else { 'false' })
        placeFlagHasColorTransform = 'false'; placeFlagHasMatrix = 'true'; placeFlagHasName = $(if ($Name) { 'true' } else { 'false' })
        placeFlagHasRatio = 'false'; placeFlagMove = 'false' }
    if ($Name) { $attributes.name = $Name }
    # A mask clips the depths above it up to ClipDepth.
    if ($ClipDepth) { $attributes.clipDepth = $Depth + $ClipDepth }
    foreach ($key in $attributes.Keys) { $place.SetAttribute($key, [string]$attributes[$key]) }
    $tx = [int][Math]::Round($X * 20); $ty = [int][Math]::Round($Y * 20)
    $matrix = $doc.CreateElement('matrix')
    # A horizontal scale (16.16 fixed point) stretches a control, such as a button, to a row's width.
    $scaled = $ScaleX -ne 1
    $scaleBits = if ($scaled) { Get-Bits @([int][Math]::Round($ScaleX * 65536), 65536) } else { 0 }
    foreach ($pair in @(@('type', 'MATRIX'), @('hasRotate', 'false'), @('hasScale', $(if ($scaled) { 'true' } else { 'false' })), @('nRotateBits', '0'), @('nScaleBits', $scaleBits),
            @('nTranslateBits', (Get-Bits @($tx, $ty))), @('translateX', $tx), @('translateY', $ty))) {
        $matrix.SetAttribute($pair[0], [string]$pair[1])
    }
    if ($scaled) {
        $matrix.SetAttribute('scaleX', ([double]([int][Math]::Round($ScaleX * 65536) / 65536)).ToString([Globalization.CultureInfo]::InvariantCulture))
        $matrix.SetAttribute('scaleY', '1.0')
    }
    [void]$place.AppendChild($matrix)
    $place
}
function New-Simple([string]$Type) {
    $node = $doc.CreateElement('item')
    $node.SetAttribute('type', $Type)
    $node.SetAttribute('forceWriteAsLong', 'false')
    $node
}

$layout = Get-Content -LiteralPath (Join-Path $repoRoot 'UI\MultiPlayer\CoopScreen.json') -Raw -Encoding UTF8 | ConvertFrom-Json

$anchor = Get-Character 1400
$labelSprite = $doc.CreateElement('item')
foreach ($pair in @(@('type', 'DefineSpriteTag'), @('forceWriteAsLong', 'true'), @('frameCount', '1'), @('hasEndTag', 'true'))) { $labelSprite.SetAttribute($pair[0], $pair[1]) }
$labelTags = $doc.CreateElement('subTags')
[void]$labelSprite.AppendChild($labelTags)
$depth = 1
foreach ($label in $layout.labels) {
    $text = (Get-Character $label.template).CloneNode($true)
    $id = $nextId++
    $text.SetAttribute('characterID', $id)
    $text.SetAttribute('initialText', $label.text)
    $text.SetAttribute('hasText', 'true')
    $bounds = $text.SelectSingleNode('bounds')
    if ($label.width) { $bounds.SetAttribute('Xmax', [string]([int]$bounds.GetAttribute('Xmin') + 20 * $label.width)) }
    if ($label.height) {
        $bounds.SetAttribute('Ymax', [string]([int]$bounds.GetAttribute('Ymin') + 20 * $label.height))
        $text.SetAttribute('multiline', 'true')
        $text.SetAttribute('wordWrap', 'true')
    }
    $bounds.SetAttribute('nbits', [string](Get-Bits @([int]$bounds.Xmin, [int]$bounds.Xmax, [int]$bounds.Ymin, [int]$bounds.Ymax)))
    [void]$tags.InsertBefore($text, $anchor)
    [void]$labelTags.AppendChild((New-Place $id $depth $label.x $label.y $label.name))
    ++$depth
}
[void]$labelTags.AppendChild((New-Simple 'ShowFrameTag'))
$labelId = $nextId++
$labelSprite.SetAttribute('spriteId', $labelId)
[void]$tags.InsertBefore($labelSprite, $anchor)
# The wrapper tints its Colorset child like every other menu label.
$wrapper = (Get-Character 1256).CloneNode($true)
$wrapperId = $nextId++
$wrapper.SetAttribute('spriteId', $wrapperId)
$wrapper.SelectSingleNode("subTags/item[@name='Colorset']").SetAttribute('characterId', $labelId)
[void]$tags.InsertBefore($wrapper, $anchor)

$controls = @($layout.controls) + @([pscustomobject]@{ character = $wrapperId; x = 0; y = 0; name = 'Labels' })
$screenTags = $anchor.SelectSingleNode('subTags')
$actions = @($screenTags.SelectNodes("item[@type='DoActionTag']"))
$frameLabel = $screenTags.SelectSingleNode("item[@type='FrameLabelTag']")
if ($actions.Count -ne 2 -or -not $frameLabel) { throw 'The pinned Create Game screen no longer matches.' }
$screenTags.RemoveAll()
[void]$screenTags.AppendChild($actions[0])
[void]$screenTags.AppendChild($frameLabel)
$depth = 1
foreach ($control in $controls) {
    [void]$screenTags.AppendChild((New-Place $control.character $depth $control.x $control.y $control.name (2 * [int]$control.masks) $(if ($control.scaleX) { [double]$control.scaleX } else { 1 })))
    $depth += 2
}
[void]$screenTags.AppendChild((New-Simple 'ShowFrameTag'))
[void]$screenTags.AppendChild($actions[1])
[void]$screenTags.AppendChild((New-Simple 'ShowFrameTag'))

# Widens parts of an original control in place (a dropdown's backgrounds and
# hit area), leaving its text unscaled.
foreach ($stretch in @($layout.stretch)) {
    if (-not $stretch) { continue }
    $sprite = Get-Character $stretch.sprite
    foreach ($character in $stretch.characters) {
        $matrix = $sprite.SelectSingleNode("subTags/item[@characterId='$character']/matrix")
        if (-not $matrix -or $matrix.GetAttribute('hasScale') -ne 'true') { throw "The pinned menu no longer scales character $character in $($stretch.sprite)." }
        $scale = [double]::Parse($matrix.GetAttribute('scaleX'), [Globalization.CultureInfo]::InvariantCulture) * $stretch.scaleX
        $matrix.SetAttribute('scaleX', ([double]([int][Math]::Round($scale * 65536) / 65536)).ToString([Globalization.CultureInfo]::InvariantCulture))
        $matrix.SetAttribute('nScaleBits', [string](Get-Bits @([int][Math]::Round($scale * 65536), [int][Math]::Round([double]::Parse($matrix.GetAttribute('scaleY'), [Globalization.CultureInfo]::InvariantCulture) * 65536))))
    }
}

$settings = New-Object Xml.XmlWriterSettings
$settings.Encoding = New-Object Text.UTF8Encoding($false)
$settings.Indent = $true
$writer = [Xml.XmlWriter]::Create((Join-Path $work 'MultiPlayer.coop.xml'), $settings)
try { $doc.Save($writer) } finally { $writer.Dispose() }
$layoutSwf = Join-Path $work 'MultiPlayer.layout.swf'
Invoke-Ffdec @('-xml2swf', (Join-Path $work 'MultiPlayer.coop.xml'), $layoutSwf)

# FFDec compiles the scripts into the slots they replace.
$scripts = Join-Path $work 'scripts'
if (Test-Path -LiteralPath $scripts) { Remove-Item -LiteralPath $scripts -Recurse -Force }
$slots = @{
    'DefineSprite_1400\frame_2\DoAction.as' = 'UI\MultiPlayer\CoopScreen.as'
    'DefineButton2_1353\BUTTONCONDACTION on(release).as' = 'UI\MultiPlayer\CoopButton.as'
}
foreach ($slot in $slots.Keys) {
    $target = Join-Path $scripts $slot
    New-Item -ItemType Directory -Path (Split-Path $target) -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $repoRoot $slots[$slot]) -Destination $target
}
$built = Join-Path $work 'MultiPlayer.swf'
Invoke-Ffdec @('-importScript', $layoutSwf, $built, $scripts)
Copy-Item -LiteralPath $built -Destination $output -Force
Write-Output "Menu: $output"
