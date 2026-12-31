; Pure pass-through x64 jump stubs for every export of System32\winmm.dll (generated from dumpbin /exports).
EXTERN g_realWinmmFns:QWORD
EXTERN fv_resolve_winmm_exports:PROC

.code

fv_slow_resolve PROC
    sub rsp, 98h
    mov [rsp+20h], rcx
    mov [rsp+28h], rdx
    mov [rsp+30h], r8
    mov [rsp+38h], r9
    mov [rsp+40h], rax
    movdqu [rsp+50h], xmm0
    movdqu [rsp+60h], xmm1
    movdqu [rsp+70h], xmm2
    movdqu [rsp+80h], xmm3
    call fv_resolve_winmm_exports
    mov rcx, [rsp+20h]
    mov rdx, [rsp+28h]
    mov r8,  [rsp+30h]
    mov r9,  [rsp+38h]
    mov rax, [rsp+40h]
    movdqu xmm0, [rsp+50h]
    movdqu xmm1, [rsp+60h]
    movdqu xmm2, [rsp+70h]
    movdqu xmm3, [rsp+80h]
    add rsp, 98h
    lea r10, g_realWinmmFns
    mov r10, [r10 + rax*8]
    test r10, r10
    jz fail_ret
    jmp r10
fail_ret:
    xor eax, eax
    ret
fv_slow_resolve ENDP

MAKE_STUB MACRO name, idx
PUBLIC fv_stub_&name
fv_stub_&name PROC
    lea r10, g_realWinmmFns
    mov r10, [r10 + idx*8]
    test r10, r10
    jz slow_&name
    jmp r10
slow_&name:
    mov eax, idx
    jmp fv_slow_resolve
fv_stub_&name ENDP
ENDM

