# ===========================================================================
#  doudizhu-easyx build script (PowerShell 5.1 & PowerShell 7 compatible)
#
#  ASCII-only, no PS 7-only syntax, parallel + incremental via .d depfiles.
#
#  Usage:
#      build.ps1 [target] [variant] [options]
#      build.bat [target] [variant] [options]
#
#  Targets:
#      all       Build server, console, client (and run tests in release) [default]
#      server    Build build\<variant>\ddz_server.exe
#      client    Build build\<variant>\ddz_client.exe  (alias: gui)
#      console   Build build\<variant>\ddz_console.exe
#      test      Build and run unit tests (optional filter: combo, game, etc.)
#      clean     Remove build\ (or build\<variant>\ if variant is given)
#      help      Show this help
#
#  Variants:
#      release   -O2, build artifacts + run full unit tests [default]
#      debug     -O0 -g, build artifacts + skip unit tests (except target=test)
#
#  Options:
#      -j<N> / -j <N>   Max parallel compiler/linker jobs (default: CPU count)
#      rebuild          Force rebuild of selected targets
# ===========================================================================

$ErrorActionPreference = "Stop"

$RepoRoot = [System.IO.Path]::GetFullPath($PSScriptRoot)

function Show-Usage {
    Write-Host "Usage: build.bat [target] [variant] [test_filter] [options]"
    Write-Host ""
    Write-Host "Targets:"
    Write-Host "  all       Build server, console, client (default)"
    Write-Host "  server    Build ddz_server.exe"
    Write-Host "  client    Build ddz_client.exe (alias: gui)"
    Write-Host "  console   Build ddz_console.exe"
    Write-Host "  test      Build and run unit tests"
    Write-Host "  clean     Remove build\ (or build\<variant>\ if variant given)"
    Write-Host "  help      Show this message"
    Write-Host ""
    Write-Host "Variants:"
    Write-Host "  release   -O2, run full unit tests (default)"
    Write-Host "  debug     -O0 -g, skip unit tests (unless target is test)"
    Write-Host ""
    Write-Host "Test filters (for target=test):"
    Write-Host "  c_compat, combo, game, lan_scan, async_connect, rematch, timeout, display_monitor, avatar, messages, resources"
    Write-Host ""
    Write-Host "Options:"
    Write-Host "  -j<N> | -j <N>   Parallel jobs (default: processor count)"
    Write-Host "  rebuild          Force rebuild of selected targets"
}

# ---------------------------------------------------------------------------
# Parse $args directly (no CmdletBinding so -debug never collides)
# ---------------------------------------------------------------------------
$Target = "all"
$TargetSpecified = $false
$Variant = "release"
$VariantSpecified = $false
$TestFilter = ""
$ForceRebuild = $false
$Jobs = [Environment]::ProcessorCount
if ($Jobs -lt 1) { $Jobs = 1 }
if ($env:JOBS -and ($env:JOBS -match '^\d+$')) {
    $envJobs = [int]$env:JOBS
    if ($envJobs -ge 1) { $Jobs = $envJobs }
}

$ValidTests = @("c_compat", "combo", "game", "lan_scan", "async_connect", "rematch", "timeout", "display_monitor", "avatar", "messages", "resources")

