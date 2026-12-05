; EndfieldIME installation script
!include FileFunc.nsh
!include LogicLib.nsh
!include MUI2.nsh
!include x64.nsh
!include winVer.nsh

Unicode true

;--------------------------------
; General

!ifndef WEASEL_VERSION
!define WEASEL_VERSION 0.1.0
!endif

!ifndef WEASEL_BUILD
!define WEASEL_BUILD 0
!endif

!define WEASEL_ROOT $INSTDIR\endfieldime-${WEASEL_VERSION}
!define REG_PRODUCT_KEY "Software\Murchey\EndfieldIME"
!define RUN_VALUE "EndfieldIME"
!define SERVER_EXE "EndfieldIMEServer.exe"
!define REG_UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\EndfieldIME"

; The name of the installer
Name "EndfieldIME ${WEASEL_VERSION}"

; The file to write
OutFile "archives\EndfieldIME-${PRODUCT_VERSION}-installer.exe"

VIProductVersion "${WEASEL_VERSION}.${WEASEL_BUILD}"
VIAddVersionKey /LANG=2052 "ProductName" "EndfieldIME"
VIAddVersionKey /LANG=2052 "Comments" "Powered by RIME | 中州韻輸入法引擎"
VIAddVersionKey /LANG=2052 "CompanyName" "Murchey"
VIAddVersionKey /LANG=2052 "LegalCopyright" "Copyleft RIME Developers"
VIAddVersionKey /LANG=2052 "FileDescription" "終末地輸入法"
VIAddVersionKey /LANG=2052 "FileVersion" "${WEASEL_VERSION}.${WEASEL_BUILD}"

!define MUI_ICON ..\resource\weasel.ico
SetCompressor /SOLID lzma


; Request application privileges for Windows Vista
RequestExecutionLevel admin

;--------------------------------

; Pages

!insertmacro MUI_PAGE_LICENSE "LICENSE.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH

;--------------------------------

; Languages

!insertmacro MUI_LANGUAGE "TradChinese"
LangString DISPLAYNAME ${LANG_TRADCHINESE} "終末地輸入法"
LangString LNKFORMANUAL ${LANG_TRADCHINESE} "【终末地】說明書"
LangString LNKFORSETTING ${LANG_TRADCHINESE} "【终末地】輸入法設定"
LangString LNKFORDICT ${LANG_TRADCHINESE} "【终末地】用戶詞典管理"
LangString LNKFORSYNC ${LANG_TRADCHINESE} "【终末地】用戶資料同步"
LangString LNKFORDEPLOY ${LANG_TRADCHINESE} "【终末地】重新部署"
LangString LNKFORSERVER ${LANG_TRADCHINESE} "终末地算法服務"
LangString LNKFORUSERFOLDER ${LANG_TRADCHINESE} "【终末地】用戶文件夾"
LangString LNKFORAPPFOLDER ${LANG_TRADCHINESE} "【终末地】程序文件夾"
LangString LNKFORUPDATER ${LANG_TRADCHINESE} "【终末地】檢查新版本"
LangString LNKFORSETUP ${LANG_TRADCHINESE} "【终末地】安裝選項"
LangString LNKFORUNINSTALL ${LANG_TRADCHINESE} "卸載终末地"
LangString CONFIRMATION ${LANG_TRADCHINESE} "安裝前，請先卸載舊版本的终末地。$\n$\n按下「確定」移除舊版本，按下「取消」放棄本次安裝。"
LangString SYSTEMVERSIONNOTOK ${LANG_TRADCHINESE} "您的系统不被支持，最低系統要求:Windows 8.1!"
LangString AUTOCHKUPDATE ${LANG_TRADCHINESE} "自動檢查版本更新？"

