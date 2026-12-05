; CardLink for Windows – graphical installer (NSIS 3)
; Creates a "CardLink" shortcut (Start menu + desktop) that opens the CardLink web interface
; of your Cardputer Zero in its own window (Microsoft Edge or Google Chrome).
; The shortcut opens start.html, which tries the stored addresses (several are possible,
; e.g. one per SD card or operating system) and opens the first Cardputer that answers.
;
; Build:  makensis cardlink-installer.nsi      -> CardLink-Setup.exe
;
; Copyright (C) 2026 CardLink contributors – GPL-3.0-or-later

Unicode true
!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "WordFunc.nsh"

!ifndef VERSION
  !define VERSION "1.6.0"
!endif
!define APPNAME "CardLink"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\CardLink"

Name "${APPNAME}"
OutFile "CardLink-Setup.exe"
InstallDir "$LOCALAPPDATA\CardLink"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText "CardLink ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "CardLink"
VIAddVersionKey "FileDescription" "CardLink installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "GPL-3.0-or-later"

!define MUI_ICON "cardlink.ico"
!define MUI_UNICON "cardlink.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "$(RunNow)"
!define MUI_FINISHPAGE_RUN_FUNCTION StartCardLink

Var Browser
Var Address
Var Port
Var Token
Var hAddress
Var hPort
Var hToken

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "..\..\LICENSE"
Page custom ConnPageShow ConnPageLeave
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "German"

LangString ConnTitle ${LANG_ENGLISH} "Connection to the Cardputer"
LangString ConnTitle ${LANG_GERMAN} "Verbindung zum Cardputer"
LangString ConnSub ${LANG_ENGLISH} "CardLink must be running on the Cardputer Zero (see README)."
LangString ConnSub ${LANG_GERMAN} "Auf dem Cardputer Zero muss CardLink laufen (siehe README)."
LangString LblAddress ${LANG_ENGLISH} "Address(es) of the Cardputer, several separated by spaces (e.g. 192.168.1.50 192.168.1.51):"
LangString LblAddress ${LANG_GERMAN} "Adresse(n) des Cardputers, mehrere mit Leerzeichen getrennt (z. B. 192.168.1.50 192.168.1.51):"
LangString EditName ${LANG_ENGLISH} "CardLink – change address"
LangString EditName ${LANG_GERMAN} "CardLink – Adresse ändern"
LangString LblPort ${LANG_ENGLISH} "Port:"
LangString LblPort ${LANG_GERMAN} "Port:"
LangString LblToken ${LANG_ENGLISH} "Token (on the Cardputer: cat ~/.config/cardlink/token):"
LangString LblToken ${LANG_GERMAN} "Token (auf dem Cardputer: cat ~/.config/cardlink/token):"
LangString ErrAddress ${LANG_ENGLISH} "Please enter the address of the Cardputer."
LangString ErrAddress ${LANG_GERMAN} "Bitte die Adresse des Cardputers eingeben."
LangString ErrBrowser ${LANG_ENGLISH} "Neither Microsoft Edge nor Google Chrome was found. Please install one of them first."
LangString ErrBrowser ${LANG_GERMAN} "Weder Microsoft Edge noch Google Chrome gefunden. Bitte zuerst einen davon installieren."
LangString RunNow ${LANG_ENGLISH} "Start CardLink now"
LangString RunNow ${LANG_GERMAN} "CardLink jetzt starten"
LangString HintToken ${LANG_ENGLISH} "You can leave the token empty and enter it later in CardLink (gear icon, top right)."
LangString HintToken ${LANG_GERMAN} "Das Token kann leer bleiben und später in CardLink eingetragen werden (Zahnrad oben rechts)."

Function .onInit
  ; Sprache folgt Windows automatisch / language follows Windows automatically
  StrCpy $Port "8822"
  ; Frühere Adresse vorschlagen / suggest the previous address
  ReadRegStr $Address HKCU "Software\CardLink" "Address"
  ReadRegStr $1 HKCU "Software\CardLink" "Port"
  ${If} $1 != ""
    StrCpy $Port $1
  ${EndIf}
FunctionEnd