$i = 0
while ($i -lt $args.Count) {
    $raw = [string]$args[$i]
    $arg = $raw.Trim()
    if ($arg -eq "") {
        $i++
        continue
    }
    $low = $arg.ToLowerInvariant()

    if ($low -eq "help" -or $low -eq "-h" -or $low -eq "--help" -or $low -eq "/?") {
        Show-Usage
        exit 0
    }
    elseif ($low -eq "all" -or $low -eq "server" -or $low -eq "client" -or $low -eq "gui" -or $low -eq "console" -or $low -eq "test" -or $low -eq "clean") {
        if ($low -eq "gui") { $Target = "client" } else { $Target = $low }
        $TargetSpecified = $true
    }
    elseif ($low -eq "debug" -or $low -eq "-debug" -or $low -eq "--debug") {
        $Variant = "debug"
        $VariantSpecified = $true
    }
    elseif ($low -eq "release" -or $low -eq "-release" -or $low -eq "--release") {
        $Variant = "release"
        $VariantSpecified = $true
    }
    elseif ($low -eq "rebuild" -or $low -eq "-rebuild" -or $low -eq "--rebuild") {
        $ForceRebuild = $true
    }
    elseif ($low -match '^-j(\d+)$') {
        $Jobs = [int]$Matches[1]
        if ($Jobs -lt 1) { $Jobs = 1 }
    }
    elseif ($low -eq "-j" -or $low -eq "-jobs" -or $low -eq "--jobs") {
        $i++
        if ($i -ge $args.Count) {
            Write-Host "[build] error: missing value after $raw"
            exit 2
        }
        $val = ([string]$args[$i]).Trim()
        if (-not ($val -match '^\d+$')) {
            Write-Host "[build] error: invalid job count '$val'"
            exit 2
        }
        $Jobs = [int]$val
        if ($Jobs -lt 1) { $Jobs = 1 }
    }
    else {
        $normTest = $low
        if ($normTest.StartsWith("test_")) {
            $normTest = $normTest.Substring(5)
        }
        if ($ValidTests -contains $normTest) {
            $TestFilter = $normTest
            if (-not $TargetSpecified) {
                $Target = "test"
                $TargetSpecified = $true
            }
        }
        else {
            Write-Host "[build] unknown argument: $raw"
            Show-Usage
            exit 2
        }
    }
    $i++
}

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------
function Ensure-Dir {
    param([string]$Path)
    if ($Path -and (-not [System.IO.Directory]::Exists($Path))) {
        [void][System.IO.Directory]::CreateDirectory($Path)
    }
}

