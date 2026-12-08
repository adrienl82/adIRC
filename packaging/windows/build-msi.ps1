# SPDX-License-Identifier: GPL-3.0-or-later
#
# Makes the Windows installer, adIRC-windows-x64.msi, from an installed build,
# with what Windows has: the database API of Windows Installer (msi.dll,
# through its automation interface) and makecab. No other tool (WiX...).
#
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#   cmake --install build --prefix C:/adirc-stage/adIRC
#   powershell -ExecutionPolicy Bypass -File packaging\windows\build-msi.ps1 -Stage C:\adirc-stage\adIRC
#
# The package installs adIRC for all users in Program Files\adIRC, with a
# shortcut in the Start menu, and replaces the version already installed
# (the UpgradeCode below never changes, the ProductCode does each time). It
# takes the installed files except two that the deployment of Qt puts there:
# the SQL drivers other than SQLite (adIRC does not use them, and their client
# libraries are missing), and vc_redist.x64.exe, which a package cannot run:
# the Visual C++ runtime DLLs go next to adIRC.exe instead, from the
# redistributable folder of Visual Studio.
#
# The path of the sources is compiled in (the manual of a build that is not
# installed): build a release from a neutral path, such as a drive letter
# given to the sources with subst.

param(
    # The prefix given to cmake --install
    [Parameter(Mandatory = $true)] [string] $Stage,
    # The package to write
    [string] $Output = 'adIRC-windows-x64.msi',
    # The Visual C++ runtime DLLs (a Microsoft.VC*.CRT folder); by default
    # those of the latest Visual Studio, found with vswhere
    [string] $RuntimeDir = ''
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# Never changes: Windows recognizes the installed versions of adIRC by it
$UpgradeCode = '{1D3DEFAD-9981-49D0-9120-32CB10D0F95B}'
$Product = 'adIRC'
$Manufacturer = 'adIRC'
$Url = 'https://github.com/adrienl82/adIRC'
$Runtime = @('msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')

# The automation objects of Windows Installer have no type library that
# PowerShell can use: everything goes through IDispatch, integers typed and
# the values unwrapped (COM refuses a string a cmdlet wrapped in a PSObject)
function Invoke-Com($Object, [string] $Member, [string] $Kind, [object[]] $Arguments = @()) {
    $plain = New-Object 'object[]' $Arguments.Count
    for ($i = 0; $i -lt $Arguments.Count; $i++) {
        $value = $Arguments[$i]
        if ($value -is [Management.Automation.PSObject]) { $value = $value.PSObject.BaseObject }
        $plain[$i] = $value
    }
    return $Object.GetType().InvokeMember($Member, [Reflection.BindingFlags]$Kind, $null, $Object, $plain)
}

$md5 = [Security.Cryptography.MD5]::Create()
function Get-Hash([string] $Text) {
    $bytes = $md5.ComputeHash([Text.Encoding]::UTF8.GetBytes($Text))
    return -join ($bytes | ForEach-Object { $_.ToString('x2') })
}

# The same GUID for the same text: a file keeps its component from one
# version to the next
function Get-StableGuid([string] $Text) {
    $h = Get-Hash ($UpgradeCode + '|' + $Text)
    $variant = '89ab'[[Convert]::ToInt32($h.Substring(16, 1), 16) -band 3]
    $h = $h.Substring(0, 12) + '3' + $h.Substring(13, 3) + $variant + $h.Substring(17)
    return ('{' + $h.Substring(0, 8) + '-' + $h.Substring(8, 4) + '-' + $h.Substring(12, 4) + '-' +
            $h.Substring(16, 4) + '-' + $h.Substring(20, 12) + '}').ToUpperInvariant()
}

# A name as the File and Directory tables want it: the name itself when it is
# a short (8.3) name, else short|long with a short name of its own, unique in
# its folder (files and folders together)
$shortNames = @{}
function Get-MsiName([string] $Directory, [string] $Long) {
    if (-not $shortNames.ContainsKey($Directory)) {
        $shortNames[$Directory] = New-Object 'System.Collections.Generic.HashSet[string]'
    }
    $taken = $shortNames[$Directory]
    if ($Long -match '^[A-Za-z0-9_-]{1,8}(\.[A-Za-z0-9_-]{1,3})?$' -and $taken.Add($Long.ToLowerInvariant())) {
        return $Long
    }
    $extension = ''
    $dot = $Long.LastIndexOf('.')
    if ($dot -gt 0) {
        $extension = $Long.Substring($dot + 1) -replace '[^A-Za-z0-9]', ''
        if ($extension.Length -gt 3) { $extension = $extension.Substring(0, 3) }
        if ($extension) { $extension = '.' + $extension.ToLowerInvariant() }
    }
    for ($n = 0; ; $n++) {
        $short = (Get-Hash "$Directory/$Long/$n").Substring(0, 8) + $extension
        if ($taken.Add($short)) { return "$short|$Long" }
    }
}

# An IDT file, the text form of a table that Database.Import reads
function Write-Idt([string] $Folder, [string] $Table, [string[]] $Columns, [string[]] $Types, [string[]] $Keys, $Rows) {
    $lines = New-Object 'System.Collections.Generic.List[string]'
    $lines.Add($Columns -join "`t")
    $lines.Add($Types -join "`t")
    $lines.Add((@($Table) + $Keys) -join "`t")
    foreach ($row in $Rows) {
        $cells = foreach ($value in $row) {
            $text = if ($null -eq $value) { '' } else { [string]$value }
            if ($text -match "[`t`r`n]") { throw "A tab or a line break in the $Table table: $text" }
            $text
        }
        $lines.Add(@($cells) -join "`t")
    }
    [IO.File]::WriteAllText((Join-Path $Folder "$Table.idt"), (($lines -join "`r`n") + "`r`n"),
                            [Text.Encoding]::GetEncoding(1252))
}

function Get-Sequence($Actions) {
    $rows = New-Object 'System.Collections.Generic.List[object]'
    foreach ($a in $Actions) { $rows.Add(@($a[0], '', $a[1])) }
    return , $rows
}

# --- What goes in the package ------------------------------------------------

$stageDir = (Resolve-Path -LiteralPath $Stage).Path.TrimEnd('\')
$exe = Join-Path $stageDir 'bin\adIRC.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "No bin\adIRC.exe in $stageDir" }
$msi = if ([IO.Path]::IsPathRooted($Output)) { $Output } else { Join-Path (Get-Location).Path $Output }
$msi = [IO.Path]::GetFullPath($msi)

if (-not $RuntimeDir) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vs) {
        $RuntimeDir = Get-ChildItem -LiteralPath (Join-Path $vs 'VC\Redist\MSVC') -Directory |
            Where-Object { $_.Name -match '^\d+(\.\d+)+$' } |
            Sort-Object { [version]$_.Name } -Descending |
            ForEach-Object { Get-ChildItem -LiteralPath (Join-Path $_.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue } |
            Select-Object -First 1 -ExpandProperty FullName
    }
    if (-not $RuntimeDir) { throw 'No Visual C++ runtime found: give its folder with -RuntimeDir' }
}

$files = New-Object 'System.Collections.Generic.List[object]'
foreach ($f in Get-ChildItem -LiteralPath $stageDir -Recurse -File) {
    $target = $f.FullName.Substring($stageDir.Length + 1).Replace('\', '/')
    $otherDriver = $target -like 'plugins/sqldrivers/*' -and $target -ne 'plugins/sqldrivers/qsqlite.dll'
    if ($target -eq 'bin/vc_redist.x64.exe' -or $otherDriver) { continue }
    $files.Add([pscustomobject]@{ Source = $f.FullName; Target = $target; Key = '' })
}
foreach ($name in $Runtime) {
    $source = Join-Path $RuntimeDir $name
    if (-not (Test-Path -LiteralPath $source)) { throw "Missing $source" }
    if (-not ($files | Where-Object { $_.Target -eq "bin/$name" })) {
        $files.Add([pscustomobject]@{ Source = $source; Target = "bin/$name"; Key = '' })
    }
}
foreach ($f in $files) {
    if ($f.Target -notmatch '^[\x21-\x7E][\x20-\x7E]*$') { throw "A name this script does not handle: $($f.Target)" }
}
$files = @($files | Sort-Object { $_.Target.ToLowerInvariant() })

$installer = New-Object -ComObject WindowsInstaller.Installer
$fileVersion = [string](Invoke-Com $installer 'FileVersion' 'InvokeMethod' @($exe, [int]0))
$parts = $fileVersion.Split('.')
if ($parts.Count -lt 3) { throw "No version in adIRC.exe: '$fileVersion'" }
$version = '{0}.{1}.{2}' -f $parts[0], $parts[1], $parts[2]
$productCode = '{' + [guid]::NewGuid().ToString().ToUpperInvariant() + '}'
$packageCode = '{' + [guid]::NewGuid().ToString().ToUpperInvariant() + '}'

# --- The tables --------------------------------------------------------------

$directoryRows = New-Object 'System.Collections.Generic.List[object]'
$directoryRows.Add(@('TARGETDIR', '', 'SourceDir'))
$directoryRows.Add(@('ProgramFiles64Folder', 'TARGETDIR', '.'))
$directoryRows.Add(@('ProgramMenuFolder', 'TARGETDIR', '.'))
$directoryRows.Add(@('INSTALLDIR', 'ProgramFiles64Folder', $Product))
$dirKeys = @{ '' = 'INSTALLDIR' }
$dirs = New-Object 'System.Collections.Generic.HashSet[string]'
foreach ($f in $files) {
    $d = $f.Target
    while ($d.Contains('/')) {
        $d = $d.Substring(0, $d.LastIndexOf('/'))
        [void]$dirs.Add($d)
    }
}
foreach ($d in ($dirs | Sort-Object { ($_ -split '/').Count }, { $_.ToLowerInvariant() })) {
    $slash = $d.LastIndexOf('/')
    $parent = if ($slash -lt 0) { '' } else { $d.Substring(0, $slash) }
    $key = 'dir' + (Get-Hash $d.ToLowerInvariant())
    $dirKeys[$d] = $key
    $directoryRows.Add(@($key, $dirKeys[$parent], (Get-MsiName $dirKeys[$parent] $d.Substring($slash + 1))))
}

$fileRows = New-Object 'System.Collections.Generic.List[object]'
$hashRows = New-Object 'System.Collections.Generic.List[object]'
$componentRows = New-Object 'System.Collections.Generic.List[object]'
$featureComponentRows = New-Object 'System.Collections.Generic.List[object]'
$sequence = 0
$installedBytes = 0
foreach ($f in $files) {
    $sequence++
    $id = Get-Hash $f.Target.ToLowerInvariant()
    $f.Key = 'fil' + $id
    $slash = $f.Target.LastIndexOf('/')
    $dirKey = $dirKeys[$(if ($slash -lt 0) { '' } else { $f.Target.Substring(0, $slash) })]
    $size = (Get-Item -LiteralPath $f.Source).Length
    $installedBytes += $size
    # A versioned file (a program, a DLL) with its version and language, as
    # Windows Installer reads them; another one with its hash
    $fv = ''
    try { $fv = [string](Invoke-Com $installer 'FileVersion' 'InvokeMethod' @($f.Source, [int]0)) } catch { $fv = '' }
    $language = ''
    if ($fv) {
        try { $language = [string](Invoke-Com $installer 'FileVersion' 'InvokeMethod' @($f.Source, [int]1)) } catch { $language = '' }
        if (-not $language) { $language = '0' }
    } else {
        # Lets a repair or an upgrade leave an unchanged file alone
        $hash = Invoke-Com $installer 'FileHash' 'InvokeMethod' @($f.Source, [int]0)
        $hashParts = foreach ($n in 1..4) { Invoke-Com $hash 'IntegerData' 'GetProperty' @([int]$n) }
        $hashRows.Add(@($f.Key, 0) + $hashParts)
    }
    # One component a file, 64-bit (256), the file as its key path
    $componentRows.Add(@(('cmp' + $id), (Get-StableGuid ('component:' + $f.Target.ToLowerInvariant())), $dirKey, 256, '', $f.Key))
    $featureComponentRows.Add(@('Complete', ('cmp' + $id)))
    # Vital (512): its copy failing fails the installation
    $fileRows.Add(@($f.Key, ('cmp' + $id), (Get-MsiName $dirKey $f.Target.Substring($slash + 1)), $size, $fv, $language, 512, $sequence))
}
$exeFile = @($files | Where-Object { $_.Target -eq 'bin/adIRC.exe' })[0]

$propertyRows = @(
    @('ProductCode', $productCode),
    @('ProductName', $Product),
    @('ProductVersion', $version),
    @('ProductLanguage', '1033'),
    @('Manufacturer', $Manufacturer),
    @('UpgradeCode', $UpgradeCode),
    @('ALLUSERS', '1'),
    @('ARPPRODUCTICON', 'adirc.ico'),
    @('ARPURLINFOABOUT', $Url),
    @('ARPHELPLINK', $Url),
    @('ARPNOMODIFY', '1'),
    @('SecureCustomProperties', 'NEWERVERSIONFOUND;OLDERVERSIONFOUND'))

# A major upgrade: an older version, or the same one built again, is removed
# (513: its features migrated, the version up to this one included); a newer
# one stops the installation (2: only detected)
$upgradeRows = @(
    @($UpgradeCode, '', $version, '', 513, '', 'OLDERVERSIONFOUND'),
    @($UpgradeCode, $version, '', '', 2, '', 'NEWERVERSIONFOUND'))
$launchRows = , @('NOT NEWERVERSIONFOUND', 'A newer version of [ProductName] is already installed.')

$shortcutRows = , @('AdIrcShortcut', 'ProgramMenuFolder', $Product, ('cmp' + $exeFile.Key.Substring(3)),
    ('[#' + $exeFile.Key + ']'), '', 'IRC client', '', '', '', '', $dirKeys['bin'], '', '', '', '')

# The standard actions, at their usual places; the older version removed
# right after InstallInitialize, so that a failure puts it back
$executeSequence = Get-Sequence @(
    @('FindRelatedProducts', 25), @('LaunchConditions', 100), @('ValidateProductID', 700),
    @('CostInitialize', 800), @('FileCost', 900), @('CostFinalize', 1000), @('MigrateFeatureStates', 1200),
    @('InstallValidate', 1400), @('InstallInitialize', 1500), @('RemoveExistingProducts', 1501),
    @('ProcessComponents', 1600), @('UnpublishFeatures', 1800), @('RemoveShortcuts', 3200),
    @('RemoveFiles', 3500), @('InstallFiles', 4000), @('CreateShortcuts', 4500), @('RegisterUser', 6000),
    @('RegisterProduct', 6100), @('PublishFeatures', 6300), @('PublishProduct', 6400), @('InstallFinalize', 6600))
$uiSequence = Get-Sequence @(
    @('FindRelatedProducts', 25), @('LaunchConditions', 100), @('ValidateProductID', 700),
    @('CostInitialize', 800), @('FileCost', 900), @('CostFinalize', 1000), @('MigrateFeatureStates', 1200),
    @('ExecuteAction', 1300))
$adminExecuteSequence = Get-Sequence @(
    @('CostInitialize', 800), @('FileCost', 900), @('CostFinalize', 1000), @('InstallValidate', 1400),
    @('InstallInitialize', 1500), @('InstallAdminPackage', 3900), @('InstallFiles', 4000), @('InstallFinalize', 6600))
$adminUiSequence = Get-Sequence @(
    @('CostInitialize', 800), @('FileCost', 900), @('CostFinalize', 1000), @('ExecuteAction', 1300))
$advertiseSequence = Get-Sequence @(
    @('CostInitialize', 800), @('CostFinalize', 1000), @('InstallValidate', 1400), @('InstallInitialize', 1500),
    @('CreateShortcuts', 4500), @('PublishFeatures', 6300), @('PublishProduct', 6400), @('InstallFinalize', 6600))

# --- The package -------------------------------------------------------------

$work = Join-Path ([IO.Path]::GetTempPath()) ('adirc-msi-' + [guid]::NewGuid().ToString('N'))
$idt = Join-Path $work 'idt'
New-Item -ItemType Directory -Path (Join-Path $idt 'Icon') -Force | Out-Null
$objects = New-Object 'System.Collections.Generic.List[object]'
try {
    # The files, compressed into one cabinet, stored in the package
    $ddf = New-Object 'System.Collections.Generic.List[string]'
    $ddf.Add('.Set CabinetNameTemplate=adirc.cab')
    $ddf.Add('.Set DiskDirectoryTemplate="' + $work + '"')
    $ddf.Add('.Set RptFileName="' + (Join-Path $work 'adirc.rpt') + '"')
    $ddf.Add('.Set InfFileName="' + (Join-Path $work 'adirc.inf') + '"')
    $ddf.Add('.Set Cabinet=on')
    $ddf.Add('.Set Compress=on')
    $ddf.Add('.Set CompressionType=LZX')
    $ddf.Add('.Set CompressionMemory=21')
    $ddf.Add('.Set MaxDiskSize=0')
    $ddf.Add('.Set UniqueFiles=on')
    foreach ($f in $files) { $ddf.Add('"' + $f.Source + '" ' + $f.Key) }
    $ddfPath = Join-Path $work 'adirc.ddf'
    [IO.File]::WriteAllText($ddfPath, (($ddf -join "`r`n") + "`r`n"), [Text.Encoding]::GetEncoding(1252))
    $cabLog = & makecab.exe /F $ddfPath
    if ($LASTEXITCODE -ne 0) { throw "makecab failed:`n$($cabLog -join "`n")" }
    $cab = Join-Path $work 'adirc.cab'

    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'adirc.ico') -Destination (Join-Path $idt 'Icon\adirc.ico')
    [IO.File]::WriteAllText((Join-Path $idt '_ForceCodepage.idt'), "`r`n`r`n1252`t_ForceCodepage`r`n", [Text.Encoding]::ASCII)
    Write-Idt $idt 'Property' @('Property', 'Value') @('s72', 'l0') @('Property') $propertyRows
    Write-Idt $idt 'Directory' @('Directory', 'Directory_Parent', 'DefaultDir') @('s72', 'S72', 'l255') @('Directory') $directoryRows
    Write-Idt $idt 'Component' @('Component', 'ComponentId', 'Directory_', 'Attributes', 'Condition', 'KeyPath') `
        @('s72', 'S38', 's72', 'i2', 'S255', 'S72') @('Component') $componentRows
    Write-Idt $idt 'Feature' @('Feature', 'Feature_Parent', 'Title', 'Description', 'Display', 'Level', 'Directory_', 'Attributes') `
        @('s38', 'S38', 'L64', 'L255', 'I2', 'i2', 'S72', 'i2') @('Feature') `
        (, @('Complete', '', $Product, "$Product, an IRC client", 1, 1, 'INSTALLDIR', 0))
    Write-Idt $idt 'FeatureComponents' @('Feature_', 'Component_') @('s38', 's72') @('Feature_', 'Component_') $featureComponentRows
    Write-Idt $idt 'File' @('File', 'Component_', 'FileName', 'FileSize', 'Version', 'Language', 'Attributes', 'Sequence') `
        @('s72', 's72', 'l255', 'i4', 'S72', 'S20', 'I2', 'i4') @('File') $fileRows
    Write-Idt $idt 'MsiFileHash' @('File_', 'Options', 'HashPart1', 'HashPart2', 'HashPart3', 'HashPart4') `
        @('s72', 'i2', 'i4', 'i4', 'i4', 'i4') @('File_') $hashRows
    Write-Idt $idt 'Media' @('DiskId', 'LastSequence', 'DiskPrompt', 'Cabinet', 'VolumeLabel', 'Source') `
        @('i2', 'i4', 'L64', 'S255', 'S32', 'S72') @('DiskId') (, @(1, $sequence, '', '#adirc.cab', '', ''))
    Write-Idt $idt 'Shortcut' @('Shortcut', 'Directory_', 'Name', 'Component_', 'Target', 'Arguments', 'Description',
        'Hotkey', 'Icon_', 'IconIndex', 'ShowCmd', 'WkDir', 'DisplayResourceDLL', 'DisplayResourceId',
        'DescriptionResourceDLL', 'DescriptionResourceId') `
        @('s72', 's72', 'l128', 's72', 's72', 'S255', 'L255', 'I2', 'S72', 'I2', 'I2', 'S72', 'S255', 'I2', 'S255', 'I2') `
        @('Shortcut') $shortcutRows
    Write-Idt $idt 'Icon' @('Name', 'Data') @('s72', 'v0') @('Name') (, @('adirc.ico', 'adirc.ico'))
    Write-Idt $idt 'Upgrade' @('UpgradeCode', 'VersionMin', 'VersionMax', 'Language', 'Attributes', 'Remove', 'ActionProperty') `
        @('s38', 'S20', 'S20', 'S255', 'i4', 'S255', 's72') @('UpgradeCode', 'VersionMin', 'VersionMax', 'Language', 'Attributes') $upgradeRows
    Write-Idt $idt 'LaunchCondition' @('Condition', 'Description') @('s255', 'l255') @('Condition') $launchRows
    $sequenceTables = [ordered]@{
        InstallExecuteSequence = $executeSequence; InstallUISequence = $uiSequence
        AdminExecuteSequence = $adminExecuteSequence; AdminUISequence = $adminUiSequence
        AdvtExecuteSequence = $advertiseSequence
    }
    foreach ($table in $sequenceTables.Keys) {
        Write-Idt $idt $table @('Action', 'Condition', 'Sequence') @('s72', 'S255', 'I2') @('Action') $sequenceTables[$table]
    }

    if (Test-Path -LiteralPath $msi) { Remove-Item -LiteralPath $msi }
    $db = Invoke-Com $installer 'OpenDatabase' 'InvokeMethod' @($msi, [int]3)   # msiOpenDatabaseModeCreate
    $objects.Add($db)
    foreach ($table in @('_ForceCodepage', 'Property', 'Directory', 'Component', 'Feature', 'FeatureComponents',
                         'File', 'MsiFileHash', 'Media', 'Shortcut', 'Icon', 'Upgrade', 'LaunchCondition') +
                       @($sequenceTables.Keys)) {
        Invoke-Com $db 'Import' 'InvokeMethod' @($idt, "$table.idt") | Out-Null
    }

    $record = Invoke-Com $installer 'CreateRecord' 'InvokeMethod' @([int]2)
    $objects.Add($record)
    Invoke-Com $record 'StringData' 'SetProperty' @([int]1, 'adirc.cab') | Out-Null
    Invoke-Com $record 'SetStream' 'InvokeMethod' @([int]2, $cab) | Out-Null
    $view = Invoke-Com $db 'OpenView' 'InvokeMethod' @('SELECT `Name`, `Data` FROM `_Streams`')
    $objects.Add($view)
    Invoke-Com $view 'Execute' 'InvokeMethod' | Out-Null
    Invoke-Com $view 'Modify' 'InvokeMethod' @([int]1, $record) | Out-Null   # msiViewModifyInsert
    Invoke-Com $view 'Close' 'InvokeMethod' | Out-Null

    # The summary: a 64-bit package in English (x64;1033) for Windows
    # Installer 5 (500), long names and compressed files (2), read-only (2)
    $summary = Invoke-Com $db 'SummaryInformation' 'GetProperty' @([int]20)
    $objects.Add($summary)
    $now = Get-Date
    $summaryValues = @(
        @(1, [int16]1252), @(2, 'Installation Database'), @(3, $Product), @(4, $Manufacturer), @(5, 'Installer'),
        @(6, "This installer database contains the logic and data required to install $Product."),
        @(7, 'x64;1033'), @(9, $packageCode), @(12, $now), @(13, $now), @(14, [int]500), @(15, [int]2),
        @(18, 'adIRC packaging/windows/build-msi.ps1'), @(19, [int]2))
    foreach ($p in $summaryValues) { Invoke-Com $summary 'Property' 'SetProperty' @([int]$p[0], $p[1]) | Out-Null }
    Invoke-Com $summary 'Persist' 'InvokeMethod' | Out-Null
    Invoke-Com $db 'Commit' 'InvokeMethod' | Out-Null
} finally {
    foreach ($o in $objects) { [void][Runtime.InteropServices.Marshal]::FinalReleaseComObject($o) }
    [GC]::Collect()
    [GC]::WaitForPendingFinalizers()
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}

'{0} {1}: {2} files ({3:N1} MB installed), {4:N1} MB' -f $msi, $version, $files.Count, ($installedBytes / 1MB),
    ((Get-Item -LiteralPath $msi).Length / 1MB)
'Visual C++ runtime from {0}' -f $RuntimeDir
