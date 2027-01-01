[CmdletBinding()]
param(
    [ValidatePattern('^\d+\.\d+\.\d+(?:\.\d+)?$')]
    [string]$Version,

    [switch]$NoArchive
)

$ErrorActionPreference = 'Stop'

$repositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$msys2Root = if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' }
$ucrtPrefix = Join-Path $msys2Root 'ucrt64'
$toolchainDirectory = Join-Path $ucrtPrefix 'bin'
$cmakePath = Join-Path $toolchainDirectory 'cmake.exe'
$deployToolPath = Join-Path $toolchainDirectory 'windeployqt.exe'
$dependencyToolPath = Join-Path $toolchainDirectory 'objdump.exe'
# 优先使用环境变量或本机安装的官方 Qt (MSVC)，未设置 MSYS2_ROOT 时默认走 MSVC 发布。
$qtPrefix = if ($env:QT_ROOT_DIR -and (Test-Path -LiteralPath (Join-Path $env:QT_ROOT_DIR 'bin\windeployqt.exe'))) {
    $env:QT_ROOT_DIR
} elseif ($env:Qt6_DIR -and (Test-Path -LiteralPath (Join-Path $env:Qt6_DIR 'bin\windeployqt.exe'))) {
    $env:Qt6_DIR
} elseif (Test-Path -LiteralPath 'C:\Qt\bin\windeployqt.exe') {
    'C:\Qt'
} else {
    Join-Path $repositoryRoot 'build\windows-msvc\qt-sdk'
}
$qtBin = Join-Path $qtPrefix 'bin'
$useMsvc = (-not $env:MSYS2_ROOT) -and (Test-Path -LiteralPath (Join-Path $qtBin 'windeployqt.exe'))
$ninjaPath = $null
if ($useMsvc) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vsDirectory = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.CMake.Project -property installationPath
    if (-not $vsDirectory) { throw '未找到 Visual Studio C++ 和 CMake 组件。' }
    Import-Module (Join-Path $vsDirectory 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $vsDirectory -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
    $toolchainDirectory = $qtBin
    $cmakePath = Join-Path $vsDirectory 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    $ninjaPath = Join-Path $vsDirectory 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    $deployToolPath = Join-Path $toolchainDirectory 'windeployqt.exe'
    $dependencyToolPath = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64\dumpbin.exe'
}
$buildDirectory = Join-Path $repositoryRoot $(if ($useMsvc) { 'build\windows-msvc' } else { 'build\publish-ucrt64' })
$artifactsDirectory = Join-Path $repositoryRoot 'dist'
$deploymentDirectory = Join-Path $buildDirectory 'bin\Release'
$pluginDirectories = @('iconengines', 'imageformats', 'networkinformation', 'platforms', 'sqldrivers', 'tls')
if ([string]::IsNullOrWhiteSpace($Version)) {
    $Version = '2.5.38'
}
$archiveName = "PasteOrbit-$Version-win-x64.zip"
$archivePath = Join-Path $artifactsDirectory $archiveName

