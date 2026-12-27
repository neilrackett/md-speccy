; Firmware loader from cartridge
; (C) 2023-2025 by Diego Parrilla
; License: GPL v3

; Some technical info about the header format https://www.atari-forum.com/viewtopic.php?t=14086

; $FA0000 - CA_MAGIC. Magic number, always $abcdef42 for ROM cartridge. There is a special magic number for testing: $fa52235f.
; $FA0004 - CA_NEXT. Address of next program in cartridge, or 0 if no more.
; $FA0008 - CA_INIT. Address of optional init. routine. See below for details.
; $FA000C - CA_RUN. Address of program start. All optional inits are done before. This is required only if program runs under GEMDOS.
; $FA0010 - CA_TIME. File's time stamp. In GEMDOS format.
; $FA0012 - CA_DATE. File's date stamp. In GEMDOS format.
; $FA0014 - CA_SIZE. Lenght of app. in bytes. Not really used.
; $FA0018 - CA_NAME. DOS/TOS filename 8.3 format. Terminated with 0 .

; CA_INIT holds address of optional init. routine. Bits 24-31 aren't used for addressing, and ensure in which moment by system init prg. will be initialized and/or started. Bits have following meanings, 1 means execution:
; bit 24: Init. or start of cartridge SW after succesfull HW init. System variables and vectors are set, screen is set, Interrupts are disabled - level 7.
; bit 25: As by bit 24, but right after enabling interrupts on level 3. Before GEMDOS init.
; bit 26: System init is done until setting screen resolution. Otherwise as bit 24.
; bit 27: After GEMDOS init. Before booting from disks.
; bit 28: -
; bit 29: Program is desktop accessory - ACC .	 
; bit 30: TOS application .
; bit 31: TTP

ROM4_ADDR			equ $FA0000

; Shared 64 KB region layout (must match rp/src/include/cart_shared.h).
;
;   $FA0000  CARTRIDGE			m68k header + code (max 16 KB)
;   $FA4000  CMD_MAGIC_SENTINEL_ADDR	4 B
;   $FA4004  RANDOM_TOKEN_ADDR		4 B  (legacy / unused)
;   $FA4008  RANDOM_TOKEN_SEED_ADDR	4 B  (legacy / unused)
;   $FA400C  FB_FRAME_COUNTER_ADDR	4 B
;   $FA4010  SHARED_VARIABLES		240 B (60 x 4-byte slots, app-free).
;   $FA4100  AUDIO_BUFFER_ADDR		1 KB
;   $FA4500  APP_FREE_ADDR		22.75 KB, ends at FRAMEBUFFER. Starts
;					with the AY block, the TT speaker and
;					the border colour (userfw.s); the RP
;					keeps buffers of its own from $FA4800
;   $FAA000  FRAMEBUFFER_ADDR		24576 B (the 256x192 picture, 4bpp,
;					flush at top)
;   $FAFFFF  end of region

CARTRIDGE_CODE_SIZE	equ $4000	; 16 KB max for cartridge header + code + fbdrv
SHARED_BLOCK_ADDR	equ (ROM4_ADDR + CARTRIDGE_CODE_SIZE)		; $FA4000
CMD_MAGIC_SENTINEL_ADDR	equ SHARED_BLOCK_ADDR				; $FA4000

; 16-entry ST palette slot (Epic 5). 32 bytes of 16-bit palette
; words published by the RP, applied to $FFFF8240..$FFFF825E by
; userfw_vbl_loop. Slot 12 of SHARED_VARIABLES (offset +$30).
PALETTE_ADDR		equ (SHARED_BLOCK_ADDR + $40)			; $FA4040
PALETTE_SIZE		equ 32						; 16 words

FRAMEBUFFER_SIZE	equ 24576	; 256x192 (4bpp): the picture without its border
FRAMEBUFFER_ADDR	equ (ROM4_ADDR + $10000 - FRAMEBUFFER_SIZE)	; $FAA000

; Audio sample buffer (256 bytes). YM ch A 4-bit DAC nibbles, one
; byte per sample. Read sequentially by the m68k Timer-B IRQ handler
; in userfw.s; filled by RP-side audio.c with log-LUT-mapped samples.
AUDIO_BUFFER_ADDR	equ (SHARED_BLOCK_ADDR + $100)			; $FA4100
AUDIO_BUFFER_SIZE	equ 1024
AUDIO_BUFFER_END	equ (AUDIO_BUFFER_ADDR + AUDIO_BUFFER_SIZE)	; $FA4500

