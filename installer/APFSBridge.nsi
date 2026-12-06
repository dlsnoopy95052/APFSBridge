; APFSBridge installer. Build with scripts/build-installer.sh (defines VERSION, BUILD_DIR, ROOT_DIR, OUT_FILE).
Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"
!include "WordFunc.nsh"
!include "LogicLib.nsh"
!include "StrFunc.nsh"
${StrStr}
!insertmacro un.WordReplace

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!define WINFSP_MSI "winfsp-2.2.26323.msi"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\APFSBridge"

Name "APFSBridge ${VERSION}"
OutFile "${OUT_FILE}"
InstallDir "$PROGRAMFILES64\APFSBridge"
InstallDirRegKey HKLM "Software\APFSBridge" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
BrandingText "APFSBridge ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "APFSBridge"
VIAddVersionKey "FileDescription" "APFSBridge installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "GPL-3.0-or-later"

!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "This installs APFSBridge ${VERSION}: read-only access to Apple APFS drives from Windows File Explorer.$\r$\n$\r$\nIt never writes to, formats or repairs a disk.$\r$\n$\r$\nThe WinFsp file system driver is installed too if it is missing.$\r$\n$\r$\nWinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos$\r$\nhttps://github.com/winfsp/winfsp"
; The installer runs elevated, so starting the app directly would make IT elevated, and drives it mounts would
; be invisible to the normal File Explorer. Launch through explorer.exe so it starts with the user's normal rights.
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchAsUser
!define MUI_FINISHPAGE_RUN_TEXT "Start APFSBridge"
!define MUI_FINISHPAGE_LINK "WinFsp - Windows File System Proxy (github.com/winfsp/winfsp)"
!define MUI_FINISHPAGE_LINK_LOCATION "https://github.com/winfsp/winfsp"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${ROOT_DIR}\LICENSE"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Aborts if any APFSBridge program is running: its files would be locked and the upgrade would fail half-way.
; In silent mode (/S) the abort gives a non-zero exit code instead of a dialog.
Function CheckNotRunning
  ${ForEach} $R0 1 3 + 1
    ${If} $R0 == 1
      StrCpy $R1 "APFSBridge.exe"
    ${ElseIf} $R0 == 2
      StrCpy $R1 "apfsbridge-helper.exe"
    ${Else}
      StrCpy $R1 "apfsbridge-cli.exe"
    ${EndIf}
    nsExec::ExecToStack 'tasklist /NH /FI "IMAGENAME eq $R1"'
    Pop $R2          ; exit code
    Pop $R3          ; output
    ${StrStr} $R4 "$R3" "$R1"
    ${If} $R4 != ""
      MessageBox MB_ICONSTOP "APFSBridge is running ($R1).$\r$\n$\r$\nClose APFSBridge (this unmounts any APFS drives) and run this installer again." /SD IDOK
      Abort
    ${EndIf}
  ${Next}
FunctionEnd

Function LaunchAsUser
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\APFSBridge.exe"'
FunctionEnd

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "APFSBridge requires 64-bit Windows."
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext all     ; Start Menu entries for all users (we install machine-wide)
  Call CheckNotRunning

  ; Upgrade in place needs no uninstall. Warn before replacing a newer version with an older one.
  ReadRegStr $R0 HKLM "${UNINST_KEY}" "DisplayVersion"
  ${If} $R0 != ""
    ${VersionCompare} "$R0" "${VERSION}" $R1     ; 1 = installed is newer
    ${If} $R1 == 1
      MessageBox MB_ICONEXCLAMATION|MB_YESNO "A newer version of APFSBridge ($R0) is already installed.$\r$\n$\r$\nInstall the older version ${VERSION} over it?" /SD IDNO IDYES +2
      Abort
    ${EndIf}
  ${EndIf}
FunctionEnd

; --- is WinFsp present? (its MSI registers InstallDir in the 32-bit registry view) ---
Function CheckWinFsp   ; pushes "1" or "0"
  SetRegView 32
  ReadRegStr $0 HKLM "SOFTWARE\WinFsp" "InstallDir"
  SetRegView 64
  ${If} $0 != ""
  ${AndIf} ${FileExists} "$0bin\winfsp-x64.dll"
    Push "1"
  ${Else}
    Push "0"
  ${EndIf}
FunctionEnd

