Unicode true
!include MUI2.nsh
!include x64.nsh
Name "M1RR0R ${VERSION}"
OutFile "${OUT}"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\M1RR0R"
!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "German"
LangString OBSRUNS ${LANG_ENGLISH} "Please close OBS, then click Retry."
LangString OBSRUNS ${LANG_GERMAN} "Bitte OBS schließen und dann auf Wiederholen klicken."

; the folder that OBS looks in for plugins of all users
!macro Prepare un init
Function ${init}
  SetShellVarContext all
  SetRegView 64
  StrCpy $INSTDIR "$APPDATA\obs-studio\plugins\M1RR0R"
FunctionEnd
Function ${un}CloseUsers
  again:
  IfFileExists "$INSTDIR\bin\64bit\M1RR0R.dll" 0 free
  ClearErrors
  FileOpen $0 "$INSTDIR\bin\64bit\M1RR0R.dll" a
  IfErrors 0 closeit
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$(OBSRUNS)" /SD IDCANCEL IDRETRY again
    Abort
  closeit:
  FileClose $0
  free:
  IfFileExists "$INSTDIR\data\adb\adb.exe" 0 done
  nsExec::Exec '"$INSTDIR\data\adb\adb.exe" kill-server'
  Pop $0
  Sleep 500
  done:
FunctionEnd
!macroend
!insertmacro Prepare "" ".onInit"
!insertmacro Prepare "un." "un.onInit"

Section
  Call CloseUsers
  SetOutPath "$INSTDIR"
  File /r "${SRC}/*"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "${KEY}" "DisplayName" "M1RR0R (OBS plugin)"
  WriteRegStr HKLM "${KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${KEY}" "Publisher" "SWTD AUDIO"
  WriteRegStr HKLM "${KEY}" "URLInfoAbout" "https://github.com/swtdr34mz-afk/M1RR0R"
  WriteRegStr HKLM "${KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKLM "${KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${KEY}" "NoRepair" 1
SectionEnd

Section Uninstall
  Call un.CloseUsers
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\data"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${KEY}"
SectionEnd
