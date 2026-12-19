#define Product "personalAPO"
#define Version "1.0.0-rc2"
#define Manager "personalAPO.exe"
#define LockName "Local\personalAPO.Manager.26D005DD-813D-4DEB-A7D8-11B8723E595E"

[Setup]
AppName={#Product}
AppVersion={#Version}
AppVerName={#Product} {#Version}
AppPublisher=Racherrr
VersionInfoVersion=1.0.0.2
SetupIconFile=..\assets\icons\personalapo.ico
UninstallDisplayIcon={app}\{#Manager}
OutputDir=..\build-personal-setup
ArchitecturesAllowed=x64os and not arm64
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.17763
WizardStyle=modern
#ifdef QuickTest
Compression=zip/1
#else
Compression=lzma2/max
#endif
SolidCompression=yes
DisableDirPage=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
CloseApplications=no
RestartApplications=no
DisableReadyPage=no
ShowLanguageDialog=no
#ifndef SmokeRoot
AppId=Racherrr.personalAPO
OutputBaseFilename=personalAPO-Setup-{#Version}-x64
DefaultDirName={commonpf64}\personalAPO
PrivilegesRequired=admin
AppMutex={#LockName}
DisableWelcomePage=yes
SetupMutex=Global\personalAPO.Setup.1
InfoBeforeFile=personalAPO-install.txt
#else
AppId=personalAPO.LocalSmokeTest
OutputBaseFilename=smoke
PrivilegesRequired=lowest
DefaultDirName={#SmokeRoot}\app
CreateUninstallRegKey=no
#endif

[Languages]
Name: "ko"; MessagesFile: "compiler:Languages\Korean.isl"

[Messages]
SetupAppRunningError=편집 작업을 저장하고 트레이 메뉴에서 personalAPO를 종료한 다음 확인을 눌러 주세요.
UninstallAppRunningError=편집 작업을 저장하고 트레이 메뉴에서 personalAPO를 종료한 다음 확인을 눌러 주세요.

[Tasks]
Name: desktopicon; Description: "바탕 화면에 바로가기 만들기"; Flags: unchecked

[Files]
Source: "{#Stage}\application\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs
Source: "..\License.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\engine\*"; DestDir: "{tmp}\maintenance\payload"; Flags: dontcopy recursesubdirs
Source: "..\scripts\windows\DevApoLifecycle.ps1"; DestDir: "{tmp}\maintenance"; Flags: dontcopy
Source: "..\scripts\windows\Install-DevApo.ps1"; DestDir: "{tmp}\maintenance"; Flags: dontcopy
Source: "..\scripts\windows\Install-DevRecoveryHelper.ps1"; DestDir: "{tmp}\maintenance"; Flags: dontcopy
Source: "..\scripts\windows\Uninstall-DevApo.ps1"; DestDir: "{tmp}\maintenance"; Flags: dontcopy
Source: "..\scripts\windows\Setup-Engine.ps1"; DestDir: "{tmp}\maintenance"; Flags: dontcopy
Source: "..\scripts\windows\DevApoLifecycle.ps1"; DestDir: "{app}\maintenance"; Flags: ignoreversion
Source: "..\scripts\windows\Uninstall-DevApo.ps1"; DestDir: "{app}\maintenance"; Flags: ignoreversion
Source: "..\scripts\windows\Setup-Engine.ps1"; DestDir: "{app}\maintenance"; Flags: ignoreversion

[Icons]
#ifndef SmokeRoot
Name: "{commonprograms}\personalAPO"; Filename: "{app}\{#Manager}"; WorkingDir: "{app}"; Comment: "personalAPO EQ 편집기"
Name: "{commondesktop}\personalAPO"; Filename: "{app}\{#Manager}"; WorkingDir: "{app}"; Tasks: desktopicon
#else
Name: "{#SmokeRoot}\personalAPO"; Filename: "{app}\{#Manager}"; WorkingDir: "{app}"
#endif

#ifndef SmokeRoot
[Run]
Filename: "{app}\{#Manager}"; Description: "personalAPO 실행"; WorkingDir: "{app}"; Flags: postinstall skipifsilent nowait runasoriginaluser
#endif

[Code]
const
  EngineKey = 'SOFTWARE\EqualizerAPO';
  Owner = 'personalAPO.Setup.v1';

var
  Prepared, Added, Finished, Extracted: Boolean;

procedure Engine(Action: String); forward;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
#ifndef SmokeRoot
  if CompareText(ExpandConstant('{app}'), ExpandConstant('{commonpf64}\personalAPO')) <> 0 then
    Result := '설치 위치를 변경할 수 없습니다.'
  else if DirExists(ExpandConstant('{app}')) and
    not RegKeyExists(HKLM64, 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Racherrr.personalAPO_is1') then
    Result := '기존 personalAPO 폴더가 있습니다. 내용을 먼저 확인해 주세요.'
  else if RegKeyExists(HKLM32, EngineKey) or
    (RegKeyExists(HKLM64, EngineKey) and not RegValueExists(HKLM64, EngineKey, 'PersonalApoDev')) then
    Result := '기존 Equalizer APO가 등록되어 있습니다. 설정을 백업하고 기존 제품을 제거한 뒤 다시 시도하세요.';
#endif
  if (Result <> '') or Prepared then exit;
  try
    if not Extracted then begin
      if ExtractTemporaryFiles('{tmp}\maintenance\*') = 0 then RaiseException('설치 파일을 풀 수 없습니다.');
      Extracted := True;
    end;
#ifndef SmokeRoot
    Added := not RegKeyExists(HKLM64, EngineKey);
    Engine('Install');
#else
    if FileExists(ExpandConstant('{#SmokeRoot}\break-payload')) then
      DeleteFile(ExpandConstant('{tmp}\maintenance\payload\manifest.json'));
    Engine('Verify');
#endif
    Prepared := True;
  except
    Result := GetExceptionMessage;
  end;
end;

procedure Engine(Action: String);
var
  Code: Integer;
  Dir, Params: String;
begin
  if Action = 'Remove' then Dir := ExpandConstant('{app}\maintenance')
  else Dir := ExpandConstant('{tmp}\maintenance');
  Params := '-NoLogo -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "' +
    Dir + '\Setup-Engine.ps1" -Action ' + Action +
    ' -ManifestHash {#ManifestHash} -HelperHash {#HelperHash}';
  Log('Engine ' + Params);
  if not ExecAndLogOutput(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
    Params, Dir, SW_HIDE, ewWaitUntilTerminated, Code, nil) or (Code <> 0) then
    RaiseException(Format('오디오 엔진 작업을 완료하지 못했습니다. 오류 코드 %d', [Code]));
end;

procedure CurStepChanged(Step: TSetupStep);
begin
  if Step = ssPostInstall then Finished := True;
end;

procedure DeinitializeSetup;
begin
  if Prepared and Added and not Finished then Engine('Rollback');
end;

procedure CurUninstallStepChanged(Step: TUninstallStep);
var
  Command, Tag: String;
  Code: Integer;
begin
  if Step <> usUninstall then exit;
#ifndef SmokeRoot
  if RegQueryStringValue(HKLM64, EngineKey, 'PersonalApoSetupOwner', Tag) and (Tag = Owner) then
  begin
    if UninstallSilent or (MsgBox('이 설치본이 추가한 오디오 엔진도 제거합니다. 부팅 복구와 장치 등록 해제 시 오디오가 잠시 끊길 수 있습니다. 프리셋과 설정은 유지됩니다. 계속할까요?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) <> IDYES) then Abort;
    Engine('Remove');
  end
  else if RegKeyExists(HKLM64, EngineKey) and not UninstallSilent then
    MsgBox('설치 전부터 사용하던 오디오 엔진과 장치 설정은 유지합니다. 설치된 편집기와 시작 메뉴 바로가기만 제거합니다.', mbInformation, MB_OK);
  if not ExecAndLogOutput(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
    '-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "' +
    ExpandConstant('{app}\GameShortcut.ps1') + '" -Mode Uninstall',
    ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, Code, nil) or (Code <> 0) then
    RaiseException('게임 단축키 예약 작업을 제거하지 못했습니다. 트레이에서 게임 단축키를 끈 후 다시 시도하세요.');
  RegDeleteValue(HKCU, 'Software\personalAPO', 'GameShortcut');
  if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'personalAPO', Command) and
    (CompareText(Command, ExpandConstant('"{app}\{#Manager}" --background')) = 0) then
    RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'personalAPO');
#else
  if FileExists(ExpandConstant('{#SmokeRoot}\simulate-failure')) then Abort;
#endif
end;