function Copy-ToolchainRuntimeDependencies {
    param([Parameter(Mandatory)][string]$Directory)

    $bundledNames = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $pendingBinaries = [System.Collections.Generic.Queue[string]]::new()
    $binaryPaths = @((Join-Path $Directory 'PasteOrbit.exe'))
    $binaryPaths += @(Get-ChildItem -LiteralPath $Directory -File -Filter '*.dll' | Where-Object { $_.Name -notin @('dxcompiler.dll', 'dxil.dll') } | ForEach-Object { $_.FullName })
    foreach ($name in $pluginDirectories) {
        $pluginPath = Join-Path $Directory $name
        if (Test-Path -LiteralPath $pluginPath) {
            $binaryPaths += @(Get-ChildItem -LiteralPath $pluginPath -Recurse -File -Filter '*.dll' | ForEach-Object { $_.FullName })
        }
    }
    foreach ($binaryPath in $binaryPaths) {
        $binary = Get-Item -LiteralPath $binaryPath
        [void]$bundledNames.Add($binary.Name)
        $pendingBinaries.Enqueue($binary.FullName)
    }

    # 按实际导入递归补齐运行库；MSVC 从当前工具集的 CRT 目录取文件。
    while ($pendingBinaries.Count -gt 0) {
        $binaryPath = $pendingBinaries.Dequeue()
        $imports = if ($useMsvc) {
            & $dependencyToolPath /nologo /dependents $binaryPath 2>&1
        } else {
            & $dependencyToolPath -p $binaryPath 2>&1
        }
        if ($LASTEXITCODE -ne 0) {
            throw "无法读取运行库依赖：$binaryPath"
        }

        foreach ($line in $imports) {
            $pattern = if ($useMsvc) { '^\s+([^\s]+\.dll)\s*$' } else { '^\s*DLL Name:\s*(.+)$' }
            if ("$line" -notmatch $pattern) {
                continue
            }

            $dependencyName = $Matches[1].Trim()
            if ($dependencyName -match '^(api-ms-|ext-ms-)' -or $bundledNames.Contains($dependencyName)) {
                continue
            }

            $dependencySource = Join-Path $(if ($useMsvc) { $crtDirectory.FullName } else { $toolchainDirectory }) $dependencyName
            # MSVC 优先使用随包 CRT，不能因开发机 System32 已安装而漏带。
            if ((-not $useMsvc -or -not (Test-Path -LiteralPath $dependencySource -PathType Leaf)) -and
                (Test-Path -LiteralPath (Join-Path $env:WINDIR "System32\$dependencyName") -PathType Leaf)) {
                continue
            }

            if (-not (Test-Path -LiteralPath $dependencySource -PathType Leaf)) {
                throw "未找到运行依赖：$dependencyName（来自 $binaryPath）"
            }

            $dependencyTarget = Join-Path $Directory $dependencyName
            Copy-Item -LiteralPath $dependencySource -Destination $dependencyTarget -Force
            [void]$bundledNames.Add($dependencyName)
            $pendingBinaries.Enqueue($dependencyTarget)
        }
    }
}

if ((-not (Test-Path -LiteralPath $cmakePath -PathType Leaf)) -or (-not (Test-Path -LiteralPath $deployToolPath -PathType Leaf)) -or (-not (Test-Path -LiteralPath $dependencyToolPath -PathType Leaf))) {
    throw '未找到 CMake、Qt 部署工具或运行库依赖检查工具，请检查所选工具链。'
}
$env:PATH = "$toolchainDirectory;$env:PATH"

if ($useMsvc) {
    if ($env:GITHUB_ACTIONS -eq 'true') {
        # CI 环境（如 VS 2022）使用 Ninja + MSVC 直接构建，不强依赖本机 VS 2026 preset。
        & $cmakePath -S $repositoryRoot -B $buildDirectory -G Ninja -DCMAKE_BUILD_TYPE=Release `
            "-DPASTEORBIT_VERSION=$Version" "-DCMAKE_PREFIX_PATH=$qtPrefix" `
            "-DCMAKE_MAKE_PROGRAM=$ninjaPath"
        if ($LASTEXITCODE -ne 0) {
            throw "CMake 配置失败，退出代码：$LASTEXITCODE"
        }

        & $cmakePath --build $buildDirectory --parallel 4
        if ($LASTEXITCODE -ne 0) {
            throw "Qt Release 构建失败，退出代码：$LASTEXITCODE"
        }
    } else {
        # 本地发布复用日常 Release 构建及目标进程处理，不再维护第二份 MSVC 缓存。
        & (Join-Path $PSScriptRoot 'Build.ps1') -Configuration Release -Version $Version
    }
} else {
    & $cmakePath -S $repositoryRoot -B $buildDirectory -G Ninja -DCMAKE_BUILD_TYPE=Release `
        "-DPASTEORBIT_VERSION=$Version" "-DCMAKE_PREFIX_PATH=$ucrtPrefix" `
        "-DCMAKE_CXX_COMPILER=$(Join-Path $toolchainDirectory 'g++.exe')"
    if ($LASTEXITCODE -ne 0) {
        throw "CMake 配置失败，退出代码：$LASTEXITCODE"
    }

    & $cmakePath --build $buildDirectory --parallel 4
    if ($LASTEXITCODE -ne 0) {
        throw "Qt Release 构建失败，退出代码：$LASTEXITCODE"
    }
}