MAKE_STUB ord2, 0
MAKE_STUB mciExecute, 1
MAKE_STUB CloseDriver, 2
MAKE_STUB DefDriverProc, 3
MAKE_STUB DriverCallback, 4
MAKE_STUB DrvGetModuleHandle, 5
MAKE_STUB GetDriverModuleHandle, 6
MAKE_STUB OpenDriver, 7
MAKE_STUB PlaySound, 8
MAKE_STUB PlaySoundA, 9
MAKE_STUB PlaySoundW, 10
MAKE_STUB SendDriverMessage, 11
MAKE_STUB WOWAppExit, 12
MAKE_STUB auxGetDevCapsA, 13
MAKE_STUB auxGetDevCapsW, 14
MAKE_STUB auxGetNumDevs, 15
MAKE_STUB auxGetVolume, 16
MAKE_STUB auxOutMessage, 17
MAKE_STUB auxSetVolume, 18
MAKE_STUB joyConfigChanged, 19
MAKE_STUB joyGetDevCapsA, 20
MAKE_STUB joyGetDevCapsW, 21
MAKE_STUB joyGetNumDevs, 22
MAKE_STUB joyGetPos, 23
MAKE_STUB joyGetPosEx, 24
MAKE_STUB joyGetThreshold, 25
MAKE_STUB joyReleaseCapture, 26
MAKE_STUB joySetCapture, 27
MAKE_STUB joySetThreshold, 28
MAKE_STUB mciDriverNotify, 29
MAKE_STUB mciDriverYield, 30
MAKE_STUB mciFreeCommandResource, 31
MAKE_STUB mciGetCreatorTask, 32
MAKE_STUB mciGetDeviceIDA, 33
MAKE_STUB mciGetDeviceIDFromElementIDA, 34
MAKE_STUB mciGetDeviceIDFromElementIDW, 35
MAKE_STUB mciGetDeviceIDW, 36
MAKE_STUB mciGetDriverData, 37
MAKE_STUB mciGetErrorStringA, 38
MAKE_STUB mciGetErrorStringW, 39
MAKE_STUB mciGetYieldProc, 40
MAKE_STUB mciLoadCommandResource, 41
MAKE_STUB mciSendCommandA, 42
MAKE_STUB mciSendCommandW, 43
MAKE_STUB mciSendStringA, 44
MAKE_STUB mciSendStringW, 45
MAKE_STUB mciSetDriverData, 46
MAKE_STUB mciSetYieldProc, 47
MAKE_STUB midiConnect, 48
MAKE_STUB midiDisconnect, 49
MAKE_STUB midiInAddBuffer, 50
MAKE_STUB midiInClose, 51
MAKE_STUB midiInGetDevCapsA, 52
MAKE_STUB midiInGetDevCapsW, 53
MAKE_STUB midiInGetErrorTextA, 54
MAKE_STUB midiInGetErrorTextW, 55
MAKE_STUB midiInGetID, 56
MAKE_STUB midiInGetNumDevs, 57
MAKE_STUB midiInMessage, 58
MAKE_STUB midiInOpen, 59
MAKE_STUB midiInPrepareHeader, 60
MAKE_STUB midiInReset, 61
MAKE_STUB midiInStart, 62
MAKE_STUB midiInStop, 63
MAKE_STUB midiInUnprepareHeader, 64
MAKE_STUB midiOutCacheDrumPatches, 65
MAKE_STUB midiOutCachePatches, 66
MAKE_STUB midiOutClose, 67
MAKE_STUB midiOutGetDevCapsA, 68
MAKE_STUB midiOutGetDevCapsW, 69
MAKE_STUB midiOutGetErrorTextA, 70
MAKE_STUB midiOutGetErrorTextW, 71
MAKE_STUB midiOutGetID, 72
MAKE_STUB midiOutGetNumDevs, 73
MAKE_STUB midiOutGetVolume, 74
MAKE_STUB midiOutLongMsg, 75
MAKE_STUB midiOutMessage, 76
MAKE_STUB midiOutOpen, 77
MAKE_STUB midiOutPrepareHeader, 78
MAKE_STUB midiOutReset, 79
MAKE_STUB midiOutSetVolume, 80
MAKE_STUB midiOutShortMsg, 81
MAKE_STUB midiOutUnprepareHeader, 82
MAKE_STUB midiStreamClose, 83
MAKE_STUB midiStreamOpen, 84
MAKE_STUB midiStreamOut, 85
MAKE_STUB midiStreamPause, 86
MAKE_STUB midiStreamPosition, 87
MAKE_STUB midiStreamProperty, 88
MAKE_STUB midiStreamRestart, 89
MAKE_STUB midiStreamStop, 90
MAKE_STUB mixerClose, 91
MAKE_STUB mixerGetControlDetailsA, 92
MAKE_STUB mixerGetControlDetailsW, 93
MAKE_STUB mixerGetDevCapsA, 94
MAKE_STUB mixerGetDevCapsW, 95
MAKE_STUB mixerGetID, 96
MAKE_STUB mixerGetLineControlsA, 97
MAKE_STUB mixerGetLineControlsW, 98
MAKE_STUB mixerGetLineInfoA, 99
MAKE_STUB mixerGetLineInfoW, 100
MAKE_STUB mixerGetNumDevs, 101
MAKE_STUB mixerMessage, 102
MAKE_STUB mixerOpen, 103
MAKE_STUB mixerSetControlDetails, 104
MAKE_STUB mmDrvInstall, 105
MAKE_STUB mmGetCurrentTask, 106
MAKE_STUB mmTaskBlock, 107
MAKE_STUB mmTaskCreate, 108
MAKE_STUB mmTaskSignal, 109
MAKE_STUB mmTaskYield, 110
MAKE_STUB mmioAdvance, 111
MAKE_STUB mmioAscend, 112
MAKE_STUB mmioClose, 113
MAKE_STUB mmioCreateChunk, 114
MAKE_STUB mmioDescend, 115
MAKE_STUB mmioFlush, 116
MAKE_STUB mmioGetInfo, 117
MAKE_STUB mmioInstallIOProcA, 118
MAKE_STUB mmioInstallIOProcW, 119
MAKE_STUB mmioOpenA, 120
MAKE_STUB mmioOpenW, 121
MAKE_STUB mmioRead, 122
MAKE_STUB mmioRenameA, 123
MAKE_STUB mmioRenameW, 124
MAKE_STUB mmioSeek, 125
MAKE_STUB mmioSendMessage, 126
MAKE_STUB mmioSetBuffer, 127
MAKE_STUB mmioSetInfo, 128
MAKE_STUB mmioStringToFOURCCA, 129
MAKE_STUB mmioStringToFOURCCW, 130
MAKE_STUB mmioWrite, 131
MAKE_STUB mmsystemGetVersion, 132
MAKE_STUB sndPlaySoundA, 133
MAKE_STUB sndPlaySoundW, 134
MAKE_STUB timeBeginPeriod, 135
MAKE_STUB timeEndPeriod, 136
MAKE_STUB timeGetDevCaps, 137
MAKE_STUB timeGetSystemTime, 138
MAKE_STUB timeGetTime, 139
MAKE_STUB timeKillEvent, 140
MAKE_STUB timeSetEvent, 141
MAKE_STUB waveInAddBuffer, 142
MAKE_STUB waveInClose, 143
MAKE_STUB waveInGetDevCapsA, 144
MAKE_STUB waveInGetDevCapsW, 145
MAKE_STUB waveInGetErrorTextA, 146
MAKE_STUB waveInGetErrorTextW, 147
MAKE_STUB waveInGetID, 148
MAKE_STUB waveInGetNumDevs, 149
MAKE_STUB waveInGetPosition, 150
MAKE_STUB waveInMessage, 151
MAKE_STUB waveInOpen, 152
MAKE_STUB waveInPrepareHeader, 153
MAKE_STUB waveInReset, 154
MAKE_STUB waveInStart, 155
MAKE_STUB waveInStop, 156
MAKE_STUB waveInUnprepareHeader, 157
MAKE_STUB waveOutBreakLoop, 158
MAKE_STUB waveOutClose, 159
MAKE_STUB waveOutGetDevCapsA, 160
MAKE_STUB waveOutGetDevCapsW, 161
MAKE_STUB waveOutGetErrorTextA, 162
MAKE_STUB waveOutGetErrorTextW, 163
MAKE_STUB waveOutGetID, 164
MAKE_STUB waveOutGetNumDevs, 165
MAKE_STUB waveOutGetPitch, 166
MAKE_STUB waveOutGetPlaybackRate, 167
MAKE_STUB waveOutGetPosition, 168
MAKE_STUB waveOutGetVolume, 169
MAKE_STUB waveOutMessage, 170
MAKE_STUB waveOutOpen, 171
MAKE_STUB waveOutPause, 172
MAKE_STUB waveOutPrepareHeader, 173
MAKE_STUB waveOutReset, 174
MAKE_STUB waveOutRestart, 175
MAKE_STUB waveOutSetPitch, 176
MAKE_STUB waveOutSetPlaybackRate, 177
MAKE_STUB waveOutSetVolume, 178
MAKE_STUB waveOutUnprepareHeader, 179
MAKE_STUB waveOutWrite, 180

END