; APP_FREE starts after the audio buffer.
APP_FREE_ADDR		equ AUDIO_BUFFER_END				; $FA4500
FBDRV_ADDR		equ (ROM4_ADDR + $2000)				; $FA2000 (MOVEM loop cart->ST screen copy)

; Transitional: the pre-Story-1.2 boot UI fills only the first 8000 bytes
; of the framebuffer with a 1bpp u8g2 image, and the .print_loop_low
; copy loop below expands that mono buffer to fit the 32000-byte ST
; screen. Story 1.2.6+ replaces that loop with the native 4bpp fbdrv
; copy and this constant goes away.
MONO_UI_BUFFER_SIZE	equ 8000

; User firmware entry point. The cartridge image places userfw.s at
; offset $0800 of BOOT.BIN via target/atarist/src/userfw.ld; main.s
; gets the first 2 KB ($0000..$07FF), userfw gets the next 6 KB
; ($0800..$1FFF), and fbdrv.s occupies the rest of the 16 KB cart
; budget ($2000..$3FFF). The CARTRIDGE_CODE_SIZE = 16 KB cap covers all.
USERFW			equ (ROM4_ADDR + $800)				; $FA0800

SCREEN_SIZE			equ (-4096)	; Use the memory before the screen memory to store the copied code

; Started from the desktop (cart_run), userfw runs on a stack of its own
; just below its first screen page, and the memory from DESK_LOW to
; DESK_TOP has to be the program's own. Must match userfw.s: the pages
; are $70000 and $78000, and its state is in page A's tail.
DESK_LOW			equ $6F000	; the stack's 4 KB, then the pages
DESK_STACK			equ $70000	; the stack's top
DESK_TOP			equ $80000	; the end of page B
DESK_MARGIN			equ 256		; kept clear under the TPA's end, where GEMDOS started the stack
PRE_RESET_WAIT		equ $FFFFF

; If 1, the display will not use the framebuffer and will write directly to the
; display memory. This is useful to reduce the memory usage in the rp2040
; When not using the framebuffer, the endianness swap must be done in the atari ST
DISPLAY_BYPASS_FRAMEBUFFER 	equ 1

CMD_NOP				equ 0		; No operation command
CMD_RESET			equ 1		; Reset command
CMD_BOOT_GEM		equ 2		; Boot GEM command
CMD_TERMINAL		equ 3		; Terminal command
CMD_START			equ 4		; Hand control to the user firmware (USERFW)

_conterm			equ $484	; Conterm device number


; Constants needed for the commands
RANDOM_TOKEN_ADDR:        equ (CMD_MAGIC_SENTINEL_ADDR + 4)  ; $FA4004
RANDOM_TOKEN_SEED_ADDR:   equ (RANDOM_TOKEN_ADDR + 4)        ; $FA4008
; $FA400C: Framebuffer dirty-frame counter slot. Unused (the blit runs
; every VBL); kept so the shared-region layout doesn't move.
FB_FRAME_COUNTER_ADDR:    equ (RANDOM_TOKEN_SEED_ADDR + 4)   ; $FA400C
RANDOM_TOKEN_POST_WAIT:   equ $1                             ; Wait cycles after the RNG is ready
COMMAND_TIMEOUT           equ $0000FFFF                      ; Timeout for the command
COMMAND_WRITE_TIMEOUT     equ COMMAND_TIMEOUT                ; Timeout for write commands

SHARED_VARIABLES:         equ (FB_FRAME_COUNTER_ADDR + 4)    ; $FA4010 (60 indexed 4-byte slots, app-free)

ROMCMD_START_ADDR:        equ $FB0000					  ; We are going to use ROM3 address
CMD_MAGIC_NUMBER    	  equ ($ABCD) 					  ; Magic number header to identify a command
CMD_RETRIES_COUNT	  	  equ 3							  ; Number of retries for the command
CMD_SET_SHARED_VAR		  equ 1							  ; This is a fake command to set the shared variables
														  ; Used to store the system settings
; App commands for the terminal
APP_TERMINAL 				equ $0 ; The terminal app

; App terminal commands
APP_TERMINAL_START   		equ $0 ; Start terminal command
APP_TERMINAL_KEYSTROKE 		equ $1 ; Keystroke command

_dskbufp                equ $4c6                            ; Address of the disk buffer pointer


	include inc/sidecart_macros.s
	include inc/tos.s



; Macros
; XBIOS Vsync wait
vsync_wait          macro
					move.w #37,-(sp)
					trap #14
					addq.l #2,sp
                    endm    