!insertmacro MUI_LANGUAGE "SimpChinese"
LangString DISPLAYNAME ${LANG_SIMPCHINESE} "终末地输入法"
LangString LNKFORMANUAL ${LANG_SIMPCHINESE} "【终末地】说明书"
LangString LNKFORSETTING ${LANG_SIMPCHINESE} "【终末地】输入法设定"
LangString LNKFORDICT ${LANG_SIMPCHINESE} "【终末地】用户词典管理"
LangString LNKFORSYNC ${LANG_SIMPCHINESE} "【终末地】用户资料同步"
LangString LNKFORDEPLOY ${LANG_SIMPCHINESE} "【终末地】重新部署"
LangString LNKFORSERVER ${LANG_SIMPCHINESE} "终末地算法服务"
LangString LNKFORUSERFOLDER ${LANG_SIMPCHINESE} "【终末地】用户文件夹"
LangString LNKFORAPPFOLDER ${LANG_SIMPCHINESE} "【终末地】程序文件夹"
LangString LNKFORUPDATER ${LANG_SIMPCHINESE} "【终末地】检查新版本"
LangString LNKFORSETUP ${LANG_SIMPCHINESE} "【终末地】安装选项"
LangString LNKFORUNINSTALL ${LANG_SIMPCHINESE} "卸载终末地"
LangString CONFIRMATION ${LANG_SIMPCHINESE} '安装前，请先卸载旧版本的终末地。$\n$\n点击 "确定" 移除旧版本，或点击 "取消" 放弃本次安装。'
LangString SYSTEMVERSIONNOTOK ${LANG_SIMPCHINESE} "您的系統不被支持，最低系统要求:Windows 8.1!"
LangString AUTOCHKUPDATE ${LANG_SIMPCHINESE} "自动检查版本更新？"

!insertmacro MUI_LANGUAGE "English"
LangString DISPLAYNAME ${LANG_ENGLISH} "EndfieldIME"
LangString LNKFORMANUAL ${LANG_ENGLISH} "EndfieldIME Manual"
LangString LNKFORSETTING ${LANG_ENGLISH} "EndfieldIME Settings"
LangString LNKFORDICT ${LANG_ENGLISH} "EndfieldIME Dictionary Manager"
LangString LNKFORSYNC ${LANG_ENGLISH} "EndfieldIME Sync User Profile"
LangString LNKFORDEPLOY ${LANG_ENGLISH} "EndfieldIME Deploy"
LangString LNKFORSERVER ${LANG_ENGLISH} "EndfieldIME Server"
LangString LNKFORUSERFOLDER ${LANG_ENGLISH} "EndfieldIME User Folder"
LangString LNKFORAPPFOLDER ${LANG_ENGLISH} "EndfieldIME App Folder"
LangString LNKFORUPDATER ${LANG_ENGLISH} "EndfieldIME Check for Updates"
LangString LNKFORSETUP ${LANG_ENGLISH} "EndfieldIME Installation Preference"
LangString LNKFORUNINSTALL ${LANG_ENGLISH} "Uninstall EndfieldIME"
LangString CONFIRMATION ${LANG_ENGLISH} "Before installation, please uninstall the old version of EndfieldIME.$\n$\nPress 'OK' to remove the old version, or 'Cancel' to abort installation."
LangString SYSTEMVERSIONNOTOK ${LANG_ENGLISH} "Your system not supported, minimium system required: Windows 8.1!"
LangString AUTOCHKUPDATE ${LANG_ENGLISH} "Automatically check for updates?"

;--------------------------------

Function .onInit
  ; if not version >= 8.1, quit and MessageBox(if not silent)
  ${IfNot} ${AtLeastWin8.1}
    IfSilent toquit
    MessageBox MB_OK '$(SYSTEMVERSIONNOTOK)'
toquit:
    Quit
  ${EndIf}

  ReadRegStr $R0 HKLM "${REG_PRODUCT_KEY}" "InstallDir"
  StrCmp $R0 "" +3 0
  StrCpy $INSTDIR $R0
  Goto skip
  ; The default installation directory
  ; install x64 build for NativeARM64_WINDOWS11 and NativeAMD64_WINDOWS11
  ${If} ${AtLeastWin11} ; Windows 11 and above
    ${If} ${IsNativeARM64}
      StrCpy $INSTDIR "$PROGRAMFILES64\EndfieldIME"
    ${ElseIf} ${IsNativeAMD64}
      StrCpy $INSTDIR "$PROGRAMFILES64\EndfieldIME"
    ${Else}
      StrCpy $INSTDIR "$PROGRAMFILES\EndfieldIME"
    ${Endif}
  ; install x64 build for NativeAMD64_BELLOW_WINDOWS11
  ${Else} ; Windows 10 or bellow
    ${If} ${IsNativeAMD64}
      StrCpy $INSTDIR "$PROGRAMFILES64\EndfieldIME"
    ${Else}
      StrCpy $INSTDIR "$PROGRAMFILES\EndfieldIME"
    ${Endif}
  ${Endif}
