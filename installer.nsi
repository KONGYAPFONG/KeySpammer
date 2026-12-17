; Key Spammer - NSIS installer (per-machine, Program Files)
; Build:  makensis -DVERSION=1.1.0.0 installer.nsi

Unicode true
!include "MUI2.nsh"
!include "FileFunc.nsh"

!ifndef VERSION
  !define VERSION "1.1.0.0"
!endif

!define APP_NAME   "Key Spammer"
!define APP_EXE    "KeySpammer.exe"
!define PUBLISHER  "TraeCode"
!define REGKEY     "Software\Microsoft\Windows\CurrentVersion\Uninstall\KeySpammer"

Name "${APP_NAME}"
OutFile "KeySpammerSetup.exe"
InstallDir "$PROGRAMFILES64\KeySpammer"
InstallDirRegKey HKLM "Software\KeySpammer" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma

; ---- exe metadata ----
VIProductVersion "${VERSION}"
VIAddVersionKey /LANG=1033 "ProductName"     "${APP_NAME}"
VIAddVersionKey /LANG=1033 "FileDescription" "${APP_NAME} Setup"
VIAddVersionKey /LANG=1033 "FileVersion"     "${VERSION}"
VIAddVersionKey /LANG=1033 "ProductVersion"  "${VERSION}"
VIAddVersionKey /LANG=1033 "CompanyName"     "${PUBLISHER}"
VIAddVersionKey /LANG=1033 "LegalCopyright"  "${PUBLISHER}"

; ---- look & feel ----
!define MUI_ICON   "keyspammer.ico"
!define MUI_UNICON "keyspammer.ico"
!define MUI_ABORTWARNING
!define MUI_HEADERIMAGE
!define MUI_HEADERIMAGE_BITMAP "installer_header.bmp"
!define MUI_HEADERIMAGE_RIGHT
!define MUI_WELCOMEFINISHPAGE_BITMAP "installer_welcome.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "installer_welcome.bmp"

!define MUI_WELCOMEPAGE_TITLE "Welcome to the ${APP_NAME} Setup"
!define MUI_WELCOMEPAGE_TEXT "Setup will install ${APP_NAME} ${VERSION} on your computer.$\r$\n$\r$\n${APP_NAME} sends any key you choose (optionally with Ctrl / Shift / Alt / Win) to the focused window, over and over at any interval you set - on hold or on toggle.$\r$\n$\r$\nIt also keeps itself up to date automatically.$\r$\n$\r$\nClick Next to continue."

!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Launch ${APP_NAME}"
!define MUI_FINISHPAGE_TITLE "${APP_NAME} is installed"
!define MUI_FINISHPAGE_TEXT "${APP_NAME} ${VERSION} was installed to:$\r$\n$INSTDIR$\r$\n$\r$\nYour settings are saved per-user in %LOCALAPPDATA%\KeySpammer.$\r$\n$\r$\nClick Finish to close Setup."

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ------------------------------------------------------------------
Function .onInit
  SetShellVarContext all
FunctionEnd

Function un.onInit
  SetShellVarContext all
FunctionEnd

; ------------------------------------------------------------------
Section "Install"
  SetOutPath "$INSTDIR"
  File "KeySpammer.exe"

  ; remember location
  WriteRegStr HKLM "Software\KeySpammer" "InstallDir" "$INSTDIR"

  ; start menu
  CreateDirectory "$SMPROGRAMS\${APP_NAME}"
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0
  CreateShortcut "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk" "$INSTDIR\Uninstall.exe"

  ; desktop
  CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0

  ; uninstaller
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ; Add/Remove Programs entry
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegStr   HKLM "${REGKEY}" "DisplayName"          "${APP_NAME}"
  WriteRegStr   HKLM "${REGKEY}" "DisplayVersion"       "${VERSION}"
  WriteRegStr   HKLM "${REGKEY}" "DisplayIcon"          "$INSTDIR\${APP_EXE}"
  WriteRegStr   HKLM "${REGKEY}" "Publisher"            "${PUBLISHER}"
  WriteRegStr   HKLM "${REGKEY}" "InstallLocation"      "$INSTDIR"
  WriteRegStr   HKLM "${REGKEY}" "UninstallString"      "$\"$INSTDIR\Uninstall.exe$\""
  WriteRegStr   HKLM "${REGKEY}" "QuietUninstallString" "$\"$INSTDIR\Uninstall.exe$\" /S"
  WriteRegDWORD HKLM "${REGKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${REGKEY}" "NoRepair" 1
  WriteRegDWORD HKLM "${REGKEY}" "EstimatedSize" "$0"
SectionEnd

; ------------------------------------------------------------------
Section "Uninstall"
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir  "$INSTDIR"

  Delete "$DESKTOP\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk"
  RMDir  "$SMPROGRAMS\${APP_NAME}"

  DeleteRegKey HKLM "${REGKEY}"
  DeleteRegKey HKLM "Software\KeySpammer"
SectionEnd
