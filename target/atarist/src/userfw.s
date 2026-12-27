; userfw.s -- user firmware module.
;
; Entry point: USERFW ($FA0800), reached from main.s either directly
; (early-boot fast path) or via the rom_function dispatcher when the
; RP issues CMD_START.
;
; Pipeline (per VBL):
;   1. Custom VBL handler at $70 (installed once at boot) wakes the
;      main loop by clearing a flag in ST RAM. We DON'T use XBIOS
;      Vsync (trap #14, #37) -- that trips through TOS's GEMDOS-aware
;      dispatch and adds latency / jitter.
;   2. Copy the RP-published palette to the shifter. There is no
;      dirty-frame skip: the blit below runs every VBL.
;   3. Copy the cart framebuffer ($FAA000), the 256x192 picture, into
;      the middle of the hidden ST screen page (UFW_SCREEN_PAGE). The
;      copy is a pure 68000 CPU MOVEM burst expanded inline via
;      FBDRV_INLINE -- same code on plain ST / STE / MegaSTE / TT /
;      Falcon (no _MCH cookie dispatch, no STE blitter path).
;   4. Flip the video base to the screen we just wrote.
;   5. Toggle UFW_SCREEN_PAGE between SCREEN_A and SCREEN_B for the
;      next frame, and tell the RP the framebuffer is free.
;   6. Fill the border round the picture just written, if that page's is
;      not the Spectrum's border colour already (ufw_border).
;   7. Poll CMD_MAGIC_SENTINEL_ADDR ($FA4000). The RP-side IKBD demux
;      writes CMD_BOOT_GEM there when it decodes an ESC press. On
;      match, restore vectors / MFP / VBL / screen base and rts back
;      to the cartridge dispatcher.
;
; IRQ ownership: TOS's HBL ($68), Timer-A/B/C/D
; ($134/$120/$114/$110), and ACIA ($118) handlers are stubbed to
; single-rte dummies and their MFP IERA/IERB bits are cleared, then our
; own go in: the VBL ($70), the ACIA, and Timer-A or Timer-B for sound.
; An Xpad driver is the exception: TOS's Timer-C and serial interrupts
; stay on for it (.no_provider).
;
; IKBD bytes are forwarded interrupt-driven by userfw_acia_irq: on each
; ACIA RX interrupt it reads the byte and emits it via a cart-bus read
; at IKBD_WINDOW_BASE + byte ($FB8200..$FB82FF, md-devops single-byte
; ABI). Reading on interrupt (rather than polling inside the blit) means
; no byte is lost, so multi-byte joystick packets survive. The RP
; captures the read via the commemul PIO+DMA ring (no per-read CPU
; overhead) and runs the IKBD demux from its main loop.
;
; --- Constants ----------------------------------------------------

; Atari ST shifter video base registers (68000-compatible, present
; on every ST/STE/MegaSTE/TT/Falcon). Only HIGH+MID are written;
; the STE-only LOW byte at $FFFF820D stays at TOS's default of 0,
; which matches our 256-byte-aligned hidden screens at $70000 and
; $78000.
VIDEO_BASE_ADDR_HIGH  equ $FFFF8201
VIDEO_BASE_ADDR_MID   equ $FFFF8203

; Palette index 0 doubles as the border colour. We poke it at three
; points in the VBL loop so the ST border visualises blit timing
; (cherry-picked from md-sprites-demo). Foreground text in the FB also
; uses idx 0, so during BLIT_MARK_RUNNING the white text momentarily
; becomes black -- harmless since the blit is only a few ms long.
PALETTE_BASE          equ $FFFF8240          ; 16 hardware palette words ($FFFF8240..$FFFF825E)
PALETTE_IDX0          equ PALETTE_BASE
BLIT_MARK_VSYNC       equ $000               ; black: vsync returned, copy not yet started
BLIT_MARK_RUNNING     equ $777               ; white: cart->ST copy in flight
BLIT_MARK_DONE        equ $070               ; green: FBDRV_INLINE returned

; FBDRV_DEBUG_MARKS = 1 paints palette-idx-0 with the three border
; band colours above (black/white/green) at vsync / blit-running /
; blit-done. Useful for timing measurement on a CRT but flickers
; any visible content drawn in palette idx 0 (incl. the cart-side
; palette publish below) -- demos (Epic 5) turn this off. Set to
; 1 when measuring.
FBDRV_DEBUG_MARKS     equ 0

; Our state, all of it at the end of SCREEN_A's 32 KB allocation: the
; shifter only reads 200*160 = 32000 B of each screen page, so its tail
; has 768 bytes from $77D00, of which the first 512 are DMA sound buffer
; A. Nothing of ours is in TOS's memory, which has to be as it was when
; the exit goes back to the desktop.
UFW_SND_LEN           equ $00077F00          ; word: current DMA buffer length in bytes
UFW_SND_PREVPOS       equ $00077F02          ; word: DMA offset within its buffer, last VBL
UFW_SND_TICK          equ $00077F04          ; byte: frame counter, steer on every 4th
UFW_AY_ACTIVE         equ $00077F06          ; byte: the YM is the 128's AY (not the beeper DAC)
UFW_AY_R13SEQ         equ $00077F08          ; word: last envelope-shape sequence written to the YM
UFW_SNDCAP            equ $00077F0A          ; byte: the SNDCAP report (SNDCAP_* bits)
UFW_SPK_STATE         equ $00077F0B          ; byte: TT speaker setting last applied ($00 off, $FF on, $01 none yet)
UFW_SPK_PORTA         equ $00077F0C          ; byte: YM port A as TOS left it (TT: bit 6 put back on exit)
UFW_CONTERM           equ $00077F0D          ; byte: _conterm as TOS had it (Xpad driver only)
UFW_BORDER_OFF        equ $7F0E              ; word, from the start of EACH page ($77F0E, $7FF0E): the border colour that page has, -1 = none yet
UFW_VBL_FLAG          equ $00077F10          ; word: -1 from the page flip until the next VBL, which clears it
UFW_YM_EARLY          equ $00077F12          ; byte: userfw_timerb_xpad has changed bank ahead of a late VBL
UFW_YM_BANK           equ $00077F14          ; longword: the YM sample bank this VBL plays
UFW_USP               equ $00077F18          ; longword: USP as TOS had it (Xpad driver only: it is userfw_timerb_xpad's sample cursor)
UFW_SAVE              equ $00077F80          ; 32 bytes: the vectors and MFP state TOS had (see UFW_SAVE_SIZE)
UFW_XPAD_HDR          equ $00077FD0          ; longword: Xpad block base, 0 = no driver
UFW_XPAD_BUF0         equ $00077FD4          ; longword: address of pad 0 in buffer 0
UFW_XPAD_BUF1         equ $00077FD8          ; longword: address of pad 0 in buffer 1
UFW_VBL_VEC_SAVE      equ $00077FE0          ; longword: TOS VBL vector ($70)
UFW_HAS_DMA           equ $00077FE4          ; byte: 1 = STE DMA sound detected
UFW_PHYSBASE_SAVE     equ $00077FE8          ; longword: XBIOS Physbase result
UFW_SCREEN_PAGE       equ $00077FEC          ; longword: current draw page address

; The picture: 256x192 pixels, 128 bytes a row, 32 pixels (16 bytes) in
; from the left and 4 rows down the 320x200 screen. Must match CART_FB_*
; in rp/src/include/cart_shared.h.
FB_ROW_BYTES          equ 160                ; a screen row: 320 px * 4 bpp / 8
FB_ROWS               equ 200
FB_SCREEN_BYTES       equ (FB_ROWS * FB_ROW_BYTES)
FB_PIC_ROWS           equ 192
FB_PIC_ROW_BYTES      equ 128
FB_PIC_TOP            equ 4                  ; border rows above it
FB_PIC_LEFT           equ 16                 ; border bytes left of it
FB_PIC_GAP            equ (FB_ROW_BYTES - FB_PIC_ROW_BYTES)  ; border bytes between one row and the next
; One past the last byte of the picture, from the start of the page.
FB_PIC_END            equ ((FB_PIC_TOP + FB_PIC_ROWS - 1) * FB_ROW_BYTES + FB_PIC_LEFT + FB_PIC_ROW_BYTES)

;----------------------------------------------------------------
; FBDRV_INLINE -- fully unrolled cart->ST screen copy of the picture.
;
; Each row is three MOVEM pairs, twelve longwords twice and then eight:
;   movem.l (a6)+, d0-d7/a1-a4   ; 108 cycles -- read 48 B forward
;   movem.l d0-d7/a1-a4, -(a5)   ; 104 cycles -- predec store
; and `lea -FB_PIC_GAP(a5), a5` steps over the border: 580 cycles a row,
; 111,360 a frame. (Copying the border as well, as this used to, was
; 141,000 of a plain ST's 160,256; with the beeper's Timer-B on top it
; ended ~900 cycles before the next VBL, and sometimes after it.)
;
; A7 (SP) and A0 are intentionally NOT in the MOVEM list:
;   - A7: keeps the supervisor SP valid so IRQs can fire safely
;     during the macro.
;   - A0: dedicated to the Timer-B audio handler's read pointer.
;     With A0 stable across the macro, the IRQ handler doesn't have
;     to save/restore it (-24 cyc/IRQ * ~112 IRQ/VBL). (With an Xpad
;     driver loaded the pointer is USP: userfw_timerb_xpad.)
;
; Predec mode is 4 cyc faster per store than d16(a5) displacement
; (8+8n vs 12+8n on 68000). The catch: the groups land from the END of
; the picture to its START, so the RP (fb_row and fb_row_group in fb.h)
; stores them in the cart FB in that order: bottom row first, and in
; each row bytes 80-127, then 32-79, then 0-31.
;
; Caller protocol: A5 = page + FB_PIC_END.
; Clobbers: D0-D7, A1-A6. A0 and A7 are PRESERVED.
; Code size: 28 B a row, ~5.3 KB inline.
FBDRV_INLINE          macro
    movea.l #UFW_FB_SRC, a6
    rept    FB_PIC_ROWS
    movem.l (a6)+, d0-d7/a1-a4
    movem.l d0-d7/a1-a4, -(a5)
    movem.l (a6)+, d0-d7/a1-a4
    movem.l d0-d7/a1-a4, -(a5)
    movem.l (a6)+, d0-d7
    movem.l d0-d7, -(a5)
    lea     -FB_PIC_GAP(a5), a5
    endr
                      endm

; Atari ST VBL interrupt vector. Replacing TOS's handler here drops
; mouse / cursor-blink / keyboard-repeat updates -- harmless for the
; framebuffer template because we own the screen until ESC exit.
VBL_VECTOR            equ $70

; FB dirty-frame counter slot ($FA400C). Unused: nothing reads it and
; the RP no longer writes it (the blit runs every VBL); kept so the
; shared-region layout doesn't move.
FB_FRAME_COUNTER      equ $00FA400C

; RP→m68k command sentinel at $FA4000. The RP IKBD demux writes
; CMD_BOOT_GEM here when it decodes an ESC keypress; userfw's main
; loop polls and exits back to GEM on match (Story 3.5). Must agree
; with main.s's CMD_MAGIC_SENTINEL_ADDR / CMD_BOOT_GEM equs.
CMD_MAGIC_SENTINEL    equ $00FA4000
CMD_BOOT_GEM          equ 2

; 16-entry ST palette slot (Epic 5). 32 bytes of palette words
; published by the RP; .vbl_loop applies them to PALETTE_BASE each
; frame via a MOVEM-load + MOVEM-store. Mirrors main.s PALETTE_ADDR.
PALETTE_ADDR          equ $00FA4040
PALETTE_SIZE          equ 32

; Screen pages live just below TOS RAM top (TT-style 256 KB ST RAM
; assumption -- screens land at $70000/$78000, matching md-sprites-demo).
UFW_SCREEN_A          equ $00070000
UFW_SCREEN_B          equ $00078000
UFW_SCREEN_XOR        equ (UFW_SCREEN_A ^ UFW_SCREEN_B)

UFW_FB_SRC            equ $00FAA000           ; FRAMEBUFFER_ADDR

; --- YM2149 sound chip (single-channel A 4-bit DAC) ----------------
;
; PSG access: write a register number to $FFFF8800 (latch), then
; write data to $FFFF8802. Reg 8 = ch A volume (low 4 bits). We
; configure ch A as a "fake DAC": tone enabled, period = 0 (DC
; clamp above the audio band so the volume register is the only
; thing driving the output). Reg 8 stays latched after boot, so the
; Timer-B handler just writes a single byte to YM_DATA per fire.
YM_SELECT             equ $FFFF8800
YM_DATA               equ $FFFF8802
YM_REG_MIXER          equ 7                  ; tone+noise enables
YM_REG_CHA_VOL        equ 8                  ; channel A volume (low 4 bits)
YM_REG_CHB_VOL        equ 9                  ; channel B volume (low 4 bits)
YM_MIXER_DAC_CHA      equ $FE                ; tone A enabled, all other tones/noise off, ports out
YM_MIXER_DAC_AB       equ $FC                ; tones A AND B enabled, tone C off, all noise off, ports out (Ghostbusters dual-channel fake DAC)
YM_REG_CHC_VOL        equ 10                 ; channel C volume
YM_REG_ENV_SHAPE      equ 13                 ; envelope shape (a write restarts the envelope)
YM_MIXER_ALL_OFF      equ $FF                ; all tones/noise off, ports out
YM_REG_PORT_A         equ 14                 ; I/O port A: floppy selects, RTS/DTR, printer strobe, bits 6/7 per machine
YM_PORTA_TT_SPEAKER   equ 6                  ; TT: set = internal speaker off; TOS leaves it clear (on)

; The Spectrum 128's AY registers, published by the RP once per frame
; (cart_shared.h CART_AY_*; must match). Word 0: the AY owns the YM;
; word 1: envelope-shape write sequence; words 2-15: R0-R13, value in
; the low byte. Applied by ufw_ay_apply each VBL.
AY_BLOCK_ADDR         equ $00FA4500

; The menu's TT speaker setting, published by the RP (cart_shared.h
; CART_SPEAKER_OFFSET; must match): one word, 0 = off (as the erased cart
; region starts), else on. Applied by ufw_speaker_apply each VBL, on a TT
; only.
SPEAKER_ADDR          equ $00FA4520

; The Spectrum's border colour, published by the RP with every frame
; (cart_shared.h CART_BORDER_OFFSET; must match): one word, a palette
; index. Drawn by ufw_border.
BORDER_ADDR           equ $00FA4522

; Cart-shared audio sample buffer (mirrors AUDIO_BUFFER_ADDR /
; AUDIO_BUFFER_SIZE in main.s and CART_AUDIO_BUFFER_OFFSET in
; rp/src/include/cart_shared.h).
AUDIO_BUFFER_ADDR     equ $00FA4100
AUDIO_BUFFER_SIZE     equ 1024
AUDIO_BUFFER_END      equ (AUDIO_BUFFER_ADDR + AUDIO_BUFFER_SIZE)

; Without DMA sound the Timer-B handler plays the (vA, vB) pairs in place
; from two banks, one a VBL: userfw_vbl goes to the other bank and tells
; the RP which one is playing with a read at that bank's tick window, and
; the RP refills the one that is not (audio.c). With a single buffer the
; refill, which follows the end of the copy, would overwrite the samples
; this VBL has still to play. After a bank's last sample the RP leaves a
; mark, that sample again with bit 7 set, which the YM ignores and
; userfw_timerb_xpad looks for. Must match CART_AUDIO_YM_BANK_BYTES in
; cart_shared.h and AUDIO_YMTICK*_HIBYTE in audio.c.
YM_BANK_BYTES         equ $200
YM_BANK_BIT           equ 1                  ; of the address's mid byte
    ifne  AUDIO_BUFFER_ADDR&YM_BANK_BYTES
    fail  "AUDIO_BUFFER_ADDR must have bit 9 clear: it names the YM bank"
    endc
YMTICK_BANK0          equ $FB9C00
YMTICK_BANK1          equ $FB9E00

; --- IKBD ownership (Epic 3 Story 3.1) -----------------------------

; Keyboard ACIA at $FFFFFC00/02. Status bit 0 = RX-data-ready; bit 1 =
; TX-empty. The MIDI ACIA at $FFFFFC04/06 shares the one MFP ACIA
; interrupt (IERB bit 6), so the interrupt-driven handler must drain it
; too or the level-asserted IRQ line can re-trigger.
ACIA_KBD_STATUS       equ $FFFFFC00
ACIA_KBD_DATA         equ $FFFFFC02
ACIA_MIDI_STATUS      equ $FFFFFC04
ACIA_MIDI_DATA        equ $FFFFFC06
MFP_ACIA_BIT          equ 6                  ; IERB/IMRB bit for keyboard/MIDI ACIA

; MC68901 MFP registers (subset we manipulate).
MFP_IERA              equ $FFFFFA07          ; interrupt enable A (Timer-A = bit 5)
MFP_IERB              equ $FFFFFA09          ; interrupt enable B
MFP_ISRA              equ $FFFFFA0F          ; in-service A (Timer-A ack = bit 5)
MFP_IMRA              equ $FFFFFA13          ; interrupt mask A
MFP_IMRB              equ $FFFFFA15          ; interrupt mask B
MFP_VR                equ $FFFFFA17          ; vector register (high nibble = vector base, bit 3 = S: 1=software EOI, 0=auto-EOI)
MFP_TACR              equ $FFFFFA19          ; Timer-A control register (cleared at boot for safety)
MFP_TBCR              equ $FFFFFA1B          ; Timer-B control register (delay-mode + prescaler)
MFP_TADR              equ $FFFFFA1F          ; Timer-A data register
MFP_TIMERA_BIT        equ 5                  ; IERA/IMRA bit for Timer-A
MFP_SERIAL_A          equ %01011110          ; IERA/IMRA: the USART's four sources and RS-232 RI
MFP_SERIAL_B          equ %00100110          ; IERB/IMRB: Timer-C, RS-232 CTS and DCD
MFP_RSR               equ $FFFFFA2B          ; USART receiver status
MFP_UDR               equ $FFFFFA2F          ; USART data
MFP_TBDR              equ $FFFFFA21          ; Timer-B data register (8-bit countdown)

; Timer-B audio rate. MFP master clock = 2.4576 MHz. We pick a /4
; prescaler with count 110:
;   f = 2.4576 MHz / (4 * 110) = 5,585.45 Hz
; (~10.9% slower than STE-low's 6,258 Hz). PAL VBL = 49.92 Hz, so
; ~111.71 samples/VBL. At 2 bytes per sample that's ~223 bytes/VBL in
; the cart buffer (audio.c's AUDIO_BYTES_PER_VBL = 224 matches this).
TIMERB_PRESCALER      equ 1                  ; /4 (delay mode)
TIMERB_COUNT          equ 110                ; ~5,585 Hz (~112 samples/PAL VBL)

; IRQ vector slots we take over. $70 (VBL) already handled by the
; original userfw code path (D3 holds the save).
VEC_HBL               equ $68
VEC_TIMERD            equ $110
VEC_TIMERC            equ $114
VEC_ACIA              equ $118
VEC_TIMERB            equ $120
VEC_TIMERA            equ $134

; IKBD cart-bus emit window (Epic 3 W1, ROM3). The inline IKBD poll
; in FBDRV_INLINE reads (IKBD_WINDOW_BASE + byte).b to forward `byte`
; to RP; the RP side filters commemul ring samples whose low 16 bits
; fall in [$8200, $8300) and extracts the IKBD byte from the low 8
; bits.
IKBD_WINDOW_BASE      equ $FB8200

; VBL frame-sync ack (Epic 5). After each blit completes (.after_copy)
; the m68k does a single dummy cart-bus read at VBLSYNC_ADDR to tell
; the RP "the blit is done, the cart framebuffer is free to overwrite".
; The m68k cannot WRITE the shared region (it's ROM from the m68k
; side), so the ack must be a READ captured by the RP's commemul ring
; -- the same mechanism IKBD uses. Distinct high byte ($84) from the
; IKBD window ($82) so the RP can tell the two apart. The value read
; is irrelevant; only the address matters.
VBLSYNC_ADDR          equ $FB8400

; --- STE/Mega STE DMA sound (auto-detected at runtime) -----------
; STE-class machines play 8-bit SIGNED PCM from ST RAM by DMA with no
; CPU per sample -- a big quality win over the ~5.6 kHz YM beeper
; approximation. The buffers live in the UNUSED TAILS of the two
; screen pages: past the 32000-byte framebuffer, below the userfw
; scratch slots ($77FE0+), never displayed nor touched by the blit --
; no separately-allocated ST RAM. Presence is detected at boot via
; the _SND cookie (bit 1), stored in UFW_HAS_DMA; both the DMA and
; the YM/Timer-B paths compile in and are chosen at runtime, and the
; result is reported to the RP each VBL so it produces the matching
; audio format (signed PCM for DMA, (vA,vB) YM pairs otherwise).
; Byte registers live at ODD addresses in the $FFFF89xx block.
; (Design shared with md-mjpeg and md-doom's userfw.s.)
STE_DMA_CTRL          equ $FFFF8901          ; bit0 = play, bit1 = loop
STE_DMA_START_HI      equ $FFFF8903
STE_DMA_START_MID     equ $FFFF8905
STE_DMA_START_LO      equ $FFFF8907
STE_DMA_END_HI        equ $FFFF890F
STE_DMA_END_MID       equ $FFFF8911
STE_DMA_END_LO        equ $FFFF8913
STE_DMA_MODE          equ $FFFF8921          ; bit7 = mono, bits1-0 = rate
STE_DMA_MODE_VAL      equ $82                ; mono + 25033 Hz (rate = 2)
STE_DMA_CNT_MID       equ $FFFF890B          ; frame COUNTER mid byte (read-only)
STE_DMA_CNT_LO        equ $FFFF890D          ; frame COUNTER low byte (read-only)
; Double buffer in the two screen-page tails. Loop-mode DMA plays one
; while .after_copy refills the OTHER, so the m68k write never crosses
; the DMA read pointer. Which buffer the DMA is in is read from bit 7
; of the frame-counter mid byte: A ($77Dxx -> bit7=0) vs B ($7FDxx ->
; bit7=1).
;
; START/END are written by userfw_snd_irq, not by the VBL loop. The
; chip latches them only when it reaches END, and the frame end pulses
; MFP Timer-A's event input, so the handler runs the moment the chip
; has switched buffers and points START/END at the one it just left --
; a full frame before the next latch. Written from the VBL loop after
; the copy, the six byte writes sat at an arbitrary phase of the DMA
; frame; whenever the chip's slow drift brought its frame end into that
; ~6 us window, it latched a START from one buffer and an END from the
; other and played the 32 KB of screen memory between them: ~1.3 s of
; noise, every few minutes.
STE_SND_BUF_A         equ $00077D00          ; page A tail
STE_SND_BUF_B         equ $0007FD00          ; page B tail
STE_SND_BUF_MASK      equ $7D00              ; low 16 bits of either base, bit 15 cleared

; The DMA plays 25,033 samples a second off its own oscillator; the PAL
; VBL is a different oscillator entirely. So the samples the chip eats
; per frame is not 500, not an integer, and not the same on every
; machine -- it is around 501.5. Handing it a fixed 500 every VBL means
; it runs the buffer dry roughly every 350 frames and replays one, which
; is the ~7-second crackle.
;
; So the length is not fixed. UFW_SND_LEN is steered each VBL by the
; loop in .after_copy until the chip consumes exactly one buffer per
; frame, whatever the true ratio is on this machine. Nothing here has to
; know that ratio, and it cannot drift, because it is measured.
;
; This works only because the RP resamples one VBL of audio onto however
; many samples it is asked for -- zxemu_audio_fill box-filters the
; beeper bitstream onto whatever count it is handed, so changing the
; length changes the resampling ratio by a fraction of a percent
; (inaudible) instead of dropping or repeating a block of samples. The
; RP is told the current length through SNDLEN_WINDOW_BASE below.
;
; The copy is a fixed STE_SND_COPY bytes so the longword loop stays
; simple; anything past UFW_SND_LEN sits in the buffer unplayed, because
; END is set from the length rather than the copy size. END is a byte
; address, so the length itself need not be a multiple of anything --
; only the copy does, and that is fixed.
STE_SND_COPY          equ 512                ; bytes copied per VBL (mult of 4)
STE_SND_LEN_INIT      equ 500                ; starting guess, steered from here
STE_SND_LEN_MIN       equ 480
STE_SND_LEN_MAX       equ 512                ; must not exceed STE_SND_COPY
STE_SND_A_END         equ (STE_SND_BUF_A + STE_SND_LEN_INIT)

; Cookie jar (_p_cookies) + _SND cookie for DMA-sound detection.
COOKIE_JAR_PTR        equ $000005A0          ; longword: cookie jar base (0 = none)
COOKIE_SND            equ $5F534E44          ; '_SND'; value bit 1 = DMA/PCM sound
COOKIE_MCH            equ $5F4D4348          ; '_MCH'; value high word = machine
MCH_TT                equ 2                  ; _MCH high word of a TT

; Sound-capability report window: the m68k reads (SNDCAP_WINDOW_BASE +
; UFW_SNDCAP) each VBL. Bit 0: DMA sound, so the RP produces the
; matching audio format; bit 1: a TT, so the RP's menu offers the TT
; speaker setting. Distinct from IKBD ($FB8200) and VBLSYNC ($FB8400).
SNDCAP_WINDOW_BASE    equ $FB8600
SNDCAP_DMA            equ 0                  ; bit: STE DMA sound (= UFW_HAS_DMA)
SNDCAP_TT_SPEAKER     equ 1                  ; bit: a TT, whose internal speaker the menu switches

; Buffer-length report: the m68k reads (SNDLEN_WINDOW_BASE + len -
; STE_SND_LEN_MIN) once per VBL while STE DMA sound is running, so the
; RP produces exactly the number of samples the chip is about to eat.
; The bias keeps the whole range inside one byte.
SNDLEN_WINDOW_BASE    equ $FB8C00

; --- Xpad: a gamepad ----------------------------------------------
; Xpad (https://github.com/neilrackett/atarist-xpad) is an open standard
; for modern gamepads on the ST. A driver ("provider") publishes a shared
; block and installs the 'XPAD' cookie pointing at it; consumers poll the
; block, which holds each pad twice over so that it can be read whole
; while the driver writes the other copy. The ABI equates come from the
; xpad submodule (lib/xpad), generated from xpad.h by its own build so
; they cannot drift from it. The file is staged into src/inc/ by
; target/atarist/build.sh -- see the note there about stcmd mounting only
; this folder.
    include "inc/xpad.inc"

; Report windows: the high and low bytes of pad 0's button mask, two
; cart-bus reads a VBL, high first; the RP commits the pair on the low
; one, so a ring drain between the two can't tear the value (xpadin.c).
XPAD_HI_WINDOW_BASE   equ $FB8800
XPAD_LO_WINDOW_BASE   equ $FB8A00

; TOS's _conterm: bit 0 key click, bit 1 key repeat, both done by its
; Timer-C handler, which an Xpad driver keeps running.
CONTERM               equ $484
CONTERM_CLICK_REPEAT  equ %00000011

; XPAD_ENABLE=1 compiles the consumer in: the cookie walk at boot, the
; report every VBL, and keeping a driver running while userfw owns the
; machine. A driver is an AUTO-folder program, so it is only there when
; MDSPECCY.TOS is started from the desktop (main.s's cart_run); started
; from the cartridge, before the AUTO folder, none is found and nothing
; of this runs. 0 takes all of it out, to rule it out on hardware.
    ifnd    XPAD_ENABLE
XPAD_ENABLE           equ 1
    endc

; FORCE_NO_DMA=1 (build flag) forces detection to report "no DMA" so
; the YM fallback can be exercised on an STE without a plain ST.
    ifnd    FORCE_NO_DMA
FORCE_NO_DMA          equ 0
    endc

; UFW_SAVE: the vectors + MFP regs we restore on exit, with the rest of
; our state. (It used to be the 32 bytes under TOS's screen. On a 512 KB
; machine that is $77FE0, where UFW_PHYSBASE_SAVE and UFW_SCREEN_PAGE
; are, so the two overwrote each other and the exit had nothing right to
; restore; and from the desktop it is the top of the program's memory,
; where GEMDOS put its stack.) A5 holds the pointer while it is used.
;   offset  0: $68  HBL vector save (long)
;   offset  4: $110 Timer-D vector save (long)
;   offset  8: $114 Timer-C vector save (long)
;   offset 12: $118 ACIA vector save (long)
;   offset 16: $120 Timer-B vector save (long)
;   offset 20: $134 Timer-A vector save (long)
;   offset 24: MFP IERA save (byte)
;   offset 25: MFP IERB save (byte)
;   offset 26: MFP IMRA save (byte)
;   offset 27: MFP IMRB save (byte)
;   offset 28: MFP VR save (byte) -- S-bit + vector base, switched to auto-EOI under userfw
;   offset 29-31: reserved / padding (longword align)
UFW_SAVE_SIZE         equ 32

    section text

userfw:
    ; --- Boot setup (runs once) ---

    ; Save the original screen base so we can restore it on ESC exit.
    move.w  #2, -(sp)                ; XBIOS Physbase
    trap    #14
    addq.l  #2, sp
    move.l  d0, UFW_PHYSBASE_SAVE    ; saved screen base lives in RAM now

    ; --- Detect STE DMA sound via the _SND cookie (bit 1) ---------
    ; A null jar or a missing _SND (plain ST / early TOS) leaves
    ; has_dma = 0 -> YM fallback. FORCE_NO_DMA=1 skips the lookup
    ; entirely so the fallback can be tested on an STE.
    ; Clobbers D0-D2/A1 -- all reloaded by the boot code that follows.
    moveq   #0, d2                   ; assume no DMA sound
    ifeq    FORCE_NO_DMA
    move.l  #COOKIE_SND, d1
    bsr     ufw_cookie               ; d0 = _SND value, 0 if none
    btst    #1, d0                   ; bit 1 = DMA / PCM sound
    beq.s   .snd_detect_done
    moveq   #1, d2                   ; DMA sound present
    endc
.snd_detect_done:
    move.b  d2, UFW_HAS_DMA

    ; --- A TT? (_MCH $0002xxxx) The menu switches its internal speaker,
    ; so the RP is told through the SNDCAP report, with the DMA bit.
    move.l  #COOKIE_MCH, d1
    bsr     ufw_cookie               ; d0 = _MCH value, 0 (an ST) if none
    swap    d0
    cmp.w   #MCH_TT, d0
    bne.s   .tt_detect_done
    bset    #SNDCAP_TT_SPEAKER, d2
.tt_detect_done:
    move.b  d2, UFW_SNDCAP
    move.b  #1, UFW_SPK_STATE        ; neither off nor on: the first VBL applies the setting

    ; --- Locate an Xpad driver (optional) -------------------------
    ; Find 'XPAD' in the jar, then validate the block the way
    ; xpad_valid() does: right magic, a major version we understand,
    ; and layout fields describing a pad area that fits inside the
    ; block. Everything the per-VBL read trusts is checked here once,
    ; so that path is a straight load. On any failure UFW_XPAD_HDR
    ; stays 0 and the RP never hears from us.
    ;
    ; The two pad-0 addresses are precomputed now (the header's layout
    ; fields never change) so the VBL path needs no multiply:
    ;   buffer b, pad i  =  base + pads_offset
    ;                       + (b * pad_count + i) * pad_size
    ; Clobbers D0-D2/A0/A1 -- all reloaded by the boot code below.
    ifne    XPAD_ENABLE
    clr.l   UFW_XPAD_HDR
    move.l  #XPAD_COOKIE, d1         ; the jar tag, not XPAD_MAGIC
    bsr     ufw_cookie               ; d0 = the block's address, 0 if none
    btst    #0, d0                   ; an odd one would bus-error below
    bne     .xpad_done
    tst.l   d0
    beq     .xpad_done
    movea.l d0, a1
    cmp.l   #XPAD_MAGIC, (a1)        ; XPAD.magic -- the block sentinel,
                                     ; deliberately a different constant
                                     ; from the jar tag matched above
    bne     .xpad_done
    cmpi.b  #XPAD_VER_MAJOR, XPAD_VERSION_OFF(a1)   ; high byte = major
    bne     .xpad_done

    moveq   #0, d0
    move.b  XPAD_PADCOUNT_OFF(a1), d0
    beq     .xpad_done               ; no slots at all
    move.w  XPAD_PADSIZE_OFF(a1), d1
    cmp.w   #XPAD_PAD_SIZE_V1, d1
    blo     .xpad_done               ; smaller than v1 = broken driver

    ; pads_offset + 2 * pad_count * pad_size must fit in hdr_size.
    ; pad_count <= 255 and pad_size is a word, so the mulu result is
    ; taken as a long and compared unsigned -- an absurd pad_size then
    ; fails the test rather than wrapping into it.
    move.w  d1, d2
    mulu    d0, d2                   ; d2 = pad_count * pad_size (long)
    add.l   d2, d2                   ; both buffers
    moveq   #0, d1
    move.w  XPAD_PADSOFF_OFF(a1), d1
    add.l   d1, d2
    moveq   #0, d1
    move.w  XPAD_HDRSIZE_OFF(a1), d1
    cmp.l   d1, d2
    bhi     .xpad_done               ; pad area runs past the block

    ; Precompute pad 0 in each buffer and publish the block pointer
    ; last, so the VBL path never sees half-built state.
    moveq   #0, d1
    move.w  XPAD_PADSOFF_OFF(a1), d1
    move.l  a1, d2
    add.l   d1, d2
    move.l  d2, UFW_XPAD_BUF0
    moveq   #0, d1
    move.w  XPAD_PADSIZE_OFF(a1), d1
    mulu    d0, d1                   ; pad_count * pad_size = buffer stride
    add.l   d1, d2
    move.l  d2, UFW_XPAD_BUF1
    move.l  a1, UFW_XPAD_HDR

    ; USP is userfw_timerb_xpad's sample cursor from here to the exit.
    move.l  usp, a0
    move.l  a0, UFW_USP
    lea     AUDIO_BUFFER_ADDR, a0
    move.l  a0, usp

    ; TOS's Timer-C handler, which stays on for the driver, repeats and
    ; clicks keys. One held as we start is never seen let go, as the
    ; keyboard is ours from here on, and it would click on the YM until
    ; the ST was reset: both off, and so is any click still sounding.
    move.b  CONTERM.w, UFW_CONTERM
    andi.b  #~CONTERM_CLICK_REPEAT, CONTERM.w
    clr.l   -(sp)
    move.w  #32, -(sp)               ; XBIOS Dosound(0): stop
    trap    #14
    addq.l  #6, sp
.xpad_done:
    endc

    ; The YM's bank before the VBL handler that changes it is in place,
    ; and the borders: neither page has one yet.
    move.l  #AUDIO_BUFFER_ADDR, UFW_YM_BANK
    sf      UFW_YM_EARLY
    move.w  #-1, UFW_SCREEN_A+UFW_BORDER_OFF
    move.w  #-1, UFW_SCREEN_B+UFW_BORDER_OFF

    ; Save TOS's VBL vector and install ours. We're in supervisor mode
    ; (entered via CA_INIT) so writing $70.w is legal.
    move.l  VBL_VECTOR.w, UFW_VBL_VEC_SAVE   ; TOS VBL vector saved in RAM
    lea     userfw_vbl(pc), a0
    move.l  a0, VBL_VECTOR.w

    ; --- IKBD ownership setup --------------------------------------
    ;
    ; A5 = save area pointer: the 6 IRQ vectors + MFP IER/IMR. The exit
    ; loads it again, so A5 doesn't need to survive the VBL loop.
    lea     UFW_SAVE, a5

    ; The command sentinel at CMD_MAGIC_SENTINEL is RP-owned (m68k
    ; can't write to the cart shared region) and is zeroed by the
    ; RP's ERASE_FIRMWARE_IN_RAM at boot, so we don't need to clear
    ; it from here. It's already CMD_NOP=0 on first userfw entry.

    ; Mask all maskable IRQs while we rewrite vectors + MFP state.
    move.w  sr, -(sp)
    ori.w   #$0700, sr

    ; Save the 6 vectors we're about to overwrite ($70 already saved
    ; to UFW_VBL_VEC_SAVE above).
    move.l  VEC_HBL.w, 0(a5)
    move.l  VEC_TIMERD.w, 4(a5)
    move.l  VEC_TIMERC.w, 8(a5)
    move.l  VEC_ACIA.w, 12(a5)
    move.l  VEC_TIMERB.w, 16(a5)
    move.l  VEC_TIMERA.w, 20(a5)

    ; Save MFP IER / IMR for A and B (4 bytes), plus VR (1 byte).
    move.b  MFP_IERA.w, 24(a5)
    move.b  MFP_IERB.w, 25(a5)
    move.b  MFP_IMRA.w, 26(a5)
    move.b  MFP_IMRB.w, 27(a5)
    move.b  MFP_VR.w, 28(a5)             ; TOS uses S=1 (software EOI); we override below

    ; A TT: save port A as TOS left it, so the exit can put the internal
    ; speaker back the way it found it (ufw_speaker_apply switches it).
    btst    #SNDCAP_TT_SPEAKER, UFW_SNDCAP
    beq.s   .spk_saved
    move.b  #YM_REG_PORT_A, YM_SELECT.w
    move.b  YM_SELECT.w, UFW_SPK_PORTA   ; a read of the select register reads the latched one
.spk_saved:

    ; Install dummies at HBL / Timer-A / Timer-B / Timer-C / Timer-D
    ; / ACIA. userfw_dummy_irq is a single rte; PC-relative for the
    ; same runtime-vs-link-address reason userfw_vbl uses lea(pc).
    ; With IERA/IERB cleared below no MFP source actually fires, but
    ; the dummies cover the boot window between vector install and
    ; the IERA/IERB clears.
    lea     userfw_dummy_irq(pc), a0
    move.l  a0, VEC_HBL.w
    move.l  a0, VEC_TIMERD.w
    move.l  a0, VEC_TIMERC.w
    move.l  a0, VEC_ACIA.w
    move.l  a0, VEC_TIMERB.w
    move.l  a0, VEC_TIMERA.w

    ; md-speccy: interrupt-driven IKBD -- install a real ACIA handler in
    ; place of the dummy rte so keyboard + joystick bytes are read the
    ; instant they arrive (the ACIA has a 1-byte buffer; polling loses
    ; the multi-byte joystick packets). Enabled at the MFP below.
    lea     userfw_acia_irq(pc), a0
    move.l  a0, VEC_ACIA.w

    ; Stop both timers (kills any prior TOS event).
    clr.b   MFP_TBCR.w
    clr.b   MFP_TACR.w

    ; Disable + mask everything in MFP A/B. We re-enable Timer-B
    ; explicitly below; everything else stays off.
    clr.b   MFP_IERA.w
    clr.b   MFP_IERB.w
    clr.b   MFP_IMRA.w
    clr.b   MFP_IMRB.w

    ; Flip the MFP Vector Register to AUTO-EOI mode (clear the S bit,
    ; VR bit 3) for BOTH audio paths: the interrupt-driven ACIA/IKBD
    ; handler relies on auto-EOI (it never writes an in-service ack),
    ; so unlike md-mjpeg -- which polls the ACIA and only needs
    ; auto-EOI for Timer-B -- this must happen before the audio-mode
    ; branch, or the first key event on a DMA-sound machine would wedge
    ; the MFP. (For Timer-B it additionally saves ~12 cyc per fire.)
    move.b  28(a5), d0                    ; copy TOS's VR (saved above)
    andi.b  #$F7, d0                      ; clear bit 3 (S) -> auto-EOI
    move.b  d0, MFP_VR.w

    ; Audio back-end chosen at runtime from UFW_HAS_DMA (detected
    ; above). Both the YM/Timer-B and STE DMA paths are compiled in.
    tst.b   UFW_HAS_DMA
    bne     .boot_audio_dma          ; DMA sound present -> STE path

    ; --- YM2149 init: ch A + ch B as Ghostbusters dual-channel DAC
    ; Enable tones on BOTH ch A and ch B (mixer bits 0,1 = 0). Tone
    ; periods all 0 so the counters run at max -- effectively DC
    ; clamp above the audio band, so the volume registers alone
    ; shape each channel's output. The two channels sum
    ; acoustically; the Timer-B handler writes a (vA, vB) pair per
    ; fire, and the Ghostbusters 64-entry hand-tuned LUT picks the
    ; pair that best approximates the desired linear amplitude on
    ; the YM's logarithmic volume curve.
    ;
    ; Reg 8 (ch A volume) is latched LAST so the first Timer-B fire
    ; can write ch A immediately; the handler toggles to reg 9
    ; (ch B) mid-fire and back to reg 8 at the end.
    move.b  #YM_REG_MIXER, YM_SELECT.w
    move.b  #YM_MIXER_DAC_AB, YM_DATA.w   ; $FC: tones A+B on, tone C off, all noise off, ports out
    move.b  #0, YM_SELECT.w
    move.b  #0, YM_DATA.w                 ; R0 = ch A fine period
    move.b  #1, YM_SELECT.w
    move.b  #0, YM_DATA.w                 ; R1 = ch A coarse period
    move.b  #2, YM_SELECT.w
    move.b  #0, YM_DATA.w                 ; R2 = ch B fine period
    move.b  #3, YM_SELECT.w
    move.b  #0, YM_DATA.w                 ; R3 = ch B coarse period
    move.b  #YM_REG_CHB_VOL, YM_SELECT.w  ; latch reg 9 to zero ch B
    move.b  #0, YM_DATA.w                 ; ch B vol = 0 (silence)
    move.b  #YM_REG_CHA_VOL, YM_SELECT.w  ; latch reg 8 (next YM_DATA writes hit ch A volume)
    move.b  #0, YM_DATA.w                 ; ch A vol = 0 (silence)

    ; --- Timer-B setup (audio @ ~6.27 kHz, STE-low-like) ---------
    ; Install our handler at $120 (overrides the dummy installed
    ; above). Load count -> TBDR, then prescaler -> TBCR starts
    ; the countdown. Enable + unmask Timer-B at the MFP. SR is
    ; still IPL=7 at this point (set by `ori.w #$0700, sr` at the
    ; very top of userfw), so no IRQ fires until SR is dropped to
    ; $2300 below.
    ;
    ; (The MFP is already in auto-EOI mode -- set before the audio
    ; branch above -- so the Timer-B handler needs no in-service ack.)
    lea     userfw_timerb_audio(pc), a0
    ifne    XPAD_ENABLE
    tst.l   UFW_XPAD_HDR
    beq.s   .timerb_set
    lea     userfw_timerb_xpad(pc), a0
.timerb_set:
    endc
    move.l  a0, VEC_TIMERB.w
    move.b  #TIMERB_COUNT, MFP_TBDR.w
    move.b  #TIMERB_PRESCALER, MFP_TBCR.w

    ; Initialise A0 to the audio buffer base for the Timer-B handler.
    ; A0 is NOT in the FBDRV_INLINE MOVEM list and no other code in
    ; userfw touches it after this point, so the handler can rely on
    ; A0 holding a valid cart-buffer pointer at all times -- saves
    ; the push/pop around it in the hot IRQ path (-24 cyc/fire).
    movea.l UFW_YM_BANK, a0

    bset    #0, MFP_IERA.w                ; Timer-B IRQ enable (IERA bit 0)
    bset    #0, MFP_IMRA.w                ; Timer-B IRQ unmask (IMRA bit 0)
    bra     .boot_audio_done

.boot_audio_dma:
    ; --- STE DMA sound init: mono 25033 Hz, loop mode, double-buffered.
    ; Silence both buffers, program start/end to buffer A, start the
    ; loop. The DMA free-runs; .after_copy refills whichever buffer the
    ; DMA isn't reading and points the loop at it. No Timer-B, no YM.
    lea     STE_SND_BUF_A, a0
    move.w  #(STE_SND_COPY/4)-1, d0
.ste_snd_clr_a:
    clr.l   (a0)+
    dbf     d0, .ste_snd_clr_a
    lea     STE_SND_BUF_B, a0
    move.w  #(STE_SND_COPY/4)-1, d0
.ste_snd_clr_b:
    clr.l   (a0)+
    dbf     d0, .ste_snd_clr_b
    move.w  #STE_SND_LEN_INIT, UFW_SND_LEN
    clr.w   UFW_SND_PREVPOS
    clr.b   UFW_SND_TICK
    move.b  #STE_DMA_MODE_VAL, STE_DMA_MODE.w
    move.b  #((STE_SND_BUF_A>>16)&$FF), STE_DMA_START_HI.w
    move.b  #((STE_SND_BUF_A>>8)&$FF), STE_DMA_START_MID.w
    move.b  #(STE_SND_BUF_A&$FF), STE_DMA_START_LO.w
    move.b  #((STE_SND_A_END>>16)&$FF), STE_DMA_END_HI.w
    move.b  #((STE_SND_A_END>>8)&$FF), STE_DMA_END_MID.w
    move.b  #(STE_SND_A_END&$FF), STE_DMA_END_LO.w
    ; Timer-A in event-count mode, one event per DMA frame end, so
    ; userfw_snd_irq re-points START/END right after every buffer switch
    ; (see the handler). Vector, data, control, then enable + unmask;
    ; interrupts are still masked here, so nothing fires until the
    ; caller's level is restored below.
    lea     userfw_snd_irq(pc), a0
    move.l  a0, VEC_TIMERA.w
    move.b  #1, MFP_TADR.w                ; interrupt on every event
    move.b  #$08, MFP_TACR.w              ; event-count mode
    bset    #MFP_TIMERA_BIT, MFP_IERA.w
    bset    #MFP_TIMERA_BIT, MFP_IMRA.w
    move.b  #$03, STE_DMA_CTRL.w          ; play + loop

.boot_audio_done:

    bset    #MFP_ACIA_BIT, MFP_IERB.w     ; md-speccy: enable keyboard/MIDI ACIA IRQ
    bset    #MFP_ACIA_BIT, MFP_IMRB.w     ;         and unmask it

    ; --- An Xpad driver keeps running -----------------------------
    ; Two of TOS's interrupts stay on for it, as TOS had them:
    ;   - the serial port's. COMpad reads its adapter through TOS's AUX
    ;     input buffer, which TOS's receive interrupt fills; without it
    ;     the pad stays for ever as it was when we started.
    ;   - the 200 Hz Timer-C, whose handler calls etv_timer ($400),
    ;     where a driver hooks in. It cannot be called by hand: a hook
    ;     there may end with TOS's own, which returns into TOS's Timer-C
    ;     handler and rte's off its interrupt frame. TCDCR was left
    ;     alone above, so the timer is still counting; userfw_timer_c
    ;     passes it on to TOS.
    ; Only with a driver: otherwise they stay off. A5 is still UFW_SAVE;
    ; A0 may be the YM cursor by now.
    ifne    XPAD_ENABLE
    tst.l   UFW_XPAD_HDR
    beq.s   .no_provider
    lea     userfw_timer_c(pc), a1
    move.l  a1, VEC_TIMERC.w
    move.b  24(a5), d0
    andi.b  #MFP_SERIAL_A, d0
    or.b    d0, MFP_IERA.w
    move.b  26(a5), d0
    andi.b  #MFP_SERIAL_A, d0
    or.b    d0, MFP_IMRA.w
    move.b  25(a5), d0
    andi.b  #MFP_SERIAL_B, d0
    or.b    d0, MFP_IERB.w
    move.b  27(a5), d0
    andi.b  #MFP_SERIAL_B, d0
    or.b    d0, MFP_IMRB.w
    ; A byte that came while they were off is still in the receiver, and
    ; its interrupt will not come again: empty it, or nothing more may
    ; ever arrive. The driver resynchronises past the gap.
    tst.b   MFP_RSR.w
    tst.b   MFP_UDR.w
.no_provider:
    endc

    ; Interrupts back on (caller's level, typically $2300).
    move.w  (sp)+, sr

    ; --- md-speccy: configure the IKBD for joystick play.
    ; $12 disables mouse reporting so only keyboard + joystick share the
    ; ACIA stream (mouse packets would otherwise desync the RP demux);
    ; $14 puts the IKBD in joystick event-reporting mode, so it emits
    ; $FE/$FF packets which the RP demux maps to Kempston. Keyboard
    ; scancodes continue alongside joystick events.
.zxj_tx_mouse:
    btst    #1, ACIA_KBD_STATUS.w        ; MC6850 TDRE = TX data register empty
    beq.s   .zxj_tx_mouse
    move.b  #$12, ACIA_KBD_DATA.w        ; IKBD: disable mouse reporting
.zxj_tx_joy:
    btst    #1, ACIA_KBD_STATUS.w
    beq.s   .zxj_tx_joy
    move.b  #$14, ACIA_KBD_DATA.w        ; IKBD: set joystick event reporting

    ; Initialise the hidden-page pointer. UFW_SCREEN_PAGE holds the
    ; page currently being drawn into; .after_copy toggles it between
    ; UFW_SCREEN_A and UFW_SCREEN_B via XOR with UFW_SCREEN_XOR.
    move.l  #UFW_SCREEN_A, UFW_SCREEN_PAGE

    ; The YM starts as the beeper's (YM machines) or idle (DMA machines);
    ; ufw_ay_apply hands it to the 128's AY when the RP asks.
    sf      UFW_AY_ACTIVE
    clr.w   UFW_AY_R13SEQ

    ; Shifter base HIGH byte ($07) is the same for both screen pages
    ; ($70000 and $78000), so we write it ONCE here and only update
    ; the MID byte per VBL in .after_copy below (saves ~20 cyc/VBL).
    move.b  #(UFW_SCREEN_A >> 16), VIDEO_BASE_ADDR_HIGH.w

    ; Pin IRQ state for the duration of .vbl_loop:
    ;   SR = $2300: supervisor mode, IPL=3. Blocks levels 1-3 (HBL
    ;   at IPL 2), allows VBL at IPL 4 and MFP at IPL 6: the sound
    ;   timer, the ACIA and, for an Xpad driver, Timer-C and the
    ;   serial port.
    move.w  #$2300, sr

    ; --- Per-VBL loop ---
    move.w  #-1, UFW_VBL_FLAG
.vbl_loop:
    ; CPU-halt wait for the next vsync, which clears UFW_VBL_FLAG. Any
    ; other interrupt (the sound timer, the ACIA, an Xpad driver's) ends
    ; the `stop` as well, so look at the flag after each. The look is at
    ; IPL 7 and `stop` lowers it in the same instruction, so a VBL cannot
    ; slip in between and be slept through.
    ;
    ; The flag is armed as the page is flipped (.after_copy), not here: a
    ; border fill that ran on past the VBL finds it clear, and the next
    ; frame starts at once instead of a whole VBL later. A flip that came
    ; after the VBL still waits for the next, as the page to draw on is
    ; the one being shown until then.
.wait_vbl:
    ori.w   #$0700, sr
    tst.w   UFW_VBL_FLAG
    beq.s   .vbl_seen
    stop    #$2300
    bra.s   .wait_vbl
.vbl_seen:
    move.w  #$2300, sr

    ifne    FBDRV_DEBUG_MARKS
    move.w  #BLIT_MARK_VSYNC, PALETTE_IDX0.w   ; border = vsync mark
    endc

    ; Publish RP-supplied palette to the shifter (Epic 5). 16 words
    ; from PALETTE_ADDR -> $FFFF8240..$FFFF825E via two MOVEMs.
    ; Cost: 76 (load) + 72 (store) + 16 (lea) = ~164 cyc / VBL =
    ; ~20 us. Apps that don't want RP-driven palette can leave the
    ; cart slot zero (= all-black screen, since the m68k still
    ; publishes it every frame) -- swap the load EA below for
    ; their own palette source if needed.
    lea     PALETTE_ADDR, a5
    movem.l (a5), d0-d7
    movem.l d0-d7, PALETTE_BASE.w

    ; The 128's AY music onto the YM (no-op unless the RP says the AY is
    ; in use). Clobbers D0-D3/A1/A2, which the blit below clobbers anyway.
    bsr     ufw_ay_apply

    ; The TT's internal speaker, as the menu has it (no-op unless this is
    ; a TT and the setting changed). Clobbers D0/D1/A2, as above.
    bsr     ufw_speaker_apply

    ; A5 = one past the picture's last byte in the hidden page.
    ; FBDRV_INLINE walks it backwards with predec MOVEMs.
    movea.l UFW_SCREEN_PAGE, a5
    lea     FB_PIC_END(a5), a5

    ; Pure 68000 CPU copy via the FBDRV_INLINE macro (defined in
    ; the constants block). Same code path on plain ST / STE /
    ; MegaSTE / TT / Falcon -- no _MCH cookie dispatch, no STE
    ; blitter.
    ;
    ; FBDRV_INLINE clobbers D0-D7, A1-A6. A0 and A7 (SP) are
    ; PRESERVED (not in the MOVEM list): A0 holds the Timer-B
    ; handler's dedicated audio buffer pointer (initialised at boot,
    ; advances + wraps inside the handler), A7 keeps the supervisor
    ; SP valid so IRQs can fire safely. A6 is the macro's own src
    ; pointer (overwritten at macro entry) so no save is needed.
    ; D0-D7 / A1-A4 are scratch and not consumed after.
    ifne    FBDRV_DEBUG_MARKS
    move.w  #BLIT_MARK_RUNNING, PALETTE_IDX0.w  ; border = white (blit in flight)
    endc
    FBDRV_INLINE                      ; inline cart->ST screen copy
    ifne    FBDRV_DEBUG_MARKS
    move.w  #BLIT_MARK_DONE, PALETTE_IDX0.w     ; border = green (copy done)
    endc

.after_copy:

    ; Report sound capability to the RP every VBL: one cart-bus read at
    ; SNDCAP_WINDOW_BASE + UFW_SNDCAP. The RP's commemul ring decodes the
    ; low bit and produces the matching audio format (signed PCM for
    ; DMA, (vA,vB) YM pairs otherwise); bit 1 (a TT) shows the menu's TT
    ; speaker setting. A1/D1 are scratch.
    moveq   #0, d1
    move.b  UFW_SNDCAP, d1
    lea     SNDCAP_WINDOW_BASE, a1
    tst.b   (a1, d1.w)

    ; Report pad 0's Xpad buttons to the RP, when a driver was found at
    ; boot. Read tear-free the way the standard prescribes: sample seq
    ; and active, copy, then recheck both -- the driver bumps seq before
    ; flipping active, so a mismatch means the copy straddled a refresh
    ; and this frame is simply skipped. A slot with no pad in it (type 0)
    ; is skipped too, which is what tells the RP there is none. D0-D3/A1/
    ; A2 are scratch here.
    ifne    XPAD_ENABLE
    move.l  UFW_XPAD_HDR, d1
    beq.s   .no_xpad
    movea.l d1, a1
    move.w  XPAD_SEQ_OFF(a1), d3         ; seq before
    movea.l UFW_XPAD_BUF0, a2
    move.b  XPAD_ACTIVE_OFF(a1), d2      ; front buffer index
    beq.s   .xpad_have_buf
    movea.l UFW_XPAD_BUF1, a2
.xpad_have_buf:
    move.l  (a2), d0                     ; buttons
    tst.b   XPAD_PAD_TYPE(a2)            ; 0 = nothing in this slot
    beq.s   .no_xpad
    cmp.b   XPAD_ACTIVE_OFF(a1), d2      ; buffer flipped under us?
    bne.s   .no_xpad
    cmp.w   XPAD_SEQ_OFF(a1), d3         ; refreshed under us?
    bne.s   .no_xpad
    ; High byte first, low byte second -- the RP commits the pair on the
    ; low byte. Only D1's low word indexes the window, so the high byte
    ; needs a word shift (which leaves the top 8 bits clear -- no mask)
    ; and the low byte a zero-extended byte move.
    move.w  d0, d1
    lsr.w   #8, d1
    lea     XPAD_HI_WINDOW_BASE, a2
    tst.b   (a2, d1.w)
    moveq   #0, d1
    move.b  d0, d1
    lea     XPAD_LO_WINDOW_BASE, a2
    tst.b   (a2, d1.w)
.no_xpad:
    endc

    ; When DMA sound is active, refill the buffer the DMA is NOT reading
    ; (double-buffer), so the write never crosses the DMA read pointer.
    ; userfw_snd_irq has already pointed the loop at it. D1/D2/D3/A1/A2
    ; are scratch (clobbered by FBDRV_INLINE). 128 longwords from the
    ; cart via move.l (a1)+,(a2)+ / dbf.
    tst.b   UFW_HAS_DMA
    beq     .no_dma_refill

    ; Where is the chip, and which buffer is it in? Both come out of one
    ; pair of counter reads, so the length decision and the buffer
    ; choice below can never disagree about what it is playing. Bit 15
    ; of the address separates the two buffers ($x7D00 vs $xFD00), so
    ; masking it off leaves the offset within whichever one it is in.
    moveq   #0, d1
    move.b  STE_DMA_CNT_MID.w, d1
    move.w  d1, d3                       ; keep the raw mid byte
    andi.w  #$7F, d1
    lsl.w   #8, d1
    move.b  STE_DMA_CNT_LO.w, d1
    subi.w  #STE_SND_BUF_MASK, d1        ; d1 = offset into the current buffer
    lsr.w   #7, d3
    andi.w  #1, d3                       ; d3 = 0 in buffer A, 1 in buffer B

    ; Steer the length from how the offset drifts. Sampled at the same
    ; point in every frame, it sits still when the chip is eating
    ; exactly one buffer per VBL; it creeps forward when the chip is
    ; running fast (buffers too short) and backwards when it is slow.
    ; Which way it moved is the whole signal -- the true ratio never has
    ; to be known, only its sign.
    ;
    ; Correcting on every frame overshoots and hunts, so the offset is
    ; sampled every frame but the length only moves on every fourth,
    ; which leaves time for the previous nudge to show up. A handover
    ; resets the offset and produces a large jump; those frames are
    ; ignored rather than acted on.
    addq.b  #1, UFW_SND_TICK
    move.b  UFW_SND_TICK, d2
    andi.b  #3, d2
    bne.s   .snd_len_keep
    move.w  d1, d2
    sub.w   UFW_SND_PREVPOS, d2          ; d2 = drift since last frame
    cmpi.w  #64, d2
    bgt.s   .snd_len_keep                ; handover, not drift
    cmpi.w  #-64, d2
    blt.s   .snd_len_keep
    tst.w   d2
    beq.s   .snd_len_keep
    bgt.s   .snd_len_inc
    subq.w  #1, UFW_SND_LEN              ; chip falling behind: shorten
    cmpi.w  #STE_SND_LEN_MIN, UFW_SND_LEN
    bcc.s   .snd_len_keep
    move.w  #STE_SND_LEN_MIN, UFW_SND_LEN
    bra.s   .snd_len_keep
.snd_len_inc:
    addq.w  #1, UFW_SND_LEN              ; chip gaining: lengthen
    cmpi.w  #STE_SND_LEN_MAX, UFW_SND_LEN
    bls.s   .snd_len_keep
    move.w  #STE_SND_LEN_MAX, UFW_SND_LEN
.snd_len_keep:
    move.w  d1, UFW_SND_PREVPOS

    ; Tell the RP how many samples to produce next frame. Biased by the
    ; minimum so the whole range fits a byte.
    move.w  UFW_SND_LEN, d1
    subi.w  #STE_SND_LEN_MIN, d1
    lea     SNDLEN_WINDOW_BASE, a1
    tst.b   (a1, d1.w)

    ; Refill the buffer the chip is NOT in, so the write never crosses
    ; the read pointer. The loop already points at it (userfw_snd_irq).
    tst.b   d3
    bne.s   .snd_use_a                   ; DMA in B -> refill A
    move.l  #STE_SND_BUF_B, d2           ; DMA in A -> refill B
    bra.s   .snd_have_buf
.snd_use_a:
    move.l  #STE_SND_BUF_A, d2
.snd_have_buf:
    ; Fixed-size copy from the cart buffer; END (set by userfw_snd_irq
    ; from UFW_SND_LEN) decides how much of it is actually played.
    lea     AUDIO_BUFFER_ADDR, a1
    movea.l d2, a2
    move.w  #(STE_SND_COPY/4)-1, d1
.ste_snd_copy:
    move.l  (a1)+, (a2)+
    dbf     d1, .ste_snd_copy
.no_dma_refill:

    ; Flip the video base to the just-written page. Only the MID byte
    ; of the screen base differs between the two pages -- HIGH was
    ; written once at boot (constant $07 for both $70000 / $78000).
    ;
    ; UFW_SCREEN_PAGE is a 32-bit address stored big-endian, so byte
    ; +2 of the longword is exactly the MID byte (bits 8..15) we need
    ; to write to VIDEO_BASE_ADDR_MID.
    ;
    ; The page and its border's colour are kept for ufw_border below: the
    ; colour goes with this picture, and after the ack the RP may be
    ; writing the next one's.
    movea.l UFW_SCREEN_PAGE, a5
    move.w  BORDER_ADDR, d0
    move.b  UFW_SCREEN_PAGE+2, VIDEO_BASE_ADDR_MID.w
    move.w  #-1, UFW_VBL_FLAG            ; .wait_vbl: until this page is on show

    ; Toggle UFW_SCREEN_PAGE between SCREEN_A and SCREEN_B for the
    ; next frame.
    eori.w  #UFW_SCREEN_XOR, UFW_SCREEN_PAGE+2

    ; Frame-sync ack: one cart-bus read tells the RP the blit is
    ; finished and the cart FB is free to overwrite. Emitted every
    ; VBL (the FB is free here -- blit done, page flipped). The RP's
    ; commemul ring captures the read; fb_wait_vbl() on the RP blocks
    ; until it sees this before writing the next frame into the FB.
    tst.b   VBLSYNC_ADDR

    ; The border round the picture, when this page's is not that colour
    ; already. After the flip and the ack so that it holds up neither: on
    ; a plain ST with an Xpad driver and the beeper it may run on past the
    ; VBL that shows the page, but it is done long before the beam gets
    ; there from the blank lines above. Clobbers D0-D7/A1/A5.
    cmp.w   UFW_BORDER_OFF(a5), d0
    beq.s   .border_done
    move.w  d0, UFW_BORDER_OFF(a5)
    bsr     ufw_border
.border_done:

.input_check:
    ; ESC detection (Story 3.5): the RP-side IKBD demux writes
    ; CMD_BOOT_GEM into CMD_MAGIC_SENTINEL on ESC press. Any other
    ; sentinel value (NOP, future commands) leaves the loop running.
    move.l  CMD_MAGIC_SENTINEL, d0
    cmp.l   #CMD_BOOT_GEM, d0
    bne     .vbl_loop

    ; --- ESC pressed: restore IRQ state and return to TOS ---------
    ;
    ; Mask interrupts before touching MFP / vectors.
    ori.w   #$0700, sr

    ; Stop DMA sound (if it was running) before GEM returns.
    tst.b   UFW_HAS_DMA
    beq.s   .no_dma_stop
    move.b  #$00, STE_DMA_CTRL.w
.no_dma_stop:

    ; What TOS had.
    lea     UFW_SAVE, a5

    ; Stop both timers so no IRQ can fire mid-restore.
    clr.b   MFP_TBCR.w
    clr.b   MFP_TACR.w

    ; Silence the YM: the AY may have left a note sounding (or the beeper
    ; DAC a level). TOS sets the mixer up again when it next makes a sound.
    move.b  #YM_REG_MIXER, YM_SELECT.w
    move.b  #YM_MIXER_ALL_OFF, YM_DATA.w
    move.b  #YM_REG_CHA_VOL, YM_SELECT.w
    move.b  #0, YM_DATA.w
    move.b  #YM_REG_CHB_VOL, YM_SELECT.w
    move.b  #0, YM_DATA.w
    move.b  #YM_REG_CHC_VOL, YM_SELECT.w
    move.b  #0, YM_DATA.w

    ; A TT: its internal speaker back as TOS had it. Only bit 6: the rest
    ; of port A (the floppy selects among them) is left as it now stands.
    btst    #SNDCAP_TT_SPEAKER, UFW_SNDCAP
    beq.s   .spk_restored
    move.b  #YM_REG_PORT_A, YM_SELECT.w
    move.b  YM_SELECT.w, d0
    bclr    #YM_PORTA_TT_SPEAKER, d0
    btst    #YM_PORTA_TT_SPEAKER, UFW_SPK_PORTA
    beq.s   .spk_restore
    bset    #YM_PORTA_TT_SPEAKER, d0
.spk_restore:
    move.b  d0, YM_DATA.w
.spk_restored:

    ; Restore MFP IER / IMR.
    move.b  24(a5), MFP_IERA.w
    move.b  25(a5), MFP_IERB.w
    move.b  26(a5), MFP_IMRA.w
    move.b  27(a5), MFP_IMRB.w
    move.b  28(a5), MFP_VR.w             ; restore TOS's S=1 / vector base

    ; Restore the 6 vectors we overwrote.
    move.l  0(a5), VEC_HBL.w
    move.l  4(a5), VEC_TIMERD.w
    move.l  8(a5), VEC_TIMERC.w
    move.l  12(a5), VEC_ACIA.w
    move.l  16(a5), VEC_TIMERB.w
    move.l  20(a5), VEC_TIMERA.w

    ; Restore TOS's VBL vector ($70 save from UFW_VBL_VEC_SAVE).
    move.l  UFW_VBL_VEC_SAVE, VBL_VECTOR.w

    ; Key click and repeat, off while an Xpad driver kept Timer-C going,
    ; and USP.
    ifne    XPAD_ENABLE
    tst.l   UFW_XPAD_HDR
    beq.s   .conterm_back
    move.b  UFW_CONTERM, CONTERM.w
    movea.l UFW_USP, a0
    move.l  a0, usp
.conterm_back:
    endc

    ; Restore SR to TOS's usual IPL=3 (matches md-oric main.s:230).
    ; From here on TOS handles HBL / Timer / ACIA again -- IKBD will
    ; re-pump GEMDOS's keyboard buffer, GEM mouse cursor revives, etc.
    move.w  #$2300, sr

    ; Restore screen base via XBIOS Setscreen.
    move.w  #-1, -(sp)                ; no rez change
    move.l  UFW_PHYSBASE_SAVE, -(sp)  ; physical screen
    move.l  UFW_PHYSBASE_SAVE, -(sp)  ; logical screen
    move.w  #5, -(sp)                 ; XBIOS Setscreen
    trap    #14
    lea     12(sp), sp
    rts

; -------------------------------------------------------------------
; ufw_border -- fill the border round the picture. D0 = its colour, A5 =
; the start of the page. From the end of the page upwards: the 4 rows
; below the picture; then the right edge of each row with the left edge
; of the next, 32 consecutive bytes; then the 4 rows above. ~19,000
; cycles, on the two frames after a change of colour (one a page).
;
; Clobbers D0-D7/A1/A5. A0 (the Timer-B cursor) is left alone.
ufw_border:
    move.w  d0, d1
    andi.w  #3, d0                        ; planes 0 and 1...
    lsl.w   #2, d0
    lsr.w   #2, d1                        ; ...and 2 and 3
    andi.w  #3, d1
    lsl.w   #2, d1
    lea     .planes(pc), a1
    move.l  (a1, d0.w), d0
    move.l  (a1, d1.w), d1
    move.l  d0, d2                        ; 64 pixels of it in D0-D7
    move.l  d1, d3
    move.l  d0, d4
    move.l  d1, d5
    move.l  d0, d6
    move.l  d1, d7
    lea     (FB_PIC_TOP*FB_ROW_BYTES+FB_PIC_LEFT)(a5), a1   ; the picture's first byte
    lea     FB_SCREEN_BYTES(a5), a5
    rept    FB_PIC_TOP*FB_ROW_BYTES/FB_PIC_GAP
    movem.l d0-d7, -(a5)
    endr
    lea     FB_PIC_LEFT(a5), a5           ; the last row's right edge, and 16 bytes again
.sides:
    rept    8
    movem.l d0-d7, -(a5)
    lea     -FB_PIC_ROW_BYTES(a5), a5
    endr
    cmpa.l  a1, a5                        ; FB_PIC_ROWS = 24 times round
    bne.s   .sides
    movem.l d0-d3, -(a5)                  ; the first row's left edge
    rept    FB_PIC_TOP*FB_ROW_BYTES/FB_PIC_GAP
    movem.l d0-d7, -(a5)
    endr
    rts
.planes:                                  ; two planes' words, by two bits of the colour
    dc.l    $00000000, $FFFF0000, $0000FFFF, $FFFFFFFF

; -------------------------------------------------------------------
; ufw_ay_apply -- once per VBL: hand the YM to the Spectrum 128's AY (or
; back), and copy the AY registers from the cart AY block into it.
;
; DMA machines: the beeper is DMA sound, so the YM is the AY's alone;
; when the AY goes idle its three volumes are zeroed once.
; YM machines: the beeper plays through the YM as a DAC from Timer-B,
; whose handler relies on reg 8 staying latched between fires. So the AY
; taking over masks Timer-B (the beeper goes quiet), and giving the YM
; back restores the boot-time DAC setup -- reg 8 latched last -- before
; unmasking it.
;
; R13 (envelope shape) restarts the envelope whenever it is written, so
; it is only written when the RP's sequence has moved, or when the AY has
; just taken the YM. The YM is only touched at IPL 7: its register latch
; is shared with the Timer-B handler.
;
; Clobbers D0-D3/A1/A2. A0 (the Timer-B cursor) is left alone.
ufw_ay_apply:
    lea     YM_SELECT.w, a2
    moveq   #0, d3                        ; d3: force an R13 write
    tst.w   AY_BLOCK_ADDR                 ; does the RP want the AY on?
    bne.s   .ay_on
    tst.b   UFW_AY_ACTIVE                 ; no: give the YM back if ours
    beq.s   .ay_ret
    sf      UFW_AY_ACTIVE
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    tst.b   UFW_HAS_DMA
    bne.s   .ay_mute
    ; YM machine: the beeper's DAC setup, exactly as at boot.
    move.b  #YM_REG_MIXER, (a2)
    move.b  #YM_MIXER_DAC_AB, 2(a2)
    moveq   #0, d0
.ay_dac_periods:                          ; R0-R3: tone periods A/B = 0
    move.b  d0, (a2)
    move.b  #0, 2(a2)
    addq.b  #1, d0
    cmp.b   #4, d0
    bne.s   .ay_dac_periods
    move.b  #YM_REG_CHC_VOL, (a2)
    move.b  #0, 2(a2)                     ; ch C silent
    move.b  #YM_REG_CHB_VOL, (a2)
    move.b  #0, 2(a2)
    move.b  #YM_REG_CHA_VOL, (a2)         ; reg 8 latched last for Timer-B
    move.b  #0, 2(a2)
    move.w  (sp)+, sr
    bset    #0, MFP_IMRA.w                ; beeper (Timer-B) back on
    rts
.ay_mute:                                 ; DMA machine: three volumes 0
    moveq   #YM_REG_CHA_VOL, d0
.ay_mute_ch:
    move.b  d0, (a2)
    move.b  #0, 2(a2)
    addq.b  #1, d0
    cmp.b   #YM_REG_CHC_VOL+1, d0
    bne.s   .ay_mute_ch
    move.w  (sp)+, sr
.ay_ret:
    rts

.ay_on:
    tst.b   UFW_AY_ACTIVE
    bne.s   .ay_regs
    st      UFW_AY_ACTIVE                 ; the AY takes the YM...
    moveq   #1, d3                        ; ...and starts its envelope
    tst.b   UFW_HAS_DMA
    bne.s   .ay_regs
    bclr    #0, MFP_IMRA.w                ; YM machine: beeper DAC off
.ay_regs:
    lea     AY_BLOCK_ADDR+4, a1           ; R0's word
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    moveq   #0, d0
.ay_reg:                                  ; R0-R12
    move.b  d0, (a2)                      ; select
    move.w  (a1)+, d1
    move.b  d1, 2(a2)                     ; value: the word's low byte
    addq.b  #1, d0
    cmp.b   #YM_REG_ENV_SHAPE, d0
    bne.s   .ay_reg
    move.w  AY_BLOCK_ADDR+2, d1           ; envelope-shape sequence
    cmp.w   UFW_AY_R13SEQ, d1
    bne.s   .ay_r13
    tst.b   d3
    beq.s   .ay_regs_done
.ay_r13:
    move.w  d1, UFW_AY_R13SEQ
    move.b  d0, (a2)                      ; d0 = 13
    move.w  (a1), d1
    move.b  d1, 2(a2)
.ay_regs_done:
    move.w  (sp)+, sr
    rts

; -------------------------------------------------------------------
; ufw_speaker_apply -- once per VBL, on a TT only: switch its internal
; speaker to follow the menu's TT speaker setting (SPEAKER_ADDR).
; Setting bit 6 of the YM's port A switches the speaker off; TOS leaves
; it clear, with the speaker on, as the Booster's own screen has it and
; a real TT confirms. The other port A bits are the floppy selects, the
; printer
; strobe, RTS/DTR and the LAN select, so this is a read-modify-write, and
; only when the setting has changed (UFW_SPK_STATE starts at neither, so
; the first VBL applies the default, off).
;
; The YM is only touched at IPL 7, and reg 8 is latched again last: both
; for the Timer-B beeper, which shares the register latch and relies on
; reg 8 (it only runs on a TT in a FORCE_NO_DMA build).
;
; Clobbers D0/D1/A2. A0 (the Timer-B cursor) is left alone.
ufw_speaker_apply:
    btst    #SNDCAP_TT_SPEAKER, UFW_SNDCAP
    beq.s   .spk_ret                      ; not a TT
    tst.w   SPEAKER_ADDR
    sne     d1                            ; d1: $FF on, $00 off
    cmp.b   UFW_SPK_STATE, d1
    beq.s   .spk_ret                      ; as it is already
    move.b  d1, UFW_SPK_STATE
    lea     YM_SELECT.w, a2
    move.w  sr, -(sp)
    ori.w   #$0700, sr
    move.b  #YM_REG_PORT_A, (a2)
    move.b  (a2), d0                      ; port A as it stands
    bset    #YM_PORTA_TT_SPEAKER, d0      ; off...
    tst.b   d1
    beq.s   .spk_write
    bclr    #YM_PORTA_TT_SPEAKER, d0      ; ...or on
.spk_write:
    move.b  d0, 2(a2)
    move.b  #YM_REG_CHA_VOL, (a2)         ; reg 8 latched again for Timer-B
    move.w  (sp)+, sr
.spk_ret:
    rts

; -------------------------------------------------------------------
; ufw_cookie -- look a cookie up in the jar. D1 = its tag. Returns its
; value in D0, or 0 when there is no jar or no such cookie. Clobbers A1.
ufw_cookie:
    move.l  COOKIE_JAR_PTR.w, d0          ; cookie jar base
    beq.s   .cookie_ret                   ; no jar: 0
    movea.l d0, a1
.cookie_loop:
    move.l  (a1)+, d0                     ; tag
    beq.s   .cookie_ret                   ; end of the jar: 0
    cmp.l   d1, d0
    beq.s   .cookie_found
    addq.l  #4, a1                        ; skip its value
    bra.s   .cookie_loop
.cookie_found:
    move.l  (a1), d0                      ; value
.cookie_ret:
    rts

; -------------------------------------------------------------------
; userfw_vbl -- VBL interrupt handler. Three jobs:
;   1. Change YM sample bank and point A0 at its start: Timer-B will
;      consume samples from there on the next IRQ. Pinning A0 once per
;      VBL eliminates the explicit wrap in the Timer-B hot path. A0 is
;      dedicated to audio (excluded from the FBDRV_INLINE MOVEM list),
;      so it's safe to overwrite here from IRQ context -- unless there
;      is an Xpad driver, whose code this may have interrupted: then
;      the cursor is USP (userfw_timerb_xpad).
;   2. Tell the RP which bank that is, so that it refills the other: one
;      cart-bus read. (On a DMA-sound machine nobody listens.)
;   3. Clear UFW_VBL_FLAG so .vbl_loop's `stop`-then-check wait can
;      distinguish a VBL wake from a Timer-B (or other MFP) wake.
;
; This replaces TOS's VBL handler entirely while userfw is running,
; so mouse / cursor-blink / _vblqueue all stop firing. The ACIA IRQ
; ($118) is ours too, so GEMDOS's keyboard buffer is no longer filled.
userfw_vbl:
    ifne    XPAD_ENABLE
    tst.l   UFW_XPAD_HDR
    beq.s   .no_driver
    ori.w   #$0700, sr                    ; userfw_timerb_xpad changes these too
    tst.b   UFW_YM_EARLY                  ; has it changed bank already?
    sf      UFW_YM_EARLY
    bne.s   .tell
    eori.w  #YM_BANK_BYTES, UFW_YM_BANK+2
    move.l  a0, -(sp)
    movea.l UFW_YM_BANK, a0
    move.l  a0, usp
    movea.l (sp)+, a0
    bra.s   .tell
.no_driver:
    endc
    eori.w  #YM_BANK_BYTES, UFW_YM_BANK+2
    movea.l UFW_YM_BANK, a0               ; in one go: Timer-B can fire anywhere here
.tell:
    btst    #YM_BANK_BIT, UFW_YM_BANK+2
    bne.s   .on_bank1
    tst.b   YMTICK_BANK0
    bra.s   .told
.on_bank1:
    tst.b   YMTICK_BANK1
.told:
    clr.w   UFW_VBL_FLAG
    rte

; -------------------------------------------------------------------
; userfw_timerb_audio -- Timer-B IRQ handler. Fires at ~12.5 kHz
; when Timer-B is running in /4 delay mode with TBDR=49.
;
; Dual-channel Ghostbusters-LUT mode: each sample in the cart buffer
; is 2 bytes = (vA, vB), pre-resolved at build time by running the
; raw G1.SAM bytes through the demo's 64-entry SAMPLE1 LUT (top 6
; bits of each PCM byte index a (chA, chB) pair). Per fire:
;   1. Write vA to YM ch A vol (reg 8 latched on entry).
;   2. Latch reg 9 (ch B vol).
;   3. Write vB to YM ch B vol.
;   4. Re-latch reg 8 so the next fire writes ch A immediately.
;
; A0 is a DEDICATED cart audio-buffer cursor (userfw_vbl points it at
; the other bank each VBL; postinc walks 2 bytes/fire).
;
; MFP is in auto-EOI mode (VR S=0) so the in-service bit clears
; automatically on each IACK cycle.
;
; Cycle budget per fire:
;   move.b  (a0)+, YM_DATA.w               ; 12 cyc -- vA -> ch A vol
;   move.b  #YM_REG_CHB_VOL, YM_SELECT.w   ; 12 cyc -- latch reg 9
;   move.b  (a0)+, YM_DATA.w               ; 12 cyc -- vB -> ch B vol
;   move.b  #YM_REG_CHA_VOL, YM_SELECT.w   ; 12 cyc -- re-latch reg 8
;   rte                                    ; 20 cyc
;   ---                                    ; 68 cyc/IRQ
userfw_timerb_audio:
    move.b  (a0)+, YM_DATA.w               ; vA -> ch A vol
    move.b  #YM_REG_CHB_VOL, YM_SELECT.w   ; latch ch B vol reg
    move.b  (a0)+, YM_DATA.w               ; vB -> ch B vol
    move.b  #YM_REG_CHA_VOL, YM_SELECT.w   ; back to ch A vol reg for next fire
    rte

; -------------------------------------------------------------------
; userfw_timerb_xpad -- the same with an Xpad driver about, for 40
; cycles more a sample. TOS's Timer-C handler and the driver it calls run
; below IPL 6 (userfw_timer_c; COMpad lowers it itself), so a sample can
; fire inside them. So:
;   - the cursor is USP, not A0, which would be theirs then: it would
;     play their memory and move their pointer. Nothing runs in user mode
;     while userfw does, and it is quicker to get at than memory;
;   - reg 8 is latched first, not left latched by the last sample, in case
;     they wrote to the YM in between: with port A latched a sample would
;     land on the floppy selects;
;   - they hold off the VBL (COMpad for 2 ms and more, when the pad has
;     just moved), so the bank may run out before userfw_vbl changes it.
;     The mark after its last sample says so, and the bank is changed here.
    ifne    XPAD_ENABLE
userfw_timerb_xpad:
    move.l  a0, -(sp)
    move.l  usp, a0
    move.b  #YM_REG_CHA_VOL, YM_SELECT.w
    move.b  (a0)+, YM_DATA.w               ; vA -> ch A vol
    bmi.s   .bank_end                      ; the mark
.ch_b:
    move.b  #YM_REG_CHB_VOL, YM_SELECT.w
    move.b  (a0)+, YM_DATA.w               ; vB -> ch B vol
    move.l  a0, usp
    movea.l (sp)+, a0
    rte
.bank_end:
    eori.w  #YM_BANK_BYTES, UFW_YM_BANK+2
    st      UFW_YM_EARLY                   ; userfw_vbl: do not change it again
    movea.l UFW_YM_BANK, a0
    move.b  (a0)+, YM_DATA.w
    bra.s   .ch_b

; -------------------------------------------------------------------
; userfw_timer_c -- with an Xpad driver only: TOS's 200 Hz Timer-C
; handler, which calls etv_timer for the driver, at IPL 5 rather than the
; MFP's 6. It runs for a couple of lines at a time, and at 6 it would
; hold off the beeper's samples; at 5 they, the DMA frame end and the
; ACIA are taken inside it (the MFP is in auto-EOI mode, so nothing in
; service blocks them). The VBL still waits, as it does under TOS. TOS's
; handler rte's off this interrupt's frame.
userfw_timer_c:
    move.w  #$2500, sr
    move.l  UFW_SAVE+8, -(sp)              ; TOS's Timer-C handler
    rts
    endc

; -------------------------------------------------------------------
; userfw_acia_irq -- keyboard/MIDI ACIA IRQ handler.
;
; Reads each IKBD byte the instant it arrives -- interrupt-driven, so no
; byte is lost -- and forwards it to the RP over the same cart-bus
; window the inline poll used. This is what makes multi-byte joystick
; packets survive (polling drops them). Keyboard scancodes ride the same
; path, so keyboard input gets more robust too.
;
; The keyboard and MIDI ACIAs share this one MFP interrupt (IERB bit 6),
; so the MIDI ACIA is drained as well -- otherwise its level-asserted
; IRQ line could re-trigger us forever. MFP is auto-EOI (VR S=0), so no
; in-service ack. Only D0/A1 are touched, and both are saved, so the
; handler is safe to fire mid-blit (which holds D0-D7/A1-A4 live).
userfw_acia_irq:
    move.l  d0, -(sp)
    move.l  a1, -(sp)
    lea     IKBD_WINDOW_BASE, a1
    btst    #0, ACIA_KBD_STATUS.w         ; keyboard RX-data-ready?
    beq.s   .acia_midi
    moveq   #0, d0                        ; clean 0..255 word
    move.b  ACIA_KBD_DATA.w, d0           ; read byte (clears kbd RX-full)
    tst.b   (a1, d0.w)                    ; forward via cart-bus read
.acia_midi:
    btst    #0, ACIA_MIDI_STATUS.w        ; drain MIDI too (shared IRQ line)
    beq.s   .acia_done
    move.b  ACIA_MIDI_DATA.w, d0          ; read + discard
.acia_done:
    movea.l (sp)+, a1
    move.l  (sp)+, d0
    rte

; -------------------------------------------------------------------
; userfw_snd_irq -- MFP Timer-A in event-count mode, one event per STE
; DMA frame end. The chip has just latched START/END and switched
; buffers, so this points them at the buffer it left -- a full frame
; before the next latch, which is the whole reason these writes are
; here and not in the VBL loop (see the STE_DMA equates above).
userfw_snd_irq:
    move.l  d0, -(sp)
    btst    #7, STE_DMA_CNT_MID.w         ; 1 = the chip is now in B
    beq.s   .snd_irq_in_a
    move.b  #((STE_SND_BUF_A>>8)&$FF), STE_DMA_START_MID.w
    move.l  #STE_SND_BUF_A, d0
    bra.s   .snd_irq_end
.snd_irq_in_a:
    move.b  #((STE_SND_BUF_B>>8)&$FF), STE_DMA_START_MID.w
    move.l  #STE_SND_BUF_B, d0
.snd_irq_end:
    add.w   UFW_SND_LEN, d0               ; <= 512: no carry out of the low word
    move.b  d0, STE_DMA_END_LO.w
    lsr.w   #8, d0
    move.b  d0, STE_DMA_END_MID.w
    move.l  (sp)+, d0
    rte

; -------------------------------------------------------------------
; userfw_dummy_irq -- single-rte IRQ handler for vectors we want to
; silence (HBL $68, Timer-A $134, Timer-C $114, Timer-D $110, ACIA
; $118). Stopping TOS's handlers cuts the per-frame jitter they
; impose on the blit; we don't need their behaviour because the
; framebuffer template owns the screen + IKBD until ESC exit.
userfw_dummy_irq:
    rte
