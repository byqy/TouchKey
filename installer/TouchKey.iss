#ifndef MyAppVersion
#define MyAppVersion "1.2.0"
#endif

[Setup]
AppId={{7D5E8B3A-4C91-4E2A-9F1B-8A3D6E2C5F01}
AppName=TouchKey
AppVersion={#MyAppVersion}
AppPublisher=TouchKey
DefaultDirName={localappdata}\TouchKey
DefaultGroupName=TouchKey
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=TouchKey-Setup
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
AppMutex=Local\TouchKey_SingleInstance_Mutex
CloseApplications=yes
CloseApplicationsFilter=*.exe
SetupIconFile=..\assets\touchkey.ico
UninstallDisplayIcon={app}\TouchKey.exe

[Languages]
Name: "chinesesimp"; MessagesFile: "compiler:Default.isl"

[Messages]
chinesesimp.BeveledLabel=TouchKey 安装向导
chinesesimp.WelcomeLabel1=欢迎使用 [name] 安装向导
chinesesimp.WelcomeLabel2=这将在您的计算机上安装 [name/ver]。%n%n建议您在继续之前先退出正在运行的 TouchKey 实例。
chinesesimp.SelectDirDesc=您希望将 [name] 安装到何处？
chinesesimp.SelectDirLabel3=安装程序将把 [name] 安装到以下文件夹中。
chinesesimp.SelectTasksDesc=您希望执行哪些附加任务？
chinesesimp.SelectTasksLabel2=选择安装 [name] 时要执行的附加任务，然后点击“下一步”。
chinesesimp.ReadyLabel1=安装程序已准备好在您的计算机上开始安装 [name]。
chinesesimp.FinishedHeadingLabel=[name] 安装已完成
chinesesimp.FinishedLabel=安装程序已成功将 [name] 安装到您的计算机上。
chinesesimp.ButtonBack=< 上一步(&B)
chinesesimp.ButtonNext=下一步(&N) >
chinesesimp.ButtonInstall=安装(&I)
chinesesimp.ButtonCancel=取消
chinesesimp.ButtonFinish=完成(&F)
chinesesimp.ButtonBrowse=浏览(&R)...

[CustomMessages]
chinesesimp.CreateDesktopIcon=创建桌面快捷方式(&D)
chinesesimp.EnableAutostart=开机自动启动 TouchKey（静默运行到托盘）
chinesesimp.LaunchApp=立即运行 TouchKey

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "附加选项:"
Name: "autostart"; Description: "{cm:EnableAutostart}"; GroupDescription: "附加选项:"; Flags: unchecked

[Files]
Source: "..\dist\TouchKey.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\TouchKey"; Filename: "{app}\TouchKey.exe"
Name: "{group}\卸载 TouchKey"; Filename: "{uninstallexe}"
Name: "{autodesktop}\TouchKey"; Filename: "{app}\TouchKey.exe"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "TouchKey"; ValueData: """{app}\TouchKey.exe"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\TouchKey.exe"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall skipifsilent

[Code]
const
  WM_CLOSE = $0010;
  HOST_CLASS_NAME = 'TouchKey_Host_MessageWindow';

procedure CloseRunningTouchKey();
var
  Hwnd: HWND;
  Retries: Integer;
  ResultCode: Integer;
begin
  Hwnd := FindWindowByClassName(HOST_CLASS_NAME);
  if Hwnd <> 0 then
    PostMessage(Hwnd, WM_CLOSE, 0, 0);

  for Retries := 1 to 40 do
  begin
    if (FindWindowByClassName(HOST_CLASS_NAME) = 0) and
       (not CheckForMutexes('Local\TouchKey_SingleInstance_Mutex')) then
      Break;
    Sleep(100);
  end;

  if (FindWindowByClassName(HOST_CLASS_NAME) <> 0) or
     CheckForMutexes('Local\TouchKey_SingleInstance_Mutex') then
  begin
    Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM TouchKey.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    Sleep(300);
  end;
end;

function InitializeSetup(): Boolean;
begin
  CloseRunningTouchKey();
  Result := True;
end;

function InitializeUninstall(): Boolean;
begin
  CloseRunningTouchKey();
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'TouchKey');
  end;
end;