; XBIOS GetRez
; Return the current screen resolution in D0
get_rez				macro
					move.w #4,-(sp)
					trap #14
					addq.l #2,sp
					endm

; Getrez for a machine that may not be an ST. TOS 4 answers Getrez with
; an ST resolution even in a Falcon's own modes (640x480 in 16 colours
; reads as 2, ST high), so on a Falcon (_VDO $0003xxxx) VsetMode(-1) is
; asked first: with STMODES (bit 7) clear the mode is not an ST one, and
; this returns 3, which no ST mode is, so it gets switched to low res.
; Otherwise it is Getrez. Result in D0; uses D0-D2/A0-A2 like any XBIOS
; call. Supervisor mode only: it reads the cookie jar pointer at $5A0.
get_rez_checked		macro
					move.l $5a0.w, d0	; _p_cookies
					beq.s .\@getrez		; no cookie jar: an ST
					move.l d0, a0
.\@find_vdo:
					move.l (a0)+, d0
					beq.s .\@getrez		; end of the jar, no _VDO
					cmp.l #'_VDO', d0
					beq.s .\@found_vdo
					addq.l #4, a0
					bra.s .\@find_vdo
.\@found_vdo:
					cmp.w #3, (a0)		; $0003xxxx: Falcon VIDEL
					bne.s .\@getrez
					move.w #-1, -(sp)
					move.w #88, -(sp)	; XBIOS VsetMode(-1): read the mode
					trap #14
					addq.l #4, sp
					btst #7, d0			; STMODES: an ST mode, Getrez is right
					bne.s .\@getrez
					moveq #3, d0		; a Falcon mode of its own
					bra.s .\@done
.\@getrez:
					get_rez
.\@done:
					endm

; XBIOS Setscreen, resolution only: switch to low res and leave both
; screen addresses alone. The picture is 320x200 in 16 colours, four
; bitplanes. An ST is in low or high res when the cartridge starts, but
; a TT starts in the resolution saved in its NVRAM, and in TT medium the
; 32000 bytes land in the top fifth of the screen, two rows to a line.
set_lowres			macro
					move.w #0,-(sp)			; rez 0 = low
					move.l #-1,-(sp)		; physical screen unchanged
					move.l #-1,-(sp)		; logical screen unchanged
					move.w #5,-(sp)			; XBIOS Setscreen
					trap #14
					lea 12(sp),sp
					endm

; XBIOS Get Screen Base
; Return the screen memory address in D0
get_screen_base		macro
					move.w #2,-(sp)
					trap #14
					addq.l #2,sp
					endm

; Either Shift key held: Z clear if so. "Held", not "pressed": a single
; look at the keys, now.
test_shift_keys		macro
					move.w #-1, -(sp)			; Read all key status
					move.w #$b, -(sp)			; BIOS Get shift key status
					trap #13
					addq.l #4,sp
					andi.w #3, d0				; Right (bit 0) or left (bit 1)
					endm

; Check the keys pressed. Unused, as is check_commands: send_sync needs
; inc/sidecart_functions.s, which main.s no longer includes.
check_keys			macro

					gemdos	Cconis,2		; Check if a key is pressed
					tst.l d0
					beq .\@no_key

					gemdos	Cnecin,2		; Read the key pressed

					cmp.b #27, d0		; Check if the key is ESC
					beq .\@esc_key	; If it is, send terminal command

					move.l d0, d3
					send_sync APP_TERMINAL_KEYSTROKE, 4

					bra .\@no_key
.\@esc_key:
					send_sync APP_TERMINAL_START, 0

.\@no_key:

					endm

check_commands		macro
					move.l CMD_MAGIC_SENTINEL_ADDR, d6	; Store in the D6 register the remote command value
					cmp.l #CMD_TERMINAL, d6		; Check if the command is a terminal command
					bne.s .\@check_reset

					; Check the keys for the terminal emulation
					check_keys
					bra .\@bypass
.\@check_reset:
					cmp.l #CMD_RESET, d6		; Check if the command is a reset
					beq .reset					; If it is, reset the computer
					cmp.l #CMD_BOOT_GEM, d6		; Check if the command is to boot GEM
					beq boot_gem				; If it is, boot GEM
					cmp.l #CMD_START, d6		; Check if the command hands over to USERFW
					beq rom_function			; If it is, jump to the user firmware dispatcher

					; If we are here, the command is a NOP
					; If the command is a NOP, check the shift keys to bypass the command
					check_keys
