# The search for a level path on levels of 4,194,304 nodes and more: time, visited nodes, steps in the bucket lists.
# Builds and runs the test with Visual Studio 2026.
# usage: run.ps1 [-Src <src folder>] [-Levels a\level.ai,b\level.ai] [-Pairs 8] [-Starts 6] [-BuildOnly] ; writes into %TEMP%\path_search_large
# Without -Levels only the levels made by the test itself are searched: small ones, whose answers must be those of
# V1.8.5 bit for bit (small.txt), and a large one with an island.
# -Record writes small.txt anew: only with -Src pointing to V1.8.5.
param([string]$Src = "$PSScriptRoot\..\..\src", [string[]]$Levels = @(), [int]$Pairs = 8, [int]$Starts = 6, [switch]$Record, [switch]$BuildOnly, [string]$Out = "$env:TEMP\path_search_large")
$ErrorActionPreference = 'Stop'
$o = $Out; New-Item -ItemType Directory -Force "$o\xrGame", "$o\xrCore", "$o\xrEngine" | Out-Null
function Get-Text($file) { [IO.File]::ReadAllText("$Src\$file").Replace("`r`n", "`n") }
function Set-Text($file, $text) { [IO.File]::WriteAllText("$o\$file", $text) }
function Get-Part($text, $from, $to) {
	$a = $text.IndexOf($from); if ($a -lt 0) { throw "not found: $from" }
	$b = $text.IndexOf($to, $a); if ($b -lt 0) { throw "no end: $from" }
	$text.Substring($a, $b - $a)
}

# The headers of the search as they are; they include each other by name, so they are copied into one folder
$real = 'a_star.h', 'a_star_inline.h', 'dijkstra.h', 'dijkstra_inline.h', 'data_storage_*.h', 'vertex_*.h', 'edge_path*.h',
	'builder_allocator_constructor*.h', 'manager_builder_allocator_constructor*.h', 'graph_engine.h', 'graph_engine_inline.h',
	'graph_engine_space.h', 'path_manager.h', 'path_manager_generic*.h', 'path_manager_params*.h', 'path_manager_level.h',
	'path_manager_level_inline.h', 'path_manager_level_flooder*.h', 'path_manager_level_nearest_vertex*.h', 'path_batch.h', 'path_stamps.h',
	'operator_condition*.h', 'condition_state*.h', 'operator_abstract*.h', 'random32.h'
