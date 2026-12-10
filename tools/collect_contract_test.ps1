[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$DllDirectory,
    [Parameter(Mandatory=$true)][string]$DestinationRoot,
    [ValidateLength(0,256)][string]$TestStart = '',
    [ValidateLength(0,256)][string]$TestEnd = '',
    [ValidateLength(0,256)][string]$Role = '',
    [ValidateLength(0,2048)][string]$Plugins = '',
    [ValidateLength(0,4096)][string]$Problem = '',
    [ValidateRange(1,16)][int]$MaxFiles = 4,
    [ValidateRange(1,134217728)][long]$MaxTotalBytes = 67108864
)
$ErrorActionPreference='Stop'
function Get-RegularDirectory([string]$Path) {
    $item=Get-Item -LiteralPath $Path -Force
    if(-not $item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Directory is missing, not regular, or a reparse point: $Path" }
    return $item
}
$dll=Get-RegularDirectory $DllDirectory
$runtime=Get-RegularDirectory (Join-Path $dll.FullName '垃圾软件')
$logs=Get-RegularDirectory (Join-Path $runtime.FullName 'Logs')
$destination=[IO.Path]::GetFullPath($DestinationRoot)
$dllPrefix=$dll.FullName.TrimEnd([IO.Path]::DirectorySeparatorChar)+[IO.Path]::DirectorySeparatorChar
if($destination.Equals($dll.FullName,[StringComparison]::OrdinalIgnoreCase) -or $destination.StartsWith($dllPrefix,[StringComparison]::OrdinalIgnoreCase)) { throw 'Choose a destination outside the DLL/game directory.' }
if(-not (Test-Path -LiteralPath $destination)){New-Item -ItemType Directory -Path $destination | Out-Null}
$destinationItem=Get-RegularDirectory $destination
$package=Join-Path $destinationItem.FullName ('rfTest_'+[DateTime]::UtcNow.ToString('yyyyMMdd_HHmmss')+'_'+[guid]::NewGuid().ToString('N'))
# CreateDirectory would silently reuse an existing folder; New-Item without Force
# gives this package exclusive ownership of a fresh directory.
New-Item -ItemType Directory -Path $package | Out-Null
$encoding=[Text.UTF8Encoding]::new($false)
# Retain an explicit unfinished receipt even if a later filesystem error aborts
# collection before the final bounded manifest can replace it.
[IO.File]::WriteAllText((Join-Path $package 'ticket.json'),'{"schema":"BS_TEST_TICKET_V1","collectionStatus":"collecting_or_interrupted","coverage":"incomplete_local_copy_only"}',$encoding)
$packageLogs=Join-Path $package 'Logs';New-Item -ItemType Directory -Path $packageLogs | Out-Null
$candidates=[Collections.Generic.List[object]]::new();$skipped=[Collections.Generic.List[object]]::new()
$scanned=0;$scanLimitReached=$false
$iterator=[IO.Directory]::EnumerateFileSystemEntries($logs.FullName,'*',[IO.SearchOption]::TopDirectoryOnly).GetEnumerator()
try {
    while($iterator.MoveNext()) {
        if($scanned -ge 512){$scanLimitReached=$true;break};$scanned++
        $path=[string]$iterator.Current;$name=[IO.Path]::GetFileName($path)
        if($name -notmatch '^rfLog_\d{4}-\d{2}-\d{2}\.txt$'){continue}
        try {
            $item=Get-Item -LiteralPath $path -Force
            if($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {$skipped.Add(@{name=$name;reason='reparse_or_directory'});continue}
            $candidates.Add($item)
        } catch {$skipped.Add(@{name=$name;reason='metadata_error';errorType=$_.Exception.GetType().FullName})}
    }
} catch {$skipped.Add(@{name='';reason='directory_scan_error';errorType=$_.Exception.GetType().FullName})}
finally { if($iterator -is [IDisposable]){$iterator.Dispose()} }
$selected=@($candidates | Sort-Object Name -Descending | Select-Object -First $MaxFiles)
$copied=[Collections.Generic.List[object]]::new();[long]$total=0
$buffer=New-Object byte[] 65536
foreach($item in $selected) {
    [long]$remaining=$MaxTotalBytes-$total
    if($remaining -le 0){$skipped.Add(@{name=$item.Name;reason='total_byte_budget'});continue}
    $target=Join-Path $packageLogs $item.Name
    $sourceStream=$null;$targetStream=$null;[long]$bytes=0;$truncated=$false;$copyError=$false
    try {
        # Recheck immediately before opening. Each file failure is isolated so
        # one locked log does not discard the other readable evidence.
        $current=Get-Item -LiteralPath $item.FullName -Force
        if($current.PSIsContainer -or ($current.Attributes -band [IO.FileAttributes]::ReparsePoint)) {$skipped.Add(@{name=$item.Name;reason='reparse_or_directory'});continue}
        $sourceStream=[IO.File]::Open($item.FullName,[IO.FileMode]::Open,[IO.FileAccess]::Read,([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
        $targetStream=[IO.File]::Open($target,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read)
        while($bytes -lt $remaining) {
            $take=[int][Math]::Min([long]$buffer.Length,$remaining-$bytes)
            $got=$sourceStream.Read($buffer,0,$take);if($got -eq 0){break}
            $targetStream.Write($buffer,0,$got);$bytes+=$got
        }
        if($bytes -eq $remaining -and $sourceStream.ReadByte() -ge 0){$truncated=$true}
    } catch {$copyError=$true;$skipped.Add(@{name=$item.Name;reason='copy_error';errorType=$_.Exception.GetType().FullName;partialBytes=$bytes})}
    finally {if($targetStream){$targetStream.Dispose()};if($sourceStream){$sourceStream.Dispose()}}
    if(Test-Path -LiteralPath $target) {
        # A failed Write can have committed a prefix before throwing. Charge
        # the actual output length, or conservatively reserve all remaining
        # bytes if metadata is unavailable, before copying another source.
        try {$bytes=[long](Get-Item -LiteralPath $target -Force).Length}
        catch {$bytes=$remaining;$copyError=$true;$skipped.Add(@{name=$item.Name;reason='output_length_unavailable';errorType=$_.Exception.GetType().FullName})}
        $hash='';try{$hash=(Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()}catch{$copyError=$true;$skipped.Add(@{name=$item.Name;reason='hash_error';errorType=$_.Exception.GetType().FullName})}
        $copied.Add(@{name=$item.Name;bytes=$bytes;truncatedByBudget=$truncated;copyError=$copyError;sha256=$hash})
    }
    $total+=$bytes
}
$omitted=[Math]::Max(0,$candidates.Count-$selected.Count)
$incomplete=$skipped.Count -gt 0 -or $scanLimitReached -or $omitted -gt 0 -or $copied.Count -eq 0 -or @($copied | Where-Object { $_.truncatedByBudget -or $_.copyError }).Count -gt 0
$ticket=[ordered]@{schema='BS_TEST_TICKET_V1';collectionStatus=$(if($incomplete){'incomplete'}else{'bounded_snapshot_copied'});createdUtc=[DateTime]::UtcNow.ToString('o');testStart=$TestStart;testEnd=$TestEnd;role=$Role;plugins=$Plugins;problem=$Problem;dllDirectory=$dll.FullName;logDirectory=$logs.FullName;files=$copied.ToArray();skipped=$skipped.ToArray();scannedEntries=$scanned;scanLimitReached=$scanLimitReached;candidateFilesOmitted=$omitted;copiedBytes=$total;maxFiles=$MaxFiles;maxTotalBytes=$MaxTotalBytes;coverage='local_log_copy_only_not_a_live_protection_verdict';reviewBeforeSharing='Existing logs may include player names or identities. Package remains local; review before sharing.'}
[IO.File]::WriteAllText((Join-Path $package 'ticket.json'),($ticket | ConvertTo-Json -Depth 8),$encoding)
[IO.File]::WriteAllText((Join-Path $package 'README.txt'),"Local test evidence only. No files were uploaded. Existing logs may include player information; review before sharing. A bounded snapshot can be incomplete, and collection does not prove game protection. Fill testStart/testEnd/role/plugins/problem in ticket.json if omitted.`r`n",$encoding)
[pscustomobject]@{Package=$package;CollectionStatus=$ticket.collectionStatus;CopiedFiles=$copied.Count;CopiedBytes=$total;ScanLimitReached=$scanLimitReached;Uploaded=$false}
