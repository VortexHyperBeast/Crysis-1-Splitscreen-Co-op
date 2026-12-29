; x64: each function jumps to the one in Windows' avifil32.dll (Real in start.cpp, same order as names.inc).
EXTERN Real:QWORD
.code
Pass_AVIBuildFilter PROC
    jmp QWORD PTR [Real + 0]
Pass_AVIBuildFilter ENDP
Pass_AVIBuildFilterA PROC
    jmp QWORD PTR [Real + 8]
Pass_AVIBuildFilterA ENDP
Pass_AVIBuildFilterW PROC
    jmp QWORD PTR [Real + 16]
Pass_AVIBuildFilterW ENDP
Pass_AVIClearClipboard PROC
    jmp QWORD PTR [Real + 24]
Pass_AVIClearClipboard ENDP
Pass_AVIFileAddRef PROC
    jmp QWORD PTR [Real + 32]
Pass_AVIFileAddRef ENDP
Pass_AVIFileCreateStream PROC
    jmp QWORD PTR [Real + 40]
Pass_AVIFileCreateStream ENDP
Pass_AVIFileCreateStreamA PROC
    jmp QWORD PTR [Real + 48]
Pass_AVIFileCreateStreamA ENDP
Pass_AVIFileCreateStreamW PROC
    jmp QWORD PTR [Real + 56]
Pass_AVIFileCreateStreamW ENDP
Pass_AVIFileEndRecord PROC
    jmp QWORD PTR [Real + 64]
Pass_AVIFileEndRecord ENDP
Pass_AVIFileExit PROC
    jmp QWORD PTR [Real + 72]
Pass_AVIFileExit ENDP
Pass_AVIFileGetStream PROC
    jmp QWORD PTR [Real + 80]
Pass_AVIFileGetStream ENDP
Pass_AVIFileInfo PROC
    jmp QWORD PTR [Real + 88]
Pass_AVIFileInfo ENDP
Pass_AVIFileInfoA PROC
    jmp QWORD PTR [Real + 96]
Pass_AVIFileInfoA ENDP
Pass_AVIFileInfoW PROC
    jmp QWORD PTR [Real + 104]
Pass_AVIFileInfoW ENDP
Pass_AVIFileInit PROC
    jmp QWORD PTR [Real + 112]
Pass_AVIFileInit ENDP
Pass_AVIFileOpen PROC
    jmp QWORD PTR [Real + 120]
Pass_AVIFileOpen ENDP
Pass_AVIFileOpenA PROC
    jmp QWORD PTR [Real + 128]
Pass_AVIFileOpenA ENDP
Pass_AVIFileOpenW PROC
    jmp QWORD PTR [Real + 136]
Pass_AVIFileOpenW ENDP
Pass_AVIFileReadData PROC
    jmp QWORD PTR [Real + 144]
Pass_AVIFileReadData ENDP
Pass_AVIFileRelease PROC
    jmp QWORD PTR [Real + 152]
Pass_AVIFileRelease ENDP
Pass_AVIFileWriteData PROC
    jmp QWORD PTR [Real + 160]
Pass_AVIFileWriteData ENDP
Pass_AVIGetFromClipboard PROC
    jmp QWORD PTR [Real + 168]
Pass_AVIGetFromClipboard ENDP
Pass_AVIMakeCompressedStream PROC
    jmp QWORD PTR [Real + 176]
Pass_AVIMakeCompressedStream ENDP
Pass_AVIMakeFileFromStreams PROC
    jmp QWORD PTR [Real + 184]
Pass_AVIMakeFileFromStreams ENDP
Pass_AVIMakeStreamFromClipboard PROC
    jmp QWORD PTR [Real + 192]
Pass_AVIMakeStreamFromClipboard ENDP
Pass_AVIPutFileOnClipboard PROC
    jmp QWORD PTR [Real + 200]
Pass_AVIPutFileOnClipboard ENDP
Pass_AVISave PROC
    jmp QWORD PTR [Real + 208]
Pass_AVISave ENDP
Pass_AVISaveA PROC
    jmp QWORD PTR [Real + 216]
Pass_AVISaveA ENDP
Pass_AVISaveOptions PROC
    jmp QWORD PTR [Real + 224]
Pass_AVISaveOptions ENDP
Pass_AVISaveOptionsFree PROC
    jmp QWORD PTR [Real + 232]
Pass_AVISaveOptionsFree ENDP
Pass_AVISaveV PROC
    jmp QWORD PTR [Real + 240]
Pass_AVISaveV ENDP
Pass_AVISaveVA PROC
    jmp QWORD PTR [Real + 248]
Pass_AVISaveVA ENDP
Pass_AVISaveVW PROC
    jmp QWORD PTR [Real + 256]
Pass_AVISaveVW ENDP
Pass_AVISaveW PROC
    jmp QWORD PTR [Real + 264]
Pass_AVISaveW ENDP
Pass_AVIStreamAddRef PROC
    jmp QWORD PTR [Real + 272]
Pass_AVIStreamAddRef ENDP
Pass_AVIStreamBeginStreaming PROC
    jmp QWORD PTR [Real + 280]
