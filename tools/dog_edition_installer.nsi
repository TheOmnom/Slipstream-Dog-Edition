; Slipstream - Dog Edition Windows Installer (NSIS 3)
; Derived from upstream indra/newview/installers/windows/slipstream_installer.nsi.
; Installs cleanly over %LOCALAPPDATA%\Programs\Slipstream so existing settings and
; Update-Slipstream.bat continue working, adds slipstream_ngx.dll into %APPDATA%\SlipstreamViewer\dlss,
; and includes Install-DLSS.bat + the offline Inventory Sorter.

Unicode true
SetCompressor /SOLID lzma
ManifestDPIAware true
RequestExecutionLevel user

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef APP_NAME
  !define APP_NAME    "Slipstream - Dog Edition"
!endif
!define APP_EXE       "SlipstreamViewer.exe"
!define APP_DATA      "SlipstreamViewer"
!define PUBLISHER     "TheOmnom (Slipstream - Dog Edition)"
!define WEBSITE       "https://github.com/TheOmnom/Slipstream-Dog-Edition"
!define UNINST_EXE    "Uninstall Slipstream Dog Edition.exe"
!define UNINST_KEY    "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"
!define APP_KEY       "Software\Slipstream"

Name "${APP_NAME} ${DISPLAY_VERSION}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\Slipstream"
InstallDirRegKey HKCU "${APP_KEY}" "InstallDir"
BrandingText "${APP_NAME} ${DISPLAY_VERSION}"

VIProductVersion "${VERSION}"
VIAddVersionKey "ProductName" "${APP_NAME}"
VIAddVersionKey "ProductVersion" "${DISPLAY_VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "${APP_NAME} installer"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "LegalCopyright" "LGPL 2.1 / MIT; see licenses.txt"

!define MUI_ICON   "${ICON_FILE}"
!define MUI_UNICON "${ICON_FILE}"
!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Start ${APP_NAME} now"
!define MUI_FINISHPAGE_LINK "Install NVIDIA DLSS DLLs guide on GitHub"
!define MUI_FINISHPAGE_LINK_LOCATION "${WEBSITE}#enabling-nvidia-dlss--frame-generation"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_COMPONENTS
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

!macro CheckNotRunning
    ${Do}
        nsExec::ExecToStack 'cmd /c tasklist /FI "IMAGENAME eq ${APP_EXE}" /NH | find /I "${APP_EXE}"'
        Pop $0
        Pop $1
        ${If} $0 != 0
            ${Break}
        ${EndIf}
        MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "${APP_NAME} is running. Close it, then click Retry." /SD IDCANCEL IDRETRY +2
        Abort
    ${Loop}
!macroend

Section "${APP_NAME} (required)" SecMain
    SectionIn RO
    !insertmacro CheckNotRunning

    SetOutPath "$INSTDIR"
    IfFileExists "$INSTDIR\uninstall_list.nsh.txt" 0 +2
        Call RemovePreviousProgramFiles
    !include "${LISTS}\install_list.nsh"
    File "/oname=$INSTDIR\uninstall_list.nsh.txt" "${LISTS}\uninstall_list.txt"

    ; Deploy pinned Dog Edition runtime + DLSS bridge shim to %APPDATA%\SlipstreamViewer\dlss
    ; without overwriting user-provided nvngx_dlss*.dll files.
    SetOutPath "$APPDATA\${APP_DATA}\dlss"
    File "${SRCDIR}\slipstream_ngx.dll"
    SetOutPath "$INSTDIR"

    WriteUninstaller "$INSTDIR\${UNINST_EXE}"
    CreateDirectory "$SMPROGRAMS\${APP_NAME}"
    CreateShortCut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\dog_edition.ico" 0
    CreateShortCut "$SMPROGRAMS\${APP_NAME}\Install NVIDIA DLSS DLLs.lnk" "$INSTDIR\Install-DLSS.bat" "" "$INSTDIR\dog_edition.ico" 0
    CreateShortCut "$SMPROGRAMS\${APP_NAME}\Check for Dog Edition Updates.lnk" "$INSTDIR\Update-Dog-Edition.bat" "" "$INSTDIR\dog_edition.ico" 0
    CreateShortCut "$SMPROGRAMS\${APP_NAME}\Inventory Sorter.lnk" "$INSTDIR\tools\inventory-sorter\index.html" "" "$INSTDIR\dog_edition.ico" 0
    CreateShortCut "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk" "$INSTDIR\${UNINST_EXE}" "" "$INSTDIR\dog_edition.ico" 0

    WriteRegStr HKCU "${APP_KEY}" "InstallDir" "$INSTDIR"
    WriteRegStr HKCU "${APP_KEY}" "Version" "${DISPLAY_VERSION}"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP_NAME}"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${DISPLAY_VERSION}"
    WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${PUBLISHER}"
    WriteRegStr HKCU "${UNINST_KEY}" "URLInfoAbout" "${WEBSITE}"
    WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\dog_edition.ico"
    WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\${UNINST_EXE}"'
    WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\${UNINST_EXE}" /S'
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
    ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
    IntFmt $0 "0x%08X" $0
    WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" "$0"
SectionEnd

Section "Desktop shortcut" SecDesktop
    CreateShortCut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\dog_edition.ico" 0
SectionEnd

