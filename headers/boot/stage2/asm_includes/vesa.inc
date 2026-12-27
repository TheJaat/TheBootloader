%ifndef _VESA_INC_
%define _VESA_INC_

; The biggest screen chosen when the EDID says no size of its own
; (ui-polish-1): 2560x1600 - the desktop scales itself past 2560x1440
; (K124). With no EDID at all: 1920x1080, the commonest monitor and VM
; window.
%define VESA_CAP_X 2560
%define VESA_CAP_Y 1600
%define VESA_NO_EDID_X 1920
%define VESA_NO_EDID_Y 1080

BITS 16

; Structure Definitions
struc VbeControllerStruct
	.Signature			resb	4
	.Version 			resw	1
	.OemNamePtr			resd 	1
	.Capabilities		resd 	1
	.ModeListPtr		resd 	1 	; List of WORDS terminated by 0xFFFF
	.Num64KBlocksMem	resw 	1
	.ReservedSpace 		resb 	492
endstruc

struc VbeModeStruct
	.Attributes 		resw 	1
	.WindowAttribsA 	resb 	1
	.WindowAttribsB		resb 	1
	.WindowGranKb 		resw 	1
	.WindowSizeKb 		resw 	1
	.WindowASegment 	resw 	1
	.WindowBSegment 	resw 	1
	.FuncPtrPosition 	resd 	1
	.BytesPerScanline 	resw 	1
	.ResolutionX		resw 	1
	.ResolutionY 		resw 	1
	.CharCellWidth 		resb 	1
	.CharCellHeight 	resb 	1
	.NumPlanes 			resb 	1
	.Bpp 				resb 	1
	.NumBanks 			resb 	1
	.MemoryModel		resb 	1
	.BankSizeKb 		resb 	1
	.MaxImagePages 		resb 	1
	.Reserved 			resb 	1
	.RedMaskSize 		resb 	1
	.RedFieldPos 		resb 	1
	.GreenMaskSize 		resb 	1
	.GreenFieldPos 		resb 	1
	.BlueMaskSize 		resb 	1
	.BlueFieldPos 		resb 	1
	.AlphaMaskSize		resb 	1
	.AlphaFieldPos 		resb 	1
	.DirectColorAttribs resb 	1
	.FrameBuffer 		resd 	1
	.Reserved1 			resd 	1
	.Reserved2 			resw 	1
	.ReservedSpace 		resb 	213
endstruc

; **************************
; VesaGetVideoModes
; IN:
; 	- ES:DI: Buffer
; OUT:
; 	- EAX: 0 for success
; **************************
VesaGetVideoModes:
	; Save state
	pushad

	; Setup for INT
	xor 	eax, eax
	mov 	ax, 0x4F00
	int 	0x10

	; Check if success
	test 	ah, ah
	jne 	.NoVesa

	cmp 	al, 0x4F
	jne 	.NoVesa

	; Yay! Go back
	popad
	;; Save in the bootheader to be passed to kernel
	mov 	dword [BootHeader + MultiBoot.VBEControllerInfo], edi
	mov 	eax, 0
	ret

	; Damniiiit
	.NoVesa:
		popad
		mov 	eax, 1
		ret