Pass_AVIStreamBeginStreaming ENDP
Pass_AVIStreamCreate PROC
    jmp QWORD PTR [Real + 288]
Pass_AVIStreamCreate ENDP
Pass_AVIStreamEndStreaming PROC
    jmp QWORD PTR [Real + 296]
Pass_AVIStreamEndStreaming ENDP
Pass_AVIStreamFindSample PROC
    jmp QWORD PTR [Real + 304]
Pass_AVIStreamFindSample ENDP
Pass_AVIStreamGetFrame PROC
    jmp QWORD PTR [Real + 312]
Pass_AVIStreamGetFrame ENDP
Pass_AVIStreamGetFrameClose PROC
    jmp QWORD PTR [Real + 320]
Pass_AVIStreamGetFrameClose ENDP
Pass_AVIStreamGetFrameOpen PROC
    jmp QWORD PTR [Real + 328]
Pass_AVIStreamGetFrameOpen ENDP
Pass_AVIStreamInfo PROC
    jmp QWORD PTR [Real + 336]
Pass_AVIStreamInfo ENDP
Pass_AVIStreamInfoA PROC
    jmp QWORD PTR [Real + 344]
Pass_AVIStreamInfoA ENDP
Pass_AVIStreamInfoW PROC
    jmp QWORD PTR [Real + 352]
Pass_AVIStreamInfoW ENDP
Pass_AVIStreamLength PROC
    jmp QWORD PTR [Real + 360]
Pass_AVIStreamLength ENDP
Pass_AVIStreamOpenFromFile PROC
    jmp QWORD PTR [Real + 368]
Pass_AVIStreamOpenFromFile ENDP
Pass_AVIStreamOpenFromFileA PROC
    jmp QWORD PTR [Real + 376]
Pass_AVIStreamOpenFromFileA ENDP
Pass_AVIStreamOpenFromFileW PROC
    jmp QWORD PTR [Real + 384]
Pass_AVIStreamOpenFromFileW ENDP
Pass_AVIStreamRead PROC
    jmp QWORD PTR [Real + 392]
Pass_AVIStreamRead ENDP
Pass_AVIStreamReadData PROC
    jmp QWORD PTR [Real + 400]
Pass_AVIStreamReadData ENDP
Pass_AVIStreamReadFormat PROC
    jmp QWORD PTR [Real + 408]
Pass_AVIStreamReadFormat ENDP
Pass_AVIStreamRelease PROC
    jmp QWORD PTR [Real + 416]
Pass_AVIStreamRelease ENDP
Pass_AVIStreamSampleToTime PROC
    jmp QWORD PTR [Real + 424]
Pass_AVIStreamSampleToTime ENDP
Pass_AVIStreamSetFormat PROC
    jmp QWORD PTR [Real + 432]
Pass_AVIStreamSetFormat ENDP
Pass_AVIStreamStart PROC
    jmp QWORD PTR [Real + 440]
Pass_AVIStreamStart ENDP
Pass_AVIStreamTimeToSample PROC
    jmp QWORD PTR [Real + 448]
Pass_AVIStreamTimeToSample ENDP
Pass_AVIStreamWrite PROC
    jmp QWORD PTR [Real + 456]
Pass_AVIStreamWrite ENDP
Pass_AVIStreamWriteData PROC
    jmp QWORD PTR [Real + 464]
Pass_AVIStreamWriteData ENDP
Pass_CreateEditableStream PROC
    jmp QWORD PTR [Real + 472]
Pass_CreateEditableStream ENDP
Pass_DllCanUnloadNow PROC
    jmp QWORD PTR [Real + 480]
Pass_DllCanUnloadNow ENDP
Pass_DllGetClassObject PROC
    jmp QWORD PTR [Real + 488]
Pass_DllGetClassObject ENDP
Pass_EditStreamClone PROC
    jmp QWORD PTR [Real + 496]
Pass_EditStreamClone ENDP
Pass_EditStreamCopy PROC
    jmp QWORD PTR [Real + 504]
Pass_EditStreamCopy ENDP
Pass_EditStreamCut PROC
    jmp QWORD PTR [Real + 512]
Pass_EditStreamCut ENDP
Pass_EditStreamPaste PROC
    jmp QWORD PTR [Real + 520]
Pass_EditStreamPaste ENDP
Pass_EditStreamSetInfo PROC
    jmp QWORD PTR [Real + 528]
Pass_EditStreamSetInfo ENDP
Pass_EditStreamSetInfoA PROC
    jmp QWORD PTR [Real + 536]
Pass_EditStreamSetInfoA ENDP
Pass_EditStreamSetInfoW PROC
    jmp QWORD PTR [Real + 544]
Pass_EditStreamSetInfoW ENDP
Pass_EditStreamSetName PROC
    jmp QWORD PTR [Real + 552]
Pass_EditStreamSetName ENDP
Pass_EditStreamSetNameA PROC
    jmp QWORD PTR [Real + 560]
Pass_EditStreamSetNameA ENDP
Pass_EditStreamSetNameW PROC
    jmp QWORD PTR [Real + 568]
Pass_EditStreamSetNameW ENDP
END