.\@bypass:
					endm

	section

;Rom cartridge
; The cartridge image (header + code below) MUST fit in
; CARTRIDGE_CODE_SIZE = $4000 (16 KB). The hard limit is enforced by
; target/atarist/build.sh after vlink emits BOOT.BIN; any direct vasm /
; vlink invocation that bypasses the build script is unchecked, so keep
; an eye on BOOT.BIN's size when iterating outside ./build.sh.

	org ROM4_ADDR

; One entry carries both jobs: CA_INIT (bit 27) autostarts it at boot, and
; CA_RUN is what the desktop calls when MDSPECCY.TOS is opened from the
; cartridge's lower-case "c" drive, which lists every CA_NEXT entry by
; its CA_NAME. CA_RUN must never be 0: the desktop calls it for any entry
; the user opens, and 0 is a jsr to address 0.
	dc.l $abcdef42 					; magic number
first:
	dc.l 0							; CA_NEXT: end of chain
	dc.l $08000000 + pre_auto		; After GEMDOS init (before booting from disks)
	dc.l cart_run					; CA_RUN: opened from the desktop
	dc.w GEMDOS_TIME 				;time
	dc.w GEMDOS_DATE 				;date
	dc.l end_pre_auto - pre_auto
	dc.b "MDSPECCY.TOS",0
    even

pre_auto:
; Relocate the content of the cartridge ROM to the RAM

; Get the screen memory address to display
	get_screen_base
	move.l d0, a2

	lea SCREEN_SIZE(a2), a2		; Move to the work area just after the screen memory
	move.l a2, a3				; Save the relocation destination address in A3
	; Copy the code out of the ROM to avoid unstable behavior
    move.l #end_rom_code - start_rom_code, d6
    lea start_rom_code, a1    ; a1 points to the start of the code in ROM
    addq.l #3, d6			; round up: a size that is not a whole
    						; number of longs must not lose its tail
    lsr.w #2, d6
    subq #1, d6
.copy_rom_code:
    move.l (a1)+, (a2)+
    dbf d6, .copy_rom_code
	jmp (a3)

start_rom_code:
; We assume the screen memory address is in D0 after the get_screen_base call
	move.l d0, a6				; Save the screen memory address in A6

; Enable bconin to return shift key status
	or.b #%1000, _conterm.w

; Either Shift held skips the emulator and carries on to the desktop, in
; the resolution TOS chose. MDSPECCY.TOS starts it from there, after the
; AUTO folder, where an Xpad driver (COMpad, say) installs itself.
	test_shift_keys
	bne boot_gem

; Get the resolution of the screen. High-res (640x400 mono) is not
; supported by the framebuffer template; bail to GEM with a message
; mirroring md-sprites-demo's lowres_only branch, and so is TT high (its
; mono monitor cannot show low res). Anything else is switched to low
; res (see set_lowres and get_rez_checked).
	get_rez_checked
	cmp.w #2, d0
	beq .highres_unsupported
	cmp.w #6, d0				; TT high
	beq .highres_unsupported
	tst.w d0
	beq.s .rez_ok
	set_lowres
.rez_ok:

; Printed in low res, after the switch to it, which clears the screen.
	print banner_txt
	print msg_start_hint

; Straight into the user firmware: userfw owns the VBL loop, copying the
; cart framebuffer to the screen.
	jmp USERFW

.highres_unsupported:
	print banner_txt
	print .highres_unsupported_txt
	bra boot_gem

.highres_unsupported_txt:
	dc.b "High resolution (640x400) not supported.",$d,$a
	dc.b "Switch to low or medium res and reboot.",$d,$a
	dc.b 0
	even

.reset:
    move.l #PRE_RESET_WAIT, d6
.wait_me:
    subq.l #1, d6           ; Decrement the outer loop
    bne.s .wait_me          ; Wait for the timeout

	clr.l $420.w			; Invalidate memory system variables
	clr.l $43A.w
	clr.l $51A.w
	move.l $4.w, a0			; Now we can safely jump to the reset vector
	jmp (a0)
	nop

boot_gem:
	; If we get here, continue loading GEM
    rts

; Dispatcher for the user firmware module. Reached on CMD_START via the
; sentinel poll in check_commands. The cartridge image places userfw.s
; at offset $0800 (USERFW = $FA0800) through target/atarist/src/userfw.ld;
; main.s simply hands control over with a one-way jmp. Apps that want
; to chain multiple modules can change this to a sequence of jsr / jmp
; the same way md-drives-emulator's rom_function dispatches into
; GEMDRIVE/FLOPPYEMUL/ACSIEMUL/RTCEMUL.
rom_function:
    jmp USERFW


