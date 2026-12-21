; 剪影 Windows 原生版 NSIS 安装脚本
Unicode true
SetCompressor /SOLID lzma
SetCompressorDictSize 16
!include "MUI2.nsh"
!include "FileFunc.nsh"

!define APP_NAME "剪影"
!define APP_VERSION "3.3.0"
!define APP_EXE "剪影.exe"
!define APP_PUBLISHER "剪影"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\JianyingNative"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "..\..\安装包\剪影-3.3.0-Windows-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\剪影"
InstallDirRegKey HKCU "Software\JianyingNative" "InstallDir"
RequestExecutionLevel user
Icon "..\res\app.ico"
UninstallIcon "..\res\app.ico"
ShowInstDetails show
ShowUninstDetails show

VIProductVersion "3.3.0.0"
VIAddVersionKey /LANG=2052 "ProductName" "剪影"
VIAddVersionKey /LANG=2052 "FileDescription" "剪影 Windows 原生版 安装程序"
VIAddVersionKey /LANG=2052 "FileVersion" "3.3.0"
VIAddVersionKey /LANG=2052 "ProductVersion" "3.3.0"
VIAddVersionKey /LANG=2052 "CompanyName" "剪影"
VIAddVersionKey /LANG=2052 "LegalCopyright" "剪影"

!define MUI_ICON "..\res\app.ico"
!define MUI_UNICON "..\res\app.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "运行 剪影"
!define MUI_FINISHPAGE_RUN_NOTCHECKED
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "SimpChinese"

Section "剪影（必需）" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  SetOverwrite on
  File "..\build\剪影.exe"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateShortcut "$DESKTOP\剪影.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0
  CreateDirectory "$SMPROGRAMS\剪影"
  CreateShortcut "$SMPROGRAMS\剪影\剪影.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0
  CreateShortcut "$SMPROGRAMS\剪影\卸载 剪影.lnk" "$INSTDIR\Uninstall.exe"

  WriteRegStr HKCU "Software\JianyingNative" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "Uninstall"
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$DESKTOP\剪影.lnk"
  Delete "$SMPROGRAMS\剪影\剪影.lnk"
  Delete "$SMPROGRAMS\剪影\卸载 剪影.lnk"
  RMDir "$SMPROGRAMS\剪影"
  DeleteRegKey HKCU "${UNINST_KEY}"
  DeleteRegKey HKCU "Software\JianyingNative"
SectionEnd
