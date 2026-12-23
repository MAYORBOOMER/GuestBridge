; Instalador de GuestBridge (NSIS 3). Uso:
;   makensis -DVERSION=0.1.0 -DORIGEN=<carpeta guestbridge con bin y data> -DSALIDA=<archivo.exe> guestbridge.nsi
Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "nsDialogs.nsh"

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

Var Portable       ; "1": instalar en un OBS portable
Var CarpetaObs     ; OBS portable elegido
Var ObsInstalado   ; carpeta del OBS instalado, o vacio
Var VersionObs     ; por ejemplo 3203 (32.3)
Var TextoFinal
Var BotonInstalado
Var BotonPortable

!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TEXT "$(Bienvenida)"
!define MUI_FINISHPAGE_TEXT "$TextoFinal"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${ORIGEN}\data\licencias\GPL-2.0.txt"
Page custom TipoMostrar TipoSalir
!define MUI_PAGE_CUSTOMFUNCTION_PRE CarpetaMostrar
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CarpetaSalir
!define MUI_DIRECTORYPAGE_VARIABLE $CarpetaObs
!define MUI_PAGE_HEADER_TEXT "$(CarpetaTitulo)"
!define MUI_PAGE_HEADER_SUBTEXT "$(CarpetaSub)"
!define MUI_DIRECTORYPAGE_TEXT_TOP "$(CarpetaTexto)"
!define MUI_DIRECTORYPAGE_TEXT_DESTINATION "$(CarpetaCuadro)"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Spanish"

LangString Bienvenida ${LANG_ENGLISH} "This will install GuestBridge for OBS Studio (64-bit, 31.1 or later). Close OBS before continuing.$\r$\n$\r$\nPlease note: this is not an official Discord product. It opens the Discord web app inside OBS and adds its own scripts, which Discord's Terms of Service do not allow. Use it at your own risk."
LangString Bienvenida ${LANG_SPANISH} "Se instalará GuestBridge para OBS Studio (64 bits, 31.1 o posterior). Cierra OBS antes de continuar.$\r$\n$\r$\nTen en cuenta: no es un producto oficial de Discord. Abre la web de Discord dentro de OBS y le agrega sus propios scripts, algo que los Términos de Servicio de Discord no permiten. Úsalo bajo tu propia responsabilidad."
LangString Final ${LANG_ENGLISH} "GuestBridge is installed.$\r$\n$\r$\nOpen OBS and look for the GuestBridge panel. If you don't see it, enable it in the Docks menu."
LangString Final ${LANG_SPANISH} "GuestBridge quedó instalado.$\r$\n$\r$\nAbre OBS y busca el panel GuestBridge. Si no aparece, actívalo en el menú Paneles."
LangString FinalPortable ${LANG_ENGLISH} "GuestBridge is installed in your portable OBS.$\r$\n$\r$\nOpen that OBS and look for the GuestBridge panel. If you don't see it, enable it in the Docks menu.$\r$\n$\r$\nIt does not appear in the Windows app list. To remove it, delete:$\r$\n$0"
LangString FinalPortable ${LANG_SPANISH} "GuestBridge quedó instalado en tu OBS portable.$\r$\n$\r$\nAbre ese OBS y busca el panel GuestBridge. Si no aparece, actívalo en el menú Paneles.$\r$\n$\r$\nNo aparece en la lista de aplicaciones de Windows. Para quitarlo, borra:$\r$\n$0"
LangString TipoTitulo ${LANG_ENGLISH} "Which OBS do you use?"
LangString TipoTitulo ${LANG_SPANISH} "¿Qué OBS usas?"
LangString TipoSub ${LANG_ENGLISH} "Choose where to install GuestBridge."
LangString TipoSub ${LANG_SPANISH} "Elige dónde instalar GuestBridge."
LangString TipoInstalado ${LANG_ENGLISH} "Installed OBS (recommended)"
LangString TipoInstalado ${LANG_SPANISH} "OBS instalado (recomendado)"
LangString TipoInstaladoNota ${LANG_ENGLISH} "The usual one, installed with its own installer. The folder is always the same, because OBS only looks for plugins there."
LangString TipoInstaladoNota ${LANG_SPANISH} "El de siempre, instalado con su propio instalador. La carpeta es siempre la misma, porque OBS solo busca los plugins ahí."
LangString TipoPortable ${LANG_ENGLISH} "Portable OBS"
LangString TipoPortable ${LANG_SPANISH} "OBS portable"
LangString TipoPortableNota ${LANG_ENGLISH} "A copy of OBS in a folder of your own, which keeps its settings inside that folder. You will choose the folder in the next step."
LangString TipoPortableNota ${LANG_SPANISH} "Una copia de OBS en una carpeta tuya, que guarda sus ajustes ahí mismo. En el paso siguiente eliges la carpeta."
LangString CarpetaTitulo ${LANG_ENGLISH} "Portable OBS folder"
LangString CarpetaTitulo ${LANG_SPANISH} "Carpeta del OBS portable"
LangString CarpetaSub ${LANG_ENGLISH} "Choose the main folder of your portable OBS."
LangString CarpetaSub ${LANG_SPANISH} "Elige la carpeta principal de tu OBS portable."
LangString CarpetaTexto ${LANG_ENGLISH} "It is the folder that contains the $\"bin$\" and $\"data$\" folders. The installer detects the OBS version and puts each file in its place."
LangString CarpetaTexto ${LANG_SPANISH} "Es la carpeta que contiene las carpetas $\"bin$\" y $\"data$\". El instalador detecta la versión de OBS y pone cada archivo en su lugar."
LangString CarpetaCuadro ${LANG_ENGLISH} "Portable OBS folder"
LangString CarpetaCuadro ${LANG_SPANISH} "Carpeta del OBS portable"
LangString NoEsObs ${LANG_ENGLISH} "OBS was not found in that folder. Choose the folder that contains $\"bin$\" and $\"data$\"."
LangString NoEsObs ${LANG_SPANISH} "No encontré OBS en esa carpeta. Elige la que contiene $\"bin$\" y $\"data$\"."
LangString EsInstalado ${LANG_ENGLISH} "That is the installed OBS, not a portable one. Go back and choose $\"Installed OBS$\"."
LangString EsInstalado ${LANG_SPANISH} "Ese es el OBS instalado, no uno portable. Vuelve atrás y elige $\"OBS instalado$\"."
LangString NoPareceP ${LANG_ENGLISH} "That OBS does not seem to be portable: it has no settings of its own. If you open it in normal mode, it will not load GuestBridge from there.$\r$\n$\r$\nInstall it there anyway?"
LangString NoPareceP ${LANG_SPANISH} "Ese OBS no parece portable: no tiene ajustes propios. Si lo abres en modo normal, no cargará GuestBridge desde ahí.$\r$\n$\r$\n¿Instalarlo ahí de todos modos?"
LangString Abierto ${LANG_ENGLISH} "OBS is open. Close it and click Retry."
LangString Abierto ${LANG_SPANISH} "OBS está abierto. Ciérralo y pulsa Reintentar."
LangString Solo64 ${LANG_ENGLISH} "This plugin requires 64-bit Windows."
LangString Solo64 ${LANG_SPANISH} "Este plugin necesita Windows de 64 bits."
LangString Antiguo ${LANG_ENGLISH} "That OBS is older than 31.1, so this plugin will not load. Install it anyway?"
LangString Antiguo ${LANG_SPANISH} "Ese OBS es anterior a la versión 31.1, así que el plugin no va a cargar. ¿Instalar de todos modos?"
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
  ; En la carpeta ProgramData: es la recomendada por OBS para plugins de terceros
  StrCpy $INSTDIR "$APPDATA\obs-studio\plugins\guestbridge"

  StrCpy $TextoFinal "$(Final)"
  ReadRegStr $ObsInstalado HKLM "SOFTWARE\OBS Studio" ""
  ${IfNot} ${FileExists} "$ObsInstalado\bin\64bit\obs64.exe"
    StrCpy $ObsInstalado ""
  ${EndIf}
