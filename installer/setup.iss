; ============================================================
; 系统监控（Monitor）安装包脚本 — Inno Setup 6
; 一键构建: installer\make_installer.bat [版本号]
; 手动编译: iscc /DMyAppVersion=x.y.z installer\setup.iss
; ============================================================

#ifndef MyAppVersion
  #define MyAppVersion "1.0.0"
#endif

#define MyAppName "系统监控"
#define MyAppEnName "Monitor"
#define MyAppPublisher "Monitor Project"
#define MyAppExeName "monitor.exe"

[Setup]
; 同一 GUID 跨版本，升级/重装原地覆盖
AppId={{74C3F2A1-9D6E-4B8A-A3C5-1E7F9D2B6A48}
AppName={#MyAppName}
AppVerName={#MyAppName} {#MyAppVersion}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
VersionInfoVersion={#MyAppVersion}

; 按用户安装：无需管理员权限。目录页默认值运行时读取已安装路径（升级沿用原目录），
; 未安装时回退 {userpf}\Monitor
PrivilegesRequired=lowest
DefaultDirName={code:GetInstallDir}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
; 强制显示"选择安装位置"页（默认 auto 在升级场景可能隐藏），目录预填已安装路径
DisableDirPage=no

OutputDir=..\dist
OutputBaseFilename={#MyAppEnName}-Setup-{#MyAppVersion}
SetupIconFile=..\src\app.ico
UninstallDisplayName={#MyAppName}
UninstallDisplayIcon={app}\{#MyAppExeName}

Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

; 安装时程序正在运行则先提示关闭（monitor.exe 锁定自身文件）
CloseApplications=yes
RestartApplications=no
ArchitecturesInstallIn64BitMode=x64compatible

[Languages]
Name: "cn"; MessagesFile: "Languages\ChineseSimplified.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "开机自动运行{#MyAppName}"

[Files]
; dist\stage 内全部文件（monitor.exe + cputemp 辅助进程及依赖）
Source: "..\dist\stage\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "立即运行{#MyAppName}"; Flags: nowait postinstall skipifsilent

[Code]
const
  UninstallSubKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' +
    '{74C3F2A1-9D6E-4B8A-A3C5-1E7F9D2B6A48}_is1';

// 目录页默认值：已安装过则沿用原安装目录（读 Inno Setup: App Path / InstallLocation），
// 未安装回退 {userpf}\Monitor，保证再次安装时展示并默认到正确目录
function GetInstallDir(Param: String): String;
var
  loc: String;
begin
  Result := ExpandConstant('{userpf}\Monitor');
  if RegQueryStringValue(HKCU, UninstallSubKey, 'Inno Setup: App Path', loc) and
     (Length(loc) > 0) then
  begin
    Result := loc;
    Exit;
  end;
  if RegQueryStringValue(HKCU, UninstallSubKey, 'InstallLocation', loc) then
  begin
    while (Length(loc) > 0) and (loc[Length(loc)] = '\') do Delete(loc, Length(loc), 1);
    if Length(loc) > 0 then Result := loc;
  end;
end;

// 安装程序启动时（早于文件提取）停掉正在运行的主程序（同完整性级别，taskkill
// 有效），并等待提权辅助进程发现启动者已消失而自行退出，避免其 DLL 被占用导致
// DeleteFile 错误 5
function InitializeSetup: Boolean;
var
  ResultCode: Integer;
begin
  Result := True;
  Exec(ExpandConstant('{sys}\taskkill.exe}'), '/F /IM monitor.exe', '',
    SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec(ExpandConstant('{sys}\taskkill.exe}'), '/F /IM cputemp.exe', '',
    SW_HIDE, ewWaitUntilTerminated, ResultCode);
  // ping -n 3 阻塞约 2 秒，给提权辅助进程自退出留时间
  Exec(ExpandConstant('{cmd}'), '/c ping -n 3 127.0.0.1 >nul', '',
    SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

// 开机自启：写 HKCU Run，与程序内设置同键同格式（带引号路径）
procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('autostart') then
    RegWriteStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'MonitorApp',
      '"' + ExpandConstant('{app}') + '\{#MyAppExeName}"');
end;

// 卸载时移除自启注册表值（%APPDATA% 下的配置与累计统计保留）
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'MonitorApp');
end;