Function FindBrowser
  StrCpy $Browser ""
  ${If} ${FileExists} "$PROGRAMFILES32\Microsoft\Edge\Application\msedge.exe"
    StrCpy $Browser "$PROGRAMFILES32\Microsoft\Edge\Application\msedge.exe"
  ${ElseIf} ${FileExists} "$PROGRAMFILES64\Microsoft\Edge\Application\msedge.exe"
    StrCpy $Browser "$PROGRAMFILES64\Microsoft\Edge\Application\msedge.exe"
  ${ElseIf} ${FileExists} "$PROGRAMFILES64\Google\Chrome\Application\chrome.exe"
    StrCpy $Browser "$PROGRAMFILES64\Google\Chrome\Application\chrome.exe"
  ${ElseIf} ${FileExists} "$PROGRAMFILES32\Google\Chrome\Application\chrome.exe"
    StrCpy $Browser "$PROGRAMFILES32\Google\Chrome\Application\chrome.exe"
  ${ElseIf} ${FileExists} "$LOCALAPPDATA\Google\Chrome\Application\chrome.exe"
    StrCpy $Browser "$LOCALAPPDATA\Google\Chrome\Application\chrome.exe"
  ${EndIf}
FunctionEnd

Function ConnPageShow
  !insertmacro MUI_HEADER_TEXT "$(ConnTitle)" "$(ConnSub)"
  nsDialogs::Create 1018
  Pop $0
  ${NSD_CreateLabel} 0 0 100% 12u "$(LblAddress)"
  ${NSD_CreateText} 0 13u 100% 13u "$Address"
  Pop $hAddress
  ${NSD_CreateLabel} 0 34u 100% 12u "$(LblPort)"
  ${NSD_CreateNumber} 0 47u 60u 13u "$Port"
  Pop $hPort
  ${NSD_CreateLabel} 0 68u 100% 12u "$(LblToken)"
  ${NSD_CreateText} 0 81u 100% 13u "$Token"
  Pop $hToken
  ${NSD_CreateLabel} 0 102u 100% 24u "$(HintToken)"
  Pop $0
  ${NSD_SetFocus} $hAddress
  nsDialogs::Show
FunctionEnd

Function ConnPageLeave
  ${NSD_GetText} $hAddress $Address
  ${NSD_GetText} $hPort $Port
  ${NSD_GetText} $hToken $Token
  ${If} $Address == ""
    MessageBox MB_ICONEXCLAMATION "$(ErrAddress)"
    Abort
  ${EndIf}
  ${If} $Port == ""
    StrCpy $Port "8822"
  ${EndIf}
  Call FindBrowser
  ${If} $Browser == ""
    MessageBox MB_ICONSTOP "$(ErrBrowser)"
    Abort
  ${EndIf}
FunctionEnd

Function MakeShortcut
  ; $0 = path of the .lnk file, $1 = URL hash for start.html
  ; Own browser profile keeps token and address list apart from the normal browser
  ${WordReplace} "$INSTDIR" "\" "/" "+" $2
  CreateShortcut "$0" "$Browser" \
    '--app="file:///$2/start.html#$1" --user-data-dir="$INSTDIR\browser-profile" --no-first-run' \
    "$INSTDIR\cardlink.ico" 0 SW_SHOWNORMAL "" "CardLink – Cardputer Zero"
FunctionEnd

Section "CardLink"
  SetOutPath "$INSTDIR"
  File "cardlink.ico"
  File "start.html"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ; Einstellungen merken (für Neuinstallation) / remember settings (for reinstalling)
  WriteRegStr HKCU "Software\CardLink" "Address" "$Address"
  WriteRegStr HKCU "Software\CardLink" "Port" "$Port"

  ; Addresses: spaces/semicolons -> commas for the URL hash
  ${WordReplace} "$Address" " " "," "+" $3
  ${WordReplace} "$3" ";" "," "+" $3
  StrCpy $1 "hosts=$3&port=$Port&t=$Token"
  StrCpy $0 "$SMPROGRAMS\CardLink.lnk"
  Call MakeShortcut
  StrCpy $0 "$DESKTOP\CardLink.lnk"
  Call MakeShortcut
  StrCpy $1 "edit"
  StrCpy $0 "$SMPROGRAMS\$(EditName).lnk"
  Call MakeShortcut

  WriteRegStr HKCU "${UNINSTKEY}" "DisplayName" "CardLink"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTKEY}" "Publisher" "CardLink contributors"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\cardlink.ico"
  WriteRegStr HKCU "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoRepair" 1
SectionEnd

Function StartCardLink
  ExecShell "" "$SMPROGRAMS\CardLink.lnk"
FunctionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\CardLink.lnk"
  Delete "$SMPROGRAMS\CardLink – change address.lnk"
  Delete "$SMPROGRAMS\CardLink – Adresse ändern.lnk"
  Delete "$DESKTOP\CardLink.lnk"
  Delete "$INSTDIR\start.html"
  RMDir /r "$INSTDIR\browser-profile"
  Delete "$INSTDIR\cardlink.ico"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "${UNINSTKEY}"
  DeleteRegKey HKCU "Software\CardLink"
SectionEnd