foreach ($r in $real) { Copy-Item "$Src\xrGame\$r" "$o\xrGame\" -Force }
Copy-Item "$Src\xrCore\rare_costs.h" "$o\xrCore\" -Force
# Headers that drag in the rest of the game
foreach ($e in 'path_manager_game.h', 'path_manager_game_vertex.h', 'path_manager_game_level.h') { Set-Text "xrGame\$e" "#pragma once`n" }
Set-Text 'xrGame\path_manager_solver.h' "#pragma once`ntemplate <typename, typename, typename, typename, typename, bool, typename, typename> class CProblemSolver;`n"
Set-Text 'xrGame\profiler.h' "#pragma once`n#define START_PROFILE(a, b)`n#define STOP_PROFILE`n#define PROF_CAT(a) 0`n"

# The one change to them: a counter in the walk through a bucket
$b = Get-Text 'xrGame\data_storage_bucket_list_inline.h'
$walk = "for (i = i->next(); i->next(); i = i->next())`n`t{"
if ($b.IndexOf($walk) -lt 0) { throw 'the walk through a bucket was not found' }
Set-Text 'xrGame\data_storage_bucket_list_inline.h' $b.Replace($walk, "$walk ++g_list_steps;")

$t = Get-Text 'xrCore\_stl_extensions.h'
Set-Text 'containers.inc' (Get-Part $t "template <class T>`nclass xalloc" 'template <typename allocator>')
$t = Get-Text 'xrEngine\xrLevel.h'
Set-Text 'nodes.inc' ((Get-Part $t 'struct hdrNODES' '#pragma pack(pop)') + "#pragma pack(pop)`n#pragma pack(push,1)`n" + (Get-Part $t 'class NodePosition' 'static_assert(sizeof(NodeCompressed) == 23') + "#pragma pack(pop)`n")
# CLevelGraph: the functions of it that the search calls
$t = (Get-Text 'xrGame\level_graph_inline.h') + (Get-Text 'xrGame\level_graph_vertex_inline.h'); $g = ''
foreach ($f in 'IC const CLevelGraph::CHeader& CLevelGraph::header', 'ICF bool CLevelGraph::valid_vertex_id', 'ICF CLevelGraph::CVertex* CLevelGraph::vertex(const u32',
	'IC void CLevelGraph::unpack_xz(const CLevelGraph::CPosition& vertex_position, u32&', 'IC void CLevelGraph::unpack_xz(const CLevelGraph::CPosition& vertex_position, int&',
	'IC void CLevelGraph::unpack_xz(const CLevelGraph::CPosition& vertex_position, float&', "template <typename T>`nIC void CLevelGraph::unpack_xz(const CLevelGraph::CVertex& vertex",
	"template <typename T>`nIC void CLevelGraph::unpack_xz(const CLevelGraph::CVertex* vertex", 'ICF const Fvector CLevelGraph::vertex_position(const CLevelGraph::CPosition&',
	'IC void CLevelGraph::begin(const CVertex& vertex', 'IC void CLevelGraph::begin(const CVertex* _vertex', 'IC u32 CLevelGraph::value(const CVertex& vertex',
	'IC u32 CLevelGraph::value(const CVertex* vertex', 'IC bool CLevelGraph::is_accessible', 'ICF u32 CLevelGraph::CHeader::version', 'ICF u32 CLevelGraph::CHeader::vertex_count',
	'ICF float CLevelGraph::CHeader::cell_size', 'ICF float CLevelGraph::CHeader::factor_y', 'ICF const Fbox& CLevelGraph::CHeader::box', 'ICF u32 CLevelGraph::CVertex::link',
	'ICF const CLevelGraph::CPosition& CLevelGraph::CVertex::position', 'IC u32 CLevelGraph::row_length') { $g += (Get-Part $t $f "`n}") + "`n}`n" }
Set-Text 'graph_functions.inc' $g
$t = Get-Text 'xrGame\level_graph.h'
Set-Text 'graph_large.inc' (Get-Part $t 'enum { large_vertex_count' 'ICF bool valid_vertex_id')
Copy-Item "$Src\xrGame\level_graph_space.h" "$o\xrGame\" -Force
Copy-Item "$PSScriptRoot\level_graph_shim.h" "$o\xrGame\level_graph.h" -Force
Copy-Item "$PSScriptRoot\test.cpp", "$PSScriptRoot\shim.h" "$o\xrGame\" -Force

$define = if ((Get-Text "xrGame\level_graph.h").Contains("obstacle_visited_node_count")) { "/DOBSTACLE_LIMIT" } else { "" }
if ((Get-Text "xrGame\level_graph.h").Contains("find_sorted_begin")) { $define += " /DSORTED_BEGIN" }
if ((Get-Text "xrGame\path_manager_level.h").Contains("goal_closed_in")) { $define += " /DGOAL_CHECK" }
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /EHsc $define /O2 /MD /std:c++17 /permissive /w /I`"$o`" /Fo`"$o\\`" /Fe`"$o\test.exe`" `"$o\xrGame\test.cpp`""
if ($LASTEXITCODE) { throw 'did not compile' }
if ($BuildOnly) { exit 0 }
if ($Record) { & "$o\test.exe" small | Set-Content -Encoding ascii "$PSScriptRoot\small.txt"; exit $LASTEXITCODE }
$bad = 0
$now = & "$o\test.exe" small; $was = Get-Content "$PSScriptRoot\small.txt"
if (($now -join "`n") -eq ($was -join "`n")) { "small levels: $($was.Count) lines as in V1.8.5" } else { Compare-Object $was $now | Format-Table -AutoSize | Out-String; $bad++ }
& "$o\test.exe" made; if ($LASTEXITCODE) { $bad++ }
foreach ($l in $Levels) { & "$o\test.exe" level $l $Pairs; if ($LASTEXITCODE) { $bad++ }; & "$o\test.exe" front $l $Starts; if ($LASTEXITCODE) { $bad++ } }
if ($bad) { 'FAIL'; exit 1 } else { 'PASS'; exit 0 }
