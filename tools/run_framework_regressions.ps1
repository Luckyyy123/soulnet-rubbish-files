[CmdletBinding()]
param(
    [string]$BuildDirectory,
    [string]$CandidateOutputDirectory,
    [ValidateSet('Release','Debug')][string]$Configuration='Release',
    [switch]$Focused
)
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
function Get-AbsoluteProjectPath([string]$Path) {
    if([IO.Path]::IsPathRooted($Path)){return [IO.Path]::GetFullPath($Path)}
    return [IO.Path]::GetFullPath((Join-Path $projectRoot $Path))
}
function Get-CanonicalDirectory([string]$Path,[int]$Depth=0) {
    if($Depth -gt 32){throw 'Directory link chain exceeds the bounded resolution limit.'}
    $full=[IO.Path]::GetFullPath($Path)
    $root=[IO.Path]::GetPathRoot($full)
    $cursor=$root
    foreach($part in $full.Substring($root.Length).Split([char[]]'\/',[StringSplitOptions]::RemoveEmptyEntries)) {
        $cursor=Join-Path $cursor $part
        if(-not (Test-Path -LiteralPath $cursor)){continue}
        $item=Get-Item -LiteralPath $cursor -Force
        if(-not $item.PSIsContainer){throw "Output directory traverses a regular file: $cursor"}
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            $targets=@($item.Target)
            if(-not $targets.Count -or -not $targets[0]){throw "Cannot resolve output directory link: $cursor"}
            $target=[string]$targets[0]
            if($target.StartsWith('\??\')){$target=$target.Substring(4)}
            if($target.StartsWith('\\?\UNC\')){$target='\\'+$target.Substring(8)}
            elseif($target.StartsWith('\\?\')){$target=$target.Substring(4)}
            if(-not [IO.Path]::IsPathRooted($target)){$target=Join-Path $item.Parent.FullName $target}
            $cursor=Get-CanonicalDirectory $target ($Depth+1)
        }
    }
    return [IO.Path]::GetFullPath($cursor)
}
$activeProjects=@($projectRoot)
$projectParent=Split-Path -Parent $projectRoot
foreach($name in @('rf','自用')) {
    $candidate=Join-Path $projectParent $name
    if(Test-Path -LiteralPath (Join-Path $candidate 'CMakeLists.txt') -PathType Leaf){$activeProjects+=$candidate}
}
$activeProjects=@($activeProjects | Sort-Object -Unique)
$protectedReleaseDirectories=@($activeProjects | ForEach-Object {Get-CanonicalDirectory (Join-Path $_ 'Release')})
function Assert-CandidateDirectory([string]$Path) {
    $canonical=Get-CanonicalDirectory $Path
    $key=$canonical.TrimEnd([IO.Path]::DirectorySeparatorChar)
    foreach($release in $protectedReleaseDirectories) {
        $releaseKey=$release.TrimEnd([IO.Path]::DirectorySeparatorChar)
        if($key.Equals($releaseKey,[StringComparison]::OrdinalIgnoreCase) -or
            $key.StartsWith($releaseKey+'\',[StringComparison]::OrdinalIgnoreCase) -or
            $releaseKey.StartsWith($key+'\',[StringComparison]::OrdinalIgnoreCase)) {
            throw "Candidate/build output must be disjoint from a published Release directory: $canonical"
        }
    }
    return $canonical
}
if(-not $BuildDirectory){$BuildDirectory=Join-Path $projectRoot 'build\framework_candidate'}
$BuildDirectory=Assert-CandidateDirectory (Get-AbsoluteProjectPath $BuildDirectory)
if(-not $CandidateOutputDirectory){$CandidateOutputDirectory=Join-Path $BuildDirectory 'candidate_runtime'}
$CandidateOutputDirectory=Assert-CandidateDirectory (Get-AbsoluteProjectPath $CandidateOutputDirectory)
$command=Get-Command cmake.exe -ErrorAction SilentlyContinue
if($command){$cmake=$command.Source}else{$cmake='D:\VS\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'}
if(-not (Test-Path -LiteralPath $cmake -PathType Leaf)){throw 'CMake not found. Add Visual Studio CMake to PATH.'}
$ctest=Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
if(-not (Test-Path -LiteralPath $ctest -PathType Leaf)){throw 'CTest not found beside CMake.'}
$runRoot=Join-Path $projectRoot ('work\framework_runs\'+[DateTime]::UtcNow.ToString('yyyyMMdd_HHmmss')+'_'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $runRoot -Force | Out-Null
function Invoke-Checked([string]$Program,[string[]]$Arguments,[string]$Log){
    $savedPreference=$ErrorActionPreference
    try{
        $ErrorActionPreference='Continue'
        & $Program @Arguments 2>&1 | Tee-Object -FilePath $Log | ForEach-Object {Write-Host $_}
        $code=$LASTEXITCODE
    }finally{$ErrorActionPreference=$savedPreference}
    if($code -ne 0){throw "Native command failed ($code). See $Log"}
}
function Get-FrozenReleaseSnapshot {
    $snapshot=@()
    foreach($project in $activeProjects) {
        $releaseDirectory=Join-Path $project 'Release'
        $files=@('dinput8.dll','Release.7z','交付说明.md')
        if(Test-Path -LiteralPath $releaseDirectory -PathType Container) {
            $files+=@(Get-ChildItem -LiteralPath $releaseDirectory -File -Force | Select-Object -ExpandProperty Name)
        }
        foreach($file in @($files | Sort-Object -Unique)) {
            $path=Join-Path $releaseDirectory $file
            $exists=Test-Path -LiteralPath $path -PathType Leaf
            $snapshot+=[ordered]@{path=$path;exists=[bool]$exists;bytes=$(if($exists){(Get-Item -LiteralPath $path).Length}else{$null});sha256=$(if($exists){(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash}else{$null})}
        }
    }
    return $snapshot
}
function Get-FrozenReleaseChanges([object[]]$Before,[object[]]$After) {
    $beforeByPath=@{};$afterByPath=@{}
    foreach($entry in $Before){$beforeByPath[$entry.path]=$entry}
    foreach($entry in $After){$afterByPath[$entry.path]=$entry}
    $allPaths=@(@($beforeByPath.Keys)+@($afterByPath.Keys) | Sort-Object -Unique)
    foreach($path in $allPaths) {
        $a=$beforeByPath[$path];$b=$afterByPath[$path]
        if($null -eq $a -or $null -eq $b -or $a.exists -ne $b.exists -or $a.bytes -ne $b.bytes -or $a.sha256 -ne $b.sha256){$path}
    }
}
$status='failed';$failure=$null;$frozenBefore=@();$frozenAfter=@();$releaseChanges=@();$releaseVerified=$false
try{
    $frozenBefore=@(Get-FrozenReleaseSnapshot)
    Invoke-Checked $cmake @('-S',$projectRoot,'-B',$BuildDirectory,'-DBS_BUILD_GAME_ADAPTER=ON',('-DBS_CANDIDATE_OUTPUT_DIRECTORY='+$CandidateOutputDirectory)) (Join-Path $runRoot 'configure.log')
    $buildArgs=@('--build',$BuildDirectory,'--config',$Configuration,'--parallel','4')
    if($Focused){$buildArgs+=@('--target','rf_message_contract_policy_tests','rf_contract_pipeline_tests','rf_contract_journal_tests','rf_contract_diagnostics_api_tests','rf_contract_replay_tests','rf_contract_replay_tool','rf_test_report_tests','rf_file_fingerprint_tests','rf_contract_event_validation_tests')}
    Invoke-Checked $cmake $buildArgs (Join-Path $runRoot 'build.log')
    $testArgs=@('--test-dir',$BuildDirectory,'-C',$Configuration,'--output-on-failure')
    if($Focused){$testArgs+=@('-R','^(contract_|message_contract_)')}
    Invoke-Checked $ctest $testArgs (Join-Path $runRoot 'tests.log')
    $tool=Join-Path (Join-Path $BuildDirectory $Configuration) 'rf_contract_replay_tool.exe'
    Invoke-Checked $tool @('--catalog',(Join-Path $runRoot 'catalog.json')) (Join-Path $runRoot 'catalog.log')
    $status='passed'
}catch{$failure=$_.Exception.Message}
finally{
    try {
        $frozenAfter=@(Get-FrozenReleaseSnapshot)
        if($frozenBefore.Count -gt 0) {
            $releaseChanges=@(Get-FrozenReleaseChanges $frozenBefore $frozenAfter)
            $releaseVerified=($releaseChanges.Count -eq 0)
        }
        if(-not $releaseVerified){$status='failed_release_changed';$failure='Published Release files changed or could not be verified. Existing files were not restored or overwritten automatically.'}
    }catch{$status='failed_release_verification';$failure=$_.Exception.Message}
    $files=@('src\message_contracts.cpp','src\defense_kernel.cpp','src\npc_batch_parser.cpp','include\rf\message_contracts.h','src\contract_journal.cpp','src\contract_replay.cpp')
    $hashes=@($files | ForEach-Object {$p=Join-Path $projectRoot $_;if(Test-Path -LiteralPath $p){[ordered]@{path=$_;sha256=(Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash}}})
    [ordered]@{status=$status;error=$failure;scope='offline_owned_fixtures';project=$projectRoot;configuration=$Configuration;focused=[bool]$Focused;buildDirectory=$BuildDirectory;candidateOutputDirectory=$CandidateOutputDirectory;candidateDll=(Join-Path (Join-Path $CandidateOutputDirectory $Configuration) 'dinput8.dll');publishedReleaseVerifiedUnchanged=$releaseVerified;frozenReleaseBefore=$frozenBefore;frozenReleaseAfter=$frozenAfter;frozenReleaseChanged=$releaseChanges;utc=[DateTime]::UtcNow.ToString('o');sources=$hashes} |
        ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $runRoot 'run.json') -Encoding UTF8
    Write-Host "Saved framework run: $runRoot"
}
if($status -ne 'passed'){throw $failure}
