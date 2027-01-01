# Installs, updates and removes DSD Nexus on this computer. Meant for CI: it removes an existing installation.
# Usage: test-installer.ps1 <setup.exe> <setup.exe made with the Qt Installer Framework>
param([Parameter(Mandatory)][string]$Setup, [Parameter(Mandatory)][string]$QtSetup)

$ErrorActionPreference = 'Stop'
$Setup = (Resolve-Path $Setup).Path
$QtSetup = (Resolve-Path $QtSetup).Path
$version = [regex]::Match((Split-Path $Setup -Leaf), '\d+\.\d+\.\d+').Value
$uninstall = 'Software\Microsoft\Windows\CurrentVersion\Uninstall'
$userDir = "$env:LOCALAPPDATA\Programs\DSD Nexus"
$systemDir = "$env:ProgramFiles\DSD Nexus"
$log = Join-Path ([IO.Path]::GetTempPath()) 'dsd-nexus-setup.log'

function Check([string]$what, [bool]$ok) {
    if (-not $ok) {
        if (Test-Path $log) { Get-Content $log -Tail 60 | Out-Host }
        throw "Failed: $what"
    }
    Write-Host "  ok: $what"
}

function Invoke-Program([string]$file, [string[]]$arguments) {
    $process = Start-Process $file -ArgumentList $arguments -PassThru
    if (-not $process.WaitForExit(300000)) {
        $process.Kill()
        throw "$file does not end"
    }
    $process.ExitCode
}

