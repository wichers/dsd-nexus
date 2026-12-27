{ Setup cannot update an installation of the Qt Installer Framework, so it removes one first.
  Those are registered for the user, also when they are in Program Files. }

const
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall';
  QtTool = '\maintenancetool.exe';

function IsRunningFrom(Dir: String): Boolean;
var
  Locator, Service, Processes: Variant;
  Value: Variant;
  Path: String;
  I: Integer;
begin
  Result := False;
  Locator := CreateOleObject('WbemScripting.SWbemLocator');
  Service := Locator.ConnectServer('.', 'root\cimv2');
  Processes := Service.ExecQuery('SELECT ExecutablePath FROM Win32_Process');
  for I := 0 to Processes.Count - 1 do
  begin
    Value := Processes.ItemIndex(I).ExecutablePath;
    if not VarIsNull(Value) then
    begin
      Path := Value;
      if Pos(Lowercase(Dir) + '\', Lowercase(Path)) = 1 then
        Result := True;
    end;
  end;
end;

function CanWriteTo(Dir: String): Boolean;
begin
  Result := SaveStringToFile(Dir + '\setup.tmp', '', False);
  if Result then
    DeleteFile(Dir + '\setup.tmp');
end;

{ Returns an error message, or nothing if the installation is gone }
function RemoveQtInstallation(Dir: String): String;
var
  Verb, Params: String;
  ExitCode, I: Integer;
  Started: Boolean;
begin
  if IsRunningFrom(Dir) then
  begin
    Result := 'DSD Nexus is running. Close all its programs and try again.';
    exit;
  end;

  { By default the tool deletes the whole directory, with files that it did not install }
  Params := 'purge --confirm-command --accept-messages RemoveTargetDir=false';

  { On the command line the tool cannot ask for administrator rights itself }
  if not CanWriteTo(Dir) then
    Verb := 'runas';
  Started := ShellExec(Verb, Dir + QtTool, Params, '', SW_HIDE, ewWaitUntilTerminated, ExitCode);
  Log(Format('Removing %s: started %d, code %d', [Dir, Ord(Started), ExitCode]));

  { A script deletes the tool after it has ended }
  if Started and (ExitCode = 0) then
    for I := 1 to 60 do
      if FileExists(Dir + QtTool) then
        Sleep(500);

  if FileExists(Dir + QtTool) then
    Result := 'The installed version of DSD Nexus could not be removed from ' + Dir
      + '. Uninstall it in the Windows settings and try again.';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Keys: TArrayOfString;
  Name, Dir: String;
  I: Integer;
begin
  if RegGetSubkeyNames(HKCU, UninstallKey, Keys) then
    for I := 0 to GetArrayLength(Keys) - 1 do
      if RegQueryStringValue(HKCU, UninstallKey + '\' + Keys[I], 'DisplayName', Name)
        and (Name = 'DSD Nexus')
        and RegQueryStringValue(HKCU, UninstallKey + '\' + Keys[I], 'InstallLocation', Dir)
        and FileExists(RemoveBackslash(Dir) + QtTool) then
      begin
        Result := RemoveQtInstallation(RemoveBackslash(Dir));
        if Result <> '' then
          exit;
        { The tool leaves this if another user gave the administrator rights }
        RegDeleteKeyIncludingSubkeys(HKCU, UninstallKey + '\' + Keys[I]);
      end;

  { One that another user installed }
  if FileExists(ExpandConstant('{app}') + QtTool) then
    Result := RemoveQtInstallation(ExpandConstant('{app}'));
end;