; **************************
; VesaFindBestSuitableMode
; IN:
; 	- ES:SI: List of Modes
; **************************
VesaFindBestSuitableMode:
	; Save state
	pushad

	.cLoop:
		; Null buffer
		push 	esi
		xor 	eax, eax
		mov 	edi, VesaModeInfo
		mov 	ecx, 63
		rep 	stosd
		pop 	esi

		; Load mode (the list is at FS:SI; see VesaSetup)
		mov 	cx, word [fs:si]

		; End of list? 
		cmp 	cx, 0xFFFF
		je 		.Done

		; Setup INT 
		mov 	ax, 0x4F01
		mov 	edi, VesaModeInfo
		int 	0x10

		; Did it work?
		test 	ah, ah
		jne 	.NextEntry

		cmp 	al, 0x4F
		jne 	.NextEntry

		; Obviously, worked, now lets parse
		mov 	ax, word [VesaModeInfo + VbeModeStruct.Attributes]

		; We want: supported (bit 0), color (3), graphics (4), a linear
		; framebuffer (7). Bit 1 ("extended information") is not asked
		; for: VBE 1.2 and later always give it, and a BIOS that leaves
		; it clear would lose every mode for nothing.
		and 	ax, 0x0099
		cmp 	ax, 0x0099
		jne 	.NextEntry

		; We want 32 bit modes!! ALPHA FTW
		mov 	al, byte [VesaModeInfo + VbeModeStruct.Bpp]
		cmp 	al, 0x20
		jne 	.NextEntry

		; Which size (TheTaaJ K39, K124, ui-polish-1): the screen's own -
		; its native resolution, the first detailed timing of its EDID
		; (VesaReadEdid) - if the BIOS has a 32-bit mode of exactly that
		; size. Else the biggest mode no bigger than it either way; with
		; no EDID (VMware's video BIOS gives none), the biggest no bigger
		; than VESA_NO_EDID_X x Y - a VM's window or a monitor not seen
		; is likelier that size than 1024x768, the one size chosen before
		; (the screen in a bigger black area). A flat panel shown any
		; size but its own is blurred by its own scaler; TheTaaJ scales a
		; screen of many pixels itself (gui::screen), sharp.
		mov 	ax, word [VesaModeInfo + VbeModeStruct.ResolutionX]
		mov 	bx, word [VesaModeInfo + VbeModeStruct.ResolutionY]

		; 1024x768 kept aside: the size taken if no mode is within the
		; limits (an EDID smaller than every mode).
		cmp 	ax, 0x0400
		jne 	.NotLeast
		cmp 	bx, 0x0300
		jne 	.NotLeast
		mov 	word [wLeastVesaMode], cx
		.NotLeast:

		cmp 	word [wEdidResX], 0
		je 		.NoEdid
		cmp 	ax, word [wEdidResX]
		jne 	.Within
		cmp 	bx, word [wEdidResY]
		jne 	.Within
		mov 	word [wNativeVesaMode], cx
		jmp 	.NextEntry

		.Within:
			; No bigger than the screen says, nor than the cap.
			cmp 	ax, word [wEdidResX]
			ja 		.NextEntry
			cmp 	bx, word [wEdidResY]
			ja 		.NextEntry
			cmp 	ax, VESA_CAP_X
			ja 		.NextEntry
			cmp 	bx, VESA_CAP_Y
			ja 		.NextEntry
			jmp 	.Bigger

		.NoEdid:
			cmp 	ax, VESA_NO_EDID_X
			ja 		.NextEntry
			cmp 	bx, VESA_NO_EDID_Y
			ja 		.NextEntry

		.Bigger:
			; More pixels than the best so far: the best now.
			movzx 	edx, ax
			movzx 	edi, bx
			imul 	edx, edi
			cmp 	edx, dword [dBestVesaArea]
			jbe 	.NextEntry
			mov 	dword [dBestVesaArea], edx
			mov 	word [wCurrentResX], ax
			mov 	word [wCurrentResY], bx
			mov 	word [wOptimizedVesaMode], cx

		.NextEntry:
			; Increase esi
			add 	esi, 2
			jmp 	.cLoop

	.Done:
		; None within the limits, or only ones smaller than 1024x768 (a
		; small EDID): 1024x768, as before ui-polish-1.
		cmp 	dword [dBestVesaArea], 1024 * 768
		jae 	.Native
		cmp 	word [wLeastVesaMode], 0
		je 		.Native
		mov 	ax, word [wLeastVesaMode]
		mov 	word [wOptimizedVesaMode], ax
		mov 	word [wCurrentResX], 0x0400
		mov 	word [wCurrentResY], 0x0300

	.Native:
		; The screen's own size, if a mode has it, wins.
		cmp 	word [wNativeVesaMode], 0
		je 		.Return
		mov 	ax, word [wNativeVesaMode]
		mov 	word [wOptimizedVesaMode], ax
		mov 	ax, word [wEdidResX]
		mov 	word [wCurrentResX], ax
		mov 	ax, word [wEdidResY]
		mov 	word [wCurrentResY], ax

	.Return:
		; Return
		popad
		ret

; **************************
; VesaReadEdid (TheTaaJ K39): the screen's EDID, through VBE/DDC
; (INT 10h, AX 4F15h, BL 01h: block 0, 128 bytes), and from it the
; native resolution - the first detailed timing, at byte 54: its pixel
; clock (54-55, 0 if it is not a timing), its active width (56, and
; the high four bits of 58) and height (59, and the high four of 61).
; Leaves wEdidResX/Y at 0 if there is no EDID, or no timing in it.
; **************************
VesaReadEdid:
	pushad
	push 	es
	xor 	ax, ax
	mov 	es, ax
	mov 	ax, 0x4F15
	mov 	bl, 0x01
	xor 	cx, cx
	xor 	dx, dx
	mov 	di, EdidBlock
	int 	0x10
	cmp 	ax, 0x004F
	jne 	.Done
	; The header: 00 FF FF FF FF FF FF 00.
	cmp 	dword [EdidBlock], 0xFFFFFF00
	jne 	.Done
	cmp 	dword [EdidBlock + 4], 0x00FFFFFF
	jne 	.Done
	cmp 	word [EdidBlock + 54], 0
	je 		.Done
	movzx 	ax, byte [EdidBlock + 58]
	shr 	ax, 4
	shl 	ax, 8
	mov 	al, byte [EdidBlock + 56]
	movzx 	bx, byte [EdidBlock + 61]
	shr 	bx, 4
	shl 	bx, 8
	mov 	bl, byte [EdidBlock + 59]
	test 	ax, ax
	jz 		.Done
	test 	bx, bx
	jz 		.Done
	mov 	word [wEdidResX], ax
	mov 	word [wEdidResY], bx
	.Done:
	pop 	es
	popad
	ret

; **************************
; VesaFinish
; **************************
VesaFinish:
	; Save state
	pushad

	; Make sure it is not 0
	cmp 	word [wOptimizedVesaMode], 0
	je 		.Done

	; Setup INT 
	mov 	ax, 0x4F02
	mov 	bx, word [wOptimizedVesaMode]
	or 		bx, 0x4000
	int 	0x10

	.Done:
		; Restore & Return
		popad
		ret

; **************************
; VesaSetup
; IN:
; 	- ES:DI: Buffer
; **************************
VesaSetup:
	; Save state
	pushad

	;; Print Entry Statement
	mov 	esi, szVesaSetup
	call 	PrintString16BIOS
	;call	PrintNewline		; \n

	; Setup buffer
	xor 	eax, eax
	xor 	edi, edi
	mov 	es, ax
	mov 	edi, VesaControllerInfo

	; Get controller info
	call 	VesaGetVideoModes
	test 	eax, eax
	jne 	.Fail

	; The screen's own size, if it says (TheTaaJ K39)
	call 	VesaReadEdid

	; Now parse list. ModeListPtr is a far pointer, segment:offset
	; (segment in the high word). SeaBIOS (QEMU) puts the list inside
	; our own buffer, in segment 0, so reading it as an offset in
	; segment 0 used to work; VMware's video BIOS keeps it in its ROM
	; (segment 0xC000), where that read found nothing and no mode was
	; chosen. FS holds the list's segment; ES stays 0, for the mode
	; information the BIOS writes into VesaModeInfo.
	xor 	eax, eax
	mov 	es, ax
	mov 	eax, dword [VesaControllerInfo + VbeControllerStruct.ModeListPtr]
	movzx 	esi, ax
	shr 	eax, 16
	mov 	fs, ax
	call 	VesaFindBestSuitableMode
	xor 	ax, ax
	mov 	fs, ax

	; Yay?
	cmp 	word [wOptimizedVesaMode], 0
	je 		.Fail

	; YAY!
	mov 	esi, szVesaModeSpace
	call 	PrintString16BIOS
	xor 	eax, eax
	mov 	ax, word [wCurrentResX]
	call 	PrintWordNumber
	mov 	esi, szVesaModeSeperator
	call 	PrintString16BIOS
	mov 	ax, word [wCurrentResY]
	call 	PrintWordNumber
	mov 	esi, szVesaModeEnd
	call 	PrintString16BIOS
	cmp 	word [wNativeVesaMode], 0
	je 		.NotNative
	mov 	esi, szVesaNative
	call 	PrintString16BIOS
	.NotNative:

	; Reload structure
	xor 	ecx, ecx
	mov 	ax, 0x4F01
	mov 	cx, word [wOptimizedVesaMode]
	mov 	edi, VesaModeInfo
	mov 	dword [BootHeader + MultiBoot.VBEModeInfo], edi
	mov 	dword [BootHeader + MultiBoot.VBEMode], ecx
	int 	0x10
	
	call PrintNewline	; \n

	; Restore & Return
	popad 
	ret

	.Fail:
		; Ew
		mov 	esi, sVESAFailure
		call 	PrintString16BIOS 

		; Restore & Return
		popad 
		ret


; ****************************
; Variables
; ****************************

; Strings - 0x0D (LineFeed), 0x0A (Carriage Return)
sVESAFailure					db	'VESA Failure', 0
szVesaSetup 					db 		"Retrieving Optimal Video Modes: ", 0x00
szVesaModeSpace					db 		" [", 0x00
szVesaModeSeperator				db 		"x", 0x00
szVesaModeEnd					db 		"]", 0x00
szVesaNative					db 		" the screen's own", 0x00

; Etc
wOptimizedVesaMode 				dw 		0
wCurrentResX					dw 		0
wCurrentResY 					dw 		0
; The screen's own size, from its EDID (0: not known), and the mode
; that has it (0: none).
wEdidResX						dw 		0
wEdidResY						dw 		0
wNativeVesaMode					dw 		0
; The biggest mode within the limits so far: its pixels (ui-polish-1).
dBestVesaArea					dd 		0
; A 1024x768 mode, the fallback (ui-polish-1).
wLeastVesaMode					dw 		0
EdidBlock						times 	128 db 0

; ****************************
; VBE Structures
; ****************************
VesaControllerInfo:
istruc VbeControllerStruct
	at VbeControllerStruct.Signature,			db		0, 0, 0, 0
	at VbeControllerStruct.Version, 			dw		0
	at VbeControllerStruct.OemNamePtr,			dd 		0
	at VbeControllerStruct.Capabilities,		dd 		0
	at VbeControllerStruct.ModeListPtr,			dd 		0 	; List of WORDS terminated by 0xFFFF
	at VbeControllerStruct.Num64KBlocksMem,		dw 		0
	at VbeControllerStruct.ReservedSpace,		times 	492 db 0
iend


VesaModeInfo:
istruc VbeModeStruct
	at VbeModeStruct.Attributes, 		dw 	0
	at VbeModeStruct.WindowAttribsA, 	db 	0
	at VbeModeStruct.WindowAttribsB,	db 	0
	at VbeModeStruct.WindowGranKb, 		dw 	0
	at VbeModeStruct.WindowSizeKb, 		dw 	0
	at VbeModeStruct.WindowASegment, 	dw 	0
	at VbeModeStruct.WindowBSegment, 	dw 	0
	at VbeModeStruct.FuncPtrPosition, 	dd 	0
	at VbeModeStruct.BytesPerScanline, 	dw 	0
	at VbeModeStruct.ResolutionX,		dw 	0
	at VbeModeStruct.ResolutionY, 		dw 	0
	at VbeModeStruct.CharCellWidth, 	db 	0
	at VbeModeStruct.CharCellHeight, 	db 	0
	at VbeModeStruct.NumPlanes, 		db 	0
	at VbeModeStruct.Bpp, 			    db 	0
	at VbeModeStruct.NumBanks, 		    db 	0
	at VbeModeStruct.MemoryModel,		db 	0
	at VbeModeStruct.BankSizeKb, 		db 	0
	at VbeModeStruct.MaxImagePages, 	db 	0
	at VbeModeStruct.Reserved, 		    db 	0
	at VbeModeStruct.RedMaskSize, 		db 	0
	at VbeModeStruct.RedFieldPos, 		db 	0
	at VbeModeStruct.GreenMaskSize, 	db 	0
	at VbeModeStruct.GreenFieldPos, 	db 	0
	at VbeModeStruct.BlueMaskSize, 		db 	0
	at VbeModeStruct.BlueFieldPos, 		db 	0
	at VbeModeStruct.AlphaMaskSize,		db 	0
	at VbeModeStruct.AlphaFieldPos, 	db 	0
	at VbeModeStruct.DirectColorAttribs,db 	0
	at VbeModeStruct.FrameBuffer, 		dd 	0
	at VbeModeStruct.Reserved1, 		dd 	0
	at VbeModeStruct.Reserved2, 		dw 	0
	at VbeModeStruct.ReservedSpace, 	times 	213 db 0
iend

modes_list:
	times 256 dw 0  ; Space to store up to 256 mode numbers
;VesaModeCount:
;	dw 0		; Keep track of the number of modes

struc VesaModeEntry
	.ModeID			resw 1
	.HorizontalResolution	resw 1
	.VerticalResolution	resw 1
endstruc

%define MAX_VESA_MODES 256
%define VesaModeEntry_size 6

VesaModeBuffer resb VesaModeEntry_size * 256
VesaModeCount resw 1


%endif
