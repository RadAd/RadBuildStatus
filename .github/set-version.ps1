# Sets the version of the app from a release tag: v261226 is 26.12.26.0, and v261226.1 is 26.12.26.1
param([Parameter(Mandatory)][string]$Tag)
$ErrorActionPreference = 'Stop'

if ($Tag -notmatch '^v(\d\d)(\d\d)(\d\d)(?:\.(\d{1,4}))?$') {
    throw "The tag '$Tag' should be a date such as v261226, or v261226.1 for another release on the same day"
}
$parts = $Matches[1], $Matches[2], $Matches[3], $(if ($Matches[4]) { $Matches[4] } else { 0 }) | ForEach-Object { [int]$_ }
if ($parts[1] -lt 1 -or $parts[1] -gt 12 -or $parts[2] -lt 1 -or $parts[2] -gt 31) {
    throw "The tag '$Tag' is not a valid date"
}

$file = Join-Path $PSScriptRoot '..\RadBuildStatus.rc'
$encoding = [Text.Encoding]::GetEncoding(28591)     # Leaves every byte as it is
$text = [IO.File]::ReadAllText($file, $encoding)

$numbers = [regex]'(?m)^( (?:FILE|PRODUCT)VERSION )\d+,\d+,\d+,\d+'
$strings = [regex]'(VALUE "(?:File|Product)Version", ")[^"]*'
if ($numbers.Matches($text).Count -ne 2 -or $strings.Matches($text).Count -ne 2) {
    throw 'The version was not found in RadBuildStatus.rc'
}
$text = $numbers.Replace($text, '${1}' + ($parts -join ','))
$text = $strings.Replace($text, '${1}' + ($parts -join '.'))
[IO.File]::WriteAllText($file, $text, $encoding)
"Version $($parts -join '.')"