FunctionEnd

; Entra: $R0 = carpeta de OBS. Sale: $VersionObs (0 si no se pudo leer)
Function LeerVersion
  StrCpy $VersionObs 0
  ClearErrors
  GetDLLVersion "$R0\bin\64bit\obs64.exe" $R1 $R2
  ${IfNot} ${Errors}
    IntOp $R3 $R1 >> 16
    IntOp $R3 $R3 & 0xFFFF
    IntOp $R4 $R1 & 0xFFFF
    IntOp $VersionObs $R3 * 100
    IntOp $VersionObs $VersionObs + $R4
  ${EndIf}
FunctionEnd

; Pagina 1: instalado o portable
Function TipoMostrar
  !insertmacro MUI_HEADER_TEXT "$(TipoTitulo)" "$(TipoSub)"
  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == error
    Abort
  ${EndIf}
  ${NSD_CreateRadioButton} 0 4u 100% 12u "$(TipoInstalado)"
  Pop $BotonInstalado
  ${NSD_AddStyle} $BotonInstalado ${WS_GROUP}
  ${NSD_CreateLabel} 14u 18u 280u 26u "$(TipoInstaladoNota)"
  Pop $0
  ${NSD_CreateRadioButton} 0 56u 100% 12u "$(TipoPortable)"
  Pop $BotonPortable
  ${NSD_CreateLabel} 14u 70u 280u 26u "$(TipoPortableNota)"
  Pop $0
  ${If} $Portable == "1"
    ${NSD_Check} $BotonPortable
  ${Else}
    ${NSD_Check} $BotonInstalado
  ${EndIf}
  nsDialogs::Show
FunctionEnd

Function TipoSalir
  ${NSD_GetState} $BotonPortable $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $Portable "1"
    Return
  ${EndIf}
  StrCpy $Portable ""
  ${If} $ObsInstalado == ""
    MessageBox MB_YESNO|MB_ICONQUESTION "$(SinObs)" IDYES +2
    Abort
    Return
  ${EndIf}
  StrCpy $R0 $ObsInstalado
  Call LeerVersion
  ${If} $VersionObs > 0
  ${AndIf} $VersionObs < 3101
    MessageBox MB_YESNO|MB_ICONEXCLAMATION "$(Antiguo)" IDYES +2
    Abort
  ${EndIf}
