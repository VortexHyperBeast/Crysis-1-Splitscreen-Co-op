# For the owner of the repository: gives the test builds up to test200 their new titles (0.1.0 became 0.8.0 on 2027-01-02).
# Only the titles. Tags, files, links, descriptions and the pre-release mark stay. Nothing is deleted.
#   Needs GitHub's own tool, signed in as the owner:   winget install GitHub.cli   then   gh auth login
#   Shows what it would do:   powershell -ExecutionPolicy Bypass -File rename-releases.ps1
#   Does it:                  powershell -ExecutionPolicy Bypass -File rename-releases.ps1 -Apply
param([switch]$Apply)
$ErrorActionPreference = 'Stop'
$repo = 'repos/VortexHyperBeast/Crysis-1-Splitscreen-Co-op'
$all = @()
for ($page = 1; $page -le 10; ++$page) {
    $lines = @(gh api "$repo/releases?per_page=100&page=$page" --jq '.[] | [.id, .name] | @tsv')
    if ($LASTEXITCODE -ne 0) { throw 'GitHub did not answer. Signed in (gh auth login)?' }
    if ($lines.Count -eq 0) { break }
    $all += $lines
}
$count = 0
foreach ($line in $all) {
    $id, $name = $line -split "`t", 2
    if ($name -notmatch '^CrysisSplitScreen-0\.1\.0-test(\d+)$') { continue }
    $number = [int]$Matches[1]
    if ($number -gt 200) { continue }
    $new = "CrysisSplitScreen-0.8.0-test$number"
    Write-Host "$name  ->  $new"
    ++$count
    if ($Apply) {
        foreach ($wait in 5, 20, 60, 0) {   # GitHub sometimes sends an empty answer
            gh api -X PATCH "$repo/releases/$id" -f "name=$new" --silent
            if ($LASTEXITCODE -eq 0 -or $wait -eq 0) { break }
            Start-Sleep -Seconds $wait
        }
        if ($LASTEXITCODE -ne 0) { throw "GitHub refused $name; $($count - 1) are done. Run it again to go on." }
        Start-Sleep -Milliseconds 800   # GitHub asks for about one change a second
    }
}
if ($Apply) { Write-Host "$count titles changed." } else { Write-Host "$count titles would change. Run it with -Apply to do it." }