end_rom_code:
end_pre_auto:
	even
	dc.l 0

; CA_RUN: the desktop calls this when MDSPECCY.TOS is opened. It runs in
; place, in the cartridge: it is deliberately outside the block pre_auto
; copies below the screen.
;
; Reached from the desktop, after the AUTO folder has run, so an Xpad
; provider installed there is resident and userfw's cookie walk finds
; it, which at CA_INIT it never can. TOS starts a cartridge program as
; a process: (sp) is a return address of 0 and 4(sp) the basepage GEMDOS
; made for it, whose TPA is the largest free block. userfw takes
; DESK_LOW..DESK_TOP at fixed addresses (its stack, its two screen pages,
; its state in page A's tail), so it starts only if that memory is the
; program's own, or, on a 512 KB machine, TOS's screen above it. Anything
; else (a resident program, a RAM disk) and it says so and ends.
;
; It runs on a stack of its own: the one it is started on is the top of
; the TPA, where the pages may be. The desktop's resolution, its first 16
; colours and the mouse are put back on the menu's exit, and the program
; ends as any other does. Every way out ends with Pterm0: a plain rts
; would return to that address 0.
cart_run:
	move.l 4(sp), a4			; our basepage, before Super moves the stack

	clr.l -(sp)
	move.w #$20, -(sp)			; GEMDOS Super
	trap #1
	addq.l #6, sp
	move.l d0, d5				; the old SSP, for going back
	move.l sp, d3				; the stack GEMDOS gave us (now the SSP)

	cmp.l #DESK_TOP, phystop.w
	blo .cart_run_no_ram

	; Is the memory ours? A basepage's p_lowtpa is its own address,
	; which tells a real one from anything else that might be at 4(sp).
	move.l a4, d0
	btst #0, d0
	bne .cart_run_in_use
	cmp.l phystop.w, d0
	bhs .cart_run_in_use
	cmp.l (a4), d0				; p_lowtpa
	bne .cart_run_in_use
	cmp.l #DESK_LOW, d0
	bhi .cart_run_in_use		; the TPA starts above DESK_LOW
	move.l 4(a4), d4			; p_hitpa
	cmp.l #DESK_TOP+DESK_MARGIN, d4
	bhs.s .cart_run_ours		; the TPA covers all of it
	get_screen_base				; else the rest must be TOS's screen
	cmp.l d4, d0
	bhi .cart_run_in_use		; something lives between the two
.cart_run_ours:

	; Not on a mono monitor: the emulator needs a colour one.
	get_rez_checked
	cmp.w #2, d0
	beq .cart_run_high
	cmp.w #6, d0				; TT high
	beq .cart_run_high

	; A stack of our own, then what the desktop had, to put back.
	movea.l #DESK_STACK, sp
	move.l d3, -(sp)			; GEMDOS's stack
	move.l d5, -(sp)			; the old SSP
	get_rez
	move.w d0, -(sp)			; the desktop's Getrez
	moveq #-1, d0
	bsr cart_run_vdo
	cmp.w #3, d6
	bne.s .cart_run_no_vmode
	move.w #-1, -(sp)
	move.w #88, -(sp)			; XBIOS VsetMode(-1): a Falcon's mode
	trap #14
	addq.l #4, sp
	ext.l d0
.cart_run_no_vmode:
	move.w d0, -(sp)			; the Falcon's mode, or -1
	; Its first 16 colours: the ST's registers, and a TT's or a
	; Falcon's own, which a change of resolution may write over.
	lea -96(sp), sp
	lea $FFFF8240.w, a0
	movea.l sp, a1
	moveq #7, d0
.cart_run_save_st:
	move.l (a0)+, (a1)+
	dbra d0, .cart_run_save_st
	bsr cart_run_vdo
	cmp.w #2, d6
	bne.s .cart_run_save_falcon
	lea $FFFF8400.w, a0			; TT: 16 words
	moveq #7, d0
	bra.s .cart_run_save_more
.cart_run_save_falcon:
	cmp.w #3, d6
	bne.s .cart_run_saved
	lea $FFFF9800.w, a0			; Falcon: 16 longs
	moveq #15, d0
.cart_run_save_more:
	move.l (a0)+, (a1)+
	dbra d0, .cart_run_save_more
.cart_run_saved:

	; Low res, as the cartridge start leaves it.
	get_rez_checked
	tst.w d0
	beq.s .cart_run_low
	set_lowres
.cart_run_low:

	; The emulator. It returns when the menu's exit is chosen, with the
	; machine as TOS had it but for the screen's resolution and colours.
	jsr USERFW

	; The desktop's resolution: a Falcon's through VsetMode, an ST's or
	; a TT's through Setscreen.
	move.w 96(sp), d0			; the Falcon's mode
	cmp.w #-1, d0
	beq.s .cart_run_rez
	move.w d0, -(sp)
	move.w #88, -(sp)			; XBIOS VsetMode
	trap #14
	addq.l #4, sp
	bra.s .cart_run_rez_back
.cart_run_rez:
	move.w 96+2(sp), d0			; Getrez
	beq.s .cart_run_rez_back
	move.w d0, -(sp)
	move.l #-1, -(sp)
	move.l #-1, -(sp)
	move.w #5, -(sp)			; XBIOS Setscreen
	trap #14
	lea 12(sp), sp
.cart_run_rez_back:

	; Its colours.
	movea.l sp, a0
	lea $FFFF8240.w, a1
	moveq #7, d0
.cart_run_put_st:
	move.l (a0)+, (a1)+
	dbra d0, .cart_run_put_st
	bsr cart_run_vdo
	cmp.w #2, d6
	bne.s .cart_run_put_falcon
	lea $FFFF8400.w, a1
	moveq #7, d0
	bra.s .cart_run_put_more
.cart_run_put_falcon:
	cmp.w #3, d6
	bne.s .cart_run_put_done
	lea $FFFF9800.w, a1
	moveq #15, d0
.cart_run_put_more:
	move.l (a0)+, (a1)+
	dbra d0, .cart_run_put_more
.cart_run_put_done:

	; The mouse: userfw switched it off for the joystick.
	pea cart_run_mouse_on(pc)
	move.w #0, -(sp)			; one byte
	move.w #25, -(sp)			; XBIOS Ikbdws
	trap #14
	addq.l #8, sp

	lea 96+2+2(sp), sp			; the colours and the modes
	move.l (sp)+, d5			; the old SSP
	move.l (sp)+, sp			; GEMDOS's stack
	move.l d5, -(sp)
	move.w #$20, -(sp)			; GEMDOS Super, back to user mode
	trap #1
	addq.l #6, sp
	Pterm0

.cart_run_no_ram:
	lea msg_no_ram, a4
	bra.s .cart_run_say

.cart_run_high:
	lea msg_high_res, a4
	bra.s .cart_run_say

.cart_run_in_use:
	lea msg_in_use, a4

	; Under the banner, which says whose it is. The desktop clears the
	; screen for a .TOS program and redraws as soon as it ends, so wait
	; for the message to be read.
.cart_run_say:
	print banner_txt
	print (a4)
	print msg_press_key
	gemdos Cnecin,2
	move.l d5, -(sp)
	move.w #$20, -(sp)			; GEMDOS Super, back to user mode
	trap #1
	addq.l #6, sp
	Pterm0

; D6.w = the _VDO cookie's machine (0 an ST, 1 an STE, 2 a TT, 3 a
; Falcon); 0 with no cookie jar. Keeps every other register.
cart_run_vdo:
	move.l a0, -(sp)
	moveq #0, d6
	move.l $5a0.w, a0			; _p_cookies
	cmpa.w #0, a0
	beq.s .vdo_done
.vdo_find:
	tst.l (a0)
	beq.s .vdo_done
	cmp.l #'_VDO', (a0)
	beq.s .vdo_found
	addq.l #8, a0
	bra.s .vdo_find
.vdo_found:
	move.w 4(a0), d6
.vdo_done:
	movea.l (sp)+, a0
	rts

cart_run_mouse_on:
	dc.b $08, 0					; IKBD: relative mouse reporting
	even

; Printed under the banner (version.inc, below), every line within the
; 40 columns of low res.
msg_start_hint:
	dc.b "Hold SHIFT for the desktop",$d,$a,0
	even
msg_no_ram:
	dc.b "It needs 512 KB of RAM.",$d,$a,0
	even
msg_in_use:
	dc.b "The memory it needs is in use.",$d,$a
	dc.b "Reset to start it from the cartridge.",$d,$a,0
	even
msg_high_res:
	dc.b "It needs a colour monitor.",$d,$a,0
	even

; The boot banner: generated from version.txt by the Makefile.
	include version.inc
msg_press_key:
	dc.b "Press any key",$d,$a,0
	even
	dc.l 0