!macro RegisterScheme scheme
    WriteRegStr HKCU "Software\Classes\${scheme}" "" "URL:Second Life"
    WriteRegStr HKCU "Software\Classes\${scheme}" "URL Protocol" ""
    WriteRegStr HKCU "Software\Classes\${scheme}\DefaultIcon" "" '"$INSTDIR\${APP_EXE}"'
    WriteRegStr HKCU "Software\Classes\${scheme}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" -url "%1"'
!macroend

Section /o "Open secondlife:// links with ${APP_NAME}" SecSLURL
    !insertmacro RegisterScheme "secondlife"
    !insertmacro RegisterScheme "x-grid-location-info"
SectionEnd

!macro UnregisterScheme scheme
    ReadRegStr $0 HKCU "Software\Classes\${scheme}\shell\open\command" ""
    ${If} $0 == '"$INSTDIR\${APP_EXE}" -url "%1"'
        DeleteRegKey HKCU "Software\Classes\${scheme}"
    ${EndIf}
!macroend

Function RemovePreviousProgramFiles
    ClearErrors
    FileOpen $0 "$INSTDIR\uninstall_list.nsh.txt" r
    ${Do}
        FileRead $0 $1
        ${If} ${Errors}
            ${Break}
        ${EndIf}
        ${Do}
            StrCpy $2 $1 1 -1
            ${If} $2 == "$\n"
            ${OrIf} $2 == "$\r"
                StrCpy $1 $1 -1
            ${Else}
                ${Break}
            ${EndIf}
        ${Loop}
        StrCpy $3 $1 2
        StrCpy $4 $1 "" 2
        ${If} $4 == ""
            ${Continue}
        ${EndIf}
        ${If} $3 == "D "
            RMDir /r "$INSTDIR\$4"
        ${ElseIf} $3 == "F "
            Delete "$INSTDIR\$4"
        ${EndIf}
    ${Loop}
    FileClose $0
FunctionEnd

LangString DESC_SecMain ${LANG_ENGLISH} "Slipstream - Dog Edition viewer, pinned custom runtime shim, Bluetooth patch, Install-DLSS utility, and offline Inventory Sorter."
LangString DESC_SecDesktop ${LANG_ENGLISH} "Put a ${APP_NAME} shortcut on your desktop."
LangString DESC_SecSLURL ${LANG_ENGLISH} "Make secondlife:// links in your web browser open ${APP_NAME}."
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
    !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} $(DESC_SecMain)
    !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} $(DESC_SecDesktop)
    !insertmacro MUI_DESCRIPTION_TEXT ${SecSLURL} $(DESC_SecSLURL)
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "un.${APP_NAME}" UnSecMain
    SectionIn RO
    !insertmacro CheckNotRunning

    IfFileExists "$INSTDIR\uninstall_list.nsh.txt" 0 +2
        Call un.RemovePreviousProgramFiles
    Delete "$INSTDIR\uninstall_list.nsh.txt"
    Delete "$INSTDIR\${UNINST_EXE}"
    RMDir "$INSTDIR"

    RMDir /r "$SMPROGRAMS\${APP_NAME}"
    Delete "$DESKTOP\${APP_NAME}.lnk"
    !insertmacro UnregisterScheme "secondlife"
    !insertmacro UnregisterScheme "x-grid-location-info"
    DeleteRegKey HKCU "${UNINST_KEY}"
    DeleteRegKey HKCU "${APP_KEY}"
SectionEnd

Section /o "un.Also remove my settings, chat logs and cache" UnSecData
    RMDir /r "$APPDATA\${APP_DATA}"
    RMDir /r "$LOCALAPPDATA\${APP_DATA}"
SectionEnd

Function un.RemovePreviousProgramFiles
    ClearErrors
    FileOpen $0 "$INSTDIR\uninstall_list.nsh.txt" r
    ${Do}
        FileRead $0 $1
        ${If} ${Errors}
            ${Break}
        ${EndIf}
        ${Do}
            StrCpy $2 $1 1 -1
            ${If} $2 == "$\n"
            ${OrIf} $2 == "$\r"
                StrCpy $1 $1 -1
            ${Else}
                ${Break}
            ${EndIf}
        ${Loop}
        StrCpy $3 $1 2
        StrCpy $4 $1 "" 2
        ${If} $4 == ""
            ${Continue}
        ${EndIf}
        ${If} $3 == "D "
            RMDir /r "$INSTDIR\$4"
        ${ElseIf} $3 == "F "
            Delete "$INSTDIR\$4"
        ${EndIf}
    ${Loop}
    FileClose $0
FunctionEnd

LangString DESC_UnSecMain ${LANG_ENGLISH} "Remove the ${APP_NAME} program files, shortcuts and uninstall entry."
LangString DESC_UnSecData ${LANG_ENGLISH} "Also delete %APPDATA%\${APP_DATA} (settings, saved logins, chat transcripts) and cache."
!insertmacro MUI_UNFUNCTION_DESCRIPTION_BEGIN
    !insertmacro MUI_DESCRIPTION_TEXT ${UnSecMain} $(DESC_UnSecMain)
    !insertmacro MUI_DESCRIPTION_TEXT ${UnSecData} $(DESC_UnSecData)
!insertmacro MUI_UNFUNCTION_DESCRIPTION_END