FunctionEnd

; Pagina 2: carpeta (solo portable)
Function CarpetaMostrar
  ${If} $Portable != "1"
    Abort
  ${EndIf}
FunctionEnd

Function CarpetaSalir
  ${IfNot} ${FileExists} "$CarpetaObs\bin\64bit\obs64.exe"
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(NoEsObs)"
    Abort
  ${EndIf}
  ${If} $ObsInstalado != ""
    GetFullPathName $0 "$CarpetaObs"
    GetFullPathName $1 "$ObsInstalado"
    ${If} $0 == $1
      MessageBox MB_OK|MB_ICONEXCLAMATION "$(EsInstalado)"
      Abort
    ${EndIf}
  ${EndIf}
  StrCpy $R0 $CarpetaObs
  Call LeerVersion
  ${If} $VersionObs == 0
    ; Sin numero de version: OBS 33 trae una carpeta "core"
    ${If} ${FileExists} "$CarpetaObs\core\*.*"
      StrCpy $VersionObs 3300
    ${Else}
      StrCpy $VersionObs 3101
    ${EndIf}
  ${EndIf}
  ${If} $VersionObs < 3101
    MessageBox MB_YESNO|MB_ICONEXCLAMATION "$(Antiguo)" IDYES +2
    Abort
  ${EndIf}
  ${IfNot} ${FileExists} "$CarpetaObs\portable_mode"
  ${AndIfNot} ${FileExists} "$CarpetaObs\portable_mode.txt"
  ${AndIfNot} ${FileExists} "$CarpetaObs\obs_portable_mode"
  ${AndIfNot} ${FileExists} "$CarpetaObs\obs_portable_mode.txt"
  ${AndIfNot} ${FileExists} "$CarpetaObs\config\obs-studio\*.*"
    MessageBox MB_YESNO|MB_ICONQUESTION "$(NoPareceP)" IDYES +2
    Abort
  ${EndIf}
FunctionEnd

; Instala en el OBS portable elegido, segun su version. No escribe nada en Windows
Function InstalarPortable
  SetOverwrite try
  ${If} $VersionObs >= 3300
    ; Quitar primero lo anterior: asi no estorban archivos de solo lectura ni quedan restos
    Delete "$CarpetaObs\plugins\guestbridge\guestbridge.dll"
    RMDir /r "$CarpetaObs\plugins\guestbridge\data"
    ClearErrors
    SetOutPath "$CarpetaObs\plugins\guestbridge"
    File "${ORIGEN}\guestbridge.dll"
    File /r "${ORIGEN}\data"
    StrCpy $0 "$CarpetaObs\plugins\guestbridge"
  ${Else}
    Delete "$CarpetaObs\obs-plugins\64bit\guestbridge.dll"
    RMDir /r "$CarpetaObs\data\obs-plugins\guestbridge"
    ClearErrors
    SetOutPath "$CarpetaObs\obs-plugins\64bit"
    File "${ORIGEN}\guestbridge.dll"
    SetOutPath "$CarpetaObs\data\obs-plugins\guestbridge"
    File /r "${ORIGEN}\data\*.*"
    StrCpy $0 "$CarpetaObs\obs-plugins\64bit\guestbridge.dll$\r$\n$CarpetaObs\data\obs-plugins\guestbridge"
  ${EndIf}
  ${If} ${Errors}
    MessageBox MB_ICONSTOP "$(Fallo)" /SD IDOK
    Abort
  ${EndIf}
  ; Restos de cuando ese OBS era 32: OBS 33 los marcaria como antiguos
  ${If} $VersionObs >= 3300
    Delete "$CarpetaObs\obs-plugins\64bit\guestbridge.dll"
    RMDir /r "$CarpetaObs\data\obs-plugins\guestbridge"
  ${EndIf}
  StrCpy $TextoFinal "$(FinalPortable)"
FunctionEnd

Section
  Call EsperarObs
  ${If} $Portable == "1"
    Call InstalarPortable
    Return
  ${EndIf}
  ; Quitar la version antigua, que se llamaba "Discord Bridge": no pueden estar las dos a la vez
  ReadRegStr $0 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\DiscordBridgeOBS" "InstallLocation"
  ${If} $0 != ""
  ${AndIf} ${FileExists} "$0\uninstall.exe"
    ExecWait '"$0\uninstall.exe" /S'
  ${EndIf}
  RMDir /r "$INSTDIR\data"
  ClearErrors
  SetOverwrite try
  SetOutPath "$INSTDIR"
  ; La DLL va en dos lugares: OBS 33 y posteriores la buscan junto a "data"; OBS 31 y 32, en bin\64bit.
  ; OBS 33 carga la primera y se salta la otra.
  File "${ORIGEN}\guestbridge.dll"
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
  Delete "$INSTDIR\guestbridge.dll"
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\data"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "${CLAVE_DES}"
SectionEnd
