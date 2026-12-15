; SPDX-License-Identifier: MIT
;
; SWProgrammer Windows installer (NSIS 3, Unicode, per-user install).
;
; scripts/package-windows.ps1 stages the application with `cmake --install`,
; runs windeployqt (Qt DLLs, QML imports, platform plugins, VC runtime) and
; then invokes makensis with:
;
;   /DSTAGE_DIR=<staged install tree>
;   /DAPP_VERSION=<version>
;   /DOUT_FILE=<output .exe>
;   /DICON_FILE=<resources\icons\appicon.ico>   (optional)
;
; The installer does not require administrator rights: it installs under
; %LOCALAPPDATA%\Programs\SWProgrammer and registers an uninstaller under HKCU.

Unicode true

!ifndef STAGE_DIR
  !error "STAGE_DIR is not defined. Pass /DSTAGE_DIR=<staged install tree> to makensis."
!endif
!ifndef APP_VERSION
  !define APP_VERSION "0.1.0"
!endif
!ifndef OUT_FILE
  !define OUT_FILE "SWProgrammer-${APP_VERSION}-Windows-setup.exe"
!endif

Name "SWProgrammer ${APP_VERSION}"
Caption "SWProgrammer ${APP_VERSION} Setup"
OutFile "${OUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\SWProgrammer"
InstallDirRegKey HKCU "Software\SWProgrammer" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma

!include "MUI2.nsh"
!include "FileFunc.nsh"

!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\swprogrammer.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch SWProgrammer"
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\share\doc\SWProgrammer\README.md"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Show README"
!define MUI_FINISHPAGE_SHOWREADME_NOTCHECKED
!ifdef ICON_FILE
  !define MUI_ICON "${ICON_FILE}"
  !define MUI_UNICON "${ICON_FILE}"
!endif

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\..\LICENSE"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Section "SWProgrammer (required)" SecMain
  SectionIn RO
  SetShellVarContext current
  SetOutPath "$INSTDIR"
  File /r "${STAGE_DIR}\*.*"

  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateDirectory "$SMPROGRAMS\SWProgrammer"
  CreateShortcut "$SMPROGRAMS\SWProgrammer\SWProgrammer.lnk" "$INSTDIR\bin\swprogrammer.exe" "" "$INSTDIR\bin\swprogrammer.exe" 0
  CreateShortcut "$SMPROGRAMS\SWProgrammer\Uninstall SWProgrammer.lnk" "$INSTDIR\Uninstall.exe"

  WriteRegStr HKCU "Software\SWProgrammer" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "DisplayName" "SWProgrammer ${APP_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "Publisher" "SWProgrammer contributors"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "DisplayIcon" "$INSTDIR\bin\swprogrammer.exe"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "URLInfoAbout" "https://github.com/swprogrammer/swprogrammer"
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "NoModify" 1
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "NoRepair" 1

  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer" "EstimatedSize" "$0"
SectionEnd

Section /o "Desktop shortcut" SecDesktop
  SetShellVarContext current
  CreateShortcut "$DESKTOP\SWProgrammer.lnk" "$INSTDIR\bin\swprogrammer.exe" "" "$INSTDIR\bin\swprogrammer.exe" 0
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  Delete "$SMPROGRAMS\SWProgrammer\SWProgrammer.lnk"
  Delete "$SMPROGRAMS\SWProgrammer\Uninstall SWProgrammer.lnk"
  RMDir "$SMPROGRAMS\SWProgrammer"
  Delete "$DESKTOP\SWProgrammer.lnk"

  ; The application stores settings and history in %APPDATA%; keep them unless
  ; the user removes them manually. Only the installation directory is removed.
  RMDir /r "$INSTDIR"

  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\SWProgrammer"
  DeleteRegKey HKCU "Software\SWProgrammer"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} "SWProgrammer application, Qt runtime, documentation and uninstaller."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "Create a shortcut to SWProgrammer on the desktop."
!insertmacro MUI_FUNCTION_DESCRIPTION_END
