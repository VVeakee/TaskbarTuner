; TaskbarTuner 安装包脚本（Inno Setup 6）
; 编译：ISCC.exe TaskbarTuner.iss

#define MyAppName "TaskbarTuner"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "TaskbarTuner"
#define MyAppExeName "TaskbarTuner.exe"

; 是否把 ffmpeg 打进安装包（用于把 H.265 素材转成 H.264 缓存）。
; 0 = 轻量版（约 1 MB，H.264 壁纸照常可用，遇到 H.265 会提示）
; 1 = 完整版（约 43 MB，需要先把 ffmpeg.exe 放回 bin 目录）
#define BundleFfmpeg 0

#if BundleFfmpeg
  #define OutSuffix ""
#else
  #define OutSuffix "-lite"
#endif

[Setup]
; AppId 一旦发布就不要改，否则升级会变成并存安装
AppId={{B4E1C8A2-7F3D-4E96-9A21-5C8D0F7B3E64}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
; 装到用户目录：程序把配置写在自己旁边，装进 Program Files 会因为没有写权限而失效
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir=installer
OutputBaseFilename=TaskbarTuner-{#MyAppVersion}-setup{#OutSuffix}
SetupIconFile=icons\out\A_jelly.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "cn"; MessagesFile: "installer-cn.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "开机自动启动 TaskbarTuner"; GroupDescription: "附加任务："

[Files]
Source: "{#MyAppExeName}"; DestDir: "{app}"; Flags: ignoreversion
#if BundleFfmpeg
; ffmpeg 只用于把 H.265 素材转成 H.264 缓存，缺了它动态壁纸仍然能用，只是不兼容 HEVC 源。
; 轻量版不带这个文件，程序检测不到会给出明确提示（见 bin\README.txt）
Source: "bin\ffmpeg.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "bin\LICENSE.txt"; DestDir: "{app}\bin"; DestName: "ffmpeg-LICENSE.txt"; Flags: ignoreversion
#endif
#if !BundleFfmpeg
; 轻量版放一份说明，用户以后想恢复 H.265 支持知道该往哪放文件
Source: "bin\README.txt"; DestDir: "{app}\bin"; Flags: ignoreversion
#endif
; 已存在就不覆盖，升级时保留用户自己的设置
Source: "dist\TaskbarTuner.ini"; DestDir: "{app}"; Flags: onlyifdoesntexist

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; \
    ValueName: "{#MyAppName}"; ValueData: """{app}\{#MyAppExeName}"""; \
    Flags: uninsdeletevalue; Tasks: autostart

[INI]
; 程序启动时按 ini 里的 autostart 重新写 Run 键，两边必须一致，否则会被程序自己删掉
Filename: "{app}\TaskbarTuner.ini"; Section: "Main"; Key: "autostart"; String: "1"; Tasks: autostart

[Run]
; 1) 结束任何残留实例 —— 单实例互斥体会挡住新版本，而且旧版可能从别的目录运行
Filename: "{sys}\taskkill.exe"; Parameters: "/F /IM {#MyAppExeName}"; Flags: runhidden; \
    StatusMsg: "正在关闭正在运行的实例…"
; 2) 让程序自己清掉可能残留的 WorkerW 空层（强杀会留下，表现为整个桌面全黑）
Filename: "{app}\{#MyAppExeName}"; Parameters: "--quit"; Flags: runhidden; \
    StatusMsg: "正在清理桌面图层…"
; 3) 可选启动
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; \
    Flags: nowait postinstall skipifsilent

[UninstallRun]
; 卸载同样要先优雅退出再兜底强杀，最后再清一次图层，否则卸完桌面是黑的且没人能救
Filename: "{sys}\taskkill.exe"; Parameters: "/F /IM {#MyAppExeName}"; Flags: runhidden; RunOnceId: "KillApp"
Filename: "{app}\{#MyAppExeName}"; Parameters: "--quit"; Flags: runhidden; RunOnceId: "CleanLayers"

[UninstallDelete]
; 转码缓存可能占几个 GB，卸载时一并清掉
Type: filesandordirs; Name: "{localappdata}\TaskbarTuner"

[Code]
procedure CurStepChanged(CurStep: TSetupStep);
var
  R: Integer;
begin
  if CurStep = ssInstall then
  begin
    // 升级安装时旧版 exe 就在 {app} 里，先请它自己退出，否则文件被占用覆盖不了
    if FileExists(ExpandConstant('{app}\{#MyAppExeName}')) then
      Exec(ExpandConstant('{app}\{#MyAppExeName}'), '--quit', '',
           SW_HIDE, ewWaitUntilTerminated, R);
  end;
end;