skip:
  ReadRegStr $R0 HKLM \
  "${REG_UNINST_KEY}" \
  "UninstallString"
  StrCmp $R0 "" done

  StrCpy $0 "Upgrade"
  IfSilent uninst 0
  MessageBox MB_OKCANCEL|MB_ICONINFORMATION "$(CONFIRMATION)" IDOK uninst
  Abort

uninst:
  InitPluginsDir
  ; Backup data directory from previous installation, user files may exist
  ReadRegStr $R1 HKLM "${REG_PRODUCT_KEY}" "WeaselRoot"
  StrCmp $R1 "" done
  IfFileExists "$R1\${SERVER_EXE}" 0 done
  IfFileExists "$R1\data\*.*" 0 call_uninstaller
  CreateDirectory "$PLUGINSDIR\endfieldime-backup"
  ClearErrors
  CopyFiles /SILENT "$R1\data\*.*" "$PLUGINSDIR\endfieldime-backup"
  IfErrors 0 call_uninstaller
  SetErrorLevel 1
  Abort

call_uninstaller:
  ExecWait '"$R1\${SERVER_EXE}" /quit'
  ; Keep TSF profiles during upgrades so Windows does not add a default IME.
  ; Remove registry keys
  DeleteRegKey HKLM "${REG_PRODUCT_KEY}"
  DeleteRegKey HKLM "${REG_UNINST_KEY}"
  ; don't redirect on 64 bit system for auto run setting
  ${If} ${IsNativeARM64}
    SetRegView 64
  ${ElseIf} ${IsNativeAMD64}
    SetRegView 64
  ${Endif}
  DeleteRegValue HKLM "Software\Microsoft\Windows\CurrentVersion\Run" "${RUN_VALUE}"
  ; recover back to 32bit view
  SetRegView 32
  ; Remove files and uninstaller
  Delete  "$R1\data\opencc\*.*"
  Delete  "$R1\data\*.*"
  Delete  "$R1\*.*"
  RMDir   "$R1\data\opencc"
  RMDir   "$R1\data"
  RMDir   "$R1"
  SetShellVarContext all
  Delete  "$SMPROGRAMS\EndfieldIME\*.*"
  RMDir  "$SMPROGRAMS\EndfieldIME"
  ; Prompt reboot
  SetRebootFlag true
  Sleep 800

done:
FunctionEnd

; Registry key to check for directory (so if you install again, it will
; overwrite the old one automatically)
InstallDirRegKey HKLM "${REG_PRODUCT_KEY}" "InstallDir"

; The stuff to install
Section "EndfieldIME"

  SectionIn RO

  ; Write the new installation path into the registry
  ; redirect on 64 bit system
  ; HKLM 32-bit product view
  WriteRegStr HKLM "${REG_PRODUCT_KEY}" "InstallDir" "$INSTDIR"

  ; Reset INSTDIR for the new version
  StrCpy $INSTDIR "${WEASEL_ROOT}"

  ; Do not launch the old server again after removing its dependencies.
  ${If} $0 != "Upgrade"
    IfFileExists "$INSTDIR\${SERVER_EXE}" 0 +2
    ExecWait '"$INSTDIR\${SERVER_EXE}" /quit'
  ${EndIf}

  SetOverwrite try
  ; Set output path to the installation directory.
  SetOutPath $INSTDIR

  InitPluginsDir
  IfFileExists "$PLUGINSDIR\endfieldime-backup\*.*" 0 program_files
  CreateDirectory "$INSTDIR\data"
  CopyFiles /SILENT "$PLUGINSDIR\endfieldime-backup\*.*" "$INSTDIR\data"
  RMDir /r "$PLUGINSDIR\endfieldime-backup"

