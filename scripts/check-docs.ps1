<#
.SYNOPSIS
Keeps the documentation tiers consistent with the repository.

.DESCRIPTION
Errors (exit code 1):
  - relative Markdown links that do not resolve;
  - backticked repository paths (Code/..., scripts/..., cmake/..., UI/..., Mod/..., Docs/...) that do not exist;
  - backticked source file names (*.cpp, *.h, *.cmake, *.ps1) that exist nowhere in the repository;
  - a source file in Code/ or cmake/ that the code map in Docs/Architecture.md does not name;
  - a node conversion in the generator's ConvertFlowGraph table that Docs/Generator.md does not list;
  - a live reference, ADR, spec, or research topic missing from its index;
  - invalid ADR/spec metadata or structure, or a new subsystem without an approved spec.
Warnings (errors with -Strict):
  - backticked code symbols (C-prefixed classes, Coop* identifiers, Coop:* flow nodes, -coop_* flags,
    Type::Member) that appear nowhere in the mod sources or the pinned SDK reference checkout;
  - history in documents (dates, mod version numbers, line numbers, "fixed in"/"previously"/"formerly");
  - documents over their size budget (15 KB): move detail out or split.

-Quiet prints nothing when everything passes (used by build.ps1).
#>
[CmdletBinding()]
param(
    [switch]$Strict,
    [switch]$Quiet
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$docsDir = Join-Path $root 'Docs'
$liveDocs = @(Get-ChildItem -LiteralPath $docsDir -Filter '*.md' -File)
$topicDirs = @('adr', 'specs', 'research') | ForEach-Object { Join-Path $docsDir $_ }
$topicDocs = @(foreach ($dir in $topicDirs) {
    if (Test-Path -LiteralPath $dir) { Get-ChildItem -LiteralPath $dir -Filter '*.md' -File -Recurse }
})
$docs = @($liveDocs.FullName) + @($topicDocs.FullName)

$errors = New-Object System.Collections.Generic.List[string]
$warnings = New-Object System.Collections.Generic.List[string]
function Read-Text([string]$path) { return [System.IO.File]::ReadAllText($path) }
function Test-Contains([string]$text, [string]$needle) { return $text.IndexOf($needle, [System.StringComparison]::Ordinal) -ge 0 }

function Test-DocBudget([string]$path, [string]$label, [int]$maxLines, [int]$maxBytes) {
    $lines = [System.IO.File]::ReadAllLines($path)
    $bytes = (Get-Item -LiteralPath $path).Length
    if ($lines.Count -gt $maxLines -or $bytes -gt $maxBytes) {
        $errors.Add("${label}: $($lines.Count) lines and $bytes bytes exceed the budget of $maxLines lines and $maxBytes bytes")
    }
    if ($lines | Where-Object Length -gt 600 | Select-Object -First 1) {
        $errors.Add("${label}: lines must be at most 600 characters")
    }
}

function Read-DocRecords([hashtable]$schema) {
    $dir = Join-Path $docsDir $schema.Directory
    $indexPath = Join-Path $dir 'README.md'
    $indexLabel = "Docs/$($schema.Directory)/README.md"
    $indexRows = @{}
    if (Test-Path -LiteralPath $indexPath -PathType Leaf) {
        Test-DocBudget $indexPath $indexLabel $schema.IndexLines $schema.IndexBytes
        foreach ($line in [System.IO.File]::ReadAllLines($indexPath)) {
            $row = [regex]::Match($line, '^\|\s*\[([^\]]+)\]\((\d{4}-[a-z0-9-]+\.md)\)\s*\|.*?\|\s*`([^`]+)`\s*\|')
            if (-not $row.Success) { continue }
            $filename = $row.Groups[2].Value
            if ($indexRows.ContainsKey($filename)) { $errors.Add("${indexLabel}: duplicate entry for '$filename'") }
            $indexRows[$filename] = $row
        }
    } else {
        $errors.Add("Missing index '$indexLabel'")
    }
    if (-not (Test-Path -LiteralPath (Join-Path $dir '0000-template.md') -PathType Leaf)) {
        $errors.Add("Missing template 'Docs/$($schema.Directory)/0000-template.md'")
    }
    if (-not (Test-Path -LiteralPath $dir -PathType Container)) { return }

    $ids = @{}
    foreach ($file in Get-ChildItem -LiteralPath $dir -Filter '*.md' -File) {
        if ($file.Name -in @('README.md', '0000-template.md')) { continue }
        $label = "Docs/$($schema.Directory)/$($file.Name)"
        if ($file.Name -cnotmatch '^(\d{4})-[a-z0-9]+(?:-[a-z0-9]+)*\.md$') {
            $errors.Add("${label}: filename must match NNNN-kebab-case.md")
            continue
        }
        $id = "$($schema.Prefix)-$($Matches[1])"
        if ($ids.ContainsKey($id)) { $errors.Add("${label}: duplicate record ID '$id'") }
        $ids[$id] = $true
        Test-DocBudget $file.FullName $label $schema.MaxLines $schema.MaxBytes

        $text = Read-Text $file.FullName
        $frontmatter = [regex]::Match($text, '\A---\r?\n(.*?)\r?\n---(?=\r?\n|$)', 'Singleline')
        $fields = @{}
        if ($frontmatter.Success) {
            foreach ($line in $frontmatter.Groups[1].Value -split '\r?\n') {
                if ($line -match '^([a-z_]+):\s*(.*?)\s*$') {
                    $key = $Matches[1]
                    if ($fields.ContainsKey($key)) { $errors.Add("${label}: duplicate frontmatter field '$key'") }
                    $fields[$key] = $Matches[2].Trim('"', "'")
                }
            }
        } else {
            $errors.Add("${label}: missing or unclosed frontmatter")
        }
        if ($fields['id'] -cne $id) { $errors.Add("${label}: id must be '$id'") }
        if ([string]::IsNullOrWhiteSpace($fields['title'])) { $errors.Add("${label}: missing title") }
        $status = $fields['status']
        if ($schema.Statuses -cnotcontains $status) { $errors.Add("${label}: invalid status '$status'") }
        $date = [datetime]::MinValue
        if (-not [datetime]::TryParseExact($fields[$schema.DateField], 'yyyy-MM-dd', [cultureinfo]::InvariantCulture, 'None', [ref]$date)) {
            $errors.Add("${label}: $($schema.DateField) must be a valid YYYY-MM-DD date")
        }
        if (-not (($text -split '\r?\n' | Select-Object -First 25) -cmatch '^## TL;DR\s*$')) {
            $errors.Add("${label}: '## TL;DR' must appear within the first 25 lines")
        }
        foreach ($section in $schema.Sections) {
            if ($text -cnotmatch ('(?m)^## ' + [regex]::Escape($section) + '[ \t]*\r?$')) {
                $errors.Add("${label}: missing '## $section' section")
            }
        }
        if (-not $indexRows.ContainsKey($file.Name)) {
            $errors.Add("${indexLabel}: missing index entry for '$($file.Name)'")
        } else {
            $row = $indexRows[$file.Name]
            if ($row.Groups[1].Value -cne $id -or $row.Groups[3].Value -cne $status) {
                $errors.Add("${indexLabel}: ID or status for '$($file.Name)' differs from the record")
            }
            $indexRows.Remove($file.Name)
        }
        [pscustomobject]@{ Id = $id; Status = $status; Label = $label; Fields = $fields }
    }
    foreach ($filename in $indexRows.Keys) { $errors.Add("${indexLabel}: unexpected record '$filename'") }
}

function Read-DocList([string]$value, [string]$label, [string]$key) {
    if ($value -notmatch '^\[(.*)\]$') {
        $errors.Add("${label}: '$key' must be an inline list")
        return
    }
    foreach ($item in $Matches[1] -split ',') {
        $entry = $item.Trim().Trim('"', "'")
        if ($entry) { $entry }
    }
}

# Text the symbols are looked up in: mod sources plus, when checked out, the pinned SDK.
$sourceRoots = @('Code', 'cmake', 'UI', 'Mod', 'scripts') | ForEach-Object { Join-Path $root $_ }
$sdk = Join-Path $root 'research\repos\c1-mod-sdk\Code'
if (Test-Path $sdk) { $sourceRoots += $sdk }
$extensions = @('.cpp', '.h', '.in', '.rc', '.cmake', '.as', '.json', '.lua', '.ps1', '.cmd', '.txt', '.manifest')
$builder = New-Object System.Text.StringBuilder
$fileNames = @{}
foreach ($dir in $sourceRoots) {
    if (-not (Test-Path $dir)) { continue }
    foreach ($file in Get-ChildItem -Path $dir -Recurse -File) {
        $fileNames[$file.Name.ToLowerInvariant()] = $true
        if ($extensions -contains $file.Extension.ToLowerInvariant()) { [void]$builder.AppendLine((Read-Text $file.FullName)) }
    }
}
[void]$builder.AppendLine((Read-Text (Join-Path $root 'CMakeLists.txt')))
$corpus = $builder.ToString()

# --- Per-document checks -------------------------------------------------------------------
$pathRoots = '^(Code|scripts|cmake|UI|Mod|Docs|research)[/\\]'
$symbolPattern = '^(C[A-Z][A-Za-z0-9_]+|Coop[A-Z][A-Za-z0-9_]*|Coop:[A-Za-z]+|-coop_[a-z_]+|[A-Za-z_][A-Za-z0-9_]*::[A-Za-z_][A-Za-z0-9_]*)$'
$historyPatterns = @(
    @{ Pattern = '\b20\d\d-\d\d-\d\d\b'; What = 'date' },
    @{ Pattern = '\b0\.\d+\.\d+\.\d+\b'; What = 'mod version number' },
    @{ Pattern = '\.(cpp|h|lua|cmake|ps1|as):\d+'; What = 'line number' },
    @{ Pattern = '(?i)\b(fixed in|was fixed|previously|formerly|used to)\b'; What = 'history wording' }
)

foreach ($doc in $docs) {
    $relativeDoc = $doc.Substring($root.Length + 1)
    $docDir = Split-Path -Parent $doc
    $text = Read-Text $doc
    $prose = [regex]::Replace($text, '(?ms)^```.*?^```', '')   # fenced blocks hold commands

    if ($docDir -eq $docsDir) {
        $budget = 15000
        $size = [System.Text.Encoding]::UTF8.GetByteCount($text)
        if ($size -gt $budget) { $warnings.Add("${relativeDoc}: $size bytes, over the $budget byte budget") }

        $unquoted = [regex]::Replace($prose, '"[^"\r\n]*"', '')   # quoted words are examples of what not to write
        foreach ($h in $historyPatterns) {
            foreach ($m in [regex]::Matches($unquoted, $h.Pattern)) { $warnings.Add("${relativeDoc}: $($h.What) '$($m.Value)'") }
        }
    }

    $linkText = [regex]::Replace($prose, '`[^`\r\n]+`', '')     # links shown as inline code are examples
    foreach ($m in [regex]::Matches($linkText, '\[[^\]]*\]\(([^)\s]+)\)')) {
        $target = $m.Groups[1].Value
        if ($target -match '^(https?:|mailto:|#)') { continue }
        if (-not (Test-Path -LiteralPath (Join-Path $docDir (($target -split '#')[0])))) { $errors.Add("${relativeDoc}: broken link '$target'") }
    }

    foreach ($m in [regex]::Matches($prose, '`([^`\r\n]+)`')) {
        $token = $m.Groups[1].Value.Trim()
        if ($token -match '[<>*]|\.\.\.|…|\s') { continue }

        if ($token -cmatch $pathRoots) {
            if (-not (Test-Path (Join-Path $root $token.TrimEnd('/', '\')))) { $errors.Add("${relativeDoc}: missing path '$token'") }
            continue
        }
        if ($token -match '^[A-Za-z0-9_.-]+\.(cpp|h|cmake|ps1)$') {
            if (-not $fileNames.ContainsKey($token.ToLowerInvariant()) -and -not (Test-Path (Join-Path $root $token))) {
                $errors.Add("${relativeDoc}: missing file '$token'")
            }
            continue
        }
        $symbol = $token -replace '\(\)$', ''
        if ($symbol -cmatch $symbolPattern -and $symbol -notmatch '^std::') {
            $needle = $symbol.TrimStart('-')
            $found = Test-Contains $corpus $needle
            if (-not $found -and $needle -match '::') {
                # Defined as Class::Member in one file, called as Member() elsewhere.
                $parts = $needle -split '::'
                $found = (Test-Contains $corpus $parts[0]) -and (Test-Contains $corpus $parts[-1])
            }
            if (-not $found) { $warnings.Add("${relativeDoc}: symbol not found in sources '$token'") }
        }
    }
}

# --- Repository-wide checks ----------------------------------------------------------------
$index = Read-Text (Join-Path $docsDir 'README.md')
foreach ($file in $liveDocs) {
    if ($file.Name -eq 'README.md') { continue }
    if (-not (Test-Contains $index "($($file.Name))")) { $errors.Add("Docs\README.md: index does not list $($file.Name)") }
}

# Architectural decisions, subsystem specs, and their evidence have separate reading budgets.
$adrs = @(Read-DocRecords @{
    Directory = 'adr'; Prefix = 'ADR'; DateField = 'date'
    Statuses = @('Proposed', 'Accepted', 'Superseded', 'Deprecated')
    Sections = @('Decision', 'Evidence', 'Consequences')
    MaxLines = 120; MaxBytes = 10240; IndexLines = 50; IndexBytes = 4096
})
$specs = @(Read-DocRecords @{
    Directory = 'specs'; Prefix = 'SPEC'; DateField = 'updated'
    Statuses = @('Draft', 'Approved', 'Implemented', 'Deprecated')
    Sections = @('Authority Split', 'Engine Behavior & Evidence', 'Verification Criteria')
    MaxLines = 200; MaxBytes = 18432; IndexLines = 60; IndexBytes = 5120
})
$claimedCode = @{}
foreach ($spec in $specs) {
    foreach ($ref in (Read-DocList $spec.Fields['adrs'] $spec.Label 'adrs')) {
        if ($adrs.Id -cnotcontains $ref) { $errors.Add("$($spec.Label): unknown ADR '$ref'") }
    }
    foreach ($path in (Read-DocList $spec.Fields['code'] $spec.Label 'code')) {
        if ($path -cnotmatch '^Code/(?:[\w.-]+/)*[\w.-]+$' -or ($path -split '/') -match '^\.{1,2}$') {
            $errors.Add("$($spec.Label): invalid code path '$path'")
            continue
        }
        if ($spec.Status -eq 'Implemented' -and -not (Test-Path -LiteralPath (Join-Path $root $path))) {
            $errors.Add("$($spec.Label): implemented code path '$path' does not exist")
        }
        if ($spec.Status -in @('Approved', 'Implemented')) { $claimedCode[$path] = $true }
    }
}

$researchIndexPath = Join-Path $docsDir 'Research.md'
if (Test-Path -LiteralPath $researchIndexPath -PathType Leaf) {
    Test-DocBudget $researchIndexPath 'Docs/Research.md' 100 8192
    $researchIndex = Read-Text $researchIndexPath
    $researchDir = Join-Path $docsDir 'research'
    if (Test-Path -LiteralPath $researchDir -PathType Container) {
        foreach ($file in Get-ChildItem -LiteralPath $researchDir -Filter '*.md' -File) {
            $link = '\]\(research/' + [regex]::Escape($file.Name) + '(?:#[^)]*)?\)'
            if ($researchIndex -notmatch $link) { $errors.Add("Docs/Research.md: missing link to 'research/$($file.Name)'") }
            if ($file.Name -match '^spec(\d{4})-progress\.md$') {
                $specId = "SPEC-$($Matches[1])"
                Test-DocBudget $file.FullName "Docs/research/$($file.Name)" 80 6144
                if ($specs | Where-Object { $_.Id -eq $specId -and $_.Status -eq 'Implemented' }) {
                    $errors.Add("Docs/research/$($file.Name): remove the temporary tracker for implemented $specId")
                }
            }
        }
    }
} else {
    $errors.Add("Missing index 'Docs/Research.md'")
}

# Every source file has a line in the code map, so a new file cannot appear undocumented.
$architecture = Read-Text (Join-Path $docsDir 'Architecture.md')
$codeDir = Join-Path $root 'Code'
$legacySubsystems = @('Levels') # Already covered by Generator.md.
foreach ($dir in Get-ChildItem -LiteralPath $codeDir -Directory) {
    if ($dir.Name -in $legacySubsystems -or $claimedCode.ContainsKey("Code/$($dir.Name)")) { continue }
    if (Get-ChildItem -Path (Join-Path $dir.FullName '*') -File -Recurse -Include '*.cpp', '*.c', '*.cc', '*.cxx', '*.h', '*.hpp', '*.lua', '*.xml' | Select-Object -First 1) {
        $errors.Add("Code/$($dir.Name): missing an Approved or Implemented spec claiming this subsystem")
    }
}
$sources = @(Get-ChildItem -Path $codeDir -Recurse -File -Include '*.cpp', '*.h') + @(Get-ChildItem -Path (Join-Path $root 'cmake') -Filter '*.cmake' -File)
foreach ($file in $sources) {
    $relativeDir = $file.DirectoryName.Substring($root.Length + 1) -replace '\\', '/'
    $stem = [System.IO.Path]::GetFileNameWithoutExtension($file.Name)
    $named = (Test-Contains $architecture "``$($file.Name)``") -or (Test-Contains $architecture "$stem.*") -or
        (Test-Contains $architecture "$stem.cpp") -or (Test-Contains $architecture "$stem.h") -or (Test-Contains $architecture "$stem.cmake")
    $subdir = $relativeDir -match '^Code/(.+)$'
    if (-not $named -and $subdir -and (Test-Contains $architecture "``$($Matches[1])/``")) { $named = $true }
    if (-not $named) { $errors.Add("Docs\Architecture.md: code map does not name $relativeDir/$($file.Name)") }
}

# The generator's node conversion table is copied into Generator.md; keep the two in step.
$generatorDoc = Read-Text (Join-Path $docsDir 'Generator.md')
$levels = Read-Text (Join-Path $codeDir 'Levels\CoopLevels.cpp')
$table = [regex]::Match($levels, '(?s)void ConvertFlowGraph\(.*?Classes\[\]\[2\]\s*=\s*\{(.*?)\};')
if (-not $table.Success) {
    $errors.Add("Code/Levels/CoopLevels.cpp: ConvertFlowGraph Classes table not found; update check-docs.ps1")
} else {
    $rows = $generatorDoc -split "`n" | Where-Object { $_ -match '^\|' }
    foreach ($pair in [regex]::Matches($table.Groups[1].Value, '\{"([^"]+)",\s*"([^"]+)"\}')) {
        $original = $pair.Groups[1].Value; $coop = $pair.Groups[2].Value
        $row = $rows | Where-Object { (Test-Contains $_ "``$original``") -and (Test-Contains $_ "``$coop``") }
        if (-not $row) { $errors.Add("Docs\Generator.md: conversion table lacks $original -> $coop") }
    }
}

# --- Report --------------------------------------------------------------------------------
$warnings = @($warnings | Sort-Object -Unique)
$errors = @($errors | Sort-Object -Unique)
$failed = $errors.Count -gt 0 -or ($Strict -and $warnings.Count -gt 0)
if ($Quiet -and $errors.Count -eq 0 -and $warnings.Count -eq 0) { exit 0 }
$warnings | ForEach-Object { Write-Host "warning: $_" -ForegroundColor Yellow }
$errors | ForEach-Object { Write-Host "error: $_" -ForegroundColor Red }
Write-Host ("{0} document(s) checked: {1} error(s), {2} warning(s)." -f $docs.Count, $errors.Count, $warnings.Count)
if ($failed) { exit 1 }
exit 0
