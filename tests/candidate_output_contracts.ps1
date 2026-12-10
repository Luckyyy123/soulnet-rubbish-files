[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$ProjectRoot,
    [Parameter(Mandatory=$true)][string]$CMake,
    [Parameter(Mandatory=$true)][string]$WorkRoot
)
$ErrorActionPreference='Stop'
$ProjectRoot=[IO.Path]::GetFullPath($ProjectRoot)
$WorkRoot=[IO.Path]::GetFullPath($WorkRoot)
$fixture=Join-Path $WorkRoot ('run_'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixture -Force | Out-Null
$source=Join-Path $fixture '垃圾软件主源码'
$sibling=Join-Path $fixture '自用'
New-Item -ItemType Directory -Path $source,$sibling,(Join-Path $source 'Release'),(Join-Path $sibling 'Release') -Force | Out-Null
$utf8=[Text.UTF8Encoding]::new($false)
$text=[IO.File]::ReadAllText((Join-Path $ProjectRoot 'CMakeLists.txt'),[Text.Encoding]::UTF8)
$begin='# BS_CANDIDATE_OUTPUT_BEGIN';$end='# BS_CANDIDATE_OUTPUT_END'
$start=$text.IndexOf($begin,[StringComparison]::Ordinal)
$finish=$text.IndexOf($end,$start,[StringComparison]::Ordinal)
if($start -lt 0 -or $finish -lt 0){throw 'Candidate output block markers are missing.'}
$block=$text.Substring($start,$finish+$end.Length-$start)
$mock=@'
cmake_minimum_required(VERSION 3.25)
project(CandidateOutputProbe LANGUAGES NONE)
add_custom_target(rf_dinput8_proxy)
set_target_properties(rf_dinput8_proxy PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/Release")
'@
$suffix=@'
get_target_property(release rf_dinput8_proxy RUNTIME_OUTPUT_DIRECTORY_RELEASE)
get_target_property(debug rf_dinput8_proxy RUNTIME_OUTPUT_DIRECTORY_DEBUG)
get_target_property(generic rf_dinput8_proxy RUNTIME_OUTPUT_DIRECTORY)
file(WRITE "${CMAKE_BINARY_DIR}/properties.txt" "release=${release}\ndebug=${debug}\ngeneric=${generic}\n")
'@
[IO.File]::WriteAllText((Join-Path $source 'CMakeLists.txt'),$mock+"`n"+$block+"`n"+$suffix,$utf8)
[IO.File]::WriteAllText((Join-Path $sibling 'CMakeLists.txt'),'# Mock active sibling; no code is built.',$utf8)
$sentinels=@((Join-Path $source 'Release\dinput8.dll'),(Join-Path $source 'Release\Release.7z'),(Join-Path $sibling 'Release\dinput8.dll'))
foreach($file in $sentinels){[IO.File]::WriteAllText($file,'owned published sentinel',$utf8)}
$before=@($sentinels | ForEach-Object {(Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash})
$scriptPath=Join-Path $ProjectRoot 'tools\run_framework_regressions.ps1'
$tokens=$null;$parseErrors=$null
[void][Management.Automation.Language.Parser]::ParseFile($scriptPath,[ref]$tokens,[ref]$parseErrors)
if($parseErrors.Count){throw ($parseErrors | Out-String)}
$checks=1;$results=[Collections.Generic.List[object]]::new()
function Run-Configure([string]$Name,[string]$Candidate,[bool]$ShouldPass,[bool]$SetOption=$true) {
    $build=Join-Path $fixture ('build_'+$Name)
    $arguments=@('-S',$source,'-B',$build)
    if($SetOption){$arguments+=('-DBS_CANDIDATE_OUTPUT_DIRECTORY='+$Candidate)}
    $saved=$ErrorActionPreference
    try{$ErrorActionPreference='Continue';$output=@(& $CMake @arguments 2>&1);$code=$LASTEXITCODE}
    finally{$ErrorActionPreference=$saved}
    $output | Set-Content -LiteralPath (Join-Path $fixture ($Name+'.log')) -Encoding UTF8
    $passed=($code -eq 0)
    if($passed -ne $ShouldPass){throw "Unexpected configure result: $Name exit=$code"}
    $script:checks++
    $script:results.Add([ordered]@{case=$Name;exitCode=$code;expectedSuccess=$ShouldPass})
    if($passed){return [IO.File]::ReadAllText((Join-Path $build 'properties.txt'),[Text.Encoding]::UTF8).Replace("`r`n","`n")}
    return ''
}
$historical=Run-Configure 'historical_empty' '' $true $false
$expected=(Join-Path $source 'Release').Replace('\','/')
if(-not $historical.Contains('release='+$expected+"`n")){throw 'Empty option changed the historical Release output.'};$checks++
$safe=Join-Path $fixture 'candidate runtime'
$properties=Run-Configure 'isolated_root' $safe $true
$safeForward=$safe.Replace('\','/')
foreach($expectedProperty in @(('release='+$safeForward+'/Release'),('debug='+$safeForward+'/Debug'),('generic='+$safeForward+'/$<CONFIG>'))) {
    if(-not $properties.Contains($expectedProperty+"`n")){throw "Candidate property mismatch: $expectedProperty"};$checks++
}
$null=Run-Configure 'candidate_configuration_name' (Join-Path $safe 'candidate_runtime\Release') $true
$null=Run-Configure 'generator_expression' ($safe+'/$<CONFIG>') $false
$null=Run-Configure 'exact_release' (Join-Path $source 'Release') $false
$null=Run-Configure 'release_child' (Join-Path $source 'Release\new_candidate') $false
$null=Run-Configure 'normalized_release' (Join-Path $source 'temporary\..\Release\new_candidate') $false
$null=Run-Configure 'case_folded_release' (Join-Path $source 'rElEaSe\new_candidate') $false
$null=Run-Configure 'release_ancestor' $source $false
$null=Run-Configure 'sibling_release' (Join-Path $sibling 'Release\new_candidate') $false
$alias=Join-Path $fixture 'published_link'
New-Item -ItemType Junction -Path $alias -Target (Join-Path $source 'Release') | Out-Null
$null=Run-Configure 'junction_release' $alias $false
$null=Run-Configure 'junction_missing_child' (Join-Path $alias 'new_candidate') $false
$regularFile=Join-Path $fixture 'not_a_directory'
[IO.File]::WriteAllText($regularFile,'owned file',$utf8)
$null=Run-Configure 'regular_file' $regularFile $false
$relative=Run-Configure 'relative_root' 'candidate_runtime' $true
$relativeExpected=(Join-Path $fixture 'build_relative_root\candidate_runtime\Release').Replace('\','/')
if(-not $relative.Contains('release='+$relativeExpected+"`n")){throw 'Relative candidate root did not resolve against the build directory.'};$checks++
# Resolve the actual developer script's path guards without running its build.
$ast=[Management.Automation.Language.Parser]::ParseFile($scriptPath,[ref]$tokens,[ref]$parseErrors)
foreach($functionName in @('Get-CanonicalDirectory','Assert-CandidateDirectory','Get-FrozenReleaseSnapshot','Get-FrozenReleaseChanges')) {
    $definition=$ast.FindAll({param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $functionName},$true)
    if($definition.Count -ne 1){throw "Missing workflow function: $functionName"}
    . ([scriptblock]::Create($definition[0].Extent.Text))
}
$protectedReleaseDirectories=@((Join-Path $source 'Release'),(Join-Path $sibling 'Release'))
$accepted=Assert-CandidateDirectory $safe
if($accepted -ne [IO.Path]::GetFullPath($safe)){throw 'Workflow rejected its safe candidate root.'};$checks++
foreach($forbidden in @((Join-Path $source 'Release'),(Join-Path $source 'Release\child'),$source,(Join-Path $alias 'new_child'),(Join-Path $sibling 'Release\child'))) {
    $rejected=$false
    try{$null=Assert-CandidateDirectory $forbidden}catch{$rejected=$true}
    if(-not $rejected){throw "Workflow path guard accepted $forbidden"};$checks++
}
$activeProjects=@($source,$sibling)
$probe=Join-Path $source 'Release\arbitrary_published_root_file.txt'
[IO.File]::WriteAllText($probe,'owned frozen artifact',$utf8)
$snapshot=@(Get-FrozenReleaseSnapshot)
if(-not @($snapshot | Where-Object {$_.path -eq $probe -and $_.exists}).Count){throw 'Freeze omitted an arbitrary Release root file.'};$checks++
if(@(Get-FrozenReleaseChanges $snapshot @(Get-FrozenReleaseSnapshot)).Count){throw 'Freeze reported an unchanged artifact as changed.'};$checks++
[IO.File]::WriteAllText($probe,'changed owned frozen artifact',$utf8)
$changes=@(Get-FrozenReleaseChanges $snapshot @(Get-FrozenReleaseSnapshot))
if($changes.Count -ne 1 -or $changes[0] -ne $probe){throw 'Freeze failed to name a mutated artifact.'};$checks++
$added=Join-Path $sibling 'Release\new_owned_root_file.txt'
[IO.File]::WriteAllText($added,'owned added artifact',$utf8)
$changes=@(Get-FrozenReleaseChanges $snapshot @(Get-FrozenReleaseSnapshot))
if($changes.Count -ne 2 -or $changes -notcontains $added){throw 'Freeze failed to name an added artifact.'};$checks++
Remove-Item -LiteralPath $probe
$changes=@(Get-FrozenReleaseChanges $snapshot @(Get-FrozenReleaseSnapshot))
if($changes.Count -ne 2 -or $changes -notcontains $probe){throw 'Freeze failed to name a deleted artifact.'};$checks++
for($i=0;$i -lt $sentinels.Count;$i++) {
    if((Get-FileHash -LiteralPath $sentinels[$i] -Algorithm SHA256).Hash -ne $before[$i]){throw 'Owned published sentinel changed.'};$checks++
}
$script=[IO.File]::ReadAllText($scriptPath,[Text.Encoding]::UTF8)
foreach($fragment in @('build\framework_candidate','-DBS_CANDIDATE_OUTPUT_DIRECTORY=','frozenReleaseBefore','frozenReleaseAfter','publishedReleaseVerifiedUnchanged')) {
    if(-not $script.Contains($fragment)){throw "Developer workflow is missing $fragment"};$checks++
}
[ordered]@{status='passed';scope='owned_cmake_properties_and_path_guards_no_game_or_build';checks=$checks;fixture=$fixture;results=$results} |
    ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $fixture 'result.json') -Encoding UTF8
Write-Host "candidate output contracts: $checks checks PASS (owned mock targets, no game or production build)"
Write-Host "Evidence: $fixture"