program_files:
  File "LICENSE.txt"
  File "README.txt"
  File "7-zip-license.txt"
  File /oname=Saira-OFL.txt "..\WeaselDeployer\res\Saira-OFL.txt"
  File /nonfatal "WinSparkle-COPYING.txt"
  File "7z.dll"
  File "7z.exe"
  File "COPYING-curl.txt"
  File "curl.exe"
  File "curl-ca-bundle.crt"
  File "rime-install.bat"
  File "rime-install-config.bat"
  File "start_service.bat"
  File "stop_service.bat"
  File "endfieldime.dll"
  ${If} ${RunningX64}
    File "endfieldimex64.dll"
  ${EndIf}
  ${If} ${IsNativeARM64}
    File /nonfatal "endfieldimeARM.dll"
    File /nonfatal "endfieldimeARM64.dll"
    File /nonfatal "endfieldimeARM64X.dll"
  ${EndIf}
  ; install x64 build for NativeARM64_WINDOWS11 and NativeAMD64_WINDOWS11
  ${If} ${AtLeastWin11} ; Windows 11 and above
    ${If} ${IsNativeARM64}
      File "WeaselDeployer.exe"
      File /oname=${SERVER_EXE} "WeaselServer.exe"
      File "rime.dll"
      File "WinSparkle.dll"
    ${ElseIf} ${IsNativeAMD64}
      File "WeaselDeployer.exe"
      File /oname=${SERVER_EXE} "WeaselServer.exe"
      File "rime.dll"
      File "WinSparkle.dll"
    ${Else}
      File "Win32\WeaselDeployer.exe"
      File /oname=${SERVER_EXE} "Win32\WeaselServer.exe"
      File "Win32\rime.dll"
      File "Win32\WinSparkle.dll"
    ${Endif}
  ; install x64 build for NativeAMD64_BELLOW_WINDOWS11
  ${Else} ; Windows 10 or bellow
    ${If} ${IsNativeAMD64}
      File "WeaselDeployer.exe"
      File /oname=${SERVER_EXE} "WeaselServer.exe"
      File "rime.dll"
      File "WinSparkle.dll"
    ${Else}
      File "Win32\WeaselDeployer.exe"
      File /oname=${SERVER_EXE} "Win32\WeaselServer.exe"
      File "Win32\rime.dll"
      File "Win32\WinSparkle.dll"
    ${Endif}
  ${Endif}

  File "WeaselSetup.exe"
  File "WeaselLanguageProfile.ps1"
  ; shared data files
  SetOutPath $INSTDIR\data
  File "data\*.yaml"
  File /nonfatal "data\*.txt"
  File /nonfatal "data\*.gram"
  ; opencc data files
  SetOutPath $INSTDIR\data\opencc
  File "data\opencc\*.json"
  File "data\opencc\*.ocd*"

  SetOutPath $INSTDIR

  ; Silent install reuses EndfieldIME’s existing profile, if any.
  StrCpy $R2 "/i"
  IfSilent 0 +2
  StrCpy $R2 "/si"
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/T" $R1
  IfErrors +2 0
  StrCpy $R2 "/t"

  ExecWait '"$INSTDIR\WeaselSetup.exe" $R2' $R3
  ${If} $R3 != 0
    SetErrorLevel $R3
    Abort
  ${EndIf}

  ; Write the uninstall keys for Windows
  WriteRegStr HKLM "${REG_UNINST_KEY}" "DisplayName" "$(DISPLAYNAME)"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "DisplayIcon" '"$INSTDIR\${SERVER_EXE}"'
  WriteRegStr HKLM "${REG_UNINST_KEY}" "DisplayVersion" "${WEASEL_VERSION}.${WEASEL_BUILD}"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${REG_UNINST_KEY}" "Publisher" "Murchey"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "URLInfoAbout" "https://github.com/Murchey/EndfieldIME"
  WriteRegStr HKLM "${REG_UNINST_KEY}" "HelpLink" "https://rime.im/docs/"
  WriteRegDWORD HKLM "${REG_UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${REG_UNINST_KEY}" "NoRepair" 1
  WriteUninstaller "$INSTDIR\uninstall.exe"

  ; run as user...
  IfSilent deploy_silently
  ExecWait '"$INSTDIR\WeaselDeployer.exe" /install'
  GoTo deploy_done

  deploy_silently:
  ExecWait '"$INSTDIR\WeaselDeployer.exe" /deploy'
  deploy_done:

  ; don't redirect on 64 bit system for auto run setting
  ${If} ${IsNativeARM64}
    SetRegView 64
  ${ElseIf} ${IsNativeAMD64}
    SetRegView 64
  ${Endif}
  ; Write autorun key
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Run" "${RUN_VALUE}" '"$INSTDIR\${SERVER_EXE}"'
  ; Start EndfieldIME server
  Exec '"$INSTDIR\${SERVER_EXE}"'


  ; Prompt reboot
  StrCmp $0 "Upgrade" 0 +2
  SetRebootFlag true

