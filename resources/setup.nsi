; The setup file of Apron Dispatch, made by scripts/build.ps1 -Package with NSIS (https://nsis.sourceforge.io).
;
; Installs for the current user only, so no administrator is needed. The uninstaller deletes the files that the setup
; file brought and nothing else: the list of them is written by build.ps1. The user's data stays where it is.
;
; Without questions: ApronDispatch-<version>-setup.exe /S /D=C:\Some Folder     (no quotes, /D last)
;
; The first question is the language, English or French, of the setup and of the program. Proposed: the one chosen before,
; else that of Windows, else English. Without questions nothing is stored, and the program does the same by itself.
;
; From build.ps1: VERSION, FILE_VERSION (four numbers), STAGE (folder with the files), FILE_LIST, OUT, SIZE_KB

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "Sections.nsh"

!define NAME "Apron Dispatch"
!define EXE "ApronDispatch.exe"
!define PLAN_ID "ApronDispatch.FlightPlan"
!define LANGUAGE_KEY "Software\ApronDispatch\ApronDispatch\ui" ; where the program keeps ui/language
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\ApronDispatch"

Name "${NAME}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\${NAME}"
InstallDirRegKey HKCU "${UNINSTALL_KEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
ManifestDPIAware true
BrandingText "${NAME} ${VERSION}"

VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "${NAME}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "${NAME} Setup"
VIAddVersionKey "LegalCopyright" "GNU General Public License, version 3"

!define MUI_ICON "apron-dispatch.ico"
!define MUI_UNICON "apron-dispatch.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "logo\setup.bmp"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "${NAME} ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "$(TextWelcome)"
!define MUI_COMPONENTSPAGE_NODESC
!define MUI_FINISHPAGE_RUN "$INSTDIR\${EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "$(TextStart)"
!define MUI_UNCONFIRMPAGE_TEXT_TOP "$(TextUninstall)"
!define MUI_LANGDLL_ALWAYSSHOW
!define MUI_LANGDLL_ALLLANGUAGES ; also on a Windows with another alphabet
!define MUI_LANGDLL_WINDOWTITLE "${NAME}"
!define MUI_LANGDLL_INFO "Language of ${NAME} and of this setup:$\r$\nLangue d'${NAME} et de cette installation :"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "French"
!insertmacro MUI_RESERVEFILE_LANGDLL

LangString TextWelcome ${LANG_ENGLISH} "This installs ${NAME}, a flight dispatch and briefing desk for your own virtual airline.$\r$\n$\r$\nFor flight simulation only.$\r$\n$\r$\nAn earlier version is replaced. Your missions, settings and aircraft files are kept.$\r$\n$\r$\nClose ${NAME} before you go on."
LangString TextWelcome ${LANG_FRENCH} "Ce programme installe ${NAME}, un bureau de dispatch et de briefing pour votre propre compagnie virtuelle.$\r$\n$\r$\nPour la simulation de vol seulement.$\r$\n$\r$\nUne version précédente est remplacée. Vos missions, vos paramètres et vos fichiers avion sont gardés.$\r$\n$\r$\nFermez ${NAME} avant de continuer."
LangString TextStart ${LANG_ENGLISH} "Start ${NAME}"
LangString TextStart ${LANG_FRENCH} "Lancer ${NAME}"
LangString TextUninstall ${LANG_ENGLISH} "This removes the program. Your missions and settings in %APPDATA%\ApronDispatch and your aircraft files in Documents\${NAME} stay. Delete those folders yourself if you do not want them any more."
LangString TextUninstall ${LANG_FRENCH} "Ceci supprime le programme. Vos missions et paramètres dans %APPDATA%\ApronDispatch et vos fichiers avion dans Documents\${NAME} restent. Supprimez ces dossiers vous-même si vous n'en voulez plus."
LangString TextRunning ${LANG_ENGLISH} "${NAME} is still running. Close it, then choose Retry."
LangString TextRunning ${LANG_FRENCH} "${NAME} est encore ouvert. Fermez-le, puis choisissez Réessayer."
LangString TextNothingChanged ${LANG_ENGLISH} "${NAME} is still running. Nothing was changed."
LangString TextNothingChanged ${LANG_FRENCH} "${NAME} est encore ouvert. Rien n'a été changé."
LangString TextRemoving ${LANG_ENGLISH} "Removing the earlier version"
LangString TextRemoving ${LANG_FRENCH} "Suppression de la version précédente"
LangString TextFlightPlan ${LANG_ENGLISH} "Flight plan"
LangString TextFlightPlan ${LANG_FRENCH} "Plan de vol"
LangString TextDesktop ${LANG_ENGLISH} "Shortcut on the desktop"
LangString TextDesktop ${LANG_FRENCH} "Raccourci sur le bureau"

; $LANGUAGE: the one chosen before, in the setup or in the program; else French on a French Windows, English on all others
!macro ChosenLanguage
  System::Call "kernel32::GetUserDefaultUILanguage() i .r1"
  IntOp $1 $1 & 0x3FF ; without the country
  ${If} $1 = 0x0C
    StrCpy $LANGUAGE ${LANG_FRENCH}
  ${Else}
    StrCpy $LANGUAGE ${LANG_ENGLISH}
  ${EndIf}
  ReadRegStr $1 HKCU "${LANGUAGE_KEY}" "language"
  ${If} $1 == "fr"
    StrCpy $LANGUAGE ${LANG_FRENCH}
  ${ElseIf} $1 == "en"
    StrCpy $LANGUAGE ${LANG_ENGLISH}
  ${EndIf}
!macroend

; Windows does not let anyone write to a program that is running. Folder in $0.
!macro WaitUntilClosed un
Function ${un}WaitUntilClosed
  again:
    ${IfNot} ${FileExists} "$0\${EXE}"
      Return
    ${EndIf}
    ClearErrors
    FileOpen $1 "$0\${EXE}" a
    ${IfNot} ${Errors}
      FileClose $1
      Return
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$(TextRunning)" /SD IDCANCEL IDRETRY again
    Abort "$(TextNothingChanged)"
FunctionEnd
!macroend
!insertmacro WaitUntilClosed ""
!insertmacro WaitUntilClosed "un."

Section "${NAME}" SecProgram
  SectionIn RO
  SetShellVarContext current

  ; The version before goes first, with its own list of files, so nothing old stays behind.
  ReadRegStr $2 HKCU "${UNINSTALL_KEY}" "InstallLocation"
  ${If} $2 != ""
    StrCpy $0 $2
    Call WaitUntilClosed
  ${EndIf}
  StrCpy $0 $INSTDIR
  Call WaitUntilClosed
  ${If} $2 != ""
  ${AndIf} ${FileExists} "$2\uninstall.exe"
    DetailPrint "$(TextRemoving)"
    ExecWait '"$2\uninstall.exe" /S _?=$2'
    Delete "$2\uninstall.exe"
    RMDir "$2"
  ${EndIf}

  SetOutPath "$INSTDIR"
  File /r "${STAGE}\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortCut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\${EXE}"

  ; "Open with" for Little Navmap's flight plans. The program that opens them on a double-click stays the same.
  WriteRegStr HKCU "Software\Classes\${PLAN_ID}" "" "$(TextFlightPlan)"
  WriteRegStr HKCU "Software\Classes\${PLAN_ID}" "FriendlyAppName" "${NAME}"
  WriteRegStr HKCU "Software\Classes\${PLAN_ID}\shell\open\command" "" '"$INSTDIR\${EXE}" "%1"'
  WriteRegStr HKCU "Software\Classes\.lnmpln\OpenWithProgids" "${PLAN_ID}" ""

  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${NAME}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "${NAME}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${EXE}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" ${SIZE_KB}
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1

  ${IfNot} ${Silent}
    ${If} $LANGUAGE == ${LANG_FRENCH}
      WriteRegStr HKCU "${LANGUAGE_KEY}" "language" "fr"
    ${Else}
      WriteRegStr HKCU "${LANGUAGE_KEY}" "language" "en"
    ${EndIf}
  ${EndIf}
SectionEnd

Section /o "$(TextDesktop)" SecDesktop
  SetShellVarContext current
  CreateShortCut "$DESKTOP\${NAME}.lnk" "$INSTDIR\${EXE}"
SectionEnd

Function .onInit
  !insertmacro ChosenLanguage
  !insertmacro MUI_LANGDLL_DISPLAY
  SetShellVarContext current
  ${If} ${FileExists} "$DESKTOP\${NAME}.lnk" ; an update keeps it
    !insertmacro SelectSection ${SecDesktop}
  ${EndIf}
FunctionEnd

Function un.onInit
  !insertmacro ChosenLanguage
FunctionEnd

Section "Uninstall"
  SetShellVarContext current
  StrCpy $0 $INSTDIR
  Call un.WaitUntilClosed
  !include "${FILE_LIST}"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR" ; only when it is empty
  Delete "$SMPROGRAMS\${NAME}.lnk"
  Delete "$DESKTOP\${NAME}.lnk"
  DeleteRegKey HKCU "Software\Classes\${PLAN_ID}"
  DeleteRegValue HKCU "Software\Classes\.lnmpln\OpenWithProgids" "${PLAN_ID}"
  DeleteRegKey HKCU "${UNINSTALL_KEY}"
SectionEnd