$builtExecutable = Join-Path $buildDirectory 'bin\Release\PasteOrbit.exe'
if (-not (Test-Path -LiteralPath $builtExecutable -PathType Leaf)) {
    throw "未找到 Qt 构建产物：$builtExecutable"
}
# 直接在 Release 输出目录补齐发布依赖，不再复制程序。
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'LICENSE.txt') -Destination $deploymentDirectory
# Widgets 使用光栅绘制，无需部署 Direct3D 着色器编译器。
# 使用 Windows 原生网络后端；不部署 TUIO、GLib 和应用未使用的数据库驱动。
# 必须先筛选插件，再收集动态依赖，避免把 GLib 的整条 DLL 依赖链带入发布包。
& $deployToolPath --release --no-translations --no-compiler-runtime --no-system-dxc-compiler --no-system-d3d-compiler `
    --skip-plugin-types generic,styles `
    --exclude-plugins qglib,qsqlibase,qsqlmimer,qsqloci,qsqlmysql,qsqlodbc,qsqlpsql `
    --dir $deploymentDirectory $builtExecutable
if ($LASTEXITCODE -ne 0) {
    throw "Qt 运行库部署失败，退出代码：$LASTEXITCODE"
}
if ($useMsvc) {
    # 后续只复制实际依赖的发布版 CRT，不整包带入 C++/CX 等未使用运行库。
    $redistRoot = Join-Path $env:VCToolsRedistDir 'x64'
    $crtDirectory = Get-ChildItem -LiteralPath $redistRoot -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
    if (-not $crtDirectory) { throw "未找到 MSVC 发布版运行库：$redistRoot" }
}
# MSYS2 的 windeployqt 不会稳定复制 MinGW 与 SQLite 插件的动态依赖，先显式带上基础运行库。
foreach ($runtimeName in $(if ($useMsvc) { @() } else { @('libgcc_s_seh-1.dll', 'libstdc++-6.dll', 'libwinpthread-1.dll', 'libsqlite3-0.dll') })) {
    $runtimePath = Join-Path $toolchainDirectory $runtimeName
    if (-not (Test-Path -LiteralPath $runtimePath -PathType Leaf)) {
        throw "缺少 Qt 运行依赖：$runtimePath"
    }
    Copy-Item -LiteralPath $runtimePath -Destination (Join-Path $deploymentDirectory $runtimeName) -Force
}
# 应用只使用 SQLite，移除未用驱动及其额外依赖，缩小发布包并避免无关插件探测。
foreach ($driverName in @('qsqlibase.dll', 'qsqlmimer.dll', 'qsqloci.dll', 'qsqlmysql.dll', 'qsqlodbc.dll', 'qsqlpsql.dll')) {
    Remove-Item -LiteralPath (Join-Path $deploymentDirectory "sqldrivers\$driverName") -Force -ErrorAction SilentlyContinue
}
Remove-Item -LiteralPath (Join-Path $deploymentDirectory 'networkinformation\qglib.dll') -Force -ErrorAction SilentlyContinue
Copy-ToolchainRuntimeDependencies -Directory $deploymentDirectory
New-Item -ItemType Directory -Path (Join-Path $deploymentDirectory 'Assets') -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'src\resources\icons\PasteOrbit.ico') `
    -Destination (Join-Path $deploymentDirectory 'Assets\PasteOrbit.ico') -Force

if (-not $NoArchive) {
    New-Item -ItemType Directory -Path $artifactsDirectory -Force | Out-Null
    $packagePaths = @($builtExecutable, (Join-Path $deploymentDirectory 'LICENSE.txt'), (Join-Path $deploymentDirectory 'Assets'))
    $packagePaths += @(Get-ChildItem -LiteralPath $deploymentDirectory -File -Filter '*.dll' | Where-Object { $_.Name -notin @('dxcompiler.dll', 'dxil.dll') } | ForEach-Object { $_.FullName })
    foreach ($name in $pluginDirectories) {
        $path = Join-Path $deploymentDirectory $name
        if (Test-Path -LiteralPath $path) { $packagePaths += $path }
    }
    # 仅打包运行文件，避免把构建目录中遗留的测试文件带入发布包。
    Compress-Archive -LiteralPath $packagePaths -DestinationPath $archivePath -CompressionLevel Optimal -Force
}

Write-Host "Release 目录：$deploymentDirectory"
if (-not $NoArchive) {
    Write-Host "压缩包：$archivePath"
}