SectionEnd

; Optional section (can be disabled by the user)
Section "Start Menu Shortcuts"
  SetShellVarContext all
  CreateDirectory "$SMPROGRAMS\EndfieldIME"
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORMANUAL).lnk" "$INSTDIR\README.txt"
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORSETTING).lnk" "$INSTDIR\WeaselDeployer.exe" "/manage" "$SYSDIR\shell32.dll" 21
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORDICT).lnk" "$INSTDIR\WeaselDeployer.exe" "/dict" "$SYSDIR\shell32.dll" 6
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORSYNC).lnk" "$INSTDIR\WeaselDeployer.exe" "/sync" "$SYSDIR\shell32.dll" 26
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORDEPLOY).lnk" "$INSTDIR\WeaselDeployer.exe" "/deploy" "$SYSDIR\shell32.dll" 144
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORSERVER).lnk" "$INSTDIR\${SERVER_EXE}" "" "$INSTDIR\${SERVER_EXE}" 0
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORUSERFOLDER).lnk" "$INSTDIR\${SERVER_EXE}" "/userdir" "$SYSDIR\shell32.dll" 126
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORAPPFOLDER).lnk" "$INSTDIR\${SERVER_EXE}" "/weaseldir" "$SYSDIR\shell32.dll" 19
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORUPDATER).lnk" "$INSTDIR\${SERVER_EXE}" "/update" "$SYSDIR\shell32.dll" 13
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORSETUP).lnk" "$INSTDIR\WeaselSetup.exe" "" "$SYSDIR\shell32.dll" 162
  CreateShortCut "$SMPROGRAMS\EndfieldIME\$(LNKFORUNINSTALL).lnk" "$INSTDIR\uninstall.exe" "" "$INSTDIR\uninstall.exe" 0

SectionEnd

;--------------------------------

; Uninstaller

Section "Uninstall"

  ExecWait '"$INSTDIR\${SERVER_EXE}" /quit'

  ExecWait '"$INSTDIR\WeaselSetup.exe" /u' $R3
  ${If} $R3 != 0
    SetErrorLevel $R3
    Abort
  ${EndIf}

  ; Remove registry keys
  DeleteRegKey HKLM "${REG_PRODUCT_KEY}"
  DeleteRegKey HKLM "${REG_UNINST_KEY}"
  ; don't redirect on 64 bit system for auto run setting
  ${If} ${IsNativeARM64}
    SetRegView 64
  ${ElseIf} ${IsNativeAMD64}
    SetRegView 64
  ${Endif}
  DeleteRegValue HKLM "Software\Microsoft\Windows\CurrentVersion\Run" "${RUN_VALUE}"

  ; Remove files and uninstaller
  SetOutPath $TEMP
  Delete  "$INSTDIR\data\opencc\*.*"
  Delete  "$INSTDIR\data\*.*"
  Delete  "$INSTDIR\*.*"
  RMDir  "$INSTDIR\data\opencc"
  RMDir  "$INSTDIR\data"
  RMDir  "$INSTDIR"
  SetShellVarContext all
  Delete  "$SMPROGRAMS\EndfieldIME\*.*"
  RMDir  "$SMPROGRAMS\EndfieldIME"

  ; Prompt reboot
  SetRebootFlag true

SectionEnd