function Format-WinArg {
    param([string]$Arg)
    if ($null -eq $Arg -or $Arg.Length -eq 0) { return '""' }
    if ($Arg -notmatch '[\s"]') { return $Arg }
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append('"')
    $bs = 0
    for ($k = 0; $k -lt $Arg.Length; $k++) {
        $ch = $Arg[$k]
        if ($ch -eq '\') {
            $bs++
        }
        elseif ($ch -eq '"') {
            if ($bs -gt 0) { [void]$sb.Append('\', $bs * 2) }
            $bs = 0
            [void]$sb.Append('\"')
        }
        else {
            if ($bs -gt 0) { [void]$sb.Append('\', $bs) }
            $bs = 0
            [void]$sb.Append($ch)
        }
    }
    if ($bs -gt 0) { [void]$sb.Append('\', $bs * 2) }
    [void]$sb.Append('"')
    return $sb.ToString()
}

function Format-ArgList {
    param([string[]]$ArgList)
    $parts = New-Object System.Collections.Generic.List[string]
    foreach ($a in $ArgList) {
        [void]$parts.Add((Format-WinArg $a))
    }
    return ($parts -join " ")
}

function Invoke-ParallelTasks {
    param(
        [array]$Tasks,
        [int]$MaxJobs,
        [string]$WorkDir
    )
    if (-not $Tasks -or $Tasks.Count -eq 0) { return $true }

    $queue = New-Object System.Collections.Generic.Queue[object]
    foreach ($t in $Tasks) { $queue.Enqueue($t) }

    $active = New-Object System.Collections.Generic.List[object]
    $failed = $false

    while ($queue.Count -gt 0 -or $active.Count -gt 0) {
        while ((-not $failed) -and ($active.Count -lt $MaxJobs) -and ($queue.Count -gt 0)) {
            $t = $queue.Dequeue()
            $outDir = [System.IO.Path]::GetDirectoryName($t.Output)
            Ensure-Dir $outDir

            $psi = New-Object System.Diagnostics.ProcessStartInfo
            $psi.FileName = $t.Exe
            $psi.Arguments = Format-ArgList $t.Args
            $psi.WorkingDirectory = $WorkDir
            $psi.UseShellExecute = $false
            $psi.RedirectStandardOutput = $true
            $psi.RedirectStandardError = $true
            $psi.CreateNoWindow = $true

            $proc = New-Object System.Diagnostics.Process
            $proc.StartInfo = $psi
            [void]$proc.Start()
            $outTask = $proc.StandardOutput.ReadToEndAsync()
            $errTask = $proc.StandardError.ReadToEndAsync()

            $entry = New-Object PSObject -Property @{
                Task    = $t
                Proc    = $proc
                OutTask = $outTask
                ErrTask = $errTask
            }
            [void]$active.Add($entry)
        }

        if ($active.Count -gt 0) {
            $nextActive = New-Object System.Collections.Generic.List[object]
            $harvested = $false
            foreach ($entry in $active) {
                if ($entry.Proc.HasExited) {
                    $harvested = $true
                    $entry.Proc.WaitForExit()
                    $exitCode = $entry.Proc.ExitCode
                    $stdout = $entry.OutTask.GetAwaiter().GetResult()
                    $stderr = $entry.ErrTask.GetAwaiter().GetResult()
                    $entry.Proc.Dispose()

                    Write-Host $entry.Task.Label
                    if ($stdout -and $stdout.Trim().Length -gt 0) {
                        Write-Host $stdout.TrimEnd()
                    }
                    if ($stderr -and $stderr.Trim().Length -gt 0) {
                        Write-Host $stderr.TrimEnd()
                    }
                    if ($exitCode -ne 0) {
                        Write-Host "[build] FAILED: $($entry.Task.Label) (exit $exitCode)"
                        $failed = $true
                    }
                }
                else {
                    [void]$nextActive.Add($entry)
                }
            }
            $active = $nextActive
            if (-not $harvested -and $active.Count -gt 0) {
                [System.Threading.Thread]::Sleep(15)
            }
        }
    }

    return (-not $failed)
}

function Test-ObjNeedsBuild {
    param(
        [string]$SrcPath,
        [string]$ObjPath,
        [string]$DepPath,
        [bool]$Force,
        [bool]$FlagsDirty
    )
    if ($Force -or $FlagsDirty) { return $true }
    if (-not [System.IO.File]::Exists($ObjPath)) { return $true }
    if (-not [System.IO.File]::Exists($DepPath)) { return $true }

    $objTime = [System.IO.File]::GetLastWriteTimeUtc($ObjPath)
    if ([System.IO.File]::GetLastWriteTimeUtc($SrcPath) -gt $objTime) { return $true }

    $raw = [System.IO.File]::ReadAllText($DepPath)
    if (-not $raw -or $raw.Trim().Length -eq 0) { return $true }

    $norm = $raw -replace "`r`n", "`n"
    $norm = $norm -replace "\\`n", " "
    $lines = $norm -split "`n"
    $ruleLine = ""
    foreach ($ln in $lines) {
        $tr = $ln.Trim()
        if ($tr.Length -gt 0) {
            $ruleLine = $tr
            break
        }
    }
    if ($ruleLine.Length -eq 0) { return $true }

    $depPart = $ruleLine -replace '^(?:[A-Za-z]:)?[^:]*:\s*', ''
    if ($depPart.Length -eq 0) { return $true }

    $marker = [string][char]0
    $depPart = $depPart -replace '\\ ', $marker
    $tokens = $depPart -split '\s+'
    foreach ($tok in $tokens) {
        if (-not $tok -or $tok.Length -eq 0) { continue }
        $dep = $tok.Replace($marker, " ")
        if (-not [System.IO.File]::Exists($dep)) { return $true }
        if ([System.IO.File]::GetLastWriteTimeUtc($dep) -gt $objTime) { return $true }
    }
    return $false
}

function Test-InputsNewer {
    param(
        [string]$TargetPath,
        [string[]]$Inputs,
        [bool]$Force,
        [bool]$FlagsDirty
    )
    if ($Force -or $FlagsDirty) { return $true }
    if (-not [System.IO.File]::Exists($TargetPath)) { return $true }
    $targetTime = [System.IO.File]::GetLastWriteTimeUtc($TargetPath)
    foreach ($inp in $Inputs) {
        if (-not [System.IO.File]::Exists($inp)) { return $true }
        if ([System.IO.File]::GetLastWriteTimeUtc($inp) -gt $targetTime) { return $true }
    }
    return $false
}

function Get-ObjPath {
    param(
        [string]$ObjDir,
        [string]$SrcRel
    )
    $noExt = [System.IO.Path]::ChangeExtension($SrcRel, ".o")
    return (Join-Path $ObjDir $noExt)
}

function Get-DepPath {
    param(
        [string]$ObjDir,
        [string]$SrcRel
    )
    $noExt = [System.IO.Path]::ChangeExtension($SrcRel, ".d")
    return (Join-Path $ObjDir $noExt)
}

# ---------------------------------------------------------------------------
# Main execution inside repository root
# ---------------------------------------------------------------------------
Push-Location $RepoRoot
try {
    $swTotal = [System.Diagnostics.Stopwatch]::StartNew()

    if ($Target -eq "clean") {
        if ($VariantSpecified) {
            $cleanDir = Join-Path "build" $Variant
            if (Test-Path $cleanDir) {
                Remove-Item -Path $cleanDir -Recurse -Force
            }
            Write-Host "[build] cleaned $cleanDir"
        }
        else {
            if (Test-Path "build") {
                Remove-Item -Path "build" -Recurse -Force
            }
            Write-Host "[build] cleaned build\"
        }
        exit 0
    }

    # Resolve toolchain
    $gxxCmd = Get-Command "g++.exe" -ErrorAction SilentlyContinue
    $gccCmd = Get-Command "gcc.exe" -ErrorAction SilentlyContinue
    $windresCmd = Get-Command "windres.exe" -ErrorAction SilentlyContinue

    if (-not $gxxCmd) {
        Write-Host "[build] error: g++.exe not found in PATH"
        exit 1
    }
    if (-not $gccCmd) {
        Write-Host "[build] error: gcc.exe not found in PATH"
        exit 1
    }
    $CXX = $gxxCmd.Source
    $CC = $gccCmd.Source
    $WINDRES = if ($windresCmd) { $windresCmd.Source } else { "" }

    $BuildDir = Join-Path "build" $Variant
    $ObjDir = Join-Path $BuildDir "obj"
    Ensure-Dir $BuildDir
    Ensure-Dir $ObjDir

    $CoreInc = @("-Iinclude", "-Isrc", "-Isrc\net", "-Isrc\server")
    $GuiInc = @("-Isrc\gui", "-Isrc\gui\widgets")
    $OptFlags = if ($Variant -eq "debug") { @("-O0", "-g") } else { @("-O2") }
    $CxxBase = @("-std=c++17") + $OptFlags + @("-Wall", "-Wextra")
    $CBase = @("-std=c99") + $OptFlags + @("-Wall", "-Wextra")
    $LinkBase = @("-static-libgcc", "-static-libstdc++")
    $NetLibs = @("-lws2_32")
    $GuiLibs = @("-leasyxw", "-lgdi32", "-lole32", "-lwinmm", "-lcomdlg32", "-lshell32")

    # Flag signature to invalidate stale objects/binaries on flag changes
    $FlagsSig = "variant=$Variant|cxx=$($CxxBase -join ' ')|c=$($CBase -join ' ')|link=$($LinkBase -join ' ')"
    $StampPath = Join-Path $ObjDir "flags.stamp"
    $FlagsDirty = $true
    if ([System.IO.File]::Exists($StampPath)) {
        $oldSig = [System.IO.File]::ReadAllText($StampPath).Trim()
        if ($oldSig -eq $FlagsSig) {
            $FlagsDirty = $false
        }
    }

    # Explicit source lists (keep in sync with repository files)
    $SrvSrc = @(
        "src\server\main.cpp",
        "src\server\room.cpp",
        "src\server\game.cpp",
        "src\net\tcp.cpp",
        "src\net\avatar_codec.cpp",
        "src\net\sha256.cpp",
        "src\net\res_store.cpp",
        "src\rules\combo.cpp",
        "src\rules\deck.cpp",
        "src\bot\simple_bot.cpp",
        "src\messages.cpp"
    )
    $ConSrc = "demo\console_client\main.c"
    $SharedSrc = @(
        "src\client\client.cpp",
        "src\client\lan_scan.cpp",
        "src\net\tcp.cpp",
        "src\net\avatar_codec.cpp",
        "src\net\sha256.cpp",
        "src\net\res_store.cpp",
        "src\rules\combo.cpp",
        "src\rules\deck.cpp",
        "src\messages.cpp"
    )
    $GuiExtra = @(
        "src\server\room.cpp",
        "src\server\game.cpp",
        "src\bot\simple_bot.cpp"
    )
    $GuiSrc = @(
        "src\gui\main.cpp",
        "src\gui\ui_common.cpp",
        "src\gui\display_monitor.cpp",
        "src\gui\sound.cpp",
        "src\gui\settings_store.cpp",
        "src\gui\avatar_gui.cpp",
        "src\gui\res_gui.cpp",
        "src\gui\scaffold_menu.cpp",
        "src\gui\scaffold_game.cpp",
        "src\gui\page_menu.cpp",
        "src\gui\page_settings.cpp",
        "src\gui\page_credits.cpp",
        "src\gui\page_game.cpp",
        "src\gui\widgets\widget_glow.cpp",
        "src\gui\widgets\widget_button.cpp",
        "src\gui\widgets\widget_slider.cpp",
        "src\gui\widgets\widget_checkbox.cpp",
        "src\gui\widgets\widget_textview.cpp",
        "src\gui\widgets\widget_dropdown.cpp",
        "src\gui\widgets\widget_pack_list.cpp",
        "src\gui\widgets\widget_card.cpp",
        "src\gui\widgets\widget_hand.cpp",
        "src\gui\widgets\widget_avatar.cpp",
        "src\gui\widgets\widget_timer.cpp"
    )

    # Determine what to build and whether to run unit tests
    $BuildServer = ($Target -eq "all" -or $Target -eq "server")
    $BuildConsole = ($Target -eq "all" -or $Target -eq "console")
    $BuildClient = ($Target -eq "all" -or $Target -eq "client")
    $RunTests = ($Target -eq "test") -or ($Variant -eq "release")

    # Planned compile tasks (deduplicated by object path) & link tasks
    $CompileMap = @{}
    $CompileOrder = New-Object System.Collections.Generic.List[string]
    $LinkTasks = New-Object System.Collections.Generic.List[object]
    $TestsToRun = New-Object System.Collections.Generic.List[object]

    $GuiSrcSet = @{}
    foreach ($gs in $GuiSrc) { $GuiSrcSet[$gs] = $true }

    function Add-CompileUnit {
        param(
            [string]$SrcRel,
            [string]$Lang
        )
        $objPath = Get-ObjPath $ObjDir $SrcRel
        if ($CompileMap.ContainsKey($objPath)) { return $objPath }

        $depPath = Get-DepPath $ObjDir $SrcRel
        if ($Lang -eq "c") {
            $compiler = $CC
            $argsList = $CBase + $CoreInc + @("-MMD", "-MP", "-MF", $depPath, "-c", $SrcRel, "-o", $objPath)
        }
        elseif ($Lang -eq "c_compat") {
            $compiler = $CC
            $argsList = @("-std=c99", "-Wall") + $CoreInc + @("-MMD", "-MP", "-MF", $depPath, "-c", $SrcRel, "-o", $objPath)
        }
        elseif ($Lang -eq "gui") {
            $compiler = $CXX
            $argsList = $CxxBase + @("-DUNICODE", "-D_UNICODE") + $CoreInc + $GuiInc + @("-MMD", "-MP", "-MF", $depPath, "-c", $SrcRel, "-o", $objPath)
        }
        elseif ($Lang -eq "test_gui") {
            $compiler = $CXX
            $argsList = $CxxBase + $CoreInc + @("-Isrc\gui", "-MMD", "-MP", "-MF", $depPath, "-c", $SrcRel, "-o", $objPath)
        }
        else {
            $compiler = $CXX
            $argsList = $CxxBase + $CoreInc + @("-MMD", "-MP", "-MF", $depPath, "-c", $SrcRel, "-o", $objPath)
        }

        $unit = New-Object PSObject -Property @{
            Src    = $SrcRel
            Obj    = $objPath
            Dep    = $depPath
            Exe    = $compiler
            Args   = $argsList
            Label  = "[CC] $SrcRel"
            IsRes  = $false
        }
        $CompileMap[$objPath] = $unit
        [void]$CompileOrder.Add($objPath)
        return $objPath
    }

    function Add-LinkTarget {
        param(
            [string]$ExePath,
            [string[]]$Inputs,
            [string[]]$SysFlags,
            [string[]]$Libs,
            [string]$Label
        )
        $argsList = $LinkBase + $SysFlags + @("-o", $ExePath) + $Inputs + $Libs
        $lt = New-Object PSObject -Property @{
            Output = $ExePath
            Inputs = $Inputs
            Exe    = $CXX
            Args   = $argsList
            Label  = $Label
        }
        [void]$LinkTasks.Add($lt)
    }

    # 1. Server
    if ($BuildServer) {
        $objs = New-Object System.Collections.Generic.List[string]
        foreach ($s in $SrvSrc) {
            [void]$objs.Add((Add-CompileUnit $s "cxx"))
        }
        $srvExe = Join-Path $BuildDir "ddz_server.exe"
        Add-LinkTarget $srvExe $objs.ToArray() @("-mconsole") $NetLibs "[LD] $srvExe"
    }

    # 2. Console client
    if ($BuildConsole) {
        if (-not [System.IO.File]::Exists($ConSrc)) {
            Write-Host "[build] skip ddz_console.exe (not created yet)"
        }
        else {
            $objs = New-Object System.Collections.Generic.List[string]
            [void]$objs.Add((Add-CompileUnit $ConSrc "c"))
            foreach ($s in $SharedSrc) {
                [void]$objs.Add((Add-CompileUnit $s "cxx"))
            }
            [void]$objs.Add((Add-CompileUnit "src\bot\simple_bot.cpp" "cxx"))
            $conExe = Join-Path $BuildDir "ddz_console.exe"
            Add-LinkTarget $conExe $objs.ToArray() @("-mconsole") $NetLibs "[LD] $conExe"
        }
    }

    # 3. GUI client
    if ($BuildClient) {
        if (-not [System.IO.File]::Exists("src\gui\main.cpp")) {
            Write-Host "[build] skip ddz_client.exe (not created yet)"
        }
        else {
            $objs = New-Object System.Collections.Generic.List[string]
            foreach ($s in $GuiSrc) {
                [void]$objs.Add((Add-CompileUnit $s "gui"))
            }
            foreach ($s in $SharedSrc) {
                [void]$objs.Add((Add-CompileUnit $s "cxx"))
            }
            foreach ($s in $GuiExtra) {
                [void]$objs.Add((Add-CompileUnit $s "cxx"))
            }
            if ([System.IO.File]::Exists("src\gui\resource.rc")) {
                if (-not $WINDRES) {
                    Write-Host "[build] error: windres.exe not found in PATH (required for resource.rc)"
                    exit 1
                }
                $resObj = Join-Path $ObjDir "gui_res.o"
                $resInputs = New-Object System.Collections.Generic.List[string]
                [void]$resInputs.Add("src\gui\resource.rc")
                if ([System.IO.File]::Exists("src\gui\resource.h")) {
                    [void]$resInputs.Add("src\gui\resource.h")
                }
                if (Test-Path "src\gui\sounds") {
                    $wavs = Get-ChildItem -Path "src\gui\sounds" -Filter "*.wav" -File
                    foreach ($w in $wavs) {
                        [void]$resInputs.Add((Join-Path "src\gui\sounds" $w.Name))
                    }
                }
                $resUnit = New-Object PSObject -Property @{
                    Src       = "src\gui\resource.rc"
                    Obj       = $resObj
                    ResInputs = $resInputs.ToArray()
                    Exe       = $WINDRES
                    Args      = @("--include-dir=src\gui", "-i", "src\gui\resource.rc", "-o", $resObj)
                    Label     = "[RC] src\gui\resource.rc -> gui_res.o"
                    IsRes     = $true
                }
                $CompileMap[$resObj] = $resUnit
                [void]$CompileOrder.Add($resObj)
                [void]$objs.Add($resObj)
            }
            $guiExe = Join-Path $BuildDir "ddz_client.exe"
            Add-LinkTarget $guiExe $objs.ToArray() @("-mwindows") ($GuiLibs + $NetLibs) "[LD] $guiExe"
        }
    }

    # 4. Unit tests
    if ($RunTests) {
        $TestDefs = @(
            @{
                Name = "c_compat"
                Type = "compile_only"
                Src  = "tests\c_compat.c"
            },
            @{
                Name = "combo"
                Type = "exe"
                Sources = @("tests\test_combo.cpp", "src\rules\combo.cpp")
                Libs = @()
                TestLang = "cxx"
            },
            @{
                Name = "game"
                Type = "exe"
                Sources = @("tests\test_game.cpp", "src\server\game.cpp", "src\rules\combo.cpp", "src\rules\deck.cpp", "src\bot\simple_bot.cpp")
                Libs = @()
                TestLang = "cxx"
            },
            @{
                Name = "lan_scan"
                Type = "exe"
                Sources = @("tests\test_lan_scan.cpp", "src\server\room.cpp", "src\server\game.cpp", "src\bot\simple_bot.cpp") + $SharedSrc
                Libs = $NetLibs
                TestLang = "cxx"
            },
            @{
                Name = "async_connect"
                Type = "exe"
                Sources = @("tests\test_async_connect.cpp", "src\server\room.cpp", "src\server\game.cpp", "src\bot\simple_bot.cpp") + $SharedSrc
                Libs = $NetLibs
                TestLang = "cxx"
            },
            @{
                Name = "rematch"
                Type = "exe"
                Sources = @("tests\test_rematch.cpp", "src\server\room.cpp", "src\server\game.cpp", "src\bot\simple_bot.cpp") + $SharedSrc
                Libs = $NetLibs
                TestLang = "cxx"
            },
            @{
                Name = "timeout"
                Type = "exe"
                Sources = @("tests\test_timeout.cpp", "src\server\room.cpp", "src\server\game.cpp", "src\bot\simple_bot.cpp") + $SharedSrc
                Libs = $NetLibs
                TestLang = "cxx"
            },
            @{
                Name = "display_monitor"
                Type = "exe"
                Sources = @("tests\test_display_monitor.cpp", "src\gui\display_monitor.cpp", "src\gui\settings_store.cpp")
                Libs = @("-luser32", "-lgdi32")
                TestLang = "test_gui"
            },
            @{
                Name = "avatar"
                Type = "exe"
                Sources = @("tests\test_avatar.cpp", "src\server\room.cpp", "src\server\game.cpp", "src\bot\simple_bot.cpp") + $SharedSrc
                Libs = $NetLibs
                TestLang = "cxx"
            },
            @{
                Name = "messages"
                Type = "exe"
                Sources = @("tests\test_messages.cpp", "src\server\room.cpp", "src\server\game.cpp", "src\bot\simple_bot.cpp") + $SharedSrc
                Libs = $NetLibs
                TestLang = "cxx"
            },
            @{
                Name = "resources"
                Type = "exe"
                Sources = @("tests\test_resources.cpp", "src\server\room.cpp", "src\server\game.cpp", "src\bot\simple_bot.cpp") + $SharedSrc
                Libs = $NetLibs
                TestLang = "cxx"
            }
        )

        foreach ($td in $TestDefs) {
            if ($TestFilter -ne "" -and $td.Name -ne $TestFilter) { continue }

            if ($td.Type -eq "compile_only") {
                [void](Add-CompileUnit $td.Src "c_compat")
            }
            else {
                $objs = New-Object System.Collections.Generic.List[string]
                $first = $true
                foreach ($s in $td.Sources) {
                    if ($first) {
                        [void]$objs.Add((Add-CompileUnit $s $td.TestLang))
                        $first = $false
                    }
                    elseif ($GuiSrcSet.ContainsKey($s)) {
                        [void]$objs.Add((Add-CompileUnit $s "gui"))
                    }
                    else {
                        [void]$objs.Add((Add-CompileUnit $s "cxx"))
                    }
                }
                $tExe = Join-Path $BuildDir ("test_" + $td.Name + ".exe")
                Add-LinkTarget $tExe $objs.ToArray() @("-mconsole") $td.Libs "[LD] $tExe"
                [void]$TestsToRun.Add((New-Object PSObject -Property @{ Name = $td.Name; Exe = $tExe }))
            }
        }
    }

    # -----------------------------------------------------------------------
    # Phase 1: Parallel compile
    # -----------------------------------------------------------------------
    $pendingCompiles = New-Object System.Collections.Generic.List[object]
    foreach ($objKey in $CompileOrder) {
        $u = $CompileMap[$objKey]
        $needs = $false
        if ($u.IsRes) {
            $needs = Test-InputsNewer $u.Obj $u.ResInputs $ForceRebuild $FlagsDirty
        }
        else {
            $needs = Test-ObjNeedsBuild $u.Src $u.Obj $u.Dep $ForceRebuild $FlagsDirty
        }
        if ($needs) {
            $task = New-Object PSObject -Property @{
                Exe    = $u.Exe
                Args   = $u.Args
                Output = $u.Obj
                Label  = $u.Label
            }
            [void]$pendingCompiles.Add($task)
        }
    }

    Write-Host "[build] target=$Target variant=$Variant jobs=$Jobs (compile=$($pendingCompiles.Count)/$($CompileOrder.Count))"
    if ($pendingCompiles.Count -gt 0) {
        $ok = Invoke-ParallelTasks $pendingCompiles.ToArray() $Jobs $RepoRoot
        if (-not $ok) { exit 1 }
    }

    # -----------------------------------------------------------------------
    # Phase 2: Parallel link
    # -----------------------------------------------------------------------
    $pendingLinks = New-Object System.Collections.Generic.List[object]
    foreach ($lt in $LinkTasks) {
        if (Test-InputsNewer $lt.Output $lt.Inputs $ForceRebuild $FlagsDirty) {
            $task = New-Object PSObject -Property @{
                Exe    = $lt.Exe
                Args   = $lt.Args
                Output = $lt.Output
                Label  = $lt.Label
            }
            [void]$pendingLinks.Add($task)
        }
    }

    if ($pendingLinks.Count -gt 0) {
        $ok = Invoke-ParallelTasks $pendingLinks.ToArray() $Jobs $RepoRoot
        if (-not $ok) { exit 1 }
    }

    if ($FlagsDirty) {
        [System.IO.File]::WriteAllText($StampPath, $FlagsSig + "`r`n")
    }

    # -----------------------------------------------------------------------
    # Phase 3: Sequential unit tests
    # -----------------------------------------------------------------------
    if ($TestsToRun.Count -gt 0) {
        foreach ($tr in $TestsToRun) {
            Write-Host "[TEST] $($tr.Exe)"
            & $tr.Exe
            if ($LASTEXITCODE -ne 0) {
                Write-Host "[build] TEST FAILED: $($tr.Exe) (exit $LASTEXITCODE)"
                exit $LASTEXITCODE
            }
        }
    }

    $swTotal.Stop()
    $elapsedStr = "{0:F2}" -f $swTotal.Elapsed.TotalSeconds
    if ($RunTests) {
        Write-Host "[build] OK (target=$Target, variant=$Variant, tests=ran, ${elapsedStr}s)"
    }
    else {
        Write-Host "[build] OK (target=$Target, variant=$Variant, tests=skipped, ${elapsedStr}s)"
    }
    exit 0
}
finally {
    Pop-Location
}
