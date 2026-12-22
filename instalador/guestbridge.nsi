; Instalador de GuestBridge (NSIS 3). Uso:
;   makensis -DVERSION=0.1.0 -DORIGEN=<carpeta guestbridge con bin y data> -DSALIDA=<archivo.exe> guestbridge.nsi
Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"

!define NOMBRE "GuestBridge"
!define CLAVE_DES "Software\Microsoft\Windows\CurrentVersion\Uninstall\GuestBridgeOBS"

Name "${NOMBRE} ${VERSION}"
OutFile "${SALIDA}"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
ShowInstDetails nevershow
ShowUninstDetails nevershow
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${NOMBRE}"
VIAddVersionKey "FileDescription" "${NOMBRE} - OBS Studio plugin"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "GPL-2.0-or-later"

!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "$(Bienvenida)"
!define MUI_FINISHPAGE_TEXT "$(Final)"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${ORIGEN}\data\licencias\GPL-2.0.txt"
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Spanish"

LangString Bienvenida ${LANG_ENGLISH} "This will install GuestBridge for OBS Studio (64-bit, 31.1 or later). Close OBS before continuing.$\r$\n$\r$\nPlease note: this is not an official Discord product. It opens the Discord web app inside OBS and adds its own scripts, which Discord's Terms of Service do not allow. Use it at your own risk."
LangString Bienvenida ${LANG_SPANISH} "Se instalará GuestBridge para OBS Studio (64 bits, 31.1 o posterior). Cierra OBS antes de continuar.$\r$\n$\r$\nTen en cuenta: no es un producto oficial de Discord. Abre la web de Discord dentro de OBS y le agrega sus propios scripts, algo que los Términos de Servicio de Discord no permiten. Úsalo bajo tu propia responsabilidad."
LangString Final ${LANG_ENGLISH} "GuestBridge is installed.$\r$\n$\r$\nOpen OBS and look for the GuestBridge panel. If you don't see it, enable it in the Docks menu.$\r$\n$\r$\nPortable copies of OBS do not use this installation: for those, use the ZIP file."
LangString Final ${LANG_SPANISH} "GuestBridge quedó instalado.$\r$\n$\r$\nAbre OBS y busca el panel GuestBridge. Si no aparece, actívalo en el menú Paneles.$\r$\n$\r$\nLos OBS portables no usan esta instalación: para ellos está el archivo ZIP."
LangString Abierto ${LANG_ENGLISH} "OBS is open. Close it and click Retry."
LangString Abierto ${LANG_SPANISH} "OBS está abierto. Ciérralo y pulsa Reintentar."
LangString Solo64 ${LANG_ENGLISH} "This plugin requires 64-bit Windows."
LangString Solo64 ${LANG_SPANISH} "Este plugin necesita Windows de 64 bits."
LangString Antiguo ${LANG_ENGLISH} "The installed OBS is older than 31.1, so this plugin will not load. Install it anyway?"
LangString Antiguo ${LANG_SPANISH} "El OBS instalado es anterior a la versión 31.1, así que el plugin no va a cargar. ¿Instalar de todos modos?"
LangString SinObs ${LANG_ENGLISH} "OBS Studio was not found on this PC. Install the plugin anyway?"
LangString SinObs ${LANG_SPANISH} "No encontré OBS Studio en este PC. ¿Instalar el plugin de todos modos?"
LangString Fallo ${LANG_ENGLISH} "Some files could not be copied. Close OBS and run the installer again."
LangString Fallo ${LANG_SPANISH} "No se pudieron copiar algunos archivos. Cierra OBS y ejecuta el instalador otra vez."

!macro ESPERAR_OBS UN
Function ${UN}EsperarObs
  ${Do}
    nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq obs64.exe" /NH | find /I "obs64.exe"'
    Pop $0
    Pop $1
    ${If} $0 != 0
      ${ExitDo}
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$(Abierto)" /SD IDCANCEL IDRETRY +2
    Abort
  ${Loop}
FunctionEnd
!macroend
!insertmacro ESPERAR_OBS ""
!insertmacro ESPERAR_OBS "un."

Function .onInit
  !insertmacro MUI_LANGDLL_DISPLAY
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "$(Solo64)" /SD IDOK
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext all
  ; En la carpeta ProgramData: la leen OBS 31 a 33 y es la unica que acepta OBS 34
  StrCpy $INSTDIR "$APPDATA\obs-studio\plugins\guestbridge"

  ReadRegStr $R0 HKLM "SOFTWARE\OBS Studio" ""
  ${If} $R0 != ""
  ${AndIf} ${FileExists} "$R0\bin\64bit\obs64.exe"
    ClearErrors
    GetDLLVersion "$R0\bin\64bit\obs64.exe" $R1 $R2
    ${IfNot} ${Errors}
      IntOp $R3 $R1 >> 16
      IntOp $R3 $R3 & 0xFFFF
      IntOp $R4 $R1 & 0xFFFF
      IntOp $R5 $R3 * 100
      IntOp $R5 $R5 + $R4
      ${If} $R5 < 3101
        MessageBox MB_YESNO|MB_ICONEXCLAMATION "$(Antiguo)" /SD IDYES IDYES +2
        Abort
      ${EndIf}
    ${EndIf}
  ${Else}
    MessageBox MB_YESNO|MB_ICONQUESTION "$(SinObs)" /SD IDYES IDYES +2
    Abort
  ${EndIf}
FunctionEnd

Section
  Call EsperarObs
  ; Quitar la version antigua, que se llamaba "Discord Bridge": no pueden estar las dos a la vez
  ReadRegStr $0 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\DiscordBridgeOBS" "InstallLocation"
  ${If} $0 != ""
  ${AndIf} ${FileExists} "$0\uninstall.exe"
    ExecWait '"$0\uninstall.exe" /S'
  ${EndIf}
  ClearErrors
  SetOverwrite try
  SetOutPath "$INSTDIR"
  File /r "${ORIGEN}\bin"
  File /r "${ORIGEN}\data"
  ${If} ${Errors}
    MessageBox MB_ICONSTOP "$(Fallo)" /SD IDOK
    Abort
  ${EndIf}
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKLM "${CLAVE_DES}" "DisplayName" "${NOMBRE} (OBS Studio)"
  WriteRegStr HKLM "${CLAVE_DES}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${CLAVE_DES}" "Publisher" "MAYORBOOMER"
  WriteRegStr HKLM "${CLAVE_DES}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKLM "${CLAVE_DES}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegStr HKLM "${CLAVE_DES}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${CLAVE_DES}" "Idioma" "$LANGUAGE"
  WriteRegDWORD HKLM "${CLAVE_DES}" "NoModify" 1
  WriteRegDWORD HKLM "${CLAVE_DES}" "NoRepair" 1
SectionEnd

Function un.onInit
  SetRegView 64
  SetShellVarContext all
  ReadRegStr $0 HKLM "${CLAVE_DES}" "Idioma"
  ${If} $0 != ""
    StrCpy $LANGUAGE $0
  ${EndIf}
FunctionEnd

; Los ajustes y las escenas del usuario (en su carpeta de OBS) no se tocan
Section "Uninstall"
  Call un.EsperarObs
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\data"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${CLAVE_DES}"
SectionEnd
