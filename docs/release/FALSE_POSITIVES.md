# False alarm reports (drafts, nothing has been sent)

Send only after the final file is chosen: scan it on VirusTotal again, and report only to the engines that still
name it. Fill in the SHA-256 of that file and the link to its VirusTotal page.

Seen on the test139 files (2026-12-29): the public zip 1 of 66 (Bkav Pro); `CrysisCoopLauncher.exe` 4 of 68:

| Engine | Name given |
|---|---|
| Bkav Pro | W32.Malware.784F0F7B |
| Palo Alto Networks | Generic.ml |
| SecureAge | Malicious |
| Symantec | ML.Attribute.HighConfidence |

"ml"/"ML" stands for a guess by machine learning, not a known virus. New programs without a paid
signature often get one. The other engines report nothing. Each maker has a form for false alarms: search
"<maker> false positive submission" and use the form on the maker's own site.

## Text

> Subject: False positive: CrysisCoopLauncher.exe
>
> Your product reports CrysisCoopLauncher.exe as [NAME]. I believe this is a false positive.
>
> The file belongs to a free, open-source split-screen mod for the PC game Crysis (2007). It is a small
> .NET Framework program that starts the game's local server and one game window per player, places the windows
> on the screen and reads the game controllers. It does not download anything, does not need administrator
> rights, does not install itself to start with Windows and is not packed or obfuscated.
>
> SHA-256: [HASH]
> VirusTotal: [LINK]
> Source code: https://github.com/VortexHyperBeast/Crysis-1-Splitscreen-Co-op (folder Code/Launcher on the work branch)
> The file is built from that source by GitHub Actions; the build logs are public.
>
> Please check the file and correct the detection. Thank you.

## If Nexus Mods holds the upload

Nexus Mods can quarantine a file until its staff have looked at it. Send them the same facts, the VirusTotal link
and the source link.
