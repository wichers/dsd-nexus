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

{ The lists of installed files, joined. They have UTF-16 strings in big-endian order. }
function LoadFileLists(Dir: String): AnsiString;
var
  Component, List: TFindRec;
  Path: String;
  Content: AnsiString;
begin
  Path := Dir + '\installerResources\';
  if FindFirst(Path + '*', Component) then
  try
    repeat
      if FindFirst(Path + Component.Name + '\*.txt', List) then
      try
        repeat
          if LoadStringFromFile(Path + Component.Name + '\' + List.Name, Content) then
            Result := Result + Content + #0#0;
        until not FindNext(List);
      finally
        FindClose(List);
      end;
    until not FindNext(Component);
  finally
    FindClose(Component);
  end;
end;

function IsInstalledFile(Name: String; Lists: AnsiString): Boolean;
var
  Path, Encoded: String;
  I: Integer;
begin
  if Pos('\', Name) = 0 then
    case Lowercase(Name) of
      'components.xml', 'installationlog.txt', 'installer.dat', 'network.xml',
      'maintenancetool.dat', 'maintenancetool.exe', 'maintenancetool.ini':
        begin
          Result := True;
          exit;
        end;
    end;

  Path := '@RELOCATABLE_PATH@/' + Name;
  StringChangeEx(Path, '\', '/', True);
  for I := 1 to Length(Path) do
    Encoded := Encoded + Path[I] + #0;
  { A longer name has another character here instead of the length of the next string }
  Result := (Pos('installerResources\', Name) = 1) or (Pos(Encoded + #0, Lists) > 0);
end;

{ Returns a file below Dir + SubDir that is not part of the installation, or nothing }
function FindOtherFile(Dir, SubDir: String; Lists: AnsiString): String;
var
  Found: TFindRec;
begin
  if FindFirst(Dir + '\' + SubDir + '*', Found) then
  try
    repeat
      if Found.Attributes and FILE_ATTRIBUTE_DIRECTORY = 0 then
      begin
        if not IsInstalledFile(SubDir + Found.Name, Lists) then
          Result := SubDir + Found.Name;
      end
      else if (Found.Name <> '.') and (Found.Name <> '..') then
        Result := FindOtherFile(Dir, SubDir + Found.Name + '\', Lists);
    until (Result <> '') or not FindNext(Found);
  finally
    FindClose(Found);
  end;
end;

{ Returns an error message, or nothing if the installation is gone }
function RemoveQtInstallation(Dir: String): String;
var
  Verb, Other: String;
  ExitCode, I: Integer;
  Started: Boolean;
begin
  if IsRunningFrom(Dir) then
  begin
    Result := 'DSD Nexus is running. Close all its programs and try again.';
    exit;
  end;

  { The tool deletes the whole directory, with files that it did not install }
  Other := FindOtherFile(Dir, '', LoadFileLists(Dir));
  if Other <> '' then
  begin
    Result := 'The installed version of DSD Nexus has to be removed, but its folder has files of your own: '
      + Dir + '\' + Other + '. Move them to another folder and try again.';
    exit;
  end;

  { On the command line the tool cannot ask for administrator rights itself }
  if not CanWriteTo(Dir) then
    Verb := 'runas';
  Started := ShellExec(Verb, Dir + QtTool, 'purge --confirm-command --accept-messages', '', SW_HIDE, ewWaitUntilTerminated, ExitCode);
  Log(Format('Removing %s: started %d, code %d', [Dir, Ord(Started), ExitCode]));

  { A script deletes the tool after it has ended, and then the directory. Files that Setup puts
    there too early would go with it. }
  if Started and (ExitCode = 0) then
    for I := 1 to 60 do
      if DirExists(Dir) then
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

procedure CurStepChanged(CurStep: TSetupStep);
begin
  { Files of earlier versions: Nexus Player up to 0.5.2, and the licence of QtAVPlayer up to 0.5.3 }
  if CurStep = ssInstall then
  begin
    DeleteFile(ExpandConstant('{autoprograms}\Nexus Player.lnk'));
    DeleteFile(ExpandConstant('{app}\bin\nexus-player.exe'));
    DelTree(ExpandConstant('{app}\share\doc\nexus-player'), True, True, True);
    DeleteFile(ExpandConstant('{app}\share\doc\nexus-forge\LICENSE.QtAVPlayer'));
  end;
end;