Section "APFSBridge (required)" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  File "${BUILD_DIR}\APFSBridge.exe"
  File "${BUILD_DIR}\apfsbridge-helper.exe"
  File "${BUILD_DIR}\apfsbridge-cli.exe"
  File "${ROOT_DIR}\LICENSE"
  File "${ROOT_DIR}\THIRD_PARTY_NOTICES.txt"
  File "${ROOT_DIR}\third_party\winfsp-msi\WinFsp-License.txt"

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "Software\APFSBridge" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "APFSBridge"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "APFSBridge"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\APFSBridge.exe"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINST_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "WinFsp driver (required; skipped if already installed)" SecWinFsp
  SectionIn RO
  Call CheckWinFsp
  Pop $0
  ${If} $0 == "1"
    DetailPrint "WinFsp is already installed; leaving it as is."
  ${Else}
    DetailPrint "Installing WinFsp (unmodified installer from the WinFsp project)..."
    InitPluginsDir
    File "/oname=$PLUGINSDIR\${WINFSP_MSI}" "${ROOT_DIR}\third_party\winfsp-msi\${WINFSP_MSI}"
    ExecWait 'msiexec /i "$PLUGINSDIR\${WINFSP_MSI}" /qb /norestart' $1
    ${If} $1 != 0
    ${AndIf} $1 != 3010   ; 3010 = success, reboot required
      MessageBox MB_ICONEXCLAMATION "WinFsp setup returned code $1. APFSBridge was installed, but drives cannot be mounted until WinFsp is installed (https://winfsp.dev)."
    ${EndIf}
  ${EndIf}
SectionEnd

Section "Start Menu shortcut" SecShortcuts
  CreateDirectory "$SMPROGRAMS\APFSBridge"
  CreateShortcut "$SMPROGRAMS\APFSBridge\APFSBridge.lnk" "$INSTDIR\APFSBridge.exe"
  CreateShortcut "$SMPROGRAMS\APFSBridge\Uninstall APFSBridge.lnk" "$INSTDIR\Uninstall.exe"
SectionEnd

Section /o "Add command-line tool (apfsbridge-cli) to PATH" SecPath
  ; Appends to the machine PATH (REG_EXPAND_SZ). The uninstaller removes it again.
  ReadRegStr $0 HKLM "SYSTEM\CurrentControlSet\Control\Session Manager\Environment" "Path"
  WriteRegExpandStr HKLM "SYSTEM\CurrentControlSet\Control\Session Manager\Environment" "Path" "$0;$INSTDIR"
  WriteRegDWORD HKLM "Software\APFSBridge" "PathAdded" 1
  SendMessage ${HWND_BROADCAST} ${WM_WININICHANGE} 0 "STR:Environment" /TIMEOUT=5000
SectionEnd

LangString DESC_Main ${LANG_ENGLISH} "The APFSBridge application, the elevated read-only disk helper, and the command-line tool."
LangString DESC_WinFsp ${LANG_ENGLISH} "WinFsp provides the Windows file system driver. It is installed only if missing."
LangString DESC_Short ${LANG_ENGLISH} "Start Menu entries for APFSBridge and its uninstaller."
LangString DESC_Path ${LANG_ENGLISH} "Lets you run apfsbridge-cli from any Command Prompt or PowerShell window."
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} $(DESC_Main)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecWinFsp} $(DESC_WinFsp)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecShortcuts} $(DESC_Short)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecPath} $(DESC_Path)
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Function un.onInit
  SetRegView 64
  SetShellVarContext all
FunctionEnd

Section "Uninstall"
  ; Refuse to uninstall while the app is running (its files would be locked).
  FindWindow $0 "" "APFSBridge - read-only APFS access"
  ${If} $0 != 0
    MessageBox MB_ICONSTOP "APFSBridge is running. Close it (this unmounts any APFS drives) and run the uninstaller again."
    Abort
  ${EndIf}
  Delete "$INSTDIR\APFSBridge.exe"
  Delete "$INSTDIR\apfsbridge-helper.exe"
  Delete "$INSTDIR\apfsbridge-cli.exe"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\THIRD_PARTY_NOTICES.txt"
  Delete "$INSTDIR\WinFsp-License.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\APFSBridge\APFSBridge.lnk"
  Delete "$SMPROGRAMS\APFSBridge\Uninstall APFSBridge.lnk"
  RMDir "$SMPROGRAMS\APFSBridge"

  ReadRegDWORD $1 HKLM "Software\APFSBridge" "PathAdded"
  ${If} $1 == 1
    ReadRegStr $0 HKLM "SYSTEM\CurrentControlSet\Control\Session Manager\Environment" "Path"
    ${un.WordReplace} "$0" ";$INSTDIR" "" "+" $0
    WriteRegExpandStr HKLM "SYSTEM\CurrentControlSet\Control\Session Manager\Environment" "Path" "$0"
    SendMessage ${HWND_BROADCAST} ${WM_WININICHANGE} 0 "STR:Environment" /TIMEOUT=5000
  ${EndIf}
  DeleteRegKey HKLM "${UNINST_KEY}"
  DeleteRegKey HKLM "Software\APFSBridge"
  ; WinFsp is shared system software and is deliberately NOT uninstalled.
SectionEnd