function Install([string[]]$options) {
    Invoke-Program $Setup (@('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=`"$log`"") + $options)
}

function Get-Entries([string]$hive) {
    @(Get-ItemProperty "${hive}:\$uninstall\*" | Where-Object { $_.PSObject.Properties['DisplayName'] -and $_.DisplayName -eq 'DSD Nexus' })
}

function Check-Installed([string]$hive, [string]$dir) {
    $other = if ($hive -eq 'HKCU') { 'HKLM' } else { 'HKCU' }
    $entries = Get-Entries $hive
    Check "one installation is registered in $hive" ($entries.Count -eq 1 -and (Get-Entries $other).Count -eq 0)
    Check "its version is $version" ($entries[0].DisplayVersion -eq $version)
    Check "it is in $dir" ($entries[0].InstallLocation.TrimEnd('\') -eq $dir)
    Check 'the programs are there' ((Test-Path "$dir\bin\nexus-forge.exe") -and (Test-Path "$dir\bin\sacd-vfs.exe"))
    Check 'the runtime is there' (Test-Path "$dir\bin\vcruntime140.dll")
    Check 'the development files are not' (-not (Test-Path "$dir\include"))
    Check 'dsdctl runs' ((& "$dir\bin\dsdctl.exe" --version | Out-String) -match [regex]::Escape($version))
}

function Uninstall([string]$hive, [string]$dir) {
    $code = Invoke-Program "$dir\unins000.exe" @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART')
    # The uninstaller continues in a copy of itself
    for ($i = 0; $i -lt 60 -and (Test-Path $dir); $i++) { Start-Sleep -Milliseconds 500 }
    Check 'uninstalling removes everything' ($code -eq 0 -and -not (Test-Path $dir) -and (Get-Entries $hive).Count -eq 0)
}

Write-Host 'Replaces an installation of the Qt Installer Framework'
$code = Invoke-Program $QtSetup @('--accept-licenses', '--accept-messages', '--confirm-command', 'install')
Check 'the old installer works' ($code -eq 0 -and (Test-Path "$systemDir\maintenancetool.exe") -and (Get-Entries HKCU).Count -eq 1)
# Resembles the name of an installed file
$ownFile = "$systemDir\bin\dsd.dl"
Set-Content $ownFile 'own'
$running = Start-Process "$systemDir\bin\nexus-forge.exe" -PassThru
Start-Sleep -Seconds 2
Check 'the old program runs' (-not $running.HasExited)
Check 'Setup refuses while it runs' ((Install @('/CURRENTUSER')) -ne 0 -and (Test-Path "$systemDir\maintenancetool.exe"))
Stop-Process $running
$running.WaitForExit()
Check 'Setup refuses to delete an own file' ((Install @()) -ne 0 -and (Get-Content $ownFile) -eq 'own')
Check 'the old installation is complete' ((Test-Path "$systemDir\maintenancetool.exe") -and (Test-Path "$systemDir\bin\dsd.dll"))
Remove-Item $ownFile
Check 'Setup succeeds' ((Install @()) -eq 0)
Check-Installed HKCU $userDir
Check 'the old installation is gone' (-not (Test-Path $systemDir))

Write-Host 'Updates an installation of the user'
Set-ItemProperty "HKCU:\$uninstall\DSD Nexus_is1" DisplayVersion '0.0.1'
Set-Content "$userDir\bin\dsdctl.exe" 'old'
# Earlier versions had these files too
$oldFiles = "$userDir\bin\nexus-player.exe", "$env:APPDATA\Microsoft\Windows\Start Menu\Programs\Nexus Player.lnk",
    "$userDir\share\doc\nexus-forge\LICENSE.QtAVPlayer"
Set-Content $oldFiles 'old'
Check 'Setup succeeds' ((Install @()) -eq 0)
Check-Installed HKCU $userDir
Check 'the files of earlier versions are gone' ((Test-Path $oldFiles) -notcontains $true)
Uninstall HKCU $userDir

Write-Host 'Updates an installation for everyone, in another directory'
$dir = "$env:ProgramFiles\DSD Nexus test"
Check 'Setup succeeds' ((Install @('/ALLUSERS', "/DIR=`"$dir`"")) -eq 0)
Set-ItemProperty "HKLM:\$uninstall\DSD Nexus_is1" DisplayVersion '0.0.1'
Set-Content "$dir\bin\dsdctl.exe" 'old'
Check 'Setup succeeds without options' ((Install @()) -eq 0)
Check-Installed HKLM $dir
Uninstall HKLM $dir

Write-Host 'Installs for a user without administrator rights'
$name = 'dsd-nexus-test'
$password = "A1!$([guid]::NewGuid())".Substring(0, 14)
$secure = ConvertTo-SecureString $password -AsPlainText -Force
New-LocalUser $name -Password $secure | Out-Null
Add-LocalGroupMember Users $name
$public = "$env:PUBLIC\dsd-nexus-test"
try {
    New-Item $public -ItemType Directory | Out-Null
    icacls $public /grant "${name}:(OI)(CI)F" | Out-Null
    Copy-Item $Setup "$public\setup.exe"
    # The process gets the environment of this one, with directories that the user cannot use
    Set-Content "$public\install.cmd" @(
        "set TEMP=$public"
        "set TMP=$public"
        "set USERPROFILE=$env:SystemDrive\Users\$name"
        "`"$public\setup.exe`" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG=`"$public\setup.log`""
        ">`"$public\code.txt`" echo %errorlevel%"
    )
    $log = "$public\setup.log"
    $credential = [pscredential]::new($name, $secure)
    $process = Start-Process cmd.exe -ArgumentList "/c `"$public\install.cmd`"" -Credential $credential `
        -LoadUserProfile -WorkingDirectory $public -PassThru
    Check 'Setup ends' ($process.WaitForExit(300000))
    Check 'Setup succeeds' ((Get-Content "$public\code.txt") -eq '0')
    $programs = Get-Item "$env:SystemDrive\Users\$name\AppData\Local\Programs\DSD Nexus\bin\dsdctl.exe"
    Check 'dsdctl runs' ((& $programs --version | Out-String) -match [regex]::Escape($version))
} finally {
    Remove-LocalUser $name
}
Write-Host 'All installer tests passed'
