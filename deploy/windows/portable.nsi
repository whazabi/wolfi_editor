Unicode true
Name "Wolfi Editor"
OutFile "${OUTPUT_FILE}"
RequestExecutionLevel user
SilentInstall silent
SetCompressor /SOLID lzma
CRCCheck force

!include "x64.nsh"

Section
    ${IfNot} ${RunningX64}
        MessageBox MB_OK|MB_ICONSTOP "Wolfi Editor requires 64-bit Windows."
        SetErrorLevel 1
        Quit
    ${EndIf}

    ClearErrors
    InitPluginsDir
    StrCmp $PLUGINSDIR "" extractionFailed
    SetOutPath "$PLUGINSDIR"
    IfErrors extractionFailed
    SetOverwrite on
    File /r "${PAYLOAD_DIR}\*"
    IfErrors extractionFailed

    # OpenUSD can read this before the editor's main function runs.
    ClearErrors
    ReadEnvStr $0 "HGI_ENABLE_VULKAN"
    ${If} $0 == ""
        System::Call 'kernel32::SetEnvironmentVariableW(w "HGI_ENABLE_VULKAN", w "1") i.r0'
        ${If} $0 == 0
            Goto launchFailed
        ${EndIf}
    ${EndIf}

    # Match the usual working directory when the EXE is opened in Explorer.
    # Leaving the temporary directory also allows NSIS to remove it on exit.
    SetOutPath "$EXEDIR"
    ClearErrors
    ExecWait '"$PLUGINSDIR\bin\wolfi-editor.exe"' $0
    IfErrors launchFailed
    ${If} $0 != 0
        MessageBox MB_OK|MB_ICONSTOP "Wolfi Editor exited with code $0."
    ${EndIf}
    SetErrorLevel $0
    Goto done

extractionFailed:
    SetOutPath "$EXEDIR"
    MessageBox MB_OK|MB_ICONSTOP "Wolfi Editor could not unpack its files. Check the available space and access to your temporary directory."
    SetErrorLevel 1
    Goto done

launchFailed:
    SetOutPath "$EXEDIR"
    MessageBox MB_OK|MB_ICONSTOP "Wolfi Editor could not start. Check that the Vulkan GPU driver is installed."
    SetErrorLevel 1

done:
SectionEnd